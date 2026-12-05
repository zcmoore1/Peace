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
            raise MapError(["cannot read %s: run mapgen.py from the Peace repo "
                            "(or pass --root)" % header])

        def define(name):
            m = re.search(_DEFINE_RE % name, text, re.M)
            if not m:
                raise MapError(["%s has no #define %s" % (header, name)])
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
            raise MapError(["cannot find %s: run mapgen.py from the Peace repo "
                            "(or pass --root)" % scripts])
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


class Q3Map(object):
    """Accumulates worldspawn brushes plus point entities."""

    def __init__(self, **worldkeys):
        self.world_keys = {"classname": "worldspawn"}
        self.world_keys.update(worldkeys)
        # Brush objects; plain strings (brush text made elsewhere) are written
        # as they are but cannot be checked or caulked.
        self.world_brushes = []
        self.entities = []

    def box(self, mins, maxs, shader, scale=0.5, faces=None, detail=False):
        b = Brush(mins, maxs, shader, scale, faces, detail)
        self.world_brushes.append(b)
        return b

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

    def render(self, validate=True, caulk=True):
        """The map as text. validate=True raises MapError instead of
        returning a map with problems."""
        g = game() if (validate or caulk) else None
        if validate:
            errors = self.validate(g)
            if errors:
                raise MapError(errors)
        hidden = self.hidden_faces(g) if caulk else {}
        out = [HEADER, "// entity 0", "{"]
        for k, v in self.world_keys.items():
            out.append('"%s" "%s"' % (k, v))
        for n, b in enumerate(self.world_brushes):
            out.append("// brush %d" % n)
            if isinstance(b, Brush):
                out.append(b.text(hidden.get(n, ())))
            else:
                out.append(b)
        out.append("}")
        for i, e in enumerate(self.entities, 1):
            out.append("// entity %d" % i)
            out.append("{")
            for k, v in e.items():
                out.append('"%s" "%s"' % (k, v))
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
    # ladder); one 64-texel tile across (scale 1.0, shifted 32 to centre it),
    # rungs every 16 units (scale 0.5)
    m.box((-32, 368, 0), (32, 384, 128), TRIM,
          faces={"south": (LADDER, (1.0, 0.5), (32, 0))})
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


MAPS = {
    "dm_outpost": build_outpost,
    "box2guns": build_box,
    "peace_sd_starter": build_sd_starter,
}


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
                    help="overwrite maps that were edited outside mapgen.py (their edits are lost)")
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
    edited_hint = ("save your version under a new name in mapping/src (Radiant: File, Save as) and give it "
                   "mapping/scripts/<name>.arena, then restore this one with git checkout -- %s; to throw the "
                   "edits away, run mapgen.py --force")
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
        if not unchanged:
            # binary mode: the same bytes (LF line ends) on every platform
            path.write_bytes(data)
        print("%s %s" % ("unchanged" if unchanged else "wrote", path))
    if args.check and not status:
        print("mapgen: %d maps up to date" % len(texts))
    return status


if __name__ == "__main__":
    sys.exit(main(sys.argv))
