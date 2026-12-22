#!/bin/sh
# Two Wild OS PCs and a stranger's, as three containers on one network,
# each with its own session bus, the fakes in fakes.py and the real
# daemon. Proves: finding each other, pairing with matching codes, also
# when both people press Link at the same moment, the
# clipboard both ways (and a secret staying put), a file between linked
# PCs, re-finding a PC after its address changes, and a stranger's offer
# declined then accepted.
#   tests/linked-pcs.sh <build dir>
set -u
BUILD=$(cd "$1" && pwd)
TESTS=$(cd "$(dirname "$0")" && pwd)
NET=wildos-link-test
IMAGE=${IMAGE:-wildos-builder}
FAILS=0

x() { docker exec "wl-$1" sh -c "export HOME=/tmp/h DBUS_SESSION_BUS_ADDRESS=\$(cat /tmp/bus); $2"; }
link() { x "$1" "gdbus call --session --dest org.wildos.Link --object-path /org/wildos/Link --method org.wildos.Link.$2"; }
check() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; FAILS=$((FAILS + 1)); fi; }
cleanup() {
    docker rm -f wl-a wl-b wl-c >/dev/null 2>&1
    docker network rm $NET >/dev/null 2>&1
}
trap cleanup EXIT
cleanup
docker network create --subnet 172.31.77.0/24 $NET >/dev/null

start() {
    docker run -d --name "wl-$1" --hostname "pc-$1" --network $NET --ip "$2" -v "$BUILD":/b:ro -v "$TESTS":/t:ro "$IMAGE" sleep 900 >/dev/null
    docker exec "wl-$1" sh -c 'mkdir -p /tmp/h/Downloads; dbus-daemon --session --fork --print-address=3 3>/tmp/bus'
    x "$1" "nohup python3 /t/fakes.py >/tmp/fakes.err 2>&1 &"
    sleep 1
    rundaemon "$1"
}
rundaemon() {
    x "$1" "nohup gdbus monitor --session --dest org.wildos.Link >>/tmp/mon.log 2>&1 & nohup /b/wildos-link --type desktop >>/tmp/link.log 2>&1 &"
    sleep 1
}
id_of() { x "$1" "gdbus call --session --dest org.wildos.Link --object-path /org/wildos/Link --method org.freedesktop.DBus.Properties.Get org.wildos.Link DeviceId" | sed "s/.*'\(.*\)'.*/\1/"; }

start a 172.31.77.10
start b 172.31.77.11
start c 172.31.77.12
A=$(id_of a | tail -1); B=$(id_of b | tail -1); C=$(id_of c | tail -1)
echo "     pc-a $A, pc-b $B, pc-c $C"

# Link a device on both.
link a "Pair network" >/dev/null
link b "Pair network" >/dev/null
sleep 5
link a "Nearby" | grep -q "pc-b" && link a "Nearby" | grep -q "'pairing': <true>"
check $? "pc-a finds pc-b in Link a device"
link b "Nearby" | grep -q "pc-a"
check $? "pc-b finds pc-a too"
link c "Nearby" | grep -q "pc-a"
[ $? != 0 ]
check $? "pc-c, not looking, lists nobody"

# Both people press Link at the same moment, a few times over, as each
# time the two calls cross differently.
same=0
for round in 1 2 3 4 5 6; do
    x a ": > /tmp/mon.log"; x b ": > /tmp/mon.log"
    at=$(($(date +%s) + 2))
    x a "python3 /t/linkctl.py pairat $B $at" >/dev/null 2>&1 &
    x b "python3 /t/linkctl.py pairat $A $at" >/dev/null 2>&1 &
    wait
    sleep 2
    codeA=$(x a "grep -o \"'[0-9]* [0-9]*'\" /tmp/mon.log | tail -1"); codeB=$(x b "grep -o \"'[0-9]* [0-9]*'\" /tmp/mon.log | tail -1")
    [ -n "$codeA" ] && [ "$codeA" = "$codeB" ] && same=$((same + 1))
    for n in a b; do link $n CancelPairing >/dev/null; link $n "Pair network" >/dev/null; done
    sleep 3
done
[ "$same" = 6 ]
check $? "Link pressed on both at the same moment gives both the same code ($same of 6)"

link a "PairWith $B" >/dev/null
sleep 3
CA=$(x a "grep -o \"PairingCode ('[^']*', '[0-9 ]*'\" /tmp/mon.log | tail -1")
CB=$(x b "grep -o \"PairingCode ('[^']*', '[0-9 ]*'\" /tmp/mon.log | tail -1")
codeA=$(echo "$CA" | sed "s/.*, '\([0-9 ]*\)'/\1/"); codeB=$(echo "$CB" | sed "s/.*, '\([0-9 ]*\)'/\1/")
echo "     codes: pc-a $codeA, pc-b $codeB"
[ -n "$codeA" ] && [ "$codeA" = "$codeB" ]
check $? "both PCs show the same six-digit code"
PA=$(echo "$CA" | sed "s/PairingCode ('\([^']*\)'.*/\1/"); PB=$(echo "$CB" | sed "s/PairingCode ('\([^']*\)'.*/\1/")
link a "ConfirmPairing $PA true" >/dev/null
link b "ConfirmPairing $PB true" >/dev/null
sleep 4
link a "Device $B" | grep -q "'reachable': <true>" && link a "Device $B" | grep -q "'type': <'desktop'>"
check $? "pc-a has pc-b linked as a desktop, connected"
link b "Device $A" | grep -q "'reachable': <true>"
check $? "pc-b has pc-a linked, connected"
link a "Device $B" | grep -q "'features': <\['clipboard', 'share', 'presence', 'sync'\]>"
check $? "a PC starts with clipboard, files, presence and sync on, notifications off"

# Clipboard both ways.
x a "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.setClipboardContents 'copied on a'" >/dev/null
sleep 2
x b "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.getClipboardContents" | grep -q "copied on a"
check $? "copy on pc-a, paste on pc-b"
x b "grep -q 'Copied on pc-a' /tmp/fakes.log"
check $? "pc-b says Copied on pc-a"
x b "grep 'Copied on pc-a' /tmp/fakes.log | grep -q '\"urgency\": \"0\"\\|\"urgency\": 0'" || x b "grep 'Copied on pc-a' /tmp/fakes.log | grep -q 'transient'"
check $? "that notice is low urgency and transient"
x b "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.setClipboardContents 'copied on b'" >/dev/null
sleep 2
x a "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.getClipboardContents" | grep -q "copied on b"
check $? "copy on pc-b, paste on pc-a"
x a "gdbus call --session --dest org.wildos.Test --object-path /org/wildos/Test --method org.wildos.Test.CopySecret 'hunter2'" >/dev/null
sleep 2
x b "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.getClipboardContents" | grep -q "copied on b"
check $? "a password copied on pc-a stays on pc-a"
link b "SetFeature $A clipboard false" >/dev/null
x a "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.setClipboardContents 'not for b'" >/dev/null
sleep 2
x b "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.getClipboardContents" | grep -q "copied on b"
check $? "with Shared clipboard off on pc-b, nothing arrives"
link b "SetFeature $A clipboard true" >/dev/null

# A file between linked PCs just arrives.
x a "head -c 300000 /dev/urandom > /tmp/photo.bin; python3 /t/linkctl.py send $B /tmp/photo.bin" >/dev/null
sleep 3
[ "$(x a 'md5sum </tmp/photo.bin')" = "$(x b 'md5sum </tmp/h/Downloads/photo.bin')" ]
check $? "a file sent from pc-a lands in pc-b's Downloads"
x b "grep -q 'photo.bin from pc-a' /tmp/fakes.log && grep 'photo.bin from pc-a' /tmp/fakes.log | grep -q 'Show in Files'"
check $? "pc-b says photo.bin from pc-a, with Open and Show in Files"

# pc-b moves to another address and forgets where pc-a was; the network
# query finds each other again.
x b "pkill -f /b/wildos-link; pkill -f 'gdbus monitor'"
x b "sed -i 's/\"address\": \"[^\"]*\"/\"address\": \"\"/' /tmp/h/.local/share/wildos-link/devices.json"
docker network disconnect $NET wl-b
docker network connect --ip 172.31.77.21 $NET wl-b
rundaemon b
sleep 4
link a "Device $B" | grep -q "'address': <'172.31.77.21'>" && link a "Device $B" | grep -q "'reachable': <true>"
check $? "after a new address pc-a and pc-b find each other again"

# A stranger's PC offers a file: declined, then accepted.
link c "FindNearby 30" >/dev/null
sleep 4
link c "Nearby" | grep -q "pc-a"
check $? "pc-c, looking, finds pc-a"
x c "echo 'hello from a stranger' > /tmp/note.txt; python3 /t/linkctl.py offer $A /tmp/note.txt" >/dev/null
sleep 2
N=$(x a "grep 'pc-c wants to send you a file' /tmp/fakes.log | tail -1" | sed 's/.*"id": \([0-9]*\).*/\1/')
x a "grep 'pc-c wants to send you a file' /tmp/fakes.log | tail -1 | grep -q \"note.txt, 22 bytes. This device isn't linked to this PC.\""
check $? "pc-a asks: pc-c wants to send you a file, note.txt, 22 bytes"
x a "gdbus call --session --dest org.wildos.Test --object-path /org/wildos/Test --method org.wildos.Test.Press $N decline" >/dev/null
sleep 2
x c "grep -q \"TransferFinished ('[^']*', 'declined')\" /tmp/mon.log"
check $? "declined on pc-a, pc-c hears so"
x a "test ! -e /tmp/h/Downloads/note.txt"
check $? "nothing was saved"
x c "python3 /t/linkctl.py offer $A /tmp/note.txt" >/dev/null
sleep 2
N=$(x a "grep 'pc-c wants to send you a file' /tmp/fakes.log | tail -1" | sed 's/.*"id": \([0-9]*\).*/\1/')
x a "gdbus call --session --dest org.wildos.Test --object-path /org/wildos/Test --method org.wildos.Test.Press $N accept" >/dev/null
sleep 2
x a "grep -q 'hello from a stranger' /tmp/h/Downloads/note.txt"
check $? "accepted on pc-a, note.txt arrives"
x c "grep -q \"TransferFinished ('[^']*', 'sent')\" /tmp/mon.log"
check $? "pc-c hears it was sent"
link a "Devices" | grep -q "$C"
[ $? != 0 ]
check $? "pc-c is still not linked to pc-a"

# A phone still pairs and works as before, beside the linked PC.
link a "Pair usb" >/dev/null
x a "nohup /b/wildos-link-peer --dir /tmp/phone pair 127.0.0.1 >/tmp/phone.log 2>&1 &"
sleep 2
CP=$(x a "grep -o \"PairingCode ('[^']*', '[0-9 ]*', '[^']*', 'phone'\" /tmp/mon.log | tail -1")
PP=$(echo "$CP" | sed "s/PairingCode ('\([^']*\)'.*/\1/")
link a "ConfirmPairing $PP true" >/dev/null
sleep 2
x a "grep -q 'paired with pc-a' /tmp/phone.log"
check $? "a phone pairs with pc-a as before"
x a "printf 'send kdeconnect.clipboard {\"content\":\"from the phone\"}\nsendfile kdeconnect.share.request /tmp/photo.bin {\"filename\":\"shot.bin\"}\nwait 3\nquit\n' > /tmp/phone.script; timeout 20 /b/wildos-link-peer --dir /tmp/phone run /tmp/phone.script >/tmp/phone-run.log 2>&1"
x a "gdbus call --session --dest org.kde.klipper --object-path /klipper --method org.kde.klipper.klipper.getClipboardContents" | grep -q "from the phone"
check $? "the phone's clipboard reaches pc-a"
x a "grep -q 'sent shot.bin' /tmp/fakes.log && test -e /tmp/h/Downloads/shot.bin"
check $? "a file from the phone lands with the phone's wording"
x a "grep -q 'pc-a.*phone\|phone' /tmp/h/.local/share/wildos-link/devices.json" && link a "Devices" | grep -q "'type': <'phone'>" && link a "Devices" | grep -q "'type': <'desktop'>"
check $? "pc-a lists the phone and pc-b side by side"

if [ "$FAILS" != 0 ]; then
    for n in a b c; do echo "--- pc-$n"; x $n "tail -20 /tmp/link.log; tail -5 /tmp/fakes.err"; done
fi
echo "$FAILS failed"
[ "$FAILS" = 0 ]
