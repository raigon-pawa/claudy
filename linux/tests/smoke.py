# Licensed under the MIT license.
"""Opens the installed Claudy, and checks that a shell and a stand-in for Claude Code work in it.

Usage: python3 smoke.py <folder that contains the claudy package> [screenshot.png]. This needs a display.
"""

import os
import sys
import tempfile
import time

sys.path.insert(0, sys.argv[1])
# In a Flatpak, this has to be the same folder inside and outside of the sandbox.
home = os.environ.get("SMOKE_HOME") or tempfile.mkdtemp()
os.environ.update(HOME=home, XDG_CONFIG_HOME=home + "/.config", SHELL="/bin/sh")
os.environ.pop("CLAUDE_CONFIG_DIR", None)
os.makedirs(home + "/project/.git")
with open(home + "/project/.git/HEAD", "w") as file:
    file.write("ref: refs/heads/smoke\n")

from claudy import __version__, config, host  # noqa: E402
from claudy.app import App  # noqa: E402
from gi.repository import GLib, Gtk, Vte  # noqa: E402

CLAUDE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "claude")
host.claude_command = lambda settings, arguments=(): [CLAUDE] + list(arguments)
failures = []


def text(terminal):
    if hasattr(terminal.vte, "get_text_format"):
        return terminal.vte.get_text_format(Vte.Format.TEXT) or ""
    return terminal.vte.get_text(None, None)[0]


def type_text(terminal, line):
    terminal.vte.feed_child((line + "\r").encode())


def steps(app):
    """Each step is a name and a function that has to return True at some point."""
    window = app.windows()[0]
    shell = window.terminal
    yield "the shell starts", lambda: shell.pid and text(shell).strip()
    type_text(shell, "echo $((40+2))-$TERM_PROGRAM; tty")
    yield "the shell answers", lambda: "42-Claudy" in text(shell) and "/dev/pts/" in text(shell)
    yield "the folder and the branch show up", lambda: window.status_bar.branch.get_text() == "smoke"
    window.run("newClaudeTab")
    claude = window.terminal
    window.run("toggleClaudeSidebar")
    yield "Claude starts", lambda: "Stand-in" in text(claude) and claude.status.state == "idle"
    yield "its process is found", lambda: claude.process.running and claude.title == "Fix the flaky login test"
    type_text(claude, "blocked approve Bash: npm test")
    yield "the status shows up", lambda: window.status_bar.goose.mood == "blocked" and claude.status.message
    window.run("splitRight")
    yield "the pane is split", lambda: len(window.tab.terminals()) == 2 and window.terminal.pid
    yield "the sidebar lists the session", lambda: len(window.sidebar.tabs.get_children()) == 1
    if len(sys.argv) > 2:
        os.system("import -window root '%s'" % sys.argv[2])
    type_text(claude, "bye")
    yield "the pane closes", lambda: len(window.tab.terminals()) == 1
    window.app.show_settings(window)
    yield "the settings open", lambda: app._preferences and app._preferences.get_mapped()


def main():
    app = App()
    state = {}

    def advance():
        try:
            state["name"], state["check"] = next(state["steps"])
            state["deadline"] = time.monotonic() + float(os.environ.get("STEP_TIMEOUT", 15))
        except StopIteration:
            app.quit()
            return False
        return True

    def poll():
        if "steps" not in state:
            if not app.windows():
                return True
            state["steps"] = steps(app)
            return advance()
        passed = state["check"]()
        if not passed and time.monotonic() < state["deadline"]:
            return True
        if not passed:
            failures.append(state["name"])
            print("FAILED: " + state["name"])
        return advance()

    def guarded():
        try:
            return poll()
        except Exception as error:
            failures.append(repr(error))
            app.quit()
            raise

    GLib.timeout_add(100, guarded)
    app.run(["claudy", "-d", home + "/project"])
    version = "Python %s, GTK %d.%d.%d, VTE %d.%d" % (
        sys.version.split()[0], Gtk.get_major_version(), Gtk.get_minor_version(), Gtk.get_micro_version(),
        Vte.get_major_version(), Vte.get_minor_version(),
    )  # fmt: skip
    assert "steps" in state and config.CONFIG_FOLDER.startswith(home)
    print("Claudy %s with %s: %s" % (__version__, version, "FAILED" if failures else "OK"))
    return bool(failures)


sys.exit(main())
