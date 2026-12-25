#!/usr/bin/env python3
"""Writes data/languages.tsv: for each language, the LibreOffice
language pack and dictionaries libexec/office-language fetches.

    tools/gen-languages.py PACKAGES... > data/languages.tsv

PACKAGES are apt's package indexes for forky and forky-security
(/var/lib/apt/lists/*_Packages). Run it again when Debian gains a language.
"""
import re
import sys

SUPPORTED = "/usr/share/i18n/SUPPORTED"

# The country a bare language code stands for where it isn't the code itself
# in capitals (de is de_DE). UiLanguage in src/uilanguage.h uses the locale.
HOME = {
    "am": "ET", "ar": "EG", "as": "IN", "be": "BY", "bn": "BD", "br": "FR", "bs": "BA", "ca": "ES", "cs": "CZ",
    "cy": "GB", "da": "DK", "dz": "BT", "el": "GR", "et": "EE", "eu": "ES", "fa": "IR", "fil": "PH", "ga": "IE",
    "gd": "GB", "gl": "ES", "gu": "IN", "he": "IL", "hi": "IN", "hy": "AM", "ja": "JP", "ka": "GE", "kk": "KZ",
    "km": "KH", "kn": "IN", "ko": "KR", "ml": "IN", "mr": "IN", "nb": "NO", "ne": "NP", "nn": "NO", "oc": "FR",
    "or": "IN", "si": "LK", "sl": "SI", "sr": "RS", "sv": "SE", "ta": "IN", "te": "IN", "tg": "TJ", "tl": "PH",
    "ug": "CN", "uk": "UA", "vi": "VN", "af": "ZA", "xh": "ZA", "zu": "ZA",
}

# Where Debian's package names don't follow the language code, and the locale
# LibreOffice knows such a language by.
PACK = {"fil": "tl"}
LOCALE = {"fil": "tl_PH.UTF-8"}
DICTIONARY = {"nb": "no", "nn": "no", "fil": "tl"}

# Countries with a pack or dictionaries of their own, or whose language is
# written as in another country than the bare code's.
COUNTRIES = {
    "en_AU": "en-gb", "en_CA": "en-gb", "en_NZ": "en-gb", "en_ZA": "en-za",
    "de_AT": "de", "de_CH": "de", "pt_BR": "pt-br",
    "zh_CN": "zh-cn", "zh_SG": "zh-cn", "zh_TW": "zh-tw", "zh_HK": "zh-tw", "zh_MO": "zh-tw", "pa_IN": "pa-in",
}


def packages(paths):
    names = set()
    for path in paths:
        with open(path, encoding="utf-8") as f:
            names.update(re.findall(r"^Package: ((?:libreoffice-l10n|hunspell|myspell|hyphen|mythes)-\S+)$", f.read(), re.M))
    return names


def dictionaries(names, language, country):
    """One spelling, one hyphenation and one thesaurus package at most."""
    name = DICTIONARY.get(language, language)
    found = []
    for kinds in (("hunspell", "myspell"), ("hyphen",), ("mythes",)):
        # Debian ships en-us and en-gb separately; Wild OS has both already.
        wanted = [f"{k}-{name}-{country.lower()}" for k in kinds]
        if language != "en":
            wanted += [f"{k}-{name}" for k in kinds] + [f"{k}-{name}-{name}" for k in kinds]
        # hunspell-fr only picks one of three spellings of French; this is
        # the one Debian puts first.
        if language == "fr" and "hunspell" in kinds:
            wanted = ["hunspell-fr-classical"]
        found += [w for w in wanted if w in names][:1]
    return found


def tag(pack):
    language, _, country = pack.partition("-")
    return f"{language}-{country.upper()}" if country else language


def main():
    names = packages(sys.argv[1:])
    with open(SUPPORTED, encoding="utf-8") as f:
        locales = {line.split()[0] for line in f if line.endswith(" UTF-8\n")}
    rows = {}
    for package in names:
        if not package.startswith("libreoffice-l10n-"):
            continue
        language = package.removeprefix("libreoffice-l10n-")
        if "-" not in language:
            rows[language] = language
    for code, pack in PACK.items():
        rows[code] = pack
    rows.update(COUNTRIES)

    print("# language\tlocale\tLibreOffice's name\tpackages (tools/gen-languages.py)")
    for code, pack in sorted(rows.items()):
        language, _, country = code.partition("_")
        country = country or HOME.get(language, language.upper())
        locale = next((l for l in (f"{language}_{country}.UTF-8", f"{language}_{country}") if l in locales), "")
        locale = LOCALE.get(code, locale)
        if not locale or f"libreoffice-l10n-{pack}" not in names:
            continue
        wanted = [f"libreoffice-l10n-{pack}"] + dictionaries(names, language, country)
        print(f"{code}\t{locale}\t{tag(pack)}\t{' '.join(wanted)}")


if __name__ == "__main__":
    main()
