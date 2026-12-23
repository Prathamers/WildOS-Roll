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
open('/tmp/m3', 'wb').write(m.as_bytes())"
        for n in 1 2 3; do doveadm -c "$WORK/dovecot.conf" save -u me@good.test <"/tmp/m$n"; done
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
    esac
done
exit $failed
