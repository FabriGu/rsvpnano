#!/usr/bin/env python3
"""Build the RSVP Nano SD dictionary files from WordNet (WNDB) data.

Input:  a WordNet 3.1 "dict" directory (data.noun/verb/adj/adv + *.exc files).
        Download once from https://wordnet.princeton.edu/download (or use the
        CC-BY 4.0 Open English WordNet WNDB export) and point --wndb at it.
Output: /dict files for the SD card:
          en.dict  sorted "<headword>\\t<pos>. <def>\\x1f<pos>. <def>...\\n"
          en.exc   merged "<inflected>\\t<lemma>\\n"

Sorting is by raw UTF-8 bytes of the lowercased headword, so it matches an
on-device unsigned-byte memcmp binary search. Do not change the sort key
without changing the firmware comparator too. See specs/sd-dictionary.md.

Usage:
    python3 build_dictionary.py --wndb /path/to/wordnet/dict --out /path/to/sd/dict
    python3 build_dictionary.py --selfcheck      # no download needed

Stdlib only.
"""
from __future__ import annotations

import argparse
import sys
from pathlib import Path

SEP = "\x1f"  # unit separator between senses on one headword line
POS_FILES = {"noun": "n", "verb": "v", "adj": "adj", "adv": "adv"}
POS_LABEL = {"n": "n", "v": "v", "adj": "adj", "adjs": "adj", "adv": "adv"}
MAX_LINE_BYTES = 4096  # firmware read-buffer cap; overflow senses dropped


def strip_gloss(gloss: str) -> str:
    """Keep the definition, drop WordNet example sentences (quoted segments)."""
    parts = [p.strip() for p in gloss.split(";")]
    defs = [p for p in parts if p and '"' not in p]
    return "; ".join(defs).strip() if defs else gloss.strip()


def parse_data_file(path: Path, pos_label: str, senses: dict[str, list[str]]) -> None:
    """Accumulate senses[headword] += ["<pos>. <def>", ...] from a data.* file."""
    with path.open(encoding="latin-1") as fh:  # WNDB is latin-1
        for line in fh:
            if line.startswith("  ") or "|" not in line:
                continue  # license header lines start with two spaces
            meta, gloss = line.split("|", 1)
            tokens = meta.split()
            # layout: offset lexfilenum ss_type w_cnt (word lex_id)... ...
            try:
                w_cnt = int(tokens[3], 16)
            except (IndexError, ValueError):
                continue
            words = [tokens[4 + 2 * i] for i in range(w_cnt)]
            definition = strip_gloss(gloss)
            if not definition:
                continue
            entry = f"{pos_label}. {definition}"
            for raw in words:
                if "_" in raw:  # skip collocations/phrases (out of scope)
                    continue
                head = raw.lower()
                if not head or not head[0].isalpha():
                    continue
                senses.setdefault(head, []).append(entry)


def parse_exc_file(path: Path, exc: dict[str, str]) -> None:
    """Accumulate exc[inflected] = lemma from a *.exc file (first base wins)."""
    if not path.exists():
        return
    with path.open(encoding="latin-1") as fh:
        for line in fh:
            fields = line.split()
            if len(fields) >= 2 and "_" not in fields[0]:
                exc.setdefault(fields[0].lower(), fields[1].lower())


def build(wndb: Path, out: Path) -> tuple[int, int]:
    senses: dict[str, list[str]] = {}
    exc: dict[str, str] = {}
    for name, label in POS_FILES.items():
        parse_data_file(wndb / f"data.{name}", label, senses)
        parse_exc_file(wndb / f"{name}.exc", exc)

    out.mkdir(parents=True, exist_ok=True)
    dict_lines = []
    for head in sorted(senses):  # str sort == UTF-8 byte sort for our data
        value = SEP.join(senses[head])
        line = f"{head}\t{value}"
        if len(line.encode("utf-8")) + 1 > MAX_LINE_BYTES:
            line = line.encode("utf-8")[: MAX_LINE_BYTES - 2].decode("utf-8", "ignore") + "…"
        dict_lines.append(line)
    (out / "en.dict").write_text("\n".join(dict_lines) + "\n", encoding="utf-8")

    exc_lines = [f"{k}\t{v}" for k, v in sorted(exc.items())]
    (out / "en.exc").write_text("\n".join(exc_lines) + "\n", encoding="utf-8")

    (out / "LICENSE.txt").write_text(
        "Dictionary data derived from WordNet / Open English WordNet.\n"
        "Licensed under CC-BY 4.0: https://creativecommons.org/licenses/by/4.0/\n",
        encoding="utf-8",
    )
    return len(dict_lines), len(exc_lines)


def _assert_byte_sorted(path: Path) -> None:
    prev = b""
    with path.open("rb") as fh:
        for raw in fh:
            head = raw.split(b"\t", 1)[0]
            assert head >= prev, f"not byte-sorted: {prev!r} > {head!r}"
            prev = head


def selfcheck() -> None:
    """Build from a tiny in-memory sample; assert sort order and lemmatization."""
    import tempfile

    sample = {
        "data.noun": (
            "  1 this is a license header line\n"
            "00001740 03 n 01 mouse 0 000 | small rodent; \"the mouse squeaked\"\n"
            "00001741 03 n 01 zebra 0 000 | striped african horse\n"
            "00001742 03 n 02 apple 0 fruit 0 000 | edible fruit; \"an apple a day\"\n"
        ),
        "data.verb": "00002000 29 v 01 run 0 000 | move fast on foot\n",
        "data.adj": "",
        "data.adv": "",
        "noun.exc": "mice mouse\napples apple\n",
        "verb.exc": "ran run\nrunning run\n",
        "adj.exc": "",
        "adv.exc": "",
    }
    with tempfile.TemporaryDirectory() as d:
        wndb = Path(d) / "dict"
        wndb.mkdir()
        for name, text in sample.items():
            (wndb / name).write_text(text, encoding="latin-1")
        out = Path(d) / "out"
        n_dict, n_exc = build(wndb, out)

        _assert_byte_sorted(out / "en.dict")

        entries = dict(
            line.split("\t", 1)
            for line in (out / "en.dict").read_text(encoding="utf-8").splitlines()
        )
        assert "mouse" in entries, "mouse missing"
        assert "small rodent" in entries["mouse"], entries["mouse"]
        # multi-word synset shares its gloss with both members
        assert "apple" in entries and "fruit" in entries, "shared-synset words missing"

        exc = dict(
            line.split("\t", 1)
            for line in (out / "en.exc").read_text(encoding="utf-8").splitlines()
        )
        assert exc["mice"] == "mouse", exc.get("mice")
        assert exc["running"] == "run", exc.get("running")

        assert n_dict == len(entries) and n_exc == len(exc)
    print("selfcheck OK: byte-sorted, glosses stripped, mice->mouse, running->run")


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--wndb", type=Path, help="WordNet dict/ dir (data.* + *.exc)")
    ap.add_argument("--out", type=Path, help="Output dir (SD /dict)")
    ap.add_argument("--selfcheck", action="store_true", help="Run built-in test and exit")
    args = ap.parse_args()

    if args.selfcheck:
        selfcheck()
        return 0
    if not args.wndb or not args.out:
        ap.error("--wndb and --out are required (or use --selfcheck)")
    if not (args.wndb / "data.noun").exists():
        ap.error(f"no data.noun in {args.wndb} — point --wndb at the WordNet dict/ dir")

    n_dict, n_exc = build(args.wndb, args.out)
    _assert_byte_sorted(args.out / "en.dict")
    size_mb = (args.out / "en.dict").stat().st_size / 1e6
    print(f"wrote {n_dict} headwords ({size_mb:.1f} MB) + {n_exc} exceptions to {args.out}")
    print("byte-sort verified. Copy the /dict folder to the SD card root.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
