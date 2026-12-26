#!/bin/sh
# Builds the Flatpak into bin/linux. This needs flatpak and flatpak-builder.
#   build.sh [folder for temporary files]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
work=${1:-$root/bin/flatpak}
id=io.github.raigon_pawa.claudy
version=$(sed -n 's/^__version__ = "\(.*\)"/\1/p' "$root/linux/claudy/__init__.py")
flathub=https://dl.flathub.org/repo/flathub.flatpakrepo

mkdir -p "$work" "$root/bin/linux"
flatpak remote-add --user --if-not-exists flathub "$flathub"
flatpak-builder --user --install-deps-from=flathub --disable-rofiles-fuse --force-clean \
    --state-dir="$work/state" --repo="$work/repo" "$work/build" "$here/$id.yaml"
flatpak build-bundle --runtime-repo="$flathub" "$work/repo" "$root/bin/linux/Claudy-$version-$(uname -m).flatpak" "$id" stable
