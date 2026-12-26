# Licensed under the MIT license.
"""The settings dialog. Every change is applied and saved right away."""

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gtk, Pango  # noqa: E402

from .config import SETTINGS  # noqa: E402


class Preferences(Gtk.Dialog):
    def __init__(self, parent, settings, changed):
        super().__init__(title="Claudy settings", transient_for=parent, use_header_bar=False)
        self._settings = settings
        self._changed = changed
        self.set_default_size(520, -1)
        self.add_button("Close", Gtk.ResponseType.CLOSE)
        self.connect("response", lambda *_: self.destroy())

        notebook = Gtk.Notebook(margin=12)
        self.get_content_area().pack_start(notebook, True, True, 0)
        self._page(
            notebook,
            "Claude",
            [
                self._choice(
                    "When Claude needs you or is done", "claudeNotifications",
                    {"desktop": "Show a notification", "urgent": "Highlight the window", "none": "Do nothing"},
                    "This is about tabs that you aren't looking at.",
                ),
                self._switch(
                    "Ask Claude for missing titles", "claudeRequestTitles",
                    "Uses /rename for sessions that have none after the first turn.",
                ),
                self._switch("Show the status bar", "showStatusBar"),
                self._switch("Show a goose in the status bar", "showBuddy", "It walks while Claude works and honks when Claude needs you."),
                self._switch("Show the sidebar", "showClaudeSidebar"),
                self._switch("Start Claude in new windows", "startWithClaude"),
                self._text("Claude command", "claudeCommand", "Find it automatically"),
            ],
        )  # fmt: skip
        self._page(
            notebook,
            "Terminal",
            [
                self._choice("Colors", "theme", {"dark": "Dark", "light": "Light", "system": "Same as the desktop"}),
                self._font(),
                self._choice("Cursor", "cursorShape", {"bar": "Bar", "block": "Block", "underline": "Underline"}),
                self._switch("Blinking cursor", "cursorBlink"),
                self._number("Lines to remember", "scrollback", 1000),
                self._switch("Copy selected text right away", "copyOnSelect"),
                self._switch("Sound", "bell", "When a program rings the bell."),
                self._text("Shell", "shell", "Your login shell"),
            ],
        )
        self.show_all()

    def _set(self, name, value):
        self._settings.set(name, value)
        self._changed()

    @staticmethod
    def _page(notebook, title, rows):
        grid = Gtk.Grid(column_spacing=24, row_spacing=10, margin=16)
        line = 0
        for text, widget, hint in rows:
            label = Gtk.Label(label=text, xalign=0, hexpand=True, mnemonic_widget=widget)
            widget.set_halign(Gtk.Align.FILL if isinstance(widget, (Gtk.Entry, Gtk.ComboBox)) else Gtk.Align.END)
            widget.get_accessible().set_name(text)
            grid.attach(label, 0, line, 1, 1)
            grid.attach(widget, 1, line, 1, 1)
            line += 1
            if hint:
                description = Gtk.Label(label=hint, xalign=0, wrap=True, margin_top=0, max_width_chars=60)
                description.get_style_context().add_class("dim-label")
                grid.attach(description, 0, line, 2, 1)
                line += 1
        notebook.append_page(grid, Gtk.Label(label=title))

    def _switch(self, text, name, hint=""):
        widget = Gtk.Switch(active=self._settings[name], valign=Gtk.Align.CENTER)
        widget.connect("notify::active", lambda w, _: self._set(name, w.get_active()))
        return text, widget, hint

    def _choice(self, text, name, values, hint=""):
        widget = Gtk.ComboBoxText()
        for value in values:
            widget.append(value, values[value])
        widget.set_active_id(self._settings[name])
        widget.connect("changed", lambda w: self._set(name, w.get_active_id()))
        return text, widget, hint

    def _number(self, text, name, step):
        low, high = SETTINGS[name][1]
        widget = Gtk.SpinButton.new_with_range(low, high, step)
        widget.set_value(self._settings[name])
        widget.connect("value-changed", lambda w: self._set(name, w.get_value_as_int()))
        return text, widget, ""

    def _text(self, text, name, placeholder):
        widget = Gtk.Entry(text=self._settings[name], placeholder_text=placeholder)
        widget.connect("activate", lambda w: self._set(name, w.get_text().strip()))

        def left(entry, _):
            if entry.get_text().strip() != self._settings[name]:
                self._set(name, entry.get_text().strip())
            return False

        widget.connect("focus-out-event", left)
        return text, widget, ""

    def _font(self):
        widget = Gtk.FontButton(use_font=False, show_style=False)
        widget.set_filter_func(lambda family, _: family.is_monospace())
        widget.set_font("%s %g" % (self._settings["font"] or "Monospace", self._settings["fontSize"]))

        def chosen(button):
            font = Pango.FontDescription.from_string(button.get_font())
            self._settings.set("font", font.get_family() or "")
            self._set("fontSize", min(48, max(6, font.get_size() / Pango.SCALE)))

        widget.connect("font-set", chosen)
        return "Font", widget, ""
