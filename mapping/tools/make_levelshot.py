#!/usr/bin/env python3
"""make_levelshot.py - generate map levelshots (menu thumbnails) as TGAs.

Quake 3 shows levelshots/<mapname>.tga in the map selection menu and while
the map loads (q3_ui ui_startserver.c, cgame cg_info.c). The images here
are drawn procedurally and written as uncompressed 24-bit TGAs - no image
libraries, no fonts, no third-party art:

  box2guns.tga          a watermelon slice
  peace_sd_starter.tga  an overhead plan of the map, drawn from mapgen.py's
                        own brushes and entities (attackers left, defenders
                        right, sites A and B, the spawns and the ladder)
  dm_outpost.tga        the same kind of plan (spawns white, guns gold,
                        health green, armour orange)

    python3 make_levelshot.py [output_dir] [--check]

--check draws them all in memory and compares them with the files in
output_dir instead of writing (exit 1 on a difference). Only integers and
IEEE +, -, *, / on floats are used (no sqrt or hypot), so each is the same
bytes on every platform and Python version.
"""

import os
import struct
import sys
from pathlib import Path

W, H = 512, 384

# colours as (r, g, b)
BG = (24, 26, 34)
RIND_DARK = (26, 115, 42)
RIND_LIGHT = (176, 222, 150)
FLESH = (226, 58, 72)
SEED = (32, 22, 22)

CX, CY = W // 2, 96          # centre of the slice's flat (top) edge
R = 250                      # slice radius
RIND_OUTER = 16              # dark rind thickness
RIND_INNER = 14             # light rind thickness

# seed centres, relative to (CX, CY), all below the flat edge
SEEDS = [(-150, 70), (-86, 50), (-20, 64), (52, 50), (120, 72),
         (-118, 140), (-44, 126), (32, 132), (104, 140), (-6, 190)]
SEED_A, SEED_B = 5, 8        # seed half-axes (x, y)


def _seed_pixel(dx, dy):
    """True if (dx, dy) relative to slice centre lands inside a seed."""
    for sx, sy in SEEDS:
        ex = (dx - sx) / SEED_A
        ey = (dy - sy) / SEED_B
        if ex * ex + ey * ey <= 1.0:
            return True
    return False


def watermelon(w, h):
    """Return a top-to-bottom, row-major list of (r, g, b) pixels."""
    px = []
    for y in range(h):
        for x in range(w):
            dx = x - CX
            dy = y - CY
            if dy < 0:
                px.append(BG)
                continue
            # squared distances in integers: math.hypot is not correctly
            # rounded before Python 3.10, and 3.8 put the few pixels exactly
            # on a ring (3-4-5 triangles) on the wrong side of it
            d2 = dx * dx + dy * dy
            if d2 > R * R:
                px.append(BG)
            elif d2 >= (R - RIND_OUTER) ** 2:
                px.append(RIND_DARK)
            elif d2 >= (R - RIND_OUTER - RIND_INNER) ** 2:
                px.append(RIND_LIGHT)
            elif _seed_pixel(dx, dy):
                px.append(SEED)
            else:
                px.append(FLESH)
    return px


# ---------------------------------------------------------------------------
# peace_sd_starter: an overhead plan
# ---------------------------------------------------------------------------
# 5 x 7 glyphs, one string of five '#'/'.' per row
FONT = {
    "A": [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    "B": ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    "C": [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],
    "D": ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    "E": ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    "F": ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    "I": [".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."],
    "K": ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    "L": ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    "N": ["#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#", "#...#"],
    "O": [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "P": ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    "R": ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    "S": [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    "T": ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    "U": ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    "Y": ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    "&": [".##..", "#..#.", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"],
    " ": [".....", ".....", ".....", ".....", ".....", ".....", "....."],
}

PLAN_BG = (16, 21, 28)
PLAN_GRID = (22, 29, 38)
PLAN_FLOOR = (44, 51, 58)
PLAN_FLOOR_GRID = (51, 59, 67)
PLAN_CRATE = (146, 112, 66)
PLAN_LADDER = (236, 204, 64)
PLAN_SITE = {0: (247, 140, 31), 1: (38, 191, 217)}     # peace_sd's A and B
PLAN_ATTACK = (224, 64, 56)
PLAN_DEFEND = (64, 120, 236)
PLAN_TEXT = (196, 202, 210)
PLAN_SPAWN = (226, 228, 232)
PLAN_ITEMS = (("weapon_", (236, 204, 64)), ("item_health", (96, 204, 96)),
              ("item_armor", (232, 128, 48)))


class Canvas(object):
    """A w x h RGB image, row 0 at the top, integer drawing only."""

    def __init__(self, w, h, color):
        self.w, self.h = w, h
        self.px = bytearray(bytes(color) * (w * h))

    def blend(self, x, y, color, alpha):
        """alpha 0..256 over what is there"""
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            for c in range(3):
                self.px[i + c] = (color[c] * alpha + self.px[i + c] * (256 - alpha)) >> 8

    def rect(self, x0, y0, x1, y1, color, alpha=256):
        """fill [x0, x1) x [y0, y1)"""
        x0, x1 = max(0, x0), min(self.w, x1)
        y0, y1 = max(0, y0), min(self.h, y1)
        if x0 >= x1:
            return
        if alpha >= 256:
            row = bytes(color) * (x1 - x0)
            for y in range(y0, y1):
                i = (y * self.w + x0) * 3
                self.px[i:i + len(row)] = row
            return
        for y in range(y0, y1):
            for x in range(x0, x1):
                self.blend(x, y, color, alpha)

    def frame(self, x0, y0, x1, y1, color, alpha=256):
        self.rect(x0, y0, x1, y0 + 1, color, alpha)
        self.rect(x0, y1 - 1, x1, y1, color, alpha)
        self.rect(x0, y0 + 1, x0 + 1, y1 - 1, color, alpha)
        self.rect(x1 - 1, y0 + 1, x1, y1 - 1, color, alpha)

    def disc(self, cx4, cy4, r4, color, alpha=256):
        """a disc, centre and radius in quarter pixels, its edge smoothed
        from 4 x 4 samples a pixel"""
        x0, x1 = (cx4 - r4) // 4 - 1, (cx4 + r4) // 4 + 2
        y0, y1 = (cy4 - r4) // 4 - 1, (cy4 + r4) // 4 + 2
        rr = r4 * r4
        for y in range(y0, y1):
            for x in range(x0, x1):
                n = 0
                for sy in range(4):
                    dy = y * 4 + sy - cy4 + 0
                    for sx in range(4):
                        dx = x * 4 + sx - cx4
                        if dx * dx + dy * dy <= rr:
                            n += 1
                if n:
                    self.blend(x, y, color, alpha * n // 16)

    def text(self, x, y, s, scale, color):
        for ch in s:
            glyph = FONT[ch]
            for gy, row in enumerate(glyph):
                for gx, bit in enumerate(row):
                    if bit == "#":
                        self.rect(x + gx * scale, y + gy * scale,
                                  x + (gx + 1) * scale, y + (gy + 1) * scale, color)
            x += 6 * scale

    def pixels(self):
        p = self.px
        return [(p[i], p[i + 1], p[i + 2]) for i in range(0, len(p), 3)]


def _text_width(s, scale):
    return (6 * len(s) - 1) * scale


def _shade(color, top, height):
    """brighter for taller brushes: 70% at the floor to 115% at the top"""
    f = 179 + top * 115 // height
    return tuple(min(255, c * f // 256) for c in color)


def map_plan(build, title, w=W, h=H):
    """An overhead plan of a mapgen.py map, as a top-to-bottom list of
    (r, g, b). North is to the right and east is down: on an S&D map the
    attackers come in from the left and the defenders hold the right. The
    scale is the largest k / 16 pixels a unit that fits the map in the image
    with room for the labels."""
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import mapgen
    m = getattr(mapgen, build)()

    brushes = [b for b in m.world_brushes if isinstance(b, mapgen.Brush)]
    top = max(b.maxs[2] for b in brushes)
    floor = [b for b in brushes if b.maxs[2] <= 0]
    fx0 = min(b.mins[0] for b in floor)
    fx1 = max(b.maxs[0] for b in floor)
    fy0 = min(b.mins[1] for b in floor)
    fy1 = max(b.maxs[1] for b in floor)
    num, den = 1, 16
    for k in range(16, 0, -1):
        if int(fy1 - fy0) * k // 16 <= w - 128 and int(fx1 - fx0) * k // 16 <= h - 42:
            num = k
            break

    def px(v):
        return int(v) * num // den

    def to_image(x, y):
        return w // 2 + px(y), h // 2 + px(x)

    img = Canvas(w, h, PLAN_BG)
    for gx in range(w // 2 % 12, w, 12):
        img.rect(gx, 0, gx + 1, h, PLAN_GRID)
    for gy in range(h // 2 % 12, h, 12):
        img.rect(0, gy, w, gy + 1, PLAN_GRID)

    ix0, iy0 = to_image(fx0, fy0)
    ix1, iy1 = to_image(fx1, fy1)
    img.rect(ix0, iy0, ix1, iy1, PLAN_FLOOR)
    for v in range(int(fy0) - int(fy0) % 128, int(fy1), 128):
        gx, _ = to_image(0, v)
        if ix0 < gx < ix1:
            img.rect(gx, iy0, gx + 1, iy1, PLAN_FLOOR_GRID)
    for v in range(int(fx0) - int(fx0) % 128, int(fx1), 128):
        _, gy = to_image(v, 0)
        if iy0 < gy < iy1:
            img.rect(ix0, gy, ix1, gy + 1, PLAN_FLOOR_GRID)

    def shaders(b):
        return set(s.shader for s in b.sides.values())

    # tool brushes (hint planes, clip) draw nothing in the game: none in the plan
    brushes = [b for b in brushes if not all(n.startswith("common/") for n in shaders(b))]

    sites = dict((int(e.get("site", "0")), e) for e in m.entities
                 if e["classname"] == "peace_bombsite")
    # standing brushes, lowest first; a site pad glows in its site's colour
    standing = [b for b in brushes if b.mins[2] >= 0 and b.maxs[2] > 0 and b.mins[2] < top
                and b.mins[2] == 0]
    standing.sort(key=lambda b: (b.maxs[2], b.mins[0], b.mins[1]))
    for b in standing:
        x0, y0 = to_image(b.mins[0], b.mins[1])
        x1, y1 = to_image(b.maxs[0], b.maxs[1])
        names = shaders(b)
        if mapgen.SITE_A in names or mapgen.SITE_B in names:
            continue
        if mapgen.LADDER in names:
            color = PLAN_LADDER
        elif mapgen.CRATE in names:
            color = _shade(PLAN_CRATE, int(b.maxs[2]), int(top))
        else:
            color = _shade((120, 128, 136), int(b.maxs[2]), int(top))
        img.rect(x0, y0, x1, y1, color)
        img.frame(x0, y0, x1, y1, tuple(c * 3 // 5 for c in color))
    for index, e in sorted(sites.items()):
        sx, sy, _ = (int(float(v)) for v in e["origin"].split())
        cx, cy = to_image(sx, sy)
        color = PLAN_SITE.get(index, PLAN_TEXT)
        img.disc(cx * 4 + 2, cy * 4 + 2, 4 * 30, color, 72)
    for b in brushes:
        names = shaders(b)
        for name, index in ((mapgen.SITE_A, 0), (mapgen.SITE_B, 1)):
            if name in names and b.maxs[2] <= 8:
                x0, y0 = to_image(b.mins[0], b.mins[1])
                x1, y1 = to_image(b.maxs[0], b.maxs[1])
                img.rect(x0, y0, x1, y1, PLAN_SITE[index])
                letter = "AB"[index]
                lx = (x0 + x1 - _text_width(letter, 4)) // 2
                ly = (y0 + y1 - 7 * 4) // 2
                for ox, oy in ((-1, 0), (1, 0), (0, -1), (0, 1), (1, 1)):
                    img.text(lx + ox, ly + oy, letter, 4, (14, 14, 18))
                img.text(lx, ly, letter, 4, (250, 250, 250))
    # floating brushes (the roof over B): a see-through outline; the site
    # signs on the walls are left out
    for b in brushes:
        if mapgen.SITE_A in shaders(b) or mapgen.SITE_B in shaders(b):
            continue
        if b.mins[2] > 0 and b.maxs[2] < top:
            x0, y0 = to_image(b.mins[0], b.mins[1])
            x1, y1 = to_image(b.maxs[0], b.maxs[1])
            img.rect(x0, y0, x1, y1, (200, 206, 214), 40)
            img.frame(x0, y0, x1, y1, (200, 206, 214), 160)
    # the starts: S&D's when the map has them, else the deathmatch spots;
    # then the items
    classes = set(e["classname"] for e in m.entities)
    teams = "team_CTF_redplayer" in classes or "team_CTF_blueplayer" in classes
    for e in m.entities:
        cls = e["classname"]
        if teams:
            color = {"team_CTF_redplayer": PLAN_ATTACK,
                     "team_CTF_blueplayer": PLAN_DEFEND}.get(cls)
        else:
            color = PLAN_SPAWN if cls == "info_player_deathmatch" else None
        r = 9
        if not color:
            r = 7
            color = next((c for prefix, c in PLAN_ITEMS if cls.startswith(prefix)), None)
        if not color:
            continue
        sx, sy, _ = (int(float(v)) for v in e["origin"].split())
        cx, cy = to_image(sx, sy)
        img.disc(cx * 4 + 2, cy * 4 + 2, r + 4, (10, 10, 12))
        img.disc(cx * 4 + 2, cy * 4 + 2, r, color)
    # labels in the margins
    mid = h // 2 - 7
    if teams:
        img.text((ix0 - _text_width("ATK", 2)) // 2, mid, "ATK", 2, PLAN_ATTACK)
        img.text(ix1 + (w - ix1 - _text_width("DEF", 2)) // 2, mid, "DEF", 2, PLAN_DEFEND)
    img.text((w - _text_width(title, 2)) // 2, iy1 + (h - iy1 - 14) // 2, title, 2, PLAN_TEXT)
    return img.pixels()


def tga_bytes(w, h, px):
    """An uncompressed 24-bit TGA (bottom-left origin, BGR) of a top-to-bottom
    list of (r, g, b)."""
    header = struct.pack(
        "<BBBHHBHHHHBB",
        0,      # id length
        0,      # no colour map
        2,      # uncompressed true-colour
        0, 0, 0,  # colour map spec
        0, 0,   # x/y origin
        w, h,   # dimensions
        24,     # bits per pixel
        0,      # descriptor: bottom-left origin
    )
    body = bytearray()
    # bottom-left origin => write rows bottom-to-top, channels as BGR
    for y in range(h - 1, -1, -1):
        row = y * w
        for x in range(w):
            r, g, b = px[row + x]
            body += bytes((b, g, r))
    return header + bytes(body)


def write_tga(path, w, h, px):
    """Write an uncompressed 24-bit TGA (bottom-left origin, BGR)."""
    with open(path, "wb") as f:
        f.write(tga_bytes(w, h, px))


def starter_plan(w=W, h=H):
    return map_plan("build_sd_starter", "PEACE S&D STARTER", w, h)


def outpost_plan(w=W, h=H):
    return map_plan("build_outpost", "OUTPOST", w, h)


def kilnyard_plan(w=W, h=H):
    return map_plan("build_sd_kilnyard", "KILNYARD", w, h)


SHOTS = {
    "box2guns": watermelon,
    "dm_outpost": outpost_plan,
    "peace_sd_starter": starter_plan,
    "peace_sd_kilnyard": kilnyard_plan,
}


def main(argv):
    args = argv[1:]
    check = "--check" in args
    args = [a for a in args if a != "--check"]
    if any(a.startswith("-") for a in args) or len(args) > 1:
        print("usage: make_levelshot.py [output_dir] [--check]", file=sys.stderr)
        return 2
    out_dir = args[0] if args else \
        os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "levelshots")
    out_dir = os.path.abspath(out_dir)
    if not check:
        os.makedirs(out_dir, exist_ok=True)
    status = 0
    for name, draw in SHOTS.items():
        path = os.path.join(out_dir, name + ".tga")
        data = tga_bytes(W, H, draw(W, H))
        try:
            with open(path, "rb") as f:
                same = f.read() == data
        except OSError:
            same = False
        if check:
            if not same:
                print("make_levelshot: %s differs from what make_levelshot.py draws" % path)
                status = 1
            continue
        if not same:
            with open(path, "wb") as f:
                f.write(data)
        print("%s %s (%dx%d)" % ("unchanged" if same else "wrote", path, W, H))
    if check and not status:
        print("make_levelshot: %d levelshots up to date" % len(SHOTS))
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
