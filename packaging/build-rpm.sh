#!/bin/bash
# Builds the RPM in a throwaway Fedora container; the packages land in dist/.
#   packaging/build-rpm.sh [fedora release, default 45]
# Builds what is committed (git archive HEAD), not uncommitted changes.
# STRATA_SRC=/path/to/strata also builds lsw-ui: Strata is compiled from that
# checkout (read-only) in the same container, and only its library, QML module
# and licences go in the package; its source stays out (also of the src.rpm).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
release=${1:-45}
version=$(sed -n 's/^Version: *//p' "$root/packaging/wingos-lsw.spec")
[ -z "$(git -C "$root" status --porcelain)" ] || echo "note: uncommitted changes are not in the package" >&2
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/SOURCES" "$work/SPECS" "$root/dist"
git -C "$root" archive --format=tar.gz --prefix="wingos-lsw-$version/" -o "$work/SOURCES/wingos-lsw-$version.tar.gz" HEAD
cp "$root/packaging/wingos-lsw.spec" "$work/SPECS/"
# Capped, so a build beside a running Windows can't starve the desktop: past
# the limit the build is stopped, not the computer frozen.
jobs=${LSW_BUILD_JOBS:-4}
strata=() define=()
if [ -n "${STRATA_SRC:-}" ]; then
    strata=(-v "$(cd "$STRATA_SRC" && pwd):/strata:ro")
    define=(--define "strata_prefix /usr/lib64/wingos-lsw/strata")
fi
nice -n 10 podman run --rm --memory 6g --memory-swap 6g --cpus "$jobs" --security-opt label=disable -v "$work:/rpm" -v "$root/dist:/dist" "${strata[@]}" "registry.fedoraproject.org/fedora:$release" bash -euc '
    dnf -y -q install rpm-build "dnf-command(builddep)" >/dev/null
    if [ -d /strata ]; then
        dnf -y -q install cmake ninja-build gcc-c++ pkgconf-pkg-config pulseaudio-libs-devel qt6-qtbase-private-devel qt6-qtdeclarative-devel \
            qt6-qtshadertools-devel qt6-qtwayland-devel qt6-qttools-devel >/dev/null
        p=/usr/lib64/wingos-lsw/strata
        cmake -S /strata -B /tmp/strata -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF -DCMAKE_INSTALL_PREFIX=$p -DCMAKE_INSTALL_LIBDIR=lib64 -DCMAKE_SKIP_INSTALL_RPATH=ON >/dev/null
        ninja -C /tmp/strata -j'"$jobs"' >/dev/null && cmake --install /tmp/strata >/dev/null
        mkdir -p $p/licenses
        cp /strata/LICENSE $p/licenses/Strata-LICENSE
        cp /strata/src/strata/fonts/AdwaitaSans-OFL.txt $p/licenses/
        cp /strata/src/strata/icons/lucide/LICENSE $p/licenses/Lucide-LICENSE
        echo "Strata $(git -C /strata rev-parse --short HEAD 2>/dev/null || echo built)"
    fi
    dnf -y -q builddep /rpm/SPECS/wingos-lsw.spec >/dist/builddep.log 2>&1 || { tail -5 /dist/builddep.log; exit 1; }
    set -o pipefail
    rpmbuild --define "_topdir /rpm" --define "_smp_mflags -j'"$jobs"'" "$@" -ba /rpm/SPECS/wingos-lsw.spec 2>&1 | tee /dist/build-rpm.log | { grep -E "tests passed|tests failed|error|Killed|Wrote:" || true; }
    cp /rpm/RPMS/*/*.rpm /rpm/SRPMS/*.rpm /dist/' build "${define[@]}"
ls -l "$root/dist"
