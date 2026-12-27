<div align="center">

<img src=".github/assets/banner.png" alt="Claudy: the Windows terminal built around Claude Code" width="100%">

<br>

[![Windows 10 and 11](https://img.shields.io/badge/Windows-10%20%7C%2011-3A322C?style=flat-square&labelColor=1E1A17)](#windows)
[![Linux](https://img.shields.io/badge/Linux-deb%20%7C%20rpm%20%7C%20AppImage%20%7C%20more-3A322C?style=flat-square&labelColor=1E1A17)](#linux)
[![Based on Windows Terminal 1.25](https://img.shields.io/badge/based%20on-Windows%20Terminal%201.25-3A322C?style=flat-square&labelColor=1E1A17)](https://github.com/microsoft/terminal)
[![MIT License](https://img.shields.io/badge/license-MIT-FF7A59?style=flat-square&labelColor=1E1A17)](LICENSE)

**Run several Claude Code sessions at once and see which one needs you.**

[Install](#install) · [Features](#features) · [Shortcuts](#keyboard-shortcuts) · [Settings](#settings) · [Build](#build-from-source)

</div>

<br>

<img src=".github/assets/screenshot.png" alt="Claudy with three Claude Code sessions: one done, one working and one waiting for permission to run a command. The sidebar lists open and recent sessions, and the status bar shows the folder, Git branch and the pending question." width="100%">

Claudy is an unofficial fork of [Windows Terminal](https://github.com/microsoft/terminal) with Claude Code support built into the app itself, plus a few favourites from [Cmder](https://github.com/cmderdev/cmder). You keep the tabs, panes, themes and GPU rendering of Windows Terminal. It has its own settings and leaves an installed Windows Terminal alone.

**On Linux**, Claudy is a separate, smaller app with the same Claude features, built on the terminal engine of GNOME Terminal. [What's different on Linux](#claudy-for-linux)

## Features

### See every session at a glance

<img src=".github/assets/tab-badges.png" alt="Tabs with a working spinner, an amber waiting badge, a green done badge and a red error badge" width="720">

| Badge | Meaning |
|:--|:--|
| Spinner | Claude is working |
| Amber **!** | Claude is waiting for your answer or permission |
| Green check | Claude has finished |
| Red cross | Claude stopped with an error |

Claude Code reports its own status to the terminal, so there are **no hooks to install and nothing to change in your Claude configuration**. This needs Claude Code 2.1.295 or newer.

### Built for working with Claude

- **Status bar** with the folder, the Git branch, what Claude is doing, and how many sessions are working or waiting. Click a count to jump to that session.
- **Sidebar** with your open sessions, waiting ones first, and recent sessions in the current folder. Click one to resume it.
- **Saved tab groups** (Windows). Close a window and get its tabs back later, with their Claude sessions. [How it works](#close-a-window-and-pick-it-up-later)
- **Tab icons that show what's running.** A tab changes its icon while Claude Code runs in it, and sessions connected to Remote Control (`claude rc`) get a blue one.
- **Titles for untitled sessions.** Sessions started with Remote Control don't get a title on their own. Claudy shows your first prompt instead, and asks Claude for a title with `/rename` after its next turn, unless you've started typing.
- **A goose** in the status bar that walks while Claude works, honks when Claude needs you and naps the rest of the time. Click it to go to that session.
- **Alerts** when a session you aren't looking at needs you or finishes. By default, Claudy flashes its taskbar button when its window is in the background. Windows notifications are optional.
- **Claude tabs and splits** that open in the folder you're already in.
- **Ready-made layouts** in the command palette: *Claude + shell* and *Two Claudes side by side*.

### Close a window and pick it up later

When you close a window, Claudy for Windows saves its tabs as a group, like a browser does. Open the group again from **Saved tab groups** in the sidebar or the new tab menu, or press <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>O</kbd> for the last one you closed.

- **You get back** the tabs and splits with their folders, names and colors, and the window's size and position. Each Claude Code session resumes where it left off, also if you had started it from a shell. The text in other terminals isn't saved, and neither are programs that were running in them.
- **Name a group to keep it.** Use the save button in the sidebar, or right-click a group. Named groups stay until you delete them, and are updated when you close their window. Of the others, Claudy keeps the last 10.
- **Crashes and restarts** are covered too: open windows are saved about once a minute.

A window with a single tab is only saved if there's a Claude session in it. To save nothing but the groups you name, turn off **Remember the tabs of closed windows** in the settings.

### Comforts from Cmder (Windows)

- A two-line `λ` prompt with the folder, and the Git branch in PowerShell. A prompt you've set yourself is left alone.
- **Aliases that persist**, for cmd and PowerShell. In cmd, add one with `alias gp=git push $*`.
- Git's Unix tools (`ls`, `grep` and friends) on your `PATH` when Git for Windows is installed.
- **Portable, if you like.** The zip download keeps the app and its settings in one folder.

| Alias | Runs |
|:--|:--|
| `cc` | `claude` |
| `ccc` | `claude --continue` |
| `ccr` | `claude --resume` |

The [shell guide](src/claudy/shell/README.md) covers the other aliases, start-up scripts and prompts.

## Install

### Windows

You need 64-bit Windows 10 version 2004 or newer, or Windows 11. To use the Claude features, install [Claude Code](https://code.claude.com/docs) too.

Download one of these from [Releases](https://github.com/raigon-pawa/claudy/releases):

| Download | Good for | Settings are in |
|:--|:--|:--|
| `Claudy-Setup-x64.exe` | Most people. Installs for your user account, without administrator rights. | `%LOCALAPPDATA%\Claudy` |
| `Claudy-x64.zip` | A portable copy. Extract it somewhere you can write to and run `Claudy.exe`. | The `settings` folder next to it |

The installer adds Claudy to the Start menu. You can also let it add:

- The `claudy` command. For example, `claudy -d .` opens the current folder.
- **Open in Claudy** in the right-click menu of folders. In Windows 11 it's under **Show more options**.

> [!NOTE]
> Neither download is code-signed, so Windows SmartScreen may warn you the first time. You can also [build it yourself](#build-from-source).

**To update,** close Claudy, then run the new installer or extract the new zip over the old folder. Your settings are kept. If your portable copy is version 0.1.0, also delete `WindowsTerminal.exe`, `WindowsTerminalShellExt.dll` and `wtd.exe` from it. The app is now called `Claudy.exe`.

**To uninstall,** use **Settings → Apps** in Windows, or delete the portable folder. The uninstaller leaves your settings in `%LOCALAPPDATA%\Claudy`, so delete that folder too if you don't want them. If you turned on Windows notifications in a portable copy, also delete the registry key `HKEY_CURRENT_USER\Software\Classes\AppUserModelId\Claudy.Terminal`.

### Linux

Download the package for your distribution from [Releases](https://github.com/raigon-pawa/claudy/releases), and install it from the folder that it's in:

| Distribution | Package | Install it with |
|:--|:--|:--|
| Debian 12+, Ubuntu 22.04+, Mint, Pop!_OS | `.deb` | `sudo apt install ./claudy_*.deb` |
| Fedora, RHEL 9, Rocky, Alma | `.noarch.rpm` | `sudo dnf install ./claudy-*-1.noarch.rpm` |
| openSUSE Tumbleweed | `.opensuse.noarch.rpm` | `sudo zypper install --allow-unsigned-rpm ./claudy-*.opensuse.noarch.rpm` |
| Arch, Manjaro, EndeavourOS | `.pkg.tar.zst` | `sudo pacman -U claudy-*.pkg.tar.zst` |
| Alpine | `.apk` | `sudo apk add --allow-untrusted ./claudy_*.apk` |
| Void | `.xbps` | `xbps-rindex -a claudy-*.xbps && sudo xbps-install -R . claudy` |
| Any with Flatpak, x86-64 | `.flatpak` | `flatpak install --user ./Claudy-*.flatpak` |
| Any with glibc 2.35+, x86-64 or ARM64 | `.AppImage` | `chmod +x Claudy-*.AppImage`, then run it |
| Any other | `linux.tar.gz` | Extract it and run `./install.sh` |

All but the Flatpak and the AppImages work on every processor type. The Flatpak downloads GNOME's runtime from Flathub if you don't have it yet, and it runs your shell and Claude Code outside of its sandbox.

**To uninstall,** remove the `claudy` package, or run `./install.sh --uninstall` if you used the tarball. Your settings stay in `~/.config/claudy`.

### Check your download

`SHA256SUMS.txt` in each release has the checksums. On Linux, run `sha256sum --ignore-missing -c SHA256SUMS.txt` in the folder with your downloads. On Windows, compare it with what `Get-FileHash` shows in PowerShell.

## Keyboard shortcuts

| Keys | Action |
|:--|:--|
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>L</kbd> | New Claude tab |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>E</kbd> | Split the pane with Claude |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>J</kbd> | Go to the next Claude tab |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>O</kbd> | Reopen the last closed tab group (Windows) |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>B</kbd> | Show or hide the sidebar |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>S</kbd> | Show or hide the status bar |
| <kbd>Ctrl</kbd>+<kbd>Shift</kbd>+<kbd>P</kbd> | Command palette |
| <kbd>Win</kbd>+<kbd>Alt</kbd>+<kbd>`</kbd> | Drop-down window |

You can change them under **Settings → Actions**. On Linux, they're in the settings file, and the drop-down window isn't available. Most other shortcuts work as they do in Windows Terminal. <kbd>Alt</kbd>+<kbd>Enter</kbd> no longer toggles full screen, so use <kbd>F11</kbd>.

## Settings

<img src=".github/assets/settings.png" alt="The Claude integration page in Claudy's settings" width="100%">

The same options in `settings.json`:

| Setting | Values | Default |
|:--|:--|:--|
| `showStatusBar` | `true`, `false` | `true` |
| `showClaudeSidebar` | `true`, `false` | `false` |
| `claudeNotifications` | `"none"`, `"taskbar"`, `"toast"` | `"taskbar"` |
| `claudeRequestTitles` | `true`, `false` | `true` |
| `showBuddy` | `true`, `false` | `true` |
| `rememberClosedTabs` | `true`, `false` | `true` |

Everything else follows the [Windows Terminal documentation](https://learn.microsoft.com/windows/terminal/).

## Claudy for Linux

<img src=".github/assets/linux.png" alt="Claudy on Linux with a sample project: four tabs, one with a finished, one with a working and one with a waiting Claude Code session, and the sidebar next to them" width="100%">

Windows Terminal can't run on Linux, so this is an app of its own, written in Python with GTK 3 and VTE. It has everything under [See every session at a glance](#see-every-session-at-a-glance) and [Built for working with Claude](#built-for-working-with-claude), plus split panes, a command palette, search, dark and light colors, and its own settings dialog.

It doesn't have saved tab groups, the Cmder prompt and aliases, the drop-down window, profiles, or the many other settings of Windows Terminal. Alerts are desktop notifications by default. The [Linux guide](linux/README.md) covers its command line, settings, tests and packages.

## Build from source

This is about the Windows version. For the other one, see the [Linux guide](linux/README.md#build-the-packages).

You need Git and Visual Studio 2022 or its Build Tools (17.14), with the components in [`.vsconfig`](.vsconfig) and the Windows 11 SDK 10.0.26100.

```powershell
git clone https://github.com/raigon-pawa/claudy.git
cd claudy
powershell -ExecutionPolicy Bypass -File tools\Build-Claudy.ps1
```

The finished app is `bin\Claudy\Claudy.exe`. To check that it starts, run `tools\Test-ClaudyLaunch.ps1` the same way. To make the installer, run `tools\Build-ClaudyInstaller.ps1` with PowerShell 7. It downloads [Inno Setup](https://jrsoftware.org/isinfo.php) into the `packages` folder.

<details>
<summary><b>Where Claudy's code lives</b></summary>

<br>

| Path | Contents |
|:--|:--|
| `src/cascadia/TerminalApp/Claude*` | Status bar, sidebar, alerts, session detection and Claude actions |
| `src/terminal/parser/ProgramStatus.cpp`, `src/terminal/adapter/ProgramStatus*` | The status protocol (OSC 7501) |
| `src/cascadia/TerminalSettingsModel/ClaudeCodeGenerator.cpp` | Finds Claude Code and creates its profile |
| `src/claudy/shell` | Prompt, aliases and start-up scripts |
| `tools/*Claudy*`, `tools/installer` | Build, packaging, installer, launch test and icons |
| `linux` | Claudy for Linux and its packages |

</details>

## Good to know

- The new Claude texts are in English only.
- In a plain network folder (`\\server\share`), new Claude tabs open in the profile's default folder. This stops terminal output from making Claudy contact a server.
- Found a bug? [Open an issue](https://github.com/raigon-pawa/claudy/issues). Please don't report Claudy's bugs to the Windows Terminal team.

## Credits and license

Claudy is built on [Windows Terminal](https://github.com/microsoft/terminal) by Microsoft and its contributors, whose full history is kept in this repository. The status protocol code is adapted from Microsoft's [Intelligent Terminal](https://github.com/microsoft/intelligent-terminal). The shell features are inspired by [Cmder](https://github.com/cmderdev/cmder).

The code is available under the [MIT License](LICENSE). The Microsoft components bundled with the download keep their own terms. The AppImages come with Python, GTK, VTE and other libraries under their own licenses, which are in their `usr/share/doc` folder. Third-party notices are in [NOTICE.md](NOTICE.md), and the terms for icons and images are in [res/README.md](res/README.md).

Claudy is an independent, unofficial project. It is not affiliated with, endorsed by or supported by Microsoft or Anthropic. Windows is a trademark of Microsoft. Claude is a trademark of Anthropic.
