#!/usr/bin/env python3
"""Generate Peace's entity definitions and mapping guide for NetRadiant-custom.

Writes, from the game code in this checkout:

  mapping/radiant/gamepack/peace.game/baseq3/entities.ent
      the XML entity definitions NetRadiant-custom reads (radiant/eclass_xml.cpp)
  mapping/radiant/gamepack/peace.game/docs/peace_mapping.html
      the short mapping guide on Radiant's Help menu (game.xlink)

The class list is not typed in by hand. It is read from the two tables the
game spawns from: spawns[] in code/game/g_spawn.c and bg_itemlist[] in
code/game/bg_misc.c (G_CallSpawn tries the items first, then spawns[]). Each
classname of the baseq3 build must have a decision below: documented, or
hidden with a reason. A new classname in the code, a documented class the code
no longer has, a key a spawn function reads that is not documented, or a code
reference that no longer resolves stops the generator with an error, so the
definitions cannot quietly go stale.

The descriptions are Peace's own words. Every "file:line" in them is looked up
in the current code each time the generator runs (see R() below). Nothing is
copied from the Quake 3 gamepack's entities.ent.

usage:
  python3 mapping/radiant/make_entities.py            write both files
  python3 mapping/radiant/make_entities.py --check    exit 1 if either is stale
  python3 mapping/radiant/make_entities.py --json     print the classname
                                                      decisions (for tools)
  --out DIR   write (or check) the gamepack folder DIR instead of
              mapping/radiant/gamepack/peace.game

Standard library only; Python 3.8 or later; Windows and Linux.
"""

import argparse
import html
import json
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
GAMEPACK = HERE / "gamepack" / "peace.game"
ENT_REL = Path("baseq3") / "entities.ent"
DOC_REL = Path("docs") / "peace_mapping.html"


class Stale(Exception):
    """The code no longer matches what this generator says about it."""


# ---------------------------------------------------------------------------
# Reading the code
# ---------------------------------------------------------------------------

_files = {}


def lines(rel):
    """Lines of a repo file (universal newlines, so a CRLF checkout counts the
    same lines as an LF one)."""
    if rel not in _files:
        path = REPO / rel
        if not path.is_file():
            raise Stale("missing file %s" % rel)
        _files[rel] = path.read_text(encoding="utf-8", errors="replace").splitlines()
    return _files[rel]


def _short(rel):
    # code/game/g_snd.c -> g_snd.c ; code/renderergl2/tr_bsp.c -> renderergl2/tr_bsp.c
    p = Path(rel)
    if p.parts[:2] == ("code", "game"):
        return p.name
    if p.parts[0] == "code":
        return "/".join(p.parts[1:])
    return rel


def find(rel, pattern, after=None, nth=1):
    """1-based line number of the nth line matching pattern (a regex), searched
    from the line matching `after` on when given."""
    text = lines(rel)
    start = 0
    if after is not None:
        start = find(rel, after) - 1
    rx = re.compile(pattern)
    seen = 0
    for i in range(start, len(text)):
        if rx.search(text[i]):
            seen += 1
            if seen == nth:
                return i + 1
    raise Stale("%s: no line matches %r%s" % (rel, pattern, "" if after is None else " after %r" % after))


REFS = []  # (reference, the code line it points at) for --refs


def R(rel, pattern, after=None, end=None, nth=1):
    """A code reference 'file:line' (or 'file:first-last' with `end`), looked
    up now. Raises Stale when the code has moved on."""
    a = find(rel, pattern, after, nth)
    if end is None:
        ref = "%s:%d" % (_short(rel), a)
    else:
        b = find(rel, end, after=pattern if after is None else after)
        if b < a:
            raise Stale("%s: %r ends before it starts" % (rel, end))
        ref = "%s:%d-%d" % (_short(rel), a, b)
    REFS.append((ref, lines(rel)[a - 1].strip()))
    return ref


def V(rel, pattern, group=1, after=None):
    """A value read out of the code by a regex group."""
    text = lines(rel)
    n = find(rel, pattern, after)
    return re.search(pattern, text[n - 1]).group(group)


def strip_c_comments(src):
    src = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), src, flags=re.S)
    return re.sub(r"//[^\n]*", "", src)


def table_text(rel, start_pattern, missionpack):
    """The text of a C initializer table (from the line matching start_pattern
    to its closing '};'), with comments removed and the #ifdef MISSIONPACK
    blocks resolved for the baseq3 build (missionpack False) or the
    missionpack build. Lines keep their numbers (dropped lines become blank)."""
    text = lines(rel)
    first = find(rel, start_pattern)
    src = strip_c_comments("\n".join(text[first - 1:]))
    out, stack = [], []
    for ln in src.split("\n"):
        s = ln.strip()
        if s.startswith("#ifdef MISSIONPACK"):
            stack.append(missionpack)
            out.append("")
            continue
        if s.startswith("#ifndef MISSIONPACK"):
            stack.append(not missionpack)
            out.append("")
            continue
        if s.startswith("#else") and stack:
            stack[-1] = not stack[-1]
            out.append("")
            continue
        if s.startswith("#endif") and stack:
            stack.pop()
            out.append("")
            continue
        if s.startswith("#"):
            raise Stale("%s: unexpected preprocessor line in the table: %s" % (rel, s))
        out.append(ln if all(stack) else "")
        if s.startswith("};") and not stack:
            break
    return first, out


def spawn_table(missionpack=False):
    """[(classname, function, line)] from spawns[] in g_spawn.c."""
    rel = "code/game/g_spawn.c"
    first, body = table_text(rel, r"^spawn_t\s+spawns\[\]", missionpack)
    found = []
    for i, ln in enumerate(body):
        for m in re.finditer(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*([A-Za-z0-9_]+)\s*\}', ln):
            found.append((m.group(1), m.group(2), first + i))
    if len(found) < 20:
        raise Stale("g_spawn.c: could not read spawns[]")
    return found


def item_table(missionpack=False):
    """[dict] from bg_itemlist[] in bg_misc.c: classname, world model, icon,
    pickup name, quantity, giType, giTag and the classname's line."""
    rel = "code/game/bg_misc.c"
    first, body = table_text(rel, r"^gitem_t\s+bg_itemlist\[\]", missionpack)
    src = "\n".join(body)
    # Split the outer braces into entries; track each entry's first line.
    items, depth, cur, cur_line = [], 0, [], None
    lineno = first
    started = False
    for ch in src:
        if ch == "\n":
            lineno += 1
        if not started:
            if ch == "{":
                started = True
            continue
        if ch == "{":
            depth += 1
            if depth == 1:
                cur, cur_line = [], lineno
                continue
        elif ch == "}":
            depth -= 1
            if depth == 0:
                items.append((cur_line, "".join(cur)))
                continue
            if depth < 0:
                break
        if depth >= 1:
            cur.append(ch)
    out = []
    for start_line, entry in items:
        toks = re.findall(r'"(?:[^"\\]|\\.)*"|NULL|[A-Za-z_][A-Za-z0-9_]*|-?\d+', entry.replace("{", " ").replace("}", " "))
        if not toks or toks[0] == "NULL":
            continue  # index 0, the empty entry, and the end marker
        strs = [t[1:-1] if t.startswith('"') else (None if t == "NULL" else t) for t in toks]
        # classname, pickup sound, 4 world models, icon, pickup name,
        # quantity, giType, giTag, precache, sounds
        if len(strs) < 13:
            raise Stale("bg_misc.c:%d: an item entry has %d fields" % (start_line, len(strs)))
        name = strs[0]
        out.append(dict(classname=name, model=strs[2], icon=strs[6], pickup=strs[7],
                        quantity=int(strs[8]), giType=strs[9], giTag=strs[10],
                        line=start_line + find_in(body, first, start_line, name)))
    if len(out) < 20:
        raise Stale("bg_misc.c: could not read bg_itemlist[]")
    return out


def find_in(body, first, start_line, name):
    """Offset from an entry's first line to the line holding its classname."""
    for k in range(start_line - first, len(body)):
        if '"%s"' % name in body[k]:
            return k - (start_line - first)
    return 0


_funcs = None


def functions():
    """{name: (rel, first line, body text)} for the functions in code/game/*.c."""
    global _funcs
    if _funcs is None:
        _funcs = {}
        for path in sorted((REPO / "code" / "game").glob("*.c")):
            rel = "code/game/" + path.name
            text = lines(rel)
            src = strip_c_comments("\n".join(text))
            for m in re.finditer(r"^(?:static\s+)?(?:void|qboolean|int|float|gentity_t\s*\*)\s*([A-Za-z_][A-Za-z0-9_]*)\s*\([^;{]*\)\s*\{", src, re.M):
                depth, i = 0, m.end() - 1
                while i < len(src):
                    if src[i] == "{":
                        depth += 1
                    elif src[i] == "}":
                        depth -= 1
                        if depth == 0:
                            break
                    i += 1
                _funcs.setdefault(m.group(1), (rel, src.count("\n", 0, m.start()) + 1, src[m.end():i]))
    return _funcs


SPAWN_KEY_RX = re.compile(r'G_Spawn(?:Int|Float|String|Vector)\s*\(\s*"([^"]+)"')


def keys_read(func, seen=None):
    """{key: 'file:line'} of the keys a spawn function reads with G_Spawn*(),
    following the Init*/SP_*/G_SpawnItem helpers it calls."""
    seen = set() if seen is None else seen
    if func in seen or func not in functions():
        return {}
    seen.add(func)
    rel, first, body = functions()[func]
    out = {}
    for m in SPAWN_KEY_RX.finditer(body):
        out.setdefault(m.group(1), "%s:%d" % (_short(rel), first + body.count("\n", 0, m.start())))
    for callee in re.findall(r"\b((?:Init|SP_)[A-Za-z0-9_]+|G_SpawnItem)\s*\(", body):
        for k, v in keys_read(callee, seen).items():
            out.setdefault(k, v)
    return out


def field_keys():
    """Keys every entity parses through G_ParseField (fields[] in g_spawn.c)."""
    rel = "code/game/g_spawn.c"
    first, body = table_text(rel, r"^field_t\s+fields\[\]", False)
    return {m.group(1) for ln in body for m in re.finditer(r'\{\s*"([A-Za-z0-9_]+)"\s*,\s*FOFS', ln)}


def generic_keys():
    """Keys G_SpawnGEntityFromSpawnVars reads for every entity."""
    _, _, body = functions()["G_SpawnGEntityFromSpawnVars"]
    return set(SPAWN_KEY_RX.findall(body))


def all_spawn_keys():
    keys = set()
    for _, (_, _, body) in functions().items():
        keys.update(SPAWN_KEY_RX.findall(body))
    return keys


def shaders(rel):
    """{shader name: [surfaceparms]} from a shader script."""
    text = "\n".join(lines(rel))
    text = strip_c_comments(text)
    out = {}
    for m in re.finditer(r"^\s*(textures/[A-Za-z0-9_/]+)\s*\{(.*?)^\s*\}", text, re.M | re.S):
        body = m.group(2)
        out[m.group(1)] = re.findall(r"surfaceparm\s+(\S+)", body)
    return out


# ---------------------------------------------------------------------------
# Numbers the text quotes, read from the code
# ---------------------------------------------------------------------------

BG = "code/game/bg_public.h"
BGL = "code/game/bg_local.h"
SND = "code/game/g_snd.c"
CLI = "code/game/g_client.c"
TEAM = "code/game/g_team.c"
ITEMS = "code/game/g_items.c"
SPAWN = "code/game/g_spawn.c"
MOVER = "code/game/g_mover.c"
TRIG = "code/game/g_trigger.c"
TARG = "code/game/g_target.c"
MISC = "code/game/g_misc.c"
MAIN = "code/game/g_main.c"
PMOVE = "code/game/bg_pmove.c"
SNDDOC = "dev/SEARCH_AND_DESTROY.md"
NAV = "mapping/check/navgraph.c"
AUDIT = "mapping/check/audit.c"
MAPCHECK = "mapping/check/mapcheck.c"
M40 = "code/game/bg_m40a3_data.h"


def num(rel, name):
    v = V(rel, r"#define\s+%s\s+\(?(-?[0-9.]+)f?\)?" % name)
    return float(v) if "." in v else int(v)


def metrics():
    w = num(BG, "PLAYER_WIDTH")
    mz = num(BG, "MINS_Z")
    m = dict(
        width=2 * w, half=w, minsz=mz, feet=-mz,
        stand=num(BG, "DEFAULT_HEIGHT") - mz, crouch=num(BG, "CROUCH_HEIGHT") - mz,
        prone=num(BG, "PRONE_HEIGHT") - mz,
        eye_stand=num(BG, "DEFAULT_VIEWHEIGHT") - mz, eye_crouch=num(BG, "CROUCH_VIEWHEIGHT") - mz,
        eye_prone=num(BG, "PRONE_VIEWHEIGHT") - mz,
        maxs=num(BG, "DEFAULT_HEIGHT"),
        step=num(BGL, "STEPSIZE"), step_prone=num(BGL, "STEPSIZE_PRONE"),
        walk_normal=num(BGL, "MIN_WALK_NORMAL"), jump=num(BG, "BG_JUMP_HEIGHT"),
        speed=num(BG, "BG_PLAYER_SPEED"), item=num(BG, "ITEM_RADIUS"),
        sprint_scale=num(BG, "BG_SPRINT_SPEED_SCALE"), sprint_time=num(BG, "BG_SPRINT_TIME"),
        sprint_min=num(BG, "BG_SPRINT_MIN_TIME"),
        nav_grid=num(NAV, "NAV_GRID_DEFAULT"), nav_sub=num(NAV, "NAV_SUB"),
        nav_trap=num(NAV, "NAV_TRAP_MIN"), nav_marker=num(NAV, "NAV_MARKER_FLOOR"),
        nav_gap=num(NAV, "NAV_GAP_REACH"),
        aud_start=num(AUDIT, "AUD_START_AREA_MS"), aud_info=num(AUDIT, "AUD_START_INFO_MS"),
        aud_long=num(AUDIT, "AUD_LONG_LINE"), aud_coarse=num(AUDIT, "AUD_COARSE"),
        aud_plant=num(AUDIT, "AUD_PLANT_STEP"), aud_far=num(AUDIT, "AUD_FAR_WATCH"),
        aud_share=num(AUDIT, "AUD_WATCH_SHARE"), aud_short=num(AUDIT, "AUD_SHORTCUT_MS"),
        aud_mark=num(AUDIT, "AUD_PERCH_MARK"), aud_mark_z=num(AUDIT, "AUD_PERCH_MARK_Z"),
        aud_early=num(AUDIT, "AUD_EARLY"), aud_strafe=num(AUDIT, "AUD_STRAFE_DEG"),
        aud_stretch=num(AUDIT, "AUD_STRETCH_MS"), aud_stretch_share=num(AUDIT, "AUD_STRETCH_SHARE"),
        aud_stretch_min=num(AUDIT, "AUD_STRETCH_MIN"), aud_aim=num(M40, "M40_ADS_IN_MS"),
        mc_msec=num(MAPCHECK, "MC_MSEC"),
        ladder_reach=num(BG, "BG_LADDER_REACH"), ladder_speed=num(BG, "BG_LADDER_SPEED"),
        ladder_nz=V(PMOVE, r"fabs\(\s*trace\.plane\.normal\[2\]\s*\)\s*<\s*([0-9.]+)f"),
        sites=num(BG, "SND_MAX_SITES"),
        radius=V(SND, r'G_SpawnFloat\("radius",\s*"([0-9.]+)"'),
        rmin=V(SND, r"Com_Clamp\((\d+),\s*(\d+),\s*ent->wait\)", 1),
        rmax=V(SND, r"Com_Clamp\((\d+),\s*(\d+),\s*ent->wait\)", 2),
        bomb_drop=V(SND, r"end\[2\]\s*-=\s*(\d+)", after=r"static void SND_ShowBomb"),
        defuse=V(SND, r"SND_Near\(ent,\s*snd\.bombOrigin,\s*(\d+)\)"),
        still=V(SND, r"VectorLengthSquared\(ps->velocity\)\s*>\s*(\d+)\*"),
        use_hold=num(BG, "BG_USE_HOLD_TIME"), usereload_hold=num(BG, "BG_USE_RELOAD_HOLD_TIME"),
        team_spots=num(TEAM, "MAX_TEAM_SPAWN_POINTS"), dm_spots=num(CLI, "MAX_SPAWN_POINTS"),
        lift=V(CLI, r"origin\[2\]\s*\+=\s*(\d+)", after=r"^gentity_t \*SelectRandomFurthestSpawnPoint"),
        putdown=V(CLI, r"down\[2\]\s*-=\s*(\d+)"),
        switch=V(SND, r'"g_sndSwitchRounds",\s*"(\d+)"'),
        respawn=V(MAIN, r'"g_weaponrespawn",\s*"(\d+)"'),
        team_respawn=V(MAIN, r'"g_weaponTeamRespawn",\s*"(\d+)"'),
        gt_snd=list_index(BG, "GT_SND", r"^typedef enum \{", r"GT_FFA"),
    )
    m["sd_names"] = gametype_names()
    m["hull"] = "%g %g %g %g %g %g" % (-w, -w, mz, w, w, m["maxs"])
    return m


def list_index(rel, name, start, first):
    """The value of an enum member counted from `first` (= 0)."""
    a = find(rel, first)
    text = lines(rel)
    n = 0
    for i in range(a - 1, len(text)):
        s = strip_c_comments(text[i]).strip()
        if not s:
            continue
        if s.startswith(name):
            return n
        if s.startswith("GT_"):
            n += 1
    raise Stale("%s: no %s" % (rel, name))


def gametype_names():
    s = V(SPAWN, r"gametypeNames\[\]\s*=\s*\{([^}]*)\}")
    return re.findall(r'"([^"]+)"', s)


# ---------------------------------------------------------------------------
# The definitions
# ---------------------------------------------------------------------------

class Key(object):
    def __init__(self, key, name, kind, text, default=None, source="game"):
        # source: "game" (read by Peace's game code), "q3map2" (compile time),
        # "renderer" (read by Peace's renderers from the BSP), "radiant"
        self.key, self.name, self.kind, self.text = key, name, kind, text
        self.default, self.source = default, source


class Flag(object):
    def __init__(self, bit, key, name, text):
        self.bit, self.key, self.name, self.text = bit, key, name, text


class EClass(object):
    def __init__(self, name, kind, color, text, box=None, model=None, keys=(), flags=(),
                 notes=(), status="stock", generic=True, origin="game", ignore=None):
        self.name, self.kind, self.color, self.text = name, kind, color, text
        # keys the spawn code reads that are left out on purpose: {key: why}
        self.ignore = dict(ignore or {})
        self.box, self.model = box, model
        self.keys, self.flags, self.notes = list(keys), list(flags), list(notes)
        self.status, self.generic, self.origin = status, generic, origin


# Statuses shown at the start of each description.
# One word each: NetRadiant-custom shows a word at a line start followed by a
# colon in bold (entityinspector.cpp, the "\nstuff :" pattern).
STATUS = {
    "peace": ("PEACE", "Peace's own entity, or a Quake 3 one with a Peace meaning."),
    "stock": ("STOCK", "a Quake 3 entity Peace keeps unchanged; it works."),
    "legacy": ("LEGACY", "a Quake 3 weapon or shooter that still works but has only retail Quake 3 art; avoid it."),
    "nonmw2": ("NONMW2", "a Quake 3 pickup that still works but MW2 has nothing like it; owner's call."),
    "compile": ("COMPILER", "used by q3map2 (or the checker) only; the game removes it."),
    "renderer": ("RENDERER", "read by a renderer from the BSP; the game removes it."),
    "world": ("WORLD", "the world entity."),
}

# q3map2 keys this file documents. They are compiler facts, checked by hand
# against NetRadiant-custom's q3map2 (master 8216133): light.cpp
# CreateEntityLights, model.cpp AddTriangleModels/ModelGetTransform,
# map.cpp ParseEntityCompileParams, bsp.cpp, light.cpp LightMain.
Q3MAP2_KEYS = {
    "_ambient", "_minlight", "_color", "_blocksize", "_lightmapscale", "_keepLights",
    "_castShadows", "_receiveShadows", "_shadeangle", "light", "radius", "_sun",
    "_deviance", "_samples", "_filterradius", "model", "angles", "angle", "modelscale",
    "modelscale_vec", "_remap", "_frame", "target", "targetname", "gridsize",
}


def build(m):
    """Every documented class and every hidden classname, with its reason."""
    hull = m["hull"]
    # one unit bigger than the game's item box each way: an item whose editor
    # box rests on the floor then has its game box 1 unit clear of it, which
    # FinishSpawningItem needs (a box touching a brush is startsolid)
    ib = m["item"] + 1
    ibox = "%d %d %d %d %d %d" % (-ib, -ib, -ib, ib, ib, ib)
    small = "-8 -8 -8 8 8 8"
    C = []

    def angle_key(text):
        return Key("angle", "Yaw", "angle", text)

    tgt = lambda text: Key("target", "Target", "target", text)
    tname = lambda text: Key("targetname", "Target name", "targetname", text)

    # ------------------------------------------------------------------
    # Search and Destroy
    # ------------------------------------------------------------------
    C.append(EClass(
        "peace_bombsite", "point", "1 0.5 0", status="peace", box=small, generic=False,
        text="Search and Destroy bomb site, A or B: Peace's own map entity (%s; %s). An S&D map needs at "
             "least one and can have %d." % (R(SPAWN, r'"peace_bombsite"'), R(SND, r"^void SP_peace_bombsite"),
                                              m["sites"]),
        keys=[
            Key("site", "Site", "peace_site",
                "Which site this is: 0 is A, 1 is B (default 0). Each may be used once. A repeated site or "
                "one outside 0 to %d is dropped with SND: invalid or duplicate bomb site (%s)."
                % (m["sites"] - 1, R(SND, r"invalid or duplicate bomb site")), default="0"),
            Key("radius", "Plant radius", "real",
                "How close the carrier must be to plant, in units, measured from the player's origin (%d "
                "above the feet) to this origin. Default %s, clamped to %s..%s (%s)."
                % (m["feet"], m["radius"], m["rmin"], m["rmax"], R(SND, r"Com_Clamp\(\d+,\s*\d+,\s*ent->wait\)")),
                default=m["radius"]),
        ],
        notes=[
            "Mode: only S&D (g_gametype %d) keeps it; every other type removes it (%s). On a map with no "
            "site S&D never starts and the server prints SND: map has no peace_bombsite (%s)."
            % (m["gt_snd"], R(SND, r"GT_SND \) \{ G_FreeEntity"), R(SND, r"map has no peace_bombsite")),
            "Placement: put the origin a little above the floor, in open air. The bomb case is traced up to %s "
            "units straight down from it and rests on the first solid floor; with no floor that close it "
            "floats at the origin (%s)." % (m["bomb_drop"], R(SND, r"^static void SND_ShowBomb", end=r"^}")),
            "Planting: the carrier must be within radius, have a clear line from the eye to this origin "
            "through solid brushes only (%s), and be on the ground, off ladders, nearly still (speed %s or "
            "less), with the gun ready and no move or fire keys held (%s). Weapon clip and every solid brush "
            "block that line; player clip does not."
            % (R(SND, r"^static qboolean SND_Near", end=r"^}"), m["still"],
               R(SND, r"^qboolean G_SNDUse", end=r"SND_ClearUse\(n\); return qfalse;")),
            "Defusing: within %s units of the planted case, with the same clear line to it (%s)."
            % (m["defuse"], R(SND, r"SND_Near\(ent,\s*snd\.bombOrigin")),
            "Dropping: a carrier who dies over the void, or in nodrop, lava or slime, has the bomb sent "
            "back to the first site the map has (A, else B) (%s)." % R(SND, r"CONTENTS_NODROP \| CONTENTS_LAVA"),
            "Sides: attackers always start at team_CTF_redplayer and defenders at team_CTF_blueplayer (%s), "
            "so put the sites near the blue starts." % R(SND, r"^team_t G_SNDSpawnTeam", end=r"^}"),
            "Checks: the Build menu's Peace check tests the floor, the reach and the line of sight from a "
            "standing spot. No spawnflags are read. More in Help, Peace mapping guide.",
        ]))

    for team, color, role, side in (("red", "1 0.15 0.15", "attackers", "attacking"),
                                    ("blue", "0.2 0.4 1", "defenders", "defending")):
        C.append(EClass(
            "team_CTF_%splayer" % team, "point", color, status="peace", box=hull,
            text="Search and Destroy round start of the %s (the %s team, whichever it is), and the "
                 "first spawn of the %s team in Capture the Flag (%s)."
                 % (role, side, team, R(TEAM, r"^void SP_team_CTF_%splayer" % team)),
            keys=[angle_key("The direction the player faces at the start."),
                  tgt("Entities fired when a player spawns here (%s)." % R(CLI, r"G_UseTargets\(spawnPoint, ent\)"))],
            notes=[
                "Rounds: at each round start every %s spawns at one of these (%s, %s). Sides swap every "
                "g_sndSwitchRounds rounds (default %s) and the starts keep their roles, so build the red "
                "starts as the attackers' base and the blue ones as the defenders'."
                % (role[:-1], R(CLI, r"G_SNDSpawnTeam\( client->sess.sessionTeam \)"),
                   R(SND, r"return team == snd.attacking \? TEAM_RED : TEAM_BLUE"), m["switch"]),
                "Count: the start is picked at random among those no player box overlaps; at most %d "
                "are looked at (%s). When all are taken the first is used anyway. In S&D everyone spawns "
                "while the round has not started, when nothing takes damage (%s, %s), so the extra player "
                "stands inside a teammate and both are stuck; in Capture the Flag the spawn kills whoever "
                "stands there. Starts of the two teams that overlap take one another's place the same way. "
                "Give each side at least as many as there are players, and at least 4 (%s)."
                % (m["team_spots"], R(TEAM, r"#define\s+MAX_TEAM_SPAWN_POINTS"),
                   R(SND, r"snd\.phase = SND_COUNTDOWN;"), R(SND, r"^qboolean G_SNDCanDamage", end=r"^}"),
                   R(SNDDOC, r"Add four or more")),
                "Fallback: a side with none spawns at info_player_deathmatch, and with none of those either "
                "the server stops with Couldn't find a spawn point (%s, %s)."
                % (R(TEAM, r"return SelectSpawnPoint\( vec3_origin"), R(CLI, r"Couldn't find a spawn point")),
                "Box: Peace's standing player, %g wide and %g tall, origin %g above the feet (%s). The player "
                "is put %s above the origin, then down onto the floor within %s units (%s): set the box on "
                "the floor, clear of walls."
                % (m["width"], m["stand"], m["feet"], R(BG, r"#define\s+DEFAULT_HEIGHT"), m["lift"],
                   m["putdown"], R(CLI, r"down\[2\]\s*-=")),
                "No spawnflags are read.",
            ]))
        C.append(EClass(
            "team_CTF_%sspawn" % team, "point", color, status="stock", box=hull,
            text="Capture the Flag respawn point of the %s team, used after the first spawn. S&D never uses "
                 "it: S&D always spawns at team_CTF_%splayer (%s)."
                 % (team, team, R(CLI, r"GT_SND \? TEAM_BEGIN")),
            keys=[angle_key("The direction the player faces at the spawn."),
                  tgt("Entities fired when a player spawns here.")],
            notes=["Same box and placement as team_CTF_%splayer (%s)." % (team, R(TEAM, r'classname = "team_CTF_%sspawn"' % team))]))

    C.append(EClass(
        "info_player_deathmatch", "point", "1 0 1", status="stock", box=hull,
        text="Spawn point of Free For All, Tournament and Team Deathmatch: the types below Capture the Flag "
             "(%s)." % R(CLI, r"g_gametype.integer >= GT_CTF \)"),
        keys=[angle_key("The direction the player faces at the spawn."),
              tgt("Entities fired when a player spawns here."),
              Key("nobots", "No bots", "boolean", "1: bots never spawn here (%s)." % R(CLI, r'G_SpawnInt\( "nobots"')),
              Key("nohumans", "No humans", "boolean", "1: only bots spawn here (%s)." % R(CLI, r'G_SpawnInt\( "nohumans"'))],
        flags=[Flag(0, "INITIAL", "Initial",
                    "Preferred for the host's own first spawn (%s)." % R(CLI, r"spot->spawnflags & 0x01"))],
        notes=[
            "Put a few in every map, S&D maps included, so the map also loads in FFA and TDM: with none, "
            "the server stops with Couldn't find a spawn point (%s)." % R(CLI, r"Couldn't find a spawn point"),
            "The pick is random among the half of the spots farthest from where the player died; up to %d "
            "are used (%s)." % (m["dm_spots"], R(CLI, r"select a random spot from the spawn points furthest")),
            "Box and placement as team_CTF_redplayer: Peace's %g x %g x %g standing player, put %s above the "
            "origin and then down onto the floor." % (m["width"], m["width"], m["stand"], m["lift"]),
        ]))
    C.append(EClass(
        "info_player_start", "point", "1 0 0.6", status="stock", box=hull,
        text="Same as info_player_deathmatch: it is renamed to that when the map loads (%s)."
             % R(CLI, r'ent->classname = "info_player_deathmatch"'),
        keys=[angle_key("The direction the player faces at the spawn."),
              tgt("Entities fired when a player spawns here."),
              Key("nobots", "No bots", "boolean", "1: bots never spawn here."),
              Key("nohumans", "No humans", "boolean", "1: only bots spawn here.")],
        flags=[Flag(0, "INITIAL", "Initial", "Preferred for the host's own first spawn.")]))
    C.append(EClass(
        "info_player_intermission", "point", "0.8 0 0.8", status="stock", box=small, generic=False,
        text="Camera of the end-of-game screen; spectators also start here (%s, %s)."
             % (R(MAIN, r"^void FindIntermissionPoint"), R(CLI, r"^gentity_t \*SelectSpectatorSpawnPoint")),
        keys=[Key("angles", "Pitch Yaw Roll", "angles", "View direction, unless target is set."),
              tgt("An info_notnull or target_position to look at (%s)." % R(MAIN, r"if \( ent->target \)", after=r"^void FindIntermissionPoint"))],
        notes=["Use exactly one per map. Without one, a deathmatch spawn is used instead, and with no "
               "deathmatch spawn either, a spectator joining stops the server (%s)."
               % R(MAIN, r"SelectSpawnPoint \( vec3_origin, level.intermission_origin")]))

    # ------------------------------------------------------------------
    # World
    # ------------------------------------------------------------------
    C.append(EClass(
        "worldspawn", "group", "0 0 0", status="world", generic=False,
        text="The world: every brush that is not part of another entity. It must be the first entity in "
             "the map or the game stops (%s)." % R(SPAWN, r"The first entity isn't 'worldspawn'"),
        keys=[
            Key("message", "Title", "string", "Map title shown while it loads (%s)." % R(SPAWN, r'G_SpawnString\( "message"')),
            Key("music", "Music", "sound", "Background music file (%s). Peace ships no music yet: leave empty or use a Peace file." % R(SPAWN, r'G_SpawnString\( "music"')),
            Key("gravity", "Gravity", "real", "Sets g_gravity (%s). Peace's jumps, falls and ladders are tuned for 800." % R(SPAWN, r'G_SpawnString\( "gravity"'), default="800"),
            Key("enableDust", "Dust", "boolean", "1 sets g_enableDust (%s)." % R(SPAWN, r'G_SpawnString\( "enableDust"'), default="0"),
            Key("enableBreath", "Breath", "boolean", "1 sets g_enableBreath (%s)." % R(SPAWN, r'G_SpawnString\( "enableBreath"'), default="0"),
            Key("gridsize", "Light grid size", "string",
                "Size of the light grid cells, three numbers, default 64 64 128. q3map2 builds the grid with it "
                "and both renderers read it back (%s, %s)."
                % (R("code/renderergl1/tr_bsp.c", r'"gridsize"'), R("code/renderergl2/tr_bsp.c", r'"gridsize"')),
                source="renderer"),
            Key("_ambient", "Ambient light", "real", "q3map2: light added to every lightmap sample.", source="q3map2"),
            Key("_minlight", "Minimum light", "real", "q3map2: the darkest any lightmap sample gets.", source="q3map2"),
            Key("_color", "Ambient colour", "color", "q3map2: colour of _ambient and _minlight.", source="q3map2"),
            Key("_blocksize", "BSP block size", "string", "q3map2: the world is split into blocks this big, default 1024 1024 1024; 0 turns it off.", source="q3map2"),
            Key("_lightmapscale", "Lightmap scale", "real", "q3map2: scales the lightmap sample size of the world.", source="q3map2"),
            Key("_keepLights", "Keep lights", "boolean", "q3map2: 1 keeps light entities in the BSP. The game removes them anyway.", source="q3map2"),
        ],
        notes=["Keys starting with an underscore are read by q3map2 only. The worldspawn also carries every "
               "brush of the map."]))

    # ------------------------------------------------------------------
    # Weapons and items
    # ------------------------------------------------------------------
    items = {it["classname"]: it for it in item_table()}
    catalog = dict(re.findall(r'\{(WP_[A-Z0-9_]+),\s*"([^"]+)"',
                              "\n".join(lines("code/game/bg_loadout.c")[find("code/game/bg_loadout.c", r"classWeapons\[\] = \{") - 1:])))

    def item_model(cls):
        path = items[cls]["model"]
        return path if path and (REPO / "assets" / "baseq3" / path).is_file() else None

    def item_keys(count_text=None, powerup=False):
        k = [Key("wait", "Respawn time", "real",
                 "Seconds before it comes back after a pickup; 0 uses the game's time, -1 never (%s)."
                 % R(ITEMS, r"if \( ent->wait == -1 \)")),
             Key("random", "Respawn variance", "real",
                 "Adds up to this many seconds, plus or minus, to the respawn time (%s)." % R(ITEMS, r"respawn \+= crandom\(\) \* ent->random")),
             Key("team", "Item team", "string",
                 "Items with the same team name form a group: one of them is out at a time, and each respawn "
                 "picks one at random (%s)." % R(ITEMS, r"^void RespawnItem", end=r"^}")),
             tname("If set, the item starts hidden and appears each time it is triggered (%s)."
                   % R(ITEMS, r"team members and targeted items aren't present at start")),
             tgt("Entities fired when someone picks it up (%s)." % R(ITEMS, r"G_UseTargets \(ent, other\)"))]
        if count_text:
            k.insert(2, Key("count", "Amount", "integer", count_text))
        if powerup:
            k.append(Key("noglobalsound", "No global sound", "boolean",
                         "1 plays its respawn sound only nearby instead of to everyone (%s)."
                         % R(ITEMS, r'G_SpawnFloat\( "noglobalsound"')))
        return k

    suspended = lambda: Flag(0, "SUSPENDED", "Suspended",
                             "Stays where it is placed instead of dropping to the floor (%s)." % R(ITEMS, r"ent->spawnflags & 1"))
    drop_note = ("Placement: at map start it drops to the floor: a %g x %g x %g box is traced down from the origin, and an "
                 "item whose box starts in or even touching a brush is removed with FinishSpawningItem: startsolid "
                 "(%s). The editor box is one unit bigger each way, so an item set with its editor box on the "
                 "floor (origin %g above it) is clear; an origin %g above the floor is not. In game it spins in "
                 "place, so angle has no effect (%s)."
                 % (2 * m["item"], 2 * m["item"], 2 * m["item"], R(ITEMS, r"FinishSpawningItem: %s startsolid"),
                    m["item"] + 1, m["item"], R("code/cgame/cg_ents.c", r"AxisCopy\( cg.autoAxis, ent.axis \)")))
    gun_notes = [
        "Ammo: a map gun has a full magazine and the gun's starting reserve (%s) and never an attachment: no key "
        "sets one, since only a dropped gun carries them (%s)."
        % (R(PMOVE, r"gun->reserve = BG_WeaponStartReserve\(gun->weapon\)"), R(ITEMS, r"modelindex2 = 0;")),
        "Pickup: walking over it adds its rounds to your reserve, but only when you carry the same gun with the "
        "same attachments (%s, %s). To take it in place of the gun in your hands, press use (held %d ms) or "
        "hold use/reload or reload for %d ms (%s, %s)."
        % (R(ITEMS, r"BG_MatchingWeaponSlot\(&other->client->ps, &gun\) < 0\) return"),
           R(ITEMS, r"^int Pickup_Weapon", end=r"^}"), m["use_hold"], m["usereload_hold"],
           R(PMOVE, r"^int BG_UseHoldTime"), R(ITEMS, r"^void G_CommitWeaponPickup")),
        "Respawn: after g_weaponrespawn seconds (default %s), g_weaponTeamRespawn (default %s) in Team Deathmatch, "
        "unless wait is set (%s)." % (m["respawn"], m["team_respawn"], R(ITEMS, r"g_gametype.integer == GT_TEAM \)", after=r"^int Pickup_Weapon")),
        drop_note,
    ]
    for cls, wp in (("weapon_m16", "WP_M16"), ("weapon_g19", "WP_G19"), ("weapon_m40a3", "WP_M40A3"),
                    ("weapon_shotgun", "WP_SHOTGUN")):
        it = items[cls]
        name = catalog.get(wp, it["pickup"])
        model = item_model(cls)
        extra = []
        if cls == "weapon_m16":
            extra.append("One gun with two modes: the rifle and its Masterkey underbarrel, each with its own "
                         "ammunition. weapon_masterkey is not a map item.")
        if cls == "weapon_m40a3":
            extra.append("The classname keeps the gun's old name.")
        if not model:
            extra.append("No Peace world model yet: the game still loads %s (%s), which Peace does not ship, so "
                         "the editor draws a box." % (it["model"], R("code/game/bg_misc.c", re.escape('"%s"' % it["model"]))))
        C.append(EClass(
            cls, "point", "0.2 0.6 1", status="peace", box=ibox, model=model,
            text="Map gun, the %s (%s, %s)." % (name, it["giTag"], R("code/game/bg_misc.c", r'"%s"' % cls)),
            keys=item_keys(), flags=[suspended()], notes=extra + gun_notes))

    legacy = ("weapon_machinegun", "weapon_rocketlauncher", "weapon_grenadelauncher", "weapon_lightning",
              "weapon_railgun", "weapon_plasmagun", "weapon_bfg")
    for cls in legacy:
        it = items[cls]
        C.append(EClass(
            cls, "point", "0.45 0.45 0.55", status="legacy", box=ibox, model=item_model(cls),
            text="%s (%s). It still works as a map gun and is still in the class catalog (%s), but its model "
                 "and icon are retail Quake 3 files Peace does not ship. Avoid it in Peace maps until it has "
                 "Peace art." % (it["pickup"], R("code/game/bg_misc.c", r'"%s"' % cls),
                                 R("code/game/bg_loadout.c", r"\{%s," % it["giTag"])),
            keys=item_keys(), flags=[suspended()], notes=gun_notes))

    nonmw2 = {
        "item_health_small": "health", "item_health": "health", "item_health_large": "health",
        "item_health_mega": "health", "item_armor_shard": "armor", "item_armor_combat": "armor",
        "item_armor_body": "armor", "item_quad": "powerup", "item_enviro": "powerup",
        "item_haste": "powerup", "item_invis": "powerup", "item_regen": "powerup", "item_flight": "powerup",
        "holdable_teleporter": "holdable", "holdable_medkit": "holdable",
    }
    for cls, kind in sorted(nonmw2.items()):
        it = items[cls]
        count = None
        if kind == "health":
            count = "Health given instead of %d (%s)." % (it["quantity"], R(ITEMS, r"quantity = ent->count;", after=r"^int Pickup_Health"))
        if kind == "powerup":
            count = "Seconds the powerup lasts instead of %d (%s)." % (it["quantity"], R(ITEMS, r"quantity = ent->count;", after=r"^int Pickup_Powerup"))
        C.append(EClass(
            cls, "point", "0.6 0.6 0.6", status="nonmw2", box=ibox, model=item_model(cls),
            text="Quake 3 %s: %s (%s). It still works in Peace, but MW2 has no pickup like it, and its model "
                 "is a retail Quake 3 file Peace does not ship." % (kind, it["pickup"], R("code/game/bg_misc.c", r'"%s"' % cls)),
            keys=item_keys(count, powerup=(kind == "powerup")), flags=[suspended()],
            notes=[drop_note] + (["Powerups first appear 30 to 60 seconds into the map (%s)."
                                  % R(ITEMS, r"respawn = 45 \+ crandom\(\) \* 15")] if kind == "powerup" else [])
                  + (["It is used with the use-item button (+button2), which Peace's default binds leave "
                      "unbound (%s)." % R(PMOVE, r"pm->cmd.buttons & BUTTON_USE_HOLDABLE")] if kind == "holdable" else [])))

    for team, color in (("red", "1 0 0"), ("blue", "0 0 1")):
        cls = "team_CTF_%sflag" % team
        C.append(EClass(
            cls, "point", color, status="stock", box=ibox, model=item_model(cls),
            text="Capture the Flag: the %s team's flag (%s). Only Capture the Flag uses it; the model is a retail "
                 "Quake 3 file." % (team, R("code/game/bg_misc.c", r'"%s"' % cls)),
            keys=[], notes=[drop_note],
            ignore={"wait": "the flag's return is the CTF code's", "random": "as wait",
                    "noglobalsound": "read only for powerups"}))

    # ------------------------------------------------------------------
    # Brush entities
    # ------------------------------------------------------------------
    sd_movers = ("Rounds: a new S&D round does not reset movers (%s): a door left open stays open. Avoid movers in "
                 "S&D maps for now." % R(SNDDOC, r"Arbitrary map-specific movers"))
    retail_sound = lambda f: ("Its sounds are retail Quake 3 files (%s) that Peace does not ship, so it moves "
                              "silently." % R(MOVER, re.escape(f)))

    def mover_keys(speed_text=None, dmg=None, model2=True, light=True, noise_text=None,
                   targetname=True, target=True, team=True):
        k = []
        if speed_text:
            k.append(Key("speed", "Speed", "real", speed_text))
        if dmg is not None:
            k.append(Key("dmg", "Damage", "integer", "Damage each frame to whatever blocks it (default %s)." % dmg, default=str(dmg)))
        if model2:
            k.append(Key("model2", "Extra model", "model",
                         "A model drawn with the brushes, which still do the colliding (%s). MD3 or IQM, Peace files only."
                         % R(MOVER, r"ent->s.modelindex2 = G_ModelIndex\( ent->model2 \)")))
        if noise_text:
            k.append(Key("noise", "Loop sound", "sound", noise_text))
        if light:
            k.append(Key("light", "Light radius", "real",
                         "Gives the mover a dynamic light this big (%s)." % R(MOVER, r'G_SpawnFloat\( "light"')))
            k.append(Key("color", "Light colour", "color", "Colour of that light, default 1 1 1."))
        if targetname:
            k.append(tname("Name other entities use to trigger it."))
        if target:
            k.append(tgt("Entities fired when it reaches its open position."))
        if team:
            k.append(Key("team", "Team", "string", "Movers with the same team name move together."))
        return k

    door_noise = ("A looping sound. Doors, plats and buttons replace it with nothing the first time they "
                  "move (%s)." % R(MOVER, r"ent->s.loopSound = ent->soundLoop;", after=r"^void Use_BinaryMover"))
    C.append(EClass(
        "func_door", "group", "0 0.5 0.8", status="stock",
        text="A door: the brushes slide along angle by their own size less lip, wait, and slide back (%s)."
             % R(MOVER, r"^void SP_func_door"),
        keys=[Key("angle", "Direction", "direction", "Direction it opens: a yaw, or -1 up, -2 down (%s)." % R("code/game/g_utils.c", r"^void G_SetMovedir")),
              Key("speed", "Speed", "real", "Units per second (default 400) (%s)." % R(MOVER, r"ent->speed = 400")),
              Key("wait", "Wait", "real", "Seconds it stays open (default 2) (%s). A negative value closes it again at "
                  "once in this code: there is no stay-open value." % R(MOVER, r"ent->wait = 2;"))]
             + [Key("lip", "Lip", "real", "Units left showing when open (default 8) (%s)." % R(MOVER, r'G_SpawnFloat\( "lip", "8"', after=r"^void SP_func_door"), default="8"),
                Key("health", "Health", "integer", "If set, it opens when shot instead of when touched (%s)." % R(MOVER, r'G_SpawnInt\( "health"'))]
             + mover_keys(dmg=2, noise_text=door_noise),
        flags=[Flag(0, "START_OPEN", "Start open", "Starts open and closes when used (%s)." % R(MOVER, r"if \"start_open\"")),
               Flag(2, "CRUSHER", "Crusher", "Keeps closing on whatever blocks it instead of reversing (%s)." % R(MOVER, r"crushers don't reverse"))],
        notes=["Without targetname or health it opens when a player comes near. " + retail_sound("sound/movers/doors/dr1_strt.wav"),
               "Put the door brush on an area portal (common/areaportal) to have it close off vis.", sd_movers]))
    C.append(EClass(
        "func_plat", "group", "0 0.5 0.8", status="stock",
        text="A lift: drawn at its top position, it rests at the bottom and rises when a player stands on "
             "it (%s)." % R(MOVER, r"^void SP_func_plat"),
        keys=[Key("speed", "Speed", "real", "Units per second (default 200).", default="200"),
              Key("lip", "Lip", "real", "Default 8.", default="8"),
              Key("height", "Height", "real", "Distance it travels; default its own height less lip (%s)." % R(MOVER, r'G_SpawnFloat\( "height", "0"')),
              Key("wait", "Wait", "real", "Read but ignored: a plat always waits 1 second at the top (%s)." % R(MOVER, r"ent->wait = 1000;"))]
             + mover_keys(dmg=2, noise_text=door_noise),
        notes=[retail_sound("sound/movers/plats/pt1_strt.wav"), sd_movers]))
    C.append(EClass(
        "func_button", "group", "0 0.5 0.8", status="stock",
        text="A button: touched (or shot, with health), it moves along angle, fires its targets, waits and "
             "returns (%s)." % R(MOVER, r"^void SP_func_button"),
        keys=[Key("angle", "Direction", "direction", "Direction it moves: a yaw, or -1 up, -2 down."),
              Key("speed", "Speed", "real", "Units per second (default 40) (%s)." % R(MOVER, r"ent->speed = 40;")),
              Key("wait", "Wait", "real", "Seconds before it returns (default 1)."),
              Key("lip", "Lip", "real", "Default 4 (%s)." % R(MOVER, r'G_SpawnFloat\( "lip", "4"'), default="4"),
              Key("health", "Health", "integer", "If set, it is pressed by shooting it.")]
             + mover_keys(dmg=None, noise_text=door_noise),
        notes=[retail_sound("sound/movers/switches/butn2.wav"), sd_movers]))
    C.append(EClass(
        "func_static", "group", "0 0.5 0.8", status="stock",
        text="Brushes that do nothing but can be switched by game type keys or carry an extra model "
             "(%s)." % R(MOVER, r"^void SP_func_static"),
        keys=mover_keys(noise_text="A sound looped where it stands.", targetname=False, target=False, team=False),
        notes=["Use it, not worldspawn, for brushes that only some game types should have (gametype key)."]))
    C.append(EClass(
        "func_rotating", "group", "0 0.5 0.8", status="stock",
        text="Spins for ever around its origin brush (common/origin), about the Z axis unless a flag says "
             "otherwise (%s)." % R(MOVER, r"^void SP_func_rotating"),
        keys=[Key("speed", "Speed", "real", "Degrees per second (default 100).", default="100")]
             + mover_keys(dmg=2, noise_text="A sound looped while it spins.", targetname=False, target=False, team=False),
        flags=[Flag(2, "X_AXIS", "X axis", "Spin about the X axis (%s)." % R(MOVER, r"ent->spawnflags & 4", after=r"^void SP_func_rotating")),
               Flag(3, "Y_AXIS", "Y axis", "Spin about the Y axis.")],
        notes=["It always spins: the old START_ON flag is not read.", sd_movers]))
    C.append(EClass(
        "func_bobbing", "group", "0 0.5 0.8", status="stock",
        text="Bobs up and down for ever (%s)." % R(MOVER, r"^void SP_func_bobbing"),
        keys=[Key("speed", "Cycle", "real", "Seconds per full bob (default 4).", default="4"),
              Key("height", "Height", "real", "Distance either way (default 32).", default="32"),
              Key("phase", "Phase", "real", "0 to 1: where in the cycle it starts.", default="0")]
             + mover_keys(dmg=2, noise_text="A sound looped while it moves.", targetname=False, target=False, team=False),
        flags=[Flag(0, "X_AXIS", "X axis", "Bob along X instead."), Flag(1, "Y_AXIS", "Y axis", "Bob along Y instead.")],
        notes=[sd_movers]))
    C.append(EClass(
        "func_pendulum", "group", "0 0.5 0.8", status="stock",
        text="Swings for ever around its origin brush; the swing time follows the length below the origin "
             "and g_gravity (%s)." % R(MOVER, r"^void SP_func_pendulum"),
        keys=[Key("speed", "Swing", "real", "Degrees either way (default 30).", default="30"),
              Key("phase", "Phase", "real", "0 to 1: where in the swing it starts.", default="0")]
             + mover_keys(dmg=2, noise_text="A sound looped while it moves.", targetname=False, target=False, team=False),
        notes=[sd_movers]))
    C.append(EClass(
        "func_train", "group", "0 0.5 0.8", status="stock",
        text="Moves along path_corner entities, starting at the first one it targets. Needs an origin brush "
             "(%s)." % R(MOVER, r"^void SP_func_train"),
        keys=[Key("speed", "Speed", "real", "Units per second (default 100); a path_corner's own speed wins (%s)." % R(MOVER, r"if the path_corner has a speed")),
              tgt("The first path_corner. Without it the train is removed (%s)." % R(MOVER, r"func_train without a target"))]
             + mover_keys(dmg=2, noise_text="A sound looped while it moves.", targetname=False, target=False, team=False),
        flags=[Flag(2, "BLOCK_STOPS", "Block stops", "Stops when blocked and deals no damage (%s)." % R(MOVER, r"TRAIN_BLOCK_STOPS\) \{"))],
        notes=["START_ON and TOGGLE are defined but not read (%s)." % R(MOVER, r"#define TRAIN_START_ON"), sd_movers]))
    C.append(EClass(
        "func_group", "group", "0 0 0", status="compile", generic=False,
        text="Groups brushes for editing; q3map2 merges them into the world, and the game removes the "
             "entity (%s)." % R(SPAWN, r'\{"func_group", SP_info_null\}'),
        keys=[Key("_lightmapscale", "Lightmap scale", "real", "q3map2: lightmap sample size scale for these brushes.", source="q3map2"),
              Key("_castShadows", "Cast shadows", "integer", "q3map2: shadow group these brushes cast into; 0 none.", source="q3map2"),
              Key("_receiveShadows", "Receive shadows", "integer", "q3map2: shadow group they receive from.", source="q3map2"),
              Key("_shadeangle", "Smoothing angle", "real", "q3map2: smooth the lighting across edges sharper than this many degrees.", source="q3map2")]))

    # ------------------------------------------------------------------
    # Triggers (brush) and timers
    # ------------------------------------------------------------------
    trig_note = "Give every face of the brush the common/trigger texture."
    C.append(EClass(
        "trigger_multiple", "group", "0.5 0.5 0.5", status="stock",
        text="Fires its targets when a player touches it, at most once every wait seconds (%s)." % R(TRIG, r"^void SP_trigger_multiple"),
        keys=[Key("wait", "Wait", "real", "Seconds between firings (default 0.5); -1 fires once and removes it (%s)." % R(TRIG, r"we can't just remove \(self\) here"), default="0.5"),
              Key("random", "Random", "real", "Varies wait by up to this much either way; must be below wait (%s)." % R(TRIG, r"trigger_multiple has random >= wait"), default="0"),
              tgt("Entities to fire."), tname("Name that lets other entities fire it too.")],
        flags=[Flag(0, "RED_ONLY", "Red only", "Only red team players fire it (%s)." % R(TRIG, r"activator->client->sess.sessionTeam != TEAM_RED", after=r"^void multi_trigger")),
               Flag(1, "BLUE_ONLY", "Blue only", "Only blue team players fire it.")],
        notes=[trig_note, "In S&D, red and blue are teams, not sides: the attacking team changes colour after a side switch."]))
    C.append(EClass(
        "trigger_always", "point", "0.5 0.5 0.5", status="stock", box=small,
        text="Fires its targets once, 300 ms after the map starts, and is removed (%s)." % R(TRIG, r"^void SP_trigger_always"),
        keys=[tgt("Entities to fire.")]))
    C.append(EClass(
        "trigger_push", "group", "0.5 0.5 0.5", status="stock",
        text="Jump pad: throws a touching player so the arc peaks at its target (%s)." % R(TRIG, r"^void SP_trigger_push"),
        keys=[tgt("The target_position (or info_notnull) at the top of the arc. Without one it is removed (%s)." % R(TRIG, r"^void AimAtTarget"))],
        notes=[trig_note, "A Quake 3 feature, not MW2. Its sound is a retail file (%s)." % R(TRIG, r'G_SoundIndex\("sound/world/jumppad.wav"\)')]))
    C.append(EClass(
        "trigger_teleport", "group", "0.5 0.5 0.5", status="stock",
        text="Teleports a touching player to its target, facing the target's angles at 400 units per "
             "second; whoever stands there dies (%s, %s)." % (R(TRIG, r"^void SP_trigger_teleport"), R(MISC, r"^void TeleportPlayer")),
        keys=[tgt("The destination: misc_teleporter_dest, target_position or info_notnull.")],
        flags=[Flag(0, "SPECTATOR", "Spectators only", "Only spectators can use it (%s)." % R(TRIG, r"Spectators only\?"))],
        notes=[trig_note, "A Quake 3 feature, not MW2."]))
    C.append(EClass(
        "trigger_hurt", "group", "0.5 0.5 0.5", status="stock",
        text="Damages whatever touches it, every server frame (%s). Triggering it switches it on and off." % R(TRIG, r"^void SP_trigger_hurt"),
        keys=[Key("dmg", "Damage", "integer", "Damage each time (default 5) (%s)." % R(TRIG, r"self->damage = 5;"), default="5"),
              tname("Name used to switch it on and off.")],
        flags=[Flag(0, "START_OFF", "Start off", "Starts switched off."),
               Flag(2, "SILENT", "Silent", "No sound (%s)." % R(TRIG, r"self->spawnflags & 4\) \)")),
               Flag(3, "NO_PROTECTION", "No protection", "Nothing stops the damage, god mode included."),
               Flag(4, "SLOW", "Slow", "Damages once a second instead (%s)." % R(TRIG, r"self->spawnflags & 16"))],
        notes=[trig_note, "For deadly drops use a dmg of 1000 or more."]))
    C.append(EClass(
        "func_timer", "point", "0.3 0.1 0.6", status="stock", box=small,
        text="Fires its targets again and again; triggering it switches it on and off (%s)." % R(TRIG, r"^void SP_func_timer"),
        keys=[Key("wait", "Wait", "real", "Seconds between firings (default 1).", default="1"),
              Key("random", "Random", "real", "Varies wait by up to this much either way. The code default is 1, which equals wait and is cut to 0.9 with a warning: set it (%s)." % R(TRIG, r'G_SpawnFloat\( "random", "1"'), default="1"),
              tgt("Entities to fire."), tname("Name used to switch it on and off.")],
        flags=[Flag(0, "START_ON", "Start on", "Running from the start (%s)." % R(TRIG, r"self->spawnflags & 1", after=r"^void SP_func_timer"))]))

    # ------------------------------------------------------------------
    # Targets
    # ------------------------------------------------------------------
    C.append(EClass(
        "target_give", "point", "1 0 0", status="stock", box=small,
        text="When fired, gives the activator every item its target names, as if touched (%s)." % R(TARG, r"^void Use_Target_Give"),
        keys=[tgt("The items to give (give them a targetname so they start hidden)."), tname("Name used to fire it.")],
        notes=["Peace guns follow the touch rule: they only top up the reserve of a gun you already carry."]))
    C.append(EClass(
        "target_remove_powerups", "point", "1 0 0", status="nonmw2", box=small,
        text="When fired, takes away the activator's powerups and returns a carried flag (%s)." % R(TARG, r"^void Use_target_remove_powerups"),
        keys=[tname("Name used to fire it.")]))
    C.append(EClass(
        "target_delay", "point", "1 0 0", status="stock", box=small,
        text="When fired, waits and then fires its own targets (%s)." % R(TARG, r"^void SP_target_delay"),
        keys=[Key("delay", "Delay", "real", "Seconds to wait; read before wait (%s)." % R(TARG, r'G_SpawnFloat\( "delay"')),
              Key("wait", "Wait", "real", "Seconds to wait when delay is not set (default 1).", default="1"),
              Key("random", "Random", "real", "Varies the delay by up to this much either way."),
              tgt("Entities to fire."), tname("Name used to fire it.")]))
    C.append(EClass(
        "target_speaker", "point", "1 0 0", status="stock", box=small,
        text="Plays a sound: once each time it is fired, on a timer, or looped (%s)." % R(TARG, r"^void SP_target_speaker"),
        keys=[Key("noise", "Sound", "sound",
                  "The sound file; .wav is added when missing. REQUIRED: without it the map does not load "
                  "(%s). A name starting with * plays on the activator." % R(TARG, r"target_speaker without a noise key")),
              Key("wait", "Repeat", "real", "Seconds between automatic plays; 0 (default) plays only when fired."),
              Key("random", "Random", "real", "Varies the repeat time by up to this much either way."),
              tname("Name used to fire it (or to switch a looping one).")],
        flags=[Flag(0, "LOOPED_ON", "Looped, on", "Loops, playing from the start; firing switches it (%s)." % R(TARG, r"check for prestarted looping sound")),
               Flag(1, "LOOPED_OFF", "Looped, off", "Loops once fired; firing again stops it."),
               Flag(2, "GLOBAL", "Global", "Heard at full volume everywhere."),
               Flag(3, "ACTIVATOR", "Activator", "Plays on the player who fired it.")],
        notes=["Peace ships only a few sounds (sound/weapons/...): point noise at Peace files only."]))
    C.append(EClass(
        "target_print", "point", "1 0 0", status="stock", box=small,
        text="When fired, prints message in the middle of the screen (%s)." % R(TARG, r"^void Use_Target_Print"),
        keys=[Key("message", "Message", "string", "Text to print."), tname("Name used to fire it.")],
        flags=[Flag(0, "REDTEAM", "Red team", "Only the red team sees it."),
               Flag(1, "BLUETEAM", "Blue team", "Only the blue team sees it."),
               Flag(2, "PRIVATE", "Private", "Only the activator sees it.")]))
    C.append(EClass(
        "target_laser", "point", "0 0.5 0.8", status="stock", box=small,
        text="A damaging beam toward its target, or along angles; firing it switches it (%s)." % R(TARG, r"^void target_laser_start"),
        keys=[Key("angles", "Direction", "angles", "Beam direction when there is no target."),
              tgt("Entity the beam aims at."),
              Key("dmg", "Damage", "integer", "Damage each server frame to what the beam hits (default 1).", default="1"),
              tname("Name used to switch it.")],
        flags=[Flag(0, "START_ON", "Start on", "On from the start.")]))
    C.append(EClass(
        "target_score", "point", "1 0 0", status="stock", box=small,
        text="When fired, gives the activator count points (%s)." % R(TARG, r"^void SP_target_score"),
        keys=[Key("count", "Points", "integer", "Points given (default 1).", default="1"), tname("Name used to fire it.")]))
    C.append(EClass(
        "target_teleporter", "point", "1 0 0", status="stock", box=small,
        text="When fired, teleports the activator to its target (%s)." % R(TARG, r"^void target_teleporter_use"),
        keys=[tgt("The destination."), tname("Name used to fire it.")]))
    C.append(EClass(
        "target_relay", "point", "0.5 0.5 0.5", status="stock", box=small,
        text="When fired, fires its targets, optionally only for one team or only one target (%s)." % R(TARG, r"^void target_relay_use"),
        keys=[tgt("Entities to fire."), tname("Name used to fire it.")],
        flags=[Flag(0, "RED_ONLY", "Red only", "Only when a red player fired it."),
               Flag(1, "BLUE_ONLY", "Blue only", "Only when a blue player fired it."),
               Flag(2, "RANDOM", "Random", "Fires one of its targets at random.")]))
    C.append(EClass(
        "target_kill", "point", "0.5 0.5 0.5", status="stock", box=small,
        text="When fired, kills the activator (%s)." % R(TARG, r"^void target_kill_use"),
        keys=[tname("Name used to fire it.")]))
    C.append(EClass(
        "target_position", "point", "0 0.5 0", status="stock", box="-4 -4 -4 4 4 4",
        text="A point other entities aim at: jump pads, teleporters, the intermission camera (%s)." % R(TARG, r"^void SP_target_position"),
        keys=[tname("Name the other entity targets.")]))
    C.append(EClass(
        "target_location", "point", "0 0.5 0", status="stock", box=small,
        text="Names a place for the team overlay: a player is at the nearest location in sight, else the "
             "nearest (%s)." % R(TARG, r"^void SP_target_location"),
        keys=[Key("message", "Name", "string", "The place name."),
              Key("count", "Colour", "integer", "Colour of the name, 0 to 7 (%s)." % R(TEAM, r"best->count \+ '0'"))],
        notes=["At most %s per map (MAX_LOCATIONS, %s)." % (V("code/qcommon/q_shared.h", r"#define MAX_LOCATIONS\s+(\d+)"), R("code/qcommon/q_shared.h", r"#define MAX_LOCATIONS"))]))
    C.append(EClass(
        "target_push", "point", "0.5 0.5 0.5", status="stock", box=small,
        text="When fired, throws the activator along angles at speed, or toward its target's apex (%s)." % R(TRIG, r"^void SP_target_push"),
        keys=[Key("speed", "Speed", "real", "Units per second (default 1000).", default="1000"),
              Key("angles", "Direction", "angles", "Push direction when there is no target."),
              tgt("A target_position at the top of the arc."), tname("Name used to fire it.")],
        flags=[Flag(0, "BOUNCEPAD", "Bounce pad", "Plays the jump pad sound instead of the wind sound (both retail files).")]))

    # ------------------------------------------------------------------
    # Info, paths, misc
    # ------------------------------------------------------------------
    C.append(EClass(
        "info_null", "point", "0 0.5 0", status="compile", box="-4 -4 -4 4 4 4", generic=False,
        text="A point that only q3map2 and tools use, for example a spotlight's target. The game removes it "
             "(%s), but it stays in the BSP." % R(MISC, r"^void SP_info_null"),
        keys=[tname("Name a light or other entity targets."),
              Key("angle", "Yaw", "angle", "Used by checker markers (below).")],
        notes=["Ladder check: an info_null with a targetname starting check_ladder, set just above the floor "
               "in front of a ladder with angle facing it, makes the checker walk into the ladder and climb it.",
               "Timing marker: an info_null with a targetname timing_<label> (for example timing_mid), resting "
               "on the floor or just above it, is a place the S&D timings report each side's arrival at (the floor "
               "a standing player fits on within %d units below it). Give each marker its own label." % m["nav_marker"],
               "Perch marker: an info_null with a targetname perch_<label> standing on a cover top, a ledge or a "
               "roof marks the perch the S&D audit finds there as intended: a landing on that floor is then listed, "
               "not warned about (where the checker's grid has no spot for the marker's floor or the landing's, one "
               "within %g units of the landing and %g in height)." % (m["aud_mark"], m["aud_mark_z"]),
               "Watch marker: an info_null with a targetname watch_<label> on the floor of a head-glitch watch "
               "the S&D audit finds (one of the area's spots, or a spot next to one on the same floor) marks that "
               "watch as intended: it is then listed, not warned about."]))
    C.append(EClass(
        "info_notnull", "point", "0 0.5 0", status="stock", box="-4 -4 -4 4 4 4",
        text="A point the game keeps, for entities that aim at it (%s). Same as target_position." % R(MISC, r"^void SP_info_notnull"),
        keys=[tname("Name the other entity targets.")]))
    C.append(EClass(
        "path_corner", "point", "0.5 0.3 0", status="stock", box=small,
        text="A stop on a func_train's path (%s)." % R(MOVER, r"^void SP_path_corner"),
        keys=[tname("REQUIRED: a path_corner without one is removed."),
              tgt("The next path_corner; other targets it has are fired when the train arrives."),
              Key("speed", "Speed", "real", "Train speed to the next corner."),
              Key("wait", "Wait", "real", "Seconds the train waits here (%s)." % R(MOVER, r"if \( next->wait \)"))]))
    C.append(EClass(
        "misc_teleporter_dest", "point", "1 0 0", status="stock", box="-16 -16 -24 16 16 32",
        text="Where a teleporter sends players, facing its angles (%s)." % R(MISC, r"^void SP_misc_teleporter_dest"),
        keys=[Key("angles", "Pitch Yaw Roll", "angles", "Exit direction."), tname("Name the teleporter targets.")],
        notes=["Whoever stands on it when a player arrives is killed."]))
    C.append(EClass(
        "misc_portal_surface", "point", "0 0 1", status="stock", box=small,
        text="Makes the portal surface within 64 units show the view of the targeted misc_portal_camera, "
             "or a mirror when there is no target (%s)." % R(MISC, r"^void SP_misc_portal_surface"),
        keys=[tgt("The misc_portal_camera.")],
        notes=["The surface needs a shader with the portal keyword."]))
    C.append(EClass(
        "misc_portal_camera", "point", "0 0 1", status="stock", box=small,
        text="The camera a misc_portal_surface shows (%s)." % R(MISC, r"^void SP_misc_portal_camera"),
        keys=[Key("angles", "Pitch Yaw Roll", "angles", "View direction, unless target is set."),
              tgt("An entity to look at."),
              Key("roll", "Roll", "real", "Roll of the view in degrees (%s)." % R(MISC, r'G_SpawnFloat\( "roll"')),
              tname("Name the portal surface targets.")],
        flags=[Flag(0, "SLOWROTATE", "Slow rotate", "The view rotates slowly (%s)." % R(MISC, r"owner->spawnflags & 1")),
               Flag(1, "FASTROTATE", "Fast rotate", "The view rotates fast."),
               Flag(2, "NOSWING", "No swing", "No swing.")]))
    for cls, what in (("shooter_rocket", "rockets"), ("shooter_grenade", "grenades"), ("shooter_plasma", "plasma")):
        C.append(EClass(
            cls, "point", "1 0 0", status="legacy", box="-16 -16 -16 16 16 16",
            text="When fired, shoots Quake 3 %s toward its target or along angles (%s). Not MW2; the shots "
                 "use retail Quake 3 art." % (what, R(MISC, r"^void SP_%s" % cls)),
            keys=[Key("angles", "Direction", "angles", "Direction when there is no target."), tgt("Entity to aim at."),
                  Key("random", "Spread", "real", "Random spread in degrees (default 1) (%s)." % R(MISC, r"ent->random = 1.0;"), default="1"),
                  tname("Name used to fire it.")]))

    # ------------------------------------------------------------------
    # Compile time and renderer
    # ------------------------------------------------------------------
    C.append(EClass(
        "light", "point", "0 1 0", status="compile", box=small, generic=False,
        text="A light q3map2 bakes into the lightmaps; the game removes the entity (%s)." % R(MISC, r"^void SP_light"),
        keys=[Key("light", "Intensity", "real", "q3map2: brightness (default 300).", default="300", source="q3map2"),
              Key("_color", "Colour", "color", "q3map2: light colour, default 1 1 1.", source="q3map2"),
              Key("target", "Target", "target", "q3map2: aim it at an info_null to make a spotlight.", source="q3map2"),
              Key("radius", "Spot radius", "real", "q3map2: spotlight radius at the target (default 64).", default="64", source="q3map2"),
              Key("_sun", "Sun", "boolean", "q3map2: 1 turns the spotlight into a sun shining from infinitely far along it.", source="q3map2"),
              Key("_deviance", "Penumbra", "real", "q3map2: size of the light for soft shadows (with _samples).", source="q3map2"),
              Key("_samples", "Samples", "integer", "q3map2: samples across _deviance.", source="q3map2"),
              Key("_filterradius", "Filter radius", "real", "q3map2: blurs this light's contribution.", source="q3map2")],
        flags=[Flag(0, "LINEAR", "Linear", "q3map2: linear falloff instead of inverse square."),
               Flag(1, "NOANGLE", "No angle", "q3map2: ignore the angle the light hits a surface at."),
               Flag(4, "NOGRID", "No grid", "q3map2: leave it out of the light grid that lights players and items.")],
        notes=["The dev sky (textures/peace_dev/sky) already lights outdoor areas; indoor areas need lights."]))
    C.append(EClass(
        "misc_model", "point", "1 0.5 0.25", status="compile", box="-16 -16 -16 16 16 16", generic=False,
        text="A static model q3map2 bakes into the map; the game never spawns it (%s)." % R(MISC, r"^void SP_misc_model"),
        keys=[Key("model", "Model", "model", "q3map2: the model file. MD3 is the safe choice; NetRadiant-custom's q3map2 also bakes an IQM.", source="q3map2"),
              Key("angles", "Pitch Yaw Roll", "angles", "q3map2: orientation.", source="q3map2"),
              Key("modelscale", "Scale", "real", "q3map2: uniform scale (default 1).", default="1", source="q3map2"),
              Key("modelscale_vec", "Scale XYZ", "real3", "q3map2: scale per axis; wins over modelscale.", source="q3map2"),
              Key("_remap", "Shader remap", "string", "q3map2: old;new replaces a shader of the model (* for all). More remaps: _remap2, _remap3...", source="q3map2"),
              Key("_frame", "Frame", "integer", "q3map2: animation frame to bake.", source="q3map2"),
              Key("_castShadows", "Cast shadows", "integer", "q3map2: shadow group, 0 none.", source="q3map2"),
              Key("_receiveShadows", "Receive shadows", "integer", "q3map2: shadow group it receives from.", source="q3map2"),
              Key("_lightmapscale", "Lightmap scale", "real", "q3map2: lightmap sample size scale.", source="q3map2")],
        flags=[Flag(1, "CLIP_MODEL", "Clip model", "q3map2: make the model's triangles solid."),
               Flag(2, "FORCE_META", "Force meta", "q3map2: lightmap the model like map surfaces."),
               Flag(6, "NO_SMOOTH", "No smoothing", "q3map2: keep the model's own normals.")],
        notes=["Every shader the model uses must be a Peace asset."]))
    C.append(EClass(
        "misc_cubemap", "point", "0.5 0.8 1", status="renderer", box=small, generic=False, origin="renderer",
        text="A reflection probe for the opengl2 renderer, read from the BSP when r_cubeMapping is on (default "
             "off) (%s, %s)." % (R("code/renderergl2/tr_bsp.c", r'R_LoadCubemapEntities\("misc_cubemap"\)'),
                                 R("code/renderergl2/tr_init.c", r'Cvar_Get\( "r_cubeMapping", "0"')),
        keys=[Key("radius", "Radius", "real", "Parallax radius (default 1000) (%s)." % R("code/renderergl2/tr_bsp.c", r'"radius"'), default="1000", source="renderer"),
              Key("name", "Name", "string", "Probe name.", source="renderer")],
        notes=["The game has no spawn function for it: it prints misc_cubemap doesn't have a spawn function and removes it (%s)." % R(SPAWN, r"doesn't have a spawn function")]))

    # ------------------------------------------------------------------
    # Hidden classnames, with the reason
    # ------------------------------------------------------------------
    hidden = {}
    action = "an action weapon (%s): BG_WeaponItem refuses it (%s), so Touch_Item never picks it up (%s)" % (
        R("code/game/bg_loadout.c", r"^qboolean BG_IsActionWeapon"), R(PMOVE, r"BG_IsActionWeapon\(def->giTag\)"),
        R(ITEMS, r"if \(!BG_WeaponItem\(&ent->s, &gun\) \|\| BG_MatchingWeaponSlot"))
    for cls in ("weapon_knife", "weapon_frag", "weapon_flash", "weapon_semtex", "weapon_throwingknife",
                "weapon_tacticalinsertion"):
        hidden[cls] = action
    hidden["weapon_masterkey"] = ("the M16's underbarrel mode, never its own item: BG_WeaponItem refuses a weapon "
                                  "that is not its own base weapon (%s)" % R(PMOVE, r"BG_BaseWeapon\(def->giTag\) != def->giTag"))
    for cls in ("weapon_gauntlet", "weapon_grapplinghook"):
        hidden[cls] = "magazine size 0 (%s): BG_WeaponItem refuses it (%s)" % (
            R(PMOVE, r"0,\s*// WP_GAUNTLET" if cls == "weapon_gauntlet" else r"WP_GRAPPLING_HOOK \(infinite\)"),
            R(PMOVE, r"BG_WeaponMagSize\(def->giTag\) <= 0"))
    for it in item_table():
        if it["giType"] == "IT_AMMO":
            hidden[it["classname"]] = ("Quake 3 ammo: Add_Ammo adds up to 200 to ps->ammo[] (%s), which Peace "
                                       "uses as each carried gun's loaded magazine (%s), so it overfills magazines; "
                                       "no Peace gun has an ammo item"
                                       % (R(ITEMS, r"^void Add_Ammo"), R(PMOVE, r"gun->ammo = ps->ammo\[gun->weapon\];")))
    bots = ("a bot navigation hint read only by botlib (%%s); Peace maps have no .aas navigation file and botlib "
            "refuses a map without one (%s)" % R(CLI, r"which refuses any map without an \.aas"))
    hidden["info_camp"] = bots % R("code/botlib/be_ai_goal.c", r'"info_camp"', nth=2)
    hidden["item_botroam"] = bots % R("code/botlib/be_ai_goal.c", r'"item_botroam"')

    return C, hidden


# ---------------------------------------------------------------------------
# Checks
# ---------------------------------------------------------------------------

def check_decisions(classes, hidden):
    """Every classname of the baseq3 build documented or hidden, and nothing
    documented that the code does not have."""
    errors = []
    spawned = {name: ("spawns[]", func, line) for name, func, line in spawn_table()}
    for it in item_table():
        spawned[it["classname"]] = ("bg_itemlist[]", None, it["line"])
    documented = {c.name for c in classes}
    extra_ok = {"worldspawn", "misc_cubemap"}  # SP_worldspawn; the GL2 renderer
    for name in sorted(spawned):
        if name not in documented and name not in hidden:
            errors.append("%s (%s, line %d) is spawned by the game but neither documented nor hidden: add it "
                          "to build() in make_entities.py" % (name, spawned[name][0], spawned[name][2]))
        if name in documented and name in hidden:
            errors.append("%s is both documented and hidden" % name)
    for name in sorted(documented | set(hidden)):
        if name not in spawned and name not in extra_ok:
            errors.append("%s is documented or hidden but the game no longer spawns it" % name)
    return errors, spawned


ITEM_TYPES = {}


def check_keys(classes, spawned):
    errors = []
    ITEM_TYPES.update({it["classname"]: it["giType"] for it in item_table()})
    if find(ITEMS, r'if \( item->giType == IT_POWERUP \)', after=r"^void G_SpawnItem") + 2 != \
            find(ITEMS, r'G_SpawnFloat\( "noglobalsound"'):
        errors.append("G_SpawnItem no longer reads noglobalsound for powerups only: update check_keys")
    fields = field_keys()
    generic = generic_keys()
    anywhere = all_spawn_keys()
    for c in classes:
        names = [k.key for k in c.keys]
        if len(names) != len(set(names)):
            errors.append("%s: a key is listed twice" % c.name)
        bits = [f.bit for f in c.flags]
        if len(bits) != len(set(bits)):
            errors.append("%s: a flag bit is listed twice" % c.name)
        for k in c.keys + c.flags:
            for ch in "<>&":
                if ch in k.text or ch in k.name:
                    # NetRadiant-custom puts key text into an HTML tooltip
                    # (entityinspector.cpp EntityAttribute_setTooltip).
                    errors.append("%s %s: no %r in key or flag text (it is shown as HTML)" % (c.name, k.key, ch))
        for k in c.keys:
            if k.source == "game" and k.key not in fields and k.key not in anywhere:
                errors.append("%s: key %s is documented as a game key, but no game code reads it" % (c.name, k.key))
            if k.source == "q3map2" and k.key not in Q3MAP2_KEYS:
                errors.append("%s: q3map2 key %s is not in Q3MAP2_KEYS (check it in q3map2 first)" % (c.name, k.key))
        # every key the spawn function reads with G_Spawn*() must be documented
        where = spawned.get(c.name)
        func = None
        if where and where[0] == "spawns[]":
            func = where[1]
        elif where and where[0] == "bg_itemlist[]":
            func = "G_SpawnItem"
        elif c.name == "worldspawn":
            func = "SP_worldspawn"
        if func:
            for key, at in sorted(keys_read(func).items()):
                if key in generic or key == "classname":
                    continue
                if key == "noglobalsound" and where and where[0] == "bg_itemlist[]" and \
                        ITEM_TYPES.get(c.name) != "IT_POWERUP":
                    continue  # G_SpawnItem reads it only for IT_POWERUP
                if key not in names and key not in c.ignore:
                    errors.append("%s: the game reads key %s (%s) but it is not documented" % (c.name, key, at))
    return errors


# ---------------------------------------------------------------------------
# Output: entities.ent
# ---------------------------------------------------------------------------

def x(s):
    return html.escape(s, quote=False)


def xa(s):
    return html.escape(s, quote=True)


def wrap(text, width=96):
    out, line = [], ""
    for word in text.split():
        if line and len(line) + 1 + len(word) > width:
            out.append(line)
            line = word
        else:
            line = word if not line else line + " " + word
    if line:
        out.append(line)
    return out


def ent_xml(classes, hidden, m, mp_only):
    out = ['<?xml version="1.0" encoding="UTF-8"?>',
           "<!--",
           " Peace entity definitions for NetRadiant-custom.",
           "",
           " GENERATED by mapping/radiant/make_entities.py from Peace's game code. Do not edit:",
           " change the generator and run  python3 mapping/radiant/make_entities.py",
           " (its check option tells whether this file is up to date).",
           "",
           " Every classname the game spawns (g_spawn.c spawns[], bg_misc.c bg_itemlist[]) is",
           " described here, or left out on purpose. Left out, with the reason:"]
    by_reason = {}
    for name in sorted(hidden):
        by_reason.setdefault(hidden[name], []).append(name)
    for reason, names in sorted(by_reason.items(), key=lambda kv: kv[1][0]):
        for i, ln in enumerate(wrap("%s: %s." % (", ".join(names), reason.replace("--", "-")), 90)):
            out.append(("   " if i == 0 else "     ") + ln)
    for i, ln in enumerate(wrap("Not in the baseq3 build at all (#ifdef MISSIONPACK): %s." % ", ".join(mp_only), 90)):
        out.append(("   " if i == 0 else "     ") + ln)
    out += [" Radiant shows a left-out class as an unknown entity, and the checker warns about it.",
            "",
            " Each description starts with a label:"]
    for key in ("peace", "stock", "legacy", "nonmw2", "compile", "renderer", "world"):
        out.append("   %-9s %s" % (STATUS[key][0], STATUS[key][1]))
    out += ["",
            " Peace's own text, under the GPL like the rest of Peace; nothing here is taken from",
            " the Quake 3 gamepack. file:line references point at the code this was generated from.",
            "-->",
            "<classes>",
            "",
            '<list name="peace_site">',
            '<item name="A (0)" value="0"/>',
            '<item name="B (1)" value="1"/>',
            "</list>",
            ""]
    for c in sorted(classes, key=lambda c: c.name):
        head = '<%s name="%s" color="%s"' % (c.kind, c.name, c.color)
        if c.kind == "point":
            head += ' box="%s"' % c.box
        if c.model:
            head += ' model="%s"' % xa(c.model)
        out.append(head + ">")
        # Text is not wrapped: the inspector wraps it to its own width, and
        # a hard line break would show as a ragged edge there.
        out.append(x("%s: %s" % (STATUS[c.status][0], c.text)))
        keys = list(c.keys)
        if c.generic and c.origin == "game":
            keys += [k for k in build_generic(m) if k.key not in {kk.key for kk in keys}]
        if keys:
            out.append("--- keys ---")
            for k in keys:
                dv = ' value="%s"' % xa(k.default) if k.default is not None else ""
                out.append('<%s key="%s" name="%s"%s>%s</%s>' % (k.kind, k.key, xa(k.name), dv, x(k.text), k.kind))
        if c.flags:
            out.append("--- spawnflags ---")
            for f in c.flags:
                out.append('<flag key="%s" name="%s" bit="%d">%s</flag>' % (f.key, xa(f.name), f.bit, x(f.text)))
        if c.notes:
            out.append("--- notes ---")
            for n in c.notes:
                out.append(x(n))
        out.append("</%s>" % c.kind)
        out.append("")
    out.append("</classes>")
    return "\n".join(out) + "\n"


_generic_cache = []


def build_generic(m):
    if not _generic_cache:
        gtn = " ".join(m["sd_names"])
        # Key texts avoid & < > (they end up in an HTML tooltip).
        _generic_cache.extend([
            Key("gametype", "Game types", "string",
                "Keep it only in these game types: it is removed unless the value contains the current type's "
                "name, one of %s (Search and Destroy is snd), for example snd team. The entity key says "
                "tournament where .arena files say tourney (%s)." % (gtn, R(SPAWN, r"gametypeNames\[\]"))),
            Key("notfree", "Not in FFA", "boolean",
                "1 removes it in Free For All, Tournament and Single Player (%s)." % R(SPAWN, r'G_SpawnInt\( "notfree"')),
            Key("notteam", "Not in team games", "boolean",
                "1 removes it in Team Deathmatch and every type above it, Search and Destroy included (%s)."
                % R(SPAWN, r'G_SpawnInt\( "notteam"')),
            Key("notsingle", "Not in single player", "boolean",
                "1 removes it in Single Player (%s)." % R(SPAWN, r'G_SpawnInt\( "notsingle"')),
        ])
    return _generic_cache


# ---------------------------------------------------------------------------
# Output: the mapping guide
# ---------------------------------------------------------------------------

TOOLS = [
    ("caulk", "Faces nobody sees: the outside of the map, backs of walls, undersides. Solid, seals the map, never drawn. Caulk every face the player cannot see."),
    ("nodraw", "Invisible and solid to everything, but detail: it does not seal the map or block vis."),
    ("nodrawnonsolid", "Invisible and stops nothing."),
    ("clip", "Player clip: stops players only; shots and grenades pass. Smooths stairs and keeps players off ledges."),
    ("weapclip", "Full clip: stops players, shots and grenades; detail, so it never affects vis. It also blocks a bomb site's line of sight."),
    ("trigger", "Every face of a trigger_* brush entity."),
    ("hint", "Vis splitting: hint on the one face that should split, skip on the brush's other faces. Radiant draws hint brushes see-through yellow; View > Filter > Hints (Ctrl+H) hides them."),
    ("skip", "The other faces of a hint brush."),
    ("origin", "One small brush inside a func_rotating, func_pendulum or func_train: its centre is the pivot."),
    ("areaportal", "Every face of a thin world brush in a doorway, with a func_door over it; the q3map2 warning 'areaportal brush with > 1 areaportal faces' is expected."),
    ("nodrop", "Items dropped inside vanish; a dropped S&D bomb goes back to a site."),
    ("ladderclip", "An invisible ladder: on the ONE face the player climbs; give the brush's other faces common/clip."),
]


def guide_html(m, classes):
    common = shaders("assets/baseq3/scripts/peace_common.shader")
    dev = shaders("assets/baseq3/scripts/peace_dev.shader")
    for name, _ in TOOLS:
        if "textures/common/" + name not in common:
            raise Stale("peace_common.shader has no textures/common/%s" % name)
    if "ladder" not in dev.get("textures/peace_dev/ladder", []):
        raise Stale("textures/peace_dev/ladder lost surfaceparm ladder")
    e = html.escape
    rows = []

    def row(*cells):
        rows.append("<tr>" + "".join("<td>%s</td>" % c for c in cells) + "</tr>")

    p = []
    p.append("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
             "<title>Peace mapping guide</title>\n"
             "<!-- GENERATED by mapping/radiant/make_entities.py from Peace's code. Do not edit. -->\n"
             "<style>body{font-family:sans-serif;max-width:52em;margin:1em auto;padding:0 1em;line-height:1.4}"
             "table{border-collapse:collapse}td,th{padding:3px 8px;border-bottom:1px solid #ccc;text-align:left;vertical-align:top}"
             "code{background:#eee;padding:0 3px}.ref{color:#666;font-size:90%}</style>\n</head>\n<body>\n")
    p.append("<h1>Peace mapping guide</h1>\n<p>Peace maps are Quake 3 maps (IBSP 46, q3map2 <code>-game quake3</code>) "
             "with Peace's own entities and rules. Every number here is read from Peace's code when this page is "
             "generated; the grey references say where. Units are Quake units.</p>\n")

    p.append("<h2>Setup</h2>\n<ul>\n"
             "<li>Radiant's engine path is the Peace-only <b>stage</b> (<code>mapping/.stage/</code>), a copy of "
             "<code>assets/baseq3</code>. Never point it at a folder with a retail <code>pak0.pk3</code>: "
             "everything there would show up in the texture and model browsers.</li>\n"
             "<li><b>Save maps in <code>mapping/src</code></b> (or anywhere outside <code>mapping/.stage</code>). "
             "The stage's <code>baseq3/maps</code>, where File, Save starts, is a link to <code>mapping/src</code>. "
             "Do not edit the generated <code>peace_sd_starter.map</code> in place: Save as a new name first, "
             "then add <code>mapping/scripts/&lt;name&gt;.arena</code>.</li>\n"
             "<li>Use only Peace textures, models and sounds. The tool textures are in <code>common/</code>, "
             "the placeholder materials in <code>peace_dev/</code>.</li>\n"
             "<li>Leave <i>Run Engine After Compile</i> (Edit, Preferences, Build) off: the stage holds no game. "
             "Use the Build menu's Peace test entries instead.</li>\n</ul>\n")

    p.append("<h2>The player</h2>\n<table>\n<tr><th>What</th><th>Size</th><th>Code</th></tr>\n")
    rows.clear()
    row("Width", "%g (box %g to %g)" % (m["width"], -m["half"], m["half"]), '<span class="ref">%s</span>' % R(BG, r"#define PLAYER_WIDTH"))
    row("Standing height / eye", "%g / %g above the feet" % (m["stand"], m["eye_stand"]), '<span class="ref">%s</span>' % R(BG, r"#define\s+DEFAULT_HEIGHT", end=r"#define\s+DEFAULT_VIEWHEIGHT"))
    row("Crouched height / eye", "%g / %g" % (m["crouch"], m["eye_crouch"]), '<span class="ref">%s</span>' % R(BG, r"#define CROUCH_HEIGHT", end=r"#define CROUCH_VIEWHEIGHT"))
    row("Prone height / eye", "%g / %g" % (m["prone"], m["eye_prone"]), '<span class="ref">%s</span>' % R(BG, r"#define PRONE_HEIGHT", end=r"#define\s+PRONE_VIEWHEIGHT"))
    row("Origin", "%g above the feet: an entity origin is the feet plus %g" % (m["feet"], m["feet"]), '<span class="ref">%s</span>' % R(BG, r"#define\s+MINS_Z"))
    row("Step up", "%g (prone %g): make stair risers 16" % (m["step"], m["step_prone"]), '<span class="ref">%s</span>' % R(BGL, r"#define\s+STEPSIZE\s"))
    row("Walkable slope", "normal z at least %g (about 45 degrees)" % m["walk_normal"], '<span class="ref">%s</span>' % R(BGL, r"#define\s+MIN_WALK_NORMAL"))
    row("Jump", "%g high; there is no mantle" % m["jump"], '<span class="ref">%s</span>' % R(BG, r"#define BG_JUMP_HEIGHT"))
    row("Run speed", "%g units per second" % m["speed"], '<span class="ref">%s</span>' % R(BG, r"#define BG_PLAYER_SPEED"))
    row("Sprint", "x%g the run for %g s at most, used while sprinting and refilled 1:1 while not; starting "
        "needs more than %g s left" % (m["sprint_scale"], m["sprint_time"] / 1000.0, m["sprint_min"] / 1000.0),
        '<span class="ref">%s, %s</span>' % (R(BG, r"#define BG_SPRINT_TIME"), R(PMOVE, r"^static void PM_CheckSprint")))
    p.append("\n".join(rows) + "\n</table>\n")

    p.append("<h2>Search and Destroy</h2>\n<ul>\n")
    p.append("<li><b>Sites.</b> One or two <code>peace_bombsite</code> entities, <code>site</code> 0 (A) and 1 (B), "
             "each used once. S&amp;D (<code>g_gametype %d</code>) will not start on a map without one. "
             '<span class="ref">%s</span></li>\n' % (m["gt_snd"], R(SND, r"^void SP_peace_bombsite", end=r"^}")))
    p.append("<li><b>Site placement.</b> Origin a little above the floor: the bomb case drops at most %s units onto it. "
             "Planting needs the carrier within <code>radius</code> (default %s, %s to %s) of the origin, measured from "
             "the player origin, and a clear line from the eye (%g above the feet) to it through solid brushes: "
             "do not bury the origin in a wall, crate or weapon clip. "
             '<span class="ref">%s, %s</span></li>\n'
             % (m["bomb_drop"], m["radius"], m["rmin"], m["rmax"], m["eye_stand"],
                R(SND, r"^static void SND_ShowBomb"), R(SND, r"^static qboolean SND_Near")))
    p.append("<li><b>Starts.</b> Attackers always start at <code>team_CTF_redplayer</code>, defenders at "
             "<code>team_CTF_blueplayer</code>, also after the sides swap. Give each side at least 4, and at least "
             "as many as players; at most %d are used. Put the sites on the defenders' (blue) half. "
             '<span class="ref">%s, %s</span></li>\n'
             % (m["team_spots"], R(SND, r"^team_t G_SNDSpawnTeam"), R(TEAM, r"#define\s+MAX_TEAM_SPAWN_POINTS")))
    p.append("<li><b>Other spawns.</b> Add a few <code>info_player_deathmatch</code> so the map loads in FFA and "
             "TDM (without any, those modes stop with <i>Couldn't find a spawn point</i>), and one "
             "<code>info_player_intermission</code>, where spectators start. "
             '<span class="ref">%s</span></li>\n' % R(CLI, r"Couldn't find a spawn point"))
    p.append("<li><b>Spawn boxes.</b> Every spawn box is the standing player, %g x %g x %g; set it on the floor. "
             "The player appears %s above the origin and is put down onto the floor within %s. "
             '<span class="ref">%s</span></li>\n'
             % (m["width"], m["width"], m["stand"], m["lift"], m["putdown"], R(CLI, r"down\[2\]\s*-=")))
    p.append("<li><b>Rounds.</b> A new round clears missiles, dropped items and corpses but not movers or "
             "anything a map changes: keep doors, plats and other movers out of S&amp;D maps. "
             '<span class="ref">%s</span></li>\n' % R(SNDDOC, r"Arbitrary map-specific movers"))
    p.append("<li><b>Arena file.</b> Ship <code>scripts/&lt;map&gt;.arena</code> whose <code>type</code> list "
             "contains <code>snd</code> (and <code>team ffa</code> if the map has those spawns), and a "
             "<code>levelshots/&lt;map&gt;</code> image. The menu only lists maps whose arena names the mode.</li>\n")
    p.append("<li><b>Per mode.</b> An entity's <code>gametype</code> key keeps it only in the listed modes "
             "(names: %s); <code>notteam 1</code> removes it in TDM and S&amp;D, <code>notfree 1</code> in FFA. "
             '<span class="ref">%s</span></li>\n</ul>\n'
             % (", ".join("<code>%s</code>" % n for n in m["sd_names"]), R(SPAWN, r"gametypeNames\[\]")))

    p.append("<h2>Ladders</h2>\n<p>A ladder is a face with <code>surfaceparm ladder</code> that is within "
             "about 5.7 degrees of vertical (normal z under %s). The player attaches within %g units of it and "
             "climbs at %g. Mark only the face that is climbed: "
             "<code>peace_dev/ladder</code> for a visible ladder, or <code>common/ladderclip</code> on the "
             "climbed face of an invisible clip brush (its other faces <code>common/clip</code>) in front of a "
             "ladder model. Never put a ladder surface on the top face. "
             '<span class="ref">%s, %s</span></p>\n'
             % (m["ladder_nz"], m["ladder_reach"], m["ladder_speed"], R(PMOVE, r"^static qboolean PM_LadderTrace"),
                R(BG, r"#define BG_LADDER_REACH")))

    p.append("<h2>Tool textures (common/)</h2>\n<table>\n<tr><th>Texture</th><th>Use</th><th>surfaceparms</th></tr>\n")
    rows.clear()
    for name, use in TOOLS:
        row("<code>common/%s</code>" % name, e(use), '<span class="ref">%s</span>' % e(" ".join(common["textures/common/" + name])))
    p.append("\n".join(rows) + "\n</table>\n<p>The dev materials (<code>peace_dev/</code>: floor, wall, ceiling, "
             "crate, trim, ladder, sky, site_a, site_b, brick, concrete, metal, clay) are placeholders. <code>peace_dev/sky</code> seals the map "
             "like a wall and lights it with a sun, so outdoor maps need no light entities.</p>\n")

    p.append("<h2>S&amp;D timings</h2>\n<p>The checker lays a grid of %d units over the floor (one spot per "
             "floor height in each cell, found every %d units, so a gap of %d is the narrowest it sees) and "
             "joins neighbouring spots where Peace's real player movement gets from one to the other: running "
             "at %g, forward held and facing the next spot, up stairs, slopes and ladders, down drops (one way) "
             "and onto ledges with one jump; and, where a spot's floor ends in a drop, a pit or a wall, spots up "
             "to %g units off that way, by running off the edge or jumping on its last step, at run speed and "
             "only where a standing start there makes it too. A move timed in the air ends where it crosses "
             "its target, so a drop is not charged twice. The times along it are each side's earliest arrival. Each route "
             "is then run again in one go from a standing start, running and sprinting the way a player "
             "does (pressed again as soon as the meter allows). "
             '<span class="ref">%s</span></p>\n<ul>\n'
             "<li><b>Table.</b> <code>attackers -&gt; A run 18.4 s sprint 14.9 s (fastest start entity 31, "
             "slowest entity 22: ...)</code>: the fastest start's route, running and sprinting, then the slowest "
             "start's. <code>A: defenders lead by 12.2 s</code> is the difference of the two sides' running times; "
             "<i>meets</i> names the first spot on the attackers' route the defenders reach no later. The "
             "rotation is from one site's plant spot into the other's plant zone, the same for both sides. "
             "A time marked <code>~ *</code> is the graph's, where the run did not get there (the line after the "
             "table says where it stopped).</li>\n"
             "<li><b>Picture.</b> <code>&lt;map&gt;_timings.png</code> beside the BSP, north up: red floor the "
             "attackers reach first, blue the defenders, the deeper the bigger the lead; yellow where both "
             "arrive together; grey floor nobody reaches (wall and crate tops); dark no floor. Lines are the "
             "fastest routes to the sites, x the first contact.</li>\n"
             "<li><b>Markers.</b> An <code>info_null</code> with <code>targetname</code> "
             "<code>timing_&lt;label&gt;</code> on or just above the floor adds a row for that place; two "
             "markers with one name are a warning.</li>\n"
             "<li><b>Limits.</b> Times are for a class speed of 1.0; the rifle and shotgun classes (0.95) take "
             "about 5%% longer on the ground. Crouch-only and prone-only gaps, water, moving brushes and other "
             "players are not part of it. Every jump is tried at run speed and %d ms commands: a sprint jump goes "
             "farther, a shorter command jumps higher and air-strafing carries a jump farther again, so the graph "
             "has none of them. The S&amp;D audit (below) tries them all and reports the perches and shortcuts they "
             "reach; block what should not be reached with <code>common/clip</code>. One-way floor of fewer than "
             "%d spots is not reported.</li>\n</ul>\n"
             % (m["nav_grid"], m["nav_sub"], 2 * m["half"] + m["nav_sub"], m["speed"], m["nav_gap"],
                R(NAV, r"^static void NavSim\("), m["mc_msec"], m["nav_trap"]))

    p.append("<h2>S&amp;D audit</h2>\n<p>What the map shows and lets a player do that a review would find "
             "by hand, from the same graph and the real movement. A line is clear when a bullet passes "
             "(<code>MASK_SHOT</code>: <code>common/clip</code> lets it through), traced from the eye that looks; "
             "a spot sees another when its standing (%g), crouched (%g) or prone (%g) eye sees a point of the "
             "other's body: the box a bullet hits, %g tall standing (%g crouched, for planters), at its top, eye, "
             "chest, waist and knee and at its edges as seen (its corners, seen along a diagonal) at the top, the "
             "chest and the knee. <span class=\"ref\">%s</span></p>\n<ul>\n"
             "<li><b>First contact</b>: the earliest moment a spot the attackers can have reached sees one the "
             "defenders can have, running and sprinting (the meter: full at the start, a sprint pressed again as "
             "soon as it allows), with both spots.</li>\n"
             "<li><b>Start areas</b>: an <b>error</b> where a player at an attackers' start and one at a defenders' "
             "start see each other (rounds after the first start live); a warning where floor either side reaches "
             "within %.1f s of its starts sees the other's (within %.1f s, counted).</li>\n"
             "<li><b>Sites</b>: a warning where the two plant zones see each other, or where floor %g or more from "
             "a site sees %g%% or more of its crouched plant spots (one every %d units in its radius); and how many "
             "of them each start area, each timing marker and the other site see.</li>\n"
             "<li><b>Cross-front lines</b>: lines %g or longer between floor the attackers reach first and floor "
             "the defenders do, every %d units, the longest with the markers near their ends.</li>\n"
             "<li><b>Perches, shortcuts, escapes</b>: from the reached floor at every edge and in front of every "
             "rise, real jumps at 3 to 33 ms commands (a 3 ms command jumps highest), running and sprinting, "
             "pressed up to %d commands before the edge, and running off; in the air held straight, steered at the "
             "target or air-strafed (the view %g degrees off the way it flies, which gains speed); and standing. A "
             "landing on floor no side reaches is a perch (warning; an <code>info_null</code> "
             "<code>perch_&lt;label&gt;</code> standing on it marks it intended), on reached floor %.1f s or more "
             "sooner than the "
             "graph's way there a shortcut (warning), and out of the play space or on top of the sky an escape "
             "(<b>error</b>). Perches are found only from where the search jumps (the reached floor): one reached "
             "only from another perch is not.</li>\n"
             "<li><b>Head-glitch watches</b>: a warning for a spot from which a player, standing or crouched, sees "
             "the other side below the eye on their way to a site (each start's best way to each plant zone, and "
             "both rotations) while they see only his head (his top or eye, and something of it): %g%% or more "
             "(and %d) of the spots of %.1f s of one route, %g to under %g away, his side there sooner by a stop from "
             "a run, the slowest raise out of a sprint and the M300's aim-in (%d ms), running and sprinting, and out "
             "of their way (they get to his spot %.1f s or more after the end of that route). One finding for each "
             "area of such spots on one floor and each destination; an <code>info_null</code> "
             "<code>watch_&lt;label&gt;</code> on the area's floor marks it intended. Screen the line (a wall, or "
             "<code>common/weapclip</code>; <code>common/clip</code> lets bullets through) or lower the cover to show "
             "his chest.</li>\n"
             "<li><b>Power positions</b> (listed): for each side and each of the other side's destinations, the "
             "spot that watches the most of its route while showing them the least of himself, from his top to his "
             "knee, standing or crouched.</li>\n"
             "<li><b>Picture</b>: <code>&lt;map&gt;_audit.png</code> beside the BSP, north up, the lines, watches, "
             "power positions and landings drawn over the floor.</li>\n</ul>\n"
             % (m["eye_stand"], m["eye_crouch"], m["eye_prone"], m["stand"], m["crouch"],
                R(AUDIT, r"^static void NavAudit\("), m["aud_start"] / 1000.0, m["aud_info"] / 1000.0, m["aud_far"],
                m["aud_share"] * 100, m["aud_plant"], m["aud_long"], m["aud_coarse"], m["aud_early"], m["aud_strafe"],
                m["aud_short"] / 1000.0, m["aud_stretch_share"] * 100, m["aud_stretch_min"], m["aud_stretch"] / 1000.0,
                m["speed"], m["aud_long"], m["aud_aim"], m["aud_short"] / 1000.0))

    p.append("<h2>Checks</h2>\n<p>The Build menu runs <code>mapping/tools/peacemap.py</code>:</p>\n<ul>\n"
             "<li><b>Compile</b>: BSP only (fast, finds leaks), quick, or final.</li>\n"
             "<li><b>Check</b>: every texture, model and sound must be a Peace file (a retail name is an error), "
             "the entity rules on this page, and the compiled BSP, which must not leak, run through Peace's own "
             "collision and movement code: spawns clear and on the floor, items that do not fall into brushes, bomb sites reachable and "
             "in sight, and ladders that attach and climb. To have a ladder tested, put an "
             "<code>info_null</code> with a <code>targetname</code> starting <code>check_ladder</code> just above "
             "the floor in front of it, <code>angle</code> facing it. It also walks the map with the real "
             "movement (S&amp;D timings, above): an error for a site the attackers' or the defenders' starts cannot get to, a start "
             "that cannot get to a site its side can, and an FFA or TDM spawn cut off from the others (a one-way "
             "drop counts only with a way back); a warning for floor players can get into but not out of.</li>\n"
             "<li><b>S&amp;D timings</b>: how long each side takes to each site, the other side's starts and every "
             "timing marker, running and sprinting, with a picture (above).</li>\n"
             "<li><b>S&amp;D audit</b>: sight lines, perches, shortcuts and escapes, with a picture (above).</li>\n"
             "<li><b>Test</b>: copies the map into the game's home folder and starts Peace on it in S&amp;D, FFA or "
             "TDM, and reports when the game quits; the dedicated-server check loads it in S&amp;D with two "
             "training dummies and reads the log for problems.</li>\n"
             "<li><b>Quick compile, check, test</b>: the three in one, stopping at the first failure.</li>\n</ul>\n"
             "<p>The plain <i>check</i> covers the game types the map's <code>.arena</code> lists. A check of a map "
             "saved since its last compile checks a geometry-only compile of the map as it is now. Findings "
             "appear in Radiant's console; a failure ends on a red line and stops the rest of the entry. A "
             "finding about an entity is also listed in the compile feedback window: click it to select the "
             "entity. Errors name the entity by its number in Radiant (worldspawn is 0); Misc, Find brush "
             "(called Find Entity/Brush in builds after 20260114) also selects it.</p>\n")
    p.append("<p class=\"ref\">Entity details: select an entity and read the entity inspector; every class "
             "lists its keys and the code they come from.</p>\n</body>\n</html>\n")
    return "".join(p)


# ---------------------------------------------------------------------------

def generate():
    m = metrics()
    classes, hidden = build(m)
    errors, spawned = check_decisions(classes, hidden)
    errors += check_keys(classes, spawned)
    for k in build_generic(m):
        if k.key not in generic_keys():
            errors.append("generic key %s is no longer read for every entity" % k.key)
    if errors:
        raise Stale("\n  ".join(["the entity definitions no longer match the code:"] + errors))
    mp_only = sorted(({n for n, _, _ in spawn_table(True)} | {it["classname"] for it in item_table(True)})
                     - set(spawned))
    ent = ent_xml(classes, hidden, m, mp_only)
    doc = guide_html(m, classes)
    for name, text in (("entities.ent", ent), ("peace_mapping.html", doc)):
        if not all(ord(ch) < 128 for ch in text):
            raise Stale("%s would contain non-ASCII text" % name)
    # NetRadiant-custom parses the .ent with libxml2, which refuses what
    # expat refuses too (a -- inside a comment, a stray &): parse it here.
    try:
        import xml.dom.minidom
        xml.dom.minidom.parseString(ent.encode("utf-8"))
    except Exception as err:  # expat's ExpatError, or anything else
        raise Stale("entities.ent would not be well-formed XML: %s" % err)
    return dict(ent=ent, doc=doc, classes=classes, hidden=hidden, missionpack_only=mp_only)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true", help="exit 1 if a generated file is missing or stale")
    ap.add_argument("--json", action="store_true", help="print the classname decisions as JSON")
    ap.add_argument("--refs", action="store_true", help="print every code reference and the line it names")
    ap.add_argument("--out", type=Path, default=GAMEPACK, help="the peace.game folder to write (default: %(default)s)")
    args = ap.parse_args(argv)
    try:
        g = generate()
    except Stale as err:
        print("make_entities: ERROR %s" % err, file=sys.stderr)
        return 1
    if args.refs:
        for ref, text in sorted(set(REFS)):
            print("%-32s %s" % (ref, text))
        return 0
    if args.json:
        print(json.dumps({
            "documented": {c.name: c.status for c in sorted(g["classes"], key=lambda c: c.name)},
            "hidden": dict(sorted(g["hidden"].items())),
            "missionpack_only": g["missionpack_only"],
        }, indent=1))
        return 0
    targets = ((args.out / ENT_REL, g["ent"]), (args.out / DOC_REL, g["doc"]))
    if args.check:
        bad = 0
        for path, text in targets:
            have = path.read_bytes().decode("utf-8", "replace").replace("\r\n", "\n") if path.is_file() else None
            if have != text:
                print("make_entities: STALE %s - run python3 mapping/radiant/make_entities.py" % path, file=sys.stderr)
                bad += 1
        if not bad:
            print("make_entities: OK: %d classes documented, %d hidden; files up to date"
                  % (len(g["classes"]), len(g["hidden"])))
        return 1 if bad else 0
    for path, text in targets:
        path.parent.mkdir(parents=True, exist_ok=True)
        old = path.read_bytes() if path.is_file() else None
        new = text.encode("utf-8")
        if old != new:
            path.write_bytes(new)
            print("wrote %s" % path)
    print("%d classes documented, %d hidden" % (len(g["classes"]), len(g["hidden"])))
    return 0


if __name__ == "__main__":
    sys.exit(main())
