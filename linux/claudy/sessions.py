# Licensed under the MIT license.
"""Lists the Claude Code sessions that were started in a folder.

Claude Code stores each of them as a JSONL file. The location of these files is documented, but their
contents are not and may change at any time. That's why the title is optional.

NOTE: These files contain the user's conversations. Never log, cache or otherwise persist any of it.
"""

import json
import os
import re
import stat

from .status import plain_text

MAX_SESSIONS = 15
# These files can be huge. Claude Code repeats the title every now and then, so it's usually
# found at the end. The first prompt is at the beginning.
MAX_HEAD = 16 * 1024
MAX_TAIL = 48 * 1024
# Claude Code shortens longer folder names and then appends a hash of the full path.
MAX_PROJECT_NAME = 200

_GUID = re.compile(r"[0-9a-fA-F]{8}(?:-[0-9a-fA-F]{4}){3}-[0-9a-fA-F]{12}\Z")


def is_guid(text):
    return isinstance(text, str) and bool(_GUID.match(text))


def to_label(text, max_length=120):
    """Turns untrusted text into a single line of plain text with a limited length."""
    if not isinstance(text, str):
        return ""
    # The spaces come first, because the line breaks among them would be removed as well.
    text = plain_text(" ".join(text.replace("\ufeff", "").split()))
    return plain_text(" ".join(text.split()), max_length)


def config_folder():
    """Claude Code's own folder, or None."""
    folder = os.environ.get("CLAUDE_CONFIG_DIR")
    if folder:
        return folder if os.path.isabs(folder) else None
    home = os.path.expanduser("~")
    return os.path.join(home, ".claude") if os.path.isabs(home) else None


def _project_folder(directory):
    config = config_folder()
    if not config or not directory:
        return None
    directory = directory.rstrip("/") or "/"
    projects = os.path.join(config, "projects")

    # Claude Code is written in JavaScript, where characters outside of the BMP count as two.
    name = "".join(
        ch if ch.isascii() and ch.isalnum() else "-" * (2 if ord(ch) > 0xFFFF else 1) for ch in directory
    )
    if len(name) <= MAX_PROJECT_NAME:
        return os.path.join(projects, name)

    # We don't know the hash, so we can only use this if there's no ambiguity.
    prefix = name[:MAX_PROJECT_NAME] + "-"
    matches = [entry for entry in os.listdir(projects) if entry.startswith(prefix)]
    return os.path.join(projects, matches[0]) if len(matches) == 1 else None


def _prompt(item):
    """The content of a message is either a string or a list of blocks."""
    message = item.get("message")
    content = message.get("content") if isinstance(message, dict) else None
    if isinstance(content, list):
        for block in content:
            if isinstance(block, dict) and block.get("type") == "text":
                return block.get("text")
        return None
    return content


def _parse(data, is_head, found):
    for line in data.split(b"\n"):
        wants_prompt = is_head and not found.get("first")
        # Most lines are of no interest. This saves us from having to parse them.
        if not (
            b'"custom-title"' in line
            or b'"ai-title"' in line
            or b'"last-prompt"' in line
            or (wants_prompt and b'"user"' in line)
        ):
            continue
        try:
            item = json.loads(line)
        except (ValueError, RecursionError):
            continue  # The first and the last line may be incomplete.
        if not isinstance(item, dict):
            continue
        kind = item.get("type")
        if kind == "custom-title":
            found["custom"] = to_label(item.get("customTitle"))  # Empty, if the user removed the title.
        elif kind == "ai-title":
            found["generated"] = to_label(item.get("aiTitle"))
        elif kind == "last-prompt":
            found["last"] = to_label(item.get("lastPrompt"))
        elif kind == "user" and wants_prompt and item.get("isMeta") is not True and item.get("isSidechain") is not True:
            # Slash commands and the like are wrapped in tags. They don't make for a good title.
            prompt = to_label(_prompt(item))
            if not prompt.startswith("<"):
                found["first"] = prompt


def _read_title(path):
    found = {}
    try:
        # A pipe would block us forever.
        fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_CLOEXEC)
    except OSError:
        return ""
    with os.fdopen(fd, "rb") as file:
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode):
            return ""
        if info.st_size <= MAX_HEAD + MAX_TAIL:
            _parse(file.read(MAX_HEAD + MAX_TAIL), True, found)
        else:
            _parse(file.read(MAX_HEAD), True, found)
            file.seek(info.st_size - MAX_TAIL)
            _parse(file.read(MAX_TAIL), False, found)
    return found.get("custom") or found.get("generated") or found.get("first") or found.get("last") or ""


def load_title(directory, session_id):
    """Returns the title of a session, or its first prompt. This reads a file. It never raises."""
    try:
        folder = _project_folder(directory)
        if folder and is_guid(session_id):
            return _read_title(os.path.join(folder, session_id + ".jsonl"))
    except (OSError, ValueError):
        pass
    return ""


def load(directory):
    """Returns the most recent sessions as (id, title, time), newest first. This reads files. It never raises."""
    found = []
    try:
        folder = _project_folder(directory)
        if not folder:
            return []
        with os.scandir(folder) as entries:
            for entry in entries:
                name, extension = os.path.splitext(entry.name)
                if extension == ".jsonl" and is_guid(name):
                    try:
                        info = entry.stat()
                    except OSError:
                        continue
                    if stat.S_ISREG(info.st_mode) and info.st_size:
                        found.append((info.st_mtime, name))
    except (OSError, ValueError):
        return []

    result = []
    for time, name in sorted(found, reverse=True)[:MAX_SESSIONS]:
        try:
            title = _read_title(os.path.join(folder, name + ".jsonl"))
        except (OSError, ValueError):
            title = ""
        result.append((name, title, time))
    return result
