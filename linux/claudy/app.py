# Licensed under the MIT license.
"""The application. There's one process for all windows."""

import json
import os
import sys
import time
from concurrent.futures import ThreadPoolExecutor

import gi

gi.require_version("Gdk", "3.0")
gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gio, GLib, Gtk  # noqa: E402

from . import APP_ID, __version__, config, processes, sessions, style  # noqa: E402
from .status import describe  # noqa: E402
from .preferences import Preferences  # noqa: E402
from .window import ACTIONS, Window  # noqa: E402

HELP = "Runs COMMAND in a new window, or your shell if there's none. Everything after -- belongs to COMMAND."


class App(Gtk.Application):
    def __init__(self):
        super().__init__(application_id=APP_ID, flags=Gio.ApplicationFlags.HANDLES_COMMAND_LINE)
        self.settings = config.Config()
        self.colors = config.DARK
        self._provider = Gtk.CssProvider()
        self._shortcuts = {}
        self._executor = ThreadPoolExecutor(max_workers=2)
        self._looking = False
        self._alerts = {}
        self._preferences = None

        none = GLib.OptionArg.NONE
        for name, short, kind, text, value in (
            ("directory", "d", GLib.OptionArg.STRING, "Start in FOLDER", "FOLDER"),
            ("claude", "c", none, "Start Claude Code; COMMAND is what you'd write after \"claude\"", None),
            ("tab", "t", none, "Open a tab in the last window instead of a new window", None),
            ("version", "v", none, "Show the version", None),
        ):
            self.add_main_option(name, ord(short), GLib.OptionFlags.NONE, kind, text, value)
        self.add_main_option(GLib.OPTION_REMAINING, 0, GLib.OptionFlags.NONE, GLib.OptionArg.STRING_ARRAY, "", "[COMMAND\u2026]")
        self.set_option_context_summary(HELP)

    # Startup

    def do_handle_local_options(self, options):
        if options.contains("version"):
            print("Claudy " + __version__)
            return 0
        return -1

    def do_startup(self):
        Gtk.Application.do_startup(self)
        Gtk.Window.set_default_icon_name(APP_ID)
        Gtk.StyleContext.add_provider_for_screen(
            Gdk.Screen.get_default(), self._provider, Gtk.STYLE_PROVIDER_PRIORITY_APPLICATION + 1
        )
        self._system_dark = Gtk.Settings.get_default().get_property("gtk-application-prefer-dark-theme")
        self._apply_settings()

        go_to = Gio.SimpleAction.new("go-to", GLib.VariantType.new("i"))
        go_to.connect("activate", lambda _, value: self._go_to(value.get_int32()))
        self.add_action(go_to)
        for name, function in (("new-window", self.new_window), ("new-claude", lambda: self._open("", [], True, False))):
            action = Gio.SimpleAction.new(name, None)
            action.connect("activate", lambda *_, f=function: f())
            self.add_action(action)

        try:
            os.makedirs(config.CONFIG_FOLDER, exist_ok=True)
            self._monitor = Gio.File.new_for_path(config.SETTINGS_FILE).monitor_file(Gio.FileMonitorFlags.WATCH_MOVES, None)
            self._monitor.connect("changed", self._file_changed)
        except (OSError, GLib.Error):
            pass
        GLib.timeout_add_seconds(2, self._tick)

    def do_command_line(self, command_line):
        options = command_line.get_options_dict()

        def option(name, kind):
            value = options.lookup_value(name, GLib.VariantType.new(kind))
            return value.unpack() if value else None

        current = command_line.get_cwd() or os.path.expanduser("~")
        directory = os.path.normpath(os.path.join(current, os.path.expanduser(option("directory", "s") or ".")))
        if not os.path.isdir(directory):
            command_line.printerr("claudy: There's no folder %s\n" % directory)
            return 1
        arguments = option(GLib.OPTION_REMAINING, "as") or []
        self._open(directory, arguments, bool(option("claude", "b")), bool(option("tab", "b")))
        return 0

    def do_activate(self):
        self.new_window()

    def _open(self, directory, arguments, is_claude, in_tab):
        window = next((w for w in self.get_windows() if isinstance(w, Window)), None) if in_tab else None
        window = window or Window(self)
        directory = directory or os.path.expanduser("~")
        if is_claude or (not arguments and not in_tab and self.settings["startWithClaude"]):
            window.new_claude_tab(arguments, directory)
        else:
            window.new_tab(arguments or None, directory)
        window.present()
        self.look_for_claude()

    def new_window(self, directory=""):
        self._open(directory, [], False, False)

    def windows(self):
        return [window for window in self.get_windows() if isinstance(window, Window) and window.tab]

    # Settings

    def _apply_settings(self):
        dark = self.settings["theme"] == "dark"
        gtk = Gtk.Settings.get_default()
        if self.settings["theme"] == "system":
            theme = (gtk.get_property("gtk-theme-name") or "").lower()
            dark = self._system_dark or theme.endswith("dark") or self._portal_prefers_dark()
        gtk.set_property("gtk-application-prefer-dark-theme", dark)
        self.colors = config.DARK if dark else config.LIGHT
        self._provider.load_from_data(style.build(self.colors))

        self._shortcuts = {}
        for name, _, defaults in ACTIONS:
            for text in self.settings.shortcuts.get(name, defaults):
                key, modifiers = Gtk.accelerator_parse(text)
                if key:
                    self._shortcuts[(Gdk.keyval_to_lower(key), int(modifiers))] = name

    @staticmethod
    def _portal_prefers_dark():
        try:
            bus = Gio.bus_get_sync(Gio.BusType.SESSION, None)
            value = bus.call_sync(
                "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings",
                "Read", GLib.Variant("(ss)", ("org.freedesktop.appearance", "color-scheme")), None,
                Gio.DBusCallFlags.NO_AUTO_START, 500, None,
            )  # fmt: skip
            return value.unpack()[0] == 1
        except GLib.Error:
            return False

    def settings_changed(self):
        self._apply_settings()
        for window in self.windows():
            window.apply_settings()

    def _file_changed(self, *_):
        before = (dict(self.settings._file), self.settings.error)
        self.settings.load()
        if before != (self.settings._file, self.settings.error):
            self.settings_changed()

    def create_settings_file(self):
        """Gives the user something to edit."""
        if not os.path.exists(config.SETTINGS_FILE):
            values = {name: default for name, (default, _) in config.SETTINGS.items()}
            values["shortcuts"] = {name: keys for name, _, keys in ACTIONS if not name[3:].isdigit()}
            os.makedirs(config.CONFIG_FOLDER, exist_ok=True)
            with open(config.SETTINGS_FILE, "w", encoding="utf-8") as file:
                json.dump(values, file, indent=4)
                file.write("\n")

    def show_settings(self, window):
        if self._preferences:
            self._preferences.present()
            return
        self._preferences = Preferences(window, self.settings, self.settings_changed)
        self._preferences.connect("destroy", lambda *_: setattr(self, "_preferences", None))

    def show_about(self):
        dialog = Gtk.AboutDialog(
            transient_for=self.get_active_window(),
            modal=True,
            program_name="Claudy",
            version=__version__,
            logo_icon_name=APP_ID,
            comments="A terminal built around Claude Code.\nNot affiliated with Anthropic.",
            website="https://github.com/raigon-pawa/claudy",
            license_type=Gtk.License.MIT_X11,
        )
        dialog.connect("response", lambda d, _: d.destroy())
        dialog.present()

    def shortcut_for(self, event):
        modifiers = int(event.state & Gtk.accelerator_get_default_mod_mask())
        keys = [event.keyval]
        keymap = Gdk.Keymap.get_for_display(Gdk.Display.get_default())
        # On a Cyrillic keyboard, for instance, look for the Latin letter on the same key.
        found, _, keyvals = keymap.get_entries_for_keycode(event.hardware_keycode)
        if found and event.keyval > 0x7F and not 0xFE00 <= event.keyval <= 0xFFFF:
            keys += [key for key in keyvals if 0x20 < key < 0x7F]
        for key in keys:
            key = Gdk.KEY_Tab if key == Gdk.KEY_ISO_Left_Tab else Gdk.keyval_to_lower(key)
            for candidate in (modifiers, modifiers & ~int(Gdk.ModifierType.SHIFT_MASK)):
                name = self._shortcuts.get((key, candidate))
                # Some symbols need shift on some keyboards. Letters don't.
                if name and (candidate == modifiers or (key < 0x7F and not chr(key).isalnum() and key != 0x20)):
                    return name
        return None

    def shortcut_text(self, name):
        for (key, modifiers), action in self._shortcuts.items():
            if action == name:
                names = [
                    text
                    for flag, text in (
                        (Gdk.ModifierType.CONTROL_MASK, "Ctrl"),
                        (Gdk.ModifierType.MOD1_MASK, "Alt"),
                        (Gdk.ModifierType.SHIFT_MASK, "Shift"),
                        (Gdk.ModifierType.SUPER_MASK, "Super"),
                    )
                    if modifiers & flag
                ]
                return "+".join(names + [Gtk.accelerator_get_label(key, Gdk.ModifierType(0))])
        return ""

    # Looking for Claude

    def in_background(self, callback, function, *arguments):
        def work():
            try:
                result = function(*arguments)
            except Exception as error:  # The result may contain anything, so don't print more than the type.
                print("claudy: %s failed: %s" % (function.__name__, type(error).__name__), file=sys.stderr)
                return
            GLib.idle_add(lambda: callback(result) and False)

        self._executor.submit(work)

    def _tick(self):
        windows = self.windows()
        # Nobody sees the icons of a window that isn't active. But a missing title can't wait, and neither
        # can a Claude that's gone without saying so.
        if any(w.is_active() for w in windows) or any(t.has_claude() for w in windows for t in w.terminals()):
            self.look_for_claude()
        return True

    def look_for_claude(self):
        if self._looking:
            return
        terminals = [terminal for window in self.windows() for terminal in window.terminals()]
        if not terminals:
            return
        self._looking = True
        requests = [(terminal.pid, terminal.is_untitled()) for terminal in terminals]

        def look():
            try:
                infos = processes.find([pid for pid, _ in requests])
                result = []
                for (pid, untitled), info in zip(requests, infos):
                    title = sessions.load_title(info.directory, info.session_id) if untitled and info.session_id else ""
                    foreground = processes.foreground_of(pid)
                    directory = processes.directory_of(foreground) or processes.directory_of(pid)
                    result.append((info, foreground, directory, title))
                return result
            finally:
                self._looking = False

        def show(result):
            for window in self.windows():
                changed = False
                for terminal in window.terminals():
                    if terminal in terminals:
                        found = result[terminals.index(terminal)]
                        # It may have been restarted in the meantime.
                        if requests[terminals.index(terminal)][0] == terminal.pid:
                            changed |= terminal.update_process(*found)
                            if self.settings["claudeRequestTitles"]:
                                terminal.request_title()
                if changed:
                    window.queue_update()
                elif window.is_active():
                    window.update_directory()

        self.in_background(show, look)

    # Alerts

    def alert(self, window, terminal):
        """Tells the user about something that happened in a terminal that they aren't looking at."""
        kind = self.settings["claudeNotifications"]
        if kind == "none":
            return
        if kind == "urgent" or not self.get_dbus_connection():
            window.set_urgency_hint(True)
            return
        # There's at most one notification per terminal every three seconds. The last one counts.
        last, timer = self._alerts.get(terminal.id, (0, 0))
        if timer:
            return
        wait = last + 3 - time.monotonic()
        if wait > 0:
            timer = GLib.timeout_add(int(wait * 1000) + 10, self._alert_later, window, terminal, terminal.status.state)
            self._alerts[terminal.id] = (last, timer)
            return
        self._alerts[terminal.id] = (time.monotonic(), 0)
        notification = Gio.Notification.new(sessions.to_label(terminal.title, 100) or "Claude Code")
        notification.set_body(describe(terminal.status))
        notification.set_default_action_and_target("app.go-to", GLib.Variant("i", terminal.id))
        self.send_notification("claude-%d" % terminal.id, notification)

    def _alert_later(self, window, terminal, state):
        last, _ = self._alerts[terminal.id]
        self._alerts[terminal.id] = (last, 0)
        # In the meantime Claude may have moved on, and the terminal may be gone or the user is looking at it.
        if window in self.windows() and terminal in window.terminals() and terminal.status.state == state:
            window._attention(terminal)
        return False

    def withdraw_alert(self, terminal):
        if terminal.id in self._alerts:
            self.withdraw_notification("claude-%d" % terminal.id)

    def _go_to(self, terminal_id):
        for window in self.windows():
            for terminal in window.terminals():
                if terminal.id == terminal_id:
                    window.go_to_terminal(terminal)
                    return


def main():
    GLib.set_prgname(APP_ID)  # This is how Wayland finds the icon.
    GLib.set_application_name("Claudy")
    if not Gtk.init_check([])[0]:
        if "--help" not in sys.argv and "-h" not in sys.argv and "--version" not in sys.argv and "-v" not in sys.argv:
            print("claudy: There's no display to open a window on.", file=sys.stderr)
            return 1
    GLib.unix_signal_add(GLib.PRIORITY_DEFAULT, 2, lambda: Gio.Application.get_default().quit())
    return App().run(sys.argv)
