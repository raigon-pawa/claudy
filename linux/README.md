# Claudy for Linux

A terminal built around [Claude Code](https://code.claude.com/docs). It has the same Claude features as [Claudy for Windows](https://github.com/raigon-pawa/claudy), but it's a separate app: Windows Terminal, on which the Windows version is based, can't run on Linux. This one is written in Python, with GTK 3 and [VTE](https://gitlab.gnome.org/GNOME/vte), the terminal engine of GNOME Terminal.

If an AppImage says that it needs FUSE, start it with `--appimage-extract-and-run`.

## Command line

| Command | What it does |
|:--|:--|
| `claudy` | Opens a window in the current folder |
| `claudy -d FOLDER` | Opens a window in another folder |
| `claudy --claude` | Starts Claude Code. Its options go after `--`, as in `claudy --claude -- --continue` |
| `claudy --tab` | Opens a tab in the last window instead of a new window |
| `claudy -- COMMAND` | Runs a command instead of your shell |

## Keyboard shortcuts

| Keys | Action |
|:--|:--|
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>L</kbd> | New Claude tab |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>E</kbd> | Split the pane with Claude |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>J</kbd> | Go to the next Claude tab, waiting ones first |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> | Show or hide the sidebar |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd> | Show or hide the status bar |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>P</kbd> | Command palette, which lists all other shortcuts |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>T</kbd> / <kbd>W</kbd> | New tab / close the pane |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>D</kbd> | Split the pane with a shell |
| <kbd>Alt</kbd>+arrow keys | Go to another pane |
| <kbd>Shift</kbd>+<kbd>Enter</kbd> | New line in Claude's prompt |

## Settings

Use the settings dialog (<kbd>Ctrl</kbd>+<kbd>,</kbd>) or edit `~/.config/claudy/settings.json`. *Open the settings file* in the command palette creates one with all settings and shortcuts in it. Changes apply right away. To change a shortcut:

```json
{
    "shortcuts": {
        "newClaudeTab": "<Control><Shift>l",
        "find": ["F3", "<Control><Shift>f"]
    }
}
```

## Run it from source

You need Python 3.9 or newer, PyGObject with Cairo, GTK 3 and VTE 2.91. `python3 packaging/check.py` tells you which packages to install if something is missing.

```sh
git clone https://github.com/raigon-pawa/claudy.git
cd claudy/linux
python3 -m claudy
```

## Tests

```sh
python3 -m unittest discover -s tests   # The logic. This doesn't need a display.
python3 tests/smoke.py .                # Opens Claudy and uses it, with a stand-in for Claude Code.
```

## Build the packages

This needs Docker with BuildKit, and works on Linux, macOS and Windows. Run it in the root folder of the repository:

```sh
docker build -f linux/packaging/Dockerfile --output bin/linux .
```

For the Flatpak, run `linux/packaging/flatpak/build.sh`.
