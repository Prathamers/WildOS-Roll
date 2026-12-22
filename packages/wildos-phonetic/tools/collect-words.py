#!/usr/bin/python3
"""Makes words/hi.txt and words/mr.txt again from their sources. Run by hand
when the lists need refreshing, never during a build.

    collect-words.py hi|mr SOURCES > words/LANG.txt

SOURCES holds, all fetched beforehand:
    hiwiki.xml.bz2, mrwiki.xml.bz2   Wikipedia articles, dumps.wikimedia.org
    hin.tsv.bz2, mar.tsv.bz2         Tatoeba sentences, downloads.tatoeba.org
    hi_full.txt                      Hindi film subtitle word counts, from
                                     github.com/hermitdave/FrequencyWords
    hin.zip, mar.zip                 Aksharantar (huggingface.co/datasets/
                                     ai4bharat/Aksharantar), only its pairs
                                     from Google's Dakshina dataset
"""

import bz2
import collections
import html
import json
import os
import re
import sys
import unicodedata
import zipfile

KEEP = 60000
# Everyday sentences count for more than their share of the text: an
# encyclopedia hardly ever says hello, tomorrow or thank you.
EVERYDAY = 3
WORD = re.compile("[\u0900-\u0963\u0970-\u097f\u200c\u200d]+")


def usable(word):
    return ("\u0904" <= word[0] <= "\u0939" and word[-1] != "\u094d"
            and not re.search("[\u0951-\u0957\u0964-\u0970\u200c\u200d]", word))


def words(text):
    for word in WORD.findall(unicodedata.normalize("NFC", text)):
        word = word.strip("\u200c\u200d")
        if word and usable(word):
            yield word


language, sources = sys.argv[1:3]
three = {"hi": "hin", "mr": "mar"}[language]

written = collections.Counter()
inside = False
with bz2.open(os.path.join(sources, language + "wiki.xml.bz2"), "rt", encoding="utf-8", errors="ignore") as dump:
    for line in dump:
        inside = inside or "<text" in line
        if inside and line.lstrip()[:1] not in tuple("|{!"):
            written.update(words(re.sub(r"\[\[(?:[^\]|]*\|)?([^\]|]*)\]\]", r"\1", html.unescape(line))))
        if "</text" in line:
            inside = False
spoken = collections.Counter()
with bz2.open(os.path.join(sources, three + ".tsv.bz2"), "rt", encoding="utf-8") as sentences:
    for line in sentences:
        spoken.update(words(line))
if language == "hi":
    with open(os.path.join(sources, "hi_full.txt"), encoding="utf-8") as counts:
        for line in counts:
            text, count = line.split()
            for word in words(text):
                spoken[word] += int(count)

written = {w: n for w, n in written.items() if n > 2}
spoken = {w: n for w, n in spoken.items() if n > 1}
all_written, all_spoken = sum(written.values()), sum(spoken.values())
share = {w: written.get(w, 0) / all_written + EVERYDAY * spoken.get(w, 0) / all_spoken for w in written.keys() | spoken.keys()}
best = sorted(share, key=lambda w: (-share[w], w))[:KEEP]

spellings = collections.defaultdict(set)
with zipfile.ZipFile(os.path.join(sources, three + ".zip")) as pairs:
    for part in ("train", "valid", "test"):
        with pairs.open(f"{three}_{part}.json") as lines:
            for line in lines:
                pair = json.loads(line)
                typed = pair["english word"].lower()
                if pair["source"] == "Dakshina" and re.fullmatch("[a-z]+", typed):
                    spellings[unicodedata.normalize("NFC", pair["native word"])].add(typed)

with open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "words", "english.txt"), encoding="utf-8") as lines:
    for line in lines:
        if not line.startswith("#"):
            typed, *spelled = line.split()
            for word in spelled:
                spellings[word].add(typed)

for word in best:
    print(word, max(1, round(share[word] * 1e7)), *sorted(spellings.get(word, ())))
