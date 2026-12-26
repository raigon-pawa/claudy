#!/bin/sh
# Makes the package for Void Linux.
set -eu
mkdir -p /void
cp -a /stage/usr /void/
mkdir -p /void/usr/share/licenses/claudy
cp /src/LICENSE /void/usr/share/licenses/claudy/
cat >/void/INSTALL <<'TEXT'
#!/bin/sh
# $1 is the action.
[ "$1" = post ] || exit 0
exec sh ./usr/share/claudy/postinstall.sh
TEXT
cp /src/packaging/postinstall.sh /void/usr/share/claudy/
cat >/void/REMOVE <<'TEXT'
#!/bin/sh
[ "$1" = pre ] && rm -rf usr/share/claudy/claudy/__pycache__
exit 0
TEXT
chmod 755 /void/INSTALL /void/REMOVE
mkdir -p /out
cd /out
xbps-create -A noarch -n "claudy-${VERSION}_1" -s "A terminal built around Claude Code" \
    -D "python3>=3.9_1 python3-gobject>=0 python3-cairo>=0 gtk+3>=0 vte3>=0" \
    -H https://github.com/raigon-pawa/claudy -l MIT -m "raigon-pawa <41849189+raigon-pawa@users.noreply.github.com>" /void
