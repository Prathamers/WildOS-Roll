#!/bin/sh
# Checks who files/no-password keeps to this PC and when the lock screen
# skips the password, against made-up shadow entries.

set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

cat > "$tmp/shadow" <<'EOF'
blank::20000:0:99999:7:::
normal:$y$j9T$salt$hash:20000:0:99999:7:::
locked:!$y$j9T$salt$hash:20000:0:99999:7:::
lockblank:!:20000:0:99999:7:::
starred:*:20000:0:99999:7:::
EOF

cat > "$tmp/getent" <<EOF
#!/bin/sh
grep "^\$2:" "$tmp/shadow"
EOF
cat > "$tmp/id" <<'EOF'
#!/bin/sh
[ "$1" = -un ] && echo "$SIGNED_IN" || echo 1000
EOF
cat > "$tmp/busctl" <<'EOF'
#!/bin/sh
echo "i $MODE"
EOF
cat > "$tmp/unix_chkpwd" <<EOF
#!/bin/sh
grep -q "^\$1::" "$tmp/shadow"
EOF
chmod +x "$tmp/getent" "$tmp/id" "$tmp/busctl" "$tmp/unix_chkpwd"
sed "s|^PATH=|PATH=$tmp:|" "$here/../files/no-password" > "$tmp/no-password"

# expect <0 or 1> <service> <user> [other computer]
expect() {
    got=0
    PAM_SERVICE=$2 PAM_USER=$3 PAM_RHOST=${4:-} sh "$tmp/no-password" || got=1
    [ "$got" = "$1" ] || { echo "no-password: $2 for $3 ${4:-} gave $got, not $1" >&2; exit 1; }
}

export SIGNED_IN=blank MODE=2

# Here at the PC an account without a password goes on to pam_unix.
for service in sddm login sudo su polkit-1; do
    expect 1 "$service" blank
done
# Anything else is refused, and so is a login from another computer.
for service in sshd other cups cockpit xrdp-sesman samba; do
    expect 0 "$service" blank
    for user in normal locked lockblank starred nobody-here; do
        expect 1 "$service" "$user"
    done
done
expect 0 login blank 192.0.2.1
expect 1 other ''
expect 1 other ../blank

# The lock screen, which only ever asks about the person signed in.
expect 0 kde blank
expect 1 kde normal
SIGNED_IN=normal MODE=0
expect 1 kde normal
# A locked password is never taken for no password, whatever AccountsService says.
SIGNED_IN=lockblank MODE=2
expect 1 kde lockblank
SIGNED_IN=blank MODE=0
expect 1 kde blank

# A finger enrolled before the password was removed is not asked for at the
# lock screen; anyone else's still is.
sed -e "s|^PATH=|PATH=$tmp:|" -e "s|^NO_PASSWORD=.*|NO_PASSWORD=$tmp/no-password|" -e "s|^CONF=.*|CONF=$tmp/none|" \
    "$here/../files/fingerprint-turn" > "$tmp/fingerprint-turn"
chmod +x "$tmp/no-password"
finger() {
    got=0
    PAM_SERVICE=kde-fingerprint PAM_USER=$2 sh "$tmp/fingerprint-turn" || got=1
    [ "$got" = "$1" ] || { echo "fingerprint-turn: lock screen for $2 gave $got, not $1" >&2; exit 1; }
}
SIGNED_IN=blank MODE=2
finger 1 blank
SIGNED_IN=normal MODE=0
finger 0 normal
