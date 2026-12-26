# Licensed under the MIT license.
"""Reads the current Git branch without starting Git."""

import os
import re

MAX_BRANCH = 256


def _first_line(path):
    try:
        with open(path, "rb") as file:
            return file.read(2048).split(b"\n")[0].decode("utf-8", "replace").strip()
    except OSError:
        return ""


def _from_head(head):
    if head.startswith("ref:"):
        ref = head[4:].strip()
        if ref.startswith("refs/heads/"):
            ref = ref[len("refs/heads/") :]
        # Repositories in the reftable format only have this placeholder in HEAD.
        return "" if ref == ".invalid" else ref[:MAX_BRANCH]
    # No branch is checked out, but a commit.
    return head[:7] if re.match(r"[0-9a-f]{7}", head) else ""


def read_branch(directory):
    """Returns the branch, the short commit if there's none, or an empty string. This reads files."""
    if not os.path.isabs(directory):
        return ""
    current = os.path.realpath(directory)
    while True:
        git = os.path.join(current, ".git")
        # Worktrees and submodules have a file here that points at the real directory.
        if os.path.isfile(git):
            line = _first_line(git)
            if not line.startswith("gitdir:"):
                return ""
            git = os.path.join(current, line[len("gitdir:") :].strip())
        head = os.path.join(git, "HEAD")
        if os.path.isfile(head):
            return _from_head(_first_line(head))
        parent = os.path.dirname(current)
        if parent == current:
            return ""
        current = parent
