# Licensed under the MIT license.
"""Finds out whether there's a Claude Code running in a terminal, and which session it has open.

Claude Code keeps a small file for each of its running processes. These are internal to Claude Code and
may change at any time. Without them we still know that it's running, but nothing else.
"""

import json
import os
from collections import namedtuple

from . import host
from .sessions import config_folder, is_guid

MAX_FILE = 64 * 1024
MAX_DESCENDANTS = 256

Info = namedtuple("Info", "running remote session_id directory")
NOTHING = Info(False, False, "", "")


def _boot_time():
    for line in host.read_file("/proc/stat", 1 << 20).splitlines():
        if line.startswith(b"btime "):
            return int(line.split()[1])
    return 0


def _parse(data):
    """Returns (ID, (name, parent, start time in clock ticks)), or None."""
    # The name is in parentheses and may contain anything, including parentheses.
    start, end = data.find(b"("), data.rfind(b")")
    fields = data[end + 2 :].split()
    if start < 0 or end < 0 or len(fields) < 20:
        return None
    return int(data[:start]), (data[start + 1 : end].decode("utf-8", "replace"), int(fields[1]), int(fields[19]))


def snapshot():
    """Returns all processes that we can see as {pid: (name, parent, start time)}."""
    return dict(filter(None, map(_parse, host.read_stats())))


def is_remote_control(arguments):
    """Returns true if this is how "claude rc" is called."""
    return len(arguments) > 1 and arguments[1] in ("remote-control", "rc")


def _read_file(pid, started):
    """Reads the file that Claude Code keeps for the given process. Returns None if there's none."""
    config = config_folder()
    if not config:
        return None
    path = os.path.join(config, "sessions", "%d.json" % pid)
    try:
        info = os.stat(path)
        # It may be a leftover of an earlier process with the same ID.
        if not 0 < info.st_size <= MAX_FILE or info.st_mtime < started - 2:
            return None
        with open(path, "rb") as file:
            item = json.loads(file.read(MAX_FILE))
    except (OSError, ValueError, RecursionError):
        return None
    return item if isinstance(item, dict) else None


def _inspect(pid, name, started):
    is_claude = name == "claude"
    # This is what it runs in if it was installed with a package manager.
    if not is_claude and name not in ("node", "bun", "MainThread"):
        return None
    item = _read_file(pid, started)
    if item is None and not is_claude:
        return None
    item = item or {}

    session_id = item.get("sessionId")
    session_id = session_id if is_guid(session_id) else ""
    directory = item.get("cwd") if session_id else ""
    remote = bool(item.get("bridgeSessionId"))
    if not remote:
        arguments = [a.decode("utf-8", "replace") for a in host.read_file("/proc/%d/cmdline" % pid, MAX_FILE).split(b"\0")]
        if arguments and os.path.basename(arguments[0]) in ("node", "bun"):
            arguments = arguments[1:]
        remote = is_remote_control(arguments)
    return Info(True, remote, session_id, directory if isinstance(directory, str) else "")


def find(pids):
    """Looks for Claude Code in each of the given processes and their descendants. Don't call it on the UI thread."""
    processes = snapshot()
    children = {}
    for pid, (_, parent, _) in processes.items():
        children.setdefault(parent, []).append(pid)
    boot = _boot_time()
    ticks = os.sysconf("SC_CLK_TCK")

    result = []
    for root in pids:
        info = None
        # This goes level by level and stops at the first match, because Claude Code also starts copies of itself.
        queue = [root] if root in processes else []
        for pid in queue:
            name, _, start = processes[pid]
            info = _inspect(pid, name, boot + start / ticks)
            if info or len(queue) > MAX_DESCENDANTS:
                break
            queue.extend(children.get(pid, ()))
        result.append(info or NOTHING)
    return result


def directory_of(pid):
    """Returns the current folder of a process, or an empty string."""
    path = host.read_link("/proc/%d/cwd" % pid) if pid else ""
    # That's what Linux appends if the folder is gone.
    return "" if path.endswith(" (deleted)") and not os.path.isdir(path) else path


def foreground_of(pid):
    """Returns the process that currently has the terminal of the given one, or 0."""
    data = host.read_file("/proc/%d/stat" % pid, 4096) if pid else b""
    fields = data[data.rfind(b")") + 2 :].split()
    return max(0, int(fields[5])) if len(fields) > 5 else 0
