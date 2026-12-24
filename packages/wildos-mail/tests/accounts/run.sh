#!/bin/bash
# Tests adding and changing mail accounts against real servers, all inside a
# container without a network.
#
#   run.sh <image> <build folder> <output folder> [servers] [edit] [forward] [reply] [preview]
#          [warnings] [find] [groups] [writing] [mute] [searches] [crypt-read] [crypt-write] [crypt-keys] [crypt-auto]
# sender is run by name, in a home with no account yet. crypt-files and
# crypt-pinentry are too, on an image with strace,
# pinentry-qt, xvfb, xdotool, imagemagick, weston and qt6-wayland as well.
#
# The image is the builder image with Mail's build dependencies, wildos-ui,
# dovecot-imapd, dovecot-pop3d, iproute2 and dbus-x11. The build folder holds
# Mail built in it with -DWILDOS_MAIL_ACCOUNT_TESTS=ON.
set -e
package=$(cd "$(dirname "$0")/../.." && pwd)
image=$1 build=$2 out=$3
shift 3
exec docker run --rm --name "${NAME:-mail-accounts}-$$" --network none --cap-add NET_ADMIN --cpus 3 --memory 4g \
    -v "$package":/src:ro -v "$build":/build:ro -v "$out":/out \
    "$image" bash /src/tests/accounts/inside.sh ${@:-servers edit forward reply preview warnings find groups writing mute searches crypt-read crypt-write crypt-keys crypt-auto}
