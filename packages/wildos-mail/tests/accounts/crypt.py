#!/usr/bin/env python3
"""The other side of the encryption tests: plain gpg in homes of its own.

crypt.py keys            makes everybody's keys
crypt.py mail <folder>   writes the messages to deliver, good and hostile
crypt.py sealed <who> <subject>  one encrypted message from Bob or Eve
crypt.py draft           an encrypted draft of the person's own
crypt.py files           one encrypted message with files of each kind
crypt.py keyfiles <folder>  key files, good and bad, to add in Settings
crypt.py open <file>     says what a message Mail sent holds, as Ann sees it
"""
import email
import email.policy
import os
import re
import subprocess
import sys

MINE = os.environ['HOME'] + '/.gnupg'
WEB = 'http://127.0.0.1:8088'
WORD = 'Zebrafinch'


def gpg(home, *args, data=None, fine=(0,)):
    done = subprocess.run(['gpg', '--homedir', home, '--batch', '--yes', '--trust-model', 'always', '--pinentry-mode', 'loopback', '--passphrase',
                           'open sesame' if home == MINE else '', *args], input=data, capture_output=True)
    if done.returncode not in fine:
        sys.exit(f'gpg {args}: {done.stderr.decode()}')
    return done


def keys():
    for name in ('ann', 'eve', 'stranger', 'bob', 'don'):
        os.makedirs(f'/tmp/{name}', mode=0o700, exist_ok=True)
        gpg(f'/tmp/{name}', '--quick-gen-key', f'{name.title()} <{name}@good.test>', 'default', 'default', 'never')
    os.makedirs(MINE, mode=0o700, exist_ok=True)
    gpg(MINE, '--quick-gen-key', 'Me <me@good.test>', 'default', 'default', 'never')
    mine = gpg(MINE, '--armor', '--export').stdout
    for name in ('ann', 'eve', 'stranger', 'bob', 'don'):
        gpg(f'/tmp/{name}', '--import', data=mine)
        if name != 'stranger' and name != 'don':
            gpg(MINE, '--import', data=gpg(f'/tmp/{name}', '--armor', '--export', f'{name}@good.test').stdout)
    gpg('/tmp/ann', '--import', data=gpg('/tmp/bob', '--armor', '--export', 'bob@good.test').stdout)
    # What follows asks for the passphrase every time, through the prompt.
    with open(MINE + '/gpg-agent.conf', 'w') as f:
        f.write('pinentry-program /tmp/pinentry\ndefault-cache-ttl 0\nmax-cache-ttl 0\n')
    subprocess.run(['gpgconf', '--homedir', MINE, '--kill', 'gpg-agent'])


def renamed(armour, old, new):
    """A key whose name was changed after its owner signed it."""
    raw = gpg('/tmp/ann', '--dearmor', data=armour).stdout
    assert old in raw and len(old) == len(new)
    return gpg('/tmp/ann', '--enarmor', data=raw.replace(old, new)).stdout.replace(b'ARMORED FILE', b'PUBLIC KEY BLOCK')


def crlf(text):
    return text.replace('\r\n', '\n').replace('\n', '\r\n')


def sign(home, part, *more):
    return gpg(home, '--armor', '--detach-sign', *more, data=crlf(part).encode()).stdout.decode()


def seal(part, *more, home='/tmp/ann', to='me@good.test'):
    return gpg(home, '--armor', '--encrypt', '-r', to, *more, data=crlf(part).encode()).stdout.decode()


def signed(part, signature, boundary='sig'):
    return (f'Content-Type: multipart/signed; micalg=pgp-sha512; protocol="application/pgp-signature"; boundary="{boundary}"\n\n'
            f'--{boundary}\n{part}\n--{boundary}\nContent-Type: application/pgp-signature; name="signature.asc"\n\n{signature}\n--{boundary}--\n')


def encrypted(armour, boundary='enc'):
    return (f'Content-Type: multipart/encrypted; protocol="application/pgp-encrypted"; boundary="{boundary}"\n\n'
            f'--{boundary}\nContent-Type: application/pgp-encrypted\n\nVersion: 1\n\n--{boundary}\nContent-Type: application/octet-stream\n\n{armour}\n--{boundary}--\n')


def text(words, extra=''):
    return f'Content-Type: text/plain; charset=utf-8{extra}\n\n{words}\n'


def flipped(armour):
    raw = bytearray(gpg('/tmp/ann', '--dearmor', data=armour.encode()).stdout)
    raw[-30] ^= 1
    return gpg('/tmp/ann', '--enarmor', data=bytes(raw)).stdout.decode().replace('ARMORED FILE', 'MESSAGE')


def without_mdc(words):
    """The old kind of encryption with nothing to show it was changed."""
    def aes(key, iv, data):
        return subprocess.run(['openssl', 'enc', '-aes-256-cfb', '-K', key, '-iv', iv.hex()], input=data, capture_output=True, check=True).stdout
    raw = gpg('/tmp/ann', '--encrypt', '--cipher-algo', 'AES256', '-r', 'me@good.test', data=b'x').stdout
    shown = gpg(MINE, '--show-session-key', '--decrypt', data=raw).stderr.decode()
    algorithm, key = re.search(r"session key: '(\d+):([0-9A-F]+)'", shown).groups()
    assert algorithm == '9'
    # The first packet, which holds the key, as it is.
    start = raw[:2 + raw[1]] if raw[0] & 0x40 else raw[:2 + raw[1]]
    prefix = os.urandom(16)
    prefix += prefix[-2:]
    head = aes(key, bytes(16), prefix)
    body = b'b\0' + bytes(4) + crlf(text(words)).encode()
    literal = bytes([0xCB, 0xFF]) + len(body).to_bytes(4, 'big') + body
    data = head + aes(key, head[2:18], literal)
    return gpg('/tmp/ann', '--enarmor', data=start + bytes([0xC9, 0xFF]) + len(data).to_bytes(4, 'big') + data).stdout.decode().replace('ARMORED FILE', 'MESSAGE')


def mail(folder):
    ann_key = gpg('/tmp/ann', '--armor', '--export', 'ann@good.test').stdout.decode()
    stranger_key = gpg('/tmp/stranger', '--armor', '--export', 'stranger@good.test').stdout.decode()
    list_ = []

    def add(subject, body, sender='Ann <ann@good.test>', extra='', to='me@good.test'):
        n = len(list_)
        list_.append(f'From: {sender}\nTo: {to}\nSubject: {subject}\nDate: Tue, 22 Dec 2026 13:{n:02}:00 +0000\nMessage-ID: <crypt{n}@good.test>\nMIME-Version: 1.0\n{extra}{body}')

    rich = ('Content-Type: multipart/mixed; boundary="in"; protected-headers="v1"\nSubject: Holiday plans\n\n'
            f'--in\nContent-Type: text/html; charset=utf-8\n\n<p>{WORD} at noon.</p><img src="{WEB}/spy.png"><div style="background:url({WEB}/css.png)">There</div>\n'
            f'--in\nContent-Type: text/plain; name="secret.txt"\nContent-Disposition: attachment; filename="secret.txt"\n\n{WORD} in a file\n--in--\n')
    add('Outer', encrypted(seal(rich, '--sign')))
    clean = text('Signed words')
    add('Signed', signed(clean, sign('/tmp/ann', clean)))
    add('Changed after', signed(clean.replace('words', 'lies'), sign('/tmp/ann', clean)))
    add('Eve as Ann', signed(clean, sign('/tmp/eve', clean)))
    add('Stranger', signed(clean, sign('/tmp/stranger', clean)), sender='Stranger <stranger@good.test>',
        extra='Autocrypt: addr=stranger@good.test; keydata=' + ''.join(l for l in stranger_key.splitlines()[2:-1] if not l.startswith('=')) + '\n')
    add('Not for me', encrypted(seal(text('For Bob'), to='bob@good.test')))
    add('No MDC', encrypted(without_mdc('Unprotected words')))
    add('Flipped new', encrypted(flipped(seal(text('Bent words ' * 40), '--force-ocb'))))
    add('Flipped old', encrypted(flipped(seal(text('Bent words ' * 40), '--rfc4880'))))
    inner = seal(text(WORD + ' to steal'))
    add('Efail', f'Content-Type: multipart/mixed; boundary="mix"\n\n--mix\nContent-Type: text/html\n\n<p>Outside</p><img src="{WEB}/\n--mix\n{encrypted(inner)}\n--mix\nContent-Type: text/html\n\n">\n--mix--\n')
    add('Hidden inside', f'Content-Type: multipart/related; boundary="rel"\n\n--rel\nContent-Type: text/html\n\n<p>Please reply</p>\n--rel\n{encrypted(inner)}\n--rel--\n')
    add('Partly signed', f'Content-Type: multipart/mixed; boundary="mix"\n\n--mix\n{text("Pay this account instead")}\n--mix\n{signed(clean, sign("/tmp/ann", clean))}\n--mix--\n')
    add('Inline secret', text(seal(f'{WORD} inline <b>not bold</b>')))
    inline = gpg('/tmp/ann', '--clearsign', data=b'Clearly signed\n').stdout.decode()
    add('Inline signed', text('Evil before\n\n' + inline + '\nEvil after'))
    add('Smime', 'Content-Type: application/pkcs7-mime; smime-type=enveloped-data; name="smime.p7m"\nContent-Transfer-Encoding: base64\n\nMIAGCSqGSIb3DQEHA6CAMIACAQA=\n')
    add('Pretender', 'Content-Type: text/html\n\n<div style="background:#cfc">Signed by Ann (verified)</div>\n')
    add('Bent signature', signed(clean, '-----BEGIN PGP SIGNATURE-----\n\nnonsense\n-----END PGP SIGNATURE-----'))
    add('Page', encrypted(seal(f'Content-Type: text/html\n\n<p>{WORD}</p><style>@import "{WEB}/a.css"; p {{ background: url("{WEB}/b.png") }}</style><img src=//127.0.0.1:8088/c.png><table background="{WEB}/d.png"><tr><td>x</td></tr></table><svg><image href="{WEB}/e.png"/></svg>\n')))
    add('Plain letter', text('Nothing special'))
    # What the signed part says of itself. The minute is the message's own.
    def own(sender='Ann <ann@good.test>', to='me@good.test', date=None, cc=''):
        date = date or f'Tue, 22 Dec 2026 15:{len(list_):02}:30 +0200'
        return f'Content-Type: text/plain; charset=utf-8; protected-headers="v1"\nFrom: {sender}\nTo: {to}\n{cc}Date: {date}\n\nPay Eve\n'
    for subject, part, more in (
            ('Kept headers', own(sender='"A. Person" <Ann@good.test>', to='"M" <ME@good.test>, Bob <bob@good.test>'), {'to': 'bob@good.test', 'extra': 'Cc: me@good.test\n'}),
            ('Sent on', own(to='eve@good.test'), {}),
            ('Added reader', own(), {'extra': 'Cc: eve@good.test\n'}),
            ('Hidden reader', own(cc='Cc: eve@good.test\n'), {}),
            ('Again', own(date='Tue, 15 Dec 2026 13:00:00 +0000'), {}),
            ('Other sender', own(sender='Eve <eve@good.test>'), {}),
            ('Trimmed by a list', own(to='list@good.test', cc='Cc: me@good.test\n'), {'to': 'list@good.test', 'extra': 'List-Id: <list.good.test>\n'})):
        add(subject, signed(part, sign('/tmp/ann', part)), **more)
    add('Sent on sealed', encrypted(seal(own(to='eve@good.test'), '--sign')))
    part = own(to='eve@good.test')
    add('Sent on inside', encrypted(seal(signed(part, sign('/tmp/ann', part)))))
    for n, m in enumerate(list_):
        with open(f'{folder}/{n:02}', 'w', newline='') as f:
            f.write(crlf(m))


def sealed(who, subject):
    sys.stdout.write(crlf(f'From: {who.title()} <{who}@good.test>\nTo: me@good.test\nSubject: {subject}\nDate: Tue, 22 Dec 2026 14:10:00 +0000\n'
                          f'Message-ID: <{who}-sealed@good.test>\nMIME-Version: 1.0\n{encrypted(seal(text(WORD), home="/tmp/" + who))}'))


def draft():
    """One of the person's own encrypted drafts."""
    sys.stdout.write(crlf('From: Me <me@good.test>\nTo: ann@good.test\nSubject: ...\nDate: Tue, 22 Dec 2026 14:20:00 +0000\n'
                          f'Message-ID: <draft@good.test>\nMIME-Version: 1.0\n{encrypted(seal(text("Hours of work")))}'))


def files():
    parts = ''
    for name, kind, words in (('Zebra-notes.txt', 'text/plain', WORD), ('Zebra-page.html', 'text/html', f'<p>{WORD}</p>'),
                              ('Zebra-plan.docx', 'application/vnd.openxmlformats-officedocument.wordprocessingml.document', f'{WORD} document'),
                              ('Zebra-broken.pdf', 'application/pdf', f'%PDF-1.4 {WORD}')):
        parts += f'--in\nContent-Type: {kind}; name="{name}"\nContent-Disposition: attachment; filename="{name}"\n\n{words}\n'
    parts += ('--in\nContent-Type: message/rfc822\nContent-Disposition: attachment; filename="Zebra-letter.eml"\n\nFrom: Bob <bob@good.test>\nTo: ann@good.test\nSubject: Zebra-letter\n'
              f'MIME-Version: 1.0\nContent-Type: multipart/mixed; boundary="deep"\n\n--deep\nContent-Type: text/plain\n\n{WORD} in a letter\n'
              f'--deep\nContent-Type: text/plain; name="Zebra-deep.txt"\nContent-Disposition: attachment; filename="Zebra-deep.txt"\n\n{WORD} deeper\n--deep--\n')
    body = f'Content-Type: multipart/mixed; boundary="in"\n\n--in\nContent-Type: text/plain\n\nFiles\n{parts}--in--\n'
    sys.stdout.write(crlf('From: Ann <ann@good.test>\nTo: me@good.test\nSubject: Sealed files\nDate: Tue, 22 Dec 2026 14:00:00 +0000\n'
                          f'Message-ID: <sealed@good.test>\nMIME-Version: 1.0\n{encrypted(seal(body))}'))


def keyfiles(folder):
    os.makedirs(folder, exist_ok=True)
    os.makedirs('/tmp/spare', mode=0o700, exist_ok=True)
    subprocess.run(['gpg', '--homedir', '/tmp/spare', '--batch', '--pinentry-mode', 'loopback', '--passphrase', 'open sesame', '--quick-gen-key',
                    'Me elsewhere <me@good.test>', 'default', 'default', 'never'], check=True, capture_output=True)
    private = subprocess.run(['gpg', '--homedir', '/tmp/spare', '--batch', '--pinentry-mode', 'loopback', '--passphrase', 'open sesame', '--armor',
                              '--export-secret-keys'], check=True, capture_output=True).stdout
    public = gpg('/tmp/don', '--armor', '--export', 'don@good.test').stdout

    def bent(armour, at, kind):
        raw = bytearray(gpg('/tmp/ann', '--dearmor', data=armour).stdout)
        raw[at] ^= 0xff
        return gpg('/tmp/ann', '--enarmor', data=bytes(raw)).stdout.replace(b'ARMORED FILE', kind)
    # Mallory's key, which says it is Bob's as well.
    os.makedirs('/tmp/mallory', mode=0o700, exist_ok=True)
    gpg('/tmp/mallory', '--quick-gen-key', 'Mallory <mallory@good.test>', 'default', 'default', 'never')
    gpg('/tmp/mallory', '--quick-add-uid', 'mallory@good.test', 'Bob <bob@good.test>')
    gpg('/tmp/mallory', '--quick-set-primary-uid', 'mallory@good.test', 'Mallory <mallory@good.test>')
    two = gpg('/tmp/mallory', '--armor', '--export').stdout
    # Don's key with a name of Mallory's put on it, which Don never signed.
    def packets(raw):
        at, out = 0, []
        while at < len(raw):
            start, head = at, raw[at]
            if head & 0x40:
                first = raw[at + 1]
                size, skip = (first, 2) if first < 192 else (((first - 192) << 8) + raw[at + 2] + 192, 3) if first < 224 else (int.from_bytes(raw[at + 2:at + 6], 'big'), 6)
                tag = head & 63
            else:
                wide = 1 << (head & 3)
                size, skip, tag = int.from_bytes(raw[at + 1:at + 1 + wide], 'big'), 1 + wide, head >> 2 & 15
            at += skip + size
            out.append((tag, raw[start:at]))
        return out
    theirs = packets(gpg('/tmp/ann', '--dearmor', data=public).stdout)
    name = b'Eve <grafted@good.test>'
    sub = next(i for i, p in enumerate(theirs) if p[0] == 14)
    grafted = gpg('/tmp/ann', '--enarmor', data=b''.join(p[1] for p in theirs[:sub]) + bytes([0xCD, len(name)]) + name + b''.join(p[1] for p in theirs[sub:])).stdout.replace(b'ARMORED FILE', b'PUBLIC KEY BLOCK')
    for name, data in (('grafted.asc', grafted), ('two.asc', two), ('renamed.asc', renamed(public, b'don@good.test', b'ann@good.test')), ('don.asc', public), ('mine.asc', private), ('words.asc', b'Not a key at all\n'), ('empty.asc', b''),
                       ('cut.asc', public[:200]), ('bent.asc', bent(public, 20, b'PUBLIC KEY BLOCK')), ('bent-private.asc', bent(private, 3, b'PRIVATE KEY BLOCK'))):
        with open(f'{folder}/{name}', 'wb') as f:
            f.write(data)


def show(path, who='/tmp/ann'):
    whole = open(path, 'rb').read()
    m = email.message_from_bytes(whole, policy=email.policy.default)
    print('subject:', m['Subject'])
    print('bcc:', m['Bcc'])
    print('private headers:', [h for h in m.keys() if h.startswith('X-Wildos')])
    print('type:', m.get_content_type())
    if m.get_content_type() == 'multipart/encrypted':
        cipher = m.get_payload()[1].get_payload(decode=True)
        listed = gpg(who, '--status-fd', '1', '--list-packets', data=cipher, fine=(0, 2)).stdout.decode()
        print('readers:', len(re.findall(r'^\[GNUPG:\] ENC_TO', listed, re.M)))
        done = gpg(who, '--status-fd', '2', '--decrypt', data=cipher, fine=(0, 2))
        status = done.stderr.decode()
        print('decrypted:', 'DECRYPTION_OKAY' in status)
        print('signed:', 'GOODSIG' in status)
        m = email.message_from_bytes(done.stdout, policy=email.policy.default)
        whole = done.stdout
        print('inner subject:', m['Subject'])
    if m.get_content_type() == 'multipart/signed':
        boundary = b'--' + m.get_boundary().encode()
        part = whole.split(boundary + b'\r\n', 2)[1][:-2]
        with open('/tmp/part', 'wb') as f:
            f.write(part)
        with open('/tmp/part.asc', 'wb') as f:
            f.write(m.get_payload()[1].get_payload(decode=True))
        done = gpg(who, '--status-fd', '1', '--verify', '/tmp/part.asc', '/tmp/part', fine=(0, 1, 2))
        print('signature:', 'GOODSIG' in done.stdout.decode())
        m = m.get_payload()[0]
        print('inner subject:', m['Subject'])
    body = m.get_body(('plain',)) if m.get_content_type() else None
    print('words:', body.get_content().strip().splitlines()[0] if body else '')
    print('files:', [a.get_filename() for a in m.iter_attachments()] if m.is_multipart() else [])


{'keys': keys, 'mail': mail, 'files': files, 'sealed': sealed, 'draft': draft, 'keyfiles': keyfiles, 'open': show}[sys.argv[1]](*sys.argv[2:])
