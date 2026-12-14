#include "text/Dictionary.h"

#include <FS.h>
#include <string.h>

#include "board/BoardStorage.h"
#include "storage/fs/StorageFiles.h"

namespace {

constexpr char kDictPath[] = "/dict/en.dict";
constexpr char kExcPath[] = "/dict/en.exc";
constexpr char kSenseSep = '\x1f';

bool isAsciiAlpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Read one '\n'-terminated line at the cursor; split on the first '\t'.
// Returns the headword; valueOut gets the remainder. Empty head on a bad line.
String readHeadValue(File& f, String& valueOut) {
    String line = f.readStringUntil('\n');
    int tab = line.indexOf('\t');
    if (tab < 0) {
        valueOut = "";
        return "";
    }
    valueOut = line.substring(tab + 1);
    return line.substring(0, tab);
}

// Binary search over a sorted "<key>\t<value>\n" file. strcmp compares as
// unsigned char, matching the byte-order sort produced by build_dictionary.py.
bool lookupExact(File& f, const String& key, String& valueOut) {
    long lo = 0;
    long hi = static_cast<long>(f.size());
    while (lo < hi) {
        long mid = (lo + hi) / 2;
        f.seek(mid);
        if (mid != 0) {
            f.readStringUntil('\n');  // discard the partial line we landed in
        }
        long lineStart = f.position();
        if (lineStart >= hi) {  // overshot into the tail — shrink and retry
            hi = mid;
            continue;
        }
        String val;
        String head = readHeadValue(f, val);
        long afterLine = f.position();
        if (head.length() == 0 && val.length() == 0) {
            hi = mid;
            continue;
        }
        int cmp = strcmp(head.c_str(), key.c_str());
        if (cmp < 0) {
            lo = afterLine;  // key is later; advance past this line
        } else {
            hi = mid;
        }
    }
    // lo is a line boundary at/just-before the target; scan a few lines to confirm.
    f.seek(lo);
    for (int i = 0; i < 4 && f.available(); ++i) {
        String val;
        String head = readHeadValue(f, val);
        int cmp = strcmp(head.c_str(), key.c_str());
        if (cmp == 0) {
            valueOut = val;
            return true;
        }
        if (cmp > 0) {
            break;
        }
    }
    return false;
}

void addUnique(std::vector<String>& v, const String& s) {
    if (s.length() < 2) {
        return;
    }
    for (const String& e : v) {
        if (e == s) {
            return;
        }
    }
    v.push_back(s);
}

}  // namespace

bool Dictionary::available() { return StorageFiles::fileExistsWithBytes(String(kDictPath)); }

String Dictionary::normalize(const String& rawWord) {
    int start = 0;
    int end = static_cast<int>(rawWord.length());
    while (start < end && !isAsciiAlpha(rawWord[start])) {
        ++start;
    }
    while (end > start && !isAsciiAlpha(rawWord[end - 1])) {
        --end;
    }
    String w = rawWord.substring(start, end);
    w.toLowerCase();
    return w;
}

// Morphy-lite: candidate base forms for an inflected word. Each is validated
// against the dictionary by the caller, so over-generating is harmless.
std::vector<String> Dictionary::lemmaCandidates(const String& w) {
    std::vector<String> c;
    int n = static_cast<int>(w.length());
    auto endsWith = [&](const char* suf) {
        int len = static_cast<int>(strlen(suf));
        return n >= len && w.substring(n - len) == suf;
    };
    auto doubledStem = [&](const String& stem) {
        int m = static_cast<int>(stem.length());
        return m >= 2 && stem[m - 1] == stem[m - 2];
    };

    if (endsWith("ies") && n > 4) {
        addUnique(c, w.substring(0, n - 3) + "y");  // studies -> study
    }
    if (endsWith("es") && n > 3) {
        addUnique(c, w.substring(0, n - 2));  // wishes -> wish
        addUnique(c, w.substring(0, n - 1));  // apes -> ape
    }
    if (endsWith("s") && n > 2 && w[n - 2] != 's') {
        addUnique(c, w.substring(0, n - 1));  // cats -> cat
    }
    if (endsWith("ing") && n > 5) {
        String stem = w.substring(0, n - 3);
        addUnique(c, stem);         // reading -> read
        addUnique(c, stem + "e");   // making -> make
        if (doubledStem(stem)) {
            addUnique(c, stem.substring(0, stem.length() - 1));  // running -> run
        }
    }
    if (endsWith("ed") && n > 4) {
        String stem = w.substring(0, n - 2);
        addUnique(c, stem);         // walked -> walk
        addUnique(c, w.substring(0, n - 1));  // used -> use
        if (doubledStem(stem)) {
            addUnique(c, stem.substring(0, stem.length() - 1));  // stopped -> stop
        }
    }
    if (endsWith("er") && n > 4) {
        addUnique(c, w.substring(0, n - 2));  // faster -> fast
        addUnique(c, w.substring(0, n - 1));  // larger -> large
    }
    if (endsWith("est") && n > 5) {
        addUnique(c, w.substring(0, n - 3));  // fastest -> fast
        addUnique(c, w.substring(0, n - 2));  // largest -> large
    }
    return c;
}

std::vector<String> Dictionary::splitSenses(const String& value) {
    std::vector<String> out;
    int start = 0;
    while (true) {
        int idx = value.indexOf(kSenseSep, start);
        if (idx < 0) {
            if (start < static_cast<int>(value.length()) || out.empty()) {
                out.push_back(value.substring(start));
            }
            break;
        }
        out.push_back(value.substring(start, idx));
        start = idx + 1;
    }
    return out;
}

std::vector<String> Dictionary::lookup(const String& rawWord, String* resolvedHeadword) {
    String w = normalize(rawWord);
    if (w.length() < 1) {
        return {};
    }
    File dict = Board::Storage::filesystem().open(String(kDictPath), FILE_READ);
    if (!dict || dict.isDirectory()) {
        return {};
    }

    auto finish = [&](const String& head, const String& value) {
        if (resolvedHeadword != nullptr) {
            *resolvedHeadword = head;
        }
        dict.close();
        return splitSenses(value);
    };

    String value;
    if (lookupExact(dict, w, value)) {
        return finish(w, value);
    }

    // Exception list (irregulars: mice -> mouse).
    File exc = Board::Storage::filesystem().open(String(kExcPath), FILE_READ);
    if (exc && !exc.isDirectory()) {
        String lemma;
        if (lookupExact(exc, w, lemma) && lemma.length() > 0) {
            exc.close();
            if (lookupExact(dict, lemma, value)) {
                return finish(lemma, value);
            }
        } else {
            exc.close();
        }
    }

    // Suffix-stripping rules.
    for (const String& cand : lemmaCandidates(w)) {
        if (lookupExact(dict, cand, value)) {
            return finish(cand, value);
        }
    }

    dict.close();
    return {};
}
