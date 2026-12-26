# Licensed under the MIT license.
"""The parts of the window around the terminals."""

import os
import time

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, GLib, GObject, Gtk, Pango  # noqa: E402

from .drawing import Goose, Icon  # noqa: E402
from .sessions import to_label  # noqa: E402
from .status import BLOCKED, WORKING, describe, plain_text  # noqa: E402


def add_class(widget, *names):
    for name in names:
        widget.get_style_context().add_class(name)
    return widget


def set_class(widget, name, enabled):
    context = widget.get_style_context()
    if enabled:
        context.add_class(name)
    else:
        context.remove_class(name)


def button(child, tooltip, callback, *classes):
    result = Gtk.Button()
    if isinstance(child, str):
        child = Gtk.Label(label=child)
    result.add(child)
    result.set_tooltip_text(tooltip)
    result.get_accessible().set_name(tooltip)
    result.set_focus_on_click(False)
    result.connect("clicked", lambda *_: callback())
    return add_class(result, "claudy-button", *classes)


def label(text="", *classes, ellipsize=Pango.EllipsizeMode.END, **properties):
    result = Gtk.Label(label=text, xalign=0, ellipsize=ellipsize, **properties)
    return add_class(result, *classes)


def clear(container):
    for child in container.get_children():
        child.destroy()


class TabLabel(Gtk.EventBox):
    """A tab in the title bar."""

    def __init__(self, strip, tab):
        super().__init__()
        self.tab = tab
        self._strip = strip
        self.set_visible_window(True)
        self.set_size_request(120, 33)
        self.set_margin_start(4)
        self.set_margin_top(5)
        self.icon = Icon("shell")
        self.badge = Icon("none", no_show_all=True)
        self.text = label(hexpand=True)
        self.text.set_max_width_chars(20)
        self.text.set_width_chars(10)
        # An event box ignores the padding of its style.
        box = Gtk.Box(spacing=7, margin_start=10, margin_end=5)
        box.pack_start(self.icon, False, False, 0)
        box.pack_start(self.badge, False, False, 0)
        box.pack_start(self.text, True, True, 0)
        box.pack_end(
            add_class(button(Icon("close", 14), "Close tab", lambda: strip.emit("close", tab)), "close"),
            False, False, 0,
        )  # fmt: skip
        self.add(box)
        add_class(self, "claudy-tab")
        self.get_accessible().set_role(37)  # ATK_ROLE_PAGE_TAB
        self.add_events(
            Gdk.EventMask.BUTTON_PRESS_MASK
            | Gdk.EventMask.BUTTON_RELEASE_MASK
            | Gdk.EventMask.BUTTON1_MOTION_MASK
            | Gdk.EventMask.ENTER_NOTIFY_MASK
            | Gdk.EventMask.LEAVE_NOTIFY_MASK
        )
        self.connect("button-press-event", self._press)
        self.connect("motion-notify-event", self._motion)
        self.connect("enter-notify-event", self._hover, True)
        self.connect("leave-notify-event", self._hover, False)

    def _hover(self, _, event, inside):
        if inside or event.detail != Gdk.NotifyType.INFERIOR:
            if inside:
                self.set_state_flags(Gtk.StateFlags.PRELIGHT, False)
            else:
                self.unset_state_flags(Gtk.StateFlags.PRELIGHT)
        return False

    def _press(self, _, event):
        if event.type == Gdk.EventType.BUTTON_PRESS:
            if event.button == 1:
                self._strip.emit("select", self.tab)
            elif event.button == 2:
                self._strip.emit("close", self.tab)
        return True  # Otherwise this would move the window.

    def _motion(self, _, event):
        """Moves the tab when it's dragged past the middle of another one."""
        found, x, _ = True, *self.translate_coordinates(self._strip.box, int(event.x), 0)[-2:]
        if found:
            for index, other in enumerate(self._strip.box.get_children()):
                area = other.get_allocation()
                if other is not self and area.x + area.width * 0.25 < x < area.x + area.width * 0.75:
                    self._strip.emit("move", self.tab, index)
                    break
        return True

    def update(self, title, icon, status, active):
        title = to_label(title, 200) or "Terminal"
        self.text.set_text(title)
        self.icon.set_kind(icon)
        state = status.state if status.state not in (None, "idle") else None
        self.badge.set_kind(state or "none")
        self.badge.set_visible(bool(state))
        text = describe(status)
        self.set_tooltip_text("%s\n%s" % (title, text) if text else title)
        self.get_accessible().set_name("%s, %s" % (title, text) if text else title)
        set_class(self, "active", active)
        set_class(self, "waiting", state == BLOCKED)


class TabStrip(Gtk.ScrolledWindow):
    __gsignals__ = {
        "select": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT,)),
        "close": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT,)),
        "move": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT, int)),
    }

    def __init__(self):
        super().__init__()
        self.set_policy(Gtk.PolicyType.EXTERNAL, Gtk.PolicyType.NEVER)
        self.set_propagate_natural_width(True)
        self.box = Gtk.Box()
        viewport = Gtk.Viewport(shadow_type=Gtk.ShadowType.NONE)
        viewport.add(self.box)
        self.add(viewport)
        self.connect("scroll-event", self._wheel)

    def _wheel(self, _, event):
        smooth, dx, dy = event.get_scroll_deltas()
        if not smooth:
            _, direction = event.get_scroll_direction()
            dy = {Gdk.ScrollDirection.UP: -1, Gdk.ScrollDirection.DOWN: 1}.get(direction, 0)
        adjustment = self.get_hadjustment()
        adjustment.set_value(adjustment.get_value() + (dx + dy) * 60)
        return True

    def show_tab(self, widget):
        def scroll():
            area = widget.get_allocation()
            self.get_hadjustment().clamp_page(area.x, area.x + area.width)
            return False

        GLib.idle_add(scroll)


class StatusBar(Gtk.Box):
    __gsignals__ = {"next": (GObject.SignalFlags.RUN_FIRST, None, (str,))}

    def __init__(self):
        super().__init__(spacing=6)
        add_class(self, "claudy-status")
        self.directory = label(ellipsize=Pango.EllipsizeMode.START)
        self.branch = label()
        self.branch.set_max_width_chars(30)
        self.branch_icon = Icon("branch")
        self.state_icon = Icon("none")
        self.state = label()
        self.goose = Goose()
        self.working = button(Gtk.Label(), "Go to the next tab in which Claude is working", lambda: self.emit("next", WORKING))
        self.waiting = button(
            Gtk.Label(), "Go to the next tab in which Claude is waiting for you", lambda: self.emit("next", BLOCKED), "waiting"
        )
        self.goose_button = button(self.goose, "", self._goose_clicked)

        for widget in (Icon("folder"), self.directory, self.branch_icon, self.branch):
            self.pack_start(widget, False, True, 0)
        for widget in (self.goose_button, self.waiting, self.working):
            self.pack_end(widget, False, False, 0)
        self.pack_end(self.state, False, True, 0)
        self.pack_end(self.state_icon, False, False, 0)
        self.show_all()
        self.set_no_show_all(True)
        self.set_directory("")
        self.set_branch("")
        self.set_counts(0, 0)

    def set_directory(self, directory):
        home = os.path.expanduser("~")
        text = "~" + directory[len(home) :] if directory == home or directory.startswith(home + "/") else directory
        self.directory.set_text(plain_text(text, 400))
        self.directory.set_tooltip_text("Current folder: " + plain_text(directory, 400))

    def set_branch(self, branch):
        text = plain_text(branch, 100)
        self.branch.set_text(text)
        self.branch.set_tooltip_text("Git branch: " + text)
        self.branch.set_visible(bool(text))
        self.branch_icon.set_visible(bool(text))

    def set_status(self, status):
        text = describe(status)
        self.state.set_text(text)
        self.state.set_tooltip_text(text)
        self.state.set_visible(bool(text))
        self.state_icon.set_kind(status.state or "none")
        self.state_icon.set_visible(bool(text))

    def set_counts(self, working, waiting):
        for widget, count, name in ((self.working, working, "working"), (self.waiting, waiting, "waiting")):
            widget.get_child().set_text("%d %s" % (count, name))
            widget.set_visible(count > 0)

    def set_goose(self, visible, mood):
        self.goose_button.set_visible(visible)
        self.goose.set_mood(mood)
        text = Goose.TEXTS[self.goose.mood]
        self.goose_button.set_tooltip_text(text)
        self.goose_button.get_accessible().set_name(text)

    def _goose_clicked(self):
        if self.goose.mood in (BLOCKED, WORKING):
            self.emit("next", self.goose.mood)
        else:
            self.goose.honk()


class Sidebar(Gtk.Box):
    __gsignals__ = {
        # The arguments for a new Claude Code.
        "claude": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT,)),
        "select": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT,)),
        "close": (GObject.SignalFlags.RUN_FIRST, None, ()),
    }

    def __init__(self):
        super().__init__(orientation=Gtk.Orientation.VERTICAL)
        self.set_size_request(300, -1)
        add_class(self, "claudy-sidebar")
        self._shown_tabs = None
        self._shown_sessions = None

        header = Gtk.Box(margin_start=12, margin_end=6, margin_top=8, margin_bottom=6)
        header.pack_start(label("Claude Code", "title"), True, True, 0)
        header.pack_end(button(Icon("close"), "Close sidebar", lambda: self.emit("close")), False, False, 0)
        self.pack_start(header, False, False, 0)

        buttons = Gtk.Box(spacing=6, homogeneous=True, margin_start=12, margin_end=12)
        self.new_button = button("New", "Start a new Claude Code session in this folder", lambda: self.emit("claude", []), "filled")
        buttons.pack_start(self.new_button, True, True, 0)
        for text, tooltip, arguments in (
            ("Continue", "Continue the latest session in this folder", ["--continue"]),
            ("Resume\u2026", "Choose a session to resume", ["--resume"]),
        ):
            buttons.pack_start(
                button(text, tooltip, lambda a=arguments: self.emit("claude", a), "filled"), True, True, 0
            )
        self.pack_start(buttons, False, False, 0)

        content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        content.pack_start(label("Open sessions", "heading"), False, False, 0)
        self.tabs_hint = label(
            "Tabs with Claude Code in them show up here. Those waiting for you come first.",
            "hint", ellipsize=Pango.EllipsizeMode.NONE, wrap=True, no_show_all=True,
        )  # fmt: skip
        self.tabs = self._list("Open sessions", lambda row: self.emit("select", row.item))
        self.sessions_heading = label("Recent sessions", "heading")
        self.sessions_hint = label(
            "There are no sessions in this folder yet.",
            "hint", ellipsize=Pango.EllipsizeMode.NONE, wrap=True, no_show_all=True,
        )  # fmt: skip
        self.sessions = self._list("Recent sessions", lambda row: self.emit("claude", ["--resume", row.item]))
        for widget in (self.tabs_hint, self.tabs, self.sessions_heading, self.sessions_hint, self.sessions):
            content.pack_start(widget, False, False, 0)
        scroller = Gtk.ScrolledWindow(hscrollbar_policy=Gtk.PolicyType.NEVER)
        viewport = Gtk.Viewport(shadow_type=Gtk.ShadowType.NONE)
        add_class(viewport, "claudy-list")
        viewport.add(content)
        scroller.add(viewport)
        self.pack_start(scroller, True, True, 0)
        self.set_tabs([])

    @staticmethod
    def _list(name, activated):
        result = add_class(Gtk.ListBox(selection_mode=Gtk.SelectionMode.NONE), "claudy-list")
        result.get_accessible().set_name(name)
        result.connect("row-activated", lambda _, row: activated(row))
        return result

    def set_tabs(self, tabs):
        """Shows (tab, title, status, is current) of each tab with a Claude Code in it."""
        items = [
            (tab, to_label(title) or "Claude Code", status.state or "idle", describe(status) or "No status yet", current)
            for tab, title, status, current in sorted(tabs, key=lambda t: t[2].state != BLOCKED)
        ]
        if items == self._shown_tabs:
            return False
        self._shown_tabs = items
        clear(self.tabs)
        for tab, title, state, text, current in items:
            row = Gtk.ListBoxRow()
            row.item = tab
            grid = Gtk.Grid(column_spacing=8)
            grid.attach(Icon(state), 0, 0, 1, 2)
            grid.attach(label(title, hexpand=True), 1, 0, 1, 1)
            grid.attach(label(to_label(text), "claudy-dim"), 1, 1, 1, 1)
            row.add(grid)
            row.set_tooltip_text("%s\n%s" % (title, text))
            set_class(row, "current", current)
            self.tabs.add(row)
        self.tabs.show_all()
        self.tabs_hint.set_visible(not items)
        return True

    def set_sessions(self, directory, sessions):
        if (directory, sessions) == self._shown_sessions:
            return
        self._shown_sessions = (directory, sessions)
        name = to_label(os.path.basename(directory) or directory)
        self.sessions_heading.set_text("Recent sessions in " + name if name else "Recent sessions")
        self.sessions_heading.set_tooltip_text(to_label(directory, 512))
        clear(self.sessions)
        today = time.localtime()[:3]
        for session_id, title, modified in sessions:
            when = time.localtime(modified)
            row = Gtk.ListBoxRow()
            row.item = session_id
            box = Gtk.Box(spacing=8)
            title = title or "Untitled session"
            box.pack_start(label(title), True, True, 0)
            box.pack_end(label(time.strftime("%H:%M" if when[:3] == today else "%x", when), "claudy-dim"), False, False, 0)
            row.add(box)
            row.set_tooltip_text("%s\n%s" % (title, time.strftime("%x %H:%M", when)))
            self.sessions.add(row)
        self.sessions.show_all()
        self.sessions_hint.set_visible(not sessions)


class Palette(Gtk.Box):
    """The command palette. Each item is (text, detail, function)."""

    def __init__(self, done):
        super().__init__(orientation=Gtk.Orientation.VERTICAL, spacing=6)
        add_class(self, "claudy-popup")
        self.set_halign(Gtk.Align.CENTER)
        self.set_valign(Gtk.Align.START)
        self.set_size_request(520, -1)
        self.set_margin_top(12)
        self._done = done
        self.entry = Gtk.Entry(placeholder_text="Type a command, or the name of a tab", margin=8, margin_bottom=0)
        self.entry.connect("changed", lambda *_: self._refilter())
        self.entry.connect("activate", lambda *_: self._run(self.list.get_selected_row()))
        self.entry.connect("key-press-event", self._key)
        self.list = add_class(Gtk.ListBox(), "claudy-list")
        self.list.set_filter_func(self._matches)
        self.list.connect("row-activated", lambda _, row: self._run(row))
        self._scroller = Gtk.ScrolledWindow(
            hscrollbar_policy=Gtk.PolicyType.NEVER, propagate_natural_height=True, max_content_height=360, margin_bottom=8
        )
        self._scroller.add(self.list)
        self.pack_start(self.entry, False, False, 0)
        self.pack_start(self._scroller, True, True, 0)
        self.show_all()
        self.hide()
        self.set_no_show_all(True)

    def open(self, items):
        clear(self.list)
        for text, detail, function in items:
            row = Gtk.ListBoxRow()
            row.words = text.lower()
            row.function = function
            box = Gtk.Box(spacing=12)
            box.pack_start(label(text), True, True, 0)
            box.pack_end(label(detail, "claudy-dim"), False, False, 0)
            row.add(box)
            row.show_all()
            self.list.add(row)
        self.entry.set_text("")
        self.show()
        self._refilter()
        self.entry.grab_focus()

    def close(self):
        if self.get_visible():
            self.hide()
            self._done()

    def _matches(self, row):
        return all(word in row.words for word in self.entry.get_text().lower().split())

    def _visible_rows(self):
        return [row for row in self.list.get_children() if self._matches(row)]

    def _refilter(self):
        self.list.invalidate_filter()
        rows = self._visible_rows()
        self._select(rows[0] if rows else None)

    def _select(self, row):
        self.list.select_row(row)
        if row:
            area = row.get_allocation()
            self._scroller.get_vadjustment().clamp_page(area.y, area.y + area.height)

    def _key(self, _, event):
        if event.keyval == Gdk.KEY_Escape:
            self.close()
            return True
        if event.keyval in (Gdk.KEY_Down, Gdk.KEY_Up):
            rows = self._visible_rows()
            if rows:
                selected = self.list.get_selected_row()
                index = rows.index(selected) if selected in rows else 0
                self._select(rows[(index + (1 if event.keyval == Gdk.KEY_Down else -1)) % len(rows)])
            return True
        return False

    def _run(self, row):
        if row:
            self.close()
            row.function()


class SearchBar(Gtk.Box):
    def __init__(self, search, done):
        super().__init__(spacing=4)
        add_class(self, "claudy-search")
        self.set_halign(Gtk.Align.END)
        self.set_valign(Gtk.Align.START)
        self.set_margin_end(24)
        self._search = search
        self._done = done
        self.entry = Gtk.Entry(placeholder_text="Find", width_chars=24)
        self.entry.connect("changed", lambda *_: search(self.entry.get_text(), True))
        self.entry.connect("key-press-event", self._key)
        self.pack_start(self.entry, True, True, 0)
        self.pack_start(button("\u2191", "Previous match", lambda: search(self.entry.get_text(), True)), False, False, 0)
        self.pack_start(button("\u2193", "Next match", lambda: search(self.entry.get_text(), False)), False, False, 0)
        self.pack_start(button(Icon("close"), "Close", self.close), False, False, 0)
        self.show_all()
        self.hide()
        self.set_no_show_all(True)

    def open(self):
        self.show()
        self.entry.grab_focus()

    def close(self):
        if self.get_visible():
            self.hide()
            self._search("", True)
            self._done()

    def _key(self, _, event):
        if event.keyval == Gdk.KEY_Escape:
            self.close()
        elif event.keyval in (Gdk.KEY_Return, Gdk.KEY_KP_Enter):
            self._search(self.entry.get_text(), not event.state & Gdk.ModifierType.SHIFT_MASK)
        else:
            return False
        return True
