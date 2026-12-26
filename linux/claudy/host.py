# Licensed under the MIT license.
"""Starts programs on the user's system. In a Flatpak that's not the same system that Claudy runs in."""

import os
import pwd
import shlex
import shutil
import signal
import subprocess
import threading

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gtk  # noqa: E402

# These are for Claudy itself, or they'd make programs believe that they're in another terminal.
_UNWANTED = (
    "COLUMNS", "LINES", "TERMCAP", "WINDOWID", "WT_SESSION", "WT_PROFILE_ID", "TMUX", "TMUX_PANE", "STY",
    "GNOME_TERMINAL_SCREEN", "GNOME_TERMINAL_SERVICE", "KONSOLE_VERSION", "KONSOLE_DBUS_SESSION", "KITTY_WINDOW_ID",
    "KITTY_PID", "ALACRITTY_WINDOW_ID", "GHOSTTY_RESOURCES_DIR", "WEZTERM_PANE", "ITERM_SESSION_ID", "LC_TERMINAL",
    "VSCODE_INJECTION", "VSCODE_GIT_IPC_HANDLE", "GIO_LAUNCHED_DESKTOP_FILE", "GIO_LAUNCHED_DESKTOP_FILE_PID",
    "DESKTOP_STARTUP_ID", "XDG_ACTIVATION_TOKEN", "CLAUDECODE", "CLAUDE_CODE_ENTRYPOINT", "CLAUDE_CODE_SSE_PORT",
)  # fmt: skip

# Opening a terminal makes it the controlling one, if the process has none yet. "exec" keeps the process ID.
_LAUNCHER = 'exec <>"$0" >&0 2>&1 && exec "$@"'

# The same for a program outside of the sandbox. There it already has a terminal, but nobody knows its process ID.
_HOST_LAUNCHER = (
    'echo $$ >"$XDG_RUNTIME_DIR/$0"; unset %s; [ -d "$HOME/.local/bin" ] && case ":$PATH:" in *":$HOME/.local/bin:"*) ;; '
    '*) PATH="$HOME/.local/bin:$PATH" ;; esac; exec "$@"'
) % " ".join(_UNWANTED)

IN_FLATPAK = os.path.exists("/.flatpak-info")

_CLAUDE_LOCATIONS = ("~/.local/bin/claude", "~/.claude/local/claude", "/usr/local/bin/claude", "/opt/homebrew/bin/claude")


class _HostShell:
    """A shell outside of the Flatpak's sandbox that answers questions about the system."""

    _END = b"\0\1end\n"

    def __init__(self):
        self._lock = threading.Lock()
        self._process = None

    def ask(self, command):
        """Returns what the command prints. It must not contain any untrusted text."""
        with self._lock:
            for _ in range(2):
                try:
                    if not self._process or self._process.poll() is not None:
                        self._process = subprocess.Popen(
                            ["flatpak-spawn", "--host", "--watch-bus", "sh"],
                            stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL,
                        )
                    self._process.stdin.write(command.encode() + b"\nprintf '\\000\\001end\\n'\n")
                    self._process.stdin.flush()
                    result = b""
                    while not result.endswith(self._END):
                        data = self._process.stdout.read1(65536)
                        if not data:
                            raise OSError("the shell is gone")
                        result += data
                    return result[: -len(self._END)]
                except OSError:
                    self._process = None
            return b""


_shell = _HostShell()
_pid_files = {}


def read_file(path, limit):
    """Reads a file in /proc. Returns nothing if there's no such file."""
    if IN_FLATPAK:
        return _shell.ask("cat %s 2>/dev/null" % path)[:limit]
    try:
        with open(path, "rb") as file:
            return file.read(limit)
    except OSError:
        return b""


def read_link(path):
    if IN_FLATPAK:
        return os.fsdecode(_shell.ask("readlink %s 2>/dev/null" % path).rstrip(b"\n"))
    try:
        return os.readlink(path)
    except OSError:
        return ""


def read_stats():
    """Returns the content of the stat file of each process."""
    if IN_FLATPAK:
        return _shell.ask("cat /proc/[0-9]*/stat 2>/dev/null").split(b"\n")
    return [read_file("/proc/%s/stat" % name, 4096) for name in os.listdir("/proc") if name.isdigit()]


def split_command(text):
    try:
        arguments = shlex.split(text)
    except ValueError:
        arguments = text.split()
    return [os.path.expanduser(arguments[0])] + arguments[1:] if arguments else [login_shell()]


def login_shell():
    if IN_FLATPAK:
        shell = os.fsdecode(_shell.ask('getent passwd "$(id -u)" 2>/dev/null').strip()).rpartition(":")[2]
        return shell if os.path.isabs(shell) else "/bin/sh"
    shell = os.environ.get("SHELL")
    if not shell:
        try:
            shell = pwd.getpwuid(os.getuid()).pw_shell
        except KeyError:
            pass
    return shell if shell and os.path.isabs(shell) and os.access(shell, os.X_OK) else "/bin/sh"


def environment(extra):
    result = _original_environment()
    for name in _UNWANTED:
        result.pop(name, None)
    result.update(extra)
    # This is where Claude Code's installer puts it. Desktops often start apps without this folder.
    local = os.path.expanduser("~/.local/bin")
    path = result.get("PATH") or "/usr/local/bin:/usr/bin:/bin"
    if os.path.isdir(local) and local not in path.split(":"):
        path = local + ":" + path
    result["PATH"] = path
    return result


def _original_environment():
    """The AppImage changes some variables for its own libraries. Other programs must not see those."""
    result = dict(os.environ)
    if "CLAUDY_BUNDLE" in result:
        for name in [n for n in result if n.startswith("CLAUDY_ORIG_")]:
            original = result.pop(name)
            name = name[len("CLAUDY_ORIG_") :]
            if original:
                result[name] = original
            else:
                result.pop(name, None)
        for name in ("CLAUDY_BUNDLE", "APPDIR", "APPIMAGE", "ARGV0", "OWD"):
            result.pop(name, None)
    return result


def claude_command(settings, arguments=()):
    """Returns the arguments to start Claude Code with."""
    custom = settings["claudeCommand"]
    if custom:
        return split_command(custom) + list(arguments)
    if IN_FLATPAK:
        places = " ".join('"%s"' % p.replace("~", "$HOME") for p in _CLAUDE_LOCATIONS)
        command = 'command -v claude || for p in %s; do [ -x "$p" ] && echo "$p" && break; done' % places
        path = os.fsdecode(_shell.ask(command).strip())
        path = path if os.path.isabs(path) else None
    else:
        path = shutil.which("claude", path=environment({})["PATH"])
    if not path and not IN_FLATPAK:
        path = next((p for p in map(os.path.expanduser, _CLAUDE_LOCATIONS) if os.access(p, os.X_OK)), None)
    if path:
        return [path] + list(arguments)
    # Tools like nvm only add it to the PATH of interactive shells. If it isn't there either, the shell says so.
    return [login_shell(), "-i", "-c", " ".join(["claude"] + [shlex.quote(a) for a in arguments])]


def _spawn_on_host(slave, arguments, extra, directory):
    # This folder is shared between the sandbox and the system, although the path before it may be different.
    pid_file = "app/%s/terminal-%d-%d" % (os.environ["FLATPAK_ID"], os.getpid(), len(_pid_files))
    process = subprocess.Popen(
        ["flatpak-spawn", "--host", "--watch-bus", "--directory=" + directory]
        + ["--env=%s=%s" % item for item in extra.items()]
        + ["sh", "-c", _HOST_LAUNCHER, pid_file]
        + list(arguments),
        stdin=slave,
        stdout=slave,
        stderr=slave,
        start_new_session=True,
    )
    process.returncode = 0
    _pid_files[process.pid] = os.path.join(os.environ["XDG_RUNTIME_DIR"], pid_file)
    return process.pid


def spawn(slave, arguments, extra, directory):
    if IN_FLATPAK:
        return _spawn_on_host(slave, arguments, extra, directory)
    process = subprocess.Popen(
        ["/bin/sh", "-c", _LAUNCHER, os.ttyname(slave)] + list(arguments),
        stdin=subprocess.DEVNULL,
        stdout=subprocess.DEVNULL,
        stderr=slave,
        cwd=directory if os.path.isdir(directory) else "/",
        env=environment(extra),
        start_new_session=True,
    )
    # GLib waits for it, so this keeps Python from doing the same.
    process.returncode = 0
    return process.pid


def open_uri(window, uri, timestamp):
    """Opens a link with the user's app for it. Returns False if there's none."""
    try:
        if "CLAUDY_BUNDLE" in os.environ:
            # GTK would start the browser with the libraries of the AppImage.
            subprocess.Popen(["xdg-open", uri], env=environment({}), stdin=subprocess.DEVNULL, start_new_session=True)
        else:
            Gtk.show_uri_on_window(window, uri, timestamp)
    except (GLib.Error, OSError):
        return False
    return True


def real_pid(pid):
    """Returns the ID that the process has outside of the sandbox, or 0 if it isn't known yet."""
    if not IN_FLATPAK:
        return pid
    value = _pid_files.get(pid, 0)
    if isinstance(value, str):
        try:
            with open(value, encoding="ascii") as file:
                number = int(file.read())
            os.unlink(value)
        except (OSError, ValueError):
            return 0
        value = _pid_files[pid] = number
    return value


def hang_up(pid):
    try:
        os.killpg(pid, signal.SIGHUP)
    except OSError:
        pass
