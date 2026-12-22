#!/bin/bash
# The shared clipboard between two linked PCs as it really runs: each is a
# container with KWin (headless), the clipboard panel and the daemon, and
# apps that copy and paste through the compositor. linked-pcs.sh has fakes
# for all of that, which is how a clipboard service that no Wild OS session
# runs went unnoticed.
#   IMAGE=<image with Wild OS installed> tests/linked-clipboard.sh <wildos-link build> <wildos-overlays build>
# The overlays build needs -DWILDOS_OVERLAYS_TESTS=ON, for its copier.
# pc-a runs the panel inside wildos-session with clipboard history on, pc-b
# runs it on its own with the history off.
set -u
LINK=$(cd "$1" && pwd)
OVERLAYS=$(cd "$2" && pwd)
TESTS=$(cd "$(dirname "$0")" && pwd)
NAME=${NAME:-wlc}
IMAGE=${IMAGE:?an image with Wild OS installed}
FAILS=0

x() { docker exec "$NAME-$1" bash -c ". /tmp/env; $2"; }
link() { x "$1" "gdbus call --session --dest org.wildos.Link --object-path /org/wildos/Link --method org.wildos.Link.$2"; }
check() { if [ "$1" = 0 ]; then echo "ok   $2"; else echo "FAIL $2"; FAILS=$((FAILS + 1)); fi; }
copy() { local pc=$1; shift; docker exec -d "$NAME-$pc" bash -c '. /tmp/env; exec /o/copier "$@"' copier "$@"; sleep "${WAIT:-1.5}"; }
paste() { x "$1" "timeout 5 wl-paste --no-newline 2>/dev/null"; }
pastes() { [ "$(paste "$1")" = "$2" ]; }
notices() { x "$1" "grep -c 'Copied on' /tmp/fakes.log 2>/dev/null"; }
packets() { x "$1" "grep -c 'PacketReceived.*kdeconnect.clipboard' /tmp/mon.log 2>/dev/null"; }
cleanup() {
    docker rm -f "$NAME-a" "$NAME-b" >/dev/null 2>&1
    docker network rm "$NAME-net" >/dev/null 2>&1
}
trap cleanup EXIT
cleanup
docker network create --internal "$NAME-net" >/dev/null || exit 1

start() {
    docker run -d --name "$NAME-$1" --hostname "pc-$1" --network "$NAME-net" --cpus 1.5 --memory 3g --cap-add SYS_NICE \
        -v "$LINK":/b:ro -v "$OVERLAYS":/o:ro -v "$TESTS":/t:ro --entrypoint sleep "$IMAGE" 900 >/dev/null
    docker exec "$NAME-$1" bash -c '
        lib=/usr/lib/x86_64-linux-gnu
        cp /o/clipboard.so $lib/wildos-session/clipboard.so
        cp /o/libwildos-clipboard-core.so $lib/wildos/
        cp /o/wildos-clipboard /usr/bin/wildos-clipboard
        # Or a call that comes too early starts the installed daemon.
        mv /usr/share/dbus-1/services/org.wildos.Link.service /tmp/
        mkdir -p /tmp/h/Downloads /tmp/h/.config /tmp/r; chmod 700 /tmp/r
        cat > /tmp/env <<EOF
export HOME=/tmp/h XDG_RUNTIME_DIR=/tmp/r WAYLAND_DISPLAY=w QT_QPA_PLATFORM=wayland XDG_CURRENT_DESKTOP=KDE
export LC_ALL=C.UTF-8 LIBGL_ALWAYS_SOFTWARE=1 KWIN_WAYLAND_NO_PERMISSION_CHECKS=1 QT_FORCE_STDERR_LOGGING=1
export LD_LIBRARY_PATH=$lib/wildos
EOF
        . /tmp/env
        echo "export DBUS_SESSION_BUS_ADDRESS=$(dbus-daemon --session --fork --print-address)" >> /tmp/env'
    [ "$2" = off ] && x "$1" "kwriteconfig6 --file wildosclipboardrc --group History --key Enabled --type bool false"
    # A copy, because the installed one has capabilities a container cannot give.
    x "$1" "cp /usr/bin/kwin_wayland /tmp/kwin_wayland; QT_QPA_PLATFORM= nohup /tmp/kwin_wayland --virtual --socket w --no-lockscreen >/tmp/kwin.log 2>&1 &
        for i in \$(seq 100); do [ -S /tmp/r/w ] && break; sleep 0.1; done
        nohup python3 /t/fakes.py --notifications >/tmp/fakes.err 2>&1 &
        nohup $3 >/tmp/panel.log 2>&1 &
        for i in \$(seq 100); do gdbus call --session --dest org.wildos.clipboard --object-path / --method org.freedesktop.DBus.Peer.Ping >/dev/null 2>&1 && break; sleep 0.2; done
        nohup gdbus monitor --session --dest org.wildos.Link >>/tmp/mon.log 2>&1 &
        true"
    daemon "$1"
}
daemon() {
    x "$1" "nohup /b/wildos-link --type desktop >>/tmp/link.log 2>&1 &
        for i in \$(seq 50); do gdbus call --session --dest org.wildos.Link --object-path / --method org.freedesktop.DBus.Peer.Ping >/dev/null 2>&1 && break; sleep 0.2; done"
}
stop() { x "$1" "pkill -x wildos-link; while pgrep -x -r R,S,D wildos-link >/dev/null; do sleep 0.1; done"; }
id_of() { x "$1" "gdbus call --session --dest org.wildos.Link --object-path /org/wildos/Link --method org.freedesktop.DBus.Properties.Get org.wildos.Link DeviceId" | sed "s/.*'\(.*\)'.*/\1/"; }

start a on "wildos-session"
start b off "wildos-clipboard --daemon"
A=$(id_of a); B=$(id_of b)
# Which of two PCs dials depends on their ids, which are random: ORDER=ab or
# ORDER=ba makes pc-a's the lower or the higher one.
while { [ "${ORDER:-}" = ab ] && [[ $A > $B ]]; } || { [ "${ORDER:-}" = ba ] && [[ $A < $B ]]; }; do
    stop b
    x b "mv /tmp/h/.local/share/wildos-link /tmp/old-\$\$"
    daemon b
    B=$(id_of b)
done
echo "     pc-a $A, pc-b $B"
for n in a b; do
    x $n "gdbus call --session --dest org.freedesktop.DBus --object-path / --method org.freedesktop.DBus.NameHasOwner org.wildos.clipboard" | grep -q true
    check $? "pc-$n: the clipboard panel is running"
done

link a "Pair network" >/dev/null; link b "Pair network" >/dev/null
sleep 5
link a "PairWith $B" >/dev/null
sleep 3
for n in a b; do
    P=$(x $n "grep -o \"PairingCode ('[^']*'\" /tmp/mon.log | tail -1" | sed "s/.*('\([^']*\)'/\1/")
    link $n "ConfirmPairing $P true" >/dev/null
done
sleep 3
link a "Device $B" | grep -q "'reachable': <true>" && link b "Device $A" | grep -q "'reachable': <true>"
check $? "pc-a and pc-b are linked"

copy a text/plain="copied on a"
pastes b "copied on a"; check $? "copy on pc-a, paste on pc-b"
x b "grep -q 'Copied on pc-a' /tmp/fakes.log"; check $? "pc-b says Copied on pc-a"
copy b text/plain="copied on b"
pastes a "copied on b"; check $? "copy on pc-b, paste on pc-a"
big=$(printf 'snörkel 漢字 😀\n%.0s' $(seq 4000))
copy a text/plain="$big"
pastes b "$big"; check $? "a long text with several lines and scripts arrives whole"
x a "wl-copy 'by another toolkit'"; sleep 1.5
pastes b "by another toolkit"; check $? "a copy by wl-copy arrives"

# No echo: one copy is one packet, one way.
a0=$(packets a); b0=$(packets b); n0=$(notices b)
copy a text/plain="just once"
sleep 3
[ "$(packets a)" = "$a0" ] && [ "$(packets b)" = $((b0 + 1)) ] && [ "$(notices b)" = $((n0 + 1)) ]
check $? "one copy crosses once and does not come back"
x a "pkill -x copier"; sleep 2
[ "$(packets b)" = $((b0 + 1)) ]
check $? "closing the app it came from does not send it again"
WAIT=0 copy a text/plain="from a at once"; WAIT=0 copy b text/plain="from b at once"
sleep 3
a0=$(packets a); b0=$(packets b)
sleep 3
[ "$(packets a)" = "$a0" ] && [ "$(packets b)" = "$b0" ]
check $? "copies on both at the same moment settle"

# What must not leave.
copy a text/plain="before the secret"
a0=$(packets a); b0=$(packets b)
stays() { pastes b "before the secret" && [ "$(packets b)" = "$b0" ]; }
copy a text/plain="hunter2" x-kde-passwordManagerHint=secret
stays; check $? "a password copied on pc-a stays there"
copy a text/plain="hunter2"
stays; check $? "so does the same password copied again without the mark"
copy a text/plain="hunter3" x-kde-passwordManagerHint=
stays; check $? "a mark with nothing in it counts too"
copy a file=/etc/hostname
stays; check $? "a copied file's path stays"
copy a image/png=notreally
stays; check $? "a picture stays"
x a "head -c 600000 /dev/zero | tr '\0' x | wl-copy"; sleep 2
stays; check $? "a text over 512 KB stays"
x a "head -c 300000 /dev/zero | tr '\0' '\1' | wl-copy --type text/plain"; sleep 2
stays && link a "Device $B" | grep -q "'reachable': <true>"
check $? "a text too long to send as a packet stays, and the link stays up"

# A phone's one-time code or a secret text a device sends: put here, marked.
x b "gdbus call --session --dest org.wildos.clipboard --object-path /org/wildos/clipboard/Linked --method org.wildos.LinkedClipboard.Set \"[byte 0x34, 0x32]\" true" >/dev/null
sleep 1.5
pastes b "42" && x b "wl-paste -l" | grep -q x-kde-passwordManagerHint && [ "$(packets a)" = "$a0" ]
check $? "a code put on pc-b is marked secret and not sent on"
sleep 30
! pastes b "42" && [ "$(packets a)" = "$a0" ]
check $? "the code is gone after 30 seconds, and what comes back is not sent"

# The switch.
link b "SetFeature $A clipboard false" >/dev/null; sleep 1
a0=$(packets a); b0=$(packets b)
copy a text/plain="not for b"; ! pastes b "not for b" && [ "$(packets b)" = "$b0" ]
check $? "with Shared clipboard off on pc-b nothing arrives there"
copy b text/plain="not for a"; ! pastes a "not for a" && [ "$(packets a)" = "$a0" ]
check $? "and nothing leaves it"
link b "SetFeature $A clipboard true" >/dev/null; sleep 1
copy a text/plain="on again"; pastes b "on again"
check $? "switched on again, copies cross again"

# Reconnecting: the newer copy wins, and a secret is not offered.
again() { daemon b; for i in $(seq 40); do link b "Device $A" | grep -q "'reachable': <true>" && break; sleep 0.5; done; sleep 2; }
stop b
copy a text/plain="while b was away"
again
pastes b "while b was away"; check $? "what was copied while pc-b was away is there when it is back"
stop b
copy a text/plain="hunter4" x-kde-passwordManagerHint=secret
b0=$(packets b)
again
pastes b "while b was away" && [ "$(packets b)" = "$b0" ]
check $? "a password copied meanwhile is not offered"

# The panel going and coming back.
x a "kill \$(pgrep -x wildos-session)"; sleep 1
x a "nohup wildos-session >>/tmp/panel.log 2>&1 &"; sleep 6
copy a text/plain="after a restart"; pastes b "after a restart"
check $? "sharing goes on after the panel restarts"

if [ "$FAILS" != 0 ]; then
    for n in a b; do echo "--- pc-$n"; x $n "tail -15 /tmp/link.log; grep -v '^\$' /tmp/panel.log | tail -15; tail -5 /tmp/kwin.log /tmp/fakes.err"; done
fi
echo "$FAILS failed"
[ "$FAILS" = 0 ]
