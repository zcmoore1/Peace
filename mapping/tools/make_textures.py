#!/usr/bin/env python3
"""make_textures.py - draw Peace's tool-shader and dev-material images.

Writes uncompressed 24-bit TGA files for:

  textures/common/<tool>.tga     editor images of the tool shaders in
                                 scripts/peace_common.shader (caulk, clip, ...)
  textures/peace_dev/<name>.tga  the dev materials in scripts/peace_dev.shader
                                 (floor, wall, ceiling, crate, trim, ladder,
                                 sky, site_a, site_b, brick, concrete, metal,
                                 clay)

Everything is drawn here from flat colours, lines, a hand-made 5x7 bitmap
font and simple shapes: no image library, no font file, no retail or
third-party art. The output is byte-for-byte identical on every run and
platform: the only arithmetic is on integers, or IEEE +, -, *, / on floats
(no sin, exp or pow, whose last bits differ between C libraries), and the
"random" cloud and grain patterns come from an integer hash.

    python3 mapping/tools/make_textures.py            # write into assets/baseq3
    python3 mapping/tools/make_textures.py --out DIR  # write into DIR (a baseq3)
    python3 mapping/tools/make_textures.py --check    # verify the committed files

--check regenerates every image in memory, compares it with the file on disk,
and checks that each shader in the two scripts names its image with
qer_editorimage. It writes nothing and exits 1 on any difference.

Sizes are powers of two. At Radiant's usual texture scale of 0.5 a 128-pixel
dev tile covers 64 units: the grid's minor lines are 8 units apart and its
major lines 32.
"""

import argparse
import struct
import sys
from collections import namedtuple
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
BASE = ROOT / "assets" / "baseq3"
SCRIPTS = ("scripts/peace_common.shader", "scripts/peace_dev.shader")


# ---------------------------------------------------------------------------
# Image and TGA
# ---------------------------------------------------------------------------

class Image:
    """A w x h RGB image, row 0 at the top."""

    def __init__(self, w, h, color):
        self.w, self.h = w, h
        self.px = bytearray(bytes(color) * (w * h))

    def get(self, x, y):
        i = (y * self.w + x) * 3
        return self.px[i], self.px[i + 1], self.px[i + 2]

    def set(self, x, y, color):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.px[i:i + 3] = bytes(color)

    def blend(self, x, y, color, a):
        """Mix color over the pixel with integer coverage a (0..255)."""
        if a <= 0 or not (0 <= x < self.w and 0 <= y < self.h):
            return
        if a >= 255:
            self.set(x, y, color)
            return
        i = (y * self.w + x) * 3
        for c in range(3):
            old = self.px[i + c]
            self.px[i + c] = (old * (255 - a) + color[c] * a + 127) // 255

    def rect(self, x0, y0, x1, y1, color):
        """Fill x0 <= x < x1, y0 <= y < y1."""
        for y in range(max(y0, 0), min(y1, self.h)):
            for x in range(max(x0, 0), min(x1, self.w)):
                i = (y * self.w + x) * 3
                self.px[i:i + 3] = bytes(color)

    def frame(self, x0, y0, x1, y1, width, color):
        """A rectangle outline, width pixels thick, inside the given box."""
        self.rect(x0, y0, x1, y0 + width, color)
        self.rect(x0, y1 - width, x1, y1, color)
        self.rect(x0, y0, x0 + width, y1, color)
        self.rect(x1 - width, y0, x1, y1, color)

    def tga(self):
        """Uncompressed true-colour TGA, bottom-left origin (descriptor 0),
        the layout every TGA reader takes, with rows stored bottom-up."""
        header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0,
                             self.w, self.h, 24, 0)
        rows = []
        stride = self.w * 3
        for y in range(self.h - 1, -1, -1):
            row = bytearray(self.px[y * stride:(y + 1) * stride])
            row[0::3], row[2::3] = row[2::3], row[0::3]    # RGB -> BGR
            rows.append(bytes(row))
        return header + b"".join(rows)


def hexrgb(s):
    s = s.lstrip("#")
    return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))


def mix(a, b, num, den):
    """a + (b - a) * num / den, per channel, rounded half up (integers)."""
    return tuple((a[i] * (den - num) + b[i] * num + den // 2) // den
                 for i in range(3))


def luma(c):
    return (299 * c[0] + 587 * c[1] + 114 * c[2]) // 1000


def clamp8(v):
    return 0 if v < 0 else 255 if v > 255 else v


def hash32(*values):
    """A small integer hash (FNV-1a over the values, then a murmur-style
    finaliser). Deterministic everywhere, unlike Python's hash()."""
    h = 2166136261
    for v in values:
        h ^= v & 0xFFFFFFFF
        h = (h * 16777619) & 0xFFFFFFFF
    h ^= h >> 13
    h = (h * 0x5BD1E995) & 0xFFFFFFFF
    h ^= h >> 15
    return h


def grain(img, seed, amount):
    """Add per-pixel noise in -amount..amount to every channel alike."""
    span = 2 * amount + 1
    for y in range(img.h):
        for x in range(img.w):
            d = hash32(x, y, seed) % span - amount
            i = (y * img.w + x) * 3
            for c in range(3):
                img.px[i + c] = clamp8(img.px[i + c] + d)


# ---------------------------------------------------------------------------
# 5x7 bitmap font (drawn for this file; capitals, digits, a little punctuation)
# ---------------------------------------------------------------------------

FONT = {
    "A": (".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"),
    "B": ("####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."),
    "C": (".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."),
    "D": ("####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."),
    "E": ("#####", "#....", "#....", "####.", "#....", "#....", "#####"),
    "F": ("#####", "#....", "#....", "####.", "#....", "#....", "#...."),
    "G": (".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"),
    "H": ("#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"),
    "I": (".###.", "..#..", "..#..", "..#..", "..#..", "..#..", ".###."),
    "J": ("..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."),
    "K": ("#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"),
    "L": ("#....", "#....", "#....", "#....", "#....", "#....", "#####"),
    "M": ("#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"),
    "N": ("#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"),
    "O": (".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."),
    "P": ("####.", "#...#", "#...#", "####.", "#....", "#....", "#...."),
    "Q": (".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"),
    "R": ("####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"),
    "S": (".####", "#....", "#....", ".###.", "....#", "....#", "####."),
    "T": ("#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."),
    "U": ("#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."),
    "V": ("#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."),
    "W": ("#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."),
    "X": ("#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"),
    "Y": ("#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."),
    "Z": ("#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"),
    "0": (".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."),
    "1": ("..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."),
    "2": (".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"),
    "3": ("####.", "....#", "....#", ".###.", "....#", "....#", "####."),
    "4": ("...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."),
    "5": ("#####", "#....", "####.", "....#", "....#", "#...#", ".###."),
    "6": ("..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."),
    "7": ("#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."),
    "8": (".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."),
    "9": (".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."),
    "-": (".....", ".....", ".....", "#####", ".....", ".....", "....."),
    "+": (".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."),
    "/": ("....#", "....#", "...#.", "..#..", ".#...", "#....", "#...."),
    ".": (".....", ".....", ".....", ".....", ".....", ".##..", ".##.."),
    " ": (".....", ".....", ".....", ".....", ".....", ".....", "....."),
}
GLYPH_W, GLYPH_H, ADVANCE = 5, 7, 6


def text_width(text, scale):
    return (len(text) * ADVANCE - 1) * scale


def draw_text(img, x, y, text, color, scale=1):
    for n, ch in enumerate(text):
        rows = FONT[ch]
        gx = x + n * ADVANCE * scale
        for r, row in enumerate(rows):
            for c, bit in enumerate(row):
                if bit == "#":
                    img.rect(gx + c * scale, y + r * scale,
                             gx + (c + 1) * scale, y + (r + 1) * scale, color)


# ---------------------------------------------------------------------------
# Anti-aliased shapes: 4x4 supersampled coverage tests
# ---------------------------------------------------------------------------

SUB = 4
SUB_OFFSETS = [(i + 0.5) / SUB for i in range(SUB)]


def fill_shape(img, inside, color, box):
    """Blend color wherever inside(px, py) holds, with 16-sample coverage.
    box = (x0, y0, x1, y1) limits the work."""
    x0, y0, x1, y1 = box
    for y in range(max(y0, 0), min(y1, img.h)):
        for x in range(max(x0, 0), min(x1, img.w)):
            hits = 0
            for oy in SUB_OFFSETS:
                for ox in SUB_OFFSETS:
                    if inside(x + ox, y + oy):
                        hits += 1
            if hits:
                img.blend(x, y, color, (hits * 255 + 8) // 16)


def seg_dist2(px, py, ax, ay, bx, by):
    """Squared distance from point p to segment ab."""
    dx, dy = bx - ax, by - ay
    t = ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)
    t = 0.0 if t < 0.0 else 1.0 if t > 1.0 else t
    ex, ey = px - (ax + t * dx), py - (ay + t * dy)
    return ex * ex + ey * ey


def strokes(segments, arcs, half):
    """A coverage test for round-capped strokes of half-width `half`:
    segments are (ax, ay, bx, by); arcs are right-hand half circles
    (cx, cy, r), the bowls of a B."""
    h2 = half * half

    def inside(px, py):
        for ax, ay, bx, by in segments:
            if seg_dist2(px, py, ax, ay, bx, by) <= h2:
                return True
        for cx, cy, r in arcs:
            if px >= cx:
                dx, dy = px - cx, py - cy
                d2 = dx * dx + dy * dy
                if (r - half) * (r - half) <= d2 <= (r + half) * (r + half):
                    return True
        return False
    return inside


def ring(cx, cy, r_in, r_out):
    lo, hi = r_in * r_in, r_out * r_out

    def inside(px, py):
        dx, dy = px - cx, py - cy
        return lo <= dx * dx + dy * dy <= hi
    return inside


# ---------------------------------------------------------------------------
# Tool shader editor images (textures/common)
# ---------------------------------------------------------------------------

# Every tool texture is declared here, once: its editor image (a colour of its
# own, so a glance tells clip from caulk from trigger; the label drawn large;
# the note drawn small), what it is for in plain words (the mapping guide on
# Radiant's Help menu prints it: mapping/radiant/make_entities.py) and the
# surfaceparms of its shader. The shader itself is written by hand, with its
# reasons, in scripts/peace_common.shader; --check holds the two together
# (a declared tool with no shader, or a shader with other surfaceparms, or a
# common/ shader declared nowhere, is an error).
Tool = namedtuple("Tool", "color lines note use parms")

TOOLS = {
    "caulk": Tool(
        "#b45ab4", ("CAULK",), "UNSEEN FACE",
        "Faces nobody sees: the outside of the map, the backs of walls, the undersides of floors. "
        "Solid, never drawn, and it seals the map. Put it on every face the player cannot see.",
        ("nodraw", "nolightmap", "nomarks")),
    "nodraw": Tool(
        "#8c8c8c", ("NO", "DRAW"), "SOLID",
        "Invisible and solid to players, bullets and grenades, but it does not seal the map: for the "
        "hidden faces of detail brushes.",
        ("nodraw", "nolightmap", "nomarks", "trans")),
    "nodrawnonsolid": Tool(
        "#b4b4b4", ("NODRAW",), "NONSOLID",
        "Invisible and stops nothing.",
        ("nodraw", "nolightmap", "nonsolid", "trans", "nomarks")),
    "clip": Tool(
        "#e67878", ("PLAYER", "CLIP"), "SHOTS PASS",
        "Stops players only: bullets and grenades go through. Smooths stairs, keeps players off "
        "ledges and out of corners.",
        ("nodraw", "nolightmap", "nonsolid", "trans", "nomarks", "noimpact", "playerclip")),
    "weapclip": Tool(
        "#7884e6", ("FULL", "CLIP"), "STOPS SHOTS",
        "An invisible wall for players, bullets and grenades alike. It also blocks a bomb site's "
        "line of sight.",
        ("nodraw", "nolightmap", "nomarks", "trans")),
    "trigger": Tool(
        "#f09628", ("TRIGGER",), "BRUSH ENTITY",
        "Every face of a trigger brush (Quake's trigger_ entities, which Peace's maps do not use).",
        ("nodraw", "nolightmap", "nomarks", "trigger")),
    "hint": Tool(
        "#e6dc28", ("HINT",), "VIS SPLIT",
        "Tells the compiler where to divide the map for what can be seen from where: hint on the one "
        "face that divides, skip on the brush's other faces.",
        ("nodraw", "nolightmap", "nonsolid", "structural", "trans", "noimpact", "hint")),
    "skip": Tool(
        "#f0eb9b", ("SKIP",), "HINT SIDES",
        "The other faces of a hint brush.",
        ("nodraw", "nolightmap", "nonsolid", "structural", "trans", "skip")),
    "origin": Tool(
        "#3caa46", ("ORIGIN",), "PIVOT",
        "The pivot of a turning brush entity (Quake's movers, which Peace's maps do not use).",
        ("nodraw", "nolightmap", "nonsolid", "origin")),
    "areaportal": Tool(
        "#a01e1e", ("AREA", "PORTAL"), "IN A DOOR",
        "A thin brush in a doorway with a Quake door over it (Peace's maps have no doors).",
        ("nodraw", "nolightmap", "nonsolid", "structural", "trans", "nomarks", "areaportal")),
    "nodrop": Tool(
        "#5a2878", ("NO", "DROP"), "PIT",
        "Pits and places out of bounds: a body or a dropped item that ends up inside is removed, and a "
        "Search and Destroy bomb dropped into it goes back to the attackers.",
        ("nodraw", "nolightmap", "nonsolid", "trans", "nomarks", "nodrop")),
    "ladderclip": Tool(
        "#1eb48c", ("LADDER", "CLIP"), "CLIMB FACE",
        "An invisible ladder: put it on the ONE face the player climbs, and player clip on the brush's "
        "other faces.",
        ("nodraw", "nolightmap", "nonsolid", "trans", "nomarks", "noimpact", "playerclip", "ladder")),
    "scalekit": Tool(
        "#e8509a", ("SCALE", "KIT"), "NOT IN GAME",
        "The scale kit's reference shapes (File, Import): never drawn and never solid, so a piece left "
        "in a map changes nothing in the game.",
        ("nodraw", "nolightmap", "nonsolid", "trans", "nomarks")),
    # The mantle's tool texture goes here when the mantle is ported (it is
    # being ported on another branch): one entry like those above, its shader
    # in scripts/peace_common.shader, then python3 mapping/tools/
    # make_textures.py to draw it and make_entities.py to list it in the
    # guide. The check that the mantle needs belongs to the map tool's checks
    # (mapping/tools/peacemap.py).
}
TOOL_SIZE = 128


def tool_image(color, lines, note):
    S = TOOL_SIZE
    base = hexrgb(color)
    hatch = mix(base, (255, 255, 255), 2, 5)
    edge = mix(base, (0, 0, 0), 9, 20)
    img = Image(S, S, base)

    # Diagonal hatch, 16-pixel period so the tile repeats seamlessly.
    for y in range(S):
        for x in range(S):
            if (x + y) % 16 < 3:
                img.set(x, y, hatch)
    img.frame(0, 0, S, S, 3, edge)

    # Label plate: the plate is the base colour lifted a little, with no
    # hatch, so the text reads at any zoom.
    plate = mix(base, (255, 255, 255), 1, 4)
    ink = (20, 20, 22) if luma(plate) >= 110 else (250, 250, 250)
    big, small, gap = 2, 1, 4
    heights = [GLYPH_H * big] * len(lines) + [GLYPH_H * small]
    block_h = sum(heights) + gap * (len(heights) - 1) + 2   # +2: note sits lower
    block_w = max([text_width(t, big) for t in lines] + [text_width(note, small)])
    px0 = (S - block_w) // 2 - 7
    py0 = (S - block_h) // 2 - 7
    px1 = px0 + block_w + 14
    py1 = py0 + block_h + 14
    img.rect(px0, py0, px1, py1, plate)
    img.frame(px0, py0, px1, py1, 2, edge)

    y = py0 + 7
    for t in lines:
        draw_text(img, (S - text_width(t, big)) // 2, y, t, ink, big)
        y += GLYPH_H * big + gap
    draw_text(img, (S - text_width(note, small)) // 2, y + 2, note,
              mix(ink, plate, 1, 3), small)
    return img


# ---------------------------------------------------------------------------
# Dev materials (textures/peace_dev)
# ---------------------------------------------------------------------------

def grid_image(base, minor, major, label, seed, size=128):
    """A dev grid: faint 16-pixel cells, strong 64-pixel blocks, a small
    corner label, and a touch of grain so large walls do not band."""
    img = Image(size, size, hexrgb(base))
    # Each 16-pixel cell a shade lighter or darker, so the eye can count them.
    for cy in range(size // 16):
        for cx in range(size // 16):
            d = hash32(cx, cy, seed) % 7 - 3
            col = tuple(clamp8(v + d) for v in hexrgb(base))
            img.rect(cx * 16, cy * 16, cx * 16 + 16, cy * 16 + 16, col)
    grain(img, seed + 1, 2)
    mn, mj = hexrgb(minor), hexrgb(major)
    for i in range(size):
        for p in range(0, size, 16):
            img.set(p, i, mn)
            img.set(i, p, mn)
    for p in range(0, size, 64):
        for i in range(size):
            for t in (0, 1):
                img.set(p + t, i, mj)
                img.set(i, p + t, mj)
    # The label is the lines' colour pushed twice as far again from the base.
    ink = tuple(clamp8(v) for v in mix(hexrgb(base), hexrgb(minor), 3, 1))
    draw_text(img, 5, 5, label, ink, 1)
    return img


def crate_image():
    S = 128
    wood = hexrgb("#7a5c36")
    seam = hexrgb("#4f3a1f")
    rim = hexrgb("#94713f")
    rim_edge = hexrgb("#3e2d17")
    img = Image(S, S, wood)
    # Planks: 32 pixels high, each its own shade, dark seams between.
    for p in range(4):
        d = hash32(p, 7) % 11 - 5
        col = tuple(clamp8(v + d) for v in wood)
        img.rect(0, p * 32, S, p * 32 + 32, col)
        img.rect(0, p * 32, S, p * 32 + 2, seam)
    # Wood grain: short horizontal streaks from the hash.
    for y in range(S):
        for x in range(S):
            h = hash32(x // 6, y, 11)
            if h % 9 == 0:
                img.blend(x, y, seam, 60)
    # Frame and a diagonal brace.
    img.rect(0, 0, S, 12, rim)
    img.rect(0, S - 12, S, S, rim)
    img.rect(0, 0, 12, S, rim)
    img.rect(S - 12, 0, S, S, rim)
    img.frame(0, 0, S, S, 2, rim_edge)
    img.frame(10, 10, S - 10, S - 10, 2, rim_edge)
    # The brace runs corner to corner and is cut flush by the panel's edge
    # (the fill box), with a thin dark line along both sides.
    brace, panel = (2.0, 126.0, 126.0, 2.0), (12, 12, S - 12, S - 12)
    fill_shape(img, strokes([brace], [], 7.0), rim, panel)
    fill_shape(img, edge_lines(brace, 7.0, 1.2), rim_edge, panel)
    img.frame(12, 12, S - 12, S - 12, 1, rim_edge)
    grain(img, 13, 2)
    return img


def edge_lines(seg, half, width):
    """Coverage of two thin lines running along both sides of a stroke."""
    ax, ay, bx, by = seg
    lo, hi = (half - width) * (half - width), half * half

    def inside(px, py):
        d2 = seg_dist2(px, py, ax, ay, bx, by)
        return lo <= d2 <= hi
    return inside


def trim_image():
    W, H = 128, 64
    amber, black = hexrgb("#e6a01e"), hexrgb("#1c1c1e")
    steel, steel_hi = hexrgb("#4a4d52"), hexrgb("#6c7077")
    img = Image(W, H, black)
    # 45-degree hazard stripes, 32-pixel period both ways, so it tiles.
    for y in range(H):
        for x in range(W):
            if (x + y) % 32 < 16:
                img.set(x, y, amber)
    # Steel lips top and bottom.
    img.rect(0, 0, W, 6, steel)
    img.rect(0, 0, W, 1, steel_hi)
    img.rect(0, H - 6, W, H, steel)
    img.rect(0, H - 6, W, H - 5, steel_hi)
    grain(img, 21, 3)
    return img


def ladder_image():
    W, H = 64, 128
    back = hexrgb("#22252a")
    steel, hi, lo = hexrgb("#7a7f87"), hexrgb("#a3a8b0"), hexrgb("#4b4f56")
    img = Image(W, H, back)
    # Rungs every 32 pixels (16 units at scale 0.5), between the rails.
    for r in range(H // 32):
        y = r * 32 + 13
        img.rect(10, y, 54, y + 6, steel)
        img.rect(10, y, 54, y + 1, hi)
        img.rect(10, y + 6, 54, y + 8, lo)          # shadow under the rung
    # Rails.
    for x0 in (3, 53):
        img.rect(x0, 0, x0 + 8, H, steel)
        img.rect(x0, 0, x0 + 1, H, hi)
        img.rect(x0 + 7, 0, x0 + 8, H, lo)
    grain(img, 31, 2)
    return img


def value_noise_layer(size, period, seed):
    """Seamless value noise: a period x period lattice of hashed values,
    smoothstep-interpolated; returns a size*size list of floats in [0,1)."""
    lat = [[hash32(i, j, period, seed) / 4294967296.0 for i in range(period)]
           for j in range(period)]
    cell = size // period
    out = [0.0] * (size * size)
    for y in range(size):
        j0, ty = divmod(y, cell)
        t = (ty + 0.5) / cell
        sy = t * t * (3.0 - 2.0 * t)
        r0, r1 = lat[j0], lat[(j0 + 1) % period]
        for x in range(size):
            i0, tx = divmod(x, cell)
            t = (tx + 0.5) / cell
            sx = t * t * (3.0 - 2.0 * t)
            i1 = (i0 + 1) % period
            top = r0[i0] + (r0[i1] - r0[i0]) * sx
            bot = r1[i0] + (r1[i1] - r1[i0]) * sx
            out[y * size + x] = top + (bot - top) * sy
    return out


def sky_image():
    """A seamless cloud layer for skyparms' cloud dome: blue, with soft
    white clouds from fractal value noise. It must tile in both directions,
    so there is no top-to-bottom gradient: the dome's projection supplies
    the horizon."""
    S = 256
    octaves = [(4, 0.5), (8, 0.3), (16, 0.14), (32, 0.05)]
    layers = [(value_noise_layer(S, p, 101 + p), a) for p, a in octaves]
    total = sum(a for _, a in octaves)
    tint = value_noise_layer(S, 2, 977)                 # broad colour drift
    deep, pale = hexrgb("#4f86c6"), hexrgb("#8ab4e0")
    cloud, shade = (246, 248, 252), (196, 208, 224)
    img = Image(S, S, deep)
    for y in range(S):
        for x in range(S):
            k = y * S + x
            n = 0.0
            for layer, a in layers:
                n += layer[k] * a
            n /= total
            blue = tuple(int(deep[c] + (pale[c] - deep[c]) * tint[k] + 0.5)
                         for c in range(3))
            # Cloud cover: noise above 0.52 starts to show, full at 0.74.
            c = (n - 0.52) / 0.22
            c = 0.0 if c < 0.0 else 1.0 if c > 1.0 else c
            c = c * c * (3.0 - 2.0 * c)
            # Thick cloud is a little grey underneath.
            body = (n - 0.62) / 0.15
            body = 0.0 if body < 0.0 else 1.0 if body > 1.0 else body
            white = tuple(cloud[i] + (shade[i] - cloud[i]) * body * 0.5
                          for i in range(3))
            img.set(x, y, tuple(int(blue[i] + (white[i] - blue[i]) * c * 0.92 + 0.5)
                                for i in range(3)))
    return img


# Kilnyard's materials: brick, concrete, metal, clay; same rules as above
# (128 x 128 tiles that repeat seamlessly, 64 units at Radiant's 0.5 scale).


def brick_image():
    """Kiln brick: running bond, bricks 32 x 16 px (16 x 8 units), 2-px warm
    grey mortar, each brick its own shade, one in nine a dark clinker."""
    S = 128
    mortar = hexrgb("#b3a088")
    red, clinker = hexrgb("#8c4a33"), hexrgb("#68352a")
    img = Image(S, S, mortar)
    for row in range(S // 16):
        y0 = row * 16
        off = 16 if row % 2 else 0
        for k in range(-1, S // 32 + 1):
            x0 = k * 32 + off
            h = hash32(k % (S // 32), row, 51)
            base = clinker if h % 9 == 0 else red
            d = h % 15 - 7
            col = tuple(clamp8(v + d) for v in base)
            for y in range(y0 + 2, y0 + 16):
                for x in range(x0 + 2, x0 + 32):
                    if 0 <= x < S:
                        img.set(x, y, col)
    # a lighter top edge on each brick and a darker bottom one
    for row in range(S // 16):
        y0 = row * 16
        for x in range(S):
            if img.get(x, y0 + 2) != mortar:
                img.set(x, y0 + 2, tuple(clamp8(v + 14) for v in img.get(x, y0 + 2)))
            if img.get(x, y0 + 15) != mortar:
                img.set(x, y0 + 15, tuple(clamp8(v - 14) for v in img.get(x, y0 + 15)))
    grain(img, 53, 4)
    return img


def concrete_image():
    """Poured concrete: pale warm grey 64-px slabs (32 units) with 2-px
    joints, each slab its own tint, dark pores and light specks."""
    S = 128
    base, joint = hexrgb("#a29e95"), hexrgb("#7b776f")
    img = Image(S, S, base)
    for sy in range(2):
        for sx in range(2):
            d = hash32(sx, sy, 61) % 9 - 4
            img.rect(sx * 64, sy * 64, sx * 64 + 64, sy * 64 + 64,
                     tuple(clamp8(v + d) for v in base))
    for y in range(S):
        for x in range(S):
            h = hash32(x, y, 67)
            if h % 41 == 0:
                img.blend(x, y, hexrgb("#6f6b64"), 150)
            elif h % 59 == 1:
                img.blend(x, y, hexrgb("#c8c4bb"), 150)
    for p in (0, 64):
        img.rect(p, 0, p + 2, S, joint)
        img.rect(0, p, S, p + 2, joint)
    grain(img, 71, 3)
    return img


def metal_image():
    """Corrugated steel sheet, blue-grey: a vertical rib every 16 px
    (8 units), lit crest, shaded trough, a lapped seam with rivets at the
    tile's top edge."""
    S = 128
    crest, flank, trough = hexrgb("#8a97a4"), hexrgb("#68757f"), hexrgb("#4a545e")
    img = Image(S, S, flank)
    for x in range(S):
        p = x % 16
        col = crest if p < 3 else trough if 8 <= p < 12 else flank
        if p == 3:
            col = mix(crest, flank, 1, 1)       # bevels between the bands
        elif p in (7, 12):
            col = mix(trough, flank, 1, 1)
        for y in range(S):
            img.set(x, y, col)
    img.rect(0, 0, S, 3, hexrgb("#3c444c"))
    img.rect(0, 3, S, 4, hexrgb("#9aa6b2"))
    for x in range(6, S, 16):
        img.rect(x, 7, x + 3, 10, hexrgb("#b3bdc7"))
        img.rect(x + 1, 10, x + 3, 11, hexrgb("#3c444c"))
    for y in range(S):
        for x in range(S):
            if hash32(x // 4, y // 4, 83) % 23 == 0:       # a little weathering
                img.blend(x, y, hexrgb("#7d6a55"), 40)
    grain(img, 89, 2)
    return img


def clay_image():
    """Packed clay ground for the yards: ochre earth in soft blotches from
    seamless value noise, with small dark and light pebbles."""
    S = 128
    dark, light = hexrgb("#8e623e"), hexrgb("#b88957")
    layers = [(value_noise_layer(S, 4, 401), 0.55), (value_noise_layer(S, 8, 409), 0.3),
              (value_noise_layer(S, 16, 419), 0.15)]
    img = Image(S, S, dark)
    for y in range(S):
        for x in range(S):
            k = y * S + x
            n = 0.0
            for layer, a in layers:
                n += layer[k] * a
            img.set(x, y, tuple(int(dark[c] + (light[c] - dark[c]) * n + 0.5) for c in range(3)))
    for i in range(40):
        h = hash32(i, 431)
        x, y = h % S, (h >> 8) % S
        col = hexrgb("#6a4a30") if (h >> 16) % 2 else hexrgb("#cfae80")
        for dy in range(2):
            for dx in range(2 + (h >> 20) % 2):
                img.set((x + dx) % S, (y + dy) % S, col)
    grain(img, 433, 3)
    return img


SITE_COLOURS = {"a": "#f78c1f", "b": "#26bfd9"}   # peace_sd's A orange, B cyan


def site_image(which):
    """A bomb site plate: a big letter in a ring, in the site's colour."""
    S = 128
    plate, rim = hexrgb("#1c1e22"), hexrgb("#2c2f35")
    col = hexrgb(SITE_COLOURS[which])
    img = Image(S, S, plate)
    grain(img, 41, 2)
    img.frame(0, 0, S, S, 4, rim)
    # Corner ticks in the site colour so a tiled floor shows its tile edges.
    for x0, y0, dx, dy in ((4, 4, 1, 1), (S - 5, 4, -1, 1), (4, S - 5, 1, -1),
                           (S - 5, S - 5, -1, -1)):
        for t in range(12):
            for w in range(3):
                img.set(x0 + dx * t, y0 + dy * w, col)
                img.set(x0 + dx * w, y0 + dy * t, col)
    fill_shape(img, ring(64.0, 64.0, 49.0, 57.0), col, (0, 0, S, S))
    if which == "a":
        shape = strokes([(64.0, 32.0, 43.0, 94.0), (64.0, 32.0, 85.0, 94.0),
                         (51.0, 74.0, 77.0, 74.0)], [], 6.5)
    else:
        shape = strokes([(48.0, 32.0, 48.0, 96.0), (48.0, 32.0, 64.0, 32.0),
                         (48.0, 63.0, 66.0, 63.0), (48.0, 96.0, 66.0, 96.0)],
                        [(64.0, 47.5, 15.5), (66.0, 79.5, 16.5)], 6.5)
    fill_shape(img, shape, col, (24, 20, 104, 108))
    return img


DEV = {
    "floor":   lambda: grid_image("#5d5f57", "#6e7067", "#3e4039", "FLOOR", 1),
    "wall":    lambda: grid_image("#45566b", "#55687e", "#2d3948", "WALL", 2),
    "ceiling": lambda: grid_image("#83858b", "#95979d", "#606268", "CEILING", 3),
    "crate":   crate_image,
    "trim":    trim_image,
    "ladder":  ladder_image,
    "sky":     sky_image,
    "site_a":  lambda: site_image("a"),
    "site_b":  lambda: site_image("b"),
    "brick":    brick_image,
    "concrete": concrete_image,
    "metal":    metal_image,
    "clay":     clay_image,
}


def build():
    """Every image, as {relative path: TGA bytes}, in a fixed order."""
    out = {}
    for name, tool in TOOLS.items():
        out["textures/common/%s.tga" % name] = tool_image(tool.color, tool.lines, tool.note).tga()
    for name, make in DEV.items():
        out["textures/peace_dev/%s.tga" % name] = make().tga()
    return out


def read_shaders(base):
    """({shader name: {"image": qer_editorimage or None, "parms": [surfaceparm,
    ...]}}, [missing scripts]) for the Peace scripts, read with a tiny
    brace-matching scanner (comments stripped)."""
    found, missing = {}, []
    for rel in SCRIPTS:
        path = base / rel
        if not path.exists():
            missing.append(rel)
            continue
        tokens = []
        for line in path.read_text(encoding="utf-8").splitlines():
            line = line.split("//", 1)[0]
            tokens += line.replace("{", " { ").replace("}", " } ").split()
        depth, name, i = 0, None, 0
        while i < len(tokens):
            t = tokens[i]
            if t == "{":
                depth += 1
            elif t == "}":
                depth -= 1
            elif depth == 0:
                name = t
                found[name] = {"image": None, "parms": []}
            elif depth == 1 and i + 1 < len(tokens):
                if t.lower() == "qer_editorimage":
                    found[name]["image"] = tokens[i + 1]
                    i += 1
                elif t.lower() == "surfaceparm":
                    found[name]["parms"].append(tokens[i + 1].lower())
                    i += 1
            i += 1
    return found, missing


def editor_images(base):
    """({shader name: qer_editorimage or None}, [missing scripts])."""
    found, missing = read_shaders(base)
    return {name: s["image"] for name, s in found.items()}, missing


def check(base, images):
    problems = []
    for rel, data in images.items():
        path = base / rel
        if not path.exists():
            problems.append("missing %s" % rel)
        elif path.read_bytes() != data:
            problems.append("stale %s (run make_textures.py)" % rel)
    found, missing = read_shaders(base)
    shaders = {name: s["image"] for name, s in found.items()}
    problems += ["missing %s" % rel for rel in missing]
    for name, image in shaders.items():
        if image is None:
            problems.append("shader %s has no qer_editorimage" % name)
        elif image not in images and not (base / image).exists():
            # A hand-made image beside the generated ones is fine; a missing
            # one is not.
            problems.append("shader %s: qer_editorimage %s does not exist"
                            % (name, image))
    for rel in images:
        if rel[:-4] not in shaders:
            problems.append("%s has no shader of that name" % rel)
    # each declared tool texture and its hand-written shader agree
    for name, tool in TOOLS.items():
        shader = found.get("textures/common/" + name)
        if shader is None:
            problems.append("tool texture %s has no shader in %s: add one with the surfaceparms %s"
                            % (name, SCRIPTS[0], " ".join(tool.parms)))
        elif sorted(shader["parms"]) != sorted(tool.parms):
            problems.append("shader textures/common/%s has the surfaceparms %s, but make_textures.py "
                            "declares %s" % (name, " ".join(shader["parms"]), " ".join(tool.parms)))
    for name in found:
        if name.startswith("textures/common/") and name[len("textures/common/"):] not in TOOLS:
            problems.append("shader %s is not declared in make_textures.py's TOOLS" % name)
    return problems


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--out", type=Path, default=BASE,
                    help="baseq3 folder to write into (default: assets/baseq3)")
    ap.add_argument("--check", action="store_true",
                    help="verify the files under --out instead of writing them")
    args = ap.parse_args(argv)
    images = build()
    if args.check:
        problems = check(args.out, images)
        for p in problems:
            print("ERROR " + p)
        print("%s: %d images, %d problems" % ("FAIL" if problems else "OK",
                                               len(images), len(problems)))
        return 1 if problems else 0
    for rel, data in images.items():
        path = args.out / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        if not path.exists() or path.read_bytes() != data:
            path.write_bytes(data)
            print("wrote %s (%d bytes)" % (path, len(data)))
    return 0


if __name__ == "__main__":
    sys.exit(main())
