#!/usr/bin/env python3
"""Rebuild the desktop's pinyin table from public, permissively licensed data.

The input method needs two things a hand-written table cannot give: enough
words to be accurate, and a frequency order so the first candidate is the word
people meant.  Both come from MIT-licensed sources:

    onlychia/pinyin-data        (mozillazg/pinyin-data)     char -> readings
    onlychia/phrase-pinyin-data (mozillazg/phrase-pinyin-data)  word -> readings
    fxsjy/jieba                    word -> corpus frequency

The result is written to userland/polluxdesk/common/PolluxPinyinData.h, the
single table both dui's text controls and the compositor's input method use
(the compositor's copy is generated from it by scripts/gen-pinyin-table.py).

    python3 scripts/build-pinyin-dict.py --chars pinyin.txt \
        --phrases pinyin.txt --freq dict.txt

The three inputs are fetched from the upstream projects (all MIT):

    curl -L -o pinyin.txt  https://raw.githubusercontent.com/mozillazg/pinyin-data/master/pinyin.txt
    curl -L -o phrases.txt https://raw.githubusercontent.com/mozillazg/phrase-pinyin-data/master/pinyin.txt
    curl -L -o dict.txt    https://raw.githubusercontent.com/fxsjy/jieba/master/jieba/dict.txt

The curated entries already in the header are kept and stay in front of each
key, because they carry the desktop's own vocabulary (粘贴, 搜索, ...) and the
order the UI relies on.

The table is deliberately far larger than one screen of candidates: the input
method pages through them with + and - (and PageDown/PageUp), so a syllable
like "shi" can offer forty characters instead of nine.
"""

import argparse
import pathlib
import re
import sys
import unicodedata

ROOT = pathlib.Path(__file__).resolve().parent.parent
TARGET = ROOT / "userland/polluxdesk/common/PolluxPinyinData.h"
CURATED = ROOT / "userland/polluxdesk/common/pinyin-curated.txt"

MAX_BUFFER_KEY = 24          # matches the segmentation limit in both engines
# Candidates per key.  Single syllables get a deep list because that is where a
# Chinese IME needs it ("shi" has dozens of everyday characters); words are
# longer to type and need fewer, so they are kept shorter to leave room in the
# table for more words.
MAX_CANDIDATES_SINGLE = 40
MAX_CANDIDATES_WORD = 12
MAX_KEYS = 40000
MAX_CANDIDATE_BYTES = 24

TONE_MAP = str.maketrans({
    "ü": "v", "ǖ": "v", "ǘ": "v", "ǚ": "v", "ǜ": "v",
    "ń": "n", "ň": "n", "ǹ": "n", "ḿ": "m",
})


def toneless(syllable):
    """'zhōng' -> 'zhong', 'lǜ' -> 'lv'."""
    text = syllable.translate(TONE_MAP)
    text = unicodedata.normalize("NFD", text)
    text = "".join(ch for ch in text if not unicodedata.combining(ch))
    return text.lower()


def parse_curated(path):
    """pinyin-curated.txt -> ordered list of (key, candidates).

    It lives in its own file rather than in the generated header, so
    regenerating the table can never eat the hand-written vocabulary (and a
    mojibake bug in the generator cannot survive a second run)."""
    if not path.exists():
        return []
    entries = []
    for line in path.read_text(encoding="utf-8").splitlines():
        if "=" not in line or line.startswith("#"):
            continue
        key, values = line.split("=", 1)
        candidates = [c for c in values.split(" ") if c]
        if key.strip() and candidates:
            entries.append((key.strip(), candidates))
    return entries


def load_chars(path):
    """U+4E00: yī, yì  # 一  ->  [(pinyin list, char)]"""
    out = []
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            if line.startswith("#") or ":" not in line:
                continue
            left, rest = line.split(":", 1)
            comment = rest.split("#", 1)
            readings = comment[0].strip()
            if not readings:
                continue
            char = comment[1].strip() if len(comment) > 1 else ""
            if len(char) != 1:
                continue
            out.append(([toneless(r.strip()) for r in readings.split(",") if r.strip()],
                        char))
    return out


def load_phrases(path):
    """一丁不识: yī dīng bù shí -> [(key, word)]"""
    out = []
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            if line.startswith("#") or ":" not in line:
                continue
            word, readings = line.split(":", 1)
            word = word.strip()
            syllables = readings.strip().split()
            if not word or not syllables or len(word) > 6:
                continue
            key = "".join(toneless(s) for s in syllables)
            if not key or len(key) > MAX_BUFFER_KEY:
                continue
            out.append((key, word))
    return out


def load_freq(path):
    freq = {}
    with open(path, encoding="utf-8") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                freq[parts[0]] = int(parts[1])
            except ValueError:
                continue
    return freq


def compose_words(chars, phrases, freq):
    """Words the phrase data does not cover get their reading from the
    characters, which is what a reader does; the phrase data still wins for
    every word it knows, so polyphones keep their real pronunciation."""
    reading = {}
    for readings, char in chars:
        if char not in reading and readings:
            reading[char] = readings[0]
    known = {word for _, word in phrases}
    out = []
    for word in freq:
        if word in known or not (2 <= len(word) <= 4):
            continue
        if not all("\u4e00" <= ch <= "\u9fff" for ch in word):
            continue
        key = ""
        for ch in word:
            if ch not in reading:
                key = ""
                break
            key += reading[ch]
        if key and len(key) <= MAX_BUFFER_KEY:
            out.append((key, word))
    return out


def build(chars, phrases, freq):
    # key -> {word: weight}; single syllables are remembered separately because
    # segmentation cannot rebuild a word whose syllables are missing.
    table = {}
    syllables = set()
    for readings, char in chars:
        weight = freq.get(char, 0) * 4     # a character alone is common enough
        if weight <= 0:
            continue                        # rare glyphs are never a good candidate
        for key in readings:
            if 1 <= len(key) <= 6:
                syllables.add(key)
                bucket = table.setdefault(key, {})
                bucket[char] = max(weight, bucket.get(char, 0))
    for key, word in phrases:
        weight = freq.get(word, 0)
        if weight <= 0:
            continue
        bucket = table.setdefault(key, {})
        bucket[word] = max(weight, bucket.get(word, 0))
    for key, word in compose_words(chars, phrases, freq):
        bucket = table.setdefault(key, {})
        bucket[word] = max(freq[word], bucket.get(word, 0))
    return table, syllables


def curate(table, curated):
    for key, candidates in curated:
        bucket = table.setdefault(key, {})
        # Curated words must survive even without corpus weight.
        existing = max(bucket.values()) if bucket else 0
        for index, word in enumerate(candidates):
            bucket.setdefault(word, existing + 1000000 - index)
    return table


def render(table, syllables, curated_keys):
    def best(key):
        values = table[key]
        return max(values.values()) if values else 0

    ranked = sorted(table.keys(), key=best, reverse=True)
    keep = set(syllables)
    for key in ranked:
        if len(keep) >= MAX_KEYS:
            break
        keep.add(key)
    selected = sorted(keep)

    lines = []
    for key in selected:
        bucket = table[key]
        ordered = sorted(bucket.items(), key=lambda item: -item[1])
        limit = MAX_CANDIDATES_SINGLE if len(key) <= 4 else MAX_CANDIDATES_WORD
        words = []
        for word, _ in ordered:
            if len(word.encode()) <= MAX_CANDIDATE_BYTES and word not in words:
                words.append(word)
            if len(words) >= limit:
                break
        if words:
            lines.append(f"{key}={' '.join(words)}")
    return lines


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--chars", required=True, help="pinyin-data pinyin.txt")
    parser.add_argument("--phrases", required=True, help="phrase-pinyin-data pinyin.txt")
    parser.add_argument("--freq", required=True, help="jieba dict.txt")
    args = parser.parse_args()

    curated = parse_curated(CURATED)
    curated_keys = {key for key, _ in curated}
    table, syllables = build(load_chars(args.chars), load_phrases(args.phrases),
                             load_freq(args.freq))
    curate(table, curated)
    lines = render(table, syllables, curated_keys)

    body = "".join(f'    "{line}\\n"\n' for line in lines)
    header = f'''#pragma once

// Pinyin table for the PolluxOS input method (generated, do not edit by hand).
//
// One entry per line:
//
//     pinyin=candidate candidate candidate
//
// The first candidate is what Space commits and what a longer word built out of
// this syllable prefers.  Order is by corpus frequency, so 的 beats 得 and
// 是 beats 十.  Both single syllables (ni=你 尼 泥) and whole words (nihao=你好)
// live in the same table: the input method first looks for the longest exact
// match, then splits the buffer into syllables and joins their first
// candidates.  Keeping it embedded in the binary means the input method works
// in a development tree and in the installed image alike, with no data file to
// install.
//
// Generated by scripts/build-pinyin-dict.py from
//   mozillazg/pinyin-data, mozillazg/phrase-pinyin-data (MIT)
//   fxsjy/jieba dict.txt (MIT)
// and the desktop's own curated vocabulary.  When adding a UI word by hand,
// also make sure every syllable it contains exists on its own -- otherwise the
// word can never be reached by typing it syllable by syllable.

namespace pollux {{

inline constexpr const char* kPinyinTable =
{body};

}}  // namespace pollux
'''
    TARGET.write_text(header, encoding="utf-8")
    print(f"wrote {TARGET} ({len(lines)} keys, {sum(len(l.split('=')[1].split()) for l in lines)} candidates)")


if __name__ == "__main__":
    sys.exit(main())
