# Licensed under the MIT license.
"""The style sheet. It covers all of Claudy's own widgets, so that they don't depend on the desktop's theme."""

from string import Template

_CSS = Template(
    """
.claudy-window, .claudy-window.background { background-color: $background; color: $foreground; }
.claudy-window decoration { border-radius: 9px 9px 0 0; }
.claudy-titlebar, .claudy-titlebar:backdrop {
    background: $bar; color: $foreground; border: none; box-shadow: none; padding: 0; min-height: 38px;
    border-radius: 8px 8px 0 0;
}
.maximized .claudy-titlebar, .fullscreen .claudy-titlebar, .tiled .claudy-titlebar { border-radius: 0; }
.claudy-controls, .claudy-controls:backdrop {
    background: none; border: none; box-shadow: none; padding: 0 4px; min-height: 38px; color: $foreground;
}
.claudy-tab { border-radius: 8px 8px 0 0; color: $dim; }
.claudy-tab:hover { background: $hover; }
.claudy-tab.active { background: $background; color: $foreground; }
.claudy-tab.waiting label { color: $blocked; }

.claudy-button {
    background: none; border: 1px solid transparent; box-shadow: none; text-shadow: none; outline-offset: -3px;
    color: $foreground; padding: 4px 7px; margin: 0; min-height: 0; min-width: 0; border-radius: 6px; -gtk-icon-shadow: none;
}
.claudy-button:hover, .claudy-button:checked { background: $hover; }
.claudy-button:active { background: $line; }
.claudy-tab .claudy-button { padding: 2px; border-radius: 4px; }
.claudy-button.filled { background: $line; padding: 6px 10px; }
.claudy-button.filled:hover { background: $selection; }

.claudy-pane { border: 1px solid $background; background-color: $background; }
.split .claudy-pane { border-color: $line; }
.split .claudy-pane.active { border-color: $accent; }
.claudy-pane vte-terminal { padding: 6px 4px 6px 8px; }
.claudy-pane scrollbar { background: $background; border: none; }
.claudy-pane scrollbar slider { background: alpha($dim, .4); min-width: 4px; margin: 2px; border: none; border-radius: 4px; }
.claudy-pane scrollbar slider:hover, .claudy-pane scrollbar slider:active { background: $dim; }
.claudy-pane scrollbar slider:disabled { background: none; }
paned > separator { background: $background; background-image: none; min-width: 3px; min-height: 3px; }

.claudy-status { background: $bar; color: $foreground; padding: 0 8px; min-height: 26px; font-size: 90%; }
.claudy-status .claudy-button { padding: 1px 8px; border-radius: 4px; }
.claudy-status .waiting { font-weight: bold; }

.claudy-sidebar { background: $panel; color: $foreground; border-left: 1px solid $line; }
.claudy-sidebar .title { font-weight: bold; }
.claudy-sidebar .heading { color: $dim; font-size: 90%; font-weight: bold; padding: 14px 12px 4px 12px; }
.claudy-sidebar .hint { color: $dim; font-size: 90%; padding: 2px 12px; }
.claudy-dim { color: $dim; font-size: 90%; }

.claudy-list, .claudy-list row { background: none; color: $foreground; }
.claudy-list row { padding: 5px 12px; border-radius: 0; outline-offset: -2px; }
.claudy-list row:hover { background: $hover; }
.claudy-list row:selected { background: $selection; color: $foreground; }
.claudy-list row.current { box-shadow: inset 3px 0 $accent; }

.claudy-popup { background: $panel; border: 1px solid $line; border-radius: 10px; box-shadow: 0 6px 24px rgba(0,0,0,.45); }
.claudy-popup entry, .claudy-search entry {
    background: $background; color: $foreground; border: 1px solid $line; box-shadow: none; border-radius: 6px;
    caret-color: $foreground;
}
.claudy-popup entry:focus, .claudy-search entry:focus { border-color: $accent; }
.claudy-search { background: $panel; border: 1px solid $line; border-top: none; border-radius: 0 0 8px 8px; padding: 6px; }
.claudy-message { background: $selection; color: $foreground; padding: 6px 12px; }

.icon-working { color: $working; }
.icon-blocked { color: $blocked; }
.icon-done { color: $done; }
.icon-error { color: $error; }
.icon-idle { color: $dim; }
"""
)


def build(colors):
    return _CSS.substitute(colors).encode("utf-8")
