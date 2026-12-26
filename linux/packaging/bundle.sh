#!/bin/bash
# Puts Claudy, Python, GTK and VTE into /AppDir. It's meant to run in the container of the Dockerfile.
set -euo pipefail

app=/AppDir
lib=$app/usr/lib
triplet=$(gcc -print-multiarch 2>/dev/null || dpkg-architecture -qDEB_HOST_MULTIARCH 2>/dev/null || echo "$(uname -m)-linux-gnu")
system=/usr/lib/$triplet
python=$(python3 -c 'import sys; print("python%d.%d" % sys.version_info[:2])')

mkdir -p "$lib" "$app/usr/bin" "$app/usr/share"
cp -a /stage/usr/share/claudy "$app/usr/share/"
cp -a /stage/usr/share/icons "$app/usr/share/"
cp "$(readlink -f /usr/bin/python3)" "$app/usr/bin/python3"
cp -a "/usr/lib/$python" "$lib/"
(cd "$lib/$python" && rm -rf test idlelib lib2to3 distutils ensurepip tkinter turtledemo pydoc_data unittest venv curses dbm sqlite3 \
    __pycache__ config-* lib-dynload/_dbm* lib-dynload/_gdbm* lib-dynload/_sqlite* lib-dynload/_curses* lib-dynload/readline* lib-dynload/_tkinter*)
mkdir -p "$lib/site"
cp -a /usr/lib/python3/dist-packages/gi /usr/lib/python3/dist-packages/cairo "$lib/site/"
mkdir -p "$lib/girepository-1.0" "$lib/gio/modules" "$lib/im"
cp "$system"/girepository-1.0/*.typelib "$lib/girepository-1.0/"
cp /usr/lib/girepository-1.0/*.typelib "$lib/girepository-1.0/" 2>/dev/null || true
cp "$system"/gtk-3.0/3.0.0/immodules/im-{ibus,wayland,xim}.so "$lib/im/"
# Without this GTK can't load any pictures, not even its own.
mkdir -p "$app/usr/share/mime"
cp /usr/share/mime/mime.cache "$app/usr/share/mime/"
mkdir -p "$app/usr/share/glib-2.0/schemas"
cp /usr/share/glib-2.0/schemas/org.gtk.Settings.*.xml "$app/usr/share/glib-2.0/schemas/"
glib-compile-schemas "$app/usr/share/glib-2.0/schemas"
"$system/libgtk-3-0/gtk-query-immodules-3.0" "$lib"/im/*.so | grep -v '^#' | sed "s|$lib|@LIB@|" >"$lib/im/immodules.cache"

# These have to come from the user's system, because they belong to its kernel, its C library or its graphics driver.
never='^(ld-linux.*|libc|libm|libdl|libpthread|librt|libresolv|libutil|libnsl|libGL|libEGL|libGLX|libGLdispatch|libOpenGL|libdrm|libgbm)\.so'
# These should come from there too, but Claudy brings its own in case that they're missing.
# See https://github.com/AppImage/pkg2appimage/blob/master/excludelist.
fallback='^(libX11|libX11-xcb|libxcb|libwayland-client|libfontconfig|libfreetype|libharfbuzz|libfribidi|libthai|libz|libgcc_s|libstdc\+\+|libuuid|libp11-kit|libgmp|libcom_err|libgpg-error)\.so'

find "$app" -type f \( -name '*.so*' -o -name python3 \) >/tmp/objects
ls "$system"/{libgtk-3,libgdk-3,libvte-2.91,libgirepository-1.0,libgdk_pixbuf-2.0,libpangocairo-1.0,libpangoft2-1.0,libgio-2.0,libcairo-gobject}.so.? >>/tmp/objects
xargs ldd </tmp/objects 2>/dev/null | awk '$2 == "=>" && $3 ~ /^\// { print $3 }' | sort -u >/tmp/libraries
grep "^$system/" /tmp/objects >>/tmp/libraries
sort -u /tmp/libraries | while read -r file; do
    name=$(basename "$file")
    if [[ $name =~ $never ]]; then
        continue
    elif [[ $name =~ $fallback ]]; then
        mkdir -p "$app/usr/fallback/$name"
        cp -L "$file" "$app/usr/fallback/$name/"
    else
        cp -L "$file" "$lib/"
    fi
done
find "$app" -type f \( -name '*.so*' -o -name python3 \) -exec strip --strip-unneeded {} + 2>/dev/null || true
"$app/usr/bin/python3" -m compileall -q -s "$app" "$lib/$python" "$lib/site" "$app/usr/share/claudy" >/dev/null || true

# GTK can only load the usual icons with a large SVG library, unless they're converted.
icons=$app/usr/share/icons/hicolor
cp /usr/share/icons/hicolor/index.theme "$icons/"
for size in 16 32 48; do
    mkdir -p "$icons/${size}x$size/actions"
    for icon in window-{close,minimize,maximize,restore} pan-{down,up,start,end} go-{up,down,next,previous} list-{add,remove} \
        edit-{find,clear,copy,paste} object-select open-menu view-more dialog-{warning,error,information,question} document-open \
        folder value-{increase,decrease}; do
        file=$(find /usr/share/icons/Adwaita -name "$icon-symbolic.svg" | head -1)
        if [ -n "$file" ]; then
            gtk-encode-symbolic-svg "$file" "${size}x$size" -o "$icons/${size}x$size/actions"
        else
            echo "There's no icon $icon"
        fi
    done
done

# The licenses of everything that's in here.
mkdir -p "$app/usr/share/doc/claudy"
cp /src/LICENSE "$app/usr/share/doc/claudy/copyright"
{ cat /tmp/libraries; echo "/usr/lib/$python/os.py"; echo /usr/lib/python3/dist-packages/gi/__init__.py; echo /usr/lib/python3/dist-packages/cairo/__init__.py; echo /usr/share/icons/Adwaita/index.theme; echo /usr/share/mime/packages/freedesktop.org.xml; } |
    while read -r file; do dpkg -S "$file" "${file#/usr}" "$(readlink -f "$file")" 2>/dev/null || true; done |
    cut -d: -f1 | sort -u | while read -r package; do
    if [ -e "/usr/share/doc/$package/copyright" ]; then
        mkdir -p "$app/usr/share/doc/$package"
        cp -L "/usr/share/doc/$package/copyright" "$app/usr/share/doc/$package/"
    fi
    dpkg-query -W -f '${Package} ${Version}\n' "$package" 2>/dev/null | head -1
done >"$app/usr/share/doc/claudy/bundled-packages.txt"
cat >"$app/usr/share/doc/claudy/README.txt" <<'TEXT'
Claudy comes with unmodified files of the Ubuntu 22.04 packages in bundled-packages.txt. Each of them has its
license in its own folder next to this one. The source code of each package is at https://launchpad.net/ubuntu
and on https://archive.ubuntu.com/ubuntu.
TEXT

id=io.github.raigon_pawa.claudy
install -D -m 644 "/stage/usr/share/metainfo/$id.metainfo.xml" "$app/usr/share/metainfo/$id.appdata.xml"
install -D -m 644 "/stage/usr/share/applications/$id.desktop" "$app/usr/share/applications/$id.desktop"
ln -s "usr/share/applications/$id.desktop" "$app/$id.desktop"
cp "/stage/usr/share/icons/hicolor/256x256/apps/$id.png" "$app/$id.png"
ln -s "$id.png" "$app/.DirIcon"
install -m 755 /src/packaging/AppRun "$app/AppRun"
du -sh "$app"
