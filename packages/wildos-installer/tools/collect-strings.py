#!/usr/bin/env python3
"""Gathers the installer's texts that lupdate cannot find by itself.

  collect-strings.py               write strings/*.cpp
  collect-strings.py prefill LANG  copy Calamares' own translations of its own
                                   strings into i18n/wildos-installer_LANG.ts

tools/i18n.py extract runs both. The .cpp files are never compiled: they only
name each text and its context, with a note for translators, so that lupdate
puts them in the .ts files with everything else. They hold

  calamares.cpp  what our patches add to Calamares, the Calamares strings
                 Wild OS rewords (strings/en.ts), and the few more of its own
                 that people can meet
  scripts.cpp    the errors of our Python jobs, and check-computer's sentences
  desktop.cpp    the launcher's name and description

calamares.cpp needs Calamares' source, downloaded once into the user's cache
folder. It is left alone while the patches, en.ts and this script are the ones
it was made from.
"""
import ast
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tarfile
import urllib.request
import xml.etree.ElementTree as ET

PKG = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ROOT = os.path.dirname(os.path.dirname(PKG))
PATCHES = sorted(glob.glob(os.path.join(ROOT, 'build', 'patches', 'calamares', '*.patch')))
ENGLISH = os.path.join(PKG, 'strings', 'en.ts')

VERSION = '3.4.3'
SOURCE = f'https://deb.debian.org/debian/pool/main/c/calamares/calamares_{VERSION}.orig.tar.xz'
SOURCE_SHA256 = 'b62832265be9e1b80ab4a0851f28cae28ef6808ae6c4969c5ac0369f748f0c29'

# Calamares' own strings, unchanged, that Wild OS's installer can show: a
# failed install, a computer it refuses, and disks it cannot use. An entry
# ending in "..." gives only how the text begins; None means all of them.
SHOWN = {
    'Calamares::ViewManager': ['Installation Failed', 'Error'],
    'ProcessResult': None,
    'Config': ['This computer does not satisfy the minimum requirements for installing %1....'],
    'GeneralRequirements': [
        'There is not enough drive space. At least %1 GiB is required.',
        'The system does not have enough working memory. At least %1 GiB is required.',
        'The installer is not running with administrator rights.',
    ],
    'PartitionViewStep': ['Gathering system information\u2026'],
    'ChoicePage': [
        'This storage device already has an operating system on it, but the partition table...',
    ],
    'CreatePartitionJob': ['The installer failed to...'],
    'CreatePartitionTableJob': ['The installer failed to...'],
    'DeletePartitionJob': ['The installer failed to...'],
    'FormatPartitionJob': ['The installer failed to...'],
    'ResizePartitionJob': ['The installer failed to...'],
    'SetPartFlagsJob': ['The installer failed to...'],
    'ClearMountsJob': ['Cannot get list of...'],
    'ClearTempMountsJob': ['Cannot get list of...'],
}
# en.ts also rewords strings on widgets Wild OS never shows, because its own
# pages replace them. Of these contexts only the ones named are for translators.
REWORDED_SHOWN = {
    'EncryptWidget': [],
    'PartitionViewStep': ['There are no partitions to install on.'],
    'Calamares::ViewManager': ['Cancel Installation?', 'Do you really want to cancel the current install process?\n'
                               'The installer will quit and all changes will be lost.'],
}
# What a translator cannot tell from the text alone.
NOTES = {
    '%1 GB': 'A size. GB as people write it: Go in French, for instance.',
    '%1 MB': 'A size. MB as people write it: Mo in French, for instance.',
    '%1 is using %2 of its space': '%1 is the other system (Windows), %2 a size such as 120 GB.',
    '%1, %2': '%1 is the name of a disk, %2 its size.',
    '%1, %2. Nothing changes until you press Install.': '%1 is the name of a disk, %2 its size. Install is the button\'s '
                                                        'word, as in the footer.',
    '%1, encrypted': '%1 is a file system such as Btrfs.',
    '<b>Will erase: %1.</b>': '%1 is a list of partitions by name, such as "Windows (C:), Windows data".',
    'Encrypt': 'A switch, beside a partition.',
    'Erase and format': 'A switch, beside a partition.',
    'New': 'On a partition that this install will make.',
    'Keep as is': 'On a partition this install leaves alone.',
    'Other partition (%1)': '%1 is a file system such as ext4.',
    'Replace %1 with %2': '%1 is the other system (Windows), %2 is Wild OS.',
    'Swap': 'The disk space used when memory is full. What Linux calls swap in your language.',
    'This disk': 'Stands in for the name of a disk that has none.',
    'another system': 'Takes the place of a name such as Windows in "Install alongside %1", "Replace %1 with %2" and '
                      '"We found %1 on this computer".',
    "Don't use": 'A role for a partition: Wild OS leaves it out.',
    'Use for': 'The heading over a partition\'s roles: Wild OS system, Your files, Swap and so on.',
    'mounted at %1': '%1 is a folder such as /home.',
    'not formatted yet': 'Of a partition.',
}


def messages(path):
    for ctx in ET.parse(path).getroot().iter('context'):
        for msg in ctx.iter('message'):
            yield ctx.findtext('name'), msg.findtext('source') or '', msg.findtext('comment') or '', msg


def quote(text):
    return json.dumps(text, ensure_ascii=False)


def write(name, entries, stamp=''):
    """entries: (context, source, comment, note)"""
    out = ['// Generated by tools/collect-strings.py for translators. Not compiled.']
    if stamp:
        out.append(f'// {stamp}')
    # Without the semicolons lupdate keeps only the first note of a file.
    for context, source, comment, note in entries:
        out.append('')
        for line in note.split('\n') if note else []:
            out.append(f'//: {line}')
        plural = '_N' if '%n' in source else ''
        if comment:
            out.append(f'QT_TRANSLATE{plural}_NOOP3({quote(context)}, {quote(source)}, {quote(comment)});')
        else:
            out.append(f'QT_TRANSLATE{plural}_NOOP({quote(context)}, {quote(source)});')
    path = os.path.join(PKG, 'strings', name)
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        f.write('\n'.join(out) + '\n')
    print(f'strings/{name}: {len(entries)} strings')


def texts(node):
    """The sentences in a syntax tree node: one, or a list of them."""
    if isinstance(node, ast.Constant) and isinstance(node.value, str) and node.value:
        yield node.value
    elif isinstance(node, ast.List):
        for item in node.elts:
            yield from texts(item)


def scripts():
    out, seen = [], set()

    def add(context, source, note):
        if (context, source) not in seen:
            seen.add((context, source))
            out.append((context, source, '', note))

    for main in sorted(glob.glob(os.path.join(PKG, 'files', 'modules', '*', 'main.py'))):
        with open(main, encoding='utf-8') as f:
            tree = ast.parse(f.read())
        for node in ast.walk(tree):
            if isinstance(node, ast.Call) and getattr(node.func, 'id', '') == '_':
                for text in texts(node.args[0]):
                    note = 'Shown on the page of a failed install.'
                    if '{}' in text:
                        note += ' The first {} is a disk partition such as /dev/sda2, the second the ' \
                                "program's own error. Keep both, in this order."
                    add('install-job', text, note)

    with open(os.path.join(PKG, 'files', 'libexec', 'check-computer'), encoding='utf-8') as f:
        tree = ast.parse(f.read())
    notes = {'title': 'A result on the "Before we start" page, as a short title.',
             'detail': 'A result on the "Before we start" page, explained.',
             'steps': 'A step to follow in Windows. Name its buttons and settings as Windows does in your language.'}
    for node in ast.walk(tree):
        if isinstance(node, ast.Dict):
            for key, value in zip(node.keys, node.values):
                if isinstance(key, ast.Constant) and key.value in notes:
                    for text in texts(value):
                        add('check-computer', text, notes[key.value] + (' %1 is a number.' if '%1' in text else ''))
    return out


def desktop():
    notes = {'Name': 'The icon on the live desktop and in Start.', 'GenericName': 'What kind of app it is.',
             'Comment': 'The tooltip.', 'Keywords': 'Words that find it in search. Keep the semicolons, one after each word.'}
    out = []
    with open(os.path.join(PKG, 'files', 'install-wildos.desktop'), encoding='utf-8') as f:
        for line in f:
            key, _, value = line.rstrip('\n').partition('=')
            if key in notes:
                out.append(('install-wildos.desktop', value, '', notes[key]))
    return out


def stamp():
    h = hashlib.sha256()
    for path in [*PATCHES, ENGLISH, os.path.abspath(__file__)]:
        with open(path, 'rb') as f:
            h.update(f.read().replace(b'\r\n', b'\n'))
    return h.hexdigest()[:16]


def source():
    """Calamares' source as Debian ships it, without our patches."""
    cache = os.path.join(os.environ.get('XDG_CACHE_HOME') or os.path.expanduser('~/.cache'), 'wildos-i18n')
    tree = os.path.join(cache, f'calamares-{VERSION}')
    if not os.path.isdir(os.path.join(tree, 'lang')):
        os.makedirs(cache, exist_ok=True)
        archive = os.path.join(cache, f'calamares-{VERSION}.tar.xz')
        urllib.request.urlretrieve(SOURCE, archive)
        with open(archive, 'rb') as f:
            if hashlib.sha256(f.read()).hexdigest() != SOURCE_SHA256:
                sys.exit(f'{archive} is not the Calamares source expected')
        with tarfile.open(archive) as t:
            t.extractall(cache, filter='data')
    return tree


def patched(tree, key):
    """Calamares' code with our patches applied."""
    out = f'{tree}-{key}'
    if not os.path.isdir(out):
        # The headers too: lupdate reads the namespaces from them.
        shutil.copytree(os.path.join(tree, 'src'), os.path.join(out, 'src'))
        names = set()
        for patch in PATCHES:
            with open(patch, encoding='utf-8') as f:
                names.update(re.findall(r'^\+\+\+ b/(\S+)', f.read(), re.M))
        for name in names:
            target = os.path.join(out, name)
            os.makedirs(os.path.dirname(target), exist_ok=True)
            if os.path.exists(os.path.join(tree, name)):
                with open(os.path.join(tree, name), 'rb') as a, open(target, 'wb') as b:
                    b.write(a.read())
        for patch in PATCHES:
            subprocess.run(['patch', '-s', '-p1', '-i', patch], cwd=out, check=True)
    return out


def calamares(key):
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    import i18n
    tree = source()
    ours = patched(tree, key)
    # Against the code rather than calamares_en.ts, which is a little behind it.
    for folder in (tree, ours):
        i18n.lupdate(folder, ['-locations', 'none', 'src', '-ts', 'code.ts'])
    before = {(c, s, m) for c, s, m, _ in messages(os.path.join(tree, 'code.ts'))}

    upstream = {(c, s, m) for c, s, m, _ in messages(os.path.join(tree, 'lang', 'calamares_en.ts'))}
    entries = {}
    for context, text, comment, msg in messages(os.path.join(ours, 'code.ts')):
        if (context, text, comment) not in before:
            entries[context, text, comment] = NOTES.get(text, '')
    for context, text, comment, msg in messages(ENGLISH):
        if (context, text, comment) not in upstream:
            continue
        if text not in REWORDED_SHOWN.get(context, [text]):
            continue
        said = msg.findtext('translation')
        entries[context, text, comment] = '' if said == text else \
            f'Wild OS says "{said}" instead.\nTranslate that, not the text above.'
    for context, text, comment in sorted(upstream):
        wanted = SHOWN.get(context, [])
        if wanted is None or any(text == w or (w.endswith('...') and text.startswith(w[:-3])) for w in wanted):
            entries.setdefault((context, text, comment), '')
    return [(*k, note) for k, note in sorted(entries.items())]


def collect():
    write('scripts.cpp', scripts())
    write('desktop.cpp', desktop())
    key = stamp()
    path = os.path.join(PKG, 'strings', 'calamares.cpp')
    if os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            if key in f.read(400):
                return
    write('calamares.cpp', calamares(key), f'Made from {key}.')


# Where Calamares names a language differently from Wild OS's .ts files.
NAMES = {'cs': 'cs_CZ', 'fi': 'fi_FI', 'it': 'it_IT', 'pt': 'pt_PT', 'ta': 'ta_IN', 'tr': 'tr_TR'}


def prefill(lang):
    sys.path.insert(0, os.path.join(ROOT, 'tools'))
    import i18n
    path = os.path.join(source(), 'lang', f'calamares_{NAMES.get(lang, lang)}.ts')
    if not os.path.exists(path):
        return
    known = {(c, s, m): msg.find('translation') for c, s, m, msg in messages(path)}
    reworded = {(c, s, m) for c, s, m, msg in messages(ENGLISH) if msg.findtext('translation') != s}
    tree = i18n.load('wildos-installer', lang)
    count = 0
    for context, msg in i18n.messages(tree):
        key = (context, msg.findtext('source'), msg.findtext('comment') or '')
        given = known.get(key)
        if key in reworded or given is None or given.get('type') or not given.text:
            continue
        mine = msg.find('translation')
        if mine.get('type') == 'unfinished' and not mine.text:
            mine.attrib.pop('type')
            mine.text = given.text
            count += 1
    if count:
        i18n.write(tree, i18n.ts_path('wildos-installer', lang))
    print(f'wildos-installer {lang}: {count} taken from Calamares')


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == 'prefill':
        prefill(sys.argv[2])
    elif len(sys.argv) == 1:
        collect()
    else:
        sys.exit(__doc__)
