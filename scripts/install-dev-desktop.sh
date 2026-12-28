#!/bin/sh
# Register the local development binary's desktop id so KDE's portal accepts
# Registry.Register for io.github.joe-magg.clickway2fast.
set -eu
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
dest="${XDG_DATA_HOME:-$HOME/.local/share}/applications/io.github.joe-magg.clickway2fast.desktop"
mkdir -p "$(dirname "$dest")"
# TryExec must be absent (or valid on PATH) for the portal's host-app lookup in a checkout.
sed -e '/^TryExec=/d' -e "s|^Exec=.*|Exec=$ROOT/clickway2fast|" "$ROOT/packaging/clickway2fast.desktop" > "$dest"
echo "Installed $dest"
