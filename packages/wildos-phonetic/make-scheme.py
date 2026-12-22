#!/usr/bin/python3
"""Writes the Varnam scheme Wild OS types Hindi or Marathi with.

    make-scheme.py hi|mr OUT.vst

Varnam's own Hindi and Marathi schemes expect its exact spelling (T for one
t, aa for every long a), so "pani" or "ladka" came out wrong. This one takes
words as people write them in English letters: each letter stands for every
letter it is commonly used for, and the word list picks the real word. Only
what the list doesn't know is spelled out from the first choice of each.
"""

import re
import sqlite3
import sys

VOWEL, CONSONANT, ANUSVARA, VISARGA, VIRAMA, PERIOD = 1, 2, 7, 8, 9, 13
ANYWHERE, AT_START, INSIDE, AT_END = 0, 1, 2, 3
H = "\u094d"
# Letter and dot apart, as Unicode's normal form and the word list have them.
Q, KH, G, Z, R, RH, F = (letter + "\u093c" for letter in "कखगजडढफ")
SIGNS = "ंँः"
# More than one plain letter, or one with a vowel sign.
SYLLABLES = re.compile("[क-ह]\u093c?[क-हा-ौ]")

lang, out = sys.argv[1:3]
marathi = lang == "mr"

symbols = {}


def add(kind, typed, value, matra="", first=False, likely=False, where=ANYWHERE):
    """first: spells words the list doesn't have. likely: offered for those
    as well. The others are only looked up in the list."""
    if kind == CONSONANT and len(typed) > 1 and where == ANYWHERE and SYLLABLES.search(value):
        # Varnam won't learn a word that is one entry here from end to end,
        # and कल is one ("kl"). Typing never asks for more than one letter
        # with AT_END, so leaving that out only affects learning.
        add(kind, typed, value, matra, first, likely, AT_START)
        add(kind, typed, value, matra, first, likely, INSIDE)
        return
    symbols.setdefault((typed, value, matra, where),
                       (kind, typed, value, matra, "", "", 1 if first else 2, 0, where, 0, 1 if likely else 0))


# typed: (likely letters, first choice first), (others to look up)
CONSONANTS = {
    "k": (["क"], [Q, "ख", "क्क"]), "kh": (["ख"], [KH, "क्ख"]), "q": (["क"], [Q]),
    "g": (["ग"], [G, "घ", "ज्ञ", "ग्ग"]), "gh": (["घ"], [G]),
    "c": (["क", "च"], ["स", "क्स"]), "ck": (["क"], ["क्क"]),
    "ch": (["च", "छ"], ["च्छ", "च्च"]), "chh": (["छ"], ["च्छ", "च्च"]),
    "cch": (["च्छ", "च्च"], ["छ"]), "chch": (["च्च", "च्छ"], []),
    "cchh": (["च्छ"], []), "chchh": (["च्छ"], []),
    "j": (["ज"], [Z, "झ", "ज्ज"]), "jh": (["झ"], []),
    "z": ([Z], ["ज", "झ"]), "zh": (["झ"], [Z]),
    "t": (["त", "ट"], ["थ", "ठ", "त्त", "ट्ट"]), "th": (["थ", "ठ"], ["त", "ट", "त्थ", "ठ्ठ"]),
    "tth": (["ट्ठ"], ["त्थ", "ठ", "ठ्ठ"]),
    "d": (["द", "ड"], [R, "ढ", "ध", "ड्ड"]), "dh": (["ध", "ढ"], [RH, "द्ध"]),
    "ddh": (["द्ध"], ["ड्ढ", "ध"]),
    "n": (["न"], ["ण", "ं", "ँ", "ञ", "ङ", "न्न"]),
    "p": (["प"], ["प्प"]), "ph": (["फ"], [F]), "f": (["फ"] if marathi else [F], ["फ", F]),
    "b": (["ब"], ["भ"]), "bh": (["भ"], []), "m": (["म"], ["ं", "म्म"]),
    "y": (["य"], []), "r": (["र"], [] if marathi else [R]), "rh": (["र्ह"], [RH]),
    "l": (["ल"], ["ळ", "ल्ल"] if marathi else ["ल्ल"]), "v": (["व"], []), "w": (["व"], []),
    "s": (["स"], ["श", "ष", "स्स"]), "sh": (["श"], ["ष"]), "h": (["ह"], ["ः"]),
    "ksh": (["क्ष"], []), "x": (["क्स"], ["क्ष"]),
    "gy": (["ज्ञ"], ["ग्य"]), "gn": (["ग्न"], ["ज्ञ", "गन", "गण"]), "jn": (["ज्ञ"], ["जन"]),
    "dny": (["ज्ञ"], []), "sch": (["स्क"], ["श"]),
    # Capitals, for people who know the exact spelling.
    "T": (["ट"], ["त"]), "Th": (["ठ"], ["थ"]), "D": (["ड"], [R, "द"]), "Dh": (["ढ"], [RH, "ध"]),
    "N": (["ण"], ["न", "ं"]), "L": (["ळ"], ["ल"]), "Sh": (["ष"], ["श"]),
    "R": (["र"] if marathi else [R], ["र"]),
}
if marathi:
    CONSONANTS["z"] = (["झ", Z], ["ज"])
    CONSONANTS["dn"] = (["द्न"], ["ज्ञ", "दन", "डण"])
# A doubled letter is that letter twice, or once.
for c in "bdgjklmnprstyvfz":
    first = CONSONANTS[c][0][0]
    others = [x + H + x for x in CONSONANTS[c][0][1:]] + CONSONANTS[c][0] + ["द्ध" if c == "d" else first]
    CONSONANTS.setdefault(c + c, ([first + H + first], others + ([R] if c in "dr" and not marathi else [])))
for c in "KGCJPFBMYVWSHZQX":
    CONSONANTS.setdefault(c, CONSONANTS[c.lower()])

# Pairs that are usually joined into one letter in words not in the list.
JOINED = [a + b for a in "k g j t d p b s sh kh gh dh bh th v f m h".split() for b in "ry"]
JOINED += "sw sv st sth sk sp sm sn sl shw shv kl pl bl gl fl tv tw dv dw ny ly kt pt tm hm".split()
NASAL = ["n" + b for b in "k kh g gh ch chh j jh t th d dh s sh".split()] + "mp mb mbh mph".split()


def letters(typed):
    likely, others = CONSONANTS[typed]
    return [(x, True) for x in likely] + [(x, False) for x in others]


def consonant(typed, values):
    for i, (value, likely) in enumerate(values):
        add(CONSONANT, typed, value, first=i == 0, likely=likely)
    # With no vowel after it, for the word list.
    for value, _ in values:
        if value[-1] not in SIGNS:
            add(CONSONANT, typed, value + H)


def halves(typed):
    size = 2 if typed[:2] in CONSONANTS and typed[2:] in CONSONANTS else 1
    return letters(typed[:size]), letters(typed[size:])


def joined(typed):
    a, b = halves(typed)
    a = [x for x in a if x[0] not in SIGNS]
    b = [y for y in b if y[0] not in SIGNS]
    return [(x + H + y, p and q) for x, p in a for y, q in b] + [(x + y, False) for x, _ in a for y, _ in b]


for typed in CONSONANTS:
    consonant(typed, letters(typed))
for typed in JOINED:
    if typed not in CONSONANTS:
        consonant(typed, joined(typed))
for typed in NASAL:
    b = letters(typed[1:])
    values = [("ं" + y, q) for y, q in b]
    values += [(x + H + y, False) for x in "नणञङम" for y, _ in b]
    values += [(x + y, False) for x in ("न", "ण", "ँ", "म", "") for y, _ in b]
    if typed == "ngh":
        values.append(("ंह", False))
    consonant(typed, values)

# "kripa" and, in Marathi, "krupa" are कृपा. A vowel right after is part of the
# same piece, or it would land on top of this one's sign.
AFTER_RI = {"": ("ि", "ी"), "i": ("ी",), "a": ("िया",), "e": ("िए", "िये"), "o": ("ियो", "िओ"), "u": ("िउ",)}
AFTER_RU = {"": ("ु", "ू"), "u": ("ू",), "a": ("ुआ", "ुवा"), "e": ("ुए",), "i": ("ुई",), "o": ("ुओ",)}
for c in ["", *"k g t d p b m n v s sh h dh bh gh".split()]:
    before = [x for x in letters(c) if x[0] not in SIGNS] if c else [("", True)]
    for r, after in (("ri", AFTER_RI), ("ru", AFTER_RU)):
        for vowel, signs in after.items():
            joint = H if c else ""
            values = [(x + joint + "र" + sign, p) for sign in signs for x, p in before]
            if not vowel:
                values += [(x + "\u0943", False) for x, _ in before]
            if c:
                values += [(x + "र" + sign, False) for sign in signs for x, _ in before]
            for i, (value, likely) in enumerate(values):
                add(CONSONANT, c + r + vowel, value, first=i == 0, likely=likely)
for r in ("ri", "ru"):
    add(CONSONANT, r, "ऋ")

# typed: (as a letter of its own, as a sign on a consonant, likely)
VOWELS = {
    "a": [("अ", "", True), ("आ", "ा", True), ("ऑ", "ॉ", False)],
    "aa": [("आ", "ा", True)],
    "i": [("इ", "ि", True), ("ई", "ी", True)],
    "ee": [("ई", "ी", True), ("इ", "ि", False)],
    "ii": [("ई", "ी", True), ("इ", "ि", False)],
    "u": [("उ", "ु", True), ("ऊ", "ू", True), ("अ", "", False), ("यू", "्यू", False)],
    "uu": [("ऊ", "ू", True), ("उ", "ु", False)],
    "oo": [("ऊ", "ू", True), ("उ", "ु", False)],
    "e": [("ए", "े", True), ("ऐ", "ै", False), ("ऍ", "ॅ", False), ("इ", "ि", False), ("अ", "", False)],
    "ai": [("ऐ", "ै", True), ("आई", "ाई", True), ("आइ", "ाइ", False), ("अई", "ई", False), ("आय", "ाय", False)],
    "ei": [("ऐ", "ै", True), ("ए", "े", False), ("एई", "ेई", False)],
    "aai": [("आई", "ाई", True), ("आइ", "ाइ", False), ("आय", "ाय", False)],
    "aee": [("आई", "ाई", True), ("अई", "ई", False)],
    "o": [("ओ", "ो", True), ("ऑ", "ॉ", True), ("औ", "ौ", False), ("अ", "", False)],
    "au": [("औ", "ौ", True), ("आउ", "ाउ", False), ("आऊ", "ाऊ", False), ("अउ", "उ", False), ("ऑ", "ॉ", False)],
    "ou": [("औ", "ौ", True), ("ओ", "ो", False), ("ऊ", "ू", False), ("आउ", "ाउ", False)],
    "ao": [("आओ", "ाओ", True), ("आव", "ाव", False)],
    "ae": [("आए", "ाए", True), ("ऍ", "ॅ", False)],
    "ea": [("ई", "ी", True), ("ए", "े", False), ("इया", "िया", False)],
}
if marathi:
    VOWELS["a"].insert(2, ("ऍ", "ॅ", False))
    VOWELS["ai"] += [("ऍ", "ॅ", False)]
    VOWELS["au"] += [("अऊ", "ऊ", False)]
# Every other vowel after a vowel is a letter of its own.
ALONE = {"a": ["या", "आ", "य"], "aa": ["या", "आ"], "i": ["ई", "इ"], "ee": ["ई"], "e": ["ए", "ये"], "o": ["ओ", "यो"], "u": ["उ", "ऊ"], "oo": ["ऊ"]}
for a in ("a", "aa", "i", "ee", "u", "oo", "e", "o", "ai", "au"):
    for b, after in ALONE.items():
        typed = a + b
        if typed not in VOWELS and "aaa" not in typed and "eee" not in typed and "ooo" not in typed:
            VOWELS[typed] = [(x + y, s + y, i == 0 and j == 0) for i, (x, s, _) in enumerate(VOWELS[a]) for j, y in enumerate(after)]
# At the end of a word the long one is far more usual, and people leave out
# the n that marks a nasal vowel ("nahi" for नहीं).
LAST = {
    "a": [("आ", "ा", True), ("अ", "", True)],
    "i": [("ई", "ी", True), ("इ", "ि", True), ("ईं", "ीं", False)],
    "u": [("ऊ", "ू", True), ("उ", "ु", True), ("ऊँ", "ूँ", False), ("ऊं", "ूं", False)],
    "e": [("ए", "े", True), ("ऐ", "ै", False), ("एं", "ें", False)],
    "o": [("ओ", "ो", True), ("ओं", "ों", False), ("ऑ", "ॉ", False)],
}
if marathi:
    LAST["e"][1:2] = []
    LAST["i"][2:] = []
for typed, values in VOWELS.items():
    for where in ((AT_START, INSIDE) if typed in LAST else (ANYWHERE,)):
        for i, (letter, sign, likely) in enumerate(values):
            add(VOWEL, typed, letter, sign, first=i == 0, likely=likely, where=where)
for typed, values in LAST.items():
    for i, (letter, sign, likely) in enumerate(values):
        add(VOWEL, typed, letter, sign, first=i == 0, likely=likely, where=AT_END)
for capital, small in (("A", "aa"), ("I", "ee"), ("U", "oo"), ("E", "e"), ("O", "o")):
    for i, (letter, sign, likely) in enumerate(VOWELS[small]):
        add(VOWEL, capital, letter, sign, first=i == 0, likely=likely)
# "ye" is ये or ए, and a last y is often ी ("company").
for i, value in enumerate(("ये", "ए", "यै", "य")):
    add(CONSONANT, "ye", value, first=i == 0)
add(CONSONANT, "y", "ी", where=AT_END)
# "office", "police".
for i, value in enumerate(("से", "स", "के", "चे")):
    add(CONSONANT, "ce", value, first=i == 0)

add(VIRAMA, "~", H, first=True)
add(PERIOD, "|", "।", first=True)
# Never typed: Varnam takes a word apart by these when it learns it.
for value in "ािीुूृेैोौॅॉ":
    add(VOWEL, "_" + value, value)
for value in "ंँ":
    add(ANUSVARA, "_" + value, value)
add(VISARGA, "_h", "ः")

db = sqlite3.connect(out)
db.executescript("""
    create table metadata (key text unique, value text);
    create table symbols (id integer primary key autoincrement, type integer, pattern text, value1 text, value2 text,
        value3 text, tag text, match_type integer, priority integer default 0, accept_condition integer,
        flags integer default 0, weight integer);
""")
db.executemany("insert into symbols (type, pattern, value1, value2, value3, tag, match_type, priority,"
               " accept_condition, flags, weight) values (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)", symbols.values())
db.executescript("""
    create index index_pattern on symbols (pattern);
    create index index_value1 on symbols (value1);
    create index index_value2 on symbols (value2);
""")
db.executemany("insert into metadata values (?, ?)", [
    ("lang-code", lang), ("scheme-id", lang), ("scheme-display-name", "Marathi" if marathi else "Hindi"),
    ("scheme-author", "Wild OS"), ("scheme-compiled-date", ""), ("scheme-stable", "1")])
db.commit()
