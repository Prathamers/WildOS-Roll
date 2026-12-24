#!/bin/sh
# The Wi-Fi country from the time zone, against the system's own zone.tab.
set -eu
cd "$(dirname "$0")/.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/usr/share" "$work/etc/wildos" "$work/sys/module/cfg80211/parameters"
ln -s /usr/share/zoneinfo "$work/usr/share/zoneinfo"
printf '#!/bin/sh\necho "$@" > %s/set\n' "$work" > "$work/iw"
chmod +x "$work/iw"
param=$work/sys/module/cfg80211/parameters/ieee80211_regdom
echo 00 > "$param"

check() {
    want=$1 zone=$2
    ln -sfn "/usr/share/zoneinfo/$zone" "$work/etc/localtime"
    : > "$work/set"
    WILDOS_TEST_ROOT=$work WILDOS_TEST_IW=$work/iw sh files/libexec/wifi-country > /dev/null
    got=$(cat "$work/set")
    [ "$got" = "${want:+reg set $want}" ] || { echo "$zone: wanted '$want', got '$got'" >&2; exit 1; }
}

check GB Europe/London
check NO Europe/Oslo
check DE Europe/Berlin
check US America/New_York
check UA Europe/Kiev
check US US/Eastern
check "" Etc/UTC
check "" UTC

echo no > "$work/etc/wildos/wifi-country"
check NO Europe/London
echo off > "$work/etc/wildos/wifi-country"
check "" Europe/London
echo nonsense > "$work/etc/wildos/wifi-country"
check "" Europe/London
: > "$work/etc/wildos/wifi-country"
check GB Europe/London

echo US > "$param"
check "" Europe/London
echo "wifi-country: all passed"
