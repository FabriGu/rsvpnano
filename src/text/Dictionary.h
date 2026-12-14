#pragma once

#include <Arduino.h>
#include <vector>

// SD-backed offline dictionary. Data lives in /dict/en.dict (sorted
// "<headword>\t<sense>\x1f<sense>...\n", byte-sorted lowercase headwords) and
// /dict/en.exc ("<inflected>\t<lemma>\n"), built by tools/build_dictionary.py.
// Lookup is a binary search over the sorted file (~18 seeks for 155k entries),
// with Morphy-lite lemmatization for inflected forms. See specs/sd-dictionary.md.
class Dictionary {
public:
    // True when /dict/en.dict exists on the card (feature auto-disables otherwise).
    static bool available();

    // Look up rawWord (as it appears on screen, punctuation and case tolerated).
    // Returns its senses, or empty if not found after lemmatization. When a hit
    // comes via a lemma, *resolvedHeadword (if given) receives that lemma.
    static std::vector<String> lookup(const String& rawWord, String* resolvedHeadword = nullptr);

    // --- pure helpers, exposed for testing (no filesystem access) ---
    static String normalize(const String& rawWord);
    static std::vector<String> lemmaCandidates(const String& word);
    static std::vector<String> splitSenses(const String& value);
};
