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
    esac
done
exit $failed
