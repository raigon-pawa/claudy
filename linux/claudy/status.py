# Licensed under the MIT license.
"""The Program Status Protocol (OSC 7501), which Claude Code uses to tell the terminal what it's doing.

This is a port of src/terminal/parser/ProgramStatus.cpp and src/terminal/adapter/ProgramStatus*.cpp.
It has no dependencies, and none of it is specific to GTK.
"""

import base64
import binascii
import re

IDLE, WORKING, BLOCKED, DONE, ERROR = "idle", "working", "blocked", "done", "error"
STATES = (IDLE, WORKING, BLOCKED, DONE, ERROR)
RESULTS = (DONE, ERROR)
KINDS = ("permission", "question", "auth")

MAX_SEQUENCE = 4096
MAX_BODY = MAX_SEQUENCE - 9
MAX_RECORDS = 256
CAPABILITIES = b"\x1b]7501;?:states=idle,working,done,blocked,error:kinds=permission,question,auth\x1b\\"

_ID = re.compile(r"[A-Za-z0-9_.+-]{1,32}(?:/[A-Za-z0-9_.+-]{1,32}){0,7}\Z")
_KEY = re.compile(r"[A-Za-z0-9_-]+\Z")
_VALUE = re.compile(r"[A-Za-z0-9_.+,/=-]*\Z")
_APP = re.compile(r"[A-Za-z0-9_.+-]+\Z")
_CONTROL = re.compile("[\x00-\x1f\x7f-\x9f]")
# Control characters, line separators and those that change the direction of the text.
_UNSAFE = re.compile("[\x00-\x1f\x7f-\x9f\u2028\u2029\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]")


def plain_text(text, max_length=None):
    """Makes untrusted text presentable."""
    text = _UNSAFE.sub("", text)
    if max_length is not None and len(text) > max_length:
        text = text[:max_length] + "\u2026"
    return text


class Record:
    __slots__ = ("id", "state", "kind", "progress", "app", "title", "message", "updated")

    def __init__(self, id="", state=None, kind=None, progress=None, app=None, title=None, message=None):
        self.id = id
        self.state = state
        self.kind = kind
        self.progress = progress
        self.app = app
        self.title = title
        self.message = message
        self.updated = 0


class Status:
    """What the UI shows about a terminal."""

    __slots__ = ("state", "progress", "app", "message")

    def __init__(self, state=None, progress=None, app="", message=""):
        self.state = state
        self.progress = progress
        self.app = app
        self.message = message

    def __eq__(self, other):
        return isinstance(other, Status) and all(getattr(self, n) == getattr(other, n) for n in self.__slots__)

    def __repr__(self):
        return "Status(%r, %r, %r, %r)" % (self.state, self.progress, self.app, self.message)


def _decode(value, max_bytes):
    """Decodes strict Base64 (padding is optional) with strict UTF-8 in it. Returns None if it's invalid."""
    stripped = value.rstrip("=")
    padding = len(value) - len(stripped)
    needed = -len(stripped) % 4
    if needed == 3 or (padding and padding != needed):
        return None
    try:
        data = base64.b64decode(stripped + "=" * needed, validate=True)
        # This rejects unused bits that aren't zero.
        if base64.b64encode(data).decode("ascii").rstrip("=") != stripped or len(data) > max_bytes:
            return None
        text = data.decode("utf-8")
    except (binascii.Error, ValueError):
        return None
    return None if _CONTROL.search(text) else text


def parse(body):
    """Parses the part after "7501;". Returns ("query" | "clear" | "replace", Record), or None if it's invalid."""
    try:
        text = body.decode("utf-8")
    except UnicodeDecodeError:
        return None
    if len(body) > MAX_BODY:
        return None
    if text == "?":
        return "query", Record()
    if text.startswith("?:"):
        return None

    record = Record()
    state = kind = progress = None
    for pair in text.split(":"):
        key, equals, value = pair.partition("=")
        if not equals:
            continue
        key = key.strip(" \t\r\n")
        value = value.strip(" \t\r\n")
        size = len(value.encode("utf-8"))
        if (
            len(key.encode("utf-8")) > 16
            or (key == "id" and not (len(value) <= 128 and _ID.match(value)))
            or (key == "app" and size > 32)
            or (key == "title" and size > 256)
            or (key == "msg" and size > 2732)
        ):
            return None
        if key in ("title", "msg"):
            decoded = _decode(value, 192 if key == "title" else 2048)
            if decoded is None:
                return None
            if key == "title":
                record.title = decoded
            else:
                record.message = decoded
        elif _KEY.match(key) and _VALUE.match(value):
            if key == "state":
                state = value
            elif key == "id":
                record.id = value
            elif key == "app":
                record.app = value if _APP.match(value) else None
            elif key == "kind":
                kind = value
            elif key == "progress":
                progress = value

    if state == "clear":
        return "clear", record
    if state not in STATES:
        return None
    record.state = state
    if state == BLOCKED and kind in KINDS:
        record.kind = kind
    if state in (WORKING, BLOCKED) and progress and re.match(r"[0-9]{1,9}\Z", progress) and int(progress) <= 100:
        record.progress = int(progress)
    return "replace", record


class Store:
    """The reports of the programs in one terminal. A program may report multiple tasks with an ID each."""

    _PRIORITY = {BLOCKED: 5, WORKING: 4, ERROR: 3, DONE: 2, IDLE: 1}

    def __init__(self):
        self.records = {}
        # True from the first report, until the program clears its status or it's gone.
        self.active = False
        self._clock = 0

    def apply(self, operation, record):
        if operation == "clear":
            prefix = record.id + "/"
            self.records = {
                k: v for k, v in self.records.items() if record.id and k != record.id and not k.startswith(prefix)
            }
            if not record.id:
                self.active = False
        elif operation == "replace":
            self.active = True
            self._clock += 1
            record.updated = self._clock
            if record.id not in self.records and len(self.records) >= MAX_RECORDS:
                del self.records[min(self.records.values(), key=lambda r: r.updated).id]
            self.records[record.id] = record

    def program_exited(self):
        """Forgets everything but the results. Returns True if there was a program."""
        was_active = self.active
        self.records = {k: v for k, v in self.records.items() if v.state in RESULTS}
        self.active = False
        return was_active

    def reset(self):
        self.records = {}
        self.active = False

    def _app(self, id):
        while True:
            record = self.records.get(id)
            if record and record.app:
                return record.app
            if not id:
                return ""
            id = id.rpartition("/")[0]

    def summarize(self):
        """Returns the most important status. The root record (it has no ID) wins if there are several."""
        if not self.records:
            return Status()
        current = max(sorted(self.records.values(), key=lambda r: r.id), key=lambda r: self._PRIORITY[r.state])
        busy = sum(r.state in (WORKING, BLOCKED) for r in self.records.values())
        message = plain_text(current.message or "") or plain_text(current.title or "")
        return Status(current.state, current.progress if busy == 1 else None, self._app(current.id), message)


class StreamFilter:
    """Takes the status reports out of a terminal's output.

    feed() returns a list with the output (bytes) and events (tuples) in their original order:
    ("status", operation, record), ("prompt",) when a shell shows its prompt, and ("reset",).
    """

    # The shell integration mark and the reset are only noticed. The terminal needs to see them too.
    _START = re.compile(rb"\x1b\]7501;|\x1b\]133;A|\x1bc")
    _END = re.compile(rb"[\x07\x18\x1a\x1b]")
    _PREFIXES = (b"\x1b]7501;", b"\x1b]133;A")

    def __init__(self):
        self._pending = b""  # The beginning of a sequence that may turn out to be one of ours.
        self._body = None  # Not None while inside of one of our sequences.
        self._overflow = False

    def feed(self, data):
        data = self._pending + data
        self._pending = b""
        result = []
        pos = 0
        while pos < len(data):
            if self._body is not None:
                pos = self._read_body(data, pos, result)
                continue
            match = self._START.search(data, pos)
            if not match:
                end = len(data) - self._partial(data, pos)
                if end > pos:
                    result.append(data[pos:end])
                self._pending = data[end:]
                break
            kind = match.group()
            if kind == self._PREFIXES[0]:
                if match.start() > pos:
                    result.append(data[pos : match.start()])
                self._body = b""
                self._overflow = False
            else:
                result.append(data[pos : match.end()])
                result.append(("prompt",) if kind == self._PREFIXES[1] else ("reset",))
            pos = match.end()
        return result

    def flush(self):
        """Returns what was held back, for when there's nothing left to come."""
        pending, self._pending = self._pending, b""
        return pending

    @classmethod
    def _partial(cls, data, pos):
        """Returns how many bytes at the end may be the beginning of one of the sequences."""
        start = data.rfind(b"\x1b", max(pos, len(data) - 8))
        if start < 0:
            return 0
        tail = data[start:]
        return len(tail) if any(p.startswith(tail) for p in cls._PREFIXES) else 0

    def _append(self, data):
        if self._overflow or len(self._body) + len(data) > MAX_BODY:
            self._overflow = True
        else:
            self._body += data

    def _read_body(self, data, pos, result):
        match = self._END.search(data, pos)
        if not match:
            self._append(data[pos:])
            return len(data)
        self._append(data[pos : match.start()])
        end = match.end()
        if match.group() == b"\x1b":
            if end == len(data):
                # It takes one more byte to know if this is the end (ESC \) or another sequence.
                self._pending = b"\x1b"
                return end
            if data[end : end + 1] != b"\\":
                # The report is incomplete. What follows is a sequence of its own.
                self._body = None
                return match.start()
            end += 1
        elif match.group() != b"\x07":
            self._body = None
            return end
        command = None if self._overflow else parse(self._body)
        self._body = None
        if command:
            result.append(("status",) + command)
        return end


STATE_NAMES = {
    IDLE: "Ready",
    WORKING: "Working",
    BLOCKED: "Waiting for you",
    DONE: "Done",
    ERROR: "Stopped with an error",
}


def describe(status, with_progress=True):
    """Returns a text like "Working: Fixing the tests", or an empty one."""
    if status.state is None:
        return ""
    text = STATE_NAMES[status.state]
    if with_progress and status.state == WORKING and status.progress:
        text += " (%d%%)" % status.progress
    message = plain_text(status.message, 200)
    return "%s: %s" % (text, message) if message else text
