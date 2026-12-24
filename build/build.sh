#!/bin/bash
# Builds the Wild OS live ISO. Runs inside the builder container (see
# Dockerfile); use build.ps1 or build-iso.sh at the repo root to launch it.
#
#   /src    repo checkout, read-only
#   /work   scratch space on a Docker volume (Windows bind mounts cannot hold
#           device nodes or Linux permissions, so the rootfs must live here)
#   /cache  persistent apt archive cache between builds
#   /out    where the finished ISO is written
#
#   build.sh [--incremental | --packages]
#
# --incremental keeps the root filesystem and the built packages for the next
# run, which then only reinstalls what changed (see incremental.sh).
# --packages stops once the packages for the update repository are in
# /out/debs, without making an image.

set -euo pipefail

# bash reads scripts as it executes them, so editing the checkout during a
# build changes the running build. Work from a snapshot instead.
if [ -z "${WILDOS_SNAPSHOT:-}" ]; then
    rm -rf /tmp/src && mkdir -p /tmp/src
    # site/ is the update repository publish-local.sh clones beside the
    # checkout: hundreds of megabytes the build never reads.
    tar -C /src --exclude=./out --exclude=./.git --exclude=./site -cf - . | tar -C /tmp/src -xf -
    WILDOS_SNAPSHOT=1 exec bash /tmp/src/build/build.sh "$@"
fi

SRC=/tmp/src
WORK=/work
CACHE=/cache/apt
# Patched Debian rebuilds (Calamares, KIO, Kvantum and the rest) are shared by
# every build on this PC when build-iso.sh mounts /rebuilds, so a new
# worktree's build doesn't spend most of an hour making them again.
REBUILDS=/rebuilds
[ -d "$REBUILDS" ] || REBUILDS=/cache
# Compiles go through ccache, shared the same way, so a package whose code
# barely changed recompiles in seconds.
if [ -d /ccache ] && [ -d /usr/lib/ccache ]; then
    export PATH="/usr/lib/ccache:$PATH" CCACHE_DIR=/ccache CCACHE_BASEDIR=/work CCACHE_MAXSIZE=25G CCACHE_COMPILERCHECK=content
fi
# Compiler processes in all, by memory as well as cores: a Qt compile can
# take over a gigabyte, so cores alone would run out of memory first.
mem_kib=$(awk '/MemTotal/ {print $2}' /proc/meminfo)
limit=$(cat /sys/fs/cgroup/memory.max 2>/dev/null || echo max)
[ "$limit" != max ] && [ $(( limit / 1024 )) -lt "$mem_kib" ] && mem_kib=$(( limit / 1024 ))
BUILD_THREADS=$(( mem_kib / 1572864 ))
[ "$BUILD_THREADS" -gt "$(nproc)" ] && BUILD_THREADS=$(nproc)
[ "$BUILD_THREADS" -lt 2 ] && BUILD_THREADS=2
OUT=/out
SUITE=trixie
VOLID=WILDOS
VERSION=$(sed -n '1s/.*(\(.*\)).*/\1/p' "$SRC/packages/wildos-base/debian/changelog")
ISO_NAME="wildos-${VERSION}-amd64.iso"
KICKSECURE_KEY=/usr/share/keyrings/kicksecure-derivative.asc

log() { printf '\n==> [%s] %s\n' "$(date +%T)" "$*"; }

ROOTFS=$WORK/rootfs
SQUASH_LEVEL=19
INCREMENTAL=0
PACKAGES_ONLY=0
[ "${1:-}" = --packages ] && PACKAGES_ONLY=1
if [ "${1:-}" = --incremental ]; then
    INCREMENTAL=1
    source "$SRC/build/incremental.sh"
    ROOTFS=$INC/rootfs
fi

# Builds take turns, one at a time on this PC unless WILDOS_BUILD_SLOTS allows
# more. The cache is shared by every build, so locks in it make a further
# build wait instead of slowing every build and starving the test VMs of
# memory. A publish (WILDOS_PUBLISH=1) has a slot of its own, so an update
# never queues behind work in progress; publishes take turns with each other.
mkdir -p /cache
if [ "${WILDOS_PUBLISH:-}" = 1 ]; then
    slots=(.publish-lock)
else
    slots=(.build-lock)
    for ((n = 2; n <= ${WILDOS_BUILD_SLOTS:-1}; n++)); do slots+=(".build-lock-$n"); done
fi
slot=
while [ -z "$slot" ]; do
    for try in "${slots[@]}"; do
        exec 9>"/cache/$try"
        if flock -n 9; then slot=$try; break; fi
        exec 9>&-
    done
    [ -n "$slot" ] && break
    if [ -z "${waited:-}" ]; then
        log "Waiting for a build slot. Building now:"
        for try in "${slots[@]}"; do sed 's/^/    /' "/cache/$try.who" 2>/dev/null || true; done
        waited=1
    fi
    # With one slot, wait on its lock itself rather than asking again and again.
    if [ "${#slots[@]}" = 1 ]; then
        exec 9>"/cache/${slots[0]}"
        flock 9
        slot=${slots[0]}
    else
        sleep 5
    fi
done
echo "${WILDOS_ONLY:-every package} from ${WILDOS_CHECKOUT:-a checkout}, since $(date +%T)" > "/cache/$slot.who"
# Which checkout this scratch volume belongs to, so volumes left behind by
# deleted worktrees can be found and removed.
[ -n "${WILDOS_CHECKOUT:-}" ] && echo "$WILDOS_CHECKOUT" > "$WORK/.checkout"

log "Wild OS $VERSION"
rm -rf "$WORK/pkgsrc" "$WORK/repo" "$WORK/rootfs" "$WORK/iso"
mkdir -p "$WORK/pkgsrc" "$WORK/repo" "$WORK/iso" "$CACHE" "$OUT"

# A pinned or default app that no package brings is otherwise only noticed
# by someone missing it from Start on a new PC. Seconds, so every build runs
# it, --packages ones too; the image is checked again once it is put together.
python3 "$SRC/tools/check-apps.py"

# A wheel handler that only listens to a mouse passes every offscreen test
# and never runs on Wayland.
python3 "$SRC/tools/check-wheels.py"

log "Building Wild OS packages"
cp -r "$SRC/packages/." "$WORK/pkgsrc/"
# Artwork has one master copy at the repo root; packages that ship it build
# their sizes and formats from it.
rm -rf "$WORK/pkgsrc/wildos-branding/branding"
cp -r "$SRC/branding" "$WORK/pkgsrc/wildos-branding/branding"
# Remote is built on Windows mode's Remote Desktop engine. Its own copy
# makes its build stand alone and changes the package's hash whenever the
# engine changes, so an incremental build rebuilds it too.
rm -rf "$WORK/pkgsrc/wildos-remote/rdp-engine"
mkdir -p "$WORK/pkgsrc/wildos-remote/rdp-engine"
cp -r "$SRC/packages/wildos-rdp/engine.cmake" "$SRC/packages/wildos-rdp/src" "$WORK/pkgsrc/wildos-remote/rdp-engine/"
# Windows bind mounts report every file as executable. debhelper treats an
# executable debian/install as a script and installs its output instead of its
# contents, which silently produces empty packages.
find "$WORK/pkgsrc" -type f -exec chmod 0644 {} +
chmod 0755 "$WORK"/pkgsrc/*/debian/rules
# A build that feeds the update repository carries a revision (CI passes
# the commit count), so each one is a newer version than the last and apt
# offers it as an update. Local and incremental builds keep the plain
# version, and with it their package cache.
#
# The top entry's date becomes the build time too. debhelper clamps every
# file's mtime to that date, and Qt's QML disk cache (plasmashell keeps one in
# ~/.cache/plasmashell/qmlcache) only recompiles a file whose mtime changed,
# so with a fixed date an update kept running the old compiled taskbar.
# The version suffix of a Debian package Wild OS rebuilds with its own patches
# (build/patches/<name>): +wildosN, where N counts the commits that changed
# those patches, so a rebuild with changed patches is always a newer version.
# With one version for two different builds, apt keeps the build a computer
# has while PackageKit offers the published one as an update for ever.
# build-iso.sh counts them (the builder has no git) and passes
# WILDOS_PATCH_COUNTS="calamares=1 kvantum=2 ..."; without it the count is 1.
wildos_suffix() {
    local entry n=
    for entry in ${WILDOS_PATCH_COUNTS:-}; do
        [ "${entry%%=*}" = "$1" ] && n=${entry#*=}
    done
    echo "+wildos${n:-1}"
}

# A release image carries Wild OS's packages exactly as the update repository
# has them. Rebuilding them stamped every one with the release's own +rN,
# higher than the published copies of unchanged packages, and a fresh install
# was then offered dozens of "updates" to identical packages with lower
# numbers (deb.wildos.io is pinned above everything). A source whose version
# is published, every one of its packages, is taken from there and checked
# against the repository's SHA-256 sums; anything not published is built.
# WILDOS_PACKAGES_CHANNEL=beta takes them from beta, for an image made ready
# before the day's build reaches stable.
if [ -n "${WILDOS_PACKAGES_FROM:-}" ]; then
    log "Taking published Wild OS packages from $WILDOS_PACKAGES_FROM"
    # As tools/fetch-rebuilds.sh does: the builder has Python, not curl.
    fetch() {
        python3 -I -c 'import sys, urllib.request, shutil
with urllib.request.urlopen(sys.argv[1], timeout=120) as r, open(sys.argv[2], "wb") as f:
    shutil.copyfileobj(r, f, 1 << 20)' "$1" "$2" || { echo "ERROR: could not download $1" >&2; exit 1; }
    }
    index="$WORK/published-Packages"
    fetch "$WILDOS_PACKAGES_FROM/dists/${WILDOS_PACKAGES_CHANNEL:-stable}/main/binary-amd64/Packages" "$index"
    published_srcs=
    for pkg in "$WORK"/pkgsrc/*/; do
        [ -e "$pkg/NOT-READY" ] && continue
        ver=$(dpkg-parsechangelog -l "$pkg/debian/changelog" -S Version)
        bins=$(sed -n 's/^Package:[[:space:]]*//p' "$pkg/debian/control")
        files=()
        for bin in $bins; do
            entry=$(awk -v p="$bin" -v v="$ver" '
                /^Package: /{name=$2} /^Version: /{version=$2} /^Filename: /{file=$2} /^SHA256: /{sum=$2}
                /^$/{ if (name == p && (version == v || index(version, v "+r") == 1)) print file, sum; name="" }
                END{ if (name == p && (version == v || index(version, v "+r") == 1)) print file, sum }' "$index" | tail -n 1)
            [ -n "$entry" ] || { files=(); break; }
            files+=("$entry")
        done
        [ "${#files[@]}" -gt 0 ] || continue
        for entry in "${files[@]}"; do
            file=${entry% *}
            sum=${entry#* }
            fetch "$WILDOS_PACKAGES_FROM/$file" "$WORK/repo/$(basename "$file")"
            echo "$sum  $WORK/repo/$(basename "$file")" | sha256sum -c --quiet \
                || { echo "ERROR: $file does not match the repository's checksum" >&2; exit 1; }
        done
        published_srcs="$published_srcs $(basename "$pkg")"
    done
    log "Published, not rebuilt:${published_srcs:- none}"
    # The rest are built as usual.
    for name in $published_srcs; do touch "$WORK/pkgsrc/$name/PUBLISHED"; done
fi

if [ -n "${WILDOS_REVISION:-}" ]; then
    stamp=$(date -R)
    for changelog in "$WORK"/pkgsrc/*/debian/changelog; do
        sed -i -e "1s/(\([^)]*\))/(\1+r$WILDOS_REVISION)/" \
            -e "0,/^ -- /s/^\( -- .*>\)  .*/\1  $stamp/" "$changelog"
    done
fi
# wildos-shell's KWin effects load only into the exact KWin they were built
# against, and the builder image keeps the KWin it was made with. So KWin
# is brought up to Debian's current version first: otherwise a Debian KWin
# update left wildos-shell depending on the old one, which held KWin back on
# every PC and stopped the image from installing.
if [ ! -e "$WORK/pkgsrc/wildos-shell/PUBLISHED" ]; then
    apt-get update -qq
    kwin_bins=$(dpkg-query -W -f='${binary:Package} ${source:Package}\n' | awk '$2 == "kwin" { print $1 }')
    # shellcheck disable=SC2086
    [ -z "$kwin_bins" ] || DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --only-upgrade $kwin_bins >/dev/null
    log "KWin for wildos-shell: $(dpkg-query -W -f='${Version}' libkwin6 2>/dev/null)"
fi
if [ "$INCREMENTAL" = 1 ]; then
    inc_build_packages
else
    # Several packages at once: much of a package build (debhelper, QML
    # caches, compressing) uses one core, so one at a time leaves most of
    # them idle. Each keeps its own log, shown if it fails.
    # Counted here: `jobs` inside $(...) sees no jobs, which once let the
    # build carry on before the packages were made.
    max_jobs=$(( $(nproc) / 4 ))
    [ "$max_jobs" -lt 2 ] && max_jobs=2
    # BUILD_THREADS (cores and memory) is shared out between the packages
    # building at once, not handed to each one in full: 6 packages each told
    # to use all 24 cores asked for 144 compilers at a time.
    todo=0
    for pkg in "$WORK"/pkgsrc/*/; do
        [ -e "$pkg/NOT-READY" ] && continue
        [ -e "$pkg/PUBLISHED" ] && continue
        if [ -n "${WILDOS_ONLY+set}" ] && [[ " $WILDOS_ONLY " != *" $(basename "$pkg") "* ]]; then continue; fi
        todo=$((todo + 1))
    done
    if [ "$todo" -gt 0 ] && [ "$todo" -lt "$max_jobs" ]; then max_jobs=$todo; fi
    threads=$(( BUILD_THREADS / max_jobs ))
    [ "$threads" -lt 1 ] && threads=1
    failed=0
    running=0
    built=()
    for pkg in "$WORK"/pkgsrc/*/; do
        # Work in progress is kept out of the image until it is ready.
        [ -e "$pkg/NOT-READY" ] && continue
        # Already in the image as published (WILDOS_PACKAGES_FROM).
        [ -e "$pkg/PUBLISHED" ] && continue
        # WILDOS_ONLY, when set, names the packages to build (an update that
        # reuses the rest as published).
        if [ -n "${WILDOS_ONLY+set}" ] && [[ " $WILDOS_ONLY " != *" $(basename "$pkg") "* ]]; then
            continue
        fi
        if [ "$running" -ge "$max_jobs" ]; then
            wait -n || failed=1
            running=$((running - 1))
        fi
        name=$(basename "$pkg")
        built+=("$name")
        (cd "$pkg" && DEB_BUILD_OPTIONS="parallel=$threads" dpkg-buildpackage -us -uc -b -d -tc >"$WORK/build-$name.log" 2>&1 \
            || { echo "ERROR: $name failed to build:" >&2; tail -40 "$WORK/build-$name.log" >&2; exit 1; }) &
        running=$((running + 1))
    done
    while [ "$running" -gt 0 ]; do
        wait -n || failed=1
        running=$((running - 1))
    done
    [ "$failed" = 0 ] || exit 1
    rm -f "$WORK"/build-*.log
fi
find "$WORK/pkgsrc" -maxdepth 1 -name '*.deb' -exec mv {} "$WORK/repo/" \;
# Every package asked for has to have come out of it.
for name in "${built[@]:-}"; do
    [ -z "$name" ] && continue
    ls "$WORK/repo/${name}_"*.deb >/dev/null 2>&1 || { echo "ERROR: no package came out of $name" >&2; exit 1; }
done

# Debian's plymouth declares "Conflicts: console-common", which Kicksecure's
# core layer depends on. The two share no files: the conflict dates from
# console-common's old init script loading keymaps while the boot splash held
# the console, and systemd systems no longer run that script. Republish
# plymouth with only that line removed and a +wildos1 version so apt prefers
# it. When Debian updates plymouth, this picks up the new version on the next
# build, and installed systems get it from the Wild OS update repository.
(
    cd "$WORK"
    # The builder image drops its package lists to stay small.
    apt-get update -qq
    apt-get download -qq plymouth
    deb=$(ls plymouth_*.deb)
    rm -rf plymouth-repack && dpkg-deb -R "$deb" plymouth-repack
    control=plymouth-repack/DEBIAN/control
    sed -i '/^Conflicts: console-common$/d' "$control"
    sed -i 's/^Version: \(.*\)$/Version: \1+wildos1/' "$control"
    if grep -q "console-common" "$control"; then
        echo "ERROR: plymouth's control file changed shape; update the repack" >&2
        exit 1
    fi
    dpkg-deb -b plymouth-repack "$WORK/repo/" >/dev/null
    rm -rf plymouth-repack "$deb"
    # plymouth-label holds the boot splash's text plugins and wants exactly
    # Debian's plymouth version, so it needs the same +wildos1. Without it
    # the start-up screen has no way to draw text and shows boxes instead.
    apt-get download -qq plymouth-label
    deb=$(ls plymouth-label_*.deb)
    rm -rf label-repack && dpkg-deb -R "$deb" label-repack
    control=label-repack/DEBIAN/control
    sed -i 's/^Version: \(.*\)$/Version: \1+wildos1/' "$control"
    sed -i 's/plymouth (= \([^)]*\))/plymouth (= \1+wildos1)/' "$control"
    if ! grep -q "plymouth (= .*+wildos1)" "$control"; then
        echo "ERROR: plymouth-label's control file changed shape; update the repack" >&2
        exit 1
    fi
    dpkg-deb -b label-repack "$WORK/repo/" >/dev/null
    rm -rf label-repack "$deb"
)
# Calamares with Wild OS's patches from build/patches/calamares, versioned
# +wildos1 so apt prefers it. Building Calamares takes several minutes, so
# the result is kept in the cache and rebuilt only when Debian's version or
# the patches change.
(
    cd "$WORK"
    version=$(apt-cache policy calamares | sed -n 's/^  Candidate: //p')
    stamp=$(cat "$SRC"/build/patches/calamares/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/calamares/$version$(wildos_suffix calamares)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Calamares $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq calamares >/dev/null
        rm -rf calamares-src && mkdir calamares-src && cd calamares-src
        apt-get source -qq "calamares=$version" >/dev/null
        cd calamares-*/
        # Calamares falls back to Qt6 only when Qt5 is missing, and the
        # builder has Qt5's development files for LibreOffice, so ask for Qt6.
        sed -i 's/-DKDE_INSTALL_USE_QT_SYS_PATHS=ON/& -DWITH_QT6=ON/' debian/rules
        grep -q -- -DWITH_QT6=ON debian/rules || { echo "Could not set WITH_QT6 in Calamares' debian/rules" >&2; exit 1; }
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/calamares/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'calamares (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix calamares)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/calamares" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../calamares_*+wildos*_*.deb "$fill/"
        cd "$WORK" && rm -rf calamares-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Kvantum, the engine that draws Qt and KDE apps with the WildOS theme, with
# the patches from build/patches/kvantum (solid primary buttons, rounded
# menus with tight padding, the accent from Settings). Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy qt-style-kvantum | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy qt-style-kvantum | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kvantum/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kvantum/$version$(wildos_suffix kvantum)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Kvantum $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "qt-style-kvantum=$version" >/dev/null
        rm -rf kvantum-src && mkdir kvantum-src && cd kvantum-src
        apt-get source -qq "qt-style-kvantum=$version" >/dev/null
        cd kvantum-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kvantum/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kvantum (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kvantum)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kvantum" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kvantum-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# MangoHud, which draws the performance overlay in Settings > Steam and
# games, from Debian's newer release: trixie's 0.7.2 draws HDR games' overlay
# in SDR colours (grey, washed out), 0.8 converts them for HDR10 and scRGB.
# Debian's own source for it, pinned by checksum, with the patches from
# build/patches/mangohud. Cached like Kvantum.
(
    cd "$WORK"
    package=mangohud
    dsc=mangohud_0.8.4+dfsg-1.dsc
    dsc_sha256=7b5c4e0c7d538ca3369ad20395e94206da52d98cd4a770317465705fc0d95870
    version=0.8.4+dfsg-1
    stamp=$(cat "$SRC"/build/patches/mangohud/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/mangohud/$version$(wildos_suffix mangohud)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched MangoHud $version"
        rm -rf mangohud-src && mkdir mangohud-src && cd mangohud-src
        pool=https://deb.debian.org/debian/pool/main/m/mangohud
        # The builder has Python, not curl.
        get() {
            python3 -I -c 'import sys, urllib.request, shutil
with urllib.request.urlopen(sys.argv[1], timeout=120) as r, open(sys.argv[2], "wb") as f:
    shutil.copyfileobj(r, f, 1 << 20)' "$pool/$1" "$1"
        }
        get "$dsc"
        echo "$dsc_sha256  $dsc" | sha256sum -c --quiet
        # The .dsc names its files with their checksums, which dpkg-source
        # checks as it unpacks.
        sed -n '/^Checksums-Sha256:/,/^[^ ]/p' "$dsc" | awk 'NF == 3 {print $3}' | while read -r f; do
            get "$f"
        done
        dpkg-source -x "$dsc" mangohud >/dev/null
        cd mangohud
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq . >/dev/null
        for patch in "$SRC"/build/patches/mangohud/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'mangohud (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix mangohud)" "$SUITE"
            printf '  * Debian %s rebuilt for %s.\n' "$version" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/mangohud" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b -Pnocheck >/dev/null
        # And for i386, the same version, which 32-bit games load and which
        # apt only installs beside the 64-bit one when the versions match.
        # Cross-built; the i386 build tools go again after, so the packages
        # built next see the same system as before.
        dpkg --add-architecture i386
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get install -y -qq crossbuild-essential-i386 >/dev/null
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq -a i386 . >/dev/null
        DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -B -a i386 -Pnocheck >/dev/null
        # libgcc-s1:i386 is marked protected; only i386 packages go here, in
        # the throwaway build container, so apt is told that is meant.
        DEBIAN_FRONTEND=noninteractive apt-get purge -y -qq --allow-remove-essential crossbuild-essential-i386 \
            $(dpkg-query -W -f '${binary:Package}\n' | grep ':i386$') >/dev/null
        DEBIAN_FRONTEND=noninteractive apt-get autoremove -y -qq >/dev/null
        dpkg --remove-architecture i386
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../mangohud_*+wildos[0-9]*_amd64.deb ../mangohud_*+wildos[0-9]*_i386.deb "$fill/"
        cd "$WORK" && rm -rf mangohud-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# QTermWidget, the terminal inside Wild OS Terminal, with the patches from
# build/patches/qtermwidget (the cursor follows a word an input method such
# as Vietnamese Telex is still composing). Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy libqtermwidget6-2 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libqtermwidget6-2 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/qtermwidget/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/qtermwidget/$version$(wildos_suffix qtermwidget)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched QTermWidget $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "qtermwidget=$version" >/dev/null
        rm -rf qtermwidget-src && mkdir qtermwidget-src && cd qtermwidget-src
        apt-get source -qq "qtermwidget=$version" >/dev/null
        cd qtermwidget-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/qtermwidget/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'qtermwidget (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix qtermwidget)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/qtermwidget" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf qtermwidget-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KIO, the file library every KDE app copies and moves files with, with the
# patches from build/patches/kio: a name clash asks in the Wild OS clash
# dialog (wildos-portal) instead of KIO's own. All of KIO's packages are
# republished +wildos1, since they require each other's exact version.
# Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy libkf6kiocore6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkf6kiocore6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kio/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kio/$version$(wildos_suffix kio)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KIO $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-kio=$version" >/dev/null
        rm -rf kio-src && mkdir kio-src && cd kio-src
        apt-get source -qq "kf6-kio=$version" >/dev/null
        cd kf6-kio-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kio/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-kio (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kio)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kio" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kio-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Plasma's workspace, with the patches from build/patches/plasma-workspace:
# notification pictures that Flatpak apps save in their own /tmp are found,
# and the taskbar survives a tray app closing.
# All of its packages are republished +wildosN, since they require each
# other's exact version. Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy plasma-workspace | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy plasma-workspace | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/plasma-workspace/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/plasma-workspace/$version$(wildos_suffix plasma-workspace)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Plasma workspace $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "plasma-workspace=$version" >/dev/null
        rm -rf plasma-workspace-src && mkdir plasma-workspace-src && cd plasma-workspace-src
        apt-get source -qq "plasma-workspace=$version" >/dev/null
        cd plasma-workspace-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/plasma-workspace/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'plasma-workspace (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix plasma-workspace)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/plasma-workspace" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf plasma-workspace-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# LibreOffice, which Write, Tables and Slides are, with the patches from
# build/patches/libreoffice: the Wild OS ribbon, style cards, Tables' formula
# bar, sheet tabs and headings, the three apps' status bars, Slides' presenter
# view, and no empty window while a document loads. The patched code is mostly in libmergedlo.so in libreoffice-core,
# and every LibreOffice package built for the architecture requires that
# exact version of it, so all of them are rebuilt +wildosN; the build-arch
# half of Debian's build is enough for those (no help, no language packs).
# libreoffice-writer and -calc also require their uiconfig package at
# exactly the same version: those are architecture-independent, so Debian's
# own are republished at the new version with the few files the patches
# change (the status bar layouts) taken from this build.
# Cached by the patches and Debian's version like Calamares: the first
# build compiles all of LibreOffice once (about 70 minutes at six jobs in a
# 10 GB build, and 35 GB of scratch space), later builds reuse it until the
# patches or Debian's LibreOffice change, and a build after a patch change
# takes most of its objects from LibreOffice's own compiler cache.
(
    cd "$WORK"
    version=$(apt-cache policy libreoffice-core | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libreoffice-core | sed -n 's/^  Candidate: //p')
    fi
    # build/hold/libreoffice names a Debian version to stay on while the
    # patches are ported to a newer one. libreoffice-common from the newer
    # version Breaks the held libreoffice-core, so an update would remove
    # Write, Tables and Slides; Debian's own libreoffice-common and
    # uiconfig-common at the held version are published beside the rebuild
    # and the update pin keeps them. Debian's archive drops them once the
    # newer version is out, so they are put in the cached rebuild by hand.
    held=
    if [ -s "$SRC/build/hold/libreoffice" ]; then
        held=$(tr -d ' \n' < "$SRC/build/hold/libreoffice")
        version=$held
    fi
    stamp=$(cat "$SRC"/build/patches/libreoffice/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/libreoffice/$version$(wildos_suffix libreoffice)-$stamp"
    if [ -n "$held" ]; then
        for pkg in libreoffice-common libreoffice-uiconfig-common; do
            if ! ls "$cached/${pkg}_${held#*:}_all.deb" >/dev/null 2>&1; then
                echo "ERROR: LibreOffice is held at $held but $cached has no ${pkg}_${held#*:}_all.deb" >&2
                exit 1
            fi
        done
    fi
    if [ ! -d "$cached" ]; then
        log "Building patched LibreOffice $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        echo "deb-src http://deb.debian.org/debian-security $SUITE-security main" >> /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        profiles="nocheck nodoc noinsttest"
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq -P "${profiles// /,}" "libreoffice=$version" >/dev/null
        rm -rf lo-src && mkdir lo-src && cd lo-src
        apt-get source -qq "libreoffice=$version" >/dev/null
        cd libreoffice-*/
        for patch in "$SRC"/build/patches/libreoffice/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'libreoffice (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix libreoffice)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/libreoffice" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        # On amd64 Debian compiles everything twice, first without a GUI for
        # the -nogui packages; Wild OS ships none of those. LibreOffice keeps
        # a compiler cache of its own beside the shared one (its objects
        # alone would fill that and push out everything else's), so a patch
        # change recompiles only the files it touches rather than all of
        # LibreOffice.
        lo_build() {
            CCACHE_DIR=/ccache/libreoffice CCACHE_MAXSIZE=40G \
            DEB_BUILD_PROFILES="$profiles" DEB_BUILD_OPTIONS="nocheck nodoc noautodbgsym parallel=$BUILD_THREADS" \
                dpkg-buildpackage -us -uc -B "$@" -R'debian/rules BUILD_NOGUI_PACKAGES=n' >/dev/null
        }
        # The built tree is kept in the work volume (lo-tree) with a list of
        # its source files' checksums. Debian's next security update then
        # changes only the files it touches in that tree and runs make
        # there, which rebuilds what depends on them instead of configuring,
        # compiling (even from the compiler cache), linking and packaging
        # all of LibreOffice again. Anything that goes wrong on the way falls
        # back to building the fresh source in full. The tree stays at the
        # same depth under /work, so the compiler cache (CCACHE_BASEDIR=/work)
        # matches either way.
        tree=$WORK/lo-tree
        name=$(basename "$PWD")
        find . -type f ! -path './debian/stampdir/*' -print0 | sort -z | xargs -0 md5sum > "$WORK/lo-src.md5"
        incremental=0
        if [ -f "$tree/source.md5" ] && [ -d "$tree/$name/instdir" ]; then
            log "Updating the kept LibreOffice build to $version"
            fresh=$PWD
            comm -13 <(sort "$tree/source.md5") <(sort "$WORK/lo-src.md5") | sed 's/^[0-9a-f]*  //' > "$WORK/lo-changed"
            # The kept tree has every patch applied, so a patch that changed
            # (Wild OS's or a new one of Debian's) would never be applied
            # again: the patches from the first one that differs on are
            # taken off first, from quilt's own copies of the files, and put
            # back once the new ones are in.
            requilt() {
                local i=0 p prev=
                mapfile -t applied < .pc/applied-patches
                mapfile -t series < <(sed -e 's/[[:space:]]*#.*//' -e '/^[[:space:]]*$/d' "$fresh/debian/patches/series")
                for p in "${applied[@]}"; do
                    if [ "$p" != "${series[$i]:-}" ] || grep -qxF "debian/patches/$p" "$WORK/lo-changed"; then
                        if [ -z "$prev" ]; then quilt pop -a -f -q; else quilt pop -f -q "$prev"; fi
                        return
                    fi
                    prev=$p
                    i=$((i + 1))
                done
            }
            command -v quilt >/dev/null || DEBIAN_FRONTEND=noninteractive apt-get install -y -qq quilt >/dev/null
            if (cd "$tree/$name" && QUILT_PATCHES=debian/patches requilt >/dev/null); then
                comm -23 <(sed 's/^[0-9a-f]*  //' "$tree/source.md5" | sort) <(sed 's/^[0-9a-f]*  //' "$WORK/lo-src.md5" | sort) \
                    | while IFS= read -r f; do rm -f "$tree/$name/$f"; done
                # Copied with a new modification time, so make sees each as changed.
                while IFS= read -r f; do
                    mkdir -p "$tree/$name/$(dirname "$f")"
                    cp --preserve=mode "$fresh/$f" "$tree/$name/$f"
                done < "$WORK/lo-changed"
                log "$(wc -l < "$WORK/lo-changed") LibreOffice source files changed"
                cd "$tree/$name"
                # Debian's rules skip any step whose stamp is there; all but the
                # first (links and permissions) run again.
                find debian/stampdir -type f ! -name prepare -delete
                rm -f ../*.deb ../*.ddeb ../*.changes ../*.buildinfo
                # quilt says 2 when every patch was already on.
                pushed=0
                QUILT_PATCHES=debian/patches quilt push -a -q --fuzz=0 >/dev/null || pushed=$?
                if { [ "$pushed" = 0 ] || [ "$pushed" = 2 ]; } && lo_build -nc; then
                    incremental=1
                else
                    echo "WARNING: the incremental LibreOffice build failed; building it in full" >&2
                    cd "$fresh"
                fi
            else
                echo "WARNING: the kept LibreOffice build's patches could not be taken off; building it in full" >&2
            fi
        fi
        if [ "$incremental" = 0 ]; then
            rm -rf "$tree" && mkdir -p "$tree"
            mv "$PWD" "$tree/$name"
            cd "$tree/$name"
            lo_build
        fi
        cp "$WORK/lo-src.md5" "$tree/source.md5"
        # Filled under another name and renamed when complete, so a build
        # that stops half way is not taken for a finished one next time.
        part="$cached.part"
        rm -rf "$part" && mkdir -p "$part"
        cp ../*+wildos[0-9]*_*.deb "$part/"
        rm -f "$part"/*dbgsym* "$part"/*-tests_* "$part"/*-smoketest-*
        built="$PWD/instdir/share/config/soffice.cfg"
        # The uiconfig packages the rebuilt ones require, republished at the
        # new version. Only those: libreoffice-common, which is not rebuilt,
        # requires Debian's uiconfig-common at Debian's version.
        mkdir -p "$WORK/lo-uiconfig" && cd "$WORK/lo-uiconfig"
        for pkg in $(for deb in "$part"/*.deb; do dpkg-deb -f "$deb" Depends; done |
                     { grep -o 'libreoffice-uiconfig-[a-z-]*' || true; } | sort -u); do
            apt-get download -qq "$pkg=$version"
            deb=$(ls "${pkg}"_*.deb)
            dpkg-deb -R "$deb" repack
            cfg=repack/usr/lib/libreoffice/share/config/soffice.cfg
            if [ -d "$cfg" ]; then
                (cd "$cfg" && find . -type f) | while read -r f; do
                    if [ -f "$built/$f" ] && ! cmp -s "$built/$f" "$cfg/$f"; then
                        cp "$built/$f" "$cfg/$f"
                    fi
                done
            fi
            (cd repack && find usr -type f -exec md5sum {} + > DEBIAN/md5sums)
            sed -i "s/^Version: .*/Version: $version$(wildos_suffix libreoffice)/" repack/DEBIAN/control
            dpkg-deb -b repack "$part/" >/dev/null
            rm -rf repack "$deb"
        done
        cd "$WORK" && rm -rf lo-uiconfig lo-src
        mv "$part" "$cached"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# libfprint with the patches from build/patches/libfprint: the open driver for
# the Goodix 27c6:533c reader in the Dell XPS 13 9300 and 9310 (never writes
# a key or firmware to the sensor) and 27c6:5395 in the Precision 5540 and
# XPS 15 7590 (writes its own pairing key, never firmware), and Elan
# swipe readers asking for a swipe again when a calibration slips instead of
# ending an enrolment, the validity driver for the Synaptics 06cb:009a
# reader in ThinkPads and 06cb:00b7 in HP's G6 laptops (their data is in
# wildos-validity-data), and the egis0575 driver for the EgisTec EH575 swipe
# reader in Acer Swift 3 laptops. Every other reader Debian's libfprint
# drives is unchanged. Its own test suite
# runs once, when the rebuild is made. Republished +wildos1 like KIO, since
# its packages require each other's exact version. Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy libfprint-2-2 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libfprint-2-2 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$( (cat "$SRC"/build/patches/libfprint/*.patch; cd "$SRC"/build/patches/libfprint/files && find . -type f | sort | xargs cat) | sha256sum | cut -c1-12)
    cached="$REBUILDS/libfprint/$version$(wildos_suffix libfprint)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched libfprint $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "libfprint=$version" >/dev/null
        rm -rf libfprint-src && mkdir libfprint-src && cd libfprint-src
        apt-get source -qq "libfprint=$version" >/dev/null
        cd libfprint-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/libfprint/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        # Binary test data a quilt patch can't carry, such as a USB replay.
        cp -r "$SRC"/build/patches/libfprint/files/. .
        cat >> debian/copyright <<'COPYRIGHT'

Added by Wild OS: libfprint/drivers/goodix53x5 and tests/test-goodix53x5-*,
from https://github.com/seaweeduk/goodix53x5-libfprint pull request 334.
Copyright © 2024-2026 goodix-fp-linux-dev contributors, under the same
licence as the rest of libfprint (LGPL 2.1 or any later version).

Added by Wild OS: libfprint/drivers/validity, tests/test-validity.c and
tests/validity, from https://gitlab.freedesktop.org/libfprint/libfprint
merge request 626 (continuing merge request 579). Copyright © 2024-2026
libfprint contributors, under the same licence as the rest of libfprint
(LGPL 2.1 or any later version).

Added by Wild OS: libfprint/drivers/egis0575.c, libfprint/drivers/egis0575.h
and tests/egis0575, from https://gitlab.freedesktop.org/libfprint/libfprint
merge request 695 (continuing merge requests 357 and 317). Copyright © 2021
Animesh Sahu, © 2022 Nils Schötteler, © 2026 Aleksandr Zharov, under
the same licence as the rest of libfprint (LGPL 2.1 or any later version).
COPYRIGHT
        {
            printf 'libfprint (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix libfprint)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/libfprint" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -B >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym* "$fill"/*-tests_*
        cd "$WORK" && rm -rf libfprint-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# libinput with the patches from build/patches/libinput: edge motion, so a
# drag (a button or the clickpad held down, or tap-and-drag) keeps going
# while the finger rests at the edge of the touchpad, as on Windows, and
# four-finger holds that start quickly enough to tell a four-finger tap. Its
# test suite needs input devices the builder doesn't give it, so it runs by
# hand when the patch changes (nocheck here). Republished +wildos1 like KIO,
# since its packages require each other's exact version. Cached like
# Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy libinput10 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libinput10 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/libinput/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/libinput/$version$(wildos_suffix libinput)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched libinput $version"
        # libinput's updates reach Debian through the security archive
        # first, so its source is looked for there too.
        printf 'deb-src http://deb.debian.org/debian %s main\ndeb-src http://deb.debian.org/debian-security %s-security main\n' "$SUITE" "$SUITE" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "libinput=$version" >/dev/null
        rm -rf libinput-src && mkdir libinput-src && cd libinput-src
        apt-get source -qq "libinput=$version" >/dev/null
        cd libinput-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/libinput/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        cat >> debian/copyright <<'COPYRIGHT'

Added by Wild OS: src/evdev-mt-touchpad-edge-motion.c, based on the edge
motion in https://github.com/qwertysd-cmd/my_libinput (branch edge-motion).
Copyright © 2014-2015 QWERTYSD-CMD, © 2026 Wild OS Developers, under the
same MIT licence as the rest of libinput.
COPYRIGHT
        {
            printf 'libinput (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix libinput)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/libinput" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        # noudeb: the installer's udeb is no use to Wild OS.
        DEB_BUILD_PROFILES=noudeb DEB_BUILD_OPTIONS="nocheck parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf libinput-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Flatpak with the patch from build/patches/flatpak: apps that start at
# sign-in no longer fail when other programs rename files at that moment
# (#444). Flatpak's fixes are mostly security ones, so wildos.pref lets a
# newer Debian version replace this one until the next build has it patched.
(
    cd "$WORK"
    version=$(apt-cache policy flatpak | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy flatpak | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/flatpak/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/flatpak/$version$(wildos_suffix flatpak)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Flatpak $version"
        printf 'deb-src http://deb.debian.org/debian %s main\ndeb-src http://deb.debian.org/debian-security %s-security main\n' "$SUITE" "$SUITE" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq -P nocheck,nodoc,noinsttest --only-source "flatpak=$version" >/dev/null
        rm -rf flatpak-src && mkdir flatpak-src && cd flatpak-src
        apt-get source -qq --only-source "flatpak=$version" >/dev/null
        cd flatpak-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/flatpak/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'flatpak (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix flatpak)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/flatpak" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_PROFILES="nocheck nodoc noinsttest" DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -B >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../flatpak_*+wildos[0-9]*_*.deb ../libflatpak0_*+wildos[0-9]*_*.deb ../gir1.2-flatpak-1.0_*+wildos[0-9]*_*.deb "$fill/"
        cd "$WORK" && rm -rf flatpak-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# FreeRDP, which Windows mode's own client (wildos-rdp) is built on, from
# trixie-backports with the patches from build/patches/freerdp3: the shared
# drive (Z:) hides Linux-only files from Windows and refuses the named
# streams that became stray files. dpkg-source only applies the appended
# patches when the first of them applies, so a patch upstream has taken in
# must be removed, or every one after it is silently left out.
# Republished +wildosN like KIO, since its packages require each other's
# exact version. Cached like Calamares.
(
    cd "$WORK"
    grep -rqs "$SUITE-backports" /etc/apt/sources.list /etc/apt/sources.list.d/ || echo "deb http://deb.debian.org/debian $SUITE-backports main" > /etc/apt/sources.list.d/wildos-backports.list
    version=$(apt-cache madison libwinpr3-3 | awk -v s="$SUITE-backports" '$0 ~ s && /Packages/ {print $3; exit}')
    if [ -z "$version" ]; then
        apt-get update -qq
        version=$(apt-cache madison libwinpr3-3 | awk -v s="$SUITE-backports" '$0 ~ s && /Packages/ {print $3; exit}')
    fi
    [ -n "$version" ] || { echo "no FreeRDP in $SUITE-backports" >&2; exit 1; }
    stamp=$(cat "$SRC"/build/patches/freerdp3/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/freerdp3/$version$(wildos_suffix freerdp3)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched FreeRDP $version"
        echo "deb-src http://deb.debian.org/debian $SUITE-backports main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq -t "$SUITE-backports" "freerdp3=$version" >/dev/null
        rm -rf freerdp3-src && mkdir freerdp3-src && cd freerdp3-src
        apt-get source -qq "freerdp3=$version" >/dev/null
        cd freerdp3-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/freerdp3/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'freerdp3 (%s%s) %s-backports; urgency=medium\n\n' "$version" "$(wildos_suffix freerdp3)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/freerdp3" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf freerdp3-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Lotus (fcitx5-lotus), the Vietnamese typing engine behind Settings' Telex
# and VNI. Debian doesn't carry it, so it is built from the upstream release
# named in build/patches/fcitx5-lotus/source, checked against the SHA-256
# there, with upstream's own Debian packaging and the patches beside it. Its
# own test suite runs once, when the rebuild is made. Cached like Calamares.
(
    cd "$WORK"
    package=fcitx5-lotus
    read -r tag url sum < <(grep -v '^#' "$SRC/build/patches/fcitx5-lotus/source")
    version=${tag#v}-1
    stamp=$(cat "$SRC"/build/patches/fcitx5-lotus/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/fcitx5-lotus/$version$(wildos_suffix fcitx5-lotus)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building Lotus $version"
        rm -rf lotus-src && mkdir lotus-src && cd lotus-src
        python3 -I -c 'import sys, urllib.request, shutil
with urllib.request.urlopen(sys.argv[1], timeout=120) as r, open(sys.argv[2], "wb") as f:
    shutil.copyfileobj(r, f, 1 << 20)' "$url" lotus.tar.gz
        echo "$sum  lotus.tar.gz" | sha256sum -c --quiet
        tar xzf lotus.tar.gz
        cd fcitx5-lotus-"${tag#v}"/
        for patch in "$SRC"/build/patches/fcitx5-lotus/*.patch; do
            patch -p1 --quiet < "$patch"
        done
        cp -r packaging/debian debian
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq ./ >/dev/null
        {
            printf '%s (%s%s) %s; urgency=medium\n\n' "$package" "$version" "$(wildos_suffix fcitx5-lotus)" "$SUITE"
            printf '  * Wild OS build of upstream %s, patches: %s\n\n' "$tag" "$(cd "$SRC/build/patches/fcitx5-lotus" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf lotus-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# The gaming scheduler (scx_lavd) behind Settings > Gaming, from the scx
# release named in build/patches/wildos-scx-lavd/source, checked against the
# SHA-256 there. It needs a newer Rust than Debian stable has. The backports
# one is unpacked beside the source rather than installed, so everything else
# is still built with Debian stable's. Cached like Lotus.
(
    cd "$WORK"
    package=wildos-scx-lavd
    dir="$SRC/build/patches/wildos-scx-lavd"
    read -r tag url sum < <(grep -v '^#' "$dir/source")
    version=${tag#v}-1
    stamp=$(find "$dir" -type f | sort | xargs cat | sha256sum | cut -c1-12)
    cached="$REBUILDS/wildos-scx-lavd/$version$(wildos_suffix wildos-scx-lavd)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building the gaming scheduler $version"
        rm -rf scx-src && mkdir -p scx-src/debs/partial scx-src/rust && cd scx-src
        grep -rqs "$SUITE-backports" /etc/apt/sources.list /etc/apt/sources.list.d/ || echo "deb http://deb.debian.org/debian $SUITE-backports main" > /etc/apt/sources.list.d/wildos-backports.list
        apt-get update -qq
        python3 -I -c 'import sys, urllib.request, shutil
with urllib.request.urlopen(sys.argv[1], timeout=120) as r, open(sys.argv[2], "wb") as f:
    shutil.copyfileobj(r, f, 1 << 20)' "$url" scx.tar.gz
        echo "$sum  scx.tar.gz" | sha256sum -c --quiet
        DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --download-only -t "$SUITE-backports" \
            -o Dir::Cache::archives="$PWD/debs" cargo rustc >/dev/null
        for deb in debs/*.deb; do dpkg-deb -x "$deb" rust; done
        rust=$PWD/rust/usr
        tar xzf scx.tar.gz
        cd "scx-${tag#v}"
        # Asks rustup for a toolchain of its own.
        rm -f rust-toolchain.toml
        cp -r "$dir/debian" debian
        chmod 0755 debian/rules
        {
            printf '%s (%s%s) %s; urgency=medium\n\n' "$package" "$version" "$(wildos_suffix wildos-scx-lavd)" "$SUITE"
            printf '  * Wild OS build of scx_lavd from scx %s.\n\n' "$tag"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n' "$(date -R)"
        } > debian/changelog
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq ./ >/dev/null
        PATH="$rust/bin:$PATH" LD_LIBRARY_PATH="$rust/lib/x86_64-linux-gnu:$rust/lib" \
            DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf scx-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# OpenBangla Keyboard's Fcitx 5 engine (fcitx5-openbangla), behind Settings'
# Bangla (Avro Phonetic) typing method. Debian doesn't carry it and
# OpenBangla only publishes IBus builds, so it is built from the commits in
# build/patches/fcitx5-openbangla/source (OpenBangla's develop branch and its
# riti and corrosion submodules, each checked against its SHA-256), with the
# Debian packaging and Cargo.lock files kept beside it. The lock files pin
# crate versions Debian's Rust can build. Cached like Lotus.
(
    cd "$WORK"
    package=fcitx5-openbangla
    dir="$SRC/build/patches/fcitx5-openbangla"
    version=$(awk '$1 == "openbangla" { print $2 }' "$dir/source")-1
    stamp=$(find "$dir" -type f | sort | xargs cat | sha256sum | cut -c1-12)
    cached="$REBUILDS/fcitx5-openbangla/$version$(wildos_suffix fcitx5-openbangla)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building OpenBangla $version"
        rm -rf openbangla-src && mkdir openbangla-src && cd openbangla-src
        grep -v '^#' "$dir/source" | while read -r name _ url sum; do
            python3 -I -c 'import sys, urllib.request, shutil
with urllib.request.urlopen(sys.argv[1], timeout=120) as r, open(sys.argv[2], "wb") as f:
    shutil.copyfileobj(r, f, 1 << 20)' "$url" "$name.tar.gz"
            echo "$sum  $name.tar.gz" | sha256sum -c --quiet
            mkdir "$name" && tar xzf "$name.tar.gz" -C "$name" --strip-components=1
        done
        rmdir openbangla/src/engine/riti openbangla/cmake/corrosion-rs 2>/dev/null || true
        mv riti openbangla/src/engine/riti
        mv corrosion openbangla/cmake/corrosion-rs
        cp "$dir/platform-Cargo.lock" openbangla/src/platform/Cargo.lock
        cp "$dir/riti-Cargo.lock" openbangla/src/engine/riti/Cargo.lock
        cd openbangla
        cp -r "$dir/debian" debian
        chmod 0755 debian/rules
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq ./ >/dev/null
        {
            printf '%s (%s%s) %s; urgency=medium

' "$package" "$version" "$(wildos_suffix fcitx5-openbangla)" "$SUITE"
            printf '  * Wild OS build of OpenBangla Keyboard %s.

' "$version"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s

' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf openbangla-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Varnam's Fcitx 5 engine, behind Settings' Hindi and Marathi typing methods,
# with the patch from build/patches/fcitx5-varnam: its list shows each word
# once with the best match first, and a clicked word is typed. The engine
# itself (libgovarnam1) is Debian's own. Cached like Calamares.
(
    cd "$WORK"
    version=$(apt-cache policy fcitx5-varnam | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy fcitx5-varnam | sed -n 's/^  Candidate: //p')
    fi
    # A rebuild by Debian alone (+b1) has the same source.
    version=${version%+b[0-9]*}
    stamp=$(cat "$SRC"/build/patches/fcitx5-varnam/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/fcitx5-varnam/$version$(wildos_suffix fcitx5-varnam)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched fcitx5-varnam $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq --only-source "fcitx5-varnam=$version" >/dev/null
        rm -rf varnam-src && mkdir varnam-src && cd varnam-src
        apt-get source -qq --only-source "fcitx5-varnam=$version" >/dev/null
        cd fcitx5-varnam-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/fcitx5-varnam/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'fcitx5-varnam (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix fcitx5-varnam)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/fcitx5-varnam" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf varnam-src
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KXmlGui, the main window framework of KDE's apps, with the patch from
# build/patches/kxmlgui: windows with a hamburger menu start without their
# menu bar, so every app has a slim header. Republished +wildos1 like KIO.
(
    cd "$WORK"
    version=$(apt-cache policy libkf6xmlgui6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkf6xmlgui6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kxmlgui/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kxmlgui/$version$(wildos_suffix kxmlgui)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KXmlGui $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-kxmlgui=$version" >/dev/null
        rm -rf kxmlgui-src && mkdir kxmlgui-src && cd kxmlgui-src
        apt-get source -qq "kf6-kxmlgui=$version" >/dev/null
        cd kf6-kxmlgui-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kxmlgui/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-kxmlgui (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kxmlgui)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kxmlgui" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kxmlgui-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KCrash, the crash handler in KDE's programs (Plasma, KWin, KDE apps and,
# through WildOS.UI, Wild OS's own), with the patch from
# build/patches/kcrash: on a crash it writes the list of functions the
# program stopped in, never its memory, for Report a problem. Republished
# +wildos1 like KIO.
(
    cd "$WORK"
    version=$(apt-cache policy libkf6crash6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkf6crash6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kcrash/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kcrash/$version$(wildos_suffix kcrash)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KCrash $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-kcrash=$version" >/dev/null
        rm -rf kcrash-src && mkdir kcrash-src && cd kcrash-src
        apt-get source -qq "kf6-kcrash=$version" >/dev/null
        cd kf6-kcrash-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kcrash/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-kcrash (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kcrash)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kcrash" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kcrash-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KWallet with the patch from build/patches/kwallet: kwalletd can change the
# key a wallet opens with when the account's password changes, without its
# own dialog, so Settings keeps the wallet opening at sign-in after a
# password change. Republished +wildos1 like KIO, since its packages require
# each other's exact version.
(
    cd "$WORK"
    version=$(apt-cache policy kwallet6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy kwallet6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kwallet/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kwallet/$version$(wildos_suffix kwallet)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KWallet $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-kwallet=$version" >/dev/null
        rm -rf kwallet-src && mkdir kwallet-src && cd kwallet-src
        apt-get source -qq "kf6-kwallet=$version" >/dev/null
        cd kf6-kwallet-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kwallet/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-kwallet (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kwallet)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kwallet" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kwallet-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# SDDM with the patches from build/patches/sddm: Switch user on the lock
# screen picks a VT no session holds. SDDM 0.21 asked logind about
# "ttySDDM_INITIAL_VT" instead of tty1, so on a PC that signs in by itself the
# new greeter took the locked session's VT, logind paused that session for it
# and the PC froze (#151). Choosing that account again returns to its session.
(
    cd "$WORK"
    version=$(apt-cache policy sddm | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy sddm | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/sddm/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/sddm/$version$(wildos_suffix sddm)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched SDDM $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "sddm=$version" >/dev/null
        rm -rf sddm-src && mkdir sddm-src && cd sddm-src
        apt-get source -qq "sddm=$version" >/dev/null
        cd sddm-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/sddm/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'sddm (%s%s) %s; urgency=medium

' "$version" "$(wildos_suffix sddm)" "$SUITE"
            printf '  * Wild OS patches: %s

' "$(cd "$SRC/build/patches/sddm" && ls *.patch | tr '
' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s

' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf sddm-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# kactivitymanagerd, which keeps the recent files history, with the patch
# from build/patches/kactivitymanagerd: Forget Recent Files on one app's
# taskbar menu forgets only that app's files instead of emptying Start's
# recent list too.
(
    cd "$WORK"
    version=$(apt-cache policy kactivitymanagerd | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy kactivitymanagerd | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kactivitymanagerd/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kactivitymanagerd/$version$(wildos_suffix kactivitymanagerd)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched kactivitymanagerd $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kactivitymanagerd=$version" >/dev/null
        rm -rf kactivitymanagerd-src && mkdir kactivitymanagerd-src && cd kactivitymanagerd-src
        apt-get source -qq "kactivitymanagerd=$version" >/dev/null
        cd kactivitymanagerd-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kactivitymanagerd/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kactivitymanagerd (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kactivitymanagerd)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kactivitymanagerd" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kactivitymanagerd-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# libksysguard, behind Task Manager's process list, with the patch from
# build/patches/libksysguard: its network helper (per-app network use)
# exits on SIGTERM instead of hanging, which held up every restart and
# sign-out by 90 seconds after Task Manager had been open.
(
    cd "$WORK"
    version=$(apt-cache policy libksysguard-bin | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libksysguard-bin | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/libksysguard/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/libksysguard/$version$(wildos_suffix libksysguard)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched libksysguard $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "libksysguard=$version" >/dev/null
        rm -rf libksysguard-src && mkdir libksysguard-src && cd libksysguard-src
        apt-get source -qq "libksysguard=$version" >/dev/null
        cd libksysguard-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/libksysguard/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'libksysguard (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix libksysguard)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/libksysguard" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf libksysguard-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KPipeWire, which encodes Capture's screen recordings, with the patch from
# build/patches/kpipewire: a window or area with an odd width or height
# recorded as an empty MP4 when H.264 was done in software (any PC with an
# NVIDIA card).
(
    cd "$WORK"
    version=$(apt-cache policy libkpipewirerecord6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkpipewirerecord6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kpipewire/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kpipewire/$version$(wildos_suffix kpipewire)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KPipeWire $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kpipewire=$version" >/dev/null
        rm -rf kpipewire-src && mkdir kpipewire-src && cd kpipewire-src
        apt-get source -qq "kpipewire=$version" >/dev/null
        cd kpipewire-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kpipewire/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kpipewire (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kpipewire)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kpipewire" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kpipewire-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Qt's Wayland support with the patches from build/patches/qt6-wayland: slow
# two-finger scrolling on a touchpad reached apps as wheel events with no
# pixels, which Qt Quick flicks on from, so slow scrolling shook and jumped
# back up near the end of a list, in every Qt app and the shell (#246). And
# a new window with two monitors could keep the screen it first touched
# instead of the one it opened on, so full screen went to the other monitor
# (#408).
(
    cd "$WORK"
    version=$(apt-cache policy libqt6waylandclient6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libqt6waylandclient6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/qt6-wayland/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/qt6-wayland/$version$(wildos_suffix qt6-wayland)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Qt Wayland $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "qt6-wayland=$version" >/dev/null
        rm -rf qt6-wayland-src && mkdir qt6-wayland-src && cd qt6-wayland-src
        apt-get source -qq "qt6-wayland=$version" >/dev/null
        cd qt6-wayland-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/qt6-wayland/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'qt6-wayland (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix qt6-wayland)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/qt6-wayland" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf qt6-wayland-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Qt's base libraries with the patches from build/patches/qt6-base: an
# HTTP/2 redirect that failed left its stream active after the reply was
# freed, and data still arriving crashed the app (#296, Mail in the
# background fetching a sender's logo). And the print dialog of a KDE app
# that hands it a preview widget is laid out as Wild OS's own, with a live
# preview of the pages (#308).
(
    cd "$WORK"
    version=$(apt-cache policy libqt6core6t64 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libqt6core6t64 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/qt6-base/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/qt6-base/$version$(wildos_suffix qt6-base)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Qt base $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "qt6-base=$version" >/dev/null
        rm -rf qt6-base-src && mkdir qt6-base-src && cd qt6-base-src
        apt-get source -qq "qt6-base=$version" >/dev/null
        cd qt6-base-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/qt6-base/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'qt6-base (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix qt6-base)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/qt6-base" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf qt6-base-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KTextEditor, the editor in Text editor (KWrite), with the patch from
# build/patches/ktexteditor: its print dialog carries a hidden preview widget
# that draws the document, so Wild OS's Qt shows the pages beside the print
# choices (#308). All of its packages are republished, since they require
# each other's exact version.
(
    cd "$WORK"
    version=$(apt-cache policy libkf6texteditor6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkf6texteditor6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/ktexteditor/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/ktexteditor/$version$(wildos_suffix ktexteditor)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched KTextEditor $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-ktexteditor=$version" >/dev/null
        rm -rf ktexteditor-src && mkdir ktexteditor-src && cd ktexteditor-src
        apt-get source -qq "kf6-ktexteditor=$version" >/dev/null
        cd kf6-ktexteditor-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/ktexteditor/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-ktexteditor (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix ktexteditor)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/ktexteditor" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf ktexteditor-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Gwenview (Image viewer) with the patch from build/patches/gwenview: its
# print dialog shows the page beside the choices, as KTextEditor's (#308).
(
    cd "$WORK"
    version=$(apt-cache policy gwenview | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy gwenview | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/gwenview/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/gwenview/$version$(wildos_suffix gwenview)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Gwenview $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "gwenview=$version" >/dev/null
        rm -rf gwenview-src && mkdir gwenview-src && cd gwenview-src
        apt-get source -qq "gwenview=$version" >/dev/null
        cd gwenview-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/gwenview/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'gwenview (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix gwenview)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/gwenview" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf gwenview-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Spectacle (Screenshot) with the patch from build/patches/kde-spectacle: its
# print dialog shows the page beside the choices, as KTextEditor's (#308).
(
    cd "$WORK"
    version=$(apt-cache policy kde-spectacle | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy kde-spectacle | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kde-spectacle/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kde-spectacle/$version$(wildos_suffix kde-spectacle)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Spectacle $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kde-spectacle=$version" >/dev/null
        rm -rf kde-spectacle-src && mkdir kde-spectacle-src && cd kde-spectacle-src
        apt-get source -qq "kde-spectacle=$version" >/dev/null
        cd kde-spectacle-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kde-spectacle/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kde-spectacle (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kde-spectacle)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kde-spectacle" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kde-spectacle-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Calculator (KCalc) with the patch from build/patches/kcalc: the display
# font setting applies at once and to the expression line too (#384).
(
    cd "$WORK"
    version=$(apt-cache policy kcalc | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy kcalc | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kcalc/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kcalc/$version$(wildos_suffix kcalc)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Calculator $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kcalc=$version" >/dev/null
        rm -rf kcalc-src && mkdir kcalc-src && cd kcalc-src
        apt-get source -qq "kcalc=$version" >/dev/null
        cd kcalc-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kcalc/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kcalc (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kcalc)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kcalc" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kcalc-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Qt Quick with the patch from build/patches/qt6-declarative: a Shape drawn by
# the curve renderer that synced twice before its paint node was updated kept
# the first, often empty, path. The line icons on a page built in the
# background (Mail's Calendar, People and Tasks) stayed blank until the app
# was closed (#316).
(
    cd "$WORK"
    version=$(apt-cache policy libqt6quickshapes6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libqt6quickshapes6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/qt6-declarative/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/qt6-declarative/$version$(wildos_suffix qt6-declarative)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched Qt Quick $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "qt6-declarative=$version" >/dev/null
        rm -rf qt6-declarative-src && mkdir qt6-declarative-src && cd qt6-declarative-src
        apt-get source -qq "qt6-declarative=$version" >/dev/null
        cd qt6-declarative-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/qt6-declarative/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        # Built without tests and docs, one example program is left over that
        # no package ships, and debhelper stops on files it doesn't place.
        echo 'usr/lib/*/qt6/examples/qml/qml-i18n/bin/qmli18n' >> debian/not-installed
        {
            printf 'qt6-declarative (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix qt6-declarative)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/qt6-declarative" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf qt6-declarative-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# PowerDevil with the patches from build/patches/powerdevil: an external
# monitor's brightness over DDC/CI is written as soon as it changes instead of
# a second after the last change, so a click shows at once and a drag follows
# the slider, and the power mode picked by hand is no longer put back to
# balanced at every sign-in and every saved power setting, and at the lock
# screen the power button set to ask what to do sleeps the PC (or shuts down
# one that cannot sleep) instead of opening a prompt behind the lock.
(
    cd "$WORK"
    version=$(apt-cache policy powerdevil | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy powerdevil | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/powerdevil/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/powerdevil/$version$(wildos_suffix powerdevil)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched PowerDevil $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "powerdevil=$version" >/dev/null
        rm -rf powerdevil-src && mkdir powerdevil-src && cd powerdevil-src
        apt-get source -qq "powerdevil=$version" >/dev/null
        cd powerdevil-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/powerdevil/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'powerdevil (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix powerdevil)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/powerdevil" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf powerdevil-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# The lock screen's greeter with the patch from build/patches/kscreenlocker:
# Escape goes back to the lock screen's clock instead of turning the monitors
# off.
(
    cd "$WORK"
    version=$(apt-cache policy libkscreenlocker6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkscreenlocker6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kscreenlocker/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kscreenlocker/$version$(wildos_suffix kscreenlocker)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched kscreenlocker $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kscreenlocker=$version" >/dev/null
        rm -rf kscreenlocker-src && mkdir kscreenlocker-src && cd kscreenlocker-src
        apt-get source -qq "kscreenlocker=$version" >/dev/null
        cd kscreenlocker-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kscreenlocker/*.patch; do
            # dpkg-source leaves out a patch that no longer fits Debian's
            # source without a word; this stops the build instead.
            patch -p1 --dry-run --quiet < "$patch"
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kscreenlocker (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kscreenlocker)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kscreenlocker" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kscreenlocker-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Plasma's networks library with the patch from build/patches/plasma-nm: a
# network that takes both WPA2 and WPA3 is joined with either, so laptops
# whose Wi-Fi card can't do WPA3 get on it.
(
    cd "$WORK"
    version=$(apt-cache policy plasma-nm | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy plasma-nm | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/plasma-nm/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/plasma-nm/$version$(wildos_suffix plasma-nm)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched plasma-nm $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "plasma-nm=$version" >/dev/null
        rm -rf plasma-nm-src && mkdir plasma-nm-src && cd plasma-nm-src
        apt-get source -qq "plasma-nm=$version" >/dev/null
        cd plasma-nm-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/plasma-nm/*.patch; do
            # dpkg-source leaves out a patch that no longer fits Debian's
            # source without a word; this stops the build instead.
            patch -p1 --dry-run --quiet < "$patch"
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'plasma-nm (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix plasma-nm)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/plasma-nm" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf plasma-nm-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# The library under Disks with the patch from build/patches/kpmcore: free
# space can't be moved or resized, which crashed Disks on Apply.
(
    cd "$WORK"
    version=$(apt-cache policy libkpmcore12 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkpmcore12 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kpmcore/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kpmcore/$version$(wildos_suffix kpmcore)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched kpmcore $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kpmcore=$version" >/dev/null
        rm -rf kpmcore-src && mkdir kpmcore-src && cd kpmcore-src
        apt-get source -qq "kpmcore=$version" >/dev/null
        cd kpmcore-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kpmcore/*.patch; do
            # dpkg-source leaves out a patch that no longer fits Debian's
            # source without a word; this stops the build instead.
            patch -p1 --dry-run --quiet < "$patch"
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kpmcore (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kpmcore)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kpmcore" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kpmcore-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# The library behind keyboard shortcuts with the patch from
# build/patches/kglobalaccel: a malformed request can't crash the desktop.
(
    cd "$WORK"
    version=$(apt-cache policy libkf6globalaccel6 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libkf6globalaccel6 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kglobalaccel/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kglobalaccel/$version$(wildos_suffix kglobalaccel)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched kglobalaccel $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kf6-kglobalaccel=$version" >/dev/null
        rm -rf kglobalaccel-src && mkdir kglobalaccel-src && cd kglobalaccel-src
        apt-get source -qq "kf6-kglobalaccel=$version" >/dev/null
        cd kf6-kglobalaccel-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kglobalaccel/*.patch; do
            # dpkg-source leaves out a patch that no longer fits Debian's
            # source without a word; this stops the build instead.
            patch -p1 --dry-run --quiet < "$patch"
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kf6-kglobalaccel (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kglobalaccel)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kglobalaccel" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kglobalaccel-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# The desktop portal with the patch from build/patches/xdg-desktop-portal:
# a Store app's question for the location waits for the person's answer
# instead of giving up after 25 seconds, which left Maps without a location
# and nothing remembered.
(
    cd "$WORK"
    version=$(apt-cache policy xdg-desktop-portal | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy xdg-desktop-portal | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/xdg-desktop-portal/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/xdg-desktop-portal/$version$(wildos_suffix xdg-desktop-portal)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched xdg-desktop-portal $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "xdg-desktop-portal=$version" >/dev/null
        rm -rf xdg-desktop-portal-src && mkdir xdg-desktop-portal-src && cd xdg-desktop-portal-src
        apt-get source -qq "xdg-desktop-portal=$version" >/dev/null
        cd xdg-desktop-portal-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/xdg-desktop-portal/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'xdg-desktop-portal (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix xdg-desktop-portal)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/xdg-desktop-portal" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf xdg-desktop-portal-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# KIO's extra workers with the patch from build/patches/kio-extras: Files'
# Network view asks a NAS for its name the way Windows does, so a UGREEN,
# ZimaOS or other box running wsdd2 shows by its name instead of as
# "Unknown Device @ <address>".
(
    cd "$WORK"
    version=$(apt-cache policy kio-extras | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy kio-extras | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/kio-extras/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/kio-extras/$version$(wildos_suffix kio-extras)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched kio-extras $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "kio-extras=$version" >/dev/null
        rm -rf kio-extras-src && mkdir kio-extras-src && cd kio-extras-src
        apt-get source -qq "kio-extras=$version" >/dev/null
        cd kio-extras-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/kio-extras/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'kio-extras (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix kio-extras)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/kio-extras" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf kio-extras-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Plasma's platform theme for Qt apps with the patch from
# build/patches/plasma-integration: a Qt or KDE app's Open and Save dialog
# (Wild OS's, through the desktop portal) is attached to the app's window on
# Wayland, with no taskbar button of its own. Republished +wildos1 like KIO.
(
    cd "$WORK"
    version=$(apt-cache policy plasma-integration | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy plasma-integration | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(cat "$SRC"/build/patches/plasma-integration/*.patch | sha256sum | cut -c1-12)
    cached="$REBUILDS/plasma-integration/$version$(wildos_suffix plasma-integration)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building patched plasma-integration $version"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "plasma-integration=$version" >/dev/null
        rm -rf plasma-integration-src && mkdir plasma-integration-src && cd plasma-integration-src
        apt-get source -qq "plasma-integration=$version" >/dev/null
        cd plasma-integration-*/
        mkdir -p debian/patches
        for patch in "$SRC"/build/patches/plasma-integration/*.patch; do
            cp "$patch" debian/patches/
            basename "$patch" >> debian/patches/series
        done
        {
            printf 'plasma-integration (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix plasma-integration)" "$SUITE"
            printf '  * Wild OS patches: %s\n\n' "$(cd "$SRC/build/patches/plasma-integration" && ls *.patch | tr '\n' ' ')"
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym*
        cd "$WORK" && rm -rf plasma-integration-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# evolution-data-server with Camel's mail modules (IMAP, SMTP and the rest)
# split into evolution-data-server-camel-providers, which needs only
# libcamel, and its calendar and contacts services into
# evolution-data-server-core. Wild OS Mail, Calendar and People use those
# without the rest of EDS, whose package brings WebKitGTK, GTK and
# gnome-keyring (a second Secret Service beside KWallet).
# evolution-data-server itself depends on both, so Evolution works as
# before. A packaging change, not a source patch, so it
# is made here; republished +wildos1 like KIO, since its packages require
# each other's exact version.
(
    cd "$WORK"
    version=$(apt-cache policy libcamel-1.2-64t64 | sed -n 's/^  Candidate: //p')
    if [ -z "$version" ] || [ "$version" = "(none)" ]; then
        apt-get update -qq
        version=$(apt-cache policy libcamel-1.2-64t64 | sed -n 's/^  Candidate: //p')
    fi
    stamp=$(sed -n '/^# evolution-data-server with Camel/,/^)$/p' "$SRC/build/build.sh" | sha256sum | cut -c1-12)
    cached="$REBUILDS/eds/$version$(wildos_suffix eds)-$stamp"
    if [ ! -d "$cached" ]; then
        log "Building evolution-data-server $version with the Camel providers split out"
        echo "deb-src http://deb.debian.org/debian $SUITE main" > /etc/apt/sources.list.d/wildos-src.list
        echo "deb-src http://deb.debian.org/debian-security $SUITE-security main" >> /etc/apt/sources.list.d/wildos-src.list
        apt-get update -qq
        DEBIAN_FRONTEND=noninteractive apt-get build-dep -y -qq "evolution-data-server=$version" >/dev/null
        rm -rf eds-src && mkdir eds-src && cd eds-src
        apt-get source -qq "evolution-data-server=$version" >/dev/null
        cd evolution-data-server-*/
        # The lists below divide Debian's install list between three
        # packages, so they are only right for the list they were written
        # against. dh_missing catches a file left out.
        echo "addacfaf2a60e9914c1baeaa549c9d1f6674edd8dc9d1e687b926c08255f3ee7  debian/evolution-data-server.install" | sha256sum -c --quiet \
            || { echo "ERROR: evolution-data-server's install list changed; update the split" >&2; exit 1; }
        printf '%s\n' 'usr/lib/evolution-data-server/camel-providers/*.urls' 'usr/lib/evolution-data-server/camel-providers/*.so' \
            > debian/evolution-data-server-camel-providers.install
        # The core: the source registry and the calendar and contacts
        # services with their backends, none of which link GTK or WebKit.
        # Wild OS Calendar and People run on it, with KWallet's Secret
        # Service holding their passwords.
        cat > debian/evolution-data-server-core.install <<'LIST'
usr/libexec/evolution-addressbook-*
usr/libexec/evolution-calendar-*
usr/libexec/evolution-data-server/addressbook-export
usr/libexec/evolution-data-server/csv2vcard
usr/libexec/evolution-data-server/list-sources
usr/libexec/evolution-scan-gconf-tree-xml
usr/libexec/evolution-source-registry
usr/lib/evolution-data-server/addressbook-backends/*.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendcaldav.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendcontacts.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendfile.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendgtasks.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendhttp.so
usr/lib/evolution-data-server/calendar-backends/libecalbackendwebdavnotes.so
usr/lib/evolution-data-server/registry-modules/module-cache-reaper.so
usr/lib/evolution-data-server/registry-modules/module-google-backend.so
usr/lib/evolution-data-server/registry-modules/module-oauth2-services.so
usr/lib/evolution-data-server/registry-modules/module-outlook-backend.so
usr/lib/evolution-data-server/registry-modules/module-secret-monitor.so
usr/lib/evolution-data-server/registry-modules/module-webdav-backend.so
usr/lib/evolution-data-server/registry-modules/module-yahoo-backend.so
usr/lib/systemd/user/evolution-addressbook-factory.service
usr/lib/systemd/user/evolution-calendar-factory.service
usr/lib/systemd/user/evolution-source-registry.service
LIST
        # What stays: the GTK and WebKit programs (reminders, prompts, the
        # OAuth window, the certificate prompt), weather, GNOME Online
        # Accounts and Camel's helpers, with gnome-keyring as before.
        cat > debian/evolution-data-server.install <<'LIST'
etc
usr/libexec/camel-*
usr/libexec/evolution-data-server/evolution-alarm-notify
usr/libexec/evolution-data-server/evolution-oauth2-handler
usr/libexec/evolution-user-prompter
usr/lib/evolution-data-server/calendar-backends/libecalbackendweather.so
usr/lib/evolution-data-server/credential-modules/*.so
usr/lib/evolution-data-server/registry-modules/module-gnome-online-accounts.so
usr/lib/evolution-data-server/registry-modules/module-trust-prompt.so
usr/lib/systemd/user/evolution-user-prompter.service
usr/share/applications/org.gnome.Evolution-alarm-notify.desktop
usr/share/applications/org.gnome.evolution-data-server.OAuth2-handler.desktop
usr/share/icons/hicolor/scalable/apps/org.gnome.Evolution-alarm-notify.svg
LIST
        sed -i 's/^         libcamel-1.2-64t64 (= ${binary:Version}),$/&\n         evolution-data-server-camel-providers (= ${binary:Version}),\n         evolution-data-server-core (= ${binary:Version}),/' debian/control
        grep -q 'evolution-data-server-core (= ' debian/control \
            || { echo "ERROR: evolution-data-server's Depends changed shape; update the split" >&2; exit 1; }
        cat >> debian/control <<'STANZA'

Package: evolution-data-server-camel-providers
Architecture: any
Depends: ${shlibs:Depends},
         ${misc:Depends},
         libcamel-1.2-64t64 (= ${binary:Version}),
Breaks: evolution-data-server (<< ${binary:Version})
Replaces: evolution-data-server (<< ${binary:Version})
Description: Camel mail providers (IMAP, SMTP, POP3 and local mail)
 The modules Camel, Evolution Data Server's mail library, uses to reach
 mail servers and mail stored on disk, split out of evolution-data-server
 for programs that use Camel without the rest of it.

Package: evolution-data-server-core
Architecture: any
Depends: ${shlibs:Depends},
         ${misc:Depends},
         evolution-data-server-common (>= ${source:Version}),
         libcamel-1.2-64t64 (= ${binary:Version}),
Breaks: evolution-data-server (<< ${binary:Version})
Replaces: evolution-data-server (<< ${binary:Version})
Description: Evolution Data Server's calendar and contacts services
 The source registry and the calendar and address book services with
 their backends (local, CalDAV, CardDAV, Google, LDAP), split out of
 evolution-data-server for desktops that do not use GTK. Passwords go to
 whichever Secret Service the desktop runs.
STANZA
        {
            printf 'evolution-data-server (%s%s) %s; urgency=medium\n\n' "$version" "$(wildos_suffix eds)" "$SUITE"
            printf '  * Wild OS: Camel providers in evolution-data-server-camel-providers,\n    the calendar and contacts services in evolution-data-server-core.\n\n'
            printf ' -- Wild OS Developers <dev@wildos.io>  %s\n\n' "$(date -R)"
            cat debian/changelog
        } > debian/changelog.new
        mv debian/changelog.new debian/changelog
        DEB_BUILD_OPTIONS="nocheck nodoc parallel=$BUILD_THREADS" dpkg-buildpackage -us -uc -b >/dev/null
        fill="$cached.part.$BASHPID"
        rm -rf "$fill" && mkdir -p "$fill"
        cp ../*+wildos[0-9]*_*.deb "$fill/"
        rm -f "$fill"/*dbgsym* "$fill"/*-tests_* "$fill"/*-doc_*
        cd "$WORK" && rm -rf eds-src
        # Another build may have made the same one meanwhile; either copy is good.
        mv -T "$fill" "$cached" 2>/dev/null || rm -rf "$fill"
    fi
    cp "$cached"/*.deb "$WORK/repo/"
)
# Debian's evolution-ews-core holds evolution-data-server's Microsoft 365
# calendar, contacts and task list backends, which Mail's Outlook and
# Microsoft 365 accounts use. It depends on the whole evolution-data-server
# (GTK, WebKitGTK, gnome-keyring), so it is republished +wildos2 depending
# on evolution-data-server-core instead, which has everything it loads into.
#
# The backend also asks Microsoft for Evolution's whole list of permissions
# each time it renews its sign-in: mail through Graph, sending as the person,
# other people's profiles and shared mailboxes, none of which Wild OS uses
# (mail goes over IMAP and SMTP). Microsoft refuses a renewal that asks for
# more than the person allowed, so Mail's sign-in would have to ask for all
# of it. The list is cut to calendars, contacts, task lists, mailbox
# settings and mail folder names (Mail.ReadBasic, which the backend checks
# the account with): the string ends early, at a NUL written over it, and the bytes
# after stay as they were so nothing else the linker merged into its tail
# changes.
(
    cd "$WORK"
    apt-get download -qq evolution-ews-core
    deb=$(ls evolution-ews-core_*.deb)
    rm -rf ews-repack && dpkg-deb -R "$deb" ews-repack
    control=ews-repack/DEBIAN/control
    sed -i 's/^Version: \(.*\)$/Version: \1+wildos2/' "$control"
    sed -i '/^Depends: /s/evolution-data-server (/evolution-data-server-core (/g' "$control"
    if ! grep -q '^Depends: .*evolution-data-server-core (>= ' "$control" || grep -q '^Depends: .*evolution-data-server (' "$control"; then
        echo "ERROR: evolution-ews-core's control file changed shape; update the repack" >&2
        exit 1
    fi
    lib=usr/lib/evolution-ews/libevolution-microsoft365.so
    EWS_SCOPE_OLD='Calendars.ReadWrite Calendars.ReadWrite.Shared Contacts.ReadWrite Contacts.ReadWrite.Shared Mail.ReadWrite Mail.ReadWrite.Shared Mail.Send Mail.Send.Shared ' \
    EWS_SCOPE_NEW='Calendars.ReadWrite Contacts.ReadWrite Mail.ReadBasic MailboxSettings.Read offline_access Tasks.ReadWrite User.Read' \
        perl -0777 -i -pe '
            my ($old, $new) = ($ENV{EWS_SCOPE_OLD}, $ENV{EWS_SCOPE_NEW});
            my $n = () = /\Q$old\E/g;
            die "scope found $n times\n" unless $n == 1;
            my $put = $new . "\0" . substr($old, length($new) + 1);
            s/\Q$old\E/$put/;
        ' "ews-repack/$lib" || { echo "ERROR: evolution-ews-core's Microsoft 365 permissions changed; update the repack" >&2; exit 1; }
    (cd ews-repack && find usr -type f -exec md5sum {} + > DEBIAN/md5sums)
    dpkg-deb -b ews-repack "$WORK/repo/" >/dev/null
    rm -rf ews-repack "$deb"
)
# Six Kicksecure packages hard-depend on a compiler toolchain (gcc, make,
# binutils, the C library headers, dkms, and equivs with debhelper), about
# 260 MB of the image that nothing on a Wild OS computer uses. They are
# republished without those dependencies, +wildos1 so apt prefers them, like
# plymouth: Kicksecure's own updates to them reach computers when the next
# update build picks them up, and its other packages keep coming from its
# repository. NVIDIA's driver still installs from Settings
# (settings-graphics-driver): dkms brings make and binutils, and the kernel
# headers installed with it bring gcc.
#
# Two of them compiled small programs while they installed. Those are
# compiled here instead, by the package's own build files with its own
# hardening flags, and shipped in the package, which then depends on the
# libraries they link rather than on a compiler.
KS_APT=$WORK/ks-apt
rm -rf "$KS_APT"
mkdir -p "$KS_APT/etc/apt/apt.conf.d" "$KS_APT/etc/apt/preferences.d" "$KS_APT/var/lib/apt/lists/partial" \
    "$KS_APT/var/cache/apt/archives/partial" "$KS_APT/var/lib/dpkg"
: > "$KS_APT/var/lib/dpkg/status"
echo "deb [signed-by=$SRC/build/keys/kicksecure.asc] https://deb.kicksecure.com $SUITE main contrib non-free" \
    > "$KS_APT/etc/apt/sources.list"
cat > "$KS_APT/apt.conf" <<EOF
Dir "$KS_APT/";
Dir::State::status "$KS_APT/var/lib/dpkg/status";
APT::Architecture "amd64";
APT::Sandbox::User "root";
EOF
ks_apt() { APT_CONFIG=$KS_APT/apt.conf "$@"; }
# A package build doesn't need Kicksecure's server. When it cannot be
# reached a publish keeps the repacks already published (publish-local copies
# every published package this build has no file for), and Kicksecure's
# changes reach computers with the next publish that can reach it. An ISO
# needs the server for Kicksecure's other packages anyway, so it stops.
ks_online=1
if ! ks_apt apt-get update -qq || ! ks_apt apt-cache policy security-misc-shared | grep -q 'Candidate: [0-9]'; then
    if [ "$PACKAGES_ONLY" = 1 ]; then
        echo "WARNING: deb.kicksecure.com cannot be reached; the published Kicksecure repacks stay as they are" >&2
        ks_online=0
    else
        echo "ERROR: deb.kicksecure.com cannot be reached" >&2
        exit 1
    fi
fi
ks_repacks() {
    REPACK=$WORK/ks-repack
    repack_fail() {
        echo "ERROR: Kicksecure's $1 changed shape; update its repack in build.sh" >&2
        exit 1
    }
    # Unpacks Kicksecure's newest <package> into $REPACK/pkg with the named
    # dependencies taken out, each of which has to be there.
    repack_open() {
        local name=$1 version control deps dep kept
        shift
        version=$(ks_apt apt-cache policy "$name" | sed -n 's/^  Candidate: //p')
        [ -n "$version" ] && [ "$version" != "(none)" ] || { echo "ERROR: Kicksecure no longer publishes $name; drop its repack" >&2; exit 1; }
        rm -rf "$REPACK" && mkdir -p "$REPACK"
        (cd "$REPACK" && ks_apt apt-get download -qq "$name=$version")
        dpkg-deb -R "$REPACK/${name}_"*.deb "$REPACK/pkg"
        control=$REPACK/pkg/DEBIAN/control
        # The edit below works on a Depends written on one line.
        [ "$(grep -c '^Depends: ' "$control")" = 1 ] || repack_fail "$name"
        ! sed -n '/^Depends: /{n;p}' "$control" | grep -q '^[[:space:]]' || repack_fail "$name"
        deps=$(sed -n 's/^Depends: //p' "$control" | sed 's/, */\n/g')
        for dep in "$@"; do
            grep -qxF "$dep" <<<"$deps" || repack_fail "$name"
        done
        kept=$(grep -vxF -f <(printf '%s\n' "$@") <<<"$deps" | paste -sd, | sed 's/,/, /g')
        # REPACK_REVISION goes up when a repack changes while Kicksecure's version
        # stays the same, so machines take the new one.
        sed -i -e "s/^Depends: .*/Depends: $kept/" -e "s/^Version: \(.*\)\$/Version: \1+wildos${REPACK_REVISION:-1}/" "$control"
    }
    # Adds programs compiled into $REPACK/pkg to the package: it becomes amd64
    # and depends on the libraries they link.
    repack_ship() {
        local pkg=$REPACK/pkg control f size linked=() libs=
        control=$pkg/DEBIAN/control
        grep -qx 'Architecture: all' "$control" || repack_fail "$(sed -n 's/^Package: //p' "$control")"
        size=$(sed -n 's/^Installed-Size: //p' "$control")
        for f in "$@"; do
            chmod 0755 "$pkg/$f"
            size=$((size + ($(stat -c %s "$pkg/$f") + 1023) / 1024))
            (cd "$pkg" && md5sum "$f" >> DEBIAN/md5sums)
            # A static program (emerg-shutdown) links nothing to depend on.
            objdump -p "$pkg/$f" | grep -q NEEDED && linked+=("$pkg/$f")
        done
        if [ ${#linked[@]} -gt 0 ]; then
            # dpkg-shlibdeps reads the package name from a debian/control.
            mkdir -p "$REPACK/shlibs/debian"
            printf 'Source: shlibs\n\nPackage: shlibs\nArchitecture: any\n' > "$REPACK/shlibs/debian/control"
            libs=$(cd "$REPACK/shlibs" && dpkg-shlibdeps -O "${linked[@]}" | sed -n 's/^shlibs:Depends=//p')
        fi
        sed -i -e 's/^Architecture: all$/Architecture: amd64/' -e "s/^Installed-Size: .*/Installed-Size: $size/" "$control"
        [ -z "$libs" ] || sed -i "s/^Depends: .*/&, $libs/" "$control"
    }
    repack_close() {
        dpkg-deb -b "$REPACK/pkg" "$WORK/repo/" >/dev/null
        rm -rf "$REPACK"
    }

    # security-misc-shared compiled emerg-shutdown (powers off at once when the
    # boot drive is pulled out) and fm-shim-backend (its org.freedesktop.FileManager1
    # service) in its postinst. emerg-shutdown would also compile at run time,
    # but only when its program is missing.
    #
    # Its preinst also stops an install or upgrade when no account is in the sudo
    # or console groups, to keep someone from locking themselves out. Wild OS makes
    # and manages the accounts (Settings keeps an administrator in sudo, and every
    # account that signs in is in console), so the check can only block updates,
    # as it did on a computer still at first-run setup.
    #
    # build/patches/security-misc keeps emerg-shutdown from powering off when
    # a burst of device events overflows its socket (start-up, sign-in), which
    # cut the power on some laptops every start (#102).
    REPACK_REVISION=3 repack_open security-misc-shared build-essential libdbus-1-dev libsystemd-dev pkgconf
    (
        cd "$REPACK/pkg"
        [ "$(grep -cxE '   (sudo|console)_users_check' DEBIAN/preinst)" = 2 ] || repack_fail security-misc-shared
        sed -i -E 's/^   (sudo|console)_users_check$/   true/' DEBIAN/preinst
        [ "$(grep -cxE '        build_(fm_shim_backend|emerg_shutdown)' DEBIAN/postinst)" = 2 ] || repack_fail security-misc-shared
        sed -i -E '/^        build_(fm_shim_backend|emerg_shutdown)$/d' DEBIAN/postinst
        for patch in "$SRC"/build/patches/security-misc/*.patch; do
            patch -s -p1 -d usr/src/security-misc < "$patch" || repack_fail security-misc-shared
        done
        grep -q ' usr/src/security-misc/emerg-shutdown\.c$' DEBIAN/md5sums || repack_fail security-misc-shared
        sed -i '\| usr/src/security-misc/emerg-shutdown\.c$|d' DEBIAN/md5sums
        md5sum usr/src/security-misc/emerg-shutdown.c >> DEBIAN/md5sums
        for program in emerg-shutdown fm-shim-backend; do
            bash "usr/libexec/security-misc/compile-$program" "usr/src/security-misc/$program.c" "usr/bin/$program"
        done
    )
    repack_ship usr/bin/emerg-shutdown usr/bin/fm-shim-backend
    repack_close

    # sdwdate, the time sync, built sclockadj (moves the clock gradually) with
    # make and gcc in its postinst. It also took the place of every other time
    # service (time-daemon), which kept systemd-timesyncd from being installed
    # for the time server choice in Settings > Date and time. Only one of the
    # two ever runs: wildos-base's drop-ins start each by /etc/wildos/time-server.
    REPACK_REVISION=2 repack_open sdwdate gcc libc6-dev
    (
        cd "$REPACK/pkg"
        [ "$(grep -cxE '(Provides|Conflicts): time-daemon' DEBIAN/control)" = 2 ] || repack_fail sdwdate
        sed -i -E '/^(Provides|Conflicts): time-daemon$/d' DEBIAN/control
        # Its units also kept systemd-timesyncd from ever starting.
        block=usr/lib/systemd/system/systemd-timesyncd.service.d
        [ -f "$block/40_sdwdate.conf" ] || repack_fail sdwdate
        rm "$block/40_sdwdate.conf" && rmdir "$block"
        sed -i "\|  $block/40_sdwdate.conf\$|d" DEBIAN/md5sums
        for unit in usr/lib/systemd/system/sdwdate.service usr/lib/systemd/system/sdwdate-start-anondate-set-file-watcher.service; do
            [ "$(grep -cxF 'Conflicts=systemd-timesyncd.service' "$unit")" = 1 ] || repack_fail sdwdate
            sed -i '/^Conflicts=systemd-timesyncd.service$/d' "$unit"
            sed -i "\|  $unit\$|d" DEBIAN/md5sums
            md5sum "$unit" >> DEBIAN/md5sums
        done
        start='       ## Build sclockadj program.'
        end='       popd >/dev/null'
        [ "$(grep -cxF "$start" DEBIAN/postinst)" = 1 ] && [ "$(grep -cxF "$end" DEBIAN/postinst)" = 1 ] || repack_fail sdwdate
        sed -i "\|^$start\$|,\|^$end\$|d" DEBIAN/postinst
        ! grep -qwE 'make|gcc' DEBIAN/postinst || repack_fail sdwdate
        make -s -C usr/src/sdwdate
        mv usr/src/sdwdate/sclockadj usr/libexec/sdwdate/sclockadj
    )
    repack_ship usr/libexec/sdwdate/sclockadj
    repack_close

    # usability-misc depends on dkms so modules (VirtualBox's, for Kicksecure)
    # can be built; nothing in it builds one.
    repack_open usability-misc dkms
    ! grep -qE 'dkms|gcc' "$REPACK"/pkg/DEBIAN/p* || repack_fail usability-misc
    repack_close

    # dist-base-files depends on dpkg-dev (which brings make and binutils) for
    # dpkg-parsechangelog, which its postinst runs once to record its version
    # and carries on without.
    repack_open dist-base-files dpkg-dev
    [ "$(grep -c 'dpkg-parsechangelog .*|| true$' "$REPACK/pkg/DEBIAN/postinst")" = 1 ] || repack_fail dist-base-files
    ! grep -qE 'dpkg-(parsechangelog|architecture|buildflags|vendor|source)' "$REPACK"/pkg/DEBIAN/{preinst,prerm,postrm} 2>/dev/null \
        || repack_fail dist-base-files
    repack_close

    # helper-scripts and dist-general-cli depend on equivs, which builds
    # placeholder packages and brings debhelper, autotools, libtool and gcc. Its
    # only user is helper-scripts' dummy-dependency command, which Kicksecure's
    # release upgrade runs on Qubes alone; nothing on Wild OS runs it.
    for name in helper-scripts dist-general-cli; do
        repack_open "$name" equivs
        ! grep -rlw 'equivs' "$REPACK/pkg" --exclude=control --exclude=md5sums --exclude-dir=doc \
            | grep -vx "$REPACK/pkg/usr/bin/dummy-dependency" | grep -q . || repack_fail "$name"
        repack_close
    done
    # anon-apt-sources-list is where Debian's own packages come from, and
    # Kicksecure sends all of it through Tor: a few hundred kB a second, so a
    # large install (NVIDIA's driver, a Store app from Debian) took half an hour,
    # looked like a hang and kept every update waiting behind it. Wild OS
    # fetches them straight from the same servers, checked against Debian's
    # signatures as before. The Tor and onion entries stay in the file, switched
    # off, for anyone who wants them: set Enabled on those and off on these.
    REPACK_REVISION=1 repack_open anon-apt-sources-list
    (
        cd "$REPACK/pkg"
        sources=etc/apt/sources.list.d/debian.sources
        marker='######## DISABLED BY DEFAULT SOURCES ########'
        [ "$(grep -cxF "$marker" "$sources")" = 1 ] || repack_fail anon-apt-sources-list
        [ "$(sed "/^$marker\$/q" "$sources" | grep -c '^URIs: tor+https://deb\.debian\.org/')" = 2 ] || repack_fail anon-apt-sources-list
        sed -i "1,/^$marker\$/s|^URIs: tor+https://deb\.debian\.org/|URIs: https://deb.debian.org/|" "$sources"
        ! sed "/^$marker\$/q" "$sources" | grep -q 'tor+' || repack_fail anon-apt-sources-list
        if grep -q "  $sources\$" DEBIAN/md5sums; then
            sed -i "\|  $sources\$|d" DEBIAN/md5sums
            md5sum "$sources" >> DEBIAN/md5sums
        fi
    )
    repack_close

}
[ "$ks_online" = 0 ] || ks_repacks
rm -rf "$KS_APT"
(cd "$WORK/repo" && apt-ftparchive packages . > Packages)
ls -1 "$WORK/repo"/*.deb
# What the update repository publishes: the Wild OS packages and the Debian
# and Kicksecure packages rebuilt or repacked with Wild OS changes, without
# debug symbols.
rm -rf "$OUT/debs" && mkdir -p "$OUT/debs"
find "$WORK/repo" -maxdepth 1 \( -name 'wildos-*.deb' -o -name '*+wildos[0-9]*.deb' \) ! -name '*-dbgsym_*' \
    -exec cp {} "$OUT/debs/" \;
if [ "$PACKAGES_ONLY" = 1 ]; then
    rm -rf "$WORK/pkgsrc" "$WORK/repo"
    log "Done: $(ls "$OUT/debs" | wc -l) packages in out/debs"
    exit 0
fi

# security-misc refuses to install unless an account in group sudo already
# exists, to stop admins locking themselves out. The image has no users yet at
# that point, so the build uses Kicksecure's documented skip marker; the cleanup
# hook removes it so later upgrades on real machines keep the safeguard.
#
# The key must sit at the same absolute path outside and inside the chroot,
# because apt resolves signed-by against whichever root it is running in.
install -Dm644 "$SRC/build/keys/kicksecure.asc" "$KICKSECURE_KEY"

# The browsers come from their makers' own repositories. Paths match what the
# installed system uses: wildos-base ships both browsers' sources and keys
# (Brave's own key file goes with brave-keyring, and its package adds no
# source on a PC without cron).
BRAVE_KEY=/usr/share/keyrings/wildos-brave-keyring.gpg
MULLVAD_KEY=/usr/share/keyrings/mullvad-keyring.asc
install -Dm644 "$SRC/build/keys/brave-browser.gpg" "$BRAVE_KEY"
install -Dm644 "$SRC/build/keys/mullvad.asc" "$MULLVAD_KEY"

DEBIAN_COMPONENTS="main contrib non-free non-free-firmware"
PACKAGES=$(grep -vE '^\s*(#|$)' "$SRC/build/packages.list" | tr '\n' ',' | sed 's/,$//')
# The image installs no Recommends, but those of Wild OS's own packages are
# the default apps and the helpers each package was written to use. Taken
# from their control files so a new Recommends reaches the image without a
# second list to keep in step. Windows mode's virtual PC is the exception:
# setting Windows mode up installs it. It stays a Recommends so PCs that had
# it before the split keep it on upgrade, since apt adds a Recommends only
# when it is new to the package.
# Comment lines inside a Recommends field are skipped, not taken as its end:
# that dropped every Recommends of Settings, the on-screen keyboard among them.
OWN_RECOMMENDS=$(awk '/^Recommends:/ { on = 1; sub(/^Recommends:/, ""); print; next }
                      on && /^#/ { next }
                      on && /^[ \t]/ { print; next } { on = 0 }' "$SRC"/packages/*/debian/control |
    tr ',' '\n' | sed 's/\$[{][^}]*[}]//g; s/[[:space:]]//g; s/(.*//; s/|.*//' | grep -v '^$' |
    grep -vx wildos-winmode-runtime | sort -u | paste -sd,)
PACKAGES="$PACKAGES,$OWN_RECOMMENDS"

REUSE_BLOCKER=""
if [ "$INCREMENTAL" = 1 ]; then
    REUSE_BLOCKER=$(inc_reuse_blocker)
fi
if [ "$INCREMENTAL" = 1 ] && [ -z "$REUSE_BLOCKER" ]; then
    log "Updating the kept root filesystem"
    inc_update_rootfs
else
if [ "$INCREMENTAL" = 1 ]; then
    log "Full rebuild of the root filesystem: $REUSE_BLOCKER"
    rm -f "$INC/stamp"
fi
rm -rf "$ROOTFS" && mkdir -p "$(dirname "$ROOTFS")"
log "Bootstrapping root filesystem"
# adduser goes in straight after the essential packages: security-misc
# creates groups in its preinst, which runs before apt has configured
# adduser unless something else pulled adduser in earlier.
# wildos-base's apt pins go in before anything is chosen, so the image gets
# the same kernel, firmware, Mesa and FreeRDP versions as an updated PC
# rather than trixie's own.
mmdebstrap \
    --mode=root \
    --variant=apt \
    --architectures=amd64 \
    --include="$PACKAGES" \
    --aptopt='APT::Install-Recommends "false"' \
    --skip=download/empty \
    --skip=essential/unlink \
    --setup-hook='mkdir -p "$1/var/cache/apt/archives" "$1/usr/share/keyrings" "$1/var/lib/security-misc" "$1/etc/dpkg/dpkg.cfg.d" "$1/etc/apt/preferences.d"' \
    --setup-hook="copy-in $SRC/packages/wildos-base/files/apt/wildos-freerdp.pref /etc/apt/preferences.d/" \
    --setup-hook="copy-in $SRC/packages/wildos-base/files/apt/wildos-newer.pref /etc/apt/preferences.d/" \
    --setup-hook="copy-in $SRC/build/90-wildos-slim /etc/dpkg/dpkg.cfg.d/" \
    --essential-hook='APT_CONFIG="$MMDEBSTRAP_APT_CONFIG" apt-get install --yes -qq adduser >/dev/null' \
    --setup-hook='touch "$1/var/lib/security-misc/skip_install_check"' \
    --setup-hook="sync-in $CACHE /var/cache/apt/archives/" \
    --setup-hook="copy-in $KICKSECURE_KEY $BRAVE_KEY $MULLVAD_KEY /usr/share/keyrings/" \
    --customize-hook="sync-out /var/cache/apt/archives $CACHE" \
    --customize-hook="bash $SRC/build/run-hooks.sh \"\$1\" $SRC/build/hooks" \
    "$SUITE" "$ROOTFS" \
    "deb http://deb.debian.org/debian $SUITE $DEBIAN_COMPONENTS" \
    "deb http://deb.debian.org/debian $SUITE-updates $DEBIAN_COMPONENTS" \
    "deb http://deb.debian.org/debian $SUITE-backports $DEBIAN_COMPONENTS" \
    "deb http://security.debian.org/debian-security $SUITE-security $DEBIAN_COMPONENTS" \
    "deb [signed-by=$KICKSECURE_KEY] https://deb.kicksecure.com $SUITE main contrib non-free" \
    "deb [signed-by=$BRAVE_KEY arch=amd64] https://brave-browser-apt-release.s3.brave.com/ stable main" \
    "deb [signed-by=$MULLVAD_KEY arch=amd64] https://repository.mullvad.net/deb/stable stable main" \
    "deb [trusted=yes] copy://$WORK/repo ./"
fi

# systemd refuses to switch root into a tree without os-release, which surfaces
# only at boot as an unhelpful emergency shell. Catch it here instead.
if [ ! -s "$ROOTFS/etc/os-release" ]; then
    echo "ERROR: rootfs has no os-release; wildos-base did not install correctly" >&2
    exit 1
fi

# Every pinned and default app is really in the image, starts a program that
# is there, and survives the installer removing the live-session packages.
log "Checking the apps Wild OS comes with"
python3 "$SRC/tools/check-apps.py" --rootfs "$ROOTFS" --packages "$PACKAGES"

# The installer adds exactly one GRUB integration package to the target. If the
# image already has one, the pool's version would conflict with it.
for pkg in grub-pc grub-efi-amd64; do
    if chroot "$ROOTFS" dpkg-query -W -f='${Status}' "$pkg" 2>/dev/null | grep -q "ok installed"; then
        echo "ERROR: $pkg is installed in the image; it must only come from the installer pool" >&2
        exit 1
    fi
done

log "Assembling ISO tree"
KVER=$(basename "$(ls -1d "$ROOTFS"/lib/modules/* | sort -V | tail -1)")
mkdir -p "$WORK/iso/live" "$WORK/iso/LiveOS" "$WORK/iso/boot/grub"
cp "$ROOTFS/boot/vmlinuz-$KVER" "$WORK/iso/live/vmlinuz"
# The live initramfs is generated by a hook outside /boot so the installed
# system never inherits it.
mv "$ROOTFS/live-initrd.img" "$WORK/iso/live/initrd.img"
# GRUB packages for the installer; must sit outside the squashfs or the
# installed system would carry a copy of both.
mv "$ROOTFS/live-pool" "$WORK/iso/pool"
LANGUAGES="$SRC/packages/wildos-live/files/languages"
# One entry per language: picking it shows the main menu again with that
# language passed to the live system.
grep -v '^#' "$LANGUAGES" | awk -F '\t' '{
    printf "    menuentry \"%s\" --class wildos-lang-%s {\n        set wildos_lang=%s\n        export wildos_lang\n        configfile /boot/grub/grub.cfg\n    }\n", $3, $1, $1
}' > "$WORK/grub-languages.cfg"
sed "s/@VOLID@/$VOLID/g; s/@VERSION@/$VERSION/g" "$SRC/build/iso/grub.cfg" \
    | sed -e "/^@LANGUAGES@\$/{r $WORK/grub-languages.cfg" -e 'd}' > "$WORK/iso/boot/grub/grub.cfg"
# With the image's own fonts: the builder has none for Thai, Hindi or Chinese.
WILDOS_FONTS="$ROOTFS/usr/share/fonts" \
    bash "$SRC/packages/wildos-branding/tools/grub-theme.sh" usb "$WORK/iso/boot/grub/themes/wildos" \
    "$SRC/branding/logo/wild-os-icon.svg" "$VERSION" "$LANGUAGES"

log "Compressing root filesystem"
mksquashfs "$ROOTFS" "$WORK/iso/LiveOS/squashfs.img" \
    -noappend -comp zstd -Xcompression-level "$SQUASH_LEVEL" -b 1M \
    -wildcards -e 'proc/*' 'sys/*' 'dev/*' 'run/*' 'tmp/*'

log "Writing $ISO_NAME"
bash "$SRC/build/iso/make-iso.sh" "$WORK/iso" "$OUT/$ISO_NAME" "$VOLID"
(cd "$OUT" && sha256sum "$ISO_NAME" > "$ISO_NAME.sha256")

[ "$INCREMENTAL" = 1 ] && inc_save

# The rootfs and ISO tree are about 10 GB. A normal build makes them from
# scratch every time and keeps only the apt cache; an incremental one keeps
# its rootfs in $WORK/inc instead.
rm -rf "$WORK/rootfs" "$WORK/iso" "$WORK/pkgsrc" "$WORK/repo"

log "Done: out/$ISO_NAME ($(du -h "$OUT/$ISO_NAME" | cut -f1))"
