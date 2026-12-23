#!/bin/bash
# Runs the tests in a home of their own and checks what they leave on disk.
export HOME=/tmp/home XDG_RUNTIME_DIR=/tmp/runtime LANG=C.UTF-8
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software QT_FORCE_STDERR_LOGGING=1
mkdir -p "$HOME" && mkdir -p -m 700 $XDG_RUNTIME_DIR
here=/src/tests/accounts
failed=0
check() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1"; echo "  was: $2"; echo "  is:  $3"; failed=1; fi; }
run() { timeout 280 /build/wildos-mail -input "$here/tst_$1.qml" 2>"/out/$1.log" >"/out/$1.txt" || failed=1; grep -hE "^(FAIL|XPASS|Totals)|Loc:|Actual|Expected" -A1 "/out/$1.txt" "/out/$1.log"; }
deliver() {
    printf 'From: Ann <ann@good.test>\r\nTo: me@good.test\r\nSubject: Letter %s\r\nDate: Tue, 22 Dec 2026 11:0%s:00 +0000\r\nMessage-ID: <%s@good.test>\r\n\r\nWords %s\r\n' "$1" "$1" "$1" "$1" |
        doveadm -c "$WORK/dovecot.conf" save -u me@good.test
}
# letter ID SUBJECT FROM ANSWERS: a message, written now or at $WHEN.
letter() {
    printf 'From: %s\r\nTo: me@good.test\r\nSubject: %s\r\nDate: %s\r\nMessage-ID: <%s@good.test>\r\n' "$3" "$2" "$(date -R -d "${WHEN:-now}")" "$1"
    if [ -n "$4" ]; then printf 'In-Reply-To: <%s@good.test>\r\nReferences: <%s@good.test>\r\n' "$4" "$4"; fi
    printf '\r\nWords of %s\r\n' "$1"
}
save() { doveadm -c "$WORK/dovecot.conf" save -u me@good.test "$@"; }
# Delivers /tmp/post/NAME, or runs it when it is a script, each time the test
# running says "POST NAME".
courier() {
    : >"/out/$1.txt"
    tail -n +1 -F "/out/$1.txt" 2>/dev/null | grep --line-buffered -o "POST [a-z0-9]*" | while read -r _ name; do
        if [ -f "/tmp/post/$name.sh" ]; then . "/tmp/post/$name.sh"; else save <"/tmp/post/$name"; fi
    done &
}
# Where the server has a message, and whether it is read.
place() {
    doveadm -c "$WORK/dovecot.conf" -f tab fetch -u me@good.test "mailbox flags" header message-id "<$1@good.test>" | tail -n +2 |
        awk -F '\t' '{ print $1, ($2 ~ /Seen/ ? "read" : "unread") }' | sort | paste -sd,
}
# The files of mail downloaded so far, by inode: a file fetched again is a new one.
kept() { find "$HOME/.cache" "$HOME/.local/share" -path '*/cur/*' -type f -printf '%i %p\n' 2>/dev/null | sort; }
settings() { (cd "$HOME" && find .config .local/share -name '*.json' -exec md5sum {} + | sort -k2); }

for part in "$@"; do
    case $part in
    servers) run servers ;;
    edit)
        run edit1
        mail=$(kept)
        before=$(settings)
        echo "$before" >/out/settings.txt
        echo "$mail" >/out/kept.txt
        check "3 messages kept on this PC" 3 "$(echo "$mail" | wc -l)"
        run edit2
        check "failed and cancelled edits change no settings, password, rule or signature" "$before" "$(settings)"
        check "nor the mail kept on this PC" "$mail" "$(kept)"
        deliver 4
        (while ! grep -q "READY FOR MAIL" /out/edit3.txt 2>/dev/null; do sleep 1; done; deliver 5) &
        : >/out/edit3.txt
        run edit3
        check "mail kept before the change is still the same files" "" "$(comm -23 <(echo "$mail") <(kept))"
        check "sent through the LOGIN server" "Subject: After the change" "$(grep -a ^Subject "$WORK/kept/sent-466.eml" | tr -d '\r')"
        check "sent through the STARTTLS server" "Subject: After putting it right" "$(grep -a ^Subject "$WORK/kept/sent-587.eml" | tr -d '\r')"
        check "the rules file is unchanged" "$(echo "$before" | grep rules.json)" "$(settings | grep rules.json)"
        check "the signatures are unchanged" "$(echo "$before" | grep signatures.json)" "$(settings | grep signatures.json)"
        ;;
    forward)
        printf 'just some words\n' >/tmp/plan.txt
        head -c 3000 /dev/urandom >/tmp/small.png
        python3 -c "
from email.message import EmailMessage
m = EmailMessage()
m['From'] = 'Ann <ann@good.test>'; m['To'] = 'me@good.test'; m['Subject'] = 'Files'
m['Date'] = 'Tue, 22 Dec 2026 12:00:00 +0000'; m['Message-ID'] = '<files@good.test>'
m.set_content('Two files.')
m.add_attachment(open('/tmp/plan.txt', 'rb').read(), maintype='text', subtype='plain', filename='plan.txt')
m.add_attachment(open('/tmp/small.png', 'rb').read(), maintype='image', subtype='png', filename='small.png')
print(m.as_bytes().decode(), end='')" | doveadm -c "$WORK/dovecot.conf" save -u me@good.test
        run forward
        check "the forwarded files arrive as they were" "$(cd /tmp && md5sum plan.txt small.png)" "$(python3 -c "
import email, email.policy, hashlib
m = email.message_from_bytes(open('$WORK/kept/sent-465.eml', 'rb').read(), policy=email.policy.default)
for a in m.iter_attachments(): print(hashlib.md5(a.get_payload(decode=True)).hexdigest() + '  ' + a.get_filename())")"
        ;;
    preview)
        python3 -c "
import http.server
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        open('/tmp/fetched', 'a').write(self.path + '\\n'); self.send_response(404); self.end_headers()
    def log_message(self, *a): pass
http.server.HTTPServer(('127.0.0.1', 8088), H).serve_forever()" &
        : >/tmp/fetched
        python3 - >/tmp/files.eml <<'P'
import struct, sys, zlib
from email.message import EmailMessage

def png(w, h):
    def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    rows = b''.join(b'\0' + b''.join(bytes((x * 255 // w, y * 255 // h, 160)) for x in range(w)) for y in range(h))
    return b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(rows)) + chunk(b'IEND', b'')

def pdf(pages):
    objects = [b'<</Type/Catalog/Pages 2 0 R>>',
               b'<</Type/Pages/Kids[' + b' '.join(b'%d 0 R' % (4 + 2 * i) for i in range(pages)) + b']/Count %d>>' % pages,
               b'<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>']
    for i in range(pages):
        words = b'BT /F1 28 Tf 60 720 Td (Plan, page %d) Tj ET' % (i + 1)
        link = b'/Annots[<</Type/Annot/Subtype/Link/Rect[60 710 300 750]/Border[0 0 0]/A<</S/URI/URI(http://127.0.0.1:8088/from-pdf)>>>>]'
        objects.append(b'<</Type/Page/Parent 2 0 R/MediaBox[0 0 595 842]/Resources<</Font<</F1 3 0 R>>>>%s/Contents %d 0 R>>' % (link, 5 + 2 * i))
        objects.append(b'<</Length %d>>stream\n' % len(words) + words + b'\nendstream')
    out, at = b'%PDF-1.4\n', []
    for n, o in enumerate(objects, 1):
        at.append(len(out)); out += b'%d 0 obj' % n + o + b'endobj\n'
    end = len(out)
    out += b'xref\n0 %d\n0000000000 65535 f \n' % (len(objects) + 1) + b''.join(b'%010d 00000 n \n' % a for a in at)
    return out + b'trailer<</Size %d/Root 1 0 R>>\nstartxref\n%d\n%%%%EOF' % (len(objects) + 1, end)

m = EmailMessage()
m['From'] = 'Ann <ann@good.test>'; m['To'] = 'me@good.test'; m['Subject'] = 'Files to look at'
m['Date'] = 'Tue, 22 Dec 2026 12:00:00 +0000'; m['Message-ID'] = '<look@good.test>'
m.set_content('Nine files.')
inner = EmailMessage()
inner['From'] = 'Bob <bob@b.test>'; inner['To'] = 'ann@good.test'; inner['Subject'] = 'An older letter'
inner['Date'] = 'Mon, 21 Dec 2026 09:00:00 +0000'; inner['Message-ID'] = '<older@b.test>'
inner['Disposition-Notification-To'] = 'bob@b.test'
inner.set_content('Older words')
inner.add_alternative('<html><body><p>Older words</p><img src="http://127.0.0.1:8088/older.png"></body></html>', subtype='html')
inner.add_attachment(b'words within', maintype='text', subtype='plain', filename='within.txt')
page = b'<html><body><h1>A page</h1><p>With a picture from the web.</p><img src="http://127.0.0.1:8088/spy.png"><script src="http://127.0.0.1:8088/run.js"></script></body></html>'
for name, kind, data in (('photo.png', 'image/png', png(1200, 800)), ('plan.pdf', 'application/pdf', pdf(2)), ('broken.pdf', 'application/pdf', b'%PDF-1.4 no'),
                         ('broken.png', 'image/png', b'not a picture'), ('notes.txt', 'text/plain', b'just some words\n' * 80), ('page.html', 'text/html', page),
                         ('letter.eml', 'application/octet-stream', inner.as_bytes()), ('data.bin', 'application/octet-stream', bytes(range(256)))):
    m.add_attachment(data, maintype=kind.split('/')[0], subtype=kind.split('/')[1], filename=name)
m.add_attachment(inner)
sys.stdout.buffer.write(m.as_bytes())
P
        doveadm -c "$WORK/dovecot.conf" save -u me@good.test </tmp/files.eml
        run preview
        check "nothing is fetched from the web while previewing" "" "$(cat /tmp/fetched)"
        check "no copies stay behind" "" "$(find "$HOME/.cache" -path '*preview-*')"
        ;;
    mute)
        mkdir -p /tmp/post
        cd /tmp/post
        letter plan1 Plan 'Ann <ann@good.test>' | save
        letter plan2 'Re: Plan' 'Bob <bob@good.test>' plan1 | save
        letter mine 'Re: Plan' 'Me <me@good.test>' plan1 | save
        letter apart Plan 'Cat <cat@good.test>' | save
        letter plan3 'Re: Plan' 'Ann <ann@good.test>' plan2 >plan3
        letter plan4 'Something else' 'Bob <bob@good.test>' plan3 >plan4
        letter apart2 'Re: Plan' 'Cat <cat@good.test>' >apart2
        letter plan5 'Re: Plan' 'Ann <ann@good.test>' plan4 >plan5
        letter trip1 Trip 'Ann <ann@good.test>' | save
        letter trip2 'Re: Trip' 'Ann <ann@good.test>' trip1 >trip2
        echo 'letter phone "Re: Trip" "Me <me@good.test>" trip1 | save -m Sent' >phone.sh
        echo 'place plan3 >/tmp/plan3' >note3.sh
        echo 'place plan5 >/tmp/plan5' >note5.sh
        courier mute1
        run mute1
        check "with no Archive the reply stays in the Inbox, read" "INBOX read" "$(cat /tmp/plan3)"
        check "what the Inbox had is archived" "Archive unread" "$(place plan1)"
        check "and so is a reply under another subject, read" "Archive read" "$(place plan4)"
        check "the person's own message stays" "INBOX unread" "$(place mine)"
        check "the same subject alone moves nothing" "INBOX unread INBOX unread" "$(place apart) $(place apart2)"
        check "after answering from Mail replies arrive as usual" "INBOX unread" "$(cat /tmp/plan5)"
        check "and after answering on a phone" "INBOX unread" "$(place trip2)"
        # While Mail is closed: a reply, one that is older than the muting,
        # and one the person puts back in the Inbox.
        letter plan7 'Re: Plan' 'Ann <ann@good.test>' plan1 | save
        WHEN='-1 hour' letter early 'Re: Plan' 'Ann <ann@good.test>' plan1 | save
        doveadm -c "$WORK/dovecot.conf" move -u me@good.test INBOX mailbox Archive header message-id "<plan4@good.test>"
        letter plan8 'Re: Plan' 'Ann <ann@good.test>' plan1 >plan8
        courier mute2
        run mute2
        check "a reply that came while Mail was closed is archived" "Archive read" "$(place plan7)"
        check "with another folder open too" "Archive read" "$(place plan8)"
        check "an older one is left where it is" "INBOX unread" "$(place early)"
        check "and so is one put back in the Inbox" "INBOX read" "$(place plan4)"
        everything=$(for id in 1 2 3 plan1 plan2 plan3 plan4 plan5 trip1 trip2 plan7 plan8 mine apart apart2 early; do echo "$id $(place $id)"; done)
        mv "$(find "$HOME/.cache" -type d -name wildos-mail | head -1)" /tmp/cache-before
        run mute3
        check "fetching the whole mailbox again moves nothing" "$everything" "$(for id in 1 2 3 plan1 plan2 plan3 plan4 plan5 trip1 trip2 plan7 plan8 mine apart apart2 early; do echo "$id $(place $id)"; done)"
        run mute4
        check "muting from the menu archives it" "Archive" "$(place 3 | cut -d' ' -f1)"
        cd /
        ;;
    searches)
        mkdir -p /tmp/post
        cd /tmp/post
        python3 -c "
from email.message import EmailMessage
import sys
m = EmailMessage()
m['From'] = 'Ann <ann@good.test>'; m['To'] = 'me@good.test'; m['Subject'] = 'Drawing'
m['Date'] = 'Tue, 22 Dec 2026 12:00:00 +0000'; m['Message-ID'] = '<drawing@good.test>'
m.set_content('The harbour is on it.')
m.add_attachment(b'words', maintype='text', subtype='plain', filename='plan.txt')
sys.stdout.buffer.write(m.as_bytes())" | save
        letter boat Boat 'Bob <bob@good.test>' >boat
        letter late Harbour 'Bob <bob@good.test>' >late
        courier searches
        run searches
        cd /
        ;;
    reply)
        # Anything Mail fetches from the web lands here.
        python3 -c "
import http.server
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        open('/tmp/fetched', 'a').write(self.path + '\\n'); self.send_response(404); self.end_headers()
    def log_message(self, *a): pass
http.server.HTTPServer(('127.0.0.1', 8088), H).serve_forever()" &
        : >/tmp/fetched
        python3 -c "
import base64, struct, sys, zlib
from email.message import EmailMessage
def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
png = b'\\x89PNG\\r\\n\\x1a\\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', 20, 20, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress((b'\\0' + b'\\x20\\x60\\xd0' * 20) * 20)) + chunk(b'IEND', b'')
m = EmailMessage()
m['From'] = 'Ann <ann@good.test>'; m['To'] = 'me@good.test'; m['Cc'] = 'Cat <cat@good.test>'; m['Subject'] = 'Numbers'
m['Date'] = 'Tue, 22 Dec 2026 12:10:00 +0000'; m['Message-ID'] = '<numbers@good.test>'
m.set_content('Second quarter')
m.add_alternative('<html><body><p>The sheet is attached.</p><table border=1><tr><td><b>Second quarter</b></td><td>42</td></tr></table><img src=\"cid:pic\" width=20></body></html>', subtype='html')
m.get_payload()[1].add_related(png, 'image', 'png', cid='<pic>')
open('/tmp/m1', 'wb').write(m.as_bytes())
m = EmailMessage()
m['From'] = 'Shop <shop@good.test>'; m['To'] = 'me@good.test'; m['Subject'] = 'Offer'
m['Date'] = 'Tue, 22 Dec 2026 12:20:00 +0000'; m['Message-ID'] = '<offer@good.test>'
m.set_content('Offer')
web = 'http://127.0.0.1:8088'
m.add_alternative('<html><head><style>.big{font-size:30px}</style></head><body bgcolor=\"#ffffff\"><table width=400 bgcolor=\"#ff8800\"><tr><td class=big background=\"' + web + '/back.png\">Half price</td></tr></table><img src=\"' + web + '/logo.png\" width=100 height=40><img src=\"' + web + '/open.gif\" width=1 height=1></body></html>', subtype='html')
open('/tmp/m2', 'wb').write(m.as_bytes())
m = EmailMessage()
m['From'] = 'me@good.test'; m['To'] = 'ann@good.test'; m['Subject'] = 'Kept draft'
m['Date'] = 'Tue, 22 Dec 2026 12:30:00 +0000'; m['Message-ID'] = '<draft@good.test>'
m.set_content('My words')
m.add_alternative('<html><body><p>My words</p><div id=\"appendonsend\"></div><hr><table bgcolor=\"#ff8800\"><tr><td>Half price</td></tr></table></body></html>', subtype='html')
open('/tmp/m3', 'wb').write(m.as_bytes())
m = EmailMessage()
m['From'] = 'Eve <eve@good.test>'; m['To'] = 'me@good.test'; m['Subject'] = 'Sly pictures'
m['Date'] = 'Tue, 22 Dec 2026 12:05:00 +0000'; m['Message-ID'] = '<sly@good.test>'
m.set_content('Sly words')
sly = 'http:&#47;&#47;127.0.0.1:8088&#47;'
m.add_alternative('<html><body><p>Sly words</p><img source=\"' + web + '/sly1.png\"><img src=\"data:image/png;base64,AA\" src=\"' + sly + 'sly2.png\"><img alt=\">\" src=\"' + sly + 'sly3.png\"></body></html>', subtype='html')
open('/tmp/m4', 'wb').write(m.as_bytes())"
        for n in 1 2 3 4; do doveadm -c "$WORK/dovecot.conf" save -u me@good.test <"/tmp/m$n"; done
        run reply
        check "nothing is fetched from the web while replying" "" "$(cat /tmp/fetched)"
        cp "$WORK"/kept/* /out/ 2>/dev/null
        check "the last reply sent has the original's design and no tracker" "yes yes yes no" "$(python3 -c "
import email, email.policy
m = email.message_from_bytes(open('$WORK/kept/sent-465.eml', 'rb').read(), policy=email.policy.default)
h = m.get_body(('html',)).get_content()
print(*['yes' if x in h else 'no' for x in ('No thanks', '#ff8800', '.big{font-size:30px}', 'open.gif')])")"
        ;;
    warnings)
        # Anything Mail fetches from the web lands here.
        python3 -c "
import http.server
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        open('/tmp/fetched', 'a').write(self.path + '\\n'); self.send_response(404); self.end_headers()
    def log_message(self, *a): pass
http.server.HTTPServer(('127.0.0.1', 8088), H).serve_forever()" &
        : >/tmp/fetched
        python3 "$here/mails.py" warnings /tmp/mails
        for f in /tmp/mails/in-*; do doveadm -c "$WORK/dovecot.conf" save -u me@good.test <"$f"; done
        for f in /tmp/mails/sent-*; do doveadm -c "$WORK/dovecot.conf" save -u me@good.test -m Sent <"$f"; done
        run warnings
        check "nothing is fetched from the web while checking" "" "$(cat /tmp/fetched)"
        ;;
    find)
        python3 "$here/mails.py" find /tmp/mails
        for f in /tmp/mails/in-*; do doveadm -c "$WORK/dovecot.conf" save -u me@good.test <"$f"; done
        run find
        ;;
    groups)
        # A second address book, looking like Google's, which can't keep lists.
        # The address book service was started with root's own home.
        mkdir -p /root/.config/evolution/sources
        printf '[Data Source]\nDisplayName=Shared book\nEnabled=true\nParent=\n\n[Address Book]\nBackendName=local\n\n[Authentication]\nHost=www.googleapis.com\n' >/root/.config/evolution/sources/shared.source
        run groups
        cp "$WORK"/kept/* /out/ 2>/dev/null
        check "a message to the group reaches everyone in it" "ann@good.test bob@typed.test cat@good.test" "$(python3 -c "
import email, email.policy
m = email.message_from_bytes(open('$WORK/kept/sent-465.eml', 'rb').read(), policy=email.policy.default)
print(*sorted(a.addr_spec for a in m['To'].addresses))")"
        ;;
    writing)
        # A list as LibreOffice installs them, and a German dictionary with
        # the few words the test uses.
        python3 - <<'P'
import os, zipfile
folder = '/usr/lib/libreoffice/share/autocorr'
os.makedirs(folder, exist_ok=True)
def lists(name, typos, abbreviations, initials):
    def xml(rows):
        return '<?xml version="1.0" encoding="UTF-8"?>\n<block-list:block-list xmlns:block-list="http://openoffice.org/2001/block-list">' + ''.join(
            '<block-list:block block-list:abbreviated-name="%s"%s/>' % (r[0], ' block-list:name="%s"' % r[1] if len(r) > 1 else '') for r in rows) + '</block-list:block-list>'
    with zipfile.ZipFile(f'{folder}/acor_{name}.dat', 'w', zipfile.ZIP_DEFLATED) as z:
        z.writestr('mimetype', '', zipfile.ZIP_STORED)
        z.writestr('DocumentList.xml', xml(typos))
        z.writestr('SentenceExceptList.xml', xml([(a,) for a in abbreviations]))
        z.writestr('WordExceptList.xml', xml([(i,) for i in initials]))
lists('en-GB', [('smiel', 'smile'), ('1/2', '&#xBD;'), (':smile:', 'x')], ['approx.'], ['CDs'])
lists('de', [('adneres', 'anderes')], ['z.B.'], [])
open('/usr/share/hunspell/de_DE.aff', 'w').write('SET UTF-8\n')
words = ['ich', 'denke', 'anderes', 'Hallo', 'Anna']
open('/usr/share/hunspell/de_DE.dic', 'w').write('%d\n%s\n' % (len(words), '\n'.join(words)))
P
        mkdir -p "$HOME/.config/KDE"
        run writing
        cp "$WORK"/kept/* /out/ 2>/dev/null
        check "the message sent has the words, the person and the picture's size" "The yes 300x150 1200x600 Bob Bell <bob@else.test>" "$(python3 -c "
import email, email.policy, re, struct
m = email.message_from_bytes(open('$WORK/kept/sent-465.eml', 'rb').read(), policy=email.policy.default)
h = m.get_body(('html',)).get_content()
img = re.search(r'<img [^>]*>', h)[0]
part = next(p for p in m.walk() if p.get_content_type() == 'image/png')
assert 'cid:' + part['Content-ID'].strip('<>') in img
print(m.get_body(('plain',)).get_content().split()[0], 'yes' if re.search(r'<a href=\"mailto:bob@else.test\">.*?@Bob Bell', h) else h,
      '%sx%s' % (re.search(r'width=\"(\d+)\"', img)[1], re.search(r'height=\"(\d+)\"', img)[1]),
      '%dx%d' % struct.unpack('>II', part.get_payload(decode=True)[16:24]), m['To'])")"
        ;;
    esac
done
exit $failed
