#!/bin/bash
# The container's side of run.sh: a real IMAP and POP3 server (Dovecot), small
# outgoing servers, the ways a server can fail, then the tests.
set -e
# Docker leaves this near a billion, and programs that close every possible
# file at start take minutes over it.
ulimit -n 4096
here=/src/tests/accounts
work=/tmp/work
mkdir -p $work/pki $work/kept /out
cd $work/pki

# One authority this PC trusts, and certificates that are good, for another
# name, out of date and from nobody it knows.
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=Test authority" -keyout ca.key -out ca.crt 2>/dev/null
openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=Stranger" -keyout stranger.key -out stranger.crt 2>/dev/null
make_cert() { # name, issuer, subject names, validity
    openssl req -newkey rsa:2048 -nodes -subj "/CN=test" -keyout "$1.key" -out "$1.csr" 2>/dev/null
    printf 'subjectAltName=%s\n' "$3" > "$1.ext"
    # shellcheck disable=SC2086
    openssl x509 -req -in "$1.csr" -CA "$2.crt" -CAkey "$2.key" -CAcreateserial -extfile "$1.ext" $4 -out "$1.crt" 2>/dev/null
}
good="DNS:imap.good.test,DNS:mail.good.test,DNS:pop3.good.test,DNS:smtp.good.test,DNS:half.good.test"
make_cert good ca "$good" "-days 20"
make_cert expired ca "$good" "-not_before 20200101000000Z -not_after 20200201000000Z"
make_cert unknown stranger "$good" "-days 20"
cp ca.crt /usr/local/share/ca-certificates/test.crt
update-ca-certificates >/dev/null 2>&1

# No network but this container's own. A pair of links gives it a way out
# that leads nowhere: half.good.test has an IPv6 address behind it that
# swallows everything, and an IPv4 address that works.
ip link add v0 type veth peer name v1
ip link set v0 up
ip link set v1 up
ip addr add 10.77.0.1/24 dev v0
ip -6 addr add fd77::1/64 dev v0 nodad
ip -6 neigh add fd77::dead lladdr 02:00:00:00:00:99 dev v0
ip neigh add 10.77.0.99 lladdr 02:00:00:00:00:99 dev v0
ip route add default via 10.77.0.99
# Dovecot looks up its own full name.
echo "127.0.1.1 $(hostname).test $(hostname)" > /etc/hosts
echo '127.0.0.1 localhost' >> /etc/hosts
cat >> /etc/hosts <<'H'
127.0.0.1 imap.good.test mail.good.test pop3.good.test smtp.good.test wrong.name.test
fd77::dead half.good.test
127.0.0.1 half.good.test
10.77.0.99 void.good.test
H

# Says that names ending in .invalid don't exist and leaves the rest unanswered.
python3 -c "
import socket
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.bind(('127.0.0.1', 53))
while True:
    q, who = s.recvfrom(512)
    if b'\\x07invalid\\x00' in q:
        s.sendto(q[:2] + b'\\x81\\x83' + q[4:6] + b'\\0' * 6 + q[12:q.index(b'\\0', 12) + 5], who)" &
echo 'nameserver 127.0.0.1' > /etc/resolv.conf

useradd -r vmail 2>/dev/null || true
mkdir -p $work/mail
cat > $work/dovecot.conf <<C
dovecot_config_version = 2.4.1
dovecot_storage_version = 2.4.1
protocols = imap pop3
listen = 127.0.0.1
base_dir = $work/run
log_path = $work/dovecot.log
auth_mechanisms = plain login
auth_allow_cleartext = yes
ssl = yes
ssl_server_cert_file = $work/pki/good.crt
ssl_server_key_file = $work/pki/good.key
mail_uid = vmail
mail_gid = vmail
first_valid_uid = 1
mail_driver = maildir
mail_path = $work/mail/%{user | username}
mail_home = $work/mail/%{user | username}
passdb static {
  password = right
}
userdb static {
}
namespace inbox {
  inbox = yes
  separator = /
  mailbox Sent {
    special_use = \Sent
    auto = subscribe
  }
}
C
chown -R vmail $work/mail
dovecot -c $work/dovecot.conf
for n in 1 2 3; do
    printf 'From: Ann <ann@good.test>\r\nTo: me@good.test\r\nSubject: Letter %s\r\nDate: Tue, 22 Dec 2026 10:0%s:00 +0000\r\nMessage-ID: <%s@good.test>\r\n\r\nWords %s\r\n' "$n" "$n" "$n" "$n" |
        doveadm -c $work/dovecot.conf save -u me@good.test
done

pki=$work/pki
smtp() { python3 $here/smtp.py 127.0.0.1 "$1" "$2" $pki/good.crt $pki/good.key "$3" right "$4" $work/kept & }
smtp 465 ssl me@good.test PLAIN,LOGIN
smtp 587 starttls me@good.test PLAIN,LOGIN
smtp 466 ssl me@good.test LOGIN
smtp 467 ssl sender PLAIN
smtp 468 ssl nobody -
# Greets as IMAP with a certificate that is out of date or from nobody known.
for bad in expired:9931 unknown:9932; do
    openssl s_server -quiet -accept "127.0.0.1:${bad#*:}" -cert "$pki/${bad%:*}.crt" -key "$pki/${bad%:*}.key" </dev/zero >/dev/null 2>&1 &
done
# Takes the connection and never says a word.
python3 -c "
import socket, time
s = socket.create_server(('127.0.0.1', 9940))
kept = []
while True: kept.append(s.accept())" &
sleep 1
export WORK=$work
exec dbus-run-session -- bash /src/tests/accounts/cases.sh "$@"
