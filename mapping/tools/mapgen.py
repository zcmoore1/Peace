#!/usr/bin/env python3
"""mapgen.py - programmatic Quake 3 (.map) geometry generator for Peace.

Emits the classic idTech3 brush format that q3map2 and NetRadiant-custom
read. Box brushes are generated with their six plane windings verified at
generation time via a cross-product check, so the geometry always faces
outward (a brush with an inverted plane silently fails to compile).

Every map is checked before it is written (Q3Map.validate). A map is refused,
with an error that names the entity or brush, when:
  - a face uses a shader that Peace does not ship (only shaders defined in
    assets/baseq3/scripts/*.shader, or an image under assets/baseq3/textures,
    are allowed, so no retail Quake 3 name can slip in);
  - a spawn point's player box overlaps a brush that stops players, where the
    server puts it (lifted 9 units), or there is no floor in the 32 units the
    server puts a spawn down; or two spawns of one set overlap;
  - an item's 30 x 30 x 30 box overlaps a solid brush (the game frees it), or
    an item that is not suspended has no floor below it;
  - any other point entity sits inside a solid brush, a peace_bombsite has
    no floor within 128 below it, or a check_ladder marker has none within 64.
The player box and item box are read from code/game/bg_public.h.

Faces nobody can see are written as textures/common/caulk: a face pressed
flat against another opaque solid brush that covers it, and a face on the
outside of the whole map. Use the "faces" argument of box() to give single
faces their own shader, scale or shift.

Run with no arguments to (re)generate every bundled map into ../src:

    python3 mapgen.py [output_dir] [--check] [--only NAME ...]

--check builds the maps in memory and compares them with the files in
output_dir instead of writing (exit 1 on a difference or a refused map).
"""

import argparse
import os
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent  # the Peace repo


# ---------------------------------------------------------------------------
# tiny vector helpers (plain tuples, no numpy dependency)
# ---------------------------------------------------------------------------
def sub(a, b):
    return (a[0] - b[0], a[1] - b[1], a[2] - b[2])


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1],
            a[2] * b[0] - a[0] * b[2],
            a[0] * b[1] - a[1] * b[0])


def dot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]


def fmt(p):
    # q3map2 is happy with integers/short decimals; keep it readable.
    return "%g %g %g" % (p[0], p[1], p[2])


class MapError(Exception):
    """A map that must not be written; .errors lists every problem."""

    def __init__(self, errors):
        Exception.__init__(self, "\n".join(errors))
        self.errors = errors


# ---------------------------------------------------------------------------
# shader names. In a .map, q3map2 and Radiant want them WITHOUT the
# "textures/" prefix (q3map2 adds it); with it, q3map2 finds no image.
# All of these are Peace's own (mapping/tools/make_textures.py).
# ---------------------------------------------------------------------------
FLOOR = "peace_dev/floor"
WALL = "peace_dev/wall"
CEIL = "peace_dev/ceiling"
CRATE = "peace_dev/crate"
TRIM = "peace_dev/trim"
LADDER = "peace_dev/ladder"
SKY = "peace_dev/sky"
SITE_A = "peace_dev/site_a"
SITE_B = "peace_dev/site_b"
CAULK = "common/caulk"
CLIP = "common/clip"
LADDERCLIP = "common/ladderclip"
HINT = "common/hint"
SKIP = "common/skip"

# q3map2's own detail bit for the first of a face's three trailing numbers
# (C_DETAIL, q3map2.h; map.cpp ParseRawBrush reads it as the detail flag).
C_DETAIL = 0x08000000


# ---------------------------------------------------------------------------
# brushes
# ---------------------------------------------------------------------------
# Six axis-aligned faces as (axis, sign) -> outward normal direction.
_FACES = [(0, +1), (0, -1), (1, +1), (1, -1), (2, +1), (2, -1)]

# Names accepted in box(..., faces={...}). North is +y, east is +x.
FACE_KEYS = {
    "+x": (0, +1), "east": (0, +1), "px": (0, +1),
    "-x": (0, -1), "west": (0, -1), "nx": (0, -1),
    "+y": (1, +1), "north": (1, +1), "py": (1, +1),
    "-y": (1, -1), "south": (1, -1), "ny": (1, -1),
    "+z": (2, +1), "top": (2, +1), "pz": (2, +1),
    "-z": (2, -1), "bottom": (2, -1), "nz": (2, -1),
}
_FACE_LABEL = {(0, +1): "east (+x)", (0, -1): "west (-x)", (1, +1): "north (+y)",
               (1, -1): "south (-y)", (2, +1): "top (+z)", (2, -1): "bottom (-z)"}


def _pair(v):
    if isinstance(v, (tuple, list)):
        return (float(v[0]), float(v[1]))
    return (float(v), float(v))


class Side(object):
    """One face's material: shader, scale (s, t) and shift (s, t) in texels.

    q3map2 maps a face with the classic Quake projection (map.cpp
    QuakeTextureVecs): on a floor s = x / scale + shift and t = -y / scale;
    on a face looking along y, s = x and t = -z; along x, s = y and t = -z.
    A negative scale mirrors the image (needed for lettering on faces that
    look toward -x or +y, which the projection shows mirrored)."""

    def __init__(self, shader, scale=0.5, shift=0):
        self.shader = shader
        self.scale = _pair(scale)
        self.shift = _pair(shift)
        if self.scale[0] == 0 or self.scale[1] == 0:
            raise ValueError("texture scale 0 on %s" % shader)

    @staticmethod
    def of(spec, default_scale):
        """A Side from a faces={} value: a shader name, (shader, scale) or
        (shader, scale, shift)."""
        if isinstance(spec, Side):
            return spec
        if isinstance(spec, str):
            return Side(spec, default_scale)
        spec = tuple(spec)
        if len(spec) == 2:
            return Side(spec[0], spec[1])
        if len(spec) == 3:
            return Side(spec[0], spec[1], spec[2])
        raise ValueError("face spec must be a shader, (shader, scale) or "
                         "(shader, scale, shift): %r" % (spec,))


def _face_points(mins, maxs, axis, sign):
    """Return the four corners of one axis-aligned face (any 3 define it)."""
    const = maxs[axis] if sign > 0 else mins[axis]
    a, b = [i for i in range(3) if i != axis]
    corners = []
    for va, vb in ((mins[a], mins[b]), (maxs[a], mins[b]),
                   (maxs[a], maxs[b]), (mins[a], maxs[b])):
        p = [0, 0, 0]
        p[axis] = const
        p[a] = va
        p[b] = vb
        corners.append(tuple(p))
    return corners


class Brush(object):
    """An axis-aligned box brush with a material per face."""

    def __init__(self, mins, maxs, shader, scale=0.5, faces=None, detail=False):
        self.mins = tuple(float(v) for v in mins)
        self.maxs = tuple(float(v) for v in maxs)
        for axis in range(3):
            if not self.mins[axis] < self.maxs[axis]:
                raise ValueError("brush %s-%s has no thickness on axis %s"
                                 % (fmt(self.mins), fmt(self.maxs), "xyz"[axis]))
        self.detail = bool(detail)
        self.group = None  # a Q3Map.group() it is written in, or None (worldspawn)
        self.sides = {}
        for key in _FACES:
            self.sides[key] = Side(shader, scale)
        for name, spec in (faces or {}).items():
            if name not in FACE_KEYS:
                raise ValueError("unknown face %r (use one of %s)"
                                 % (name, ", ".join(sorted(FACE_KEYS))))
            self.sides[FACE_KEYS[name]] = Side.of(spec, scale)

    def text(self, caulked=()):
        """The brush as .map text; faces in caulked are written as caulk."""
        flags = C_DETAIL if self.detail else 0
        lines = ["\t{"]
        for axis, sign in _FACES:
            normal = [0, 0, 0]
            normal[axis] = sign
            p0, p1, p2, _ = _face_points(self.mins, self.maxs, axis, sign)
            # q3map2 computes the plane normal as (p0 - p1) x (p2 - p1).
            computed = cross(sub(p0, p1), sub(p2, p1))
            if dot(computed, normal) < 0:
                p0, p2 = p2, p0  # flip winding so the normal faces outward
            side = self.sides[(axis, sign)]
            if (axis, sign) in caulked:
                side = Side(CAULK, side.scale, side.shift)
            lines.append(
                "\t\t( %s ) ( %s ) ( %s ) %s %g %g 0 %g %g %d 0 0"
                % (fmt(p0), fmt(p1), fmt(p2), side.shader, side.shift[0],
                   side.shift[1], side.scale[0], side.scale[1], flags))
        lines.append("\t}")
        return "\n".join(lines)

    def describe(self):
        shaders = sorted(set(s.shader for s in self.sides.values()))
        return "%s (%s)-(%s)" % ("/".join(shaders), fmt(self.mins), fmt(self.maxs))


def box(mins, maxs, shader, scale=0.5, faces=None, detail=False):
    """Emit a single axis-aligned box brush as map text.

    The plane winding for each face is corrected so its normal points out of
    the solid, regardless of how the corners happen to be ordered. faces
    maps a face name ("top", "north", "+x", ...) to a shader, (shader,
    scale) or (shader, scale, shift) for that face alone."""
    return "\t// brush\n" + Brush(mins, maxs, shader, scale, faces, detail).text()


# ---------------------------------------------------------------------------
# what the game and q3map2 say (read from the repo, so the checks follow it)
# ---------------------------------------------------------------------------
# Brush contents bits (code/qcommon/surfaceflags.h) and the game's masks
# (bg_public.h: MASK_SOLID = CONTENTS_SOLID, MASK_PLAYERSOLID = SOLID |
# PLAYERCLIP | BODY).
CONTENTS_SOLID = 1
CONTENTS_PLAYERCLIP = 0x10000
MASK_SOLID = CONTENTS_SOLID
MASK_PLAYERSOLID = CONTENTS_SOLID | CONTENTS_PLAYERCLIP

# q3map2 -game quake3 (games.cpp): a shader starts CONTENTS_SOLID, and these
# surfaceparms clear it (playerclip also sets CONTENTS_PLAYERCLIP). A brush's
# contents are every face's OR'ed together (brush.cpp SetBrushContents).
_PARM_CLEARS_SOLID = {"nonsolid", "playerclip", "trigger", "water", "slime", "lava",
                      "nodrop", "origin", "areaportal", "clusterportal", "donotenter",
                      "botclip", "monsterclip", "fog"}
# A face drawn with one of these never gets caulked automatically.
_PARM_SPECIAL = {"nodraw", "sky", "ladder", "trans", "nonsolid", "playerclip", "trigger",
                 "water", "slime", "lava", "fog", "nodrop", "origin", "areaportal", "hint",
                 "skip", "structural"} | _PARM_CLEARS_SOLID

# Numbers the server uses where it places things (cited) - not in headers.
SPAWN_LIFT = 9  # origin[2] += 9: g_client.c:247,256,294,330; g_team.c:1028
SPAWN_PUTDOWN = 32  # down[2] -= 32: g_client.c:1261
ITEM_DROP = 4096  # FinishSpawningItem's drop: g_items.c:1060
BOMB_FLOOR = 128  # SND_ShowBomb rests the case on a floor 128 below: g_snd.c:172
LADDER_MARK_FLOOR = 64  # mapcheck's ladder marker looks 64 down for its floor

SPAWN_CLASSES = {
    # class -> the spots that are taken at the same time (SpotWouldTelefrag
    # skips a spot any client's box touches, whatever its team: g_client.c:
    # 82-98; g_team.c:993-996). S&D spawns both teams on their starts in one
    # loop at the round start (SND_StartRound, g_snd.c:637), so the red and
    # blue starts are one set.
    "info_player_deathmatch": "dm", "info_player_start": "dm",
    "team_CTF_redplayer": "teamstart", "team_CTF_blueplayer": "teamstart",
    "team_CTF_redspawn": "teamspawn", "team_CTF_bluespawn": "teamspawn",
}
# bg_itemlist classnames (bg_misc.c), spawned by G_CallSpawn (g_spawn.c:279-284)
_ITEM_PREFIXES = ("weapon_", "ammo_", "item_", "holdable_")
_ITEM_CLASSES = {"team_CTF_redflag", "team_CTF_blueflag", "team_CTF_neutralflag"}


def is_item(classname):
    return classname.startswith(_ITEM_PREFIXES) or classname in _ITEM_CLASSES


_DEFINE_RE = r"^\s*#\s*define\s+%s\s+\(?\s*(-?\d+)\s*\)?"


class Game(object):
    """The game's boxes (bg_public.h) and Peace's shaders (scripts/*.shader)."""

    def __init__(self, root=ROOT):
        root = Path(root)
        header = root / "code" / "game" / "bg_public.h"
        try:
            text = header.read_text(encoding="latin-1")
        except OSError:
            raise MapError(["the game's file %s cannot be read, and the room's sizes come from it: this "
                            "copy of Peace is incomplete - get a fresh one (git pull), or give mapgen.py "
                            "the Peace folder with --root" % header])

        def define(name):
            m = re.search(_DEFINE_RE % name, text, re.M)
            if not m:
                raise MapError(["the game's file %s does not give %s, which the room's sizes come "
                                "from - get a fresh copy of Peace (git pull)" % (header, name)])
            return int(m.group(1))

        # The player box: -PLAYER_WIDTH..PLAYER_WIDTH, MINS_Z..DEFAULT_HEIGHT
        # (g_client.c:28-29, bg_public.h:55-57); the item box: +-ITEM_RADIUS
        # (g_items.c:1043-1044, bg_public.h:41).
        self.player_width = define("PLAYER_WIDTH")
        self.mins_z = define("MINS_Z")
        self.default_height = define("DEFAULT_HEIGHT")
        self.item_radius = define("ITEM_RADIUS")

        self.assets = root / "assets" / "baseq3"
        self.shaders = {}  # name without "textures/" -> set of surfaceparms
        scripts = self.assets / "scripts"
        if not scripts.is_dir():
            raise MapError(["the folder %s, which says what each of Peace's textures is, is not "
                            "there: this copy of Peace is incomplete - get a fresh one (git pull), or "
                            "give mapgen.py the Peace folder with --root" % scripts])
        for path in sorted(scripts.glob("*.shader")):
            self._parse_shaders(path.read_text(encoding="latin-1"))

    def _parse_shaders(self, text):
        text = re.sub(r"//[^\n]*", "", text)
        tokens = re.findall(r"[{}]|[^\s{}]+", text)
        i, n = 0, len(tokens)
        while i < n:
            name = tokens[i]
            i += 1
            if i >= n or tokens[i] != "{":
                continue
            depth, parms = 0, set()
            while i < n:
                tok = tokens[i]
                if tok == "{":
                    depth += 1
                elif tok == "}":
                    depth -= 1
                    if depth == 0:
                        i += 1
                        break
                elif depth == 1 and tok.lower() == "surfaceparm" and i + 1 < n:
                    parms.add(tokens[i + 1].lower())
                i += 1
            key = name.lower()
            if key.startswith("textures/"):
                self.shaders[key[len("textures/"):]] = parms

    def shader_known(self, shader):
        if shader.lower() in self.shaders:
            return True
        # an image with no script is an implicit, solid shader (q3map2)
        base = self.assets / "textures" / shader
        return any(base.with_suffix(ext).is_file() for ext in (".tga", ".jpg", ".png"))

    def parms(self, shader):
        return self.shaders.get(shader.lower(), set())

    def contents(self, shader):
        parms = self.parms(shader)
        c = 0 if parms & _PARM_CLEARS_SOLID else CONTENTS_SOLID
        if "playerclip" in parms:
            c |= CONTENTS_PLAYERCLIP
        return c

    def player_box(self):
        w = self.player_width
        return (-w, -w, self.mins_z), (w, w, self.default_height)

    def item_box(self):
        r = self.item_radius
        return (-r, -r, -r), (r, r, r)


_GAME = None


def game():
    global _GAME
    if _GAME is None:
        _GAME = Game()
    return _GAME


# ---------------------------------------------------------------------------
# the map
# ---------------------------------------------------------------------------
# the shader of a face line: ( p0 ) ( p1 ) ( p2 ) shader ...
_FACE_SHADER_RE = re.compile(r"^\s*\([^)]*\)\s*\([^)]*\)\s*\([^)]*\)\s*(\S+)", re.M)


def _overlap(amin, amax, bmin, bmax):
    """Closed boxes overlap: the engine counts a box touching a brush as in
    it (cm_trace.c CM_TestBoxInBrush returns only for d1 > 0)."""
    return all(amin[i] <= bmax[i] and amax[i] >= bmin[i] for i in range(3))


def _overlap_xy_strict(amin, amax, bmin, bmax):
    """Whether a box dropped straight down meets a brush: it must reach over
    it by more than an edge (a point counts on the brush's edge)."""
    for i in range(2):
        if amin[i] == amax[i]:
            if not bmin[i] <= amin[i] <= bmax[i]:
                return False
        elif not (amin[i] < bmax[i] and amax[i] > bmin[i]):
            return False
    return True


class Group(object):
    """A func_group (Q3Map.group): its brushes are world brushes to q3map2,
    which merges func_groups into the world, and to every check here; only
    the group's keys set them apart."""

    def __init__(self, m, keys):
        self.map = m
        self.keys = dict((k, str(v)) for k, v in keys.items())

    def box(self, mins, maxs, shader, scale=0.5, faces=None, detail=False):
        b = self.map.box(mins, maxs, shader, scale, faces, detail)
        b.group = self
        return b


class Q3Map(object):
    """Accumulates worldspawn brushes plus point entities."""

    def __init__(self, **worldkeys):
        self.world_keys = {"classname": "worldspawn"}
        self.world_keys.update(worldkeys)
        # Brush objects; plain strings (brush text made elsewhere) are written
        # as they are but cannot be checked or caulked.
        self.world_brushes = []
        self.entities = []
        self.groups = []

    def box(self, mins, maxs, shader, scale=0.5, faces=None, detail=False):
        b = Brush(mins, maxs, shader, scale, faces, detail)
        self.world_brushes.append(b)
        return b

    def group(self, **keys):
        """A func_group with these keys (for example "_samplesize", q3map2's
        lightmap sample size for its brushes: map.cpp). Its brushes are
        written after the point entities, so those keep their Radiant
        numbers."""
        g = Group(self, keys)
        self.groups.append(g)
        return g

    def entity(self, classname, origin=None, **keys):
        e = {"classname": classname}
        if origin is not None:
            e["origin"] = "%g %g %g" % tuple(origin)
        for k, v in keys.items():
            e[k] = str(v)
        self.entities.append(e)
        return e

    # --- checks ------------------------------------------------------------
    def _brushes(self):
        return [(n, b) for n, b in enumerate(self.world_brushes) if isinstance(b, Brush)]

    def brush_contents(self, b, g):
        c = 0
        for side in b.sides.values():
            c |= g.contents(side.shader)
        return c

    def validate(self, g=None):
        """Every reason this map must not be written, as messages naming the
        entity (Radiant's numbers: worldspawn 0, then the order here)."""
        g = g or game()
        errors = []
        brushes = self._brushes()
        for n, b in brushes:
            for key, side in sorted(b.sides.items()):
                if not g.shader_known(side.shader):
                    errors.append(
                        "ERROR entity 0 worldspawn brush %d: %s face uses shader '%s', which Peace "
                        "does not ship (no textures/%s in assets/baseq3/scripts/*.shader and no image) "
                        "- use a peace_dev/* or common/* shader" % (n, _FACE_LABEL[key], side.shader,
                                                                     side.shader))
        # brush text made elsewhere: its shaders are checked all the same
        for n, b in enumerate(self.world_brushes):
            if isinstance(b, Brush):
                continue
            for shader in sorted(set(_FACE_SHADER_RE.findall(str(b)))):
                if not g.shader_known(shader):
                    errors.append(
                        "ERROR entity 0 worldspawn brush %d: a face uses shader '%s', which Peace does "
                        "not ship - use a peace_dev/* or common/* shader" % (n, shader))
        contents = dict((n, self.brush_contents(b, g)) for n, b in brushes)
        pmins, pmaxs = g.player_box()
        imins, imaxs = g.item_box()

        def blocking(mask):
            return [(n, b) for n, b in brushes if contents[n] & mask]

        player_solid = blocking(MASK_PLAYERSOLID)
        solid = blocking(MASK_SOLID)

        def hits(at, lo, hi, among):
            amin = tuple(at[i] + lo[i] for i in range(3))
            amax = tuple(at[i] + hi[i] for i in range(3))
            return [(n, b) for n, b in among if _overlap(amin, amax, b.mins, b.maxs)]

        def floor_below(at, lo, hi, among, reach):
            """The highest brush top the box lands on, dropped from at at most
            reach units, or None."""
            amin = tuple(at[i] + lo[i] for i in range(3))
            amax = tuple(at[i] + hi[i] for i in range(3))
            best = None
            for n, b in among:
                if not _overlap_xy_strict(amin, amax, b.mins, b.maxs):
                    continue
                if b.maxs[2] <= amin[2] and b.maxs[2] >= amin[2] - reach:
                    if best is None or b.maxs[2] > best:
                        best = b.maxs[2]
            return best

        spawned = []
        for num, e in enumerate(self.entities, 1):
            cls = e.get("classname", "")
            if "origin" not in e:
                continue
            try:
                origin = tuple(float(v) for v in e["origin"].split())
                if len(origin) != 3:
                    raise ValueError
            except ValueError:
                errors.append("ERROR entity %d %s: origin '%s' is not three numbers"
                              % (num, cls, e["origin"]))
                continue
            where = "ERROR entity %d %s (%s)" % (num, cls, fmt(origin))
            if cls in SPAWN_CLASSES:
                lifted = (origin[0], origin[1], origin[2] + SPAWN_LIFT)
                inside = hits(lifted, pmins, pmaxs, player_solid)
                for n, b in inside:
                    errors.append(
                        "%s: the player box (%d x %d x %d, origin %d above the feet) overlaps brush %d "
                        "%s where the server puts it, %d above the origin (g_client.c:256, "
                        "g_team.c:1028): players would spawn stuck - move it into the open, with "
                        "%d units clear on every side" % (
                            where, 2 * g.player_width, 2 * g.player_width,
                            g.default_height - g.mins_z, -g.mins_z, n, b.describe(), SPAWN_LIFT,
                            g.player_width))
                if not inside and floor_below(lifted, pmins, pmaxs, player_solid,
                                              SPAWN_PUTDOWN) is None:
                    errors.append(
                        "%s: no floor within %d units under the player box: the server lifts a spawn "
                        "%d and puts it down at most %d (g_client.c:1253-1266), so the player would "
                        "hang in the air - put the origin %d above a floor" % (
                            where, SPAWN_PUTDOWN - SPAWN_LIFT, SPAWN_LIFT, SPAWN_PUTDOWN, -g.mins_z))
                spawned.append((num, cls, origin))
            elif is_item(cls):
                inside = hits(origin, imins, imaxs, solid)
                for n, b in inside:
                    errors.append(
                        "%s: the item box (%d units each way) overlaps brush %d %s, so the game frees "
                        "the item (FinishSpawningItem startsolid, g_items.c:1061-1066) - move it into "
                        "the open, its origin at least %d above the floor" % (
                            where, g.item_radius, n, b.describe(), g.item_radius + 1))
                suspended = int(float(e.get("spawnflags", "0"))) & 1
                if not inside and not suspended and \
                        floor_below(origin, imins, imaxs, solid, ITEM_DROP) is None:
                    errors.append(
                        "%s: no floor under the item: it drops %d units and falls out of the world "
                        "(g_items.c:1059-1071) - put a floor under it, or set spawnflags 1 "
                        "(suspended)" % (where, ITEM_DROP))
            else:
                for n, b in hits(origin, (0, 0, 0), (0, 0, 0), solid):
                    errors.append("%s: the origin is inside brush %d %s - move it into the open"
                                  % (where, n, b.describe()))
                if cls == "peace_bombsite" and \
                        floor_below(origin, (0, 0, 0), (0, 0, 0), solid, BOMB_FLOOR) is None:
                    errors.append(
                        "%s: no floor within %d below the site: a bomb planted here hangs in the air "
                        "(SND_ShowBomb, g_snd.c:166-177) - put the origin just above the floor it "
                        "marks" % (where, BOMB_FLOOR))
                if e.get("targetname", "").lower().startswith("check_ladder") and \
                        floor_below(origin, (0, 0, 0), (0, 0, 0), player_solid,
                                    LADDER_MARK_FLOOR) is None:
                    errors.append(
                        "%s: ladder marker more than %d above any floor - put it just above the "
                        "floor in front of the ladder" % (where, LADDER_MARK_FLOOR))
        # spots of one set that block each other (SpotWouldTelefrag; the
        # mapcheck's rule: player boxes closer than 2 * width + 1 and a height)
        w = 2 * g.player_width + 1
        h = g.default_height - g.mins_z + 1
        for i, (na, ca, oa) in enumerate(spawned):
            for nb, cb, ob in spawned[i + 1:]:
                if SPAWN_CLASSES[ca] != SPAWN_CLASSES[cb]:
                    continue
                if abs(oa[0] - ob[0]) <= w and abs(oa[1] - ob[1]) <= w and abs(oa[2] - ob[2]) <= h:
                    errors.append(
                        "ERROR entity %d %s (%s): overlaps spawn point %d (%s): while a player stands "
                        "on one the game skips the other (SpotWouldTelefrag, g_client.c:82-98) - keep "
                        "them at least %d units apart" % (nb, cb, fmt(ob), na, fmt(oa), w + 1))
        return errors

    # --- hidden faces -------------------------------------------------------
    def hidden_faces(self, g=None):
        """{brush index: set of (axis, sign)} for faces nobody can see: drawn
        with an ordinary material and either covered flat by another opaque
        solid brush, or on the outside of the whole map."""
        g = g or game()
        brushes = self._brushes()
        if not brushes:
            return {}
        lo = [min(b.mins[i] for _, b in brushes) for i in range(3)]
        hi = [max(b.maxs[i] for _, b in brushes) for i in range(3)]

        def opaque(b):
            return all(g.contents(s.shader) & CONTENTS_SOLID and "trans" not in g.parms(s.shader)
                       for s in b.sides.values())

        occluders = [(n, b) for n, b in brushes if opaque(b)]
        hidden = {}
        for n, b in brushes:
            for (axis, sign), side in b.sides.items():
                parms = g.parms(side.shader)
                ordinary = not (parms & _PARM_SPECIAL)
                # a sky face is caulked only on the outside of the map; tool
                # faces, ladders and see-through faces are never touched
                if not ordinary and "sky" not in parms:
                    continue
                if not ordinary and parms & (_PARM_SPECIAL - {"sky"}):
                    continue
                plane = b.maxs[axis] if sign > 0 else b.mins[axis]
                others = [i for i in range(3) if i != axis]
                outside = plane == (hi[axis] if sign > 0 else lo[axis])
                covered = False
                if not outside and ordinary:
                    for m, c in occluders:
                        if m == n:
                            continue
                        start = c.mins[axis] if sign > 0 else c.maxs[axis]
                        if start != plane:
                            continue
                        if all(c.mins[i] <= b.mins[i] and c.maxs[i] >= b.maxs[i] for i in others):
                            covered = True
                            break
                if outside or covered:
                    hidden.setdefault(n, set()).add((axis, sign))
        return hidden

    def render(self, validate=True, caulk=True, header=None):
        """The map as text. validate=True raises MapError instead of
        returning a map with problems. header: the first line (mapgen's own
        HEADER unless given: a map someone else owns must not carry it)."""
        g = game() if (validate or caulk) else None
        if validate:
            errors = self.validate(g)
            if errors:
                raise MapError(errors)
        hidden = self.hidden_faces(g) if caulk else {}
        out = [HEADER if header is None else header, "// entity 0", "{"]
        for k, v in self.world_keys.items():
            out.append('"%s" "%s"' % (k, v))

        def brushes(group):
            k = 0
            for n, b in enumerate(self.world_brushes):
                if getattr(b, "group", None) is not group:
                    continue
                out.append("// brush %d" % k)
                out.append(b.text(hidden.get(n, ())) if isinstance(b, Brush) else b)
                k += 1
        brushes(None)
        out.append("}")
        for i, e in enumerate(self.entities, 1):
            out.append("// entity %d" % i)
            out.append("{")
            for k, v in e.items():
                out.append('"%s" "%s"' % (k, v))
            out.append("}")
        for i, grp in enumerate(self.groups, len(self.entities) + 1):
            out.append("// entity %d" % i)
            out.append("{")
            out.append('"classname" "func_group"')
            for k, v in grp.keys.items():
                out.append('"%s" "%s"' % (k, v))
            brushes(grp)
            out.append("}")
        return "\n".join(out) + "\n"


# The first line of every map mapgen writes. Radiant drops comments when it
# saves, so a map without it was edited in Radiant (or by hand).
HEADER = "// Generated by mapgen.py - do not hand-edit; edit the script."


def _cuts(lo, hi, tile):
    """lo, the points that split lo..hi into equal pieces no longer than
    tile (on a 16-unit grid), and hi."""
    n = max(1, -(-int(hi - lo) // int(tile)))
    inner = [lo + int(round((hi - lo) * i / n / 16.0)) * 16 for i in range(1, n)]
    return [lo] + inner + [hi]


def shell(m, mins, maxs, thickness, floor=FLOOR, wall=WALL, ceiling=CEIL, tile=1024):
    """A sealed room: floor slab, ceiling slab and four walls around the
    interior mins..maxs. Faces toward the outside come out as caulk.

    Slabs and walls longer than tile are split into pieces: q3map2 gives one
    face one lightmap of at most 128 x 128 luxels (16 units each by default),
    so a 2048-unit floor face would make it coarsen the whole floor."""
    (x0, y0, z0), (x1, y1, z1), t = mins, maxs, thickness
    xs, ys = _cuts(x0, x1, tile), _cuts(y0, y1, tile)
    xs[0] -= t
    xs[-1] += t
    ys[0] -= t
    ys[-1] += t
    for xa, xb in zip(xs, xs[1:]):
        for ya, yb in zip(ys, ys[1:]):
            m.box((xa, ya, z0 - t), (xb, yb, z0), floor)              # floor slab
            m.box((xa, ya, z1), (xb, yb, z1 + t), ceiling)            # ceiling slab
    for ya, yb in zip(ys, ys[1:]):
        m.box((x0 - t, ya, z0), (x0, yb, z1), wall)                   # west wall
        m.box((x1, ya, z0), (x1 + t, yb, z1), wall)                   # east wall
    for xa, xb in zip([x0] + xs[1:-1], xs[1:-1] + [x1]):
        m.box((xa, y0 - t, z0), (xb, y0, z1), wall)                   # south wall
        m.box((xa, y1, z0), (xb, y1 + t, z1), wall)                   # north wall


def ladder_face(edge):
    """The material of a 64-wide ladder face: one 64-texel tile across (scale
    1.0), its rails on the face's edges, and a rung every 16 units (scale
    0.5). edge is the face's lowest x (a face looking along y) or y (along
    x): q3map2 maps s = x or y there (Side), so the tile starts at the edge
    when it is shifted (-edge) mod 64."""
    return (LADDER, (1.0, 0.5), ((-edge) % 64, 0))


# ---------------------------------------------------------------------------
# Map: dm_outpost - a small modern-military free-for-all arena.
# Interior is a sealed 1024x1024 room, 448 tall, with a raised central
# command platform (rocket launcher) reached by stairs on two sides, plus
# crate cover and perimeter weapon/health placement.
# ---------------------------------------------------------------------------
PLATE = TRIM      # the platform's cap: hazard-striped edges around a floor top


def build_outpost():
    m = Q3Map(message="Outpost",
              _ambient="16",     # base fill light so nothing is pure black
              _minlight="24")

    R = 512        # interior half-extent (X and Y span -512..512)
    H = 448        # interior height
    T = 32         # wall / slab thickness

    # --- shell -------------------------------------------------------------
    shell(m, (-R, -R, 0), (R, R, H), T)

    # --- central command platform -----------------------------------------
    P = 192        # platform half-extent
    PH = 96        # platform top height
    m.box((-P, -P, 0), (P, P, PH), CRATE, faces={"top": FLOOR})
    m.box((-P + 8, -P + 8, PH), (P - 8, P - 8, PH + 2), PLATE,
          faces={"top": FLOOR})                                    # top trim cap

    # stairs up the south and north faces (6 steps of 16, 24 deep, 192 wide)
    for i in range(6):
        height = 16 * (i + 1)
        depth = 24
        # south stairs ascend going north toward the platform
        ys = -P - depth * (6 - i)
        m.box((-96, ys, 0), (96, ys + depth, height), CRATE,
              faces={"top": FLOOR, "south": TRIM})
        # north stairs ascend going south toward the platform
        yn = P + depth * (5 - i)
        m.box((-96, yn, 0), (96, yn + depth, height), CRATE,
              faces={"top": FLOOR, "north": TRIM})

    # --- crate cover scattered around the floor ----------------------------
    crates = [
        ((-400, -96, 0), (-336, 96, 48)),   # west
        ((336, -96, 0), (400, 96, 48)),     # east
        ((-96, -400, 0), (96, -336, 56)),   # south
        ((-96, 336, 0), (96, 400, 56)),     # north
        ((-420, -420, 0), (-356, -356, 40)),  # SW corner step-up
        ((356, 356, 0), (420, 420, 40)),      # NE corner step-up
    ]
    for mn, mx in crates:
        m.box(mn, mx, CRATE, detail=True)

    # --- spawns (6, ringing the arena, facing the centre) ------------------
    # The SW and NE spawns used to sit inside the corner step-ups; they now
    # stand on the floor beside them, against the south and north walls.
    spawns = [
        ((-300, -460, 24), 90), ((420, -420, 24), 135),
        ((-420, 420, 24), 315), ((300, 460, 24), 270),
        ((0, -440, 24), 90), ((0, 440, 24), 270),
    ]
    for origin, ang in spawns:
        m.entity("info_player_deathmatch", origin, angle=ang)
    # intermission camera looking down over the platform
    m.entity("info_player_intermission", (0, -300, 360), angles="35 90 0")

    # --- weapons -----------------------------------------------------------
    # Only Peace's guns with Peace art (bg_misc.c world models that are in
    # assets/baseq3), so a Peace-only install draws them: the M300 on the
    # platform, the M16 on the floor west and east, the G19 on the south and
    # north cover crates. No ammo_* boxes: Peace's ps->ammo[] is the loaded
    # magazine (BG_GetSlot, bg_pmove.c:3881), so Add_Ammo (g_items.c:209-215)
    # would overfill it. No health or armor: MW2 has no such pickups, and
    # their models are retail Quake 3 files.
    m.entity("weapon_m40a3", (0, 0, PH + 24))                      # platform prize
    m.entity("weapon_m16", (-440, 0, 40))
    m.entity("weapon_m16", (440, 0, 40))
    m.entity("weapon_g19", (0, -368, 80))                          # on the south crate
    m.entity("weapon_g19", (0, 368, 80))                           # on the north crate

    # --- lighting ----------------------------------------------------------
    for x in (-320, 0, 320):
        for y in (-320, 0, 320):
            m.entity("light", (x, y, H - 48), light=300)
    m.entity("light", (0, 0, PH + 160), light=260, _color="0.9 0.95 1.0")

    return m


# ---------------------------------------------------------------------------
# Map: box2guns - the smallest useful test map. A sealed, lit square room
# with two facing spawns and a pair of weapons, nothing else. Parameterised
# so any weapon pairing / room size is a one-line change - handy for trying
# out the mod's arsenal in isolation.
# ---------------------------------------------------------------------------
def build_box(name="box2guns", size=384, height=256,
              weapons=("weapon_rocketlauncher", "weapon_railgun")):
    m = Q3Map(message=name, _minlight="32")
    R, H, T = size, height, 16

    # sealed shell: floor, ceiling, 4 walls
    shell(m, (-R, -R, 0), (R, R, H), T)

    # two spawns near opposite walls, facing each other along +/-X
    sx = R - 128
    m.entity("info_player_deathmatch", (-sx, 0, 24), angle=0)
    m.entity("info_player_deathmatch", (sx, 0, 24), angle=180)

    # the two weapons, flanking the centre
    w0, w1 = weapons
    m.entity(w0, (-128, 0, 24))
    m.entity(w1, (128, 0, 24))

    # spectators and the end of the game look over the room from a corner
    # (without one they get a spawn spot's view: g_main.c:971-973)
    m.entity("info_player_intermission", (-R + 64, -R + 64, H - 64),
             angles="25 45 0")

    # one ceiling light so the room isn't black
    m.entity("light", (0, 0, H - 32), light=300)
    return m


# ---------------------------------------------------------------------------
# Map: peace_sd_starter - a compact Search & Destroy map built to Peace's
# S&D rules (code/game/g_snd.c, dev/SEARCH_AND_DESTROY.md):
#   - attackers start on team_CTF_redplayer, defenders on team_CTF_blueplayer
#     (G_SNDSpawnTeam, g_snd.c:259-262), every player of a side at once, so
#     eight starts a side for 6v6 with room to spare;
#   - two peace_bombsite: "site" 0 (A) and 1 (B), default radius 72, the
#     origin 30 above the floor it marks, in the open on the defenders' half;
#   - info_player_deathmatch spots too, so the map also plays FFA and TDM.
# Layout (north is +y): attackers spawn in the south, defenders in the
# north. A wall across the middle has three lanes: west to site A (an open
# yard), east to site B (under a roof), and the middle to a tower between the
# sites, climbed by a ladder from the south and stairs from the north. The
# sky lights the map (textures/peace_dev/sky); lamps light the shade.
# ---------------------------------------------------------------------------
def build_sd_starter():
    m = Q3Map(message="Peace S&D Starter", _minlight="16")
    # interior half extents, height, slab. The floor is one lightmap: q3map2
    # merges a plane's faces into one of at most 128 x 128 luxels of 16 units,
    # so the interior stays under 2032 units each way (2016 x 1792).
    X, Y, H, T = 896, 1008, 384, 16

    # --- shell: walls under an open sky -------------------------------------
    shell(m, (-X, -Y, 0), (X, Y, H), T, ceiling=SKY)

    # --- the middle wall and its three lanes (west, mid, east: 256 wide) -----
    for x0, x1 in ((-X, -640), (-384, -128), (128, 384), (640, X)):
        m.box((x0, -128, 0), (x1, 128, 256), WALL, faces={"top": TRIM})

    # --- the tower between the sites: ladder south, stairs north -----------
    m.box((-128, 384, 0), (128, 576, 128), WALL, faces={"top": FLOOR})
    # the ladder: only its front (south) face is climbable (surfaceparm
    # ladder)
    m.box((-32, 368, 0), (32, 384, 128), TRIM, faces={"south": ladder_face(-32)})
    for k in range(1, 8):                     # 7 steps of 16, 32 deep
        y = 576 + 32 * (k - 1)
        m.box((-64, y, 0), (64, y + 32, 128 - 16 * k), WALL,
              faces={"top": FLOOR, "north": TRIM})

    # --- site A: an open yard in the north-west -----------------------------
    # the pad: one site_a tile (128 px at scale 1.0) on a 128-aligned square
    m.box((-640, 512, 0), (-512, 640, 2), TRIM, faces={"top": (SITE_A, 1.0)})
    # a sign on the west wall, facing the site (+x face: s runs with +y)
    m.box((-X, 512, 128), (-X + 8, 640, 256), TRIM, faces={"east": (SITE_A, 1.0)})
    m.box((-768, 640, 0), (-704, 704, 64), CRATE, detail=True)
    m.box((-768, 640, 64), (-704, 704, 128), CRATE, detail=True)
    m.box((-448, 576, 0), (-384, 640, 64), CRATE, detail=True)
    m.box((-320, 704, 0), (-256, 768, 64), CRATE, detail=True)
    m.box((-704, 352, 0), (-512, 384, 48), WALL, faces={"top": TRIM}, detail=True)

    # --- site B: under a roof in the north-east ------------------------------
    m.box((512, 512, 0), (640, 640, 2), TRIM, faces={"top": (SITE_B, 1.0)})
    # sign on the east wall, facing west: -x faces show s mirrored, so the
    # scale is -1 to read the letter the right way round
    m.box((X - 8, 512, 128), (X, 640, 256), TRIM, faces={"west": (SITE_B, (-1.0, 1.0))})
    m.box((448, 448, 192), (768, 768, 208), TRIM, faces={"bottom": CEIL})   # roof
    for x0, y0 in ((448, 448), (736, 448), (448, 736), (736, 736)):
        m.box((x0, y0, 0), (x0 + 32, y0 + 32, 192), WALL)                     # pillars
    m.box((672, 576, 0), (736, 640, 64), CRATE, detail=True)
    m.box((352, 640, 0), (416, 704, 64), CRATE, detail=True)
    m.box((512, 320, 0), (704, 352, 48), WALL, faces={"top": TRIM}, detail=True)

    # --- cover in the middle and on the attackers' half ----------------------
    m.box((-224, 224, 0), (-160, 288, 64), CRATE, detail=True)
    m.box((160, 256, 0), (224, 320, 64), CRATE, detail=True)
    m.box((-64, -480, 0), (0, -416, 64), CRATE, detail=True)
    m.box((0, -480, 0), (64, -416, 64), CRATE, detail=True)
    m.box((-576, -384, 0), (-512, -320, 64), CRATE, detail=True)
    m.box((512, -320, 0), (576, -256, 64), CRATE, detail=True)
    m.box((-448, -736, 0), (-192, -704, 48), WALL, faces={"top": TRIM}, detail=True)
    m.box((192, -736, 0), (448, -704, 48), WALL, faces={"top": TRIM}, detail=True)
    m.box((-X, -576, 0), (-704, -384, 192), WALL, faces={"top": TRIM})     # SW block
    m.box((704, -576, 0), (X, -384, 192), WALL, faces={"top": TRIM})       # SE block

    # --- S&D ------------------------------------------------------------------
    m.entity("peace_bombsite", (-576, 576, 32), site=0)
    m.entity("peace_bombsite", (576, 576, 32), site=1)
    for y in (-944, -864):
        for x in (-288, -96, 96, 288):
            m.entity("team_CTF_redplayer", (x, y, 24), angle=90)
    for y in (864, 944):
        for x in (-288, -96, 96, 288):
            m.entity("team_CTF_blueplayer", (x, y, 24), angle=270)

    # --- FFA / TDM -----------------------------------------------------------
    for origin, ang in (((-768, -800, 24), 45), ((768, -800, 24), 135),
                        ((-256, -624, 24), 90), ((256, -624, 24), 90),
                        ((-512, 256, 24), 0), ((512, 256, 24), 180),
                        ((-768, 800, 24), 315), ((768, 800, 24), 225)):
        m.entity("info_player_deathmatch", origin, angle=ang)

    # spectators and the end of the game look north over the middle wall
    m.entity("info_player_intermission", (0, -704, 320), angles="15 90 0")

    # walking north from here meets the ladder (the map checker's ladder test)
    m.entity("info_null", (0, 320, 24), targetname="check_ladder1", angle=90)

    # --- lamps for the shade (the sky does the rest) --------------------------
    m.entity("light", (576, 512, 176), light=250)
    m.entity("light", (576, 704, 176), light=250)
    for x in (-768, -256, 256, 768):
        m.entity("light", (x, 160, 192), light=200)
    return m


# ---------------------------------------------------------------------------
# Map: peace_sd_kilnyard ("Kilnyard") - a three-lane Search and Destroy map.
# North is +y, east +x, z = 0 the ground; MW2 units. Attackers start in the
# south (team_CTF_redplayer), defenders in the north (team_CTF_blueplayer).
# Lanes: west (the drying racks) to site A, a covered drying shed; mid
# through or over the kiln to the north plaza and its links to both sites;
# east (the pallet yard) to site B, an open loading dock. Interior 4064 x
# 4064 under a sky at 512.
#
# Lightmaps: q3map2's light stage puts every coplanar surface whose bounds
# touch into one raw lightmap, whatever its brush or shader, and coarsens the
# sample size until that fits 128 x 128 luxels (lightmaps_ydnar.cpp
# AddSurfaceToRawLightmap, then the samplesize loop), so cutting the 4064-wide
# ground into tiles alone would still light it at 33 units a luxel. Touching
# ground tiles (and outer wall pieces) get different sample sizes, 16 (the
# worldspawn's) to 12, in func_groups with "_samplesize", so no two ever
# share a raw lightmap and each one fits at its own size.
#
# Cover heights, against MW2's body (70 standing, eye 60; 50 crouched, eye
# 40; 30 prone, eye 11). The real Pmove's standing jump rises 41.3 at 125 fps
# (8 ms commands) and 46.4 at 333 fps (3 ms, the most at any command length):
#   50  low cover: a crouched player (eye 40, top 50) is hidden, a standing
#       one shoots over; too high to jump onto at any frame rate
#   44  the drying window's sill (lintel 104), a player clip in the opening:
#       a look through, never a way through; crouched, the eye is under it;
#       and A rack 1 in front of it, under a clip cap
#   56  chest cover: hides a crouched player whole (50); standing, only the
#       head clears it (56..70)
#   72  hides a standing player (70)
#   112 a stack: blocks every standing line and cannot be climbed
#   160 a lane's centrepiece / the kiln: blocks lines from the kiln roof too
#   256 spawn walls, 320 buildings: never seen over, never reached
# Cover a jump from a raised floor (the docks at 48, the kiln roof at 160)
# would land on has a player-clip cap over it: bullets and sight pass.
#
# Structure for vis: the buildings, walls, the kiln and the lane centrepieces
# are structural; everything a standing eye sees over (cover, parapets,
# docks, stairs and steps, pads, signs, ladders, the window sill) and the
# shed's posts are detail, so they cut no leaf; two hint planes (160, 320)
# keep the ground's leaves apart from the air above it.
# ---------------------------------------------------------------------------
BRICK = "peace_dev/brick"
CONCRETE = "peace_dev/concrete"
METAL = "peace_dev/metal"
CLAY = "peace_dev/clay"


def build_sd_kilnyard():
    m = Q3Map(message="Kilnyard", _minlight="16")
    X, Y, H, T = 2032, 2032, 512, 16
    BH = 320    # building blocks
    SH = 256    # spawn walls
    LOW = 50    # low cover (see above)

    def wall(x0, y0, x1, y1, h, shader=BRICK):
        # a thin wall's top is a hazard-striped edge; a block's is a roof
        top = TRIM if min(x1 - x0, y1 - y0) <= 64 else (METAL if shader == METAL else CONCRETE)
        m.box((x0, y0, 0), (x1, y1, h), shader, faces={"top": top})

    def cover(x0, y0, x1, y1, h, shader=CRATE):
        m.box((x0, y0, 0), (x1, y1, h), shader, detail=True)

    # the big coplanar pieces (ground tiles, outer walls), given sample sizes
    # so that no two touching ones share a size (above)
    samples = (16, 15, 14, 13, 12)
    planes = []

    def floor(x0, y0, x1, y1, shader):
        xs, ys = _cuts(x0, x1, 1024), _cuts(y0, y1, 1024)
        for xa, xb in zip(xs, xs[1:]):
            for ya, yb in zip(ys, ys[1:]):
                planes.append(("ground", (xa, ya, -T), (xb, yb, 0), shader))

    # --- shell: ground by zone, sky, outer walls -----------------------------
    floor(-X, -Y, X, -1536, CLAY)            # south yards, attackers' spawn
    floor(-X, -1536, -1376, 256, CLAY)        # west lane
    floor(1376, -1536, X, 256, CLAY)          # east lane
    floor(-1376, -1536, 1376, 256, CONCRETE)  # blocks and mid
    floor(-X, 256, -896, 1344, CONCRETE)      # site A
    floor(-896, 256, 896, 1344, CONCRETE)     # mid north
    floor(896, 256, X, 1344, CLAY)            # site B
    floor(-X, 1344, X, Y, CLAY)               # back street, defenders' spawn
    xs, ys = _cuts(-X, X, 1024), _cuts(-Y, Y, 1024)
    sky = []
    for xa, xb in zip(xs, xs[1:]):
        for ya, yb in zip(ys, ys[1:]):
            sky.append(((xa - (T if xa == -X else 0), ya - (T if ya == -Y else 0), H),
                        (xb + (T if xb == X else 0), yb + (T if yb == Y else 0), H + T)))
    for ya, yb in zip(ys, ys[1:]):
        planes.append(("west", (-X - T, ya - (T if ya == -Y else 0), -T), (-X, yb + (T if yb == Y else 0), H),
                       CONCRETE))
        planes.append(("east", (X, ya - (T if ya == -Y else 0), -T), (X + T, yb + (T if yb == Y else 0), H),
                       CONCRETE))
    for xa, xb in zip(xs, xs[1:]):
        planes.append(("south", (xa, -Y - T, -T), (xb, -Y, H), CONCRETE))
        planes.append(("north", (xa, Y, -T), (xb, Y + T, H), CONCRETE))
    # in the order they always had: the ground, the sky, the outer walls
    groups, colours = {}, []
    for i, (kind, mins, maxs, shader) in enumerate(planes):
        used = set(colours[j] for j in range(i) if planes[j][0] == kind and
                   all(planes[j][1][a] <= maxs[a] and mins[a] <= planes[j][2][a] for a in range(3)))
        colours.append(next(c for c in range(len(samples)) if c not in used))
    for i, (kind, mins, maxs, shader) in enumerate(planes):
        if kind != "ground":
            continue
        size = samples[colours[i]]
        if size != samples[0] and size not in groups:
            groups[size] = m.group(_samplesize=size)
        (groups[size] if size != samples[0] else m).box(mins, maxs, shader)
    for mins, maxs in sky:
        m.box(mins, maxs, SKY)
    for i, (kind, mins, maxs, shader) in enumerate(planes):
        if kind == "ground":
            continue
        size = samples[colours[i]]
        if size != samples[0] and size not in groups:
            groups[size] = m.group(_samplesize=size)
        (groups[size] if size != samples[0] else m).box(mins, maxs, shader)

    # --- attackers' spawn: gates W, N (screened) and E -------------------------
    wall(-544, -1728, -128, -1696, SH)        # N wall west
    wall(128, -1728, 544, -1696, SH)          # N wall east
    wall(-544, -Y, -512, -1888, SH)           # W wall south
    wall(-544, -1760, -512, -1728, SH)        # W wall north
    wall(512, -Y, 544, -1888, SH)             # E wall south
    wall(512, -1760, 544, -1728, SH)          # E wall north
    wall(-256, -1632, 256, -1600, 192)        # N screen
    wall(-48, -1888, 48, -1760, 112)          # spawn screen: no line gate to gate
    # gate wings: hide the W and E gates' outsides from the kiln roof (every
    # line from the roof into the south yards comes down the mid corridor and
    # crosses y -1776 east of x -666 / west of x 666)
    wall(-672, -1792, -544, -1760, SH)        # W gate wing
    wall(544, -1792, 672, -1760, SH)          # E gate wing

    # --- south yards -------------------------------------------------------------
    cover(-1344, -1888, -1216, -1792, 56)     # SW pallets
    cover(-1664, -1696, -1600, -1632, LOW)    # SW crate
    cover(-1088, -1632, -960, -1536, 112)     # SW kiln cart (against WB1, as the SE one)
    cover(1216, -1760, 1344, -1664, 56)       # SE pallets
    cover(1600, -1952, 1664, -1888, LOW)      # SE crate
    cover(960, -1632, 1088, -1536, 112)       # SE kiln cart
    cover(-704, -1696, -576, -1600, 112)      # S street stack W
    cover(576, -1696, 704, -1600, 112)        # S street stack E

    # --- west lane: drying racks ----------------------------------------------
    wall(-1792, -960, -1568, -640, 160)       # rack house (solid)
    cover(-2032, -480, -1696, -416, 112)      # W aisle stack
    cover(-1664, -1216, -1376, -1152, 112)    # E aisle stack
    cover(-1600, -96, -1376, -32, 112)        # N stack E
    cover(-1952, -1408, -1920, -1216, LOW)    # rack S
    cover(-1472, -608, -1440, -352, LOW)      # rack E
    cover(-1760, -224, -1728, -32, LOW)       # rack N
    cover(-1696, -1376, -1632, -1312, 56)     # WL crate

    # --- the blocks between the lanes, cut by the south links ------------------
    wall(-1376, -1536, -512, -1056, BH)       # WB1
    wall(-1376, -928, -512, 256, BH)          # WB2 (W link y[-1056,-928])
    wall(512, -1536, 1376, -1184, BH, METAL)  # EB1
    wall(512, -1056, 1376, 256, BH, METAL)    # EB2 (E link y[-1184,-1056])

    # --- east lane: the pallet yard -------------------------------------------
    wall(1600, -832, 1824, -512, 160, METAL)  # pallet block (solid)
    cover(1728, -1088, 2032, -1024, 112)      # E aisle stack
    cover(1376, -320, 1696, -256, 112)        # W aisle stack
    cover(1376, -1408, 1600, -1344, 112)      # S stack W
    cover(1824, -256, 2032, -192, 112)        # dock end stack
    m.box((1888, -960, 0), (2032, -384, 48), CONCRETE,
          faces={"west": TRIM, "south": TRIM, "north": TRIM}, detail=True)  # lane dock
    m.box((1840, -704, 0), (1864, -608, 16), CONCRETE, faces={"west": TRIM}, detail=True)
    m.box((1864, -704, 0), (1888, -608, 32), CONCRETE, faces={"west": TRIM}, detail=True)
    m.box((1888, -384, 0), (2032, -352, 32), CONCRETE, faces={"north": TRIM}, detail=True)
    m.box((1888, -352, 0), (2032, -320, 16), CONCRETE, faces={"north": TRIM}, detail=True)
    cover(1440, -1248, 1504, -1184, 56)       # EL crate a
    cover(1504, -128, 1568, -64, LOW)         # EL crate b
    cover(1472, -704, 1504, -448, LOW)        # EL rack

    # --- mid south: Clay Cut -------------------------------------------------------
    # the clay heap: hides the N gate area from the kiln roof, and every line
    # through both south links (W link to E link) crosses x 0 at y -1120..-992
    wall(-128, -1120, 128, -896, 160)
    m.box((-448, -1344, 0), (-256, -1312, 56), BRICK, faces={"top": TRIM}, detail=True)
    m.box((256, -640, 0), (448, -608, 56), BRICK, faces={"top": TRIM}, detail=True)
    cover(-384, -544, -320, -480, LOW)
    cover(320, -1248, 384, -1184, LOW)

    # --- the kiln: x[-512,512] y[0,640], roof at 160, two dog-leg tunnels -----
    # W tunnel: S leg x[-480,-352] y[0,256], jog x[-480,-96] y[256,384],
    #           N leg x[-224,-96] y[384,640]; E tunnel: S leg x[96,224],
    #           jog x[96,480], N leg x[352,480]. Each jog overlaps both of its
    #           legs by 128, so the tunnels go through; no line runs from a
    #           tunnel's south mouth to its north mouth. Tunnel ceiling 112.
    KS, KN, KH = 0, 640, 160
    RS, TC = KH - 16, 112
    m.box((-512, KS, 0), (-480, KN, RS), BRICK)
    m.box((480, KS, 0), (512, KN, RS), BRICK)
    m.box((-352, KS, 0), (96, 256, RS), BRICK)
    m.box((224, KS, 0), (480, 256, RS), BRICK)
    m.box((-96, 256, 0), (96, 384, RS), BRICK)                             # between the jogs
    m.box((-480, 384, 0), (-224, KN, RS), BRICK)
    m.box((-96, 384, 0), (352, KN, RS), BRICK)
    for x0, y0, x1, y1 in ((-480, KS, -352, 256), (-480, 256, -96, 384), (-224, 384, -96, KN),
                           (96, KS, 224, 256), (96, 256, 480, 384), (352, 384, 480, KN)):
        m.box((x0, y0, TC), (x1, y1, RS), BRICK, faces={"bottom": CONCRETE})   # lintels
    m.box((-512, KS, RS), (512, KN, KH), CONCRETE,
          faces={"south": TRIM, "north": TRIM, "east": TRIM, "west": TRIM})  # roof
    m.box((-48, 272, KH), (48, 368, 448), BRICK)                           # chimney
    m.box((-512, KS, KH), (-480, KN, KH + LOW), BRICK, faces={"top": TRIM},
          detail=True)                                                    # parapets
    m.box((480, KS, KH), (512, KN, KH + LOW), BRICK, faces={"top": TRIM}, detail=True)
    # south parapet, open x[-96,0] where the stair arrives: the roof's north
    # half no longer looks down the mid corridor into South Street
    m.box((-480, KS, KH), (-96, KS + 16, KH + LOW), BRICK, faces={"top": TRIM}, detail=True)
    m.box((0, KS, KH), (480, KS + 16, KH + LOW), BRICK, faces={"top": TRIM}, detail=True)
    # flue cap behind the stair head: the gap's lines from the roof's north
    # half into South Street stop on it; 64 clear of the parapet
    m.box((-144, 80, KH), (48, 96, KH + LOW), METAL, faces={"top": TRIM}, detail=True)
    m.box((-320, 128, KH), (-192, 192, KH + 56), METAL, detail=True)       # roof vents
    m.box((192, 448, KH), (320, 512, KH + 56), METAL, detail=True)
    for k in range(1, 11):        # attackers' stair: along the south face, rising east
        x = -352 + 32 * (k - 1)
        m.box((x, KS - 96, 0), (x + 32, KS, 16 * k), CONCRETE, faces={"west": TRIM}, detail=True)
    m.box((64, KN, 0), (128, KN + 16, KH), TRIM,
          faces={"north": ladder_face(64)}, detail=True)                  # defenders' ladder

    # --- north plaza (Kiln Front) x[-512,512] y[640,1024] -------------------------
    m.box((-160, 800, 0), (160, 960, 128), BRICK, faces={"top": CONCRETE})  # office
    m.box((-176, 848, 0), (-160, 912, 128), TRIM,
          faces={"west": ladder_face(848)}, detail=True)                  # its ladder
    m.box((-160, 800, 128), (160, 816, 184), BRICK, faces={"top": TRIM},
          detail=True)                                                    # its parapet
    # A running jump off the kiln roof's north edge reaches the parapet's top
    # and a sprint jump the office roof, over the parapet or slanting in over
    # its west or east edge. A clip cap above the parapet, higher than the
    # jump off the 160 roof gets at any frame rate (46.4), and a clip ceiling
    # over the plaza in front of the kiln, 1 above a head on the roof (230):
    # a walk or a run off the edge passes under it, a jump off it bonks and
    # drops into the plaza. Open over the defenders' ladder, whose column
    # leads only to the capped parapet.
    m.box((-160, 800, 184), (160, 816, 256), CLIP)
    body = game().default_height - game().mins_z     # 70, from bg_public.h
    m.box((-512, KN, KH + body + 1), (32, 800, 256), CLIP)
    m.box((160, KN, KH + body + 1), (512, 800, 256), CLIP)
    cover(-416, 800, -352, 864, LOW)         # MN crate W
    cover(288, 896, 352, 960, 56)             # MN crate E
    # both are within a jump (W a drop) off the kiln roof: clip caps
    m.box((-416, 800, LOW), (-352, 864, 256), CLIP)
    m.box((288, 896, 56), (352, 960, 256), CLIP)

    # --- north blocks: A link y[896,1024], B link y[768,896], Z corridor -------
    wall(-896, 256, -512, 896, BH)
    wall(-896, 1024, -512, 1344, BH)
    wall(512, 256, 896, 768, BH, METAL)
    wall(512, 896, 896, 1344, BH, METAL)
    # link gate posts: narrow each link's plaza mouth (A to 96, B to 64) so
    # no line runs from the kiln roof through a link into a site
    wall(-640, 896, -512, 928, BH)            # A link gate post
    wall(512, 768, 640, 832, BH, METAL)       # B link gate post
    # Z: S leg x[-480,-352] y[1024,1120], jog x[-480,480] y[1120,1216],
    #    N leg x[352,480] y[1216,1344]
    wall(-512, 1024, -480, 1216, BH)
    wall(-352, 1024, 512, 1120, BH)
    wall(-512, 1216, 352, 1344, BH)
    wall(480, 1120, 512, 1344, BH)

    # --- site A: A main vestibule (A Arch), the drying shed ---------------------
    wall(-1856, 256, -896, 288, BH)           # A main S wall (in at x[-2032,-1856])
    wall(-1504, 288, -1472, 480, BH)          # A main E wall
    wall(-2032, 448, -1664, 480, BH)          # A main N wall (out at x[-1664,-1504])
    m.box((-1792, 512, 224), (-1152, 1024, 240), METAL)                   # shed roof
    # shed W wall, from the A main N wall (no gap), with the drying window
    # y[672,736], sill 44, lintel 104: the west yard's look at the pad, not at
    # A Arch's exit; a player clip fills the opening (look, never climb, in)
    wall(-1792, 480, -1760, 672, 224)
    m.box((-1792, 672, 0), (-1760, 736, 44), BRICK, faces={"top": TRIM},
          detail=True)                                                    # sill
    m.box((-1792, 672, 104), (-1760, 736, 224), BRICK, faces={"bottom": TRIM, "top": TRIM})
    m.box((-1792, 672, 44), (-1760, 736, 104), CLIP)
    wall(-1792, 736, -1760, 992, 224)
    wall(-1792, 992, -1280, 1024, 224)        # shed N wall, door x[-1280,-1184]
    wall(-1184, 992, -1152, 1024, 224)
    m.box((-1184, 512, 0), (-1152, 544, 224), BRICK, detail=True)          # shed posts; the
    m.box((-1504, 480, 0), (-1472, 544, 224), BRICK, detail=True)          # W one meets A Arch's E wall
    m.box((-1536, 640, 0), (-1408, 768, 2), TRIM, faces={"top": (SITE_A, 1.0)},
          detail=True)                                                    # pad
    # A rack 1 stays 44, so the drying window's lines to the pad pass over it
    # (at 50 it would hide all but a window watcher's head), with a clip cap
    # to 64: nobody stands on it at any frame rate
    cover(-1696, 608, -1664, 864, 44)         # A rack 1
    m.box((-1696, 608, 44), (-1664, 864, 64), CLIP)
    cover(-1344, 768, -1312, 928, LOW)        # A rack 2
    cover(-1408, 576, -1344, 640, 56)         # A crate
    cover(-1088, 384, -960, 512, 72)          # A kiln cart
    cover(-1408, 704, -1376, 768, 56)         # A trolley (64 clear of the A crate)
    m.box((-1792, 248, 128), (-1664, 256, 256), TRIM, faces={"south": (SITE_A, 1.0)},
          detail=True)                                                    # sign
    m.box((-512, 768, 128), (-504, 896, 256), TRIM, faces={"east": (SITE_A, 1.0)},
          detail=True)                                                    # sign
    wall(-2032, 1312, -1728, 1344, BH)        # A back wall, door x[-1728,-1600]
    wall(-1600, 1312, -896, 1344, BH)

    # --- site B: B main vestibule (B Gate), the loading dock ---------------------
    wall(896, 256, 1856, 288, BH, METAL)      # B main S wall (in at x[1856,2032])
    wall(1472, 288, 1504, 480, BH, METAL)     # B main W wall
    wall(1664, 448, 2032, 480, BH, METAL)     # B main N wall (out at x[1504,1664])
    m.box((1664, 640, 0), (2032, 1152, 48), CONCRETE,
          faces={"west": TRIM, "south": TRIM, "north": TRIM}, detail=True)  # B dock
    for k in range(1, 3):
        m.box((1664 - 32 * (3 - k), 768, 0), (1664 - 32 * (2 - k), 896, 16 * k), CONCRETE,
              faces={"west": TRIM}, detail=True)                          # dock steps
    m.box((1408, 640, 0), (1536, 768, 2), TRIM, faces={"top": (SITE_B, 1.0)},
          detail=True)                                                    # pad
    # cart shed, solid, from x 1216 to the dock: the back door's way to the
    # pad goes round its west end
    wall(1216, 960, 1664, 1088, 160, METAL)
    cover(1216, 576, 1280, 640, 56)           # B stack 1
    cover(1440, 608, 1504, 640, 56)           # B pallet
    # the B link runs straight from the plaza and the office roof: a screen
    # at its site end, so no line from mid runs down it onto the pad
    cover(960, 752, 1024, 832, 112)           # B link screen
    m.box((1664, 248, 128), (1792, 256, 256), TRIM, faces={"south": (SITE_B, 1.0)},
          detail=True)                                                    # sign
    m.box((504, 896, 128), (512, 1024, 256), TRIM, faces={"west": (SITE_B, (-1.0, 1.0))},
          detail=True)                                                    # sign
    cover(1408, 448, 1472, 512, LOW)         # B stack 2
    cover(1920, 480, 2032, 544, 112)          # B stack 3 (against B Gate's N wall)
    # a jump off the B dock lands on the pallet and stack 2: clip caps (and
    # one on stack 1, the next one along)
    m.box((1440, 608, 56), (1504, 640, 160), CLIP)
    m.box((1408, 448, LOW), (1472, 512, 160), CLIP)
    m.box((1216, 576, 56), (1280, 640, 160), CLIP)
    cover(1504, 1184, 1664, 1248, 112)        # B back screen
    wall(896, 1312, 1536, 1344, BH, METAL)    # B back wall, door x[1536,1664]
    wall(1664, 1312, 2032, 1344, BH, METAL)

    # --- defenders' spawn (Foreman's Yard): gates W and E, the porch ----------
    wall(-480, 1696, 480, 1728, SH)           # S wall
    wall(-160, 1344, 160, 1696, BH)           # porch
    wall(-48, 1792, 48, 1920, 112)            # spawn screen
    wall(-480, 1920, -448, Y, SH)             # W wall, gate y[1792,1920]
    wall(-480, 1728, -448, 1792, SH)
    wall(448, 1920, 480, Y, SH)               # E wall, gate y[1792,1920]
    wall(448, 1728, 480, 1792, SH)

    # --- S&D --------------------------------------------------------------------
    m.entity("peace_bombsite", (-1472, 704, 32), site=0)
    m.entity("peace_bombsite", (1472, 704, 32), site=1)
    # every start faces a way out of its yard: the inner attackers' starts the
    # N gate, the outer ones their side gate (facing north they saw only the
    # N wall); the defenders' starts the W or E gate
    for y in (-1936, -1840):
        for x in (-288, -96, 96, 288):
            m.entity("team_CTF_redplayer", (x, y, 24), angle={-288: 180, 288: 0}.get(x, 90))
    for y in (1840, 1936):
        for x in (-288, -96, 96, 288):
            m.entity("team_CTF_blueplayer", (x, y, 24), angle=180 if x < 0 else 0)

    # --- FFA / TDM ---------------------------------------------------------------
    for x, y, z, a in ((-1792, -1856, 24, 45), (1792, -1856, 24, 135), (-864, -1856, 24, 90),
                       (864, -1920, 24, 90), (-1856, -1312, 24, 90), (-1504, -800, 24, 90),
                       (-1888, -224, 24, 0), (1888, -1312, 24, 90), (1504, -960, 24, 90),
                       (1920, -128, 24, 180), (-320, -1152, 24, 90), (320, -768, 24, 90),
                       (-320, 576, 184, 270), (384, 736, 24, 180), (-352, 960, 24, 0),
                       (-1888, 1216, 24, 270), (-1088, 1152, 24, 225), (-1216, 576, 24, 135),
                       (1152, 1184, 24, 315), (1856, 1216, 24, 225), (1152, 416, 24, 90),
                       (-1088, 1536, 24, 0), (1088, 1536, 24, 180)):
        m.entity("info_player_deathmatch", (x, y, z), angle=a)

    # --- markers -------------------------------------------------------------------
    m.entity("info_player_intermission", (0, -1400, 360), angles="20 90 0")
    m.entity("info_null", (96, 680, 24), targetname="check_ladder1", angle=270)
    m.entity("info_null", (-216, 880, 24), targetname="check_ladder2", angle=0)
    for name, o in (("timing_mid", (0, 160, 184)), ("timing_a_main", (-1584, 512, 24)),
                    ("timing_b_main", (1584, 512, 24)), ("timing_a_link", (-704, 960, 24)),
                    ("timing_b_link", (704, 832, 24)), ("timing_plaza", (-320, 832, 24)),
                    ("timing_office", (0, 880, 152)), ("timing_b_dock", (1856, 896, 72)),
                    ("timing_a_window", (-1904, 704, 24))):
        m.entity("info_null", o, targetname=name)

    # --- vis: two hint planes across the whole map ----------------------------
    # They split the air into layers, so vis keeps the ground apart from the
    # air above it: from below 160 (every eye on the ground, jumping or not)
    # nothing is seen over the kiln, the heap, the rack house, the pallet
    # block or the cart shed, and from below 320 nothing over a building.
    # Without them a ground leaf reached up to the sky and saw over every
    # roof: the average spot had half the map's floor in its PVS; with them
    # 28 % (a standing eye really sees 8 %). Radiant draws them as two
    # see-through sheets over the whole map: View > Filter > Hints (Ctrl+H)
    # hides them.
    for z in (KH, BH):
        m.box((-X, -Y, z), (X, Y, H), SKIP, faces={"bottom": HINT})

    # --- lamps where the sky does not reach -------------------------------------
    for o in ((-416, 128, 96), (-352, 320, 96), (-160, 512, 96),
              (160, 128, 96), (352, 320, 96), (416, 512, 96)):
        m.entity("light", o, light=220)        # kiln tunnels
    # 64 under the roof: nearer, the renderer burns the roof above them white
    for o in ((-1632, 640, 160), (-1312, 640, 160), (-1632, 896, 160), (-1312, 896, 160)):
        m.entity("light", o, light=260)        # under the drying shed's roof
    for o in ((-240, 1168, 96), (240, 1168, 96)):
        m.entity("light", o, light=200)        # the Z corridor's jog
    return m


# ---------------------------------------------------------------------------
# A new map's first room (peacemap.py new). Built from the same helpers, but
# not in MAPS: it is the mapper's own map from the start, never a bundled
# example, and nothing here writes over it once it exists.
#
# A sealed room under an open sky (textures/peace_dev/sky lights it), with
# what each game mode needs and nothing else: north is +y; in S&D the
# attackers start in the south on team_CTF_redplayer and the defenders in
# the north on team_CTF_blueplayer (G_SNDSpawnTeam, g_snd.c:259-262), eight a
# side, with site A (peace_bombsite "site" 0) west and site B ("site" 1) east
# on the defenders' half; FFA and TDM spawn on eight info_player_deathmatch
# round the walls (g_client.c:1133-1147); spectators and the end of the game
# look north over the room from an info_player_intermission.
# ---------------------------------------------------------------------------
ROOM_MODES = ("sd", "tdm", "ffa")
ROOM_SIZES = {
    # interior width (x), length (y) and height; where the sites are (x either
    # side, y). A player runs 190 units a second and sprints 285 (x1.5), so
    # end to end takes about:
    "small": ((1024, 1536, 256), (320, 448)),     # 8 s running, 5.4 s sprinting
    "medium": ((1792, 2560, 384), (576, 832)),    # 13.5 s, 9 s: a little more than the S&D starter
    "large": ((2560, 3584, 512), (832, 1216)),    # 19 s, 12.6 s: room for a three-lane map
}
# The first line of a map the room is written into: not mapgen's HEADER, so
# nothing ever takes it for one of the generated examples
ROOM_HEADER = "// A Peace map made by the map tool. It is yours: change anything in Radiant."


def room_shell(m, mins, maxs, thickness, floor=FLOOR, wall=WALL, ceiling=SKY, tile=2016):
    """shell() for a room of any size, lit at the worldspawn's sample size
    everywhere. Pieces are no longer than tile (one face's lightmap at 16
    units a luxel, shell's note), and as Kilnyard's note says q3map2 still
    lights touching pieces of one plane as one lightmap: so touching floor
    tiles, and touching pieces of one wall, get different "_samplesize" (16,
    the worldspawn's, then 15, 14 and 13 in func_groups) and never share one."""
    (x0, y0, z0), (x1, y1, z1), t = mins, maxs, thickness
    xs, ys = _cuts(x0, x1, tile), _cuts(y0, y1, tile)
    sizes = (16, 15, 14, 13)
    groups = {}

    def put(colour, lo, hi, shader):
        size = sizes[colour]
        if size == sizes[0]:
            return m.box(lo, hi, shader)
        if size not in groups:
            groups[size] = m.group(_samplesize=size)
        return groups[size].box(lo, hi, shader)

    def span(cuts, i):
        # the outer pieces reach under (or over) the walls, as shell()'s do
        lo, hi = cuts[i], cuts[i + 1]
        return (lo - t if i == 0 else lo), (hi + t if i == len(cuts) - 2 else hi)

    for i in range(len(xs) - 1):
        xa, xb = span(xs, i)
        for j in range(len(ys) - 1):
            ya, yb = span(ys, j)
            # neighbours across, along and diagonally all differ
            put(i % 2 + 2 * (j % 2), (xa, ya, z0 - t), (xb, yb, z0), floor)
            m.box((xa, ya, z1), (xb, yb, z1 + t), ceiling)
    for j in range(len(ys) - 1):
        ya, yb = span(ys, j)
        put(j % 2, (x0 - t, ya, z0), (x0, yb, z1), wall)                # west wall
        put(j % 2, (x1, ya, z0), (x1 + t, yb, z1), wall)                # east wall
    for i in range(len(xs) - 1):
        xa, xb = xs[i], xs[i + 1]
        put(i % 2, (xa, y0 - t, z0), (xb, y0, z1), wall)                # south wall
        put(i % 2, (xa, y1, z0), (xb, y1 + t, z1), wall)                # north wall


def build_room(title="New map", modes=("sd",), size="medium"):
    """A new map's first room (above). title: the map's name as players see
    it (the worldspawn's "message"); modes: any of ROOM_MODES; size: a key
    of ROOM_SIZES. Raises ValueError for anything else."""
    modes = list(modes)
    if not modes or any(g not in ROOM_MODES for g in modes):
        raise ValueError("modes must be some of %s, not %s" % (", ".join(ROOM_MODES), ", ".join(modes) or "none"))
    if size not in ROOM_SIZES:
        raise ValueError("size must be one of %s, not %s" % (", ".join(ROOM_SIZES), size))
    (W, L, H), (sx, sy) = ROOM_SIZES[size]
    X, Y, T = W // 2, L // 2, 16
    # a value with a double quote would end the .map's string early
    title = "".join(c for c in str(title).replace('"', "'") if c >= " ").strip() or "New map"
    m = Q3Map(message=title, _minlight="16")
    room_shell(m, (-X, -Y, 0), (X, Y, H), T)

    if "sd" in modes:
        # the pads: one site tile (128 px at scale 1.0) on a 128-aligned square,
        # 2 high (a step, not cover); the site's origin 30 above the pad, where
        # the bomb comes down onto it (SND_ShowBomb, g_snd.c:166-177)
        for index, x, shader in ((0, -sx, SITE_A), (1, sx, SITE_B)):
            m.box((x - 64, sy - 64, 0), (x + 64, sy + 64, 2), TRIM, faces={"top": (shader, 1.0)}, detail=True)
            m.entity("peace_bombsite", (x, sy, 32), site=index)
        for y in (-Y + 64, -Y + 160):
            for x in (-192, -64, 64, 192):
                m.entity("team_CTF_redplayer", (x, y, 24), angle=90)
        for y in (Y - 64, Y - 160):
            for x in (-192, -64, 64, 192):
                m.entity("team_CTF_blueplayer", (x, y, 24), angle=270)
    if "tdm" in modes or "ffa" in modes:
        third = int(round(Y / 3.0 / 16)) * 16
        cx, cy = X - 96, Y - 96
        for origin, angle in (((-cx, -cy, 24), 45), ((cx, -cy, 24), 135),
                              ((-cx, cy, 24), 315), ((cx, cy, 24), 225),
                              ((-cx, -third, 24), 0), ((-cx, third, 24), 0),
                              ((cx, -third, 24), 180), ((cx, third, 24), 180)):
            m.entity("info_player_deathmatch", origin, angle=angle)
    # spectators and the end of the game look north over the room
    m.entity("info_player_intermission", (0, -Y + 96, H - 48), angles="25 90 0")
    return m


MAPS = {
    "dm_outpost": build_outpost,
    "box2guns": build_box,
    "peace_sd_starter": build_sd_starter,
    "peace_sd_kilnyard": build_sd_kilnyard,
}


def backup(path, folder=None):
    """Copies path into folder (mapping/backups by default) as
    <name>-<YYYYmmdd-HHMMSS><ext>, never over another backup; returns where
    the copy went. Whatever replaces a file someone may have edited calls
    this first."""
    import shutil
    import time
    path = Path(path)
    folder = Path(folder) if folder else Path(__file__).resolve().parent.parent / "backups"
    folder.mkdir(parents=True, exist_ok=True)
    stamp = time.strftime("%Y%m%d-%H%M%S")
    dest = folder / ("%s-%s%s" % (path.stem, stamp, path.suffix))
    n = 2
    while dest.exists():
        dest = folder / ("%s-%s-%d%s" % (path.stem, stamp, n, path.suffix))
        n += 1
    shutil.copy2(str(path), str(dest))
    return dest


def main(argv):
    ap = argparse.ArgumentParser(prog=os.path.basename(argv[0]),
                                 description="Generate Peace's bundled .map sources.")
    ap.add_argument("output_dir", nargs="?",
                    default=str(Path(__file__).resolve().parent.parent / "src"))
    ap.add_argument("--check", action="store_true",
                    help="compare with the files in output_dir instead of writing")
    ap.add_argument("--only", nargs="+", metavar="NAME", choices=sorted(MAPS),
                    help="only these maps")
    ap.add_argument("--root", default=str(ROOT),
                    help="the Peace repo (for bg_public.h and assets/baseq3)")
    ap.add_argument("--force", action="store_true",
                    help="replace maps that were edited outside mapgen.py (a copy of each edited one is "
                         "kept in mapping/backups first)")
    args = ap.parse_args(argv[1:])

    global _GAME
    try:
        _GAME = Game(args.root)
    except MapError as e:
        for line in e.errors:
            print("mapgen: " + line, file=sys.stderr)
        return 2

    out_dir = Path(args.output_dir).resolve()
    texts, failed = {}, False
    for name in (args.only or list(MAPS)):
        try:
            texts[name] = MAPS[name]().render()
        except MapError as e:
            failed = True
            print("mapgen: %s.map refused:" % name, file=sys.stderr)
            for line in e.errors:
                print("  " + line, file=sys.stderr)
    if failed:
        print("mapgen: nothing written", file=sys.stderr)
        return 1
    status = 0
    if not args.check:
        out_dir.mkdir(parents=True, exist_ok=True)
    edited_hint = ("save your version under a new name in mapping/maps (Radiant: File, Save as) and give it "
                   "mapping/scripts/<name>.arena, then restore this one with git checkout -- %s; or run "
                   "mapgen.py --force, which keeps a copy of your version in mapping/backups first")
    for name, text in texts.items():
        path = out_dir / (name + ".map")
        data = text.encode("ascii")
        try:
            old = path.read_bytes()
        except OSError:
            old = None
        # a file that does not start with mapgen's header was saved by Radiant
        # or edited by hand: never overwrite it without --force
        edited = old is not None and old != data and \
            old.split(b"\n", 1)[0].rstrip(b"\r") != HEADER.encode("ascii")
        if args.check:
            if old != data:
                if edited:
                    print("mapgen: %s was edited outside mapgen.py (its first line is not mapgen's header): "
                          "running mapgen.py would lose those edits - %s" % (path, edited_hint % path))
                else:
                    print("mapgen: %s differs from what mapgen.py makes - run mapgen.py" % path)
                status = 1
            continue
        if edited and not args.force:
            print("mapgen: refusing to overwrite %s: it was edited outside mapgen.py (its first line is not "
                  "mapgen's header) - %s" % (path, edited_hint % path), file=sys.stderr)
            status = 1
            continue
        unchanged = old == data
        if edited:
            # never lose an edit: the version being replaced is kept
            print("mapgen: %s was edited outside mapgen.py: your version is kept as %s"
                  % (path, backup(path)))
        elif old is not None and not unchanged:
            # an older mapgen's, or edited by hand with the header kept: kept too
            print("mapgen: the version of %s being replaced is kept as %s" % (path, backup(path)))
        if not unchanged:
            # binary mode: the same bytes (LF line ends) on every platform
            path.write_bytes(data)
        print("%s %s" % ("unchanged" if unchanged else "wrote", path))
    if args.check and not status:
        print("mapgen: %d maps up to date" % len(texts))
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
