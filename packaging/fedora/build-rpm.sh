#!/usr/bin/env bash
# Build the Fedora package of Freefall for KDE Plasma from the last commit.
# Builds only; never uploads or publishes.
#
#   packaging/fedora/build-rpm.sh [--deps] [--source-only]
#
#   --deps         first install what the build needs (dnf, as root)
#   --source-only  stop at the source package, which builds without a network
#
# Runs on Fedora x86_64, or in its container (README.md). Crates come from
# clients/Cargo.lock and wheels from scripts/brain-lock-linux.txt, both by
# checksum.
#
# Output: .scratch/rpm/out/
set -euo pipefail

ROOT=$(cd "$(dirname "$0")/../.." && pwd)
WORK="$ROOT/.scratch/rpm"
OUT="$WORK/out"
SPEC="$ROOT/packaging/fedora/freefall-kde.spec"
PYTHON=/usr/bin/python3.13

deps=
stage=-ba
for arg in "$@"; do
  case "$arg" in
    --deps) deps=1 ;;
    --source-only) stage=-bs ;;
    *) echo "unknown option: $arg" >&2; exit 2 ;;
  esac
done

if [ -n "$deps" ]; then
  as_root=
  [ "$(id -u)" = 0 ] || as_root=sudo
  $as_root dnf -y install 'dnf-command(builddep)' git-core rpm-build xz
  $as_root dnf -y builddep "$SPEC"
fi

# The container's root does not own a mounted checkout.
git() { command git -c safe.directory="$ROOT" -C "$ROOT" "$@"; }

if [ -n "$(git status --porcelain)" ]; then
  echo "note: the package is made from the last commit; uncommitted changes are left out" >&2
fi

# 0.3.1 at its release tag; otherwise 0.3.1^<commit time>.g<commit>, which is
# newer than 0.3.1 and older than what follows.
base=$(sed -n 's/^version = "\(.*\)"$/\1/p' "$ROOT/pyproject.toml" | head -n 1)
snapshot=
if ! git tag --points-at HEAD | grep -qx "v$base"; then
  snapshot="^$(TZ=UTC git log -1 --date=format-local:%Y%m%d%H%M%S --format=%cd).g$(git rev-parse --short=7 HEAD)"
fi
version="$base$snapshot"
echo "freefall-kde $version"

top="$WORK/rpmbuild"
rm -rf "$top" "$OUT"
mkdir -p "$top/SOURCES" "$top/SPECS" "$OUT"

echo "1/4 source"
git archive --format=tar.gz --prefix="freefall-$version/" -o "$top/SOURCES/freefall-$version.tar.gz" HEAD
src="$WORK/src"
rm -rf "$src"
mkdir -p "$src"
tar -xzf "$top/SOURCES/freefall-$version.tar.gz" -C "$src" --strip-components=1

echo "2/4 crates"
(cd "$src/clients" && cargo vendor --quiet --locked vendor >/dev/null)
tar -C "$src/clients" --sort=name --owner=0 --group=0 --numeric-owner -cf - vendor |
  xz -T0 -2 >"$top/SOURCES/freefall-crates-$version.tar.xz"

echo "3/4 wheels"
rm -rf "$WORK/venv" "$WORK/wheels"
"$PYTHON" -m venv "$WORK/venv"
"$WORK/venv/bin/python" -I -m pip download --quiet --disable-pip-version-check --require-hashes --no-deps \
  --only-binary ':all:' --index-url https://pypi.org/simple -d "$WORK/wheels" -r "$src/scripts/brain-lock-linux.txt"
tar -C "$WORK/wheels" -cf "$top/SOURCES/freefall-wheels-$version.tar" .

echo "4/4 package"
sed "s/^%global snapshot .*/%global snapshot ${snapshot:-%\{nil\}}/" "$src/packaging/fedora/freefall-kde.spec" \
  >"$top/SPECS/freefall-kde.spec"
rpmbuild "$stage" --define "_topdir $top" "$top/SPECS/freefall-kde.spec"
find "$top/RPMS" "$top/SRPMS" -name '*.rpm' -exec cp -t "$OUT" {} + 2>/dev/null || true
ls -lh "$OUT"
