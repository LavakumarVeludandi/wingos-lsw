#!/bin/bash
# Builds the RPM in a throwaway Fedora container; the packages land in dist/.
#   packaging/build-rpm.sh [fedora release, default 45]
# Builds what is committed (git archive HEAD), not uncommitted changes.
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
nice -n 10 podman run --rm --memory 6g --memory-swap 6g --cpus "$jobs" --security-opt label=disable -v "$work:/rpm" -v "$root/dist:/dist" "registry.fedoraproject.org/fedora:$release" bash -euc '
    dnf -y -q install rpm-build "dnf-command(builddep)" >/dev/null
    dnf -y -q builddep /rpm/SPECS/wingos-lsw.spec >/dev/null 2>&1
    set -o pipefail
    rpmbuild --define "_topdir /rpm" --define "_smp_mflags -j'"$jobs"'" -ba /rpm/SPECS/wingos-lsw.spec 2>&1 | tee /dist/build-rpm.log | { grep -E "tests passed|tests failed|error|Killed|Wrote:" || true; }
    cp /rpm/RPMS/*/*.rpm /rpm/SRPMS/*.rpm /dist/'
ls -l "$root/dist"
