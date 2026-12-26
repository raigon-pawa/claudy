# Licensed under the MIT license.
"""Everything that Claudy draws on its own. This way it looks the same with every icon theme and at every scale."""

import math

import gi

gi.require_version("Gtk", "3.0")
from gi.repository import GLib, Gdk, Gtk  # noqa: E402

from .status import BLOCKED, DONE, ERROR, WORKING  # noqa: E402

# In each sprite a character is a pixel. The colors are below.
SPRITES = {
    "walk1": (
        "............###...",
        "...........#WWW#..",
        "...........#WKW#..",
        "...........#WWWOO.",
        "...........#WW#...",
        "...........#WW#...",
        "..#........#WW#...",
        ".#K######..#WW#...",
        ".#KKGGWWW##WWW#...",
        "..#KKGGWWWWWWW#...",
        "...#WWWWWWWWW#....",
        "....#WWWWWWW#.....",
        ".....#######......",
        "......O...O.......",
        ".....O.....O......",
        ".....OO....OO.....",
    ),
    "walk2": (
        "............###...",
        "...........#WWW#..",
        "...........#WKW#..",
        "...........#WWWOO.",
        "...........#WW#...",
        "...........#WW#...",
        "..#........#WW#...",
        ".#K######..#WW#...",
        ".#KKGGWWW##WWW#...",
        "..#KKGGWWWWWWW#...",
        "...#WWWWWWWWW#....",
        "....#WWWWWWW#.....",
        ".....#######......",
        ".......O.O........",
        ".......O.O........",
        ".......OOOO.......",
    ),
    "honk": (
        "............###...",
        "...........#WWW#OO",
        "...........#WKWOO.",
        "...........#WWW#..",
        "...........#WW#OO.",
        "...........#WW#...",
        "..#........#WW#...",
        ".#K######..#WW#...",
        ".#KKGGWWW##WWW#...",
        "..#KKGGWWWWWWW#...",
        "...#WWWWWWWWW#....",
        "....#WWWWWWW#.....",
        ".....#######......",
        "......O...O.......",
        "......O...O.......",
        "......OO..OO......",
    ),
    "happy": (
        "....##......###...",
        "...#KK#....#WWW#..",
        "...#KKW#...#WKW#..",
        "....#KWW#..#WWWOO.",
        ".....#WWG#.#WW#...",
        "......#WGG##WW#...",
        "..#....#WGG#WW#...",
        ".#K######WWWWW#...",
        ".#KKWWWWWWWWWW#...",
        "..#KKWWWWWWWWW#...",
        "...#WWWWWWWWW#....",
        "....#WWWWWWW#.....",
        ".....#######......",
        "......O...O.......",
        "......O...O.......",
        "......OO..OO......",
    ),
    "sad": (
        "..................",
        "..................",
        "..................",
        "..................",
        "..................",
        "............####..",
        "..#........#WWWW#.",
        ".#K######.#WWWKW#.",
        ".#KKGGWWW##WWWWWOO",
        "..#KKGGWWWWWW###..",
        "...#WWWWWWWWW#....",
        "....#WWWWWWW#.....",
        ".....#######......",
        "......O...O.......",
        "......O...O.......",
        "......OO..OO......",
    ),
    "sleep": (
        ".............ZZZ..",
        "...............Z..",
        "..............Z...",
        ".............ZZZ..",
        "..................",
        "..................",
        "..................",
        "......######......",
        "....##WWWWWW##....",
        "..##GGGWWWWWWW#...",
        ".#KKKGGGWW####W#..",
        ".#KKGGGWW#WWWW#...",
        "..##WWWWW#WKKWOO..",
        "...#WWWWWW####....",
        "....#########.....",
        "..................",
    ),
}

SPRITE_COLORS = {
    "#": (0x3A, 0x3A, 0x46),  # outline
    "W": (0xFF, 0xFF, 0xFF),
    "G": (0xCD, 0xD4, 0xE0),  # shadow
    "K": (0x1E, 0x1E, 0x24),  # wing tips and eyes
    "O": (0xFF, 0x96, 0x32),  # beak and feet
    "Z": (0x8A, 0x8A, 0x96),
}
SPRITE_WIDTH, SPRITE_HEIGHT = 18, 16


def animations_enabled():
    return Gtk.Settings.get_default().get_property("gtk-enable-animations")


def _rounded(cr, x, y, w, h, r):
    cr.new_sub_path()
    cr.arc(x + w - r, y + r, r, -math.pi / 2, 0)
    cr.arc(x + w - r, y + h - r, r, 0, math.pi / 2)
    cr.arc(x + r, y + h - r, r, math.pi / 2, math.pi)
    cr.arc(x + r, y + r, r, math.pi, 3 * math.pi / 2)
    cr.close_path()


def _lines(cr, *points):
    cr.move_to(*points[0])
    for point in points[1:]:
        cr.line_to(*point)
    cr.stroke()


class Icon(Gtk.DrawingArea):
    """A small icon in the color of the surrounding text. The size is that of a 16x16 grid."""

    def __init__(self, kind, size=16, **properties):
        super().__init__(**properties)
        self._kind = kind
        self._angle = 0
        self._timer = 0
        self.set_size_request(size, size)
        self.set_valign(Gtk.Align.CENTER)
        self.connect("draw", self._draw)
        self.connect("map", self._update_timer)
        self.connect("unmap", self._update_timer)
        self.connect("destroy", lambda *_: self._stop())
        self.get_style_context().add_class("claudy-icon")
        self._set_class(kind)

    @property
    def kind(self):
        return self._kind

    def set_kind(self, kind):
        if kind != self._kind:
            self.get_style_context().remove_class("icon-" + self._kind)
            self._kind = kind
            self._set_class(kind)
            self._update_timer()
            self.queue_draw()

    def _set_class(self, kind):
        self.get_style_context().add_class("icon-" + kind)

    def _stop(self):
        if self._timer:
            GLib.source_remove(self._timer)
            self._timer = 0

    def _update_timer(self, *_):
        if self._kind == WORKING and self.get_mapped() and animations_enabled():
            if not self._timer:
                self._timer = GLib.timeout_add(80, self._tick)
        else:
            self._stop()

    def _tick(self):
        self._angle = (self._angle + 0.6) % (2 * math.pi)
        self.queue_draw()
        return True

    def _draw(self, _, cr):
        width, height = self.get_allocated_width(), self.get_allocated_height()
        scale = min(width, height) / 16
        cr.translate((width - 16 * scale) / 2, (height - 16 * scale) / 2)
        cr.scale(scale, scale)
        context = self.get_style_context()
        color = context.get_color(context.get_state())
        cr.set_source_rgba(color.red, color.green, color.blue, color.alpha)
        cr.set_line_width(1.3)
        cr.set_line_cap(1)
        cr.set_line_join(1)
        getattr(self, "_draw_" + self._kind)(cr)
        return False

    def _draw_none(self, cr):
        pass

    def _draw_folder(self, cr):
        _lines(cr, (1.8, 12.8), (1.8, 3.4), (6, 3.4), (7.6, 5.2), (14.2, 5.2), (14.2, 12.8), (1.8, 12.8))

    def _draw_branch(self, cr):
        for x, y in ((4.5, 3.5), (4.5, 12.5), (11.5, 5)):
            cr.new_sub_path()
            cr.arc(x, y, 1.6, 0, 2 * math.pi)
            cr.stroke()
        _lines(cr, (4.5, 5.1), (4.5, 10.9))
        cr.move_to(11.5, 6.6)
        cr.curve_to(11.5, 9.5, 5, 8, 4.6, 10.8)
        cr.stroke()

    def _draw_plus(self, cr):
        _lines(cr, (8, 3), (8, 13))
        _lines(cr, (3, 8), (13, 8))

    def _draw_close(self, cr):
        _lines(cr, (4.2, 4.2), (11.8, 11.8))
        _lines(cr, (11.8, 4.2), (4.2, 11.8))

    def _draw_menu(self, cr):
        for y in (4, 8, 12):
            _lines(cr, (3, y), (13, y))

    def _draw_shell(self, cr):
        _rounded(cr, 1.5, 2.5, 13, 11, 2)
        cr.stroke()
        _lines(cr, (4.5, 5.8), (6.8, 8), (4.5, 10.2))
        _lines(cr, (8.4, 10.4), (11.4, 10.4))

    def _bubble(self, cr, remote):
        cr.set_source_rgb(*((0.25, 0.50, 0.95) if remote else (0.85, 0.44, 0.33)))
        _rounded(cr, 1, 1.5, 14, 11, 2.6)
        cr.fill()
        cr.move_to(3.5, 12)
        cr.line_to(3.5, 15.2)
        cr.line_to(7.5, 12)
        cr.close_path()
        cr.fill()
        cr.set_source_rgb(1, 1, 1)
        cr.set_line_width(1.5)
        _lines(cr, (4, 4.8), (6.4, 7), (4, 9.2))
        if remote:
            cr.arc(8.6, 9.2, 0.6, 0, 2 * math.pi)
            cr.fill()
            for radius in (2.4, 4.4):
                cr.arc(8.6, 9.2, radius, -math.pi / 2, 0)
                cr.stroke()
        else:
            _lines(cr, (8.2, 9.4), (12, 9.4))

    def _draw_claude(self, cr):
        self._bubble(cr, False)

    def _draw_remote(self, cr):
        self._bubble(cr, True)

    def _draw_idle(self, cr):
        cr.arc(8, 8, 2, 0, 2 * math.pi)
        cr.fill()

    def _draw_working(self, cr):
        cr.set_line_width(2)
        cr.arc(8, 8, 5.2, self._angle, self._angle + 1.4 * math.pi)
        cr.stroke()

    def _disc(self, cr):
        cr.arc(8, 8, 7, 0, 2 * math.pi)
        cr.fill()
        cr.set_source_rgb(0.1, 0.08, 0.07)
        cr.set_line_width(1.8)

    def _draw_blocked(self, cr):
        self._disc(cr)
        _lines(cr, (8, 4), (8, 8.8))
        cr.arc(8, 11.8, 1.1, 0, 2 * math.pi)
        cr.fill()

    def _draw_done(self, cr):
        self._disc(cr)
        _lines(cr, (4.8, 8.3), (7.1, 10.6), (11.3, 5.8))

    def _draw_error(self, cr):
        self._disc(cr)
        _lines(cr, (5.4, 5.4), (10.6, 10.6))
        _lines(cr, (10.6, 5.4), (5.4, 10.6))


class Goose(Gtk.DrawingArea):
    """Walks while Claude works, honks when Claude needs the user and naps the rest of the time."""

    TEXTS = {
        BLOCKED: "Honk! Claude is waiting for you.",
        ERROR: "The goose is sad. Claude ran into a problem.",
        WORKING: "The goose is on the move. Claude is working.",
        DONE: "The goose is happy. Claude is done.",
        None: "The goose is asleep. Claude has nothing to do.",
    }

    def __init__(self):
        super().__init__()
        self._mood = None
        self._frame = 0
        self._honks = 0
        self._timer = 0
        self.pose = "sleep"
        self._hop = False
        self.set_size_request(SPRITE_WIDTH, SPRITE_HEIGHT + 2)
        self.set_valign(Gtk.Align.CENTER)
        self.connect("draw", self._draw)
        self.connect("map", lambda *_: self._animate())
        self.connect("unmap", lambda *_: self._stop())

    @property
    def mood(self):
        return self._mood

    def set_mood(self, mood):
        mood = mood if mood in self.TEXTS else None
        if mood != self._mood:
            self._mood = mood
            self._animate()

    def honk(self):
        self._frame = 1
        self._honks = 4
        self._animate()

    def _stop(self):
        if self._timer:
            GLib.source_remove(self._timer)
            self._timer = 0

    def _tick(self):
        self._frame += 1
        self._honks = max(0, self._honks - 1)
        self._animate()
        return bool(self._timer)

    def _animate(self):
        second = self._frame % 2 == 1
        moving = True
        self._hop = False
        if self._honks or self._mood == BLOCKED:
            self.pose = "honk" if second else "walk2"
            self._hop = second
        elif self._mood == WORKING:
            self.pose = "walk2" if second else "walk1"
        else:
            moving = False
            self.pose = {DONE: "happy", ERROR: "sad"}.get(self._mood, "sleep")

        if moving and not animations_enabled():
            moving = False
            self._honks = 0
            self._hop = False
            self.pose = "honk" if self._mood == BLOCKED else "walk1"

        if not moving or not self.get_mapped():
            self._stop()
        elif not self._timer:
            self._timer = GLib.timeout_add(450, self._tick)
        self.queue_draw()

    def _draw(self, _, cr):
        cr.set_antialias(1)  # cairo.ANTIALIAS_NONE: Otherwise there'd be thin gaps between the pixels.
        cr.translate(0, 0 if self._hop else 2)
        rows = SPRITES[self.pose]
        for character, (red, green, blue) in SPRITE_COLORS.items():
            cr.set_source_rgb(red / 255, green / 255, blue / 255)
            for y, row in enumerate(rows):
                for x, pixel in enumerate(row):
                    if pixel == character:
                        cr.rectangle(x, y, 1, 1)
            cr.fill()
        return False


def rgba(text):
    color = Gdk.RGBA()
    color.parse(text)
    return color
