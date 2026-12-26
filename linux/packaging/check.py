# Licensed under the MIT license.
"""Checks if everything that Claudy needs is installed."""

import sys

PACKAGES = """Claudy needs a few packages that are missing. Depending on your distribution, install them with:

  Debian, Ubuntu, Mint:  sudo apt install python3-gi python3-gi-cairo gir1.2-gtk-3.0 gir1.2-vte-2.91
  Fedora, RHEL:          sudo dnf install python3-gobject python3-cairo gtk3 vte291
  openSUSE:              sudo zypper install python3-gobject python3-gobject-Gdk python3-gobject-cairo typelib-1_0-Vte-2_91
  Arch, Manjaro:         sudo pacman -S python-gobject python-cairo gtk3 vte3
  Alpine:                sudo apk add py3-gobject3 py3-cairo gtk+3.0 vte3
  Void:                  sudo xbps-install python3-gobject python3-cairo gtk+3 vte3
"""

try:
    if sys.version_info < (3, 9):
        sys.exit("Claudy needs Python 3.9 or newer. This is %s." % sys.version.split()[0])
    import gi

    gi.require_version("Gtk", "3.0")
    gi.require_version("Vte", "2.91")
    gi.require_foreign("cairo")
    from gi.repository import Gtk, Vte  # noqa: F401
except (ImportError, ValueError) as error:
    sys.exit("%s\n(%s)" % (PACKAGES, error))
