# Builds all packages of Claudy for Linux, except for the Flatpak. See ../README.md.
FROM ubuntu:22.04 AS stage
RUN apt-get update && apt-get install -y --no-install-recommends librsvg2-bin python3
COPY LICENSE /src/
COPY linux /src
RUN sed -n 's/^__version__ = "\(.*\)"/\1/p' /src/claudy/__init__.py >/version && test -s /version
RUN mkdir -p /src/data/icons && for size in 48 128 256; do \
        rsvg-convert -w $size -h $size /src/data/io.github.raigon_pawa.claudy.svg -o /src/data/icons/$size.png; done
RUN find /src -type d -exec chmod 755 {} + && find /src -type f -exec chmod 644 {} + && chmod 755 /src/packaging/*.sh /src/packaging/AppRun /src/tests/claude
RUN DESTDIR=/stage PREFIX=/usr EXEC=claudy /src/packaging/install.sh

FROM goreleaser/nfpm:v2.49.2 AS packages
COPY --from=stage /src /src
COPY --from=stage /stage /stage
COPY --from=stage /version /version
RUN mkdir /out && export VERSION=$(cat /version) RPM_DEPENDS && config=/src/packaging/nfpm.yaml && \
    RPM_DEPENDS='"python3 >= 3.9", python3-gobject, python3-cairo, gtk3, vte291' && \
    sed "s|\${RPM_DEPENDS}|$RPM_DEPENDS|" $config >/tmp/fedora.yaml && \
    for format in deb rpm archlinux apk; do nfpm package -f /tmp/fedora.yaml -p $format -t /out/; done && \
    RPM_DEPENDS='"python3 >= 3.9", python3-gobject, python3-gobject-Gdk, python3-gobject-cairo, typelib-1_0-Gtk-3_0, typelib-1_0-Vte-2_91' && \
    sed "s|\${RPM_DEPENDS}|$RPM_DEPENDS|" $config >/tmp/suse.yaml && \
    nfpm package -f /tmp/suse.yaml -p rpm -t /out/claudy-$VERSION-1.opensuse.noarch.rpm

FROM ghcr.io/void-linux/void-glibc-full:latest AS xbps
COPY --from=stage /src /src
COPY --from=stage /stage /stage
COPY --from=stage /version /version
RUN VERSION=$(cat /version) /src/packaging/xbps.sh

FROM ubuntu:22.04 AS tarball
COPY --from=stage /src /src
COPY --from=stage /version /version
RUN name=claudy-$(cat /version)-linux && mkdir -p /out /tmp/$name && cd /src && \
    cp -r LICENSE README.md claudy data /tmp/$name/ && cp packaging/install.sh packaging/check.py /tmp/$name/ && \
    tar -C /tmp --owner=0 --group=0 --sort=name -czf /out/$name.tar.gz $name

# The oldest system decides which ones the AppImage runs on: those with glibc 2.35 or newer.
FROM --platform=linux/amd64 ubuntu:22.04 AS bundle-amd64
FROM --platform=linux/arm64 ubuntu:22.04 AS bundle-arm64

FROM bundle-amd64 AS appdir-amd64
RUN apt-get update && apt-get install -y --no-install-recommends binutils python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-vte-2.91 libgtk-3-bin ibus-gtk3 libglib2.0-bin shared-mime-info adwaita-icon-theme hicolor-icon-theme librsvg2-common
COPY --from=stage /src /src
COPY --from=stage /stage /stage
RUN bash /src/packaging/bundle.sh

FROM bundle-arm64 AS appdir-arm64
RUN apt-get update && apt-get install -y --no-install-recommends binutils python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-vte-2.91 libgtk-3-bin ibus-gtk3 libglib2.0-bin shared-mime-info adwaita-icon-theme hicolor-icon-theme librsvg2-common
COPY --from=stage /src /src
COPY --from=stage /stage /stage
RUN bash /src/packaging/bundle.sh

FROM ubuntu:22.04 AS appimage
RUN apt-get update && apt-get install -y --no-install-recommends squashfs-tools
ARG RUNTIME=https://github.com/AppImage/type2-runtime/releases/download/20251108
ADD --checksum=sha256:2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d $RUNTIME/runtime-x86_64 /runtime-x86_64
ADD --checksum=sha256:00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444 $RUNTIME/runtime-aarch64 /runtime-aarch64
COPY --from=stage /version /version
COPY --from=appdir-amd64 /AppDir /x86_64
COPY --from=appdir-arm64 /AppDir /aarch64
RUN mkdir /out && for arch in x86_64 aarch64; do \
        mksquashfs /$arch /tmp/$arch.squashfs -root-owned -noappend -comp zstd -Xcompression-level 19 -quiet -no-progress && \
        file=/out/Claudy-$(cat /version)-$arch.AppImage && cat /runtime-$arch /tmp/$arch.squashfs >$file && chmod 755 $file || exit 1; done

FROM scratch
COPY --from=packages /out/ /
COPY --from=xbps /out/ /
COPY --from=tarball /out/ /
COPY --from=appimage /out/ /
