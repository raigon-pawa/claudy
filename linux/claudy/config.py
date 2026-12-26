# Licensed under the MIT license.
"""Claudy's settings and colors."""

import json
import os

CONFIG_FOLDER = os.path.join(
    os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config"), "claudy"
)
SETTINGS_FILE = os.path.join(CONFIG_FOLDER, "settings.json")

# The name of each setting, its default and the values that it can have (or its type).
SETTINGS = {
    "theme": ("dark", ("dark", "light", "system")),
    "font": ("", str),
    "fontSize": (12, (6, 48)),
    "scrollback": (10000, (0, 1000000)),
    "cursorShape": ("bar", ("bar", "block", "underline")),
    "cursorBlink": (True, bool),
    "copyOnSelect": (False, bool),
    "bell": (False, bool),
    "shell": ("", str),
    "claudeCommand": ("", str),
    "startWithClaude": (False, bool),
    "showStatusBar": (True, bool),
    "showClaudeSidebar": (False, bool),
    "claudeNotifications": ("desktop", ("none", "urgent", "desktop")),
    "claudeRequestTitles": (True, bool),
    "showBuddy": (True, bool),
}

FONTS = ("Cascadia Mono", "Cascadia Code", "JetBrains Mono", "Fira Code", "Ubuntu Mono", "DejaVu Sans Mono")

DARK = {
    "background": "#1E1A17",
    "foreground": "#EAE2D8",
    "cursor": "#F08A70",
    "selection": "#6B4A3E",
    "bar": "#2B2521",
    "panel": "#26211D",
    "line": "#3A322C",
    "hover": "#3A322C",
    "dim": "#A79B8F",
    "accent": "#FF7A59",
    "working": "#86AEDB",
    "blocked": "#F3B72E",
    "done": "#7CC46A",
    "error": "#F0705F",
    "palette": (
        "#332C27 #EE7C6B #9CBF6E #E0B062 #86AEDB #C99BD2 #74BFB2 #D3C9BD "
        "#9A8E82 #FF9A85 #B6D889 #F3C97F #A6C8F0 #DEB6E6 #93D8CB #FBF6EF"
    ),
}

LIGHT = {
    "background": "#FAF5EE",
    "foreground": "#3A322C",
    "cursor": "#C4513A",
    "selection": "#F0CDBE",
    "bar": "#EDE4D9",
    "panel": "#F3ECE2",
    "line": "#D9CDBF",
    "hover": "#DFD4C6",
    "dim": "#71665B",
    "accent": "#B8452C",
    "working": "#2F639E",
    "blocked": "#A86A00",
    "done": "#3F7A1F",
    "error": "#B23A2C",
    "palette": (
        "#3A322C #B23A2C #4B6B1F #85590A #2F639E #87469A #1D6B62 #71665B "
        "#7A6E63 #A8321F #3F6215 #744C00 #225490 #763689 #0F5C54 #FFFDFA"
    ),
}


def _is_valid(value, allowed):
    if allowed is bool or allowed is str:
        return isinstance(value, allowed)
    if isinstance(allowed[0], int):
        return isinstance(value, (int, float)) and not isinstance(value, bool) and allowed[0] <= value <= allowed[1]
    return isinstance(value, str) and value in allowed


class Config:
    def __init__(self, path=SETTINGS_FILE):
        self.path = path
        self.error = ""
        self._file = {}
        self.shortcuts = {}
        self.load()

    def load(self):
        """Reads the settings. If the file can't be read, then the previous ones are kept."""
        self.error = ""
        try:
            with open(self.path, encoding="utf-8") as file:
                data = json.load(file)
            if not isinstance(data, dict):
                raise ValueError("it has to be an object")
        except FileNotFoundError:
            data = {}
        except (OSError, ValueError, RecursionError) as error:
            self.error = "Couldn't read %s: %s" % (self.path, error)
            return
        self._file = data

        invalid = [n for n, (_, allowed) in SETTINGS.items() if n in data and not _is_valid(data[n], allowed)]
        shortcuts = data.get("shortcuts", {})
        self.shortcuts = {}
        if isinstance(shortcuts, dict):
            for name, keys in shortcuts.items():
                keys = [keys] if isinstance(keys, str) else keys
                if keys is None:
                    keys = []
                if isinstance(keys, list) and all(isinstance(k, str) for k in keys):
                    self.shortcuts[name] = keys
                else:
                    invalid.append("shortcuts." + name)
        else:
            invalid.append("shortcuts")
        if invalid:
            self.error = "These settings have an invalid value: " + ", ".join(invalid)

    def __getitem__(self, name):
        default, allowed = SETTINGS[name]
        value = self._file.get(name, default)
        return value if _is_valid(value, allowed) else default

    def set(self, name, value):
        """Changes a setting. This keeps everything else that's in the file."""
        if self[name] == value and name in self._file:
            return
        self._file[name] = value
        self._save()

    def _save(self):
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        # The file may be a link into someone's dotfiles.
        path = os.path.realpath(self.path)
        temporary = path + ".new"
        with open(temporary, "w", encoding="utf-8") as file:
            json.dump(self._file, file, indent=4, ensure_ascii=False)
            file.write("\n")
        os.replace(temporary, path)
