#!/bin/sh
# Runs fstab-cifs on made-up fstab files against stand-ins for modinfo and
# modprobe that log how they were called, so no module is loaded.
set -u
here=$(cd "$(dirname "$0")" && pwd)
helper=$here/../files/libexec/fstab-cifs
work=$(mktemp -d)
bin=$work/bin
mkdir -p "$bin"
log=$work/log

cat > "$bin/modinfo" <<'STUB'
#!/bin/sh
case $3 in
    cifs) echo "netfs,cifs_arc4,cifs_md4" ;;
    cifs_arc4) echo "netfs" ;;
    *) echo ;;
esac
STUB
cat > "$bin/modprobe" <<STUB
#!/bin/sh
echo "\$*" >> "$log"
[ "\${2:-}" != "\${BROKEN:-}" ]
STUB
chmod +x "$bin/modinfo" "$bin/modprobe"

loads="--ignore-install netfs
--ignore-install cifs_arc4
--ignore-install cifs_md4
--ignore-install cifs"
failures=0
# check NAME WANTED-LOG WANTED-EXIT, the fstab on stdin
check() {
    cat > "$work/fstab"
    : > "$log"
    PATH=$bin:/usr/bin:/bin sh "$helper" "$work/fstab" 2>/dev/null; rc=$?
    if [ "$(cat "$log")" != "$2" ] || [ "$rc" != "$3" ]; then
        echo "FAIL $1 (exit $rc): $(cat "$log")"
        failures=$((failures + 1))
    else
        echo "ok   $1"
    fi
}
yes() { printf '%b' "$2" | check "$1" "$loads" 0; }
no() { printf '%b' "$2" | check "$1" "" 0; }

root='UUID=1 / btrfs subvol=@ 0 0\n'
yes "cifs" "$root//nas/media /mnt/media cifs credentials=/etc/c,uid=1000 0 0\n"
yes "smb3" "$root//nas/media /mnt/media smb3 guest 0 0\n"
yes "tabs, indented, no newline at the end" "$root\t//nas/media\t\t/mnt/media \tcifs"
yes "noauto" "//nas/media /mnt/media cifs noauto,user 0 0\n"
yes "automount" "//nas/media /mnt/media cifs x-systemd.automount,_netdev 0 0\n"
yes "escaped spaces" '//nas/My\\040Films /mnt/My\\040Films cifs guest 0 0\n'
yes "type list" "//nas/media /mnt/media cifs,nfs defaults 0 0\n"
yes "type list, last" "//nas/media /mnt/media nfs,smb3 defaults 0 0\n"
yes "a comment before the line" "# shares\n//nas/media /mnt/media cifs guest 0 0\n"

no "no shares" "$root"
no "empty" ""
no "commented out" "#//nas/media /mnt/media cifs guest 0 0\n"
no "commented out, spaced" "  # //nas/media /mnt/media cifs guest 0 0\n#\t//nas cifs cifs\n"
no "cifs in other fields" "cifs /mnt/cifs ext4 cifs 0 0\n/dev/sdb1 cifs ext4 comment=cifs 0 0\n"
no "types that only look like it" "a /a cifsd x 0 0\nb /b nocifs x 0 0\nc /c fuse.cifs x 0 0\nd /d CIFS x 0 0\n"
no "nfs" "nas:/media /mnt/media nfs defaults 0 0\n"
no "unfinished line" "//nas/media cifs\n"

BROKEN=cifs; export BROKEN
printf '//nas/media /mnt/media cifs guest 0 0\n' | check "a module that won't load is reported" "$loads" 1
unset BROKEN

: > "$log"
PATH=$bin:/usr/bin:/bin sh "$helper" "$work/missing"; rc=$?
if [ "$rc" = 0 ] && [ ! -s "$log" ]; then echo "ok   no fstab"; else echo "FAIL no fstab"; failures=$((failures + 1)); fi

exit "$((failures > 0))"
