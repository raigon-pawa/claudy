# Licensed under the MIT license.
"""A single terminal, and the program that runs in it."""

import errno
import fcntl
import os
import pty
import re
import struct
import termios
import time

import gi

gi.require_version("Gtk", "3.0")
gi.require_version("Vte", "2.91")
from gi.repository import Gdk, Gio, GLib, GObject, Gtk, Pango, Vte  # noqa: E402

from . import __version__, config, host, processes  # noqa: E402
from .drawing import rgba  # noqa: E402
from .status import BLOCKED, CAPABILITIES, DONE, IDLE, RESULTS, WORKING, Status, Store, StreamFilter  # noqa: E402

URL = r"https?://[^\s<>\"'`{}|\\^\x00-\x1f]*[^\s<>\"'`{}|\\^\x00-\x1f.,;:!?)\]]"

# What the terminal itself sends: answers to queries, focus changes and the mouse.
_AUTOMATIC = re.compile(r"\x1b(?:\[[?>=]?[\d;:]*[cRnty]|\[\?[\d;]*u|\[[IO]\Z|\[<[\d;]+[Mm]|\[M|[\]P_])")

# How much output we pass to VTE before we wait for it to catch up.
MAX_BACKLOG = 1024 * 1024

PCRE2_CASELESS, PCRE2_MULTILINE, PCRE2_UTF = 0x8, 0x400, 0x80000


def default_shell(settings):
    shell = settings["shell"]
    if shell:
        return host.split_command(shell)
    return [host.login_shell()]


def is_generic_title(title):
    """Claude Code uses its own name as the title, until the session gets one. There may be a symbol in front of it."""
    if not title.startswith("Claude Code"):
        first, space, rest = title.partition(" ")
        if space and len(first) <= 2:
            title = rest
    return title == "Claude Code"


class Terminal(Gtk.Box):
    __gsignals__ = {
        "status-changed": (GObject.SignalFlags.RUN_FIRST, None, ()),
        "title-changed": (GObject.SignalFlags.RUN_FIRST, None, ()),
        "attention": (GObject.SignalFlags.RUN_FIRST, None, ()),
        "focused": (GObject.SignalFlags.RUN_FIRST, None, ()),
        "closed": (GObject.SignalFlags.RUN_FIRST, None, ()),
        "context-menu": (GObject.SignalFlags.RUN_FIRST, None, (GObject.TYPE_PYOBJECT,)),
    }
    _last_id = 0

    def __init__(self, settings, arguments, directory="", is_claude=False):
        super().__init__(orientation=Gtk.Orientation.HORIZONTAL)
        Terminal._last_id += 1
        self.id = Terminal._last_id
        self.arguments = arguments
        self.start_directory = directory if directory and os.path.isdir(directory) else os.path.expanduser("~")
        self.is_claude = is_claude  # It was started as one, as opposed to one that's started from a shell.

        self._fd = -1
        self._slave_size = None
        self._pid = 0
        self._child_watch = 0
        self._read_watch = 0
        self._write_watch = 0
        self._resume_timer = 0
        self._output = bytearray()
        self._backlog = 0
        self._filter = StreamFilter()
        self._waiting_for_key = False
        self._closed = False

        self._store = Store()
        self._published = Status()
        self._published_active = False
        self._acknowledged = False
        self._publish_timer = 0

        # These are about whether there may be an unfinished prompt in Claude Code's input field.
        self._input_count = 0
        self._prompt_empty = False
        self._prompt_submitted = False
        self._prompt_may_be_stashed = False
        self._after_backslash = False

        self.process = processes.NOTHING
        self.directory = self.start_directory
        self.foreground = 0
        self._was_local = False
        self._title = ""
        self._title_requested = False
        self._titled_session = ""
        self._untitled_since = None

        self.vte = Vte.Terminal()
        self.vte.set_allow_hyperlink(True)
        self.vte.set_mouse_autohide(True)
        self.vte.set_scroll_on_keystroke(True)
        self.vte.set_scroll_on_output(False)
        self.vte.set_hexpand(True)
        self.vte.set_vexpand(True)
        try:
            regex = Vte.Regex.new_for_match(URL, -1, PCRE2_MULTILINE | PCRE2_UTF)
            self.vte.match_set_cursor_name(self.vte.match_add_regex(regex, 0), "pointer")
        except GLib.Error:
            pass

        self.vte.connect("commit", self._commit)
        self.vte.connect("contents-changed", self._caught_up)
        self.vte.connect_after("size-allocate", lambda *_: self._update_size())
        self.vte.connect("char-size-changed", lambda *_: self._update_size())
        self.vte.connect("window-title-changed", lambda *_: self.emit("title-changed"))
        self.vte.connect("focus-in-event", self._focus_in)
        self.vte.connect("button-press-event", self._button_press)
        self.vte.connect("key-press-event", self._key_press)
        self.vte.connect("selection-changed", self._selection_changed)
        self.vte.connect("scroll-event", self._scroll)

        # VTE pastes text on its own, but it doesn't know what to do with files.
        self.vte.drag_dest_set(Gtk.DestDefaults.ALL, [], Gdk.DragAction.COPY)
        targets = Gtk.TargetList.new([])
        targets.add_uri_targets(1)
        targets.add_text_targets(2)
        self.vte.drag_dest_set_target_list(targets)
        self.vte.connect("drag-data-received", self._drop)

        scrollbar = Gtk.Scrollbar(orientation=Gtk.Orientation.VERTICAL, adjustment=self.vte.get_vadjustment())
        self.pack_start(self.vte, True, True, 0)
        self.pack_start(scrollbar, False, False, 0)
        self.get_style_context().add_class("claudy-pane")
        self.connect("destroy", lambda *_: self.close())
        self._settings = settings
        self._scale = 1.0
        self.apply_settings()

    # Settings

    def apply_settings(self, colors=None):
        settings = self._settings
        colors = colors or config.DARK
        families = {family.get_name().lower() for family in self.get_pango_context().list_families()}
        name = settings["font"]
        if name.lower() not in families:
            name = next((font for font in config.FONTS if font.lower() in families), "Monospace")
        font = Pango.FontDescription()
        font.set_family(name)
        font.set_size(int(settings["fontSize"] * Pango.SCALE))
        self.vte.set_font(font)
        self.vte.set_scrollback_lines(int(settings["scrollback"]))
        self.vte.set_audible_bell(settings["bell"])
        self.vte.set_cursor_shape(
            {
                "bar": Vte.CursorShape.IBEAM,
                "block": Vte.CursorShape.BLOCK,
                "underline": Vte.CursorShape.UNDERLINE,
            }[settings["cursorShape"]]
        )
        self.vte.set_cursor_blink_mode(
            Vte.CursorBlinkMode.SYSTEM if settings["cursorBlink"] else Vte.CursorBlinkMode.OFF
        )
        self.vte.set_colors(
            rgba(colors["foreground"]),
            rgba(colors["background"]),
            [rgba(color) for color in colors["palette"].split()],
        )
        self.vte.set_color_cursor(rgba(colors["cursor"]))
        self.vte.set_color_cursor_foreground(rgba(colors["background"]))
        self.vte.set_color_highlight(rgba(colors["selection"]))

    def zoom(self, direction):
        self._scale = 1.0 if direction == 0 else min(4.0, max(0.4, self._scale * 1.1**direction))
        self.vte.set_font_scale(self._scale)

    # The program

    def start(self):
        master, slave = pty.openpty()
        try:
            attributes = termios.tcgetattr(slave)
            attributes[0] |= termios.IUTF8 if hasattr(termios, "IUTF8") else 0o40000
            attributes[6][termios.VERASE] = b"\x7f"
            termios.tcsetattr(slave, termios.TCSANOW, attributes)
        except termios.error:
            pass
        self._fd = master
        self._slave_size = None
        self._waiting_for_key = False
        self._filter = StreamFilter()
        self._update_size()
        try:
            self._pid = host.spawn(slave, self.arguments, self._environment(), self.start_directory)
        except OSError as error:
            os.close(slave)
            self._close_fd()
            self._exited("Couldn't start %s: %s" % (self.arguments[0], error.strerror))
            return
        os.close(slave)
        os.set_blocking(master, False)
        self._read_watch = self._watch(GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self._readable)
        self._child_watch = GLib.child_watch_add(GLib.PRIORITY_DEFAULT_IDLE, self._pid, self._child_exited)

    def _watch(self, condition, callback):
        # The priority is below that of the user's input and of drawing.
        return GLib.io_add_watch(self._fd, GLib.PRIORITY_DEFAULT_IDLE, condition, callback)

    def _environment(self):
        version = Vte.get_major_version() * 10000 + Vte.get_minor_version() * 100 + Vte.get_micro_version()
        return {
            "TERM": "xterm-256color",
            "COLORTERM": "truecolor",
            "TERM_PROGRAM": "Claudy",
            "TERM_PROGRAM_VERSION": __version__,
            "VTE_VERSION": str(version),
        }

    @property
    def pid(self):
        return host.real_pid(self._pid) if self._pid else 0

    def _update_size(self):
        if self._fd < 0:
            return
        size = (self.vte.get_row_count(), self.vte.get_column_count())
        if size != self._slave_size and min(size) > 0:
            self._slave_size = size
            width = size[1] * self.vte.get_char_width()
            height = size[0] * self.vte.get_char_height()
            try:
                fcntl.ioctl(self._fd, termios.TIOCSWINSZ, struct.pack("HHHH", *size, width & 0xFFFF, height & 0xFFFF))
            except OSError:
                pass

    def _readable(self, *_):
        if self._read_output():
            if self._backlog >= MAX_BACKLOG:
                # Wait for "contents-changed". There's none if the output didn't change anything.
                self._read_watch = 0
                self._resume_timer = GLib.timeout_add(50, self._resume)
                return False
            return True
        # Nobody has the other end open anymore. The program is about to exit, or it already did.
        self._read_watch = 0
        return False

    def _read_output(self):
        """Passes on what the program has written so far. Returns False if there's never going to be more."""
        chunks = []
        size = 0
        alive = True
        while size < 256 * 1024:
            try:
                data = os.read(self._fd, 65536)
            except BlockingIOError:
                break
            except OSError as error:
                if error.errno == errno.EINTR:
                    continue
                data = b""
            if not data:
                alive = False
                break
            chunks.append(data)
            size += len(data)
        if chunks:
            self._backlog += size
            self._process(b"".join(chunks))
        return alive

    def _caught_up(self, *_):
        self._backlog = 0
        if self._resume_timer:
            self._resume()

    def _resume(self):
        if self._resume_timer:
            GLib.source_remove(self._resume_timer)
            self._resume_timer = 0
        self._backlog = 0
        if self._fd >= 0 and not self._read_watch:
            self._read_watch = self._watch(GLib.IO_IN | GLib.IO_HUP | GLib.IO_ERR, self._readable)
        return False

    def _process(self, data):
        for item in self._filter.feed(data):
            if isinstance(item, bytes):
                self.vte.feed(item)
            elif item[0] == "status":
                if item[1] == "query":
                    # Programs send another query right after this one that every terminal answers.
                    # It's how they know that there's no support, which is why this can't wait.
                    self._write(CAPABILITIES)
                else:
                    self._store.apply(item[1], item[2])
                    self._queue_publish()
            elif item[0] == "prompt":
                self._program_exited()
            else:
                self._store.reset()
                self._queue_publish()

    def _write(self, data):
        if self._fd < 0:
            return
        self._output += data
        if not self._write_watch:
            self._writable()

    def _writable(self, *_):
        while self._output and self._fd >= 0:
            try:
                written = os.write(self._fd, bytes(self._output[:65536]))
            except BlockingIOError:
                if not self._write_watch:
                    self._write_watch = self._watch(GLib.IO_OUT | GLib.IO_HUP | GLib.IO_ERR, self._writable)
                return True
            except OSError:
                self._output.clear()
                break
            del self._output[:written]
        self._write_watch = 0
        return False

    def _child_exited(self, pid, status):
        self._child_watch = 0
        self._pid = 0
        if self._fd >= 0:
            # There may still be some output, but a background process may keep the terminal open forever.
            for _ in range(64):
                if self._backlog >= 64 * MAX_BACKLOG or not self._read_output():
                    break
            rest = self._filter.flush()
            if rest:
                self.vte.feed(rest)
        self._close_fd()
        self._program_exited()
        code = os.waitstatus_to_exitcode(status)
        # A shell returns the result of its last command, so that says nothing about the shell itself.
        if code == 0 or (code > 0 and not self.is_claude and code not in (126, 127)):
            self.emit("closed")
        elif code < 0:
            self._exited("The program was stopped by signal %d." % -code)
        else:
            self._exited("The program ended with code %d." % code)

    def _exited(self, message):
        self._waiting_for_key = True
        text = "\r\n\x1b[0m\x1b[?1049l\x1b[?25h\x1b[2m[%s Press Enter to restart it, or Ctrl+D to close.]\x1b[0m\r\n"
        self.vte.feed((text % message).encode("utf-8"))

    def _close_fd(self):
        for name in ("_read_watch", "_write_watch", "_resume_timer"):
            if getattr(self, name):
                GLib.source_remove(getattr(self, name))
                setattr(self, name, 0)
        if self._fd >= 0:
            # This also lets the programs know that the terminal is gone.
            os.close(self._fd)
            self._fd = -1
        self._output.clear()

    def close(self):
        if self._closed:
            return
        self._closed = True
        if self._publish_timer:
            GLib.source_remove(self._publish_timer)
            self._publish_timer = 0
        if self._pid:
            host.hang_up(self._pid)
            # Someone has to clean up after the process, but it's no longer of any interest.
            GLib.source_remove(self._child_watch)
            GLib.child_watch_add(GLib.PRIORITY_DEFAULT_IDLE, self._pid, lambda *_: None)
            self._pid = 0
        self._close_fd()

    def is_busy(self):
        """Returns true if there's something running that the user may not want to lose."""
        if not self._pid:
            return False
        if self.process.running or self.is_claude:
            return self.status.state in (WORKING, BLOCKED)
        return bool(self.foreground) and self.foreground != self.pid

    # Input

    def _commit(self, _, text, size):
        if self._waiting_for_key:
            if text == "\r":
                self.vte.feed(b"\r\n")
                self.start()
            elif text == "\x04":
                self.emit("closed")
            return
        if not _AUTOMATIC.match(text):
            self._user_input(text)
        self._write(text.encode("utf-8", "surrogateescape"))

    def _user_input(self, text):
        """We can't look into the program's input field. Any input counts as an unfinished prompt,
        until enter is pressed while the program is waiting for it."""
        self._input_count += 1
        self._prompt_empty = False
        state = self._store.summarize().state
        # While the program is busy, enter may also answer a question or queue up a command
        # that opens a menu. And after a backslash it only adds another line.
        self._prompt_submitted = text == "\r" and not self._after_backslash and state not in (WORKING, BLOCKED)
        self._after_backslash = text.endswith("\\")
        if text == "\x13":
            # Claude Code puts the prompt aside with Ctrl+S, and brings it back on its own later on.
            self._prompt_may_be_stashed = True

    def _submit(self, command):
        """Sends a command on behalf of the UI. It must not end up in the middle of what the user is writing."""
        if not self._prompt_empty or self._fd < 0:
            return False
        self._prompt_empty = False
        self._write(command.encode("utf-8"))
        count = self._input_count

        def press_enter():
            # If the user started to type in the meantime, then it's up to them.
            if self._input_count == count:
                self._write(b"\r")
            return False

        # If it all came at once, it'd look like pasted text, in which enter is just a line break.
        GLib.timeout_add(150, press_enter)
        return True

    def _key_press(self, _, event):
        modifiers = event.state & Gtk.accelerator_get_default_mod_mask()
        if (
            event.keyval in (Gdk.KEY_Return, Gdk.KEY_KP_Enter)
            and modifiers == Gdk.ModifierType.SHIFT_MASK
            and self.has_claude()
        ):
            # Terminals usually don't tell programs about shift. This is what Claude Code expects for a new line.
            self._user_input("\x1b\r")
            self._write(b"\x1b\r")
            return True
        return False

    def paste(self):
        self.vte.paste_clipboard()

    def copy(self):
        if not self.vte.get_has_selection():
            return False
        self.vte.copy_clipboard_format(Vte.Format.TEXT)
        return True

    def _selection_changed(self, *_):
        if self._settings["copyOnSelect"]:
            self.copy()

    def _drop(self, widget, context, x, y, data, info, timestamp):
        if info == 1:
            paths = [Gio.File.new_for_uri(uri).get_path() for uri in data.get_uris()]
            text = " ".join(_quote(path) for path in paths if path) + " "
        else:
            text = data.get_text() or ""
        # Without the control characters nothing in here can pretend to be a key.
        text = "".join(ch for ch in text if ch in "\n\t" or (ch >= " " and not "\x7f" <= ch <= "\x9f"))
        if text.strip():
            self._user_input(text)
            self.vte.paste_text(text) if hasattr(self.vte, "paste_text") else self._write(text.encode("utf-8"))
            self.vte.grab_focus()

    # Mouse

    def _focus_in(self, *_):
        self.emit("focused")
        return False

    def _scroll(self, _, event):
        if event.state & Gdk.ModifierType.CONTROL_MASK:
            smooth, _, delta = event.get_scroll_deltas()
            if not smooth:
                _, direction = event.get_scroll_direction()
                delta = {Gdk.ScrollDirection.UP: -1, Gdk.ScrollDirection.DOWN: 1}.get(direction, 0)
            if delta:
                self.zoom(-1 if delta > 0 else 1)
            return True
        return False

    def link_at(self, event):
        uri = self.vte.hyperlink_check_event(event)
        if not uri:
            uri, _ = self.vte.match_check_event(event)
        return uri

    def _button_press(self, _, event):
        if event.type != Gdk.EventType.BUTTON_PRESS:
            return False
        if event.button == 1 and event.state & Gdk.ModifierType.CONTROL_MASK:
            uri = self.link_at(event)
            if uri:
                self.open_link(uri, event.time)
                return True
        elif event.button == 3 and not event.state & Gdk.ModifierType.SHIFT_MASK:
            self.vte.grab_focus()
            self.emit("context-menu", event)
            return True
        return False

    def open_link(self, uri, timestamp):
        """The link comes from a program and may be anything."""
        scheme = uri.partition(":")[0].lower()
        if scheme == "file":
            path = Gio.File.new_for_uri(uri).get_path()
            # A file could be a program, so show the folder instead.
            if path and not os.path.isdir(path):
                path = os.path.dirname(path)
            if not path or not os.path.isdir(path):
                return
            uri = Gio.File.new_for_path(path).get_uri()
        elif scheme not in ("http", "https", "mailto"):
            return
        host.open_uri(self.get_toplevel(), uri, timestamp)

    # Search

    def search(self, text, backwards=True):
        if not text:
            self.vte.search_set_regex(None, 0)
            self.vte.unselect_all()
            return True
        pattern = re.sub(r"([^\w\s])", r"\\\1", text)
        try:
            regex = Vte.Regex.new_for_search(pattern, -1, PCRE2_CASELESS | PCRE2_MULTILINE | PCRE2_UTF)
        except GLib.Error:
            return False
        self.vte.search_set_regex(regex, 0)
        self.vte.search_set_wrap_around(True)
        return self.vte.search_find_previous() if backwards else self.vte.search_find_next()

    # What Claude is doing

    def _queue_publish(self):
        if not self._publish_timer and not self._closed:
            self._publish_timer = GLib.timeout_add(200, self._publish)

    def _program_exited(self):
        if self._store.program_exited():
            self._queue_publish()

    def _publish(self):
        self._publish_timer = 0
        status, active = self._store.summarize(), self._store.active
        previous, was_active = self._published, self._published_active
        # Programs may repeat their reports as a sort of heartbeat, but the user may have already seen that one.
        if status == previous and active == was_active:
            return False
        previous_state, previous_message = self.status.state, previous.message

        # If all that happened is that the program is gone now, then a result that the user has seen stays seen.
        if active or status != previous:
            self._acknowledged = False
        is_ready = active and status.state in (DONE, IDLE)
        if is_ready and previous.state in (WORKING, BLOCKED):
            self._prompt_empty = self._prompt_submitted and not self._prompt_may_be_stashed
        elif not is_ready:
            self._prompt_empty = False

        self._published, self._published_active = status, active
        self.emit("status-changed")

        # While Claude is waiting for the user, a different message means that there's another question.
        state = self.status.state
        if (state == BLOCKED or state in RESULTS) and (
            state != previous_state or (state == BLOCKED and status.message != previous_message)
        ):
            requested, self._title_requested = self._title_requested, False
            # The user didn't ask for a title, so they don't need to hear that it's done.
            if not (requested and state == DONE):
                self.emit("attention")
        return False

    @property
    def status(self):
        if self._acknowledged and self._published.state in RESULTS:
            # The result is old news. What's left is a program that's waiting for its next task, or nothing at all.
            return Status(IDLE, None, self._published.app) if self._published_active else Status()
        return self._published

    def acknowledge(self):
        """Call this when the user has seen the result. Returns True if there was one."""
        if self._published.state in RESULTS and not self._acknowledged:
            self._acknowledged = True
            return True
        return False

    def _is_reported(self):
        return self._published_active and self._published.app.lower().startswith("claude")

    def has_claude(self):
        """Returns true if there's a Claude Code in here, even if it's on another computer."""
        return self.process.running or (self._is_reported() and not self._was_local) or (self.is_claude and self._pid)

    @property
    def icon(self):
        if self.has_claude() or self.is_claude:
            return "remote" if self.process.remote else "claude"
        return "shell"

    def update_process(self, info, foreground, directory, title):
        """Must be called every now and then with what's running in here. Returns True if anything has changed."""
        before = (self.icon, self.title, self.directory)
        if self._was_local and not info.running:
            # Usually it says goodbye, but not if it was killed.
            self._program_exited()
        self._was_local = info.running or (self._was_local and self._is_reported())
        self.process = info
        self.foreground = foreground
        if directory:
            self.directory = directory
        if not self.is_claude and foreground and foreground == self.pid:
            # The shell is back.
            self._program_exited()
        self._title = title if self.is_untitled() else ""
        return before != (self.icon, self.title, self.directory)

    @property
    def title(self):
        title = self.vte.get_window_title() or ""
        if self._title and is_generic_title(title):
            return self._title
        if title:
            return title
        return "Claude Code" if self.is_claude else os.path.basename(self.directory) or self.directory

    def is_untitled(self):
        """Returns true if there's a Claude Code that doesn't have a title for its session."""
        return self.process.running and is_generic_title(self.vte.get_window_title() or "")

    def request_title(self):
        """Asks Claude Code to come up with a title, if there's none. Sessions that were started with Remote Control
        never get one on their own. There's no other way to ask than its /rename command. This happens only once per
        session, right after a turn, and never if there may be an unfinished prompt.
        Returns True if this should be called again in a moment."""
        session = self.process.session_id
        if not session or session == self._titled_session or not self.is_untitled() or not self._prompt_empty:
            self._untitled_since = None
            return False
        # A regular session gets its title at about the time when the first turn ends.
        now = time.monotonic()
        if self._untitled_since is None:
            self._untitled_since = now
        if now - self._untitled_since < 5:
            return True
        self._untitled_since = None
        if self._submit("/rename"):
            self._titled_session = session
            self._title_requested = True
        return False


def _quote(path):
    return path if re.match(r"[\w./+:@%-]+\Z", path) else "'" + path.replace("'", "'\\''") + "'"
