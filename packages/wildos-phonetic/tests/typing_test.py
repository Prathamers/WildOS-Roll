#!/usr/bin/python3
"""Types everyday words the way people write them in English letters, through
Varnam itself, and checks the right word comes first.

    typing_test.py BUILD_DIR   (holds hi.vst, mr.vst, hi.learnings, mr.learnings)
"""

import ctypes
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile

build = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
if "VARNAM_VST_DIR" not in os.environ:
    # Varnam reads the environment this process was started with.
    home = tempfile.mkdtemp()
    code = subprocess.run([sys.executable, *sys.argv], env=dict(
        os.environ, XDG_DATA_HOME=home, VARNAM_VST_DIR=build, WILDOS_PHONETIC_DIR=build)).returncode
    shutil.rmtree(home)
    sys.exit(code)
own = os.path.join(os.environ["XDG_DATA_HOME"], "varnam", "learnings")
os.makedirs(own)
for language in ("hi", "mr"):
    shutil.copy(os.path.join(build, language + ".learnings"), os.path.join(own, language + ".vst.learnings"))


class Suggestion(ctypes.Structure):
    _fields_ = [("word", ctypes.c_char_p), ("weight", ctypes.c_int), ("learned_on", ctypes.c_int)]


varnam = ctypes.CDLL("libgovarnam.so.1")
varnam.varray_get.restype = ctypes.c_void_p
varnam.varray_get.argtypes = [ctypes.c_void_p, ctypes.c_int]
varnam.varray_length.argtypes = [ctypes.c_void_p]


def suggestions(handle, typed):
    """In the order fcitx5-varnam lists them with Wild OS's patch."""
    result = ctypes.POINTER(ctypes.c_void_p * 6)()
    assert varnam.varnam_transliterate_advanced(handle, 1, typed.encode(), ctypes.byref(result)) == 0
    found = []
    for part in (0, 5, 1, 3, 2, 4):
        for i in range(varnam.varray_length(result[0][part])):
            word = ctypes.cast(varnam.varray_get(result[0][part], i), ctypes.POINTER(Suggestion))[0].word.decode()
            if word not in found:
                found.append(word)
    return found


failed = 0
for language in ("hi", "mr"):
    handle = ctypes.c_int()
    assert varnam.varnam_init_from_id(language.encode(), ctypes.byref(handle)) == 0
    with open(os.path.join(here, language + ".txt"), encoding="utf-8") as lines:
        for line in lines:
            typed, *right = line.split()
            found = suggestions(handle, typed)
            if found[0] not in right:
                failed += 1
                print(f"{language}: {typed} gave {' '.join(found[:5])}, not {right[0]}")

    # Short words can be learned too.
    for word in {"hi": ("कल", "में", "जन", "किया"), "mr": ("मी", "करू", "कला", "जन")}[language]:
        assert varnam.varnam_learn(handle, word.encode(), 0) == 0, word

    # A word picked once comes first from then on, and clearing undoes it.
    typed, usual, picked = {"hi": ("kam", "काम", "कम"), "mr": ("vel", "वेळ", "वेल")}[language]
    assert varnam.varnam_learn(handle, picked.encode(), 0) == 0
    assert varnam.varnam_learn(handle, "ज़ोरबक्ष".encode(), 0) == 0
    assert suggestions(handle, typed)[0] == picked
    subprocess.run([sys.executable, os.path.join(here, "..", "phonetic-forget"), language], check=True)
    assert suggestions(handle, typed)[0] == usual, suggestions(handle, typed)[:3]
    varnam.varnam_close(handle)
    kept, fresh = (sorted(sqlite3.connect(path).execute("select * from words")) for path in
                   (os.path.join(own, language + ".vst.learnings"), os.path.join(build, language + ".learnings")))
    assert kept == fresh
    for name in os.listdir(own):
        with open(os.path.join(own, name), "rb") as f:
            assert "ोरबक्ष".encode() not in f.read(), name + " still holds a cleared word"

print("failed:", failed)
sys.exit(failed > 0)
