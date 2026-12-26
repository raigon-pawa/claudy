# Licensed under the MIT license.
"""A window with its tabs. Each tab has one or more terminals next to each other."""

import os

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import Gdk, Gio, GLib, Gtk  # noqa: E402

from . import config, git, host, sessions  # noqa: E402
from .status import BLOCKED, DONE, ERROR, IDLE, WORKING, Status, describe  # noqa: E402
from .terminal import Terminal, default_shell  # noqa: E402
from .widgets import Palette, SearchBar, Sidebar, StatusBar, TabLabel, TabStrip, add_class, button, set_class  # noqa: E402
from .drawing import Icon  # noqa: E402

# What matters the most comes first.
IMPORTANCE = (BLOCKED, ERROR, WORKING, DONE, IDLE)

# The name in the settings, what it's called in the palette and the default shortcuts.
ACTIONS = (
    ("newClaudeTab", "New Claude tab", ["<Control><Shift>l"]),
    ("splitClaude", "Split the pane with Claude", ["<Control><Shift>e"]),
    ("nextClaudeTab", "Go to the next Claude tab", ["<Control><Shift>j"]),
    ("continueClaude", "Continue the latest Claude session in this folder", []),
    ("resumeClaude", "Resume a Claude session\u2026", []),
    ("layoutClaudeAndShell", "Layout: Claude + shell", []),
    ("layoutTwoClaudes", "Layout: Two Claudes side by side", []),
    ("toggleClaudeSidebar", "Show or hide the sidebar", ["<Control><Shift>b"]),
    ("toggleStatusBar", "Show or hide the status bar", ["<Control><Shift>s"]),
    ("commandPalette", "Command palette", ["<Control><Shift>p"]),
    ("newTab", "New tab", ["<Control><Shift>t"]),
    ("newWindow", "New window", ["<Control><Shift>n"]),
    ("splitRight", "Split the pane to the right", ["<Alt><Shift>plus", "<Control><Shift>d"]),
    ("splitDown", "Split the pane downwards", ["<Alt><Shift>underscore", "<Alt><Shift>minus"]),
    ("closePane", "Close the pane", ["<Control><Shift>w"]),
    ("nextTab", "Next tab", ["<Control>Tab", "<Control>Page_Down"]),
    ("previousTab", "Previous tab", ["<Control><Shift>Tab", "<Control>Page_Up"]),
    ("focusLeft", "Go to the pane on the left", ["<Alt>Left"]),
    ("focusRight", "Go to the pane on the right", ["<Alt>Right"]),
    ("focusUp", "Go to the pane above", ["<Alt>Up"]),
    ("focusDown", "Go to the pane below", ["<Alt>Down"]),
    ("copy", "Copy", ["<Control><Shift>c", "<Control>Insert"]),
    ("paste", "Paste", ["<Control><Shift>v", "<Shift>Insert"]),
    ("find", "Find", ["<Control><Shift>f"]),
    ("zoomIn", "Larger text", ["<Control>plus", "<Control>equal", "<Control>KP_Add"]),
    ("zoomOut", "Smaller text", ["<Control>minus", "<Control>KP_Subtract"]),
    ("zoomReset", "Normal text size", ["<Control>0", "<Control>KP_0"]),
    ("fullscreen", "Full screen", ["F11"]),
    ("settings", "Settings", ["<Control>comma"]),
    ("openSettingsFile", "Open the settings file", []),
) + tuple(("tab%d" % n, "Go to tab %d" % n, ["<Control><Alt>%d" % n]) for n in range(1, 10))


def _most_important(states):
    return min((s for s in states if s in IMPORTANCE), key=IMPORTANCE.index, default=None)


class Tab(Gtk.Box):
    """The content of a tab. Its only child is a terminal, or a tree of Gtk.Paned with terminals in it."""

    def __init__(self, terminal):
        super().__init__()
        self.label = None
        self.active = terminal
        self.result_timer = 0
        self.pack_start(terminal, True, True, 0)
        terminal.get_style_context().add_class("active")

    def terminals(self):
        result = []
        queue = self.get_children()
        while queue:
            widget = queue.pop(0)
            if isinstance(widget, Terminal):
                result.append(widget)
            elif isinstance(widget, Gtk.Paned):
                queue[:0] = [child for child in (widget.get_child1(), widget.get_child2()) if child]
        return result

    @property
    def status(self):
        """The status of the terminal that matters the most."""
        statuses = [terminal.status for terminal in self.terminals()]
        state = _most_important(status.state for status in statuses)
        return next((s for s in statuses if s.state == state), Status()) if state else Status()

    def claude(self):
        """The terminal whose Claude matters the most, or the active one if there's no Claude."""
        terminals = [terminal for terminal in self.terminals() if terminal.has_claude()]
        state = _most_important(terminal.status.state for terminal in terminals)
        terminals = [terminal for terminal in terminals if terminal.status.state == state] or terminals
        return self.active if self.active in terminals or not terminals else terminals[0]

    def set_active(self, terminal):
        self.active = terminal
        for other in self.terminals():
            set_class(other, "active", other is terminal)

    def _replace(self, old, new):
        parent = old.get_parent()
        if isinstance(parent, Gtk.Paned):
            is_first = parent.get_child1() is old
            position = parent.get_position()
            parent.remove(old)
            if is_first:
                parent.pack1(new, True, False)
            else:
                parent.pack2(new, True, False)
            parent.set_position(position)
        else:
            parent.remove(old)
            parent.pack_start(new, True, True, 0)

    def split(self, terminal, orientation, ratio=0.5):
        area = self.active.get_allocation()
        old = self.active
        paned = Gtk.Paned(orientation=orientation)
        self._replace(old, paned)
        paned.pack1(old, True, False)
        paned.pack2(terminal, True, False)
        size = area.width if orientation == Gtk.Orientation.HORIZONTAL else area.height
        if size > 1:
            paned.set_position(int(size * ratio))
        else:
            # This is a new tab that isn't shown yet.
            def allocated(widget, area):
                size = area.width if orientation == Gtk.Orientation.HORIZONTAL else area.height
                if size > 1:
                    widget.disconnect(handler)
                    GLib.idle_add(lambda: widget.set_position(int(size * ratio)))

            handler = paned.connect("size-allocate", allocated)
        paned.show_all()
        self._update_split()

    def remove_terminal(self, terminal):
        """Returns False if it was the last one."""
        paned = terminal.get_parent()
        if not isinstance(paned, Gtk.Paned):
            return False
        sibling = paned.get_child2() if paned.get_child1() is terminal else paned.get_child1()
        paned.remove(terminal)
        paned.remove(sibling)
        self._replace(paned, sibling)
        paned.destroy()
        terminal.destroy()
        if self.active is terminal:
            self.set_active(sibling if isinstance(sibling, Terminal) else self.terminals()[0])
        self._update_split()
        return True

    def _update_split(self):
        set_class(self, "split", len(self.terminals()) > 1)

    def neighbor(self, dx, dy):
        """Returns the closest terminal in the given direction."""

        def center(widget):
            x, y = widget.translate_coordinates(self, 0, 0)[-2:]
            return x + widget.get_allocated_width() / 2, y + widget.get_allocated_height() / 2

        x, y = center(self.active)
        best = None
        for terminal in self.terminals():
            other_x, other_y = center(terminal)
            along = (other_x - x) * dx + (other_y - y) * dy
            across = abs((other_x - x) * dy) + abs((other_y - y) * dx)
            if terminal is not self.active and along > 1 and (best is None or along + 2 * across < best[0]):
                best = (along + 2 * across, terminal)
        return best[1] if best else None


class Window(Gtk.ApplicationWindow):
    def __init__(self, app):
        super().__init__(application=app, title="Claudy")
        self.app = app
        self.settings = app.settings
        self.tabs = []
        self._show_status_bar = self.settings["showStatusBar"]
        self._show_sidebar = self.settings["showClaudeSidebar"]
        self._applied = (self._show_status_bar, self._show_sidebar)
        self._fullscreen = False
        self._directory = None
        self._session_request = 0
        self._update_queued = False
        self._closing = False
        add_class(self, "claudy-window")
        self.set_default_size(1100, 700)
        self.set_icon_name("io.github.raigon_pawa.claudy")

        self.strip = TabStrip()
        self.strip.connect("select", lambda _, tab: self.select(tab))
        self.strip.connect("close", lambda _, tab: self.close_tab(tab))
        self.strip.connect("move", self._move_tab)
        self.menu_button = button(Icon("menu"), "Menu", self._show_menu)
        controls = Gtk.HeaderBar(show_close_button=True)
        controls.set_custom_title(Gtk.Box())
        add_class(controls, "claudy-controls")
        titlebar = Gtk.Box(spacing=2)
        add_class(titlebar, "claudy-titlebar")
        self.strip.set_hexpand(False)
        titlebar.pack_start(self.strip, False, True, 0)
        for widget in (
            button(Icon("plus"), "New tab", lambda: self.run("newTab")),
            button(Icon("claude"), "New Claude tab", lambda: self.run("newClaudeTab")),
            self.menu_button,
        ):
            widget.set_valign(Gtk.Align.CENTER)
            titlebar.pack_start(widget, False, False, 0)
        titlebar.pack_end(controls, False, False, 0)
        self.set_titlebar(titlebar)

        self.stack = Gtk.Stack()
        self.palette = Palette(self.focus_terminal)
        self.search_bar = SearchBar(self._search, self.focus_terminal)
        overlay = Gtk.Overlay()
        overlay.add(self.stack)
        overlay.add_overlay(self.search_bar)
        overlay.add_overlay(self.palette)
        self.sidebar = Sidebar()
        self.sidebar.connect("claude", lambda _, arguments: self.new_claude_tab(arguments))
        self.sidebar.connect("select", lambda _, tab: self.go_to(tab, tab.status.state))
        self.sidebar.connect("close", lambda *_: self.run("toggleClaudeSidebar"))
        middle = Gtk.Box()
        middle.pack_start(overlay, True, True, 0)
        middle.pack_end(self.sidebar, False, False, 0)
        self.status_bar = StatusBar()
        self.status_bar.connect("next", lambda _, state: self.next_in_state(state))
        self.message = add_class(Gtk.Label(xalign=0, wrap=True, no_show_all=True), "claudy-message")
        content = Gtk.Box(orientation=Gtk.Orientation.VERTICAL)
        content.pack_start(self.message, False, False, 0)
        content.pack_start(middle, True, True, 0)
        content.pack_end(self.status_bar, False, False, 0)
        self.add(content)
        content.show_all()
        titlebar.show_all()

        self.connect("key-press-event", self._key_press)
        self.connect("notify::is-active", self._active_changed)
        self.connect("delete-event", self._delete)
        self.connect("window-state-event", self._state_changed)
        self.update_layout()
        self.show_error(self.settings.error)

    # Tabs

    @property
    def tab(self):
        return self.stack.get_visible_child()

    @property
    def terminal(self):
        return self.tab.active if self.tab else None

    def terminals(self):
        return [terminal for tab in self.tabs for terminal in tab.terminals()]

    def _create(self, arguments=None, directory=None, is_claude=False):
        if directory is None:
            directory = self.terminal.directory if self.terminal else ""
        terminal = Terminal(self.settings, arguments or default_shell(self.settings), directory, is_claude)
        terminal.apply_settings(self.app.colors)
        terminal.connect("status-changed", self._status_changed)
        terminal.connect("title-changed", lambda *_: self.queue_update())
        terminal.connect("attention", self._attention)
        terminal.connect("focused", self._terminal_focused)
        terminal.connect("closed", self.close_terminal)
        terminal.connect("context-menu", self._context_menu)
        return terminal

    def _create_claude(self, arguments=(), directory=None):
        return self._create(host.claude_command(self.settings, arguments), directory, True)

    def add_tab(self, terminal):
        tab = Tab(terminal)
        tab.label = TabLabel(self.strip, tab)
        index = self.tabs.index(self.tab) + 1 if self.tab in self.tabs else len(self.tabs)
        self.tabs.insert(index, tab)
        self.strip.box.pack_start(tab.label, False, True, 0)
        self.strip.box.reorder_child(tab.label, index)
        tab.label.show_all()
        tab.show_all()
        self.stack.add(tab)
        self.select(tab)
        # Wait until its size is known, or programs would have to draw everything twice.
        GLib.idle_add(self._start, terminal)
        return tab

    @staticmethod
    def _start(terminal):
        if terminal.get_parent():
            terminal.start()
        return False

    def new_tab(self, arguments=None, directory=None):
        return self.add_tab(self._create(arguments, directory))

    def new_claude_tab(self, arguments=(), directory=None):
        return self.add_tab(self._create_claude(arguments, directory))

    def split(self, terminal, orientation=None, ratio=0.5):
        if orientation is None:
            area = self.terminal.get_allocation()
            orientation = Gtk.Orientation.HORIZONTAL if area.width >= area.height * 1.2 else Gtk.Orientation.VERTICAL
        self.tab.split(terminal, orientation, ratio)
        GLib.idle_add(self._start, terminal)
        terminal.vte.grab_focus()

    def select(self, tab):
        self.stack.set_visible_child(tab)
        tab.active.vte.grab_focus()
        self.strip.show_tab(tab.label)
        self._seen(tab)
        self.queue_update()

    def _move_tab(self, _, tab, index):
        self.tabs.remove(tab)
        self.tabs.insert(index, tab)
        self.strip.box.reorder_child(tab.label, index)

    def focus_terminal(self):
        if self.terminal:
            self.terminal.vte.grab_focus()

    def _tab_of(self, terminal):
        return next((tab for tab in self.tabs if terminal in tab.terminals()), None)

    def _terminal_focused(self, terminal):
        tab = self._tab_of(terminal)
        if tab and tab.active is not terminal:
            tab.set_active(terminal)
        self.queue_update()

    def close_terminal(self, terminal):
        tab = self._tab_of(terminal)
        if not tab:
            return
        if tab.remove_terminal(terminal):
            if tab is self.tab:
                self.focus_terminal()
            self.queue_update()
        else:
            self._remove_tab(tab)

    def close_tab(self, tab):
        if self._confirm(tab.terminals(), "Close this tab?"):
            self._remove_tab(tab)

    def _remove_tab(self, tab):
        index = self.tabs.index(tab)
        self.tabs.remove(tab)
        if not self.tabs:
            self._closing = True
            self.destroy()
            return
        if tab is self.tab:
            self.select(self.tabs[min(index, len(self.tabs) - 1)])
        if tab.result_timer:
            GLib.source_remove(tab.result_timer)
        tab.label.destroy()
        tab.destroy()
        self.queue_update()

    def _confirm(self, terminals, question):
        busy = [terminal for terminal in terminals if terminal.is_busy()]
        if not busy:
            return True
        if len(busy) == 1 and busy[0].has_claude():
            text = "Claude is still busy in there: " + describe(busy[0].status)
        elif len(busy) == 1:
            text = "Something is still running in there."
        else:
            text = "%d terminals still have something running." % len(busy)
        dialog = Gtk.MessageDialog(
            transient_for=self, modal=True, message_type=Gtk.MessageType.QUESTION, text=question, secondary_text=text
        )
        dialog.add_button("Cancel", Gtk.ResponseType.CANCEL)
        add_class(dialog.add_button("Close", Gtk.ResponseType.OK), "destructive-action")
        response = dialog.run()
        dialog.destroy()
        return response == Gtk.ResponseType.OK

    def _delete(self, *_):
        return not self._confirm(self.terminals(), "Close this window?")

    # What Claude is doing

    def _status_changed(self, terminal):
        tab = self._tab_of(terminal)
        if tab is self.tab:
            self._seen(tab)
        self.queue_update()

    def _seen(self, tab):
        """Clears the result of a tab after a moment, if the user is looking at it."""
        if tab.result_timer or not self.is_active() or tab is not self.tab or tab.status.state not in (DONE, ERROR):
            return

        def acknowledge():
            tab.result_timer = 0
            # If the user has left in the meantime, the result stays until they're back.
            if self.is_active() and tab is self.tab:
                for terminal in tab.terminals():
                    terminal.acknowledge()
                self.queue_update()
            return False

        tab.result_timer = GLib.timeout_add(3000, acknowledge)

    def _attention(self, terminal):
        tab = self._tab_of(terminal)
        if tab and not (self.is_active() and tab is self.tab):
            self.app.alert(self, terminal)

    def _active_changed(self, *_):
        if self.is_active():
            self.set_urgency_hint(False)
            if self.tab:
                self._seen(self.tab)
            for terminal in self.terminals():
                self.app.withdraw_alert(terminal)
            self.app.look_for_claude()

    def go_to(self, tab, state=None):
        """Goes to the given tab and, if it has multiple panes, to the one that's in the given state."""
        matches = [terminal for terminal in tab.terminals() if state and terminal.status.state == state]
        if matches and tab.active not in matches:
            tab.set_active(matches[0])
        self.select(tab)

    def go_to_terminal(self, terminal):
        tab = self._tab_of(terminal)
        if tab:
            tab.set_active(terminal)
            self.select(tab)
            self.present()

    def _next_tabs(self):
        """All tabs from left to right, starting with the one after the current one."""
        index = self.tabs.index(self.tab) + 1
        return self.tabs[index:] + self.tabs[:index]

    def next_in_state(self, state):
        for tab in self._next_tabs():
            if tab.status.state == state:
                self.go_to(tab, state)
                break

    def next_claude_tab(self):
        """Goes to the next tab in which Claude is waiting for the user. If there's none, to any with a Claude in it."""
        others = [tab for tab in self._next_tabs() if tab is not self.tab]
        for tab in others:
            if tab.status.state == BLOCKED:
                self.go_to(tab, BLOCKED)
                return
        for tab in others:
            for terminal in tab.terminals():
                if terminal.has_claude():
                    tab.set_active(terminal)
                    self.select(tab)
                    return

    def queue_update(self):
        if not self._update_queued and not self._closing:
            self._update_queued = True
            GLib.timeout_add(60, self._update)

    def _update(self):
        self._update_queued = False
        if self._closing or not self.tab:
            return False
        statuses = {tab: tab.status for tab in self.tabs}
        for tab, status in statuses.items():
            terminal = tab.active
            tab.label.update(terminal.title, terminal.icon, status, tab is self.tab)
        self.set_title(sessions.to_label(self.terminal.title, 200) or "Claudy")

        states = [status.state for status in statuses.values()]
        self.status_bar.set_counts(states.count(WORKING), states.count(BLOCKED))
        # Show the status of the active pane or, if it has none, that of the panes next to it.
        status = self.terminal.status
        self.status_bar.set_status(status if status.state else statuses[self.tab])
        self.status_bar.set_goose(self.settings["showBuddy"], _most_important(states))

        changed = self.sidebar.set_tabs(
            [
                (tab, tab.claude().title, status, tab is self.tab)
                for tab, status in statuses.items()
                if status.state or tab.claude().has_claude()
            ]
        )
        self.update_directory(changed)
        return False

    def update_directory(self, refresh=False):
        """Updates everything that depends on the folder of the current terminal."""
        if not self.terminal:
            return
        directory = self.terminal.directory
        if directory != self._directory:
            self._directory = directory
            self.status_bar.set_directory(directory)
            self.status_bar.set_branch("")
            refresh = True
        if self.status_bar.get_visible():

            def show_branch(branch):
                if self._directory == directory and not self._closing:
                    self.status_bar.set_branch(branch)

            self.app.in_background(show_branch, git.read_branch, directory)
        if refresh and self.sidebar.get_visible():
            self._session_request += 1
            request = self._session_request

            def show_sessions(result):
                if self._session_request == request and not self._closing:
                    self.sidebar.set_sessions(directory, result)

            self.app.in_background(show_sessions, sessions.load, directory)

    # Layout

    def update_layout(self):
        settings = (self.settings["showStatusBar"], self.settings["showClaudeSidebar"])
        # What was toggled in this window stays that way, unless it's these settings that have changed.
        if settings[0] != self._applied[0]:
            self._show_status_bar = settings[0]
        if settings[1] != self._applied[1]:
            self._show_sidebar = settings[1]
        self._applied = settings
        self.status_bar.set_visible(self._show_status_bar and not self._fullscreen)
        self.sidebar.set_visible(self._show_sidebar and not self._fullscreen)
        self._directory = None
        self.queue_update()

    def apply_settings(self):
        for terminal in self.terminals():
            terminal.apply_settings(self.app.colors)
        self.show_error(self.settings.error)
        self.update_layout()

    def show_error(self, text):
        self.message.set_text(text)
        self.message.set_visible(bool(text))

    def _state_changed(self, _, event):
        fullscreen = bool(event.new_window_state & Gdk.WindowState.FULLSCREEN)
        if fullscreen != self._fullscreen:
            self._fullscreen = fullscreen
            self.update_layout()
        return False

    def _search(self, text, backwards):
        if self.terminal:
            self.terminal.search(text, backwards)

    # Actions

    def _key_press(self, _, event):
        name = self.app.shortcut_for(event)
        if name:
            # Without a selection, this may as well be meant for the program.
            if name == "copy" and self.terminal and not self.terminal.vte.get_has_selection():
                return True
            focus = self.get_focus()
            if name in ("copy", "paste") and isinstance(focus, Gtk.Entry):
                return False
            # With a single pane, these keys belong to the program.
            if name.startswith("focus") and self.tab and len(self.tab.terminals()) < 2:
                return False
            self.run(name)
            return True
        return False

    def run(self, name):
        self._ACTIONS[name](self)

    def _toggle_sidebar(self):
        if not self._fullscreen:
            self._show_sidebar = not self._show_sidebar
            self.update_layout()
            if self._show_sidebar:
                self.sidebar.new_button.grab_focus()
            else:
                self.focus_terminal()

    def _toggle_status_bar(self):
        if not self._fullscreen:
            self._show_status_bar = not self._show_status_bar
            self.update_layout()

    def _layout_claude_and_shell(self):
        directory = self.terminal.directory if self.terminal else None
        self.new_claude_tab(directory=directory)
        claude = self.terminal
        self.split(self._create(directory=directory), Gtk.Orientation.HORIZONTAL, 0.65)
        self.tab.set_active(claude)
        self.focus_terminal()

    def _layout_two_claudes(self):
        directory = self.terminal.directory if self.terminal else None
        self.new_claude_tab(directory=directory)
        self.split(self._create_claude(directory=directory), Gtk.Orientation.HORIZONTAL)

    def _go_to_tab(self, index):
        if 0 <= index < len(self.tabs):
            self.select(self.tabs[index])

    def _focus(self, dx, dy):
        terminal = self.tab.neighbor(dx, dy)
        if terminal:
            terminal.vte.grab_focus()

    def _close_pane(self):
        if self._confirm([self.terminal], "Close this pane?"):
            self.close_terminal(self.terminal)

    def _open_settings_file(self):
        self.app.create_settings_file()
        editor = os.environ.get("VISUAL") or os.environ.get("EDITOR")
        if editor:
            self.new_tab(host.split_command(editor) + [config.SETTINGS_FILE])
            return
        if not host.open_uri(self, Gio.File.new_for_path(config.SETTINGS_FILE).get_uri(), Gdk.CURRENT_TIME):
            self.show_error("Couldn't find an app that opens " + config.SETTINGS_FILE)

    def _open_palette(self):
        if self.palette.get_visible():
            self.palette.close()
            return
        items = [
            (text, self.app.shortcut_text(name), lambda n=name: self.run(n))
            for name, text, _ in ACTIONS
            if name != "commandPalette" and not name[3:].isdigit()
        ]
        items += [
            ("Tab: " + (sessions.to_label(tab.active.title) or "Terminal"), describe(tab.status), lambda t=tab: self.go_to(t))
            for tab in self.tabs
        ]
        self.palette.open(items)

    def _menu(self, items):
        menu = Gtk.Menu()
        for item in items:
            if item is None:
                menu.append(Gtk.SeparatorMenuItem())
                continue
            text, detail, function = item
            entry = Gtk.MenuItem()
            box = Gtk.Box(spacing=24)
            box.pack_start(Gtk.Label(label=text, xalign=0), True, True, 0)
            box.pack_end(Gtk.Label(label=detail, sensitive=False), False, False, 0)
            entry.add(box)
            entry.connect("activate", lambda _, f=function: f())
            menu.append(entry)
        menu.attach_to_widget(self, None)
        menu.show_all()
        menu.connect("selection-done", lambda m: GLib.idle_add(m.destroy))
        return menu

    def _items(self, *names):
        texts = {name: text for name, text, _ in ACTIONS}
        return [n and (texts[n], self.app.shortcut_text(n), lambda n=n: self.run(n)) for n in names]

    def _show_menu(self):
        items = self._items(
            "newTab", "newClaudeTab", "newWindow", None, "splitRight", "splitDown", "splitClaude", None,
            "layoutClaudeAndShell", "layoutTwoClaudes", None, "find", "toggleClaudeSidebar", "toggleStatusBar",
            "commandPalette", None, "settings",
        )  # fmt: skip
        items.append(("About Claudy", "", self.app.show_about))
        self._menu(items).popup_at_widget(
            self.menu_button, Gdk.Gravity.SOUTH_WEST, Gdk.Gravity.NORTH_WEST, Gtk.get_current_event()
        )

    def _context_menu(self, terminal, event):
        items = []
        uri = terminal.link_at(event)
        if uri:
            clipboard = Gtk.Clipboard.get(Gdk.SELECTION_CLIPBOARD)
            items += [
                ("Open link", "", lambda: terminal.open_link(uri, Gdk.CURRENT_TIME)),
                ("Copy link", "", lambda: clipboard.set_text(uri, -1)),
                None,
            ]
        if terminal.vte.get_has_selection():
            items += self._items("copy")
        items += self._items("paste", "find", None, "splitRight", "splitDown", "splitClaude", None, "closePane")
        self._menu(items).popup_at_pointer(event)

    _ACTIONS = {
        "newClaudeTab": lambda self: self.new_claude_tab(),
        "splitClaude": lambda self: self.split(self._create_claude()),
        "nextClaudeTab": next_claude_tab,
        "continueClaude": lambda self: self.new_claude_tab(["--continue"]),
        "resumeClaude": lambda self: self.new_claude_tab(["--resume"]),
        "layoutClaudeAndShell": _layout_claude_and_shell,
        "layoutTwoClaudes": _layout_two_claudes,
        "toggleClaudeSidebar": _toggle_sidebar,
        "toggleStatusBar": _toggle_status_bar,
        "commandPalette": _open_palette,
        "newTab": lambda self: self.new_tab(),
        "newWindow": lambda self: self.app.new_window(self.terminal.directory if self.terminal else ""),
        "splitRight": lambda self: self.split(self._create(), Gtk.Orientation.HORIZONTAL),
        "splitDown": lambda self: self.split(self._create(), Gtk.Orientation.VERTICAL),
        "closePane": _close_pane,
        "nextTab": lambda self: self.select(self._next_tabs()[0]),
        "previousTab": lambda self: self.select(self._next_tabs()[-2 if len(self.tabs) > 1 else 0]),
        "focusLeft": lambda self: self._focus(-1, 0),
        "focusRight": lambda self: self._focus(1, 0),
        "focusUp": lambda self: self._focus(0, -1),
        "focusDown": lambda self: self._focus(0, 1),
        "copy": lambda self: self.terminal.copy(),
        "paste": lambda self: self.terminal.paste(),
        "find": lambda self: self.search_bar.open(),
        "zoomIn": lambda self: self.terminal.zoom(1),
        "zoomOut": lambda self: self.terminal.zoom(-1),
        "zoomReset": lambda self: self.terminal.zoom(0),
        "fullscreen": lambda self: self.unfullscreen() if self._fullscreen else self.fullscreen(),
        "settings": lambda self: self.app.show_settings(self),
        "openSettingsFile": _open_settings_file,
        **{"tab%d" % n: (lambda self, n=n: self._go_to_tab(n - 1)) for n in range(1, 10)},
    }
