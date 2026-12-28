#!/bin/sh
# Local prebuilt RPM build (Fedora x86_64). For COPR, wire the same files into a source build.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$ROOT"

BLOOD_BIN="${BLOOD:-}"
if [ -z "$BLOOD_BIN" ]; then
  if command -v blood >/dev/null 2>&1; then
    BLOOD_BIN=$(command -v blood)
  elif [ -x "$HOME/.blood/bin/blood" ]; then
    BLOOD_BIN="$HOME/.blood/bin/blood"
  else
    echo "blood 0.0.26 not found; set BLOOD=/path/to/blood" >&2
    exit 1
  fi
fi

# Blood's external-FFI confinement admits prefix headers under <cc-prefix>/include only when
# the compiler wrapper lives in a directory named bin. Install the package wrapper there.
UI_PREFIX="${WGPU_PREFIX:-$HOME/.local/blood-ui}"
install -m 0755 "$ROOT/native/wgpu-clang-pkg" "$UI_PREFIX/bin/cw2f-wgpu-clang-pkg"
export BLOOD_CC="$UI_PREFIX/bin/cw2f-wgpu-clang-pkg"
if [ -n "${BLOOD_CLANG_LIBDIR:-}" ]; then
  export LD_LIBRARY_PATH="$BLOOD_CLANG_LIBDIR${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

mkdir -p target target/rpm
"$BLOOD_BIN" build -o "$ROOT/target/clickway2fast"
cp -f "$UI_PREFIX/lib/libwgpu_native.so" "$ROOT/target/libwgpu_native.so"

QA_RPATHS=2 rpmbuild -bb packaging/clickway2fast.spec \
  --define "projectdir $ROOT" \
  --define "_topdir $ROOT/target/rpm"

ls -l "$ROOT"/target/rpm/RPMS/x86_64/clickway2fast-*.rpm
