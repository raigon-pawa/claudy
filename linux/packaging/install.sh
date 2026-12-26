#!/bin/sh
# Installs Claudy for the current user, or for everyone if it's run as root.
#   ./install.sh              installs it
#   ./install.sh --uninstall  removes it again. Your settings are kept.
# Set PREFIX to choose another place, and DESTDIR to build a package.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
check=$here/check.py
# In the repository this script is in a folder of its own.
[ -d "$here/claudy" ] || here=$(dirname "$here")
id=io.github.raigon_pawa.claudy
if [ -z "${PREFIX:-}" ]; then
    if [ "$(id -u)" = 0 ]; then PREFIX=/usr/local; else PREFIX=$HOME/.local; fi
fi
root=${DESTDIR:-}$PREFIX

remove() {
    rm -rf "$root/share/claudy"
    rm -f "$root/bin/claudy" "$root/share/applications/$id.desktop" "$root/share/metainfo/$id.metainfo.xml"
    rm -f "$root/share/icons/hicolor/"*"/apps/$id."*
}

refresh() {
    [ -z "${DESTDIR:-}" ] || return 0
    update-desktop-database -q "$PREFIX/share/applications" 2>/dev/null || true
    gtk-update-icon-cache -q -t "$PREFIX/share/icons/hicolor" 2>/dev/null || true
}

if [ "${1:-}" = --uninstall ]; then
    remove
    refresh
    echo "Claudy was removed. Your settings are still in ${XDG_CONFIG_HOME:-$HOME/.config}/claudy."
    exit 0
fi

if [ -z "${DESTDIR:-}" ] && ! python3 "$check"; then
    exit 1
fi

remove
mkdir -p "$root/bin" "$root/share/claudy/claudy" "$root/share/applications" "$root/share/metainfo"
cp "$here"/claudy/*.py "$root/share/claudy/claudy/"
sed "s|@DATADIR@|$PREFIX/share|" "$here/data/claudy.in" >"$root/bin/claudy"
chmod 755 "$root/bin/claudy"
sed "s|^Exec=claudy|Exec=${EXEC:-$PREFIX/bin/claudy}|" "$here/data/$id.desktop" >"$root/share/applications/$id.desktop"
cp "$here/data/$id.metainfo.xml" "$root/share/metainfo/"
for size in 48 128 256; do
    [ -e "$here/data/icons/$size.png" ] || continue
    mkdir -p "$root/share/icons/hicolor/${size}x$size/apps"
    cp "$here/data/icons/$size.png" "$root/share/icons/hicolor/${size}x$size/apps/$id.png"
done
mkdir -p "$root/share/icons/hicolor/scalable/apps"
cp "$here/data/$id.svg" "$root/share/icons/hicolor/scalable/apps/$id.svg"
refresh

if [ -z "${DESTDIR:-}" ]; then
    echo "Claudy was installed. Start it from your apps, or run $PREFIX/bin/claudy."
fi
