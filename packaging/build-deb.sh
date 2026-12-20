#!/bin/bash
# Builds the .deb in a throwaway container; the package lands in dist/.
#   packaging/build-deb.sh [image, default ubuntu:26.04; debian:testing, ubuntu:26.10]
# Each is tied to the Qt of the system it was built on. Builds what is committed.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
image=${1:-ubuntu:26.04}
spec=$root/packaging/wingos-lsw.spec
version=$(sed -n 's/^Version: *//p' "$spec")-$(sed -n 's/^Release: *\([0-9]*\).*/\1/p' "$spec")
[ -z "$(git -C "$root" status --porcelain)" ] || echo "note: uncommitted changes are not in the package" >&2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/src" "$root/dist"
git -C "$root" archive HEAD | tar -x -C "$work/src"
cp -r "$work/src/packaging/debian" "$work/src/debian"
jobs=${LSW_BUILD_JOBS:-4}
# Public images: a login saved for something else isn't needed, and may be refused.
echo '{}' > "$work/auth.json"
podman pull -q --authfile "$work/auth.json" "docker.io/library/$image" >/dev/null
nice -n 10 podman run --rm --memory 6g --memory-swap 6g --cpus "$jobs" --security-opt label=disable -v "$work:/deb" -v "$root/dist:/dist" "docker.io/library/$image" bash -euc '
    export DEBIAN_FRONTEND=noninteractive DEB_BUILD_OPTIONS="parallel='"$jobs"'"
    apt-get -qq update; apt-get -qqy install dpkg-dev devscripts equivs >/dev/null 2>&1
    cd /deb/src
    . /etc/os-release
    # "-" splits off a Debian revision, which a native package has none of.
    printf "wingos-lsw (%s~%s%s) unstable; urgency=medium\n\n  * See packaging/wingos-lsw.spec for what changed.\n\n -- veludandi <42834442+LavakumarVeludandi@users.noreply.github.com>  %s\n" \
        "'"${version/-/+}"'" "$ID" "${VERSION_ID:-$VERSION_CODENAME}" "$(date -R)" > debian/changelog
    mk-build-deps -i -r -t "apt-get -qqy --no-install-recommends" debian/control >/deb/deps.log 2>&1 || { tail -20 /deb/deps.log; exit 1; }
    dpkg-buildpackage -b -us -uc > /deb/build.log 2>&1 || { grep -iE "error|FAILED" /deb/build.log | head -30; tail -30 /deb/build.log; exit 1; }
    grep -E "tests passed" /deb/build.log
    # GitHub turns "~" into "." in a release's file names: the same here, so the checksums match.
    for f in /deb/wingos-lsw_*.deb; do b=$(basename "$f"); cp "$f" "/dist/${b//\~/.}"; done'
ls -l "$root"/dist/*.deb
