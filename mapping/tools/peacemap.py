#!/usr/bin/env python3
r"""Peace's map tool: make a map, play it, put it in the game.

On Windows double-click mapping\peace.cmd, or run it with a command:
mapping\peace.cmd new my_map. Elsewhere: mapping/peace new my_map.

  setup                          see what is ready; it gets the editor and the
                                 map checker when they are missing
  new NAME [--modes sd,tdm,ffa] [--size small|medium|large]
                                 a new map in mapping/maps: a closed, lit room
                                 with both teams' spawns, bomb sites A and B,
                                 a spectator view, a menu entry and a picture
  edit [MAP]                     open it in Radiant (an example opens as your copy)
  build MAP [--final]            build it (--final: full lighting)
  play MAP [--mode sd|tdm|ffa] [--choose-mode]
                                 build, check and start the game in it; Search
                                 and Destroy alone has practice settings and a
                                 training dummy to defend
  check MAP [--mode sd|tdm|ffa]  look for problems
  add-to-game MAP                put the finished map in the game's menu
  remove-from-game MAP           take it out again, exactly as before
  balance MAP                    optional balance review: run times, sight lines
  window                         the tool's window

MAP is a map's name (your maps in mapping/maps first, then the examples in
mapping/src), or the path of a .map or .bsp file. sd is Search and Destroy,
tdm Team Deathmatch and ffa Free For All.

Every problem says what is wrong, where, and how to fix it; in Radiant's
Build menu, clicking one selects the thing it is about. Exit status: 0
fine, 1 problems found, 2 the tool could not do it.
"""

# For developers. The older command names still work and are not listed in
# --help: config [--nrc DIR] [--game DIR] [--homepath DIR] (writes or prints
# mapping/peacemap.local.json), editor [--dir DIR] [--build] [--force], stage
# (refreshes mapping/.stage, the Peace-only data Radiant and q3map2 see),
# radiant [MAP], compile MAP [--bsp-only|--quick|--final] [--threads N], lint
# MAP|BSP, rules MAP|BSP [--gametype GT], physics BSP [--gametype GT],
# timings and audit MAP|BSP [--gametype sd|ffa|tdm] [--image FILE.png]
# [--json FILE.json] [--grid N], test MAP|BSP [--gametype sd|ffa|tdm]
# [--dedicated] [--seconds N], playtest MAP [--gametype ...] [--dedicated],
# install MAP|BSP [--into DIR] and ci (compile and check every
# mapping/src/*.map). GT is sd, ffa, tdm, all, or arena (the default): the
# game types the map's .arena lists in its "type" (snd -> sd, ffa -> ffa,
# team -> tdm), S&D when there is no .arena.
#
# Findings read
#   ERROR entity 12 peace_bombsite (256 256 40): [sd] what is wrong - how to fix it
# where the entity number is Radiant's (the order in the .map, worldspawn 0)
# and [..] names the game types the line is about. Every command takes
# --connect ADDR, which Radiant's Build menu passes as [MonitorAddress]: the
# lines then go to Radiant's console, a failure stops the rest of the build,
# and a finding about an entity or brush selects it when it is clicked in
# Radiant's compile feedback list (an audit finding at a place marks it).
#
# The mapper's maps live in mapping/maps, the generated examples in
# mapping/src. The stage's baseq3/maps is a link to mapping/maps (a plain
# folder where no link can be made), so Radiant's File, Save puts a new map
# there.
#
# Settings (mapping/peacemap.local.json, gitignored; the environment wins):
#   nrc       PEACE_NRC       the NetRadiant-custom folder (the one holding radiant,
#                             or an extracted AppImage holding usr/bin/radiant)
#   game      PEACE_GAME      the folder holding ioquake3/ioq3ded and baseq3/
#   homepath  PEACE_HOMEPATH  the engine's home folder (maps for test go in <homepath>/baseq3)
#             Q3MAP2          an explicit q3map2 to use instead of the one in nrc
#
# Standard library only, Python 3.9 or later; Windows and Linux. Paths may
# hold spaces.

import argparse
import hashlib
import json
import math
import os
import platform
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import textwrap
import threading
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from pathlib import Path
from xml.sax.saxutils import escape as xml_escape

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))
sys.dont_write_bytecode = True          # no __pycache__ beside the tools
try:
    import peacemap_messages as messages    # noqa: E402  every message the mapper sees
    from peacemap_messages import Problem, Where   # noqa: E402
except Exception:
    if __name__ != "__main__":
        raise
    # a damaged copy of the tool: said plainly, never as a stack trace
    sys.stderr.write("The map tool is incomplete: %s is missing or damaged. Get the repository's copy back "
                     "(git checkout -- mapping/tools), then try again.\n" % (TOOLS / "peacemap_messages.py"))
    sys.exit(2)

MAPPING = TOOLS.parent
REPO = MAPPING.parent
ASSETS = REPO / "assets" / "baseq3"
STAGE = MAPPING / ".stage"
CONFIG_FILE = MAPPING / "peacemap.local.json"
GAMEPACK = MAPPING / "radiant" / "gamepack"
NRC_HOME = MAPPING / ".nrc"
MAPCHECK_DIR = MAPPING / "check"
MAPCHECK_OUT = REPO / "out" / "build" / "mapcheck"

WINDOWS = os.name == "nt"
MACOS = sys.platform == "darwin"
EXE = ".exe" if WINDOWS else ""

GAMEFILE = "peace.game"
BASEGAME = "baseq3"            # cmake/identity.cmake BASEGAME

# NetRadiant-custom's release the gamepack was tested against, pinned by hash.
NRC_TAG = "20260114"
NRC_GIT = "https://github.com/Garux/netradiant-custom.git"
NRC_RELEASE = "https://github.com/Garux/netradiant-custom/releases/download/%s/" % NRC_TAG
NRC_DOWNLOADS = {
    "linux": ("netradiant-custom-%s-linux-x86_64.7z" % NRC_TAG, 40181006,
              "f48f6f1d0db2b910ef9cb5dc5d8a722852510f3c5c278dc17615c0466b8a7a3d"),
    "windows": ("netradiant-custom-%s-windows-x86_64.zip" % NRC_TAG, 43618125,
                "25c2e14e2b0bd7a9897b2f943c8821458873c8713973f9c3d68d49f26fe79e35"),
}
# Debian/Ubuntu packages for building NRC (its .github/workflows/build.yml,
# plus the compilers: Ubuntu 24.04's gcc 13 cannot build q3map2).
NRC_APT = ("git make pkg-config unzip wget gcc-14 g++-14 qtbase5-dev libqt5svg5-dev libglib2.0-dev "
           "libxml2-dev libpng-dev libjpeg-dev libassimp-dev mesa-common-dev")
NRC_PKGCONFIG = ["Qt5Core", "Qt5Gui", "Qt5Widgets", "Qt5Svg", "glib-2.0", "libxml-2.0",
                 "libpng", "libjpeg", "assimp"]

# bg_public.h gametype_t: GT_FFA 0, GT_TEAM 3 (Team Deathmatch), GT_CTF 4, GT_SND 8
GT_FFA, GT_TEAM, GT_CTF, GT_SND = 0, 3, 4, 8
GAMETYPES = {"sd": GT_SND, "ffa": GT_FFA, "tdm": GT_TEAM}
# The "gametype" key's names, indexed by g_gametype (g_spawn.c:402)
GT_KEY_NAMES = ["ffa", "tournament", "single", "team", "ctf", "oneflag", "obelisk", "harvester", "snd"]

IMAGE_EXTS = (".tga", ".jpg", ".jpeg", ".png")       # what both renderers and q3map2 load
SOUND_EXTS = (".wav", ".ogg", ".opus")                 # S_CodecLoad tries each codec's extension
LEVELSHOT_EXTS = (".tga", ".jpg")


class EnvError(Exception):
    """A usage or environment problem: exit status 2."""


# ---------------------------------------------------------------------------
# Output, and the link to Radiant's build monitor
# ---------------------------------------------------------------------------

# l_net's MAX_NETMESSAGE is 1024 and Radiant refuses a bigger message
# (libs/l_net/l_net.c Net_Receive); q3map2 sends at most MAX_NETMESSAGE - 10
# (tools/quake3/common/inout.cpp xml_SendNode).
MAX_FRAME = 1014


class RadiantLink:
    """One connection to Radiant's build monitor ([MonitorAddress]).

    Radiant starts a monitored Build-menu line, waits up to 5 seconds for ONE
    connection and counts the line as finished when that connection closes
    (radiant/watchbsp.cpp DoEBeginStep, RoutineProcessing). Messages are
    q3map2's: frames of an int32 little-endian length and the payload
    (l_net.c Net_Send), the payload an XML stream opened by q3map2's header
    (inout.cpp Broadcast_Setup). A <message level="3"> makes Radiant stop the
    rest of the build; a <select> with "entity brush" selects that primitive
    when it is clicked (radiant/feedback.cpp CSelectMsg, map.cpp SelectBrush);
    a <pointmsg> with a <point> "x y z" (q3map2's xml_Point) marks that point
    in the 2D views when it is clicked (feedback.cpp CPointMsg::Draw2D)."""

    HEADER = b'<?xml version="1.0"?><q3map_feedback version="1">'

    def __init__(self, address):
        host, _, port = address.rpartition(":")
        try:
            self.sock = socket.create_connection((host or "127.0.0.1", int(port)), timeout=5)
        except (OSError, ValueError) as e:
            raise EnvError("could not send what it found to Radiant's build window (%s, at %s) - run it again "
                           "from Radiant's Build menu, or without --connect" % (e, address))
        self.sock.settimeout(None)
        self.lock = threading.Lock()
        self.raw(self.HEADER)

    def frame(self, payload):
        # one sendall a frame: Radiant reads a frame's body in one go and takes
        # a short read for a closed connection (watchbsp.cpp RoutineProcessing)
        with self.lock:
            self.sock.sendall(struct.pack("<i", len(payload)) + payload)

    def raw(self, data):
        for i in range(0, len(data), MAX_FRAME):
            self.frame(data[i:i + MAX_FRAME])

    def message(self, level, text):
        self.raw(('<message level="%d">%s\n</message>' % (level, xml_escape(text))).encode("utf-8"))

    def select(self, text, entity, brush):
        self.raw(('<select>%s<brush>%d %d</brush></select>' % (xml_escape(text), entity, brush))
                 .encode("utf-8"))

    def point(self, level, text, p):
        self.raw(('<pointmsg level="%d">%s<point>%s</point></pointmsg>' % (
            level, xml_escape(text), " ".join("%g" % v for v in p))).encode("utf-8"))

    def polyline(self, level, text, points):
        """A line Radiant draws in its views at once, as q3map2 sends a leak's
        (leakfile.cpp Leak_feedback: a <polyline> inside a <message>; Radiant's
        CPointfile takes it, points.cpp saxEndElement draws it and lists it as
        "Map leaked"). The message's level is not 3, so Radiant goes on
        reading: what follows explains the leak."""
        body = "".join("<point>%s</point>" % " ".join("%f" % v for v in p) for p in points)
        self.raw(('<message level="%d">%s\n<polyline>%s</polyline></message>' % (
            level, xml_escape(text), body)).encode("utf-8"))

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


class Output:
    """Prints every line and, with --connect, sends it to Radiant.

    Radiant stops reading the build monitor at the end of the first message
    of level 3 and stops the rest of the build there (watchbsp.cpp
    MessageOutputStream::write sets stop_depth, saxEndElement then
    EndMonitoringLoop). So a level-3 line is held back: when another line
    follows it goes as level 2 (a warning's colour), and only the last line
    of the run goes as level 3 (red), which ends the build after everything
    was shown. A finding with a <select> is sent as the select alone:
    Radiant prints its text itself (feedback.cpp CSelectMsg) and lists it in
    the compile feedback window, where a click selects the primitive. One
    with a point (a finding about the map as a whole, at a place) is sent as
    a <pointmsg> alone, listed there too: a click marks the point."""
    link = None
    held = None
    # The console shows this many paragraphs of one problem (one catalogue
    # id) in a run; the rest are counted and named in one short paragraph
    # (fold_flush), so a room where every attackers' spawn sees every
    # defenders' spawn is not a page of the same words. Radiant's list and
    # the problems file still get every one. None: show them all (--verbose).
    fold_after = 3

    def __init__(self):
        self.said = {"problem": 0, "note": 0}
        self.shown = {}                 # id -> paragraphs printed in this run
        self.folded = {}                # id -> [severity, title, places not printed]

    def fold_reset(self):
        self.fold_flush()
        self.shown = {}

    def fold_flush(self):
        """Says, in one paragraph for each problem, how many more were found
        than were printed and where they are."""
        folded, self.folded = self.folded, {}
        for severity, title, places in folded.values():
            unique = list(dict.fromkeys(places))
            shown = [p.replace(" ", "\0") for p in unique[:12]]       # a place is never split over two lines
            more = " and %d more places" % (len(unique) - len(shown)) if len(unique) > len(shown) else ""
            text = ("...and %d more %s \"%s\", at %s%s. Radiant's build list and the tool's window show each one "
                    "in full." % (len(places), "problems like" if severity == "problem" else "notes like", title,
                                  ", ".join(shown), more))
            print("\n".join(textwrap.wrap(text, width=100, subsequent_indent="    ", break_long_words=False,
                                          break_on_hyphens=False)).replace("\0", " ") + "\n", flush=True)

    def counted(self, since=None):
        """(problems, notes) said so far, or since an earlier counted()."""
        now = (self.said["problem"], self.said["note"])
        if since is None:
            return now
        return now[0] - since[0], now[1] - since[1]

    def line(self, text, level=1, select=None, point=None):
        if self.folded:
            self.fold_flush()
        print(text, flush=True)
        if not self.link:
            return
        self._flush(2)
        if select is not None:
            self.link.select(text, select[0], select[1])
        elif point is not None:
            self.link.point(level, text, point)
        elif level >= 3:
            self.held = text
        else:
            self.link.message(level, text)

    def problem(self, p, line=None):
        """A problem (peacemap_messages.Problem) as one short paragraph in the
        console; in Radiant one entry in the compile feedback list (a click
        selects the entity or brush it is about, or marks its point), its
        explanation and fix as the lines after it, and a leak's line drawn in
        the views at once (line, or the problem's own). Recorded for the
        map's problems file."""
        defaults = REPORT.defaults()
        REPORT.add(p)
        self.said[p.severity] = self.said.get(p.severity, 0) + 1
        if line is None:
            line = getattr(p, "line", None)
        printed = self.shown.get(p.id, 0)
        if self.fold_after is None or printed < self.fold_after:
            self.shown[p.id] = printed + 1
            print(p.paragraph(defaults) + "\n", flush=True)
        else:
            self.folded.setdefault(p.id, [p.severity, p.texts(defaults)[0], []])[2].append(p.where.short())
        if not self.link:
            return
        self._flush(2)
        head, details = p.radiant_lines(defaults)
        level = 2 if p.severity == "problem" else 1
        select = p.where.select()
        if line:
            self.link.polyline(level, head, line)
            if select is not None:
                self.link.select(head, select[0], select[1])
        elif select is not None:
            self.link.select(head, select[0], select[1])
        elif p.where.point is not None:
            self.link.point(level, head, p.where.point)
        else:
            self.link.message(level, head)
        for text in details:
            self.link.message(level, text)

    def error(self, text):
        """An error that ends the run: stderr, and Radiant's last line."""
        if self.folded:
            self.fold_flush()
        print(text, file=sys.stderr, flush=True)
        if self.link:
            self._flush(2)
            self.held = text

    def _flush(self, level):
        if self.held is not None:
            text, self.held = self.held, None
            self.link.message(level, text)

    def close(self, status, command):
        """status: the command's exit status. A failing run always ends on a
        level-3 line, so the rest of a Build-menu entry does not run."""
        if not self.link:
            return
        try:
            if self.held is not None:
                self._flush(3 if status else 2)
            elif status == 1:
                self.link.message(3, "Stopped: there are problems to fix (listed above).")
            elif status:
                self.link.message(3, "Stopped: the tool could not do it (see above).")
        except OSError:
            pass
        self.link.close()
        self.link = None


OUT = Output()


def say(text, level=1, select=None, point=None):
    OUT.line(text, level, select, point)


def note(text):
    say(text[:1].upper() + text[1:])


def warn(text):
    say("Warning: " + text, 2)


def report(id, where=None, extra=None, line=None, **fields):
    """Says a problem from the catalogue (peacemap_messages.py) and records it
    for the map's problems file."""
    p = Problem(id, where, extra, **fields)
    OUT.problem(p, line)
    return p


REVIEW_COMMANDS = ("balance", "timings", "audit")      # their findings go to NAME.review.json


class Report:
    """The problems of one command about one map, written at the end to
    NAME.problems.json beside it (peacemap_messages.problems_path) for the
    tool's window: what was found, where, and how to fix it. The balance
    review's (optional, it stops nothing) go to NAME.review.json instead."""

    def __init__(self):
        self.map = None
        self.command = None
        self.items = []
        self.modes = []
        self.summary = ""

    def begin(self, mapfile, command):
        """Starts the report for mapfile (a .map or .bsp), dropping what was
        not finished; ci starts and finishes one for each example."""
        self.map = Path(mapfile).resolve() if mapfile else None
        self.command = command
        self.items = []
        self.modes = []
        self.summary = ""
        OUT.fold_reset()

    @property
    def kind(self):
        return "review" if self.command in REVIEW_COMMANDS else "problems"

    def defaults(self):
        """Fields every message may use: the map's name."""
        return {"name": self.map.stem if self.map else "NAME"}

    def add(self, p):
        if self.map is not None:
            self.items.append(p)

    def count(self, severity):
        return sum(1 for p in self.items if p.severity == severity)

    def finish(self, status, summary=None):
        """Writes the problems file; returns its path (None without a map)."""
        if self.map is None:
            return None
        OUT.fold_flush()
        problems = [p.to_json(self.defaults()) for p in self.items]
        if status not in (0, 1):
            result = "could not"
        elif status == 1 or any(p["severity"] == "problem" for p in problems):
            result = "problems"          # the optional review's are said, though it ends with 0
        elif problems:
            result = "notes"
        else:
            result = "fine"
        data = {"version": messages.PROBLEMS_VERSION, "kind": self.kind, "map": str(self.map),
                "name": self.map.stem, "command": self.command, "finished": time.strftime("%Y-%m-%d %H:%M:%S"),
                "result": result, "summary": summary or self.summary, "modes": self.modes, "problems": problems}
        path = messages.problems_path(self.map, ASSETS, SOURCE_MAPS, self.kind)
        try:
            path.parent.mkdir(parents=True, exist_ok=True)
            messages.write_problems(path, data)
        except OSError:
            path = None
        self.map = None
        self.items = []
        return path


REPORT = Report()


def conclude(text, level=1):
    """A command's last line about the map: said, and kept as the problems
    file's summary (what the tool's window shows first)."""
    REPORT.summary = text
    say(text, level)


# ---------------------------------------------------------------------------
# Findings
# ---------------------------------------------------------------------------

LEVELS = {"ERROR": 3, "WARN": 2, "OK": 1}


def fmt_num(v):
    if abs(v - round(v)) < 0.05:
        return "%d" % round(v)
    return ("%.1f" % v)


def fmt_point(p):
    return "(%s)" % " ".join(fmt_num(c) for c in p)


def severity_level(level):
    """The old level names as the catalogue's severities."""
    return {"ERROR": "problem", "WARN": "note"}.get(level, level)


def entity_where(ent, brushes=None, modes=None, point=True):
    """Where an entity of the map (or one of its brushes) is, for a problem."""
    if ent is None:
        return Where(modes=modes)
    site = None
    if ent.classname == "peace_bombsite":
        raw = ent.get("site")
        site = as_int(raw) if raw is not None else 0
    at = None
    if point and ent.num > 0 and not brushes:
        at = ent.where()
    return Where(entity=ent.num, classname=ent.classname, brushes=brushes, point=at, modes=modes,
                 label=messages.entity_name(ent.classname, site), radiant=bool(ent.radiant))


class Findings:
    """Problems of one check, merged over game modes: the same problem in
    several modes is said once, naming all of them."""

    def __init__(self, gametypes=None):
        self.items = []
        self.index = {}
        self.order = ["sd", "tdm", "ffa"]

    def add(self, id, ent, gt=None, brushes=None, physics=False, **fields):
        """id: the catalogue's (peacemap_messages.py). physics: the map
        checker reports the same problem (check says it once)."""
        key = (id, ent.num if ent is not None else -1, tuple(brushes or ()),
               tuple(sorted((k, str(v)) for k, v in fields.items())))
        if key in self.index:
            if gt:
                self.index[key]["gts"].add(gt)
            return
        item = {"id": id, "ent": ent, "fields": fields, "gts": {gt} if gt else set(),
                "brushes": list(brushes or []), "physics": physics}
        self.index[key] = item
        self.items.append(item)

    @staticmethod
    def severity(item):
        return Problem(item["id"]).severity

    def count(self, level, physics=None):
        want = severity_level(level)
        return sum(1 for i in self.items if self.severity(i) == want and (physics is None or i["physics"] == physics))

    def without_physics(self):
        """The problems the map checker does not also report."""
        f = Findings(self.order)
        f.items = [i for i in self.items if not i["physics"]]
        return f

    def problem(self, item, select=True):
        ent = item["ent"]
        where = entity_where(ent, item["brushes"], [g for g in self.order if g in item["gts"]])
        if not select:
            where.radiant = False
        return Problem(item["id"], where, **item["fields"])

    def emit(self, select=True):
        """Says every problem, the ones to fix first; in Radiant a click on
        one selects the entity or brush (not for the map as a whole, nor
        with numbers that are not Radiant's)."""
        items = sorted(self.items, key=lambda i: (0 if self.severity(i) == "problem" else 1,
                                                  i["ent"].num if i["ent"] is not None else -1))
        for item in items:
            OUT.problem(self.problem(item, select))


# ---------------------------------------------------------------------------
# Config and the folders it names
# ---------------------------------------------------------------------------

def load_config():
    if not CONFIG_FILE.exists():
        return {}
    try:
        data = json.loads(CONFIG_FILE.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise EnvError("the tool's settings file %s cannot be read (%s) - delete it, then run peace setup, which "
                       "writes it again" % (CONFIG_FILE, e))
    if not isinstance(data, dict):
        raise EnvError("the tool's settings file %s is damaged - delete it, then run peace setup, which writes it "
                       "again" % CONFIG_FILE)
    return data


def save_config(cfg):
    CONFIG_FILE.write_text(json.dumps(cfg, indent=2, sort_keys=True) + "\n", encoding="utf-8")


def setting(key, env):
    if os.environ.get(env):
        return Path(os.environ[env]).expanduser(), "environment %s" % env
    value = load_config().get(key)
    if value:
        return Path(value).expanduser(), "config"
    return None, None


def engine_homepath():
    """The folder the engine reads maps from for its home path, as Peace's
    engine picks it (code/sys/sys_win32.c Sys_DefaultHomePath; code/sys/
    sys_unix.c Sys_DefaultHomeDataPath, Sys_ShouldUseLegacyHomePath;
    HOMEPATH_NAME "Quake3", HOMEPATH_NAME_UNIX_LEGACY ".q3a" in
    code/qcommon/q_shared.h; Peace does not define STANDALONE)."""
    home = Path.home()
    if WINDOWS:
        appdata = os.environ.get("APPDATA")
        return Path(appdata) / "Quake3" if appdata else None
    if MACOS:
        return home / "Library" / "Application Support" / "Quake3"
    config = Path(os.environ.get("XDG_CONFIG_HOME") or home / ".config") / "Quake3"
    data = Path(os.environ.get("XDG_DATA_HOME") or home / ".local" / "share") / "Quake3"
    legacy = home / ".q3a"
    if os.environ.get("FLATPAK_ID"):
        return data
    # The XDG config folder wins; else an existing ~/.q3a is used (the engine
    # offers once to move it to the XDG folders).
    if not config.exists() and legacy.exists():
        return legacy
    return data


def resolve_homepath():
    value, source = setting("homepath", "PEACE_HOMEPATH")
    if value:
        return value, source, True
    return engine_homepath(), "the engine's default", False


def nrc_layout(folder):
    """Where radiant, q3map2 and gamepacks/ are in an NRC folder: a release or
    build folder (radiant next to gamepacks/), or an extracted AppImage
    (AppRun at the top, the editor in usr/bin, its libraries found through
    the binaries' RUNPATH $ORIGIN/../lib)."""
    folder = Path(folder)
    if folder.is_file() and folder.name.lower().endswith(".appimage"):
        raise EnvError("%s is the editor still packed (an AppImage), which the tool cannot use as it is - run "
                       "peace setup, which gets and unpacks the editor itself (or unpack it with %s "
                       "--appimage-extract and name the unpacked folder)" % (folder, folder.name))
    machine = platform.machine() or "x86_64"
    names = ["radiant.exe"] if WINDOWS else ["radiant." + machine, "radiant.x86_64", "radiant"]
    for app in (folder, folder / "usr" / "bin", folder / "squashfs-root" / "usr" / "bin", folder / "install"):
        for n in names:
            radiant = app / n
            if radiant.is_file():
                q3 = ["q3map2.exe"] if WINDOWS else ["q3map2." + machine, "q3map2.x86_64", "q3map2"]
                q3map2 = next((app / q for q in q3 if (app / q).is_file()), None)
                launcher = radiant
                root = app
                if app.name == "bin" and app.parent.name == "usr" and (app.parent.parent / "AppRun").is_file():
                    root = app.parent.parent
                    launcher = root / "AppRun"     # sets what the AppImage would (Qt theme)
                return {"folder": folder, "root": root, "app": app, "radiant": radiant,
                        "q3map2": q3map2, "launcher": launcher}
    return None


def resolve_nrc(required=True):
    value, source = setting("nrc", "PEACE_NRC")
    if not value:
        installed = default_nrc_install()
        if installed:
            value, source = installed, "the default install in mapping/.nrc"
    if not value:
        if required:
            raise EnvError("the map editor (NetRadiant-custom) is not set up yet - run peace setup, which gets "
                           "it")
        return None, None
    layout = nrc_layout(value)
    if not layout:
        if required:
            raise EnvError("the folder %s, which %s names as the editor's, has no NetRadiant-custom in it - run "
                           "peace setup, which gets the editor" % (value, source))
        return None, source
    layout["source"] = source
    return layout, source


def default_nrc_install():
    for p in (NRC_HOME / ("netradiant-custom-" + NRC_TAG), NRC_HOME / "src" / "install"):
        if nrc_layout(p):
            return p
    return None


def resolve_q3map2():
    if os.environ.get("Q3MAP2"):
        p = Path(os.environ["Q3MAP2"]).expanduser()
        if not p.is_file():
            raise EnvError("the map compiler named by the setting Q3MAP2 (%s) is not there - correct Q3MAP2, or "
                           "remove it to use the editor's own" % p)
        return p, "environment Q3MAP2"
    layout, _ = resolve_nrc(required=False)
    if layout and layout.get("q3map2"):
        return layout["q3map2"], "NetRadiant-custom (%s)" % layout["source"]
    found = shutil.which("q3map2")
    if found:
        return Path(found), "PATH"
    raise EnvError("the map compiler that comes with the editor was not found - run peace setup, which gets the "
                   "editor and its compiler")


def game_binaries(folder):
    return [folder / (n + EXE) for n in ("ioquake3", "ioq3ded") if (folder / (n + EXE)).is_file()]


GAME_BUILD_HINT = ("build the game first (the README's build command), then run peace setup to see that the tool "
                   "finds it")

# The modules a map needs (cmake/identity.cmake GAME_MODULE, CGAME_MODULE,
# UI_MODULE): the server's alone, or the client's three
SERVER_MODULES = ["qagame"]
CLIENT_MODULES = ["qagame", "cgame", "ui"]
DLL_EXT = ".dll" if WINDOWS else ".dylib" if MACOS else ".so"     # q_platform.h DLL_EXT
ARCH_STRINGS = ("", "x86_64", "x86", "arm64", "arm", "ppc64", "ppc", "alpha", "mips", "sparc", "wasm32")


def missing_modules(game, homepath, names):
    """The modules of names the engine finds in neither the game folder's
    nor the homepath's baseq3: FS_FindVM (code/qcommon/files.c) takes
    <name>DLL_EXT or <name><ARCH_STRING>DLL_EXT from a folder, else
    vm/<name>.qvm, loose or in a .pk3."""
    dirs = [game / BASEGAME] + ([homepath / BASEGAME] if homepath else [])
    missing = []
    for name in names:
        native = any((d / (name + arch + DLL_EXT)).is_file() for d in dirs for arch in ARCH_STRINGS)
        if not native and not in_game_data(game, homepath, ["vm/%s.qvm" % name]):
            missing.append(name)
    return missing


def game_candidates(binary=None):
    """Peace game folders built from this repo, newest first: CMake puts the
    binaries in <build>/<Config>/ beside baseq3/ (cmake/utils/
    set_output_dirs.cmake). binary: only folders holding it (ioquake3 or
    ioq3ded) and the modules it runs a map with."""
    found = []
    roots = ([REPO / "out" / "build", REPO / "build"] + sorted(REPO.glob("build-*"))
             + sorted(REPO.glob("cmake-build-*")))          # CLion's default build folders
    for root in roots:
        if not root.is_dir():
            continue
        level = [root]
        for _ in range(4):
            nxt = []
            for d in level:
                if (d / BASEGAME).is_dir() and game_binaries(d):
                    found.append(d)
                try:
                    nxt += [c for c in sorted(d.iterdir()) if c.is_dir() and not c.name.startswith(".")
                            and c.name not in ("CMakeFiles", BASEGAME, "missionpack", "mapcheck")]
                except OSError:
                    pass
            level = nxt
    found = list(dict.fromkeys(found))
    if binary:
        mods = CLIENT_MODULES if binary == "ioquake3" else SERVER_MODULES
        found = [d for d in found if (d / (binary + EXE)).is_file() and not missing_modules(d, None, mods)]
    found.sort(key=lambda d: -max(b.stat().st_mtime for b in game_binaries(d)))
    return found


def resolve_game(required=True, report=True, binary=None):
    """The game folder: the configured one, the Windows MSVC default, or the
    newest Peace build found in the repo that holds binary (when given)."""
    value, source = setting("game", "PEACE_GAME")
    if value:
        return value, source
    default = REPO / "out" / "build" / "x64-Debug" / "Debug"
    if game_binaries(default) and (not binary or (default / (binary + EXE)).is_file()):
        return default, "the default (Windows MSVC build)"
    cands = game_candidates(binary)
    if cands:
        if report:
            note("Using the game in %s, the newest Peace build here%s (peace setup shows which game the tool "
                 "uses)." % (shown(cands[0]), " of %d" % len(cands) if len(cands) > 1 else ""))
        return cands[0], "detected"
    if required:
        others = game_candidates() if binary else []
        if others:
            raise EnvError("no build of Peace here has the program %s%s with the game's parts beside it (only %s) "
                           "- build the whole game (the README's build command), then run peace setup"
                           % (binary, EXE, ", ".join(shown(o) for o in others)))
        raise EnvError("no build of the game was found (a folder with %s%s under out/build, build, build-* or "
                       "cmake-build-*) - %s" % (binary or "ioquake3 or ioq3ded", EXE if binary else "",
                                                 GAME_BUILD_HINT))
    return None, None


# ---------------------------------------------------------------------------
# config
# ---------------------------------------------------------------------------

def cmd_config(args):
    cfg = load_config()
    changed = False
    for key in ("nrc", "game", "homepath"):
        val = getattr(args, key)
        if val is None:
            continue
        if val == "":
            cfg.pop(key, None)
        else:
            p = Path(val).expanduser().resolve()
            if key == "homepath" and not p.exists():
                # the engine makes its homepath on its first run, and test
                # makes the baseq3/maps it copies into
                note("homepath: %s does not exist yet; the game (or 'test') creates it" % p)
            elif not p.exists():
                raise EnvError("%s: %s does not exist" % (key, p))
            elif key == "homepath" and not p.is_dir():
                raise EnvError("homepath: %s is not a folder" % p)
            if key == "nrc" and not nrc_layout(p):
                raise EnvError("no radiant%s in %s: give the folder that holds radiant, q3map2 and "
                               "gamepacks/ (or an extracted AppImage)" % (EXE, p))
            if key == "game" and not game_binaries(p):
                warn("%s holds no ioquake3%s or ioq3ded%s" % (p, EXE, EXE))
            cfg[key] = str(p)
        changed = True
    if changed:
        save_config(cfg)
        note("wrote %s" % CONFIG_FILE)
    note("config file: %s%s" % (CONFIG_FILE, "" if CONFIG_FILE.exists() else " (none yet)"))
    problems = 0
    layout, source = resolve_nrc(required=False)
    if layout:
        say("nrc       %s  [%s]" % (layout["folder"], source))
        say("          radiant: %s" % layout["radiant"])
        say("          q3map2:  %s" % (layout["q3map2"] or "MISSING"))
        say("          gamepacks: %s" % (layout["app"] / "gamepacks"))
        say("          settings:  %s" % nrc_settings_dir(layout))
    elif source:
        say("nrc       NOT FOUND (no radiant in the folder from %s)" % source)
        problems += 1
    else:
        say("nrc       not set: run 'peacemap.py editor', or config --nrc DIR")
    try:
        q3, qsrc = resolve_q3map2()
        say("q3map2    %s  [%s]" % (q3, qsrc))
    except EnvError:
        say("q3map2    not found")
    game, gsrc = resolve_game(required=False)
    if game:
        bins = game_binaries(game)
        say("game      %s  [%s]" % (game, gsrc))
        say("          %s" % (", ".join(b.name for b in bins) if bins else "NO ioquake3/ioq3ded HERE"))
        if not bins:
            problems += 1
        if not has_default_cfg(game, None):
            say("          no default.cfg in its baseq3 (Peace-only data): 'test' adds a temporary one")
        if not player_model(game, None):
            say("          no player model in its baseq3: only 'test --dedicated' works (see 'test')")
    else:
        say("game      not found: %s" % GAME_BUILD_HINT)
    home, hsrc, _ = resolve_homepath()
    say("homepath  %s  [%s]%s" % (home, hsrc, "" if WINDOWS or MACOS else
                                  "  (the engine's data folder: test puts maps in its baseq3/maps)"))
    say("stage     %s" % STAGE)
    return 1 if problems else 0


# ---------------------------------------------------------------------------
# stage
# ---------------------------------------------------------------------------

STAGE_MANIFEST = STAGE / ".peacemap-staged"     # the files stage() copied, one path a line
SOURCE_MAPS = MAPPING / "src"                   # the generated examples (mapgen.py)
MY_MAPS = MAPPING / "maps"                      # the mapper's own maps
STAGE_MAPS = STAGE / BASEGAME / "maps"          # Radiant's maps folder: a link to MY_MAPS


def is_link(p):
    """A symlink, or on Windows a junction (os.path.islink misses those
    before Python 3.12)."""
    if os.path.islink(str(p)):
        return True
    isjunction = getattr(os.path, "isjunction", None)
    if isjunction:
        return isjunction(str(p))
    if WINDOWS:
        try:
            return bool(os.lstat(str(p)).st_file_attributes & 0x400)     # FILE_ATTRIBUTE_REPARSE_POINT
        except (OSError, AttributeError):
            return False
    return False


def same_folder(a, b):
    try:
        return Path(a).resolve() == Path(b).resolve()
    except OSError:
        return False


def link_stage_maps(maps_dir, staged):
    """Makes the stage's baseq3/maps a link to mapping/maps. It is Radiant's
    maps folder (NRC has no prefix for Peace, so userGamePath is the stage's
    baseq3/: map.cpp MapModuleObserver, mainframe.cpp), where File, Save,
    Open and the autosave of an unnamed map go (map.cpp map_save,
    autosave.cpp). Through the link a new map lands in mapping/maps, under
    version control, and nothing of the stage's own is ever written there.
    A real maps folder left by an older stage is emptied first: its staged
    BSPs are deleted and the mapper's own files are moved to mapping/maps
    (never over one there). Where no link can be made (a drive that has
    neither symlinks nor junctions) the folder stays a plain one, without a
    word: maps saved there still build, play and check, and a bare name
    finds them (map_folders). Returns a reason only for what the mapper must
    sort out by hand."""
    def ours(p):
        # staged (the manifest), or, for a stage made before the manifest
        # existed, the same file as the one in assets/baseq3/maps
        rel = p.relative_to(maps_dir.parent).as_posix()
        if rel in staged:
            return True
        src = ASSETS / rel
        return not staged and src.is_file() and src.stat().st_size == p.stat().st_size

    if is_link(maps_dir):
        if same_folder(maps_dir, MY_MAPS):
            return None
        # a link left pointing elsewhere (mapping/src, before mapping/maps):
        # only the link goes, never what it points at
        try:
            if WINDOWS:
                os.rmdir(str(maps_dir))        # removes a junction, not what it points at
            else:
                os.unlink(str(maps_dir))
        except OSError:
            return None                        # still a working folder: leave it
    elif maps_dir.is_dir():
        MY_MAPS.mkdir(parents=True, exist_ok=True)
        if not can_link(maps_dir.parent):
            return None                        # the plain folder of a drive without links: it works as it is
        for p in sorted(maps_dir.rglob("*"), reverse=True):
            if p.is_file() and ours(p):
                p.unlink()
            elif p.is_dir() and not any(p.iterdir()):
                p.rmdir()
        for p in sorted(maps_dir.iterdir()):
            dest = MY_MAPS / p.name
            if dest.exists():
                return ("Radiant's maps folder %s holds %s, and mapping/maps already has a file of that name: "
                        "move yours out of %s by hand (into mapping/maps, renamed), then try again"
                        % (maps_dir, p.name, maps_dir))
        for p in sorted(maps_dir.iterdir()):
            shutil.move(str(p), str(MY_MAPS / p.name))
            note("moved %s from Radiant's maps folder into %s, where your maps live" % (p.name, MY_MAPS))
        maps_dir.rmdir()
    elif maps_dir.exists():
        return "%s should be a folder but is a file: delete it, and run the command again" % maps_dir
    MY_MAPS.mkdir(parents=True, exist_ok=True)
    # relative, so the repo can move: mapping/.stage/baseq3/maps -> ../../maps
    if not make_folder_link(maps_dir, MY_MAPS):
        # neither a symlink nor a junction (FAT or exFAT, a network share): a
        # plain folder, which still works (above); nothing for the mapper to do
        maps_dir.mkdir(parents=True, exist_ok=True)
    return None


def make_folder_link(link, target):
    """A link at link to the folder target: a relative symlink, else on
    Windows a junction (no Developer Mode or admin needed). True if made."""
    try:
        os.symlink(os.path.relpath(str(target), str(link.parent)), str(link), target_is_directory=True)
        return True
    except (OSError, NotImplementedError):
        pass
    if WINDOWS:
        try:
            r = subprocess.run(["cmd", "/d", "/c", "mklink", "/J", str(link), str(target)],
                               stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            return r.returncode == 0 and link.is_dir()
        except OSError:
            pass
    return False


def can_link(folder):
    """Whether a folder link can be made in folder: tried on a throwaway name."""
    probe = folder / ".peacemap-link-probe"
    for _ in range(2):
        if is_link(probe):
            try:
                os.rmdir(str(probe)) if WINDOWS else os.unlink(str(probe))
            except OSError:
                return False
            return True
        if probe.exists() or not make_folder_link(probe, MY_MAPS):
            return False
    return False


def stage(quiet=False):
    """Mirrors assets/baseq3 into mapping/.stage/baseq3: what Radiant's
    EnginePath and q3map2's -fs_basepath see. Nothing retail ever: no .pk3 is
    copied (Peace ships none), so a retail pak dropped into assets by mistake
    never reaches the editor or the compiler. assets' maps/ (compiled BSPs,
    which neither Radiant nor q3map2 reads) is not mirrored: the stage's
    maps is a link to mapping/maps (link_stage_maps).

    Only files stage() itself copied are ever deleted (the manifest names
    them): Radiant writes into its engine path, and whatever else is in the
    stage is the mapper's, kept and reported."""
    if not ASSETS.is_dir():
        raise EnvError("Peace's game files (%s) are missing - get a fresh copy of Peace (git pull)" % ASSETS)
    dst_root = STAGE / BASEGAME
    dst_root.mkdir(parents=True, exist_ok=True)
    try:
        staged = set(STAGE_MANIFEST.read_text(encoding="utf-8").split("\n")) - {""}
    except OSError:
        staged = set()
    wanted = set()
    copied = removed = 0
    for root, dirs, files in os.walk(str(ASSETS)):
        rel_root = Path(root).relative_to(ASSETS)
        dirs[:] = sorted(d for d in dirs if not d.startswith(".") and not (rel_root == Path(".") and d == "maps"))
        for name in sorted(files):
            if name.startswith("."):
                continue
            rel = rel_root / name
            if name.lower().endswith(".pk3"):
                warn("%s is left out of the editor's copy of Peace's files: no .pk3 goes there (Peace ships "
                     "none, and a retail one must never reach the editor)" % (ASSETS / rel))
                continue
            wanted.add(rel.as_posix())
            src = ASSETS / rel
            dst = dst_root / rel
            st = src.stat()
            if dst.is_file() and not dst.is_symlink():
                dt = dst.stat()
                if dt.st_size == st.st_size and abs(dt.st_mtime - st.st_mtime) < 2:
                    continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(str(src), str(dst))
            copied += 1
    maps_dir = dst_root / "maps"
    problem = link_stage_maps(maps_dir, staged)
    # the manifest first, so an interrupted run still knows what is ours
    STAGE_MANIFEST.write_text("\n".join(sorted(wanted | staged)) + "\n", encoding="utf-8")
    for rel in sorted(staged - wanted):
        p = dst_root / rel
        if p.is_file() and not rel.startswith("maps/"):
            p.unlink()
            removed += 1
    STAGE_MANIFEST.write_text("\n".join(sorted(wanted)) + "\n", encoding="utf-8")
    foreign = []
    for root, dirs, files in os.walk(str(dst_root), topdown=False):
        r = Path(root)
        if r == maps_dir or maps_dir in r.parents:
            continue                    # mapping/maps, if a junction was walked into
        for name in files:
            rel = (r / name).relative_to(dst_root).as_posix()
            if rel not in wanted:
                foreign.append(rel)
        for name in dirs:
            p = r / name
            try:
                if p != maps_dir and p.is_dir() and not is_link(p) and not any(p.iterdir()):
                    p.rmdir()
            except OSError:
                pass
    if problem:
        warn(problem)
    if foreign:
        warn("%d file%s in the editor's copy of Peace's files (%s) did not come from assets/baseq3 and %s kept: "
             "%s%s - maps belong in mapping/maps and textures, models and sounds in assets/baseq3; delete the "
             "ones you do not need by hand"
             % (len(foreign), "" if len(foreign) == 1 else "s", shown(dst_root), "is" if len(foreign) == 1 else "are",
                ", ".join(foreign[:5]), " ..." if len(foreign) > 5 else ""))
    if not quiet:
        note("Gathered Peace's files for the editor in %s: %d files (%d copied, %d removed); its maps folder is "
             "%s" % (shown(STAGE), len(wanted), copied, removed,
                     shown(MY_MAPS) if is_link(maps_dir) else "a plain folder"))
    return STAGE


def cmd_stage(args):
    stage()
    return 0


def q3map2_home():
    """An empty home folder for q3map2, so it never adds ~/.q3a/baseq3 (where
    retail paks may be) to what it reads (q3map2 path_init.cpp: -fs_homepath
    sets the home base path to this folder as it is)."""
    home = STAGE / ".q3map2-home"
    if home.exists():
        shutil.rmtree(str(home))
    home.mkdir(parents=True)
    return home


# ---------------------------------------------------------------------------
# editor: get NetRadiant-custom
# ---------------------------------------------------------------------------

def download(url, dest, size, sha256):
    dest.parent.mkdir(parents=True, exist_ok=True)
    part = dest.with_name(dest.name + ".part")
    note("downloading %s" % url)
    req = urllib.request.Request(url, headers={"User-Agent": "peacemap"})
    digest = hashlib.sha256()
    got = 0
    last = time.time()
    with urllib.request.urlopen(req, timeout=60) as r, open(str(part), "wb") as f:
        while True:
            chunk = r.read(1 << 20)
            if not chunk:
                break
            f.write(chunk)
            digest.update(chunk)
            got += len(chunk)
            if time.time() - last > 5:
                note("  %d of %d MB" % (got >> 20, size >> 20))
                last = time.time()
    if digest.hexdigest() != sha256:
        part.unlink()
        raise EnvError("what was downloaded from %s is not the release the tool was tested with (its SHA-256 is %s, "
                       "not %s) - run peace setup again" % (url, digest.hexdigest(), sha256))
    part.replace(dest)


def sha256_of(path):
    h = hashlib.sha256()
    with open(str(path), "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch_release(dirpath, which):
    name, size, sha = NRC_DOWNLOADS[which]
    archive = dirpath / "downloads" / name
    if archive.is_file() and sha256_of(archive) == sha:
        note("using %s (already downloaded, SHA-256 checked)" % archive)
    else:
        download(NRC_RELEASE + name, archive, size, sha)
    return archive


def cmd_editor(args):
    dirpath = Path(args.dir).expanduser().resolve() if args.dir else NRC_HOME
    dirpath.mkdir(parents=True, exist_ok=True)
    if WINDOWS:
        if args.build:
            raise EnvError("--build is Linux only: on Windows the release zip is used")
        target = dirpath / ("netradiant-custom-" + NRC_TAG)
        if nrc_layout(target) and not args.force:
            note("The editor, NetRadiant-custom %s, is already in %s." % (NRC_TAG, shown(target)))
        else:
            try:
                archive = fetch_release(dirpath, "windows")
            except (urllib.error.URLError, OSError) as e:
                raise EnvError("the editor could not be downloaded (%s) - check the network and run peace setup "
                               "again, or download %s%s yourself, unzip it into %s and run peace setup"
                               % (e, NRC_RELEASE, NRC_DOWNLOADS["windows"][0], target))
            if target.exists():
                shutil.rmtree(str(target))
            note("unpacking %s" % archive.name)
            with zipfile.ZipFile(str(archive)) as z:
                for info in z.infolist():
                    safe_member_path(target, info.filename)
                z.extractall(str(target))
        return finish_editor(target)
    if args.build:
        return finish_editor(build_nrc(dirpath, args.force))
    target = dirpath / ("netradiant-custom-" + NRC_TAG)
    if nrc_layout(target) and not args.force:
        note("The editor, NetRadiant-custom %s, is already in %s." % (NRC_TAG, shown(target)))
        return finish_editor(target)
    check_glibc()
    name = NRC_DOWNLOADS["linux"][0]
    try:
        archive = fetch_release(dirpath, "linux")
    except urllib.error.HTTPError as e:
        # the release itself is gone or refused: the same tag, built here
        warn("the download failed (%s): building NetRadiant-custom %s from source instead" % (e, NRC_TAG))
        return finish_editor(build_nrc(dirpath, args.force))
    except EnvError as e:
        warn("%s: building NetRadiant-custom %s from source instead" % (e, NRC_TAG))
        return finish_editor(build_nrc(dirpath, args.force))
    except (urllib.error.URLError, OSError) as e:
        # no network: building needs github.com as well
        raise EnvError("the editor (%s) could not be downloaded (%s) - check the network and run peace setup "
                       "again, or download %s%s yourself into %s and run peace setup"
                       % (name, getattr(e, "reason", e), NRC_RELEASE, name, dirpath / "downloads"))
    unpacked = dirpath / "downloads" / "unpacked"
    if unpacked.exists():
        shutil.rmtree(str(unpacked))
    files = extract_7z_any(archive, unpacked)
    appimages = [f for f in files if f.name.lower().endswith(".appimage")]
    if not appimages:
        raise EnvError("%s holds no AppImage" % archive)
    extract_appimage(appimages[0], target)
    shutil.rmtree(str(unpacked))
    return finish_editor(target)


GLIBC_HINT = ("the editor's Linux release needs a newer Linux (glibc 2.38 and GCC 13's libstdc++: Ubuntu 24.04, "
              "Debian 13, Fedora 39, current Arch or newer): upgrade, or run the editor in an Ubuntu 24.04 container "
              "(distrobox or toolbox)")


def check_glibc():
    """The pinned release's binaries need GLIBC_2.38 and GLIBCXX_3.4.32 from
    the system (their bundled usr/lib has no libstdc++; objdump -T)."""
    try:
        version = os.confstr("CS_GNU_LIBC_VERSION") or ""
    except (AttributeError, ValueError, OSError):
        return
    m = re.match(r"glibc (\d+)\.(\d+)", version)
    if m and (int(m.group(1)), int(m.group(2))) < (2, 38):
        raise EnvError("this system has %s: %s" % (version, GLIBC_HINT))


def finish_editor(folder):
    layout = nrc_layout(folder)
    if not layout or not layout["q3map2"]:
        raise EnvError("the editor was unpacked into %s, but its program and map compiler are not there - delete "
                       "that folder and run peace setup again" % folder)
    r = subprocess.run([str(layout["q3map2"]), "-help"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    text = r.stdout.decode("utf-8", "replace")
    first = (text.strip().splitlines() or ["(nothing)"])[0]
    if r.returncode != 0 or "q3map2" not in text.lower():
        hint = GLIBC_HINT if ("GLIBC_" in text or "GLIBCXX_" in text) else ""
        raise EnvError("the editor's map compiler (%s) does not run on this computer (exit code %d: %s)%s"
                       % (layout["q3map2"], r.returncode, first, " - " + hint if hint else ""))
    note("The editor's map compiler runs (%s)." % first)
    cfg = load_config()
    cfg["nrc"] = str(folder)
    save_config(cfg)
    note("The tool uses the editor in %s (written in %s)." % (folder, CONFIG_FILE.name))
    note("Next: peace new NAME makes a map, and peace edit NAME opens one in the editor.")
    return 0


def safe_member_path(dest, name):
    parts = [p for p in name.replace("\\", "/").split("/") if p not in ("", ".")]
    if not parts or ".." in parts or ":" in parts[0]:
        raise EnvError("refusing the unsafe path %r in the archive" % name)
    return Path(dest).joinpath(*parts)


def extract_7z_any(archive, dest):
    """Unpacks a .7z: with the built-in reader (LZMA/LZMA2 and the BCJ
    filters, which is what upstream's release uses), else with a 7z program
    or py7zr when one is installed."""
    try:
        note("unpacking %s" % archive.name)
        return SevenZip(archive).extract(dest)
    except SevenZipError as e:
        reason = str(e)
    for tool in ("7z", "7za", "7zz", "7zr"):
        exe = shutil.which(tool)
        if exe:
            note("the built-in reader cannot (%s); using %s" % (reason, exe))
            if dest.exists():
                shutil.rmtree(str(dest))
            dest.mkdir(parents=True)
            subprocess.run([exe, "x", "-y", "-o" + str(dest), str(archive)], check=True,
                           stdout=subprocess.DEVNULL)
            return [p for p in dest.rglob("*") if p.is_file()]
    try:
        import py7zr  # optional; not needed for upstream's release
        with py7zr.SevenZipFile(str(archive)) as z:
            z.extractall(str(dest))
        return [p for p in dest.rglob("*") if p.is_file()]
    except ImportError:
        pass
    raise EnvError("cannot unpack %s (%s): install 7-Zip (sudo apt install 7zip, or p7zip-full) and run "
                   "again" % (archive, reason))


def appimage_offset(path):
    """Where an AppImage's squashfs starts: the end of its ELF runtime's
    section headers."""
    with open(str(path), "rb") as f:
        h = f.read(64)
    if h[:4] != b"\x7fELF" or h[4] != 2:
        raise EnvError("the downloaded editor %s is not a program for this computer - delete it and run peace "
                       "setup again" % path)
    e_shoff = struct.unpack_from("<Q", h, 0x28)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", h, 0x3A)
    return e_shoff + e_shentsize * e_shnum


def extract_appimage(appimage, target):
    """--appimage-extract, which needs no FUSE, into a writable folder."""
    work = target.parent / ".extracting"
    if work.exists():
        shutil.rmtree(str(work))
    work.mkdir(parents=True)
    os.chmod(str(appimage), 0o755)
    note("extracting %s (--appimage-extract)" % appimage.name)
    r = subprocess.run([str(appimage), "--appimage-extract"], cwd=str(work),
                       stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
    root = work / "squashfs-root"
    if r.returncode != 0 or not root.is_dir():
        unsquashfs = shutil.which("unsquashfs")
        if not unsquashfs:
            raise EnvError("%s --appimage-extract failed (exit %d: %s) and there is no unsquashfs "
                           "(sudo apt install squashfs-tools)"
                           % (appimage, r.returncode, r.stderr.decode("utf-8", "replace").strip()[:300]))
        note("--appimage-extract failed; using unsquashfs")
        if root.exists():
            shutil.rmtree(str(root))
        subprocess.run([unsquashfs, "-q", "-d", str(root), "-o", str(appimage_offset(appimage)),
                        str(appimage)], check=True, stdout=subprocess.DEVNULL)
    if target.exists():
        shutil.rmtree(str(target))
    root.rename(target)
    shutil.rmtree(str(work))
    note("extracted to %s" % target)


def nrc_compilers():
    """(CC, CXX) for building NRC: CC/CXX from the environment, else the
    plain gcc/g++ when they are version 14 or newer (Fedora, Arch), else
    gcc-14/g++-14 (Debian, Ubuntu); gcc 13 cannot build q3map2. (None, None)
    when there is none."""
    if os.environ.get("CC") and os.environ.get("CXX"):
        return os.environ["CC"], os.environ["CXX"]
    for cc, cxx in (("gcc", "g++"), ("gcc-14", "g++-14"), ("gcc-15", "g++-15")):
        if not (shutil.which(cc) and shutil.which(cxx)):
            continue
        try:
            r = subprocess.run([cxx, "-dumpversion"], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
            major = int(r.stdout.decode("ascii", "replace").strip().split(".")[0])
        except (OSError, ValueError):
            continue
        if major >= 14:
            return cc, cxx
    return None, None


def build_nrc(dirpath, force):
    """Builds NetRadiant-custom at NRC_TAG from source: the release's own
    commands (.github/workflows/build.yml) with gcc-14, which q3map2 needs."""
    if WINDOWS or MACOS:
        raise EnvError("building NetRadiant-custom is supported on Linux only")
    cc, cxx = nrc_compilers()
    # the Makefile's dependencies-check also wants unzip and wget, gamepacks
    # or not (its Makefile, dependencies-check)
    missing = [t for t in ("git", "make", "pkg-config", "unzip", "wget") if not shutil.which(t)]
    if not cc:
        missing += ["gcc 14 or newer (gcc-14, g++-14)"]
    if shutil.which("pkg-config"):
        missing += [m for m in NRC_PKGCONFIG
                    if subprocess.run(["pkg-config", "--exists", m]).returncode != 0]
    if missing:
        raise EnvError("building NetRadiant-custom needs: %s\n  on Debian/Ubuntu: sudo apt install %s\n  "
                       "(Fedora/Arch: the same tools and the Qt5, glib, libxml2, libpng, libjpeg and assimp "
                       "development packages)" % (", ".join(missing), NRC_APT))
    src = dirpath / "src"
    if force and src.exists():
        shutil.rmtree(str(src))
    if not (src / ".git").is_dir():
        note("cloning %s at %s" % (NRC_GIT, NRC_TAG))
        subprocess.run(["git", "-c", "advice.detachedHead=false", "clone", "--depth", "1", "--branch", NRC_TAG,
                        "--recurse-submodules",
                        NRC_GIT, str(src)], check=True)
    cmd = ["make", "-C", str(src), "CC=" + cc, "CXX=" + cxx,
           "CXXFLAGS=-Wno-deprecated-copy", "DOWNLOAD_GAMEPACKS=no", "BUILD=release"]
    if "-j" not in os.environ.get("MAKEFLAGS", ""):       # MAKEFLAGS=-jN chooses for you
        cmd.insert(3, "-j%d" % max(1, os.cpu_count() or 2))
    note("building: %s" % " ".join(cmd))
    r = subprocess.run(cmd)
    if r.returncode != 0:
        raise EnvError("the NetRadiant-custom build failed (exit %d); see the output above" % r.returncode)
    return src / "install"


# --- a minimal 7z reader --------------------------------------------------------

class SevenZipError(Exception):
    pass


class _Bytes:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def byte(self):
        if self.pos >= len(self.data):
            raise SevenZipError("the archive's header is cut short")
        self.pos += 1
        return self.data[self.pos - 1]

    def take(self, n):
        if self.pos + n > len(self.data):
            raise SevenZipError("the archive's header is cut short")
        self.pos += n
        return self.data[self.pos - n:self.pos]

    def number(self):
        # 7z's variable-length UINT64: the first byte's leading 1 bits count
        # the little-endian bytes that follow
        first = self.byte()
        mask = 0x80
        value = 0
        for i in range(8):
            if not first & mask:
                return value | ((first & (mask - 1)) << (8 * i))
            value |= self.byte() << (8 * i)
            mask >>= 1
        return value

    def u32(self):
        return struct.unpack("<I", self.take(4))[0]

    def bits(self, count):
        out, cur, mask = [], 0, 0
        for _ in range(count):
            if not mask:
                cur, mask = self.byte(), 0x80
            out.append(bool(cur & mask))
            mask >>= 1
        return out

    def defined(self, count):
        return [True] * count if self.byte() else self.bits(count)


class _StreamWriter:
    """Cuts a folder's decoded bytes into its files, checking each CRC32."""

    def __init__(self, pending, written):
        self.pending, self.written = pending, written
        self.i, self.out, self.crc, self.left = 0, None, 0, 0

    def _open(self):
        entry = self.pending[self.i]
        entry[0]["target"].parent.mkdir(parents=True, exist_ok=True)
        self.out, self.crc, self.left = open(str(entry[0]["target"]), "wb"), 0, entry[1]
        self.written.append(entry[0])

    def _close(self):
        entry = self.pending[self.i]
        self.out.close()
        self.out = None
        if entry[2] is not None and self.crc != entry[2]:
            raise SevenZipError("CRC mismatch in %s" % entry[0]["name"])
        self.i += 1

    def write(self, data):
        view = memoryview(data)
        while len(view):
            if self.out is None:
                self._open()
            n = min(len(view), self.left)
            self.out.write(view[:n])
            self.crc = zlib.crc32(view[:n], self.crc)
            self.left -= n
            view = view[n:]
            if self.left == 0:
                self._close()

    def finish(self):
        while self.i < len(self.pending):          # empty files at the end
            if self.out is None:
                self._open()
            self._close()


class SevenZip:
    """Reads 7z archives whose folders are single chains of copy, LZMA,
    LZMA2, BCJ and delta coders (7-Zip's format doc, 7zFormat.txt), decoded
    with the standard lzma module; every file's CRC32 is checked."""

    SIGNATURE = b"7z\xbc\xaf\x27\x1c"

    def __init__(self, path):
        self.path = Path(path)

    @staticmethod
    def _lzma():
        # imported here: a Python built without liblzma (pyenv, asdf without
        # liblzma-dev) still runs every other command
        try:
            import lzma
        except ImportError:
            raise SevenZipError("this Python has no lzma module (install 7zip, or use a Python built "
                                "with liblzma)")
        return lzma

    @staticmethod
    def _filter(coder):
        lzma = SevenZip._lzma()
        method, props = coder["id"], coder["props"]
        if method == b"\x21":
            p = props[0]
            size = 0xFFFFFFFF if p == 40 else (2 | (p & 1)) << (p // 2 + 11)
            return {"id": lzma.FILTER_LZMA2, "dict_size": size}
        if method == b"\x03\x01\x01":
            d = props[0]
            return {"id": lzma.FILTER_LZMA1, "lc": d % 9, "lp": (d // 9) % 5, "pb": d // 45,
                    "dict_size": struct.unpack("<I", props[1:5])[0]}
        simple = {b"\x03\x03\x01\x03": lzma.FILTER_X86, b"\x03\x03\x02\x05": lzma.FILTER_POWERPC,
                  b"\x03\x03\x04\x01": lzma.FILTER_IA64, b"\x03\x03\x05\x01": lzma.FILTER_ARM,
                  b"\x03\x03\x07\x01": lzma.FILTER_ARMTHUMB, b"\x03\x03\x08\x05": lzma.FILTER_SPARC}
        if method in simple:
            return {"id": simple[method]}
        if method == b"\x03":
            return {"id": lzma.FILTER_DELTA, "dist": props[0] + 1}
        raise SevenZipError("coder %s is not supported by the built-in reader" % method.hex())

    @staticmethod
    def _folder(r):
        coders = []
        for _ in range(r.number()):
            flag = r.byte()
            method = r.take(flag & 0x0F)
            ins, outs = (r.number(), r.number()) if flag & 0x10 else (1, 1)
            props = r.take(r.number()) if flag & 0x20 else b""
            if flag & 0x80:
                raise SevenZipError("alternative coder methods are not supported")
            coders.append({"id": method, "props": props, "ins": ins, "outs": outs})
        total_in = sum(c["ins"] for c in coders)
        total_out = sum(c["outs"] for c in coders)
        binds = [(r.number(), r.number()) for _ in range(total_out - 1)]
        npacked = total_in - len(binds)
        if npacked == 1:
            bound = {i for i, _ in binds}
            packed = [i for i in range(total_in) if i not in bound][:1]
        else:
            packed = [r.number() for _ in range(npacked)]
        return {"coders": coders, "binds": binds, "packed": packed, "outs": total_out, "sizes": [], "crc": None}

    @staticmethod
    def _size(folder):
        bound = {o for _, o in folder["binds"]}
        return folder["sizes"][[o for o in range(folder["outs"]) if o not in bound][0]]

    def _streams(self, r):
        info = {"pack_pos": 0, "pack_sizes": [], "folders": [], "streams": None}
        while True:
            prop = r.byte()
            if prop == 0x00:
                break
            if prop == 0x06:                                # PackInfo
                info["pack_pos"] = r.number()
                count = r.number()
                while True:
                    p = r.byte()
                    if p == 0x00:
                        break
                    if p == 0x09:
                        info["pack_sizes"] = [r.number() for _ in range(count)]
                    elif p == 0x0A:
                        for d in r.defined(count):
                            if d:
                                r.u32()
                    else:
                        raise SevenZipError("unexpected property %d in PackInfo" % p)
            elif prop == 0x07:                              # UnpackInfo
                if r.byte() != 0x0B:
                    raise SevenZipError("UnpackInfo without folders")
                count = r.number()
                if r.byte():
                    raise SevenZipError("external folders are not supported")
                info["folders"] = [self._folder(r) for _ in range(count)]
                if r.byte() != 0x0C:
                    raise SevenZipError("UnpackInfo without sizes")
                for f in info["folders"]:
                    f["sizes"] = [r.number() for _ in range(f["outs"])]
                p = r.byte()
                if p == 0x0A:
                    for f, d in zip(info["folders"], r.defined(count)):
                        f["crc"] = r.u32() if d else None
                    p = r.byte()
                if p != 0x00:
                    raise SevenZipError("unexpected property %d in UnpackInfo" % p)
            elif prop == 0x08:                              # SubStreamsInfo
                folders = info["folders"]
                nums = [1] * len(folders)
                p = r.byte()
                if p == 0x0D:
                    nums = [r.number() for _ in folders]
                    p = r.byte()
                sizes = []
                for f, n in zip(folders, nums):
                    if not n:
                        continue
                    part = [r.number() for _ in range(n - 1)] if p == 0x09 else []
                    part.append(self._size(f) - sum(part))
                    sizes.append((f, n, part))
                if p == 0x09:
                    p = r.byte()
                unknown = sum(n for f, n, _ in sizes if not (n == 1 and f["crc"] is not None))
                given = [None] * unknown
                if p == 0x0A:
                    given = [r.u32() if d else None for d in r.defined(unknown)]
                    p = r.byte()
                if p != 0x00:
                    raise SevenZipError("unexpected property %d in SubStreamsInfo" % p)
                it = iter(given)
                info["streams"] = [(s, f["crc"] if (n == 1 and f["crc"] is not None) else next(it))
                                   for f, n, part in sizes for s in part]
            else:
                raise SevenZipError("unexpected property %d in StreamsInfo" % prop)
        if info["streams"] is None:
            info["streams"] = [(self._size(f), f["crc"]) for f in info["folders"]]
        return info

    def _decode(self, fh, offset, packed_size, folder, sink):
        if len(folder["packed"]) != 1 or any(c["ins"] != 1 or c["outs"] != 1 for c in folder["coders"]):
            raise SevenZipError("multi-stream coders (BCJ2) are not supported by the built-in reader")
        order, index = [], folder["packed"][0]       # one in and one out a coder: index = coder
        while True:
            order.append(folder["coders"][index])
            nxt = [i for i, o in folder["binds"] if o == index]
            if not nxt:
                break
            index = nxt[0]
        # decode order is the reverse of liblzma's chain (whose last filter is LZMA)
        lzma = self._lzma()
        filters = [self._filter(c) for c in reversed(order) if c["id"] != b"\x00"]
        dec = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=filters) if filters else None
        fh.seek(offset)
        left = packed_size
        while left:
            chunk = fh.read(min(left, 1 << 20))
            if not chunk:
                raise SevenZipError("the archive is cut short")
            left -= len(chunk)
            try:
                sink(dec.decompress(chunk) if dec else chunk)
            except lzma.LZMAError as e:
                raise SevenZipError("the archive's data is damaged (%s)" % e)

    @staticmethod
    def _files(r):
        count = r.number()
        files = [{"name": "", "empty": False, "dir": False, "attr": None} for _ in range(count)]
        empty, empty_file = [False] * count, []
        while True:
            kind = r.byte()
            if kind == 0x00:
                break
            end = r.number() + r.pos
            if kind == 0x0E:
                empty = r.bits(count)
            elif kind == 0x0F:
                empty_file = r.bits(sum(empty))
            elif kind == 0x11:
                if r.byte():
                    raise SevenZipError("external file names are not supported")
                for f, n in zip(files, r.take(end - r.pos).decode("utf-16-le").split("\0")):
                    f["name"] = n
            elif kind == 0x15:
                defined = r.defined(count)
                if r.byte():
                    raise SevenZipError("external attributes are not supported")
                for f, d in zip(files, defined):
                    if d:
                        f["attr"] = r.u32()
            r.pos = end
        k = 0
        for f, e in zip(files, empty):
            f["empty"] = e
            if e:
                f["dir"] = not (empty_file[k] if k < len(empty_file) else False)
                k += 1
            if f["attr"] is not None and f["attr"] & 0x10:
                f["dir"] = True
        return files

    def extract(self, dest):
        dest = Path(dest)
        written = []
        with open(str(self.path), "rb") as fh:
            sig = fh.read(32)
            if len(sig) < 32 or sig[:6] != self.SIGNATURE:
                raise SevenZipError("not a 7z archive")
            off, size, crc = struct.unpack("<QQI", sig[12:32])
            fh.seek(32 + off)
            header = fh.read(size)
            if len(header) != size or zlib.crc32(header) != crc:
                raise SevenZipError("the archive's header is damaged or cut short")
            r = _Bytes(header)
            kind = r.byte()
            while kind == 0x17:                              # a compressed header
                info = self._streams(r)
                out = bytearray()
                pos = 32 + info["pack_pos"]
                for f, ps in zip(info["folders"], info["pack_sizes"]):
                    self._decode(fh, pos, ps, f, out.extend)
                    pos += ps
                r = _Bytes(bytes(out))
                kind = r.byte()
            if kind != 0x01:
                raise SevenZipError("unexpected header type %d" % kind)
            info = {"folders": [], "pack_sizes": [], "pack_pos": 0, "streams": []}
            files = []
            while True:
                prop = r.byte()
                if prop == 0x00:
                    break
                if prop == 0x04:
                    info = self._streams(r)
                elif prop == 0x05:
                    files = self._files(r)
                else:
                    raise SevenZipError("unexpected property %d in the header" % prop)
            for f in files:
                f["target"] = safe_member_path(dest, f["name"]) if f["name"] else None
            sized = iter([f for f in files if not f["empty"]])
            streams = iter(info["streams"])
            pos = 32 + info["pack_pos"]
            for folder, ps in zip(info["folders"], info["pack_sizes"]):
                pending, got = [], 0
                while got < self._size(folder):
                    size, crc = next(streams)
                    pending.append([next(sized), size, crc])
                    got += size
                writer = _StreamWriter(pending, written)
                self._decode(fh, pos, ps, folder, writer.write)
                pos += ps
                writer.finish()
            for f in files:
                if f["empty"] and f["target"] is not None:
                    if f["dir"]:
                        f["target"].mkdir(parents=True, exist_ok=True)
                    else:
                        f["target"].parent.mkdir(parents=True, exist_ok=True)
                        open(str(f["target"]), "wb").close()
                        written.append(f)
        for f in written:
            if f["attr"] is not None and f["attr"] & 0x8000 and not WINDOWS:
                os.chmod(str(f["target"]), (f["attr"] >> 16) & 0o7777)   # 7-Zip's unix mode
        return [f["target"] for f in written]


# ---------------------------------------------------------------------------
# radiant: the gamepack, the Build menu and starting the editor
# ---------------------------------------------------------------------------

def nrc_version(layout):
    def read(name, default):
        try:
            return re.match(r"\d+", (layout["app"] / name).read_text()).group(0)
        except (OSError, AttributeError):
            return default
    return "1.%s.%s" % (read("RADIANT_MAJOR", "6"), read("RADIANT_MINOR", "0"))


def nrc_settings_dir(layout):
    """Radiant's per-game settings folder: <app>/settings/ when it exists
    (portable; the Windows release zip ships one), else ~/.netradiant/ or
    %APPDATA%/NetRadiantSettings/ (radiant/environment.cpp portable_app_setup,
    environment_init), then 1.<major>.<minor>/<gamefile>/ (radiant/main.cpp
    paths_init, preferences.cpp)."""
    app = layout["app"]
    if (app / "settings").is_dir():
        home = app / "settings"
    elif WINDOWS:
        home = Path(os.environ.get("APPDATA", "C:/")) / "NetRadiantSettings"
    else:
        home = Path.home() / ".netradiant"
    return home / nrc_version(layout) / GAMEFILE


def build_menu_var():
    """The Build menu's [peacemap] variable: this Python and this script.
    os.path.abspath keeps a virtualenv's python a virtualenv's python."""
    python = os.path.abspath(sys.executable)
    script = str(Path(__file__).resolve())
    for p in (python, script):
        bad = [c for c in '"[]' + ("%" if WINDOWS else "") if c in p]
        if bad:
            # Radiant has no escape for [ ] in a build command, and cmd.exe
            # expands % in qe3bsp.bat (radiant/build.cpp, qe3.cpp)
            raise EnvError("the path %s holds %s, which Radiant's Build menu cannot pass on: move it"
                           % (p, " ".join(bad)))
    return python, script


def windowless_python(python):
    """pythonw.exe beside python.exe on Windows, or None: a window program,
    which Radiant's Build menu starts with no console window
    (mapping/radiant/no_window.pyw says why)."""
    if not WINDOWS:
        return None
    p = Path(python)
    for name in (re.sub(r"(?i)^python", "pythonw", p.name), "pythonw.exe"):
        w = p.with_name(name)
        if w != p and w.is_file():
            return str(w)
    return None


def render_build_menu():
    """The Build menu from its template, and its [peacemap] variable: this
    Python on this script, through no_window.pyw with pythonw.exe where there
    is one (Windows), so a build opens no console window."""
    template = GAMEPACK / GAMEFILE / "default_build_menu.xml.in"
    text = template.read_text(encoding="utf-8")
    python, script = build_menu_var()
    var = '"%s" -u "%s"' % (python, script)
    pythonw, quiet = windowless_python(python), GAMEPACK.parent / "no_window.pyw"
    if pythonw and quiet.is_file():
        var = '"%s" "%s" "%s" "%s"' % (pythonw, quiet.resolve(), python, script)
    text = text.replace("@PEACEMAP_COMMAND@", xml_escape(var))
    if "@PEACEMAP_COMMAND@" in text or "[peacemap]" not in text:
        raise EnvError("could not make Radiant's Build menu from %s" % template)
    return text, var


def mirror_tree(src, dst, skip=lambda p: False, keep=()):
    dst.mkdir(parents=True, exist_ok=True)
    wanted = set()
    for p in sorted(src.rglob("*")):
        rel = p.relative_to(src)
        if p.is_dir() or skip(p):
            continue
        wanted.add(rel.as_posix())
        (dst / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(str(p), str(dst / rel))
    for p in sorted(dst.rglob("*"), reverse=True):
        rel = p.relative_to(dst).as_posix()
        if p.is_file() and rel not in wanted and rel not in keep:
            p.unlink()
        elif p.is_dir() and not any(p.iterdir()):
            p.rmdir()


def install_gamepack(layout):
    games = layout["app"] / "gamepacks" / "games"
    if not games.is_dir():
        raise EnvError("the editor in %s is not a complete NetRadiant-custom (it has no gamepacks folder) - run "
                       "peace setup, which gets the editor again" % layout["app"])
    if not os.access(str(games), os.W_OK):
        raise EnvError("the tool cannot add Peace's settings to the editor in %s (that folder cannot be written "
                       "to) - run peace setup, which gets a copy of the editor the tool can use" % games)
    shutil.copy2(str(GAMEPACK / "games" / GAMEFILE), str(games / GAMEFILE))
    packdir = layout["app"] / "gamepacks" / GAMEFILE
    mirror_tree(GAMEPACK / GAMEFILE, packdir, skip=lambda p: p.name.endswith(".in"),
                keep=("default_build_menu.xml",))
    menu, var = render_build_menu()
    (packdir / "default_build_menu.xml").write_text(menu, encoding="utf-8")
    note("Radiant has Peace's settings, entities and Build menu.")
    refresh_menu_copies(layout, var)


def refresh_menu_copies(layout, var):
    """Build > Customize saves the menu as <settings>/peace.game/build_menu.xml
    (or the file the BuildMenu preference names), which Radiant then prefers
    to the gamepack's default (radiant/build.cpp LoadBuildMenu). Point its
    [peacemap] variable at this Python and this script again, keeping the
    rest of the mapper's changes."""
    settings = nrc_settings_dir(layout)
    copies = [settings / "build_menu.xml"]
    pref = settings / "local.pref"
    if pref.is_file():
        m = re.search(r'<epair name="BuildMenu">([^<]*)</epair>', pref.read_text(encoding="utf-8", errors="replace"))
        if m and m.group(1).strip():
            p = Path(xml_unescape(m.group(1).strip()))
            copies.append(p if p.is_absolute() else settings / p)
    wanted = xml_escape(var, {'"': "&quot;"})
    for copy in dict.fromkeys(copies):
        if not copy.is_file():
            continue
        text = copy.read_text(encoding="utf-8", errors="replace")
        m = re.search(r'(<var name="peacemap">)(.*?)(</var>)', text, re.S)
        if not m:
            warn("Radiant uses your own Build menu, %s, instead of Peace's, and it cannot run the map tool: "
                 "delete that file to get Peace's menu back" % copy)
            continue
        if xml_unescape(m.group(2)) == var:
            continue
        kept = backup_copy(copy)                # the mapper's own menu: kept before it is changed
        copy.write_text(text[:m.start(2)] + wanted + text[m.end(2):], encoding="utf-8")
        note("Your own Build menu, %s, now runs this copy of the map tool (the menu as it was is kept as %s)."
             % (copy, shown(kept)))


def xml_unescape(s):
    return (s.replace("&quot;", '"').replace("&apos;", "'").replace("&lt;", "<")
             .replace("&gt;", ">").replace("&amp;", "&"))


def cmd_radiant(args):
    layout, _ = resolve_nrc()
    stage(quiet=True)
    install_gamepack(layout)
    cmd = [str(layout["launcher"]),
           # radiant/preferences.cpp Preferences_Load: "-global-<pref> <value>" sets a
           # global preference and "-<gamefile>-<pref> <value>" a per-game one
           "-global-gamefile", GAMEFILE, "-global-gamePrompt", "false",
           "-%s-EnginePath" % GAMEFILE, STAGE.resolve().as_posix() + "/",
           # the stage holds no game: "Run Engine After Compile" stays off
           "-%s-BuildRunGame" % GAMEFILE, "false"]
    if args.map:
        mp = Path(args.map).expanduser().resolve()
        if not mp.is_file():
            raise EnvError("there is no map %s - check the name and the folder" % mp)
        if mp.suffix.lower() != ".map":
            # Radiant opens only a .map given on its command line (environment.cpp cmdMap)
            raise EnvError("%s is not a map Radiant can open - give the map's file (NAME.map)" % mp)
        cmd.append(str(mp))
    note("Opening %s in Radiant ..." % (Path(args.map).name if args.map else "Radiant"))
    # what Radiant prints goes to a file, not over the tool's own lines
    log_path = STAGE / "radiant.log"
    kw = {"cwd": str(layout["app"]), "stdin": subprocess.DEVNULL, "stderr": subprocess.STDOUT}
    if WINDOWS:
        kw["creationflags"] = getattr(subprocess, "DETACHED_PROCESS", 0x8)
    else:
        kw["start_new_session"] = True
    with open(str(log_path), "wb") as log:
        p = subprocess.Popen(cmd, stdout=log, **kw)
    try:
        code = p.wait(3)
    except subprocess.TimeoutExpired:
        note("Radiant is open. Its Build menu plays, checks and builds the map (save first).")
        return 0
    try:
        for line in log_path.read_text(encoding="utf-8", errors="replace").splitlines()[-15:]:
            say("  | " + line)
    except OSError:
        pass
    raise EnvError("Radiant closed as soon as it started (exit code %d; its last lines are above, all of them in "
                   "%s) - %s" % (code, shown(log_path), "run peace setup, which gets the editor again"
                                 if WINDOWS or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
                                 else "there is no screen here: open it from your own desktop"))


# ---------------------------------------------------------------------------
# Reading maps: .map/.reg source and .bsp
# ---------------------------------------------------------------------------

class Entity:
    def __init__(self, num):
        self.num = num              # Radiant's number when self.radiant
        self.bsp_num = num
        self.radiant = True
        self.pairs = []
        self.prims = []             # [{"kind": "brush"|"patch", "shaders": [...], "num": n}]
        self.points = []
        self.model = None           # BSP inline model index
        self.bounds = None

    def get(self, key, default=None):
        """G_SpawnString's value: the first pair, any case (g_spawn.c:26-42)."""
        k = key.lower()
        for kk, v in self.pairs:
            if kk.lower() == k:
                return v
        return default

    def field(self, key, default=None):
        """A G_ParseField value (classname, origin, target, ...): every pair is
        parsed in order, so the last one wins (g_spawn.c:398-409)."""
        k = key.lower()
        found = default
        for kk, v in self.pairs:
            if kk.lower() == k:
                found = v
        return found

    @property
    def classname(self):
        return self.field("classname", "") or ""

    def origin(self):
        v = self.field("origin")
        if v is None:
            return None
        try:
            parts = [float(x) for x in v.split()[:3]]
        except ValueError:
            return None
        return tuple(parts + [0.0] * (3 - len(parts)))

    def where(self):
        o = self.origin()
        if o is not None:
            return o
        if self.num == 0:
            return (0.0, 0.0, 0.0)
        if self.bounds:
            lo, hi = self.bounds
            return tuple((a + b) / 2 for a, b in zip(lo, hi))
        if self.points:
            return tuple(sum(p[i] for p in self.points) / len(self.points) for i in range(3))
        return (0.0, 0.0, 0.0)

    def spawnflags(self):
        try:
            return int(float(self.field("spawnflags", "0")))
        except ValueError:
            return 0

    @staticmethod
    def only(ent, key):
        """A copy of ent holding only its key pairs (which key does what)."""
        e = Entity(ent.num)
        e.pairs = [(k, v) for k, v in ent.pairs if k.lower() == key.lower()]
        return e


def tokens(text):
    """q3map2's script tokens (common/scriplib.cpp GetToken): whitespace
    separated, "quoted" strings, // and /* */ comments. Yields (token, quoted)."""
    i, n = 0, len(text)
    while i < n:
        c = text[i]
        if c in " \t\r\n":
            i += 1
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j + 1
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            i = n if j < 0 else j + 2
        elif c == '"':
            j = text.find('"', i + 1)
            if j < 0:
                raise ValueError("a quote is never closed")
            yield text[i + 1:j], True
            i = j + 1
        else:
            j = i
            while j < n and text[j] not in " \t\r\n":
                j += 1
            yield text[i:j], False
            i = j


class MapReadError(Exception):
    pass


def read_map(path):
    """A .map (or .reg) source: entities in file order, numbered as Radiant
    numbers them (worldspawn 0), each primitive (brush or patch) numbered
    within its entity as Radiant's Find brush does (map.cpp SelectBrush).
    Shaders are q3map2's names: "textures/" + the face's name (map.cpp)."""
    try:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError as e:
        raise EnvError("the map %s cannot be read (%s) - close what has it open, or check the name" % (path, e))
    toks = list(tokens(text))
    pos = [0]

    def nxt():
        if pos[0] >= len(toks):
            raise MapReadError("the file ends inside an entity")
        pos[0] += 1
        return toks[pos[0] - 1]

    def peek():
        return toks[pos[0]][0] if pos[0] < len(toks) else None

    def group():
        # ( ... ) with groups nested in it: a list of numbers and sub-lists
        out = []
        stack = [out]
        nxt()                                   # the (
        while True:
            t, _ = nxt()
            if t == "(":
                inner = []
                stack[-1].append(inner)
                stack.append(inner)
            elif t == ")":
                stack.pop()
                if not stack:
                    return out
            else:
                try:
                    stack[-1].append(float(t))
                except ValueError:
                    pass

    def leaves(g):
        # the innermost groups: a patch's control points ( x y z s t )
        subs = [x for x in g if isinstance(x, list)]
        if not subs:
            return [g]
        return [leaf for s in subs for leaf in leaves(s)]

    def shader_name(t):
        # q3map2 puts "textures/" before every face's and patch's shader name,
        # one already starting with it included (map.cpp ParseRawBrush,
        # patch.cpp ParsePatch): "textures/x" in a .map is textures/textures/x
        return "textures/" + t.replace("\\", "/")

    def faces(ent, prim):
        while peek() != "}":
            if peek() is None:
                raise MapReadError("the file ends inside a brush")
            pts = []
            while peek() == "(":
                g = group()
                if len(g) >= 3 and not any(isinstance(x, list) for x in g):
                    pts.append(tuple(g[:3]))
            t, _ = nxt()
            prim["shaders"].append(shader_name(t))
            ent.points.extend(pts[:3])
            while peek() not in ("(", "}", None):
                nxt()

    ents = []
    while peek() is not None:
        t, q = nxt()
        if t != "{" or q:
            raise MapReadError("found %r where an entity's { belongs" % t)
        ent = Entity(len(ents))
        while True:
            t, q = nxt()
            if t == "}" and not q:
                break
            if t == "{" and not q:
                prim = {"kind": "brush", "shaders": [], "num": len(ent.prims)}
                head = peek()
                if head in ("brushDef", "brushDef3"):
                    nxt()
                    if nxt()[0] != "{":
                        raise MapReadError("brushDef without {")
                    faces(ent, prim)
                    nxt()
                    if nxt()[0] != "}":
                        raise MapReadError("brushDef not closed")
                elif head and head.startswith("patchDef"):
                    nxt()
                    if nxt()[0] != "{":
                        raise MapReadError("patchDef without {")
                    prim["kind"] = "patch"
                    prim["shaders"].append(shader_name(nxt()[0]))
                    # ( width height contents flags value ), then the
                    # control points ( ( x y z s t ) ... ) ... )
                    size_seen = False
                    while peek() != "}":
                        if peek() is None:
                            raise MapReadError("the file ends inside a patch")
                        if peek() == "(":
                            g = group()
                            if not size_seen:
                                size_seen = True
                                continue
                            for leaf in leaves(g):
                                if len(leaf) >= 3:
                                    ent.points.append(tuple(leaf[:3]))
                        else:
                            nxt()
                    nxt()
                    if nxt()[0] != "}":
                        raise MapReadError("patchDef not closed")
                else:
                    faces(ent, prim)
                    nxt()
                ent.prims.append(prim)
                continue
            key = t
            val, _ = nxt()
            ent.pairs.append((key, val))
        ents.append(ent)
    return ents


# code/qcommon/qfiles.h's lumps
BSP_LUMPS = {"entities": 0, "shaders": 1, "planes": 2, "nodes": 3, "leafs": 4, "models": 7, "brushes": 8,
             "brushsides": 9, "fogs": 12, "surfaces": 13, "lightmaps": 14, "lightgrid": 15, "visibility": 16}


def bsp_lumps(path):
    """The 17 lumps of an IBSP 46 file (code/qcommon/qfiles.h), as bytes."""
    try:
        data = Path(path).read_bytes()
    except OSError as e:
        raise EnvError("the built map %s cannot be read (%s) - build the map again" % (path, e))
    if len(data) < 8 + 17 * 8 or data[:4] != b"IBSP" or struct.unpack_from("<i", data, 4)[0] != 46:
        raise EnvError("%s is not a built map the game can load (or it is damaged) - build the map again" % path)
    lumps = []
    for i in range(17):
        ofs, ln = struct.unpack_from("<ii", data, 8 + i * 8)
        if ofs < 0 or ln < 0 or ofs + ln > len(data):
            raise EnvError("the built map %s is cut short (part %d runs past its end) - build the map again"
                           % (path, i))
        lumps.append(data[ofs:ofs + ln])
    return lumps


def bsp_leaked(path):
    """Whether the compile that wrote this BSP found the map leaking.

    q3map2 writes a BSP after a leak too, with no portal file, so no vis can
    follow (bsp.cpp ProcessWorldModel). It marks opaque the leaves inside
    structural brushes and every leaf the flood from the entities does not
    reach, which in a sealed map is all of the void outside; an opaque leaf
    gets cluster -1 (portals.cpp FloodEntities, FillOutside_r; NumberClusters).
    After a leak the flood reached the void, so the void keeps clusters: a
    point beyond the world's bounds lies in a leaf with a cluster >= 0.
    A BSP with no opaque leaf at all cannot show this (dev/tools/
    build_*_map.py write one cluster for everything); for those, a <name>.lin
    beside it and not newer does (q3map2 deletes the .lin as each compile
    starts and writes one only on a leak, just before the BSP: bsp.cpp
    BSPMain, leakfile.cpp)."""
    lumps = bsp_lumps(path)

    def records(name, size, fmt):
        b = lumps[BSP_LUMPS[name]]
        return [struct.unpack_from(fmt, b, i) for i in range(0, len(b) - size + 1, size)]

    planes = records("planes", 16, "<4f")          # dplane_t: normal[3], dist
    nodes = records("nodes", 36, "<3i")            # dnode_t: planeNum, children[2], ...
    leafs = records("leafs", 48, "<i")             # dleaf_t: cluster, ...
    models = records("models", 40, "<6f")          # dmodel_t: mins[3], maxs[3], ...
    if any(c < 0 for (c,) in leafs):
        if not (nodes and models):
            return False

        def cluster(p):
            i = 0
            for _ in range(len(nodes) + 1):
                if i < 0:
                    leaf = -1 - i
                    return leafs[leaf][0] if leaf < len(leafs) else -1
                if i >= len(nodes) or not 0 <= nodes[i][0] < len(planes):
                    return -1                              # a broken tree: say nothing
                nx, ny, nz, dist = planes[nodes[i][0]]
                i = nodes[i][1] if nx * p[0] + ny * p[1] + nz * p[2] - dist >= 0 else nodes[i][2]
            return -1
        lo, hi = models[0][:3], models[0][3:]
        corners = [(x, y, z) for x in (lo[0] - 64, hi[0] + 64) for y in (lo[1] - 64, hi[1] + 64)
                   for z in (lo[2] - 64, hi[2] + 64)]
        return any(cluster(c) >= 0 for c in corners)
    lin = Path(path).with_suffix(".lin")
    return lin.is_file() and lin.stat().st_mtime <= Path(path).stat().st_mtime


def bsp_vis_light(path):
    """(vis, light): whether q3map2's -vis and -light stages ran on a BSP.
    The BSP stage writes no visibility, lightmaps or light grid; -vis writes
    the visibility lump and -light the light grid, and lightmaps unless every
    surface is vertex lit (vis.cpp, light.cpp)."""
    lumps = bsp_lumps(path)
    return (len(lumps[BSP_LUMPS["visibility"]]) > 0,
            len(lumps[BSP_LUMPS["lightmaps"]]) > 0 or len(lumps[BSP_LUMPS["lightgrid"]]) > 0)


def leak_image_path(mapfile):
    """<map>_leak.png beside the map, or in mapping/src for a map among the
    game's own files (assets/baseq3), as the balance review's pictures."""
    p = Path(mapfile).resolve()
    try:
        p.relative_to(ASSETS.resolve())
        return SOURCE_MAPS / (p.stem + "_leak.png")
    except ValueError:
        return p.with_name(p.stem + "_leak.png")


def read_lin(path):
    """A leak's line as q3map2 writes it to <map>.lin: one "x y z" a line,
    from just outside the map to the entity the outside reaches
    (leakfile.cpp LeakFile: the centres of the portals it passes, from the
    outside in, then the entity's origin)."""
    pts = []
    try:
        text = Path(path).read_text(encoding="utf-8", errors="replace")
    except OSError:
        return pts
    for line in text.splitlines():
        v = line.split()
        if len(v) >= 3:
            try:
                pts.append(tuple(float(c) for c in v[:3]))
            except ValueError:
                pass
    return pts


def box_entry(p0, p1, lo, hi):
    """Where the segment p0-p1 first comes into the box lo-hi: (t along the
    segment, axis, -1 for the box's low side or 1 for its high side), with
    axis None when p0 is inside already; None when it never does."""
    t0, t1, axis, side = 0.0, 1.0, None, None
    for a in range(3):
        d = p1[a] - p0[a]
        if abs(d) < 1e-9:
            if p0[a] < lo[a] or p0[a] > hi[a]:
                return None
            continue
        ta, tb, sa, sb = (lo[a] - p0[a]) / d, (hi[a] - p0[a]) / d, -1, 1
        if ta > tb:
            ta, tb, sa, sb = tb, ta, sb, sa
        if ta > t0:
            t0, axis, side = ta, a, sa
        t1 = min(t1, tb)
        if t0 > t1:
            return None
    return t0, axis, side


# which side of the map a line comes in through, as the mapper sees it in
# Radiant's top view (x to the right, y up)
LEAK_SIDES = {(0, -1): "the left-hand side of the top view", (0, 1): "the right-hand side of the top view",
              (1, -1): "the bottom of the top view", (1, 1): "the top of the top view",
              (2, -1): "the floor, from underneath", (2, 1): "the ceiling or sky, from above"}


class Leak:
    """What a leak's line says about the map: the line (from outside the map
    to the entity the outside reaches), that entity, and where the line
    first comes in through the box around all the map's brushes and on
    which side: for a map whose outside walls are that box, where the gap
    is. outside: the entity itself is outside that box."""

    def __init__(self, lin, mapfile):
        self.points = read_lin(lin)
        self.mapfile = Path(mapfile)
        self.entity = None
        self.gap = self.side = None
        self.outside = False
        self.brushes = []
        if not self.points:
            return
        try:
            ents = read_map(mapfile)
        except (EnvError, MapReadError, ValueError):
            ents = []
        end, best = self.points[-1], None
        for e in ents[1:]:
            o = e.origin()
            if o is None:
                continue
            d = sum((a - b) ** 2 for a, b in zip(o, end))
            if best is None or d < best:
                best, self.entity = d, e
        if best is not None and best > 16 * 16:
            self.entity = None                       # the map changed since: name no entity
        try:
            text = Path(mapfile).read_text(encoding="utf-8", errors="replace")
            self.brushes = generators()[1].read_map_plan(text)[0]
        except (OSError, ValueError, IndexError, ImportError):
            self.brushes = []
        if not self.brushes:
            return
        lo = tuple(min(b.mins[a] for b in self.brushes) for a in range(3))
        hi = tuple(max(b.maxs[a] for b in self.brushes) for a in range(3))
        self.outside = not all(lo[a] <= end[a] <= hi[a] for a in range(3))
        prev = self.points[0]
        for p in [prev] + self.points[1:]:
            hit = box_entry(prev, p, lo, hi)
            if hit:
                t, axis, side = hit
                self.gap = tuple(prev[a] + (p[a] - prev[a]) * t for a in range(3))
                self.side = LEAK_SIDES.get((axis, side)) if axis is not None else None
                break
            prev = p

    def entity_text(self):
        if self.entity is None:
            return "an entity"
        e = self.entity
        return "the %s (entity %d)" % (messages.entity_name(e.classname), e.num) if e.classname in \
            messages.ENTITY_NAMES else "the entity %s (entity %d)" % (e.classname or "without a classname", e.num)

    def where(self):
        if self.entity is None:
            return Where(point=self.points[-1] if self.points else None)
        return entity_where(self.entity)

    def to_json(self, picture):
        return {"line": [list(p) for p in self.points], "picture": str(picture) if picture else None,
                "start": list(self.points[0]) if self.points else None,
                "gap": list(self.gap) if self.gap else None, "side": self.side,
                "entity": self.entity.num if self.entity is not None else None, "outside": self.outside}

    def picture(self):
        """The map from above, as Radiant's top view shows it (x to the
        right, y up): its brushes, the leak's line in red from where it
        starts outside to the entity, and the gap marked. PNG bytes."""
        pts = self.points
        boxes = [(b.mins, b.maxs) for b in self.brushes]
        xs = [c for lo, hi in boxes for c in (lo[0], hi[0])] + [p[0] for p in pts]
        ys = [c for lo, hi in boxes for c in (lo[1], hi[1])] + [p[1] for p in pts]
        minx, maxx, miny, maxy = min(xs) - 32, max(xs) + 32, min(ys) - 32, max(ys) + 32
        scale = min(900.0 / max(1.0, maxx - minx), 620.0 / max(1.0, maxy - miny), 2.0)
        top, margin = 46, 12
        w = int((maxx - minx) * scale) + 2 * margin
        h = int((maxy - miny) * scale) + top + margin
        w = max(w, 560)
        pic = Picture(w, h, (20, 22, 28))

        def px(x, y):
            return int(round(margin + (x - minx) * scale)), int(round(top + (maxy - y) * scale))
        walls = [(lo, hi) for lo, hi in boxes if hi[2] - lo[2] >= min(hi[0] - lo[0], hi[1] - lo[1])]
        floors = [(lo, hi) for lo, hi in boxes if (lo, hi) not in walls]
        for group, colour in ((floors, (58, 62, 70)), (walls, (176, 174, 162))):
            for lo, hi in sorted(group, key=lambda b: -(b[1][0] - b[0][0]) * (b[1][1] - b[0][1])):
                x0, y1 = px(lo[0], lo[1])
                x1, y0 = px(hi[0], hi[1])
                pic.rect(x0, y0, max(x1, x0 + 1), max(y1, y0 + 1), colour)
        red, yellow, white = (236, 44, 40), (255, 210, 0), (240, 240, 240)

        def label(x, y, gap, text, colour, dy=0):
            """A label beside a mark, on its left where the right has no room;
            dy moves it up (negative) or down."""
            width = 6 * len(text)
            left = x + gap + width > w - 2
            pic.text(x - gap - width if left else x + gap, y - 3 + dy, text, colour, outline=(0, 0, 0))
        for a, b in zip(pts, pts[1:]):
            pic.line(*(px(a[0], a[1]) + px(b[0], b[1])), red, 1)
        sx, sy = px(pts[0][0], pts[0][1])
        pic.circle(sx, sy, 7, white)
        pic.circle(sx, sy, 8, white)
        # the line usually starts just outside the gap: their labels then go
        # above and below the marks, the start's on the side away from the gap
        start_dy = gap_dy = 0
        if self.gap:
            gx, gy = px(self.gap[0], self.gap[1])
            if abs(gx - sx) < 120 and abs(gy - sy) < 24:
                start_dy, gap_dy = (-10, 10) if sy <= gy else (10, -10)
        label(sx, sy, 11, "START (OUTSIDE)", white, start_dy)
        if self.gap:
            for r in (9, 10, 11):
                pic.circle(gx, gy, r, yellow)
            label(gx, gy, 14, "GAP", yellow, gap_dy)
        ex, ey = px(pts[-1][0], pts[-1][1])
        pic.dot(ex, ey, 4, red)
        label(ex, ey, 9, "ENTITY %d" % self.entity.num if self.entity is not None else "ENTITY", red)
        pic.text(margin, 10, "THE LEAK IN %s" % self.mapfile.stem.upper(), white, 2)
        pic.text(margin, 30, "SEEN FROM ABOVE, AS RADIANT'S TOP VIEW. RED: FROM OUTSIDE THE MAP TO THE ENTITY.",
                 (170, 174, 180))
        return pic.png()


def leak_problem(bsp, owner=None, sent=False):
    """The problem of a built map whose build leaked, or None: the gap
    found from its .lin (a line in Radiant, a picture, where it comes in),
    or, with no line, how to get one. owner: the map the mapper edits, when
    the build was made from a copy of it (check's): its line and picture are
    put beside it. sent: q3map2's own line went to Radiant already."""
    bsp = Path(bsp)
    if not bsp_leaked(bsp):
        return None
    owner = Path(owner) if owner else bsp.with_suffix(".map")
    lin = bsp.with_suffix(".lin")
    if lin.is_file() and owner.is_file():
        if lin.resolve() != owner.with_suffix(".lin").resolve():
            try:
                shutil.copy2(str(lin), str(owner.with_suffix(".lin")))   # for Radiant's File, Pointfile
            except OSError:
                pass
        return leak_problem_from_line(lin, owner, sent)
    ents = read_bsp(bsp)["entities"]
    if ents and any(ents[0].get(k, "0") not in ("0", "") for k in ("_ignoreleaks", "ignoreleaks")):
        # q3map2 then neither says so nor writes the .lin (leakfile.cpp)
        return Problem("leak-ignored", Where(text="the map %s" % owner.name))
    return Problem("leak-earlier", Where(text="the built map %s" % shown(bsp)))


def leak_problem_from_line(lin, mapfile, sent=False):
    """The leak problem from a .lin and the .map it was built from, with its
    picture written beside the map."""
    leak = Leak(lin, mapfile)
    if not leak.points:
        return Problem("leak-earlier", Where(text="the map %s" % Path(mapfile).name))
    image = leak_image_path(mapfile)
    try:
        image.parent.mkdir(parents=True, exist_ok=True)
        image.write_bytes(leak.picture())
        picture = image
    except (OSError, ValueError, ZeroDivisionError):
        picture = None
    fields = {"entity": leak.entity_text(), "start": " (at %s)" % messages.plain_point(leak.points[0]),
              "pictured": ", and the picture %s shows it from above" % shown(picture) if picture else "",
              "gap": " (about at %s, coming in through %s)" % (messages.plain_point(leak.gap), leak.side)
              if leak.gap and leak.side else " (about at %s)" % messages.plain_point(leak.gap) if leak.gap else ""}
    p = Problem("leak-entity-outside" if leak.outside else "leak", leak.where(),
                {"leak": leak.to_json(picture)}, **fields)
    p.line = None if sent else leak.points
    return p


def clear_leak(mapfile):
    """After a build that did not leak: the old leak's picture goes, so it is
    never taken for the map as it is now (the .lin q3map2 removed itself)."""
    for p in (leak_image_path(mapfile), Path(mapfile).with_suffix(".lin")):
        try:
            if p.is_file():
                p.unlink()
        except OSError:
            pass


def read_bsp(path):
    """An IBSP 46 file (code/qcommon/qfiles.h): its entities, and which
    shaders each inline model's surfaces, brushes and brush sides use (model
    0 is worldspawn's; model *N belongs to the entity whose "model" is *N)."""
    lumps = bsp_lumps(path)

    def records(name, size):
        b = lumps[BSP_LUMPS[name]]
        return [b[i:i + size] for i in range(0, len(b) - size + 1, size)]

    def cstr(b):
        return b.split(b"\0", 1)[0].decode("latin-1")

    text = lumps[0].split(b"\0", 1)[0].decode("latin-1")
    ents = []
    try:
        toks = list(tokens(text))
    except ValueError as e:
        raise EnvError("the list of entities in the built map %s cannot be read (%s) - build the map again"
                       % (path, e))
    i = 0
    while i < len(toks):
        if toks[i][0] != "{":
            raise EnvError("the list of entities in the built map %s is damaged (%r where an entity should "
                           "start) - build the map again" % (path, toks[i][0]))
        ent = Entity(len(ents))
        i += 1
        while i < len(toks) and not (toks[i][0] == "}" and not toks[i][1]):
            if i + 1 >= len(toks):
                break
            ent.pairs.append((toks[i][0], toks[i + 1][0]))
            i += 2
        i += 1
        ents.append(ent)
    shaders = [cstr(r[:64]) for r in records("shaders", 72)]
    models = []
    for r in records("models", 40):
        mins = struct.unpack_from("<3f", r, 0)
        maxs = struct.unpack_from("<3f", r, 12)
        fs, ns, fb, nb = struct.unpack_from("<4i", r, 24)
        models.append({"bounds": (mins, maxs), "surfaces": (fs, ns), "brushes": (fb, nb), "shaders": {}})
    brushes = [struct.unpack_from("<3i", r) for r in records("brushes", 12)]
    sides = [struct.unpack_from("<2i", r) for r in records("brushsides", 8)]
    surfaces = [struct.unpack_from("<i", r)[0] for r in records("surfaces", 104)]

    def use(model, shader_index):
        if 0 <= shader_index < len(shaders):
            name = shaders[shader_index]
            model["shaders"][name] = model["shaders"].get(name, 0) + 1

    for m in models:
        fs, ns = m["surfaces"]
        for s in surfaces[fs:fs + ns]:
            use(m, s)
        fb, nb = m["brushes"]
        for first, count, shader in brushes[fb:fb + nb]:
            use(m, shader)
            for _, sh in sides[first:first + count]:
                use(m, sh)
    fogs = [cstr(r[:64]) for r in records("fogs", 72)]
    for ent in ents:
        mv = ent.field("model", "")
        if ent.num == 0:
            ent.model = 0
        elif mv.startswith("*"):
            try:
                ent.model = int(mv[1:])
            except ValueError:
                ent.model = None
        if ent.model is not None and 0 <= ent.model < len(models):
            ent.bounds = models[ent.model]["bounds"]
    return {"entities": ents, "shaders": shaders, "models": models, "fogs": fogs}


# What q3map2 -game quake3 leaves out of the BSP's entities: func_group and
# group_info (map.cpp ParseMapEntity, unless -nocollapsegroups), light*
# (writebsp.cpp SetLightStyles, unless -keeplights), misc_model (unless
# -keepmodels), _decal and _skybox (bspfile_abstract.cpp UnparseEntities).
# The same rule as mapping/check/mapcheck.c's --map.
def dropped_by_q3map2(classname, keep_lights, keep_models, keep_groups):
    c = classname.lower()
    if not keep_groups and c in ("func_group", "group_info"):
        return True
    if not keep_lights and c.startswith("light"):
        return True
    if not keep_models and c == "misc_model":
        return True
    return c in ("_decal", "_skybox")


def number_like_radiant(bsp_ents, map_ents):
    """Labels a BSP's entities with the .map's numbers when what q3map2 keeps
    of the .map matches the BSP one for one; returns whether it did."""
    if not bsp_ents:
        return False
    world = bsp_ents[0]
    keep_lights = world.get("_keepLights", "0") not in ("0", "")
    keep_models = world.get("_keepModels", "0") not in ("0", "")
    keep_groups = any(e.classname.lower() in ("func_group", "group_info") for e in bsp_ents)
    kept = [m for m in map_ents if m.num == 0 or
            not dropped_by_q3map2(m.classname, keep_lights, keep_models, keep_groups)]
    if len(kept) != len(bsp_ents):
        return False
    for b, m in zip(bsp_ents, kept):
        if b.classname.lower() != m.classname.lower():
            return False
        mo = m.origin()
        bo = b.origin()
        if mo is not None and (bo is None or max(abs(x - y) for x, y in zip(mo, bo)) > 0.5):
            return False
    for b, m in zip(bsp_ents, kept):
        b.num = m.num
        b.radiant = True
    return True


def load_entities(path):
    """Entities of a .map/.reg or a .bsp. A BSP's are numbered as Radiant
    numbers its .map when the .map beside it matches; else as in the BSP."""
    path = Path(path)
    ext = path.suffix.lower()
    if ext in (".map", ".reg"):
        try:
            return read_map(path), None, True
        except (MapReadError, ValueError) as e:
            raise EnvError("%s cannot be read as a map (%s) - open it in Radiant and save it again" % (path, e))
    if ext == ".bsp":
        bsp = read_bsp(path)
        ents = bsp["entities"]
        for e in ents:
            e.radiant = False
        mapfile = path.with_suffix(".map")
        matched = False
        if mapfile.is_file():
            try:
                matched = number_like_radiant(ents, read_map(mapfile))
            except (MapReadError, ValueError, EnvError):
                matched = False
        return ents, bsp, matched
    raise EnvError("%s is not a map - give the map's file (NAME.map) or its name" % path)


# ---------------------------------------------------------------------------
# What the game code says (read from the repo's sources)
# ---------------------------------------------------------------------------

_GAME_FACTS = None


def strip_c_comments(text):
    return re.sub(r"//[^\n]*", "", re.sub(r"/\*.*?\*/", "", text, flags=re.S))


def game_facts():
    """Classnames the game spawns and the world model of each item, read
    from code/game/g_spawn.c spawns[] (G_CallSpawn, g_spawn.c:269-296) and
    code/game/bg_misc.c bg_itemlist[] in the baseq3 build (#ifdef MISSIONPACK
    left out); hidden (dead) classes and their reasons from
    mapping/radiant/make_entities.py --json, which derives them from the same
    code."""
    global _GAME_FACTS
    if _GAME_FACTS is not None:
        return _GAME_FACTS
    facts = {"spawn": set(), "items": {}, "hidden": {}, "missionpack": set(), "status": {},
             "note": None}

    def baseq3_only(text):
        out, skip = [], []
        for line in text.splitlines():
            s = line.strip()
            if s.startswith("#ifdef MISSIONPACK"):
                skip.append(True)
                continue
            if s.startswith("#ifndef MISSIONPACK"):
                skip.append(False)
                continue
            if s.startswith("#if"):
                skip.append(None)
            elif s.startswith("#else") and skip:
                if skip[-1] is not None:
                    skip[-1] = not skip[-1]
                continue
            elif s.startswith("#endif") and skip:
                top = skip.pop()
                if top is not None:
                    continue
            if not any(skip):
                out.append(line)
        return "\n".join(out)

    try:
        spawn_c = baseq3_only((REPO / "code" / "game" / "g_spawn.c").read_text(encoding="utf-8", errors="replace"))
        block = spawn_c[spawn_c.index("spawns[] = {"):]
        block = block[:block.index("{NULL, 0}")]
        facts["spawn"] = set(re.findall(r'\{\s*"(\w+)"\s*,\s*SP_\w+\s*\}', strip_c_comments(block)))
        misc = baseq3_only((REPO / "code" / "game" / "bg_misc.c").read_text(encoding="utf-8", errors="replace"))
        items = strip_c_comments(misc[misc.index("bg_itemlist[] ="):])
        for m in re.finditer(r'\{\s*"(\w+)"\s*,\s*(?:"[^"]*"|NULL)\s*,\s*\{\s*(?:"([^"]*)"|NULL)', items):
            facts["items"][m.group(1)] = m.group(2)
    except (OSError, ValueError) as e:
        facts["note"] = ("the game's code cannot be read (%s), so the entities were checked against less than "
                         "usual" % e)
    try:
        r = subprocess.run([sys.executable, "-I", str(MAPPING / "radiant" / "make_entities.py"), "--json"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        data = json.loads(r.stdout.decode("utf-8"))
        facts["hidden"] = data.get("hidden", {})
        facts["missionpack"] = set(data.get("missionpack_only", []))
        facts["status"] = data.get("documented", {})
    except (OSError, ValueError, subprocess.SubprocessError) as e:
        facts["note"] = ("the list of the editor's entities could not be read (%s), so entities the game no longer "
                         "uses were not looked for" % e)
    _GAME_FACTS = facts
    return facts


# Classnames only q3map2 reads (they never reach the game)
COMPILE_ONLY = ("_decal", "_skybox", "group_info", "misc_model", "func_group")


def unused_reason(reason):
    """make_entities.py's reason a classname is dead in Peace (written for
    developers, with the code it comes from), in the mapper's words."""
    r = reason.lower()
    if r.startswith("quake 3 ammo"):
        return "it is Quake 3 ammo, which Peace's guns do not take"
    if "bot navigation" in r:
        return "it is a hint for bots, and Peace's maps have no bot navigation"
    if "action weapon" in r:
        return "it is equipment players carry, never an item to pick up"
    if "underbarrel" in r:
        return "it is the M16's underbarrel mode, not an item of its own"
    if "magazine size 0" in r:
        return "no player can pick it up"
    return "the game does not use it"


# ---------------------------------------------------------------------------
# lint
# ---------------------------------------------------------------------------

class AssetIndex:
    """Everything Peace ships under assets/baseq3: files (any case) and the
    shaders its scripts/*.shader define."""

    def __init__(self, root=ASSETS):
        self.root = root
        self.files = {}
        for p in root.rglob("*"):
            if p.is_file():
                rel = p.relative_to(root).as_posix()
                self.files[rel.lower()] = rel
        self.shaders = {}
        for script in sorted((root / "scripts").glob("*.shader")):
            depth = 0
            prev = None
            try:
                for t, q in tokens(script.read_text(encoding="utf-8", errors="replace")):
                    if t == "{" and not q:
                        if depth == 0 and prev:
                            self.shaders.setdefault(norm(prev), script.name)
                        depth += 1
                    elif t == "}" and not q:
                        depth = max(0, depth - 1)
                    prev = t if depth == 0 else None
            except ValueError:
                pass
        self.images = {}
        for script in sorted((root / "scripts").glob("*.shader")):
            for name, imgs in shader_images(script.read_text(encoding="utf-8", errors="replace")):
                self.images.setdefault(name, (script.name, imgs))

    def image(self, name):
        """Whether an image a shader stage names exists: the renderers try
        the name's own extension, then .tga/.jpg/.png (R_FindImageFile).
        Returns (found, other-case path)."""
        stem = norm(name)
        other = None
        for ext in IMAGE_EXTS:
            exact, oc = self.file(stem + ext)
            if exact:
                return True, None
            other = other or oc
        return False, other

    def file(self, rel):
        """(exact, other-case) path of rel in assets, or (None, None)."""
        rel = rel.replace("\\", "/").lstrip("/")
        actual = self.files.get(rel.lower())
        if actual is None:
            return None, None
        return (actual, None) if actual == rel else (None, actual)

    def shader(self, name):
        """Whether a shader name resolves: a script defines it, or an image
        of that name exists (the renderers and q3map2 make an implicit
        shader from the image: R_FindShader, q3map2 shaders.cpp)."""
        n = norm(name)
        if n in self.shaders:
            return "script", None
        for ext in IMAGE_EXTS:
            exact, other = self.file(n + ext)
            if exact:
                return "image", None
            if other:
                return None, other
        return None, None


def norm(name):
    n = name.replace("\\", "/").strip().lstrip("/").lower()
    for ext in IMAGE_EXTS:
        if n.endswith(ext):
            return n[:-len(ext)]
    return n


# Shader keywords that name images (the renderers' ParseStage and ParseSkyParms,
# q3map2's shaders.cpp): how many image arguments each takes
IMAGE_KEYWORDS = {"map": 1, "clampmap": 1, "qer_editorimage": 1, "q3map_lightimage": 1,
                  "q3map_normalimage": 1, "implicitmap": 1, "implicitmask": 1, "implicitblend": 1,
                  "animmap": "anim", "skyparms": "sky"}
SKY_SIDES = ("rt", "bk", "lf", "ft", "up", "dn")


def shader_images(text):
    """(shader name, [image names]) for each shader of a .shader script:
    the images its stages, editor image and sky name. $lightmap,
    $whiteimage and the like are the renderer's own; "-" is none (or, for
    implicit*, the shader's own name)."""
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    out = []
    depth, pending, cur = 0, None, None
    for raw in text.splitlines():
        toks = raw.split("//", 1)[0].replace('"', " ").split()
        i = 0
        while i < len(toks):
            t = toks[i]
            if t == "{":
                if depth == 0 and pending:
                    cur = (norm(pending), [])
                    out.append(cur)
                depth += 1
                i += 1
                continue
            if t == "}":
                depth = max(0, depth - 1)
                i += 1
                continue
            if depth == 0:
                pending = t
                i += 1
                continue
            args = []
            j = i + 1
            while j < len(toks) and toks[j] not in ("{", "}"):
                args.append(toks[j])
                j += 1
            kind = IMAGE_KEYWORDS.get(t.lower())
            if cur is not None and kind:
                if kind == "anim":
                    imgs = args[1:]                         # animMap <frequency> <image> ...
                elif kind == "sky":
                    imgs = []
                    for box in (args[0:1] + args[2:3]):     # skyparms <farbox> <height> <nearbox>
                        if box != "-":
                            imgs += ["%s_%s" % (box, s) for s in SKY_SIDES]
                else:
                    imgs = args[:1]
                cur[1].extend(n for n in imgs if n and n != "-" and not n.startswith(("$", "*")))
            i = j
    return out


def model_shaders(path):
    """The material names inside an MD3 or IQM (what q3map2 bakes a
    misc_model's surfaces with), or None for formats not read here."""
    try:
        data = path.read_bytes()
    except OSError:
        return None
    names = []
    if data[:4] == b"IDP3":
        num_surfaces, = struct.unpack_from("<i", data, 84)
        ofs, = struct.unpack_from("<i", data, 100)
        for _ in range(max(0, min(num_surfaces, 1000))):
            if ofs + 108 > len(data):
                break
            num_shaders, = struct.unpack_from("<i", data, ofs + 76)
            ofs_shaders, = struct.unpack_from("<i", data, ofs + 92)
            ofs_end, = struct.unpack_from("<i", data, ofs + 104)
            for k in range(max(0, min(num_shaders, 256))):
                s = ofs + ofs_shaders + k * 68
                names.append(data[s:s + 64].split(b"\0", 1)[0].decode("latin-1"))
            if ofs_end <= 0:
                break
            ofs += ofs_end
        return [n for n in names if n]
    if data[:16] == b"INTERQUAKEMODEL\0":
        ofs_text, = struct.unpack_from("<I", data, 32)
        num_meshes, ofs_meshes = struct.unpack_from("<II", data, 36)
        for k in range(min(num_meshes, 4096)):
            material, = struct.unpack_from("<I", data, ofs_meshes + k * 24 + 4)
            s = ofs_text + material
            names.append(data[s:data.index(b"\0", s)].decode("latin-1"))
        return [n for n in names if n]
    return None


def lint(path, findings=None, assets=None, compiled=None):
    """Every shader, texture, model, sound and music file the map names must
    be in assets/baseq3: anything else is retail or missing. compiled: a BSP
    of this .map, whose shaders are linted too (fog hulls, metashaders and
    baked models exist only there; names the .map's own lines already
    reported are not repeated). Returns Findings."""
    path = Path(path)
    ents, bsp, _ = load_entities(path)
    assets = assets or AssetIndex()
    f = findings or Findings()
    facts = game_facts()
    images_done = set()
    shaders_seen = set()

    def shader_problem(ent, name, brushes=None, count=None, what='the texture "%s"'):
        """what: how the texture is named, with %s for its name."""
        shaders_seen.add(norm(name))
        found, other = assets.shader(name)
        thing = what % name
        if found == "script" and norm(name) not in images_done:
            images_done.add(norm(name))
            script, imgs = assets.images.get(norm(name), ("", []))
            missing, cased = [], []
            for img in dict.fromkeys(imgs):
                ok, oc = assets.image(img)
                if oc:
                    cased.append("%s (the file is %s)" % (img, oc))
                elif not ok:
                    missing.append(img)
            if missing:
                f.add("texture-images-missing", ent, thing=thing, script=script, images=", ".join(missing))
            if cased:
                f.add("texture-images-case", ent, thing=thing, script=script, images=", ".join(cased))
        if found:
            return
        used = " (used %d times)" % count if count and count > 1 else ""
        if other:
            f.add("texture-case", ent, brushes=brushes, thing=thing, uses=used, other=other)
        else:
            f.add("texture-missing", ent, brushes=brushes, thing=thing, uses=used)

    def file_problem(ent, key, rel, kind, alternatives=()):
        candidates = [rel] + list(alternatives)
        for c in candidates:
            exact, other = assets.file(c)
            if exact:
                return
        for c in candidates:
            exact, other = assets.file(c)
            if other:
                f.add("file-case", ent, key=key, file=rel, other=other)
                return
        f.add("file-missing", ent, key=key, kind=kind, file=rel)

    def sound_alternatives(rel):
        stem, ext = os.path.splitext(rel)
        return [stem + e for e in SOUND_EXTS if e != ext.lower()]

    if bsp:
        # shaders the compiled surfaces, brushes and fogs use, by owning entity
        by_model = {e.model: e for e in ents if e.model is not None}
        for k, m in enumerate(bsp["models"]):
            owner = by_model.get(k, ents[0] if ents else None)
            for name, count in sorted(m["shaders"].items()):
                shader_problem(owner, name, count=count)
        for name in bsp["fogs"]:
            shader_problem(ents[0] if ents else None, name, what='the fog texture "%s"')
    for ent in ents:
        if not bsp:
            # brush and patch faces, grouped by shader
            uses = {}
            for prim in ent.prims:
                for s in prim["shaders"]:
                    uses.setdefault(s, [])
                    if not uses[s] or uses[s][-1] != prim["num"]:
                        uses[s].append(prim["num"])
            for name, prims in sorted(uses.items()):
                shader_problem(ent, name, brushes=prims)
        cls = ent.classname
        remaps = {}
        for k, v in ent.pairs:
            kl = k.lower()
            if kl.startswith("_remap") and ";" in v:
                frm, to = v.split(";", 1)
                remaps[norm(frm)] = to.strip()
                shader_problem(ent, to.strip(), what='the texture "%%s" its key "%s" names' % k.replace("%", "%%"))
            elif kl == "_celshader":
                # q3map2 always prefixes it (map.cpp: String64( "textures/", value ))
                shader_problem(ent, "textures/" + v, what='the texture "%s" its key "_celshader" names')
            elif kl == "targetshadernewname" and v:
                # the game's remap when the entity fires (g_spawn.c:111, g_utils.c:242-244): drawn
                # from whatever the game folder holds, a retail pak included
                shader_problem(ent, v, what='the texture "%s" its key "targetShaderNewName" names')
        model = ent.field("model")
        if model and not model.startswith("*"):
            file_problem(ent, "model", model, "model")
            exact, _ = assets.file(model)
            if exact and cls.lower() == "misc_model":
                inner = model_shaders(assets.root / exact)
                if inner is None:
                    f.add("model-textures-unchecked", ent, model=model)
                else:
                    for s in dict.fromkeys(inner):
                        if "*" in remaps:
                            continue
                        shader_problem(ent, remaps.get(norm(s), s), what='the texture "%s" inside its model')
        model2 = ent.field("model2")
        if model2:
            file_problem(ent, "model2", model2, "model")
        noise = ent.get("noise")
        if noise and not noise.startswith("*"):
            if cls.lower() == "target_speaker" and ".wav" not in noise:
                noise += ".wav"           # SP_target_speaker appends it (g_target.c:214-218)
            file_problem(ent, "noise", noise, "sound", sound_alternatives(noise))
        if ent.num == 0:
            music = ent.get("music")
            if music:
                for track in music.split():
                    file_problem(ent, "music", track, "music", sound_alternatives(track))
        world = facts["items"].get(cls)
        if world:
            exact, other = assets.file(world)
            if not exact:
                # the item's world model, bg_misc.c bg_itemlist
                f.add("retail-item", ent, model=world)
    if compiled is not None and not bsp:
        data = read_bsp(compiled)
        world_ent = ents[0] if ents else None
        for m in data["models"]:
            for name, count in sorted(m["shaders"].items()):
                if norm(name) not in shaders_seen:
                    shader_problem(world_ent, name, count=count, what='the texture "%s" (in the built map)')
        for name in data["fogs"]:
            if norm(name) not in shaders_seen:
                shader_problem(world_ent, name, what='the fog texture "%s" (in the built map)')
    return f


def cmd_lint(args):
    REPORT.begin(args.map, "lint")
    bsp_numbering_note(args.map)
    f = lint(args.map)
    return finish_step("its textures, models and sounds", f)


RUNNING = None      # the command main is running, as typed (args.command)


def old_verdict(command, errors, warnings):
    """The last line the older command names end with, word for word as
    before: .github/workflows/maps.yml looks for "timings: PASS", "audit:
    PASS (0 warnings)" and "test: PASS (0 warnings)". Said only when that
    older name is the command typed; the mapper's own commands (balance,
    play) end with their plain summary only."""
    if RUNNING != command:
        return
    if errors:
        say("%s: FAIL (%d errors, %d warnings)" % (command, errors, warnings), 3)
    else:
        say("%s: PASS (%d warnings)" % (command, warnings))


def review_part_end(command, summary, errors, warnings, args):
    """The last line of a part of the balance review (timings, audit), and
    its exit status. Under the older name it is a check, as it always was:
    red with problems, 1, and the old verdict line. As part of peace balance
    (args.optional) the review is optional: its findings are said (in a
    warning's colour in Radiant) and stop nothing, 0."""
    optional = getattr(args, "optional", False)
    say(summary, 1 if not errors else 2 if optional else 3)
    old_verdict(command, errors, warnings)
    return 0 if optional else (1 if errors else 0)


def counted(problems, notes):
    """'2 problems and 1 note', 'no problems (1 note)', 'no problems'"""
    def n(k, word):
        return "%d %s%s" % (k, word, "" if k == 1 else "s")
    if problems and notes:
        return "%s and %s" % (n(problems, "problem"), n(notes, "note"))
    if problems:
        return n(problems, "problem")
    return "no problems (%s)" % n(notes, "note") if notes else "no problems"


def finish_step(name, f, extra_errors=0, extra_warnings=0, summary=True):
    """name: what was looked at, for the summary line ("the textures")."""
    f.emit()
    errors = f.count("ERROR") + extra_errors
    warnings = f.count("WARN") + extra_warnings
    if summary:
        if errors:
            conclude("Checked %s: %s." % (name, counted(errors, warnings)), 3)
        else:
            conclude("Checked %s: %s." % (name, counted(0, warnings)))
    return 1 if errors else 0


# ---------------------------------------------------------------------------
# rules
# ---------------------------------------------------------------------------

def spawned_in(ent, gt):
    """Whether G_SpawnGEntityFromSpawnVars spawns the entity in game type gt
    (g_spawn.c:411-464): notsingle, notteam (GT_TEAM and up, S&D included),
    notfree (below GT_TEAM), notq3a (the baseq3 build), and the "gametype"
    key, which must contain the type's name (a substring test)."""

    def flag(key):
        try:
            return int(float(ent.get(key, "0") or 0)) != 0
        except ValueError:
            return False

    if gt == 2 and flag("notsingle"):
        return False
    if gt >= GT_TEAM:
        if flag("notteam"):
            return False
    elif flag("notfree"):
        return False
    if flag("notq3a"):
        return False
    value = ent.get("gametype")
    if value is not None and GT_KEY_NAMES[gt] not in value:
        return False
    return True


def removed_by(ent, gt):
    """The key that keeps the entity out of game type gt (spawned_in's
    rules), for a finding."""
    for key in ("notsingle", "notteam", "notfree", "notq3a"):
        if ent.get(key) not in (None, "", "0") and not spawned_in(Entity.only(ent, key), gt):
            return 'its key "%s" "%s"' % (key, ent.get(key))
    if ent.get("gametype") is not None:
        return 'its key "gametype" "%s"' % ent.get("gametype")
    return "one of its keys"


def find_beside(mapfile, folder, name, exts):
    """<name><ext> beside the map, in ../<folder>/ (mapping/src ->
    mapping/scripts, assets/baseq3/maps -> assets/baseq3/scripts) or in
    assets/baseq3/<folder>/."""
    d = Path(mapfile).resolve().parent
    for base in (d, d.parent / folder, ASSETS / folder):
        for ext in exts:
            p = base / (name + ext)
            if p.is_file():
                return p
    return None


def parse_arena(path):
    """Info blocks of an .arena file (q3_ui ui_gameinfo.c UI_ParseInfos)."""
    blocks, cur = [], None
    toks = list(tokens(path.read_text(encoding="utf-8", errors="replace")))
    i = 0
    while i < len(toks):
        t, q = toks[i]
        if t == "{" and not q:
            cur = {}
        elif t == "}" and not q:
            if cur is not None:
                blocks.append(cur)
            cur = None
        elif cur is not None and i + 1 < len(toks):
            cur[t.lower()] = toks[i + 1][0]
            i += 1
        i += 1
    return blocks


def as_int(v):
    """atoi(), as G_SpawnInt reads a value: leading digits, else 0."""
    m = re.match(r"\s*([-+]?\d+)", v or "")
    return int(m.group(1)) if m else 0


def as_float(v):
    m = re.match(r"\s*([-+]?(\d+\.?\d*|\.\d+)([eE][-+]?\d+)?)", v or "")
    return float(m.group(1)) if m else 0.0


def rules(path, gametypes, findings=None):
    """Entity rules, each from the game code (cited per rule)."""
    path = Path(path)
    ents, bsp, _ = load_entities(path)
    f = findings or Findings(gametypes)
    facts = game_facts()
    world = ents[0] if ents else None

    # --- the entity string as the game parses it (g_spawn.c) ---
    if not ents:
        # G_Error "SpawnEntities: no entities", g_spawn.c:632-634
        f.add("no-entities", None)
        return f
    if world.classname.lower() != "worldspawn":
        # SP_worldspawn, g_spawn.c:565-571
        f.add("first-not-world", world, physics=True)
    for e in ents:
        if len(e.pairs) > 64:
            # MAX_SPAWN_VARS, g_spawn.c:545-546, g_local.h:351
            f.add("too-many-keys", e, physics=True, count=len(e.pairs), limit=64)
        size = sum(len(k) + len(v) + 2 for k, v in e.pairs)
        if size > 4096:
            # MAX_SPAWN_VARS_CHARS, g_spawn.c:487-489
            f.add("keys-too-long", e, physics=True, size=size, limit=4096)
        cls = e.classname
        if not cls:
            f.add("no-classname", e)                    # G_CallSpawn, g_spawn.c:273-276
            continue
        if e.num > 0 and cls.lower() == "worldspawn":
            f.add("second-world", e)                    # no spawn function: freed, g_spawn.c:294
            continue
        if e.num == 0:
            continue
        low = cls.lower()
        if low in COMPILE_ONLY or low.startswith("light"):
            continue                       # q3map2's; the game never sees them
        # no spawn function, so freed ("%s doesn't have a spawn function", g_spawn.c:294)
        if cls in facts["hidden"]:
            f.add("unused-entity", e, classname=cls, reason=unused_reason(facts["hidden"][cls]))
        elif cls in facts["missionpack"]:
            f.add("team-arena-entity", e, classname=cls)
        elif facts["spawn"] and cls not in facts["spawn"] and cls not in facts["items"]:
            f.add("unknown-entity", e, classname=cls)
        if low == "target_speaker" and e.get("noise") is None:
            f.add("speaker-without-sound", e)           # G_Error, g_target.c:205-206
        gtkey = e.get("gametype")
        if gtkey is not None:
            # the game keeps the entity only where the value holds the game
            # type's name (strstr, g_spawn.c:402,453-464); a word holding no
            # name, such as this tool's own sd and tdm, matches nothing
            words = [w for w in re.split(r"[\s,;|/]+", gtkey) if w]
            wrong = [w for w in words if not any(n in w for n in GT_KEY_NAMES)]
            if not any(n in gtkey for n in GT_KEY_NAMES):
                f.add("gametype-key-names-nothing", e, value=gtkey)
            elif wrong:
                f.add("gametype-key-word", e, value=gtkey, words=", ".join(wrong))
    if facts["note"]:
        warn(facts["note"])

    # targets the game looks up by name (G_UseTargets, G_PickTarget, g_utils.c:197-216)
    names = {}
    for e in ents:
        tn = e.field("targetname")
        if tn:
            names.setdefault(tn, []).append(e)
    for e in ents[1:]:
        t = e.field("target")
        if t and t not in names and not e.classname.lower().startswith("light") \
                and e.classname.lower() not in COMPILE_ONLY:
            f.add("target-missing", e, target=t)

    for g in gametypes:
        rules_for(ents, g, f)
    rules_arena(path, ents, gametypes, f)
    return f


def report_removed(ents, g, f, classes, what):
    """When a game type has none of what it needs, the entities of those
    classes its keys removed there (spawned_in) are why: name each."""
    gt = GAMETYPES[g]
    for e in ents[1:]:
        if e.classname in classes and not spawned_in(e, gt):
            # G_SpawnGEntityFromSpawnVars, g_spawn.c:411-464
            f.add("removed-in-mode", e, g, key=removed_by(e, gt), mode=MENU[g], needed=what)


def pool(e):
    c = e.classname
    if c in ("info_player_deathmatch", "info_player_start"):   # g_client.c:54-57
        return "dm"
    if c == "team_CTF_redplayer":
        return "red"
    if c == "team_CTF_blueplayer":
        return "blue"
    return None


def rules_for(ents, g, f):
    gt = GAMETYPES[g]
    here = [e for e in ents[1:] if spawned_in(e, gt)]
    dm = [e for e in here if pool(e) == "dm"]
    red = [e for e in here if pool(e) == "red"]
    blue = [e for e in here if pool(e) == "blue"]
    inter = [e for e in here if e.classname == "info_player_intermission"]
    world = ents[0]

    if gt >= GT_CTF:
        # S&D spawns everyone on the TEAM_BEGIN starts (g_client.c:1125-1131;
        # g_team.c:975-981), attackers on red and defenders on blue
        # (G_SNDSpawnTeam, g_snd.c:259-262); a team with none falls back to
        # the deathmatch spots (SelectCTFSpawnPoint, g_team.c:1018-1024)
        for side, lst, role in (("team_CTF_redplayer", red, "attackers"), ("team_CTF_blueplayer", blue, "defenders")):
            if not lst:
                # SelectCTFSpawnPoint, g_team.c:1018-1024; with no deathmatch
                # spot either, G_Error "Couldn't find a spawn point" (g_client.c:244)
                f.add("no-team-spawns", world, g, physics=True, team=role, classname=side,
                      extra="" if dm else ", and there are none, so the server stops when the first player spawns")
                report_removed(ents, g, f, (side,), "%s' spawns" % role)
            elif len(lst) < 4:
                # dev/SEARCH_AND_DESTROY.md asks for 4 or more a side
                f.add("few-team-spawns", world, g, physics=True, count=len(lst), team=role, classname=side, wanted=4)
            elif len(lst) > 32:
                # MAX_TEAM_SPAWN_POINTS, g_team.c:967-1002
                f.add("too-many-team-spawns", world, g, count=len(lst), team=role)
    else:
        # FFA and TDM use the deathmatch spots (g_client.c:1133-1147; GT_TEAM < GT_CTF)
        if not dm:
            # G_Error "Couldn't find a spawn point", g_client.c:241-245
            f.add("no-deathmatch-spawns", world, g, physics=True)
            report_removed(ents, g, f, ("info_player_deathmatch", "info_player_start"), "deathmatch spawns")
        elif len(dm) == 1:
            # SelectRandomFurthestSpawnPoint g_client.c:239-250, G_KillBox
            f.add("one-deathmatch-spawn", world, g, physics=True)
        elif len(dm) > 128:
            # MAX_SPAWN_POINTS, g_client.c:111,188-231
            f.add("too-many-deathmatch-spawns", world, g, count=len(dm))
        initial = [e for e in dm if e.spawnflags() & 1 and not as_int(e.get("nohumans"))]
        for e in initial[1:]:
            # SelectInitialSpawnPoint, g_client.c:309-330
            f.add("initial-spawn-flag", e, g, physics=True, first=initial[0].num)
        if dm and all(as_int(e.get("nohumans")) for e in dm):
            # g_client.c:198-203,239-250
            f.add("all-spawns-nohumans", world, g, physics=True)

    # FindIntermissionPoint: the first info_player_intermission, else a
    # deathmatch spot (g_main.c:966-987); spectators start there; with no
    # spot at all, G_Error "Couldn't find a spawn point" (g_client.c:244)
    if not inter:
        f.add("no-spectator-view" if dm else "no-spectator-view-or-spawns", world, g, physics=True)
    for e in inter[1:]:
        f.add("extra-spectator-view", e, g, physics=True, first=inter[0].num)     # g_main.c:971

    if gt != GT_SND:
        return
    # SP_peace_bombsite, in entity order (g_snd.c:124-138); freed outside S&D (g_snd.c:126)
    sites = {}
    for e in here:
        if e.classname != "peace_bombsite":
            continue
        raw = e.get("site")
        if raw is not None and not re.match(r"\s*[-+]?\d", raw):
            # G_SpawnInt is atoi, g_snd.c:127
            f.add("site-number-not-number", e, g, value=raw, number=as_int(raw))
        index = as_int(raw if raw is not None else "0")
        if index < 0 or index >= 2:
            # SND_MAX_SITES 2 (bg_public.h): "SND: invalid or duplicate bomb site", g_snd.c:129-131
            f.add("site-number-wrong", e, g, physics=True, number=index)
            continue
        if index in sites:
            f.add("site-duplicate", e, g, physics=True, letter="AB"[index], number=index, first=sites[index].num)
            continue
        sites[index] = e
        rv = e.get("radius")
        if rv is not None and not re.match(r"\s*[-+]?(\d|\.\d)", rv):
            f.add("site-radius-not-number", e, g, value=rv)          # G_SpawnFloat is atof, g_snd.c:128
        radius = as_float(rv if rv is not None else "72")
        if radius < 32 or radius > 160:
            # Com_Clamp(32, 160), g_snd.c:133
            f.add("site-radius-out-of-range", e, g, physics=True, value=rv,
                  clamped=fmt_num(min(160.0, max(32.0, radius))))
        known = ("classname", "origin", "site", "radius", "gametype", "notteam", "notfree", "notsingle",
                 "notq3a", "angle", "angles", "targetname")
        extra = [k for k, _ in e.pairs if k.lower() not in known]
        # SP_peace_bombsite reads only "site" and "radius", g_snd.c:124-138
        if e.get("spawnflags") not in (None, "0"):
            f.add("site-flags-unused", e, g)
        for k in extra:
            if k.lower() != "spawnflags":
                f.add("site-key-unused", e, g, key=k)
        if e.origin() is None:
            f.add("site-no-position", e, g)
    if not sites:
        # "SND: map has no peace_bombsite", g_snd.c:155
        f.add("no-sites", world, g, physics=True)
        report_removed(ents, g, f, ("peace_bombsite",), "bomb sites")
    elif len(sites) == 1:
        f.add("one-site", world, g, physics=True)


def rules_arena(path, ents, gametypes, f):
    """scripts/<map>.arena puts the map in the server menu's list: both UIs
    read every scripts/*.arena (q3_ui ui_gameinfo.c:187-195), and the Start
    Server menu lists a map in a game type only when its "type" names it
    (GametypeBits, ui_startserver.c:114-158, 264-278: ffa, team, snd)."""
    name = Path(path).stem
    world = ents[0]
    arena = find_beside(path, "scripts", name, (".arena",))
    if not arena:
        f.add("no-menu-entry", world, name=name)
        return
    blocks = [b for b in parse_arena(arena) if b.get("map", "").lower() == name.lower()]
    if not blocks:
        f.add("menu-entry-other-map", world, arena=shown(arena), name=name)
        return
    types = blocks[0].get("type", "").lower().split()
    offered = arena_types(types)
    words = {"sd": "snd", "ffa": "ffa", "tdm": "team"}
    for g in gametypes:
        if g not in offered:
            # the Start Server menu, ui_startserver.c:264-278
            f.add("menu-entry-lacks-mode", world, g, arena=arena.name, types=" ".join(types), word=words[g],
                  mode=MENU[g])
    if not offered:
        f.add("menu-entry-no-modes", world, arena=arena.name, types=" ".join(types))   # GametypeBits
    # the game types the menu offers the map in but this run does not check:
    # whatever stops the server there is reported here too
    for g in offered:
        if g in gametypes:
            continue
        extra = Findings([g])
        rules_for(ents, g, extra)
        for item in extra.items:
            if extra.severity(item) == "problem":
                inner = extra.problem(item)
                title, what, _ = inner.texts(REPORT.defaults())
                f.add("problem-in-other-mode", item["ent"], g, arena=arena.name, mode=MENU[g], word=words[g],
                      inner="%s. %s" % (title, what))


MENU = {"sd": "Search and Destroy", "ffa": "Free For All", "tdm": "Team Deathmatch"}
GAMETYPE_ORDER = ["sd", "ffa", "tdm"]
# an .arena's "type" words (GametypeBits, ui_startserver.c:114-158) as this
# tool's game types; the menu lists "single" maps under FFA (264-268), and a
# tournament uses the FFA spawns (g_client.c:1133-1147)
ARENA_WORDS = {"snd": "sd", "ffa": "ffa", "single": "ffa", "tourney": "ffa", "team": "tdm"}


def arena_types(words):
    found = {ARENA_WORDS[w] for w in words if w in ARENA_WORDS}
    return [g for g in GAMETYPE_ORDER if g in found]


def arena_block(mapfile):
    """(arena file, the block whose map is this map) or (file|None, None)."""
    name = Path(mapfile).stem
    arena = find_beside(mapfile, "scripts", name, (".arena",))
    if not arena:
        return None, None
    for b in parse_arena(arena):
        if b.get("map", "").lower() == name.lower():
            return arena, b
    return arena, None


def gametype_list(value, path=None):
    """The game types a --gametype value means, and where they came from."""
    if value == "all":
        return list(GAMETYPE_ORDER), "all"
    if value != "arena":
        return [value], "asked"
    arena, block = arena_block(path)
    types = arena_types(block.get("type", "").lower().split()) if block else []
    if types:
        return types, arena.name
    return ["sd"], "S&D: no .arena lists the map's game types"


def gametypes_note(gts, how):
    return "[%s]%s" % (",".join(gts), "" if how in ("asked", "all") else " (%s)" % how)


def cmd_rules(args):
    REPORT.begin(args.map, "rules")
    gts, how = gametype_list(args.gametype, args.map)
    say("Checking the entities of %s for %s ..." % (Path(args.map).name, messages.modes_text(gts)))
    bsp_numbering_note(args.map)
    f = rules(args.map, gts)
    return finish_step("its entities", f)


# ---------------------------------------------------------------------------
# physics: mapping/check's mapcheck
# ---------------------------------------------------------------------------

# Where the map checker comes from. The game's own build puts one beside
# ioquake3 (cmake/mapcheck.cmake: <build>/<config>/mapcheck.exe); when that
# one is missing or older than what it is built from, peacemap builds its own
# into out/build/mapcheck/ from the same list of sources with the same flags:
# cc (or $CC) on Linux and macOS, and on Windows Visual Studio's compiler,
# found with vswhere and set up in a child process, so nobody needs a special
# prompt or admin rights.
MAPCHECK_LIST = MAPCHECK_DIR / "sources.txt"
MAPCHECK_NAME = "mapcheck" + EXE
VISUAL_STUDIO_FIX = ('install Visual Studio 2022 Community (free; a newer Visual Studio works too) or its '
                     'Build Tools, with "Desktop development with C++" ticked, then try again')
# The same flags as cmake/mapcheck.cmake and the run-mapcheck scripts:
# optimised (the movement checks run the game's movement code millions of
# times); MSVC's static runtime, so it runs anywhere; Linux's 8 MB stack on
# Windows; and MSVC's size_t-to-int warning off, as the game's own build has
# it (cmake/compilers/msvc.cmake: too many in the engine's code to deal with).
MSVC_MAPCHECK_FLAGS = ["/nologo", "/TC", "/W3", "/wd4267", "/O2", "/Gy", "/MT", "/MP",
                       "/D_CRT_SECURE_NO_WARNINGS"]
MSVC_MAPCHECK_LINK = ["/link", "/OPT:REF", "/STACK:8388608"]
CC_MAPCHECK_FLAGS = ["-std=c99", "-O2", "-fno-strict-aliasing"]
CC_MAPCHECK_LINK = ["-lm"]


def mapcheck_sources():
    """The checker's sources, mapping/check/sources.txt: the files every build
    of it compiles."""
    try:
        lines = MAPCHECK_LIST.read_text(encoding="utf-8").splitlines()
    except OSError:
        raise EnvError("the map checker's list of sources (%s) is missing: get a fresh copy of Peace "
                       "(git pull)" % MAPCHECK_LIST)
    return [REPO / ln.strip() for ln in lines if ln.strip() and not ln.strip().startswith("#")]


def mapcheck_inputs():
    """Everything the checker is built from, as cmake/mapcheck.cmake watches it:
    its sources, mapping/check, code/game's bg_* files and code/qcommon's
    headers (what the sources include)."""
    files = [MAPCHECK_LIST] + mapcheck_sources()
    for folder, pattern in ((MAPCHECK_DIR, "*.c"), (MAPCHECK_DIR, "*.h"), (REPO / "code" / "game", "bg_*.c"),
                            (REPO / "code" / "game", "bg_*.h"), (REPO / "code" / "qcommon", "*.h")):
        files += sorted(folder.glob(pattern))
    return list(dict.fromkeys(files))


def mapcheck_fresh(exe):
    """True when exe exists and nothing it is built from is newer (or gone)."""
    try:
        built = exe.stat().st_mtime
        return all(p.stat().st_mtime <= built for p in mapcheck_inputs())
    except (OSError, EnvError):
        return False


def find_mapcheck():
    """The map checker to run, as (path, fresh). Looks beside the game's
    binaries first (the game folder peacemap uses, then the other Peace
    builds in the repo, newest first), then in out/build/mapcheck/ (peacemap's
    own). The first that is up to date wins (fresh True); else the newest one
    found (fresh False: older than its sources); (None, False) when there is
    none."""
    folders = []
    try:
        game, _ = resolve_game(required=False, report=False)
        if game:
            folders.append(Path(game))
        folders += game_candidates()
    except (EnvError, OSError):
        pass
    folders.append(MAPCHECK_OUT)
    found = [p for p in dict.fromkeys(f / MAPCHECK_NAME for f in folders) if p.is_file()]
    for p in found:
        if mapcheck_fresh(p):
            return p, True
    if found:
        return max(found, key=lambda p: p.stat().st_mtime), False
    return None, False


def find_vcvars():
    """vcvars64.bat of the newest Visual Studio (or Build Tools) with the C++
    compiler, from vswhere, which every Visual Studio since 2017 installs; or
    None."""
    vswhere = None
    for var in ("ProgramFiles(x86)", "ProgramFiles"):
        root = os.environ.get(var)
        if root and (Path(root) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe").is_file():
            vswhere = Path(root) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
            break
    if not vswhere:
        return None
    for extra in ([], ["-prerelease"]):
        try:
            r = subprocess.run([str(vswhere), "-latest", "-products", "*", "-utf8", "-requires",
                                "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                                "-property", "installationPath"] + extra,
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=60)
        except (OSError, subprocess.SubprocessError):
            return None
        for line in r.stdout.decode("utf-8", "replace").splitlines():
            bat = Path(line.strip()) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
            if line.strip() and bat.is_file():
                return bat
    return None


def msvc_environment():
    """The environment an x64 Native Tools prompt would have, for running cl:
    this one when cl is already on PATH, else vcvars64.bat's, run in a child
    cmd whose variables are read back (so nobody opens a special prompt).
    Raises EnvError with one plain line when there is no Visual Studio C++."""
    if shutil.which("cl"):
        return dict(os.environ)
    bat = find_vcvars()
    if not bat:
        raise EnvError("the map checker needs Visual Studio's C++ compiler, which is not installed: "
                       + VISUAL_STUDIO_FIX)
    # cmd /u writes what its own commands print (set) as UTF-16, so paths with
    # any letters in them come back whole
    for unicode in (True, False):
        cmd = 'cmd /d %s/s /c ""%s" >nul 2>&1 && set"' % ("/u " if unicode else "", bat)
        try:
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=300)
        except (OSError, subprocess.SubprocessError):
            continue
        text = r.stdout.decode("utf-16-le" if unicode else "mbcs", "replace")
        env = {}
        for line in text.splitlines():
            key, sep, value = line.partition("=")
            if sep and key:
                env[key] = value
        path = next((v for k, v in env.items() if k.upper() == "PATH"), "")
        if r.returncode == 0 and shutil.which("cl", path=path):
            return env
    raise EnvError("Visual Studio's C++ compiler (%s) did not start: repair Visual Studio in the Visual Studio "
                   "Installer, or %s" % (bat, VISUAL_STUDIO_FIX))


COMPILER_STOPS = (
    # cl: file(n): error C1234: what; gcc and clang: file:n:col: error: what
    re.compile(r"^(?P<file>.*)\((?P<line>\d+)\) ?: (?:fatal )?error [A-Z]+\d+ ?: (?P<what>.*)$"),
    re.compile(r"^(?P<file>.*):(?P<line>\d+):\d+: (?:fatal )?error: (?P<what>.*)$"),
    # link.exe and GNU ld
    re.compile(r"error LNK\d+: (?P<what>.*)$"),
    re.compile(r"(?P<what>undefined reference to .*)$"),
)


def compiler_stop(text):
    """Where the compiler first stopped in its output text, as plain words
    (as cmake/mapcheck_build.cmake says it), or None."""
    for pattern in COMPILER_STOPS:
        for line in text.splitlines():
            m = pattern.search(line.strip())
            if not m:
                continue
            what = m.group("what").strip()
            if "file" not in pattern.groupindex:
                return "linking it failed: %s" % what
            name = m.group("file").strip()
            try:
                name = Path(name).resolve().relative_to(REPO).as_posix()
            except (OSError, ValueError):
                pass
            return "the compiler first stopped at %s, line %s (%s)" % (name, m.group("line"), what)
    return None


def build_mapcheck():
    """Builds peacemap's own map checker into out/build/mapcheck/ and returns
    it. Raises EnvError with one plain line when it cannot."""
    sources = mapcheck_sources()
    missing = [p for p in sources if not p.is_file()]
    if missing:
        raise EnvError("the map checker cannot be built: %s is missing; get a fresh copy of Peace (git pull)"
                       % missing[0])
    MAPCHECK_OUT.mkdir(parents=True, exist_ok=True)
    exe = MAPCHECK_OUT / MAPCHECK_NAME
    new = MAPCHECK_OUT / ("mapcheck-new" + EXE)
    if WINDOWS:
        env = msvc_environment()
        path = next((v for k, v in env.items() if k.upper() == "PATH"), "")
        cmd = ([shutil.which("cl", path=path)] + MSVC_MAPCHECK_FLAGS + ["/Fe" + new.name]
               + [str(p) for p in sources] + MSVC_MAPCHECK_LINK)
    else:
        env = None
        cc = (os.environ.get("CC") or "cc").split()
        if not shutil.which(cc[0]):
            raise EnvError("the map checker needs a C compiler, and there is none (%s): install gcc "
                           "(on Ubuntu: sudo apt install gcc) and try again" % cc[0])
        cmd = cc + CC_MAPCHECK_FLAGS + ["-o", new.name] + [str(p) for p in sources] + CC_MAPCHECK_LINK
    note("building the map checker (once, well under a minute)")
    log = MAPCHECK_OUT / "mapcheck.log"
    try:
        if new.exists():
            new.unlink()
        r = subprocess.run(cmd, cwd=str(MAPCHECK_OUT), env=env, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT)
        log.write_bytes(subprocess.list2cmdline(cmd).encode("utf-8") + b"\n\n" + r.stdout)
    except OSError as err:
        raise EnvError("the map checker could not be built: %s" % err)
    if r.returncode != 0 or not new.is_file():
        stop = compiler_stop(r.stdout.decode("utf-8", "replace"))
        raise EnvError("the map checker does not compile with this version of the game's code: get the newest "
                       "Peace (git pull) and try again (%sall that the compiler said is in %s)"
                       % (stop + "; " if stop else "", log))
    try:
        os.replace(str(new), str(exe))
    except OSError:
        raise EnvError("the map checker was built, but %s could not be replaced: close whatever is running "
                       "it and try again" % exe)
    return exe


def ensure_mapcheck():
    """The map checker to run: an up-to-date one (find_mapcheck), else
    peacemap's own built now. When it cannot be built, an older one found is
    used with a warning; with none at all, EnvError (one plain line)."""
    exe, fresh = find_mapcheck()
    if exe and fresh:
        return exe
    try:
        return build_mapcheck()
    except EnvError as err:
        if exe:
            warn("the map checker could not be updated (%s), so the one built before is used: a check that "
                 "depends on the newest game code may be out of date" % err)
            return exe
        raise


def mapcheck_status(build=True):
    """For setup: (path, problem). path is the checker that would run (built
    now when none is up to date and build is true); problem is None when it is
    ready, else one plain line on what to do."""
    exe, fresh = find_mapcheck()
    if exe and fresh:
        return exe, None
    if build:
        try:
            return build_mapcheck(), None
        except EnvError as err:
            problem = str(err) + ("; until then the one built before is used" if exe else "")
    elif exe:
        problem = "the map checker is older than the game's code; it is built again the next time it is needed"
    else:
        problem = "the map checker is not built yet; it is built the first time it is needed"
    return exe, problem


MAPCHECK_LINE = re.compile(r"^(ERROR|WARN|OK) (\d+) (\S+) (\([^)]*\)): (.*)$")
MAPCHECK_TAG = re.compile(r"^\[([a-z,]+)\] (.*)$")


def checker_point(text):
    """A point the map checker printed ("x y z", or "(x y z)") in plain words."""
    try:
        p = [float(v) for v in text.replace("(", " ").replace(")", " ").split()[:3]]
        if len(p) == 3:
            return messages.plain_point(p)
    except ValueError:
        pass
    return text


def checker_xyz(*groups):
    try:
        return tuple(float(g) for g in groups)
    except (TypeError, ValueError):
        return None


TEAM_OF = {"team_CTF_redplayer": "attackers", "team_CTF_blueplayer": "defenders"}

# Words of the map checker's own (its messages name the game's code for the
# people who keep it) as the mapper's: for a message the table below does
# not know, the balance review's findings and --verbose's lines.
CHECKER_CITATION = re.compile(r"\s*\([^()]*\b[\w.]+\.(?:c|h|cpp|md)\b[^()]*\)|\s*\(G_KillBox\)")
CHECKER_WORDS = [
    (re.compile(r"\b(\d+) Pmove commands\b"), r"\1 moves of the game's movement code"),
    (re.compile(r"\bthe real Pmove\b|\bPmove\b"), "the game's movement code"),
    (re.compile(r"\bMASK_SHOT; "), ""),
    (re.compile(r"\bpast the PVS\b"), "past the quick visibility test"),
    (re.compile(r"\bthe PVS\b"), "the map's visibility data"),
    (re.compile(r"\bPVS\b"), "visibility data"),
    (re.compile(r"\bhas no vis\b"), "has no visibility data"),
    (re.compile(r"\bq3map2\b"), "the compiler"),
    (re.compile(r"\bthe BSP's\b"), "the built map's"),
    (re.compile(r"\bthe BSP\b"), "the built map"),
    (re.compile(r"\bBSP\b"), "built map"),
    (re.compile(r"\bworldspawn\b"), "the world entity"),
    (re.compile(r"\bstops with G_Error\b"), "stops with an error"),
    (re.compile(r"\bG_Error\b"), "an error"),
    (re.compile(r"\bthe movement graph's floor\b"), "the floor players can reach"),
    (re.compile(r"\bthe movement graph\b|\bthe graph\b"), "the map of where players can go"),
    (re.compile(r"\bmovement graph\b"), "map of where players can go"),
    (re.compile(r"\bpeacemap timings has the routes\b"), "the balance review has the routes"),
    (re.compile(r"\bthe timings\b"), "the balance review's times"),
    (re.compile(r"\btimings\b"), "times"),
    (re.compile(r"\bnothing to audit\b"), "nothing to review"),
    (re.compile(r"\bis audited\b"), "is reviewed"),
    (re.compile(r"\bthe audit\b"), "the balance review"),
    (re.compile(r"\bcheck says\b"), "peace check says"),
    (re.compile(r"\brun check\b"), "run peace check"),
    (re.compile(r"\bS&D\b"), "Search and Destroy"),
]


# The review's own report (audit_report) marks a kind of finding as the
# checker's ERROR or WARN, and starts with what each part cost
REVIEW_WORDS = [
    (re.compile(r"\(ERROR\)"), "(problems)"),
    (re.compile(r"\(WARN\)"), "(notes)"),
    (re.compile(r"^cost: graph "), "time taken: where players can go "),
]


def review_line(text):
    """A line of the balance review's own report: in plain words for the
    mapper's command (peace balance); as it always was for the older names
    (timings, audit), whose output the workflow reads."""
    if RUNNING != "balance":
        return text
    indent = text[:len(text) - len(text.lstrip())]
    text = plain_checker_text(text)
    for rx, words in REVIEW_WORDS:
        text = rx.sub(words, text)
    return indent + text


def plain_checker_text(text):
    """A map checker message in the mapper's words: no code names, none of
    the tool's own words."""
    text = CHECKER_CITATION.sub("", text)
    for rx, words in CHECKER_WORDS:
        text = rx.sub(words, text)
    return text.strip()


def sentence(text):
    """text as a sentence: a capital first letter (not for a file's or a
    key's name) and a full stop."""
    text = text.strip()
    if not text:
        return text
    first = text.split(None, 1)[0]
    if not any(c in first for c in "._/\\:\"'") and not first.startswith("-"):
        text = text[:1].upper() + text[1:]
    return text if text.endswith((".", "!", "?")) else text + "."


def split_fix(text):
    """(what, how to fix it) of a message whose fix follows its last " - "."""
    what, sep, fix = plain_checker_text(text).rpartition(" - ")
    if not sep:
        return sentence(fix), ""
    return sentence(what), sentence(fix)


def checker_generic(prefix=""):
    """Fields for a message said in the checker's own words (made plain),
    a prefix such as "PERCH: " taken off."""
    def fields(m):
        text = m.string[len(prefix):] if prefix and m.string.startswith(prefix) else m.string
        what, fix = split_fix(text)
        return {"detail": what, "fix": fix or "Look at it in Radiant."}
    return fields


def plant_problem(detail, fix):
    return lambda m: {"site": m.group(1), "detail": detail % m.groups(), "fix": fix}


# Every message of the map checker (mapping/check/*.c, its Report calls) as
# the catalogue's: (the message's start as a pattern, the catalogue id, its
# fields from the match). A message that is not here is said in the
# checker's words made plain (checker-problem, checker-note).
CHECKER_MESSAGES = [(re.compile(rx), id, fields) for rx, id, fields in [
    # the entity lump and the entities (mapcheck.c)
    (r"the entity lump has '(.*)' where '\{' belongs", "entity-lump-broken",
     lambda m: {"detail": "it has '%s' where an entity should start" % m.group(1)}),
    (r"the entity lump ends or closes inside a key/value pair", "entity-lump-broken",
     lambda m: {"detail": "it ends in the middle of a key"}),
    (r"the BSP has no entities", "no-entities", None),
    (r"the first entity is not worldspawn", "first-not-world", None),
    (r"(\d+) keys: .*over (\d+)", "too-many-keys", lambda m: {"count": m.group(1), "limit": m.group(2)}),
    (r"its keys and values take (\d+) bytes: .*over (\d+)", "keys-too-long",
     lambda m: {"size": m.group(1), "limit": m.group(2)}),
    (r"--map .* cannot be read: entity numbers are the BSP's", "numbers-not-radiants",
     lambda m: {"reason": "The map file beside the built map could not be read"}),
    (r"--map .* does not match the BSP's entities", "numbers-not-radiants",
     lambda m: {"reason": "The map was changed after it was built"}),
    # spawns
    (r"the player box \(30 x 30 x 70", "spawn-in-solid", None),
    (r"no floor within (\d+) units below the origin: the server puts a spawn", "spawn-in-air",
     lambda m: {"depth": m.group(1)}),
    (r"a player spawned here never stands still on walkable ground within \d+ s \(ends at ([^)]*)\)",
     "spawn-on-steep-floor", lambda m: {"end": checker_point(m.group(1))}),
    (r"a player spawned here slides (\S+) units before standing still \(at ([^)]*)\)", "spawn-slides",
     lambda m: {"distance": m.group(1), "end": checker_point(m.group(2))}),
    (r"overlaps spawn point (\d+)( \(of another set of starts)?.* at least (\d+) units apart", "spawns-overlap",
     lambda m: {"other": m.group(1) + (" (the other team's: both teams spawn at the start of a round)"
                                       if m.group(2) else ""), "apart": m.group(3)}),
    (r"no (team_CTF_redplayer or team_CTF_blueplayer|team_CTF_redplayer|team_CTF_blueplayer): ", "no-team-spawns",
     lambda m: [{"team": TEAM_OF[c], "classname": c,
                 "extra": ", and there are none, so the server stops when the first player spawns"
                 if ", and there are none" in m.string else ""}
                for c in ("team_CTF_redplayer", "team_CTF_blueplayer") if c in m.group(1)]),
    (r"only (\d+) (team_CTF_redplayer|team_CTF_blueplayer) \(.* asks for (\d+) or more", "few-team-spawns",
     lambda m: {"count": m.group(1), "classname": m.group(2), "team": TEAM_OF[m.group(2)],
                "wanted": m.group(3)}),
    (r"no info_player_deathmatch: ", "no-deathmatch-spawns", None),
    (r"only one info_player_deathmatch: ", "one-deathmatch-spawn", None),
    (r"no info_player_intermission: .*, and there are none", "no-spectator-view-or-spawns", None),
    (r"no info_player_intermission: ", "no-spectator-view", None),
    (r"never used: the game takes the first info_player_intermission \(entity (\d+)", "extra-spectator-view",
     lambda m: {"first": m.group(1)}),
    (r"flagged 'initial', but only the first such spot \(entity (\d+)\)", "initial-spawn-flag",
     lambda m: {"first": m.group(1)}),
    (r"every info_player_deathmatch has \"nohumans\"", "all-spawns-nohumans", None),
    (r"the intermission and spectator view starts inside solid", "spectator-view-in-solid", None),
    # items
    (r"suspended \(spawnflags 1\) with its .* box in solid", "suspended-item-in-solid", None),
    (r"its box \((\d+) units each way\) starts in solid.* at least (\d+) above it", "item-in-solid",
     lambda m: {"size": m.group(1), "height": m.group(2)}),
    (r"no floor within (\d+) units below: the item drops", "item-in-air", lambda m: {"depth": m.group(1)}),
    # bomb sites
    (r"no peace_bombsite: ", "no-sites", None),
    (r"only one peace_bombsite: ", "one-site", None),
    (r"\"site\" is (-?\d+): only 0 \(A\) and 1 \(B\) exist", "site-number-wrong", lambda m: {"number": m.group(1)}),
    (r"site (\w) \(\"site\" (-?\d+)\) is already entity (\d+)", "site-duplicate",
     lambda m: {"letter": m.group(1), "number": m.group(2), "first": m.group(3)}),
    (r"\"radius\" (\S+) is clamped to (\S+)", "site-radius-out-of-range",
     lambda m: {"value": m.group(1), "clamped": m.group(2)}),
    (r"site (\w)'s origin is inside solid", "site-in-solid", lambda m: {"site": m.group(1)}),
    (r"site (\w) has no floor within (\d+) units below its origin", "site-in-air",
     lambda m: {"site": m.group(1), "depth": m.group(2)}),
    (r"site (\w) cannot be planted: nowhere within its radius (\S+) can a player stand", "site-cannot-plant",
     plant_problem("No player can stand within site %s's radius (%s units): a standing player's middle, 24 units "
                   "above the feet, must be within that distance of the site's marker.",
                   "Put the marker 24 to 48 units above the floor it marks, or raise its \"radius\" (press N).")),
    (r"site (\w) cannot be planted: (\d+) standing spots are within its radius (\S+), but from none",
     "site-cannot-plant",
     lambda m: {"site": m.group(1), "detail": "%s spots where a player can stand are within site %s's radius (%s "
                "units), but from none of them can a standing player's eyes (60 units above the feet) see the "
                "site's marker." % (m.group(2), m.group(1), m.group(3)),
                "fix": "Move the marker out from behind or under what blocks it."}),
    (r"site (\w) cannot be planted: of the (\d+) standing spots within its radius (\S+) that see the site origin, "
     r"the (\d+) nearest", "site-cannot-plant",
     lambda m: {"site": m.group(1), "detail": "Of the %s spots within site %s's radius (%s units) that see the "
                "marker, the %s nearest are not where a player can stand still on walkable floor."
                % (m.group(2), m.group(1), m.group(3), m.group(4)),
                "fix": "Give the floor around the site room to stand."}),
    (r"site (\w) cannot be planted: no standing spot within its radius (\S+) sees its origin", "site-cannot-plant",
     lambda m: {"site": m.group(1), "detail": "No spot where a player can stand within site %s's radius (%s "
                "units) sees its marker, so the balance review has no time to it." % (m.group(1), m.group(2)),
                "fix": "Run peace check %s: it says what is wrong with the site." % REPORT.defaults()["name"]}),
    (r"a bomb planted at site (\w) \(it rests at ([^)]*)\) cannot be defused: no standing spot within (\d+)",
     "site-cannot-defuse", lambda m: {"site": m.group(1), "rest": checker_point(m.group(2)), "reach": m.group(3)}),
    (r"a bomb returned to site (\w) \(.*?\) cannot be picked up: no standing spot within (\d+) of (\S+ \S+ \S+) "
     r"sees it", "site-bomb-return-unreachable",
     lambda m: {"site": m.group(1), "reach": m.group(2), "rest": checker_point(m.group(3))}),
    (r"site (\w) is nearer the middle of the attackers' starts \(team_CTF_redplayer, (\S+) away\) than the "
     r"defenders' \(team_CTF_blueplayer, (\S+)\)", "site-on-attackers-side",
     lambda m: {"site": m.group(1), "attackers": m.group(2) + " units", "defenders": m.group(3) + " units"}),
    # ladder markers
    (r"ladder marker without an angle", "ladder-marker-no-angle", None),
    (r"ladder marker: its origin is (.*?) - put it", "ladder-marker-in-solid",
     lambda m: {"place": {"inside solid": "inside a wall or the floor",
                          "more than 64 units above any floor": "more than 64 units above the floor"}
                .get(m.group(1), m.group(1))}),
    (r"ladder marker: a standing player \(30 x 30 x 70\) does not fit on the floor under it \(([^)]*)\)",
     "ladder-marker-no-room", lambda m: {"spot": checker_point(m.group(1))}),
    (r"ladder marker: a player put here never stands on walkable ground \(ends at ([^)]*)\)",
     "ladder-marker-not-on-floor", lambda m: {"end": checker_point(m.group(1))}),
    (r"walking from here toward yaw (\S+) for (\d+) s \((\S+) units, ending at ([^)]*)\) never attaches",
     "ladder-not-reached", lambda m: {"yaw": m.group(1), "seconds": m.group(2), "distance": m.group(3),
                                      "end": checker_point(m.group(4))}),
    (r"attaches to a ladder (\d+) ms after setting off toward yaw (\S+), but holding forward climbs only (\S+) "
     r"units \(z (\S+) to (\S+)\)", "ladder-too-short",
     lambda m: {"ms": m.group(1), "yaw": m.group(2), "height": m.group(3), "from_z": m.group(4),
                "to_z": m.group(5)}),
    (r"attaches (\d+) ms after setting off toward yaw (\S+) and climbs (\S+) units \(z (\S+) to (\S+)\), but stays "
     r"hanging", "ladder-no-floor-at-top",
     lambda m: {"height": m.group(3), "from_z": m.group(4), "to_z": m.group(5)}),
    # where players can go (navgraph.c)
    (r"timing marker \"([^\"]*)\": entity (\d+) has the same targetname", "timing-marker-twice",
     lambda m: {"label": m.group(1), "other": m.group(2)}),
    (r"timing marker \"([^\"]*)\": no floor a standing player fits on within (\d+) units below.*\((\d+) units "
     r"clear on every side\)", "timing-marker-no-floor",
     lambda m: {"label": m.group(1), "depth": m.group(2), "clear": m.group(3)}),
    (r"the floor around \((\S+) (\S+) (\S+)\) \((\d+) spots of the .*a step of (\d+) units, a jump of (\S+)\)",
     "floor-no-way-back",
     lambda m: {"point": checker_point(" ".join(m.groups()[:3])), "spots": m.group(4), "step": m.group(5),
                "jump": m.group(6), "_at": checker_xyz(*m.groups()[:3])}),
    (r"site (\w) cannot be reached from any of the (\w+)' (\d+) starts", "site-unreachable",
     lambda m: {"site": m.group(1), "team": m.group(2), "count": m.group(3)}),
    (r"a player spawned here cannot reach site (\w) \(entity (\d+)\), which (\d+) other (\w+)' starts reach",
     "spawn-cannot-reach-site",
     lambda m: {"site": m.group(1), "site_entity": m.group(2), "count": m.group(3), "team": m.group(4)}),
    (r"this spawn is cut off from the rest of the map: a player spawned here, moving standing up, reaches (\d+) "
     r"of the (\d+) other info_player_deathmatch and can be reached from (\d+)(.*?) - connect", "spawn-cut-off",
     lambda m: {"reach": m.group(1), "others": m.group(2), "from_count": m.group(3), "detail": m.group(4)}),
    # the balance review (audit.c): the review's own words, made plain
    (r"a player spawned here and one spawned at the defenders' start entity (\d+) \((\S+) away, standing at "
     r"([^)]*)\) can see each other", "spawns-see-each-other",
     lambda m: {"detail": "A player spawned here and one spawned at the defenders' spawn (entity %s, %s units "
                "away, standing at %s) can see each other: Search and Destroy spawns both teams at once, and "
                "every round after the first starts with no countdown, so they can shoot each other as they "
                "spawn." % (m.group(1), m.group(2), checker_point(m.group(3))),
                "fix": "Block the line with a wall or cover (common/clip lets it through)."}),
    (r"ESCAPE: players walk onto a sky brush", "escape-sky", checker_generic("ESCAPE: ")),
    (r"ESCAPE: a jump takes a player", "escape-jump", checker_generic("ESCAPE: ")),
    (r"PERCH: ", "perch", checker_generic("PERCH: ")),
    (r"SHORTCUT: ", "shortcut", checker_generic("SHORTCUT: ")),
    (r"HEAD-GLITCH WATCH: ", "head-glitch-watch", checker_generic("HEAD-GLITCH WATCH: ")),
    (r"nothing to audit", "nothing-to-review", checker_generic()),
    (r"the start areas see each other", "start-areas-see-each-other", checker_generic()),
    (r"the sites see each other", "sites-see-each-other", checker_generic()),
    (r"site \w's plant zone is watched from afar", "site-watched-from-afar", checker_generic()),
]]


def checker_findings(out):
    """The map checker's finding lines as (level, entity, classname, origin,
    modes, message): ERROR, WARN and OK."""
    found = []
    for line in out:
        m = MAPCHECK_LINE.match(line)
        if not m:
            continue
        level, num, cls, origin, msg = m.groups()
        modes = []
        t = MAPCHECK_TAG.match(msg)
        if t:
            modes, msg = t.group(1).split(","), t.group(2)
        found.append((level, int(num), cls, checker_xyz(*origin.strip("()").split()[:3]), modes, msg))
    return found


MARKER_LABELS = [(re.compile(r"(?i)(ladder marker|walking from here toward yaw|attaches )"), "ladder marker"),
                 (re.compile(r"(?i)timing marker"), "timing marker")]


def checker_label(cls, msg, site=None):
    """What the mapper calls the entity a finding is about: its markers (any
    classname; the checker knows them by their targetname) by what they mark."""
    for rx, label in MARKER_LABELS:
        if rx.match(msg):
            return label
    return messages.entity_name(cls, site)


def checker_problems(level, num, cls, origin, modes, msg, radiant, point_of=None):
    """One of the map checker's ERROR or WARN lines as problems: the
    catalogue's, else the checker's words made plain. point_of(message):
    the place a finding about the map as a whole is at, if it names one."""
    for rx, id, fields in CHECKER_MESSAGES:
        m = rx.match(msg)
        if m:
            break
    else:
        what, fix = split_fix(msg)
        id = "checker-problem" if level == "ERROR" else "checker-note"
        fields = lambda m, what=what, fix=fix: {"detail": what, "fix": fix or "Look at it in Radiant."}  # noqa: E731
        m = None
    made = fields(m) if fields else {}
    out = []
    for f in made if isinstance(made, list) else [made]:
        f = dict(f)
        at = f.pop("_at", None) or (point_of(msg) if point_of else None)
        if num > 0:
            site = None
            if cls == "peace_bombsite" and f.get("site") in ("A", "B"):
                site = "AB".index(f["site"])
            where = Where(entity=num, classname=cls, point=origin, modes=modes,
                          label=checker_label(cls, msg, site), radiant=radiant)
        else:
            where = Where(point=at, modes=modes)
        out.append(Problem(id, where, **f))
    return out


def say_checker(out, radiant, verbose=False, keep_ok=None, point_of=None):
    """Says the map checker's findings as problems; its OK lines only with
    verbose, or those keep_ok(message) wants. Returns (problems, notes)."""
    problems = notes = 0
    for level, num, cls, origin, modes, msg in checker_findings(out):
        if level == "OK":
            if verbose or (keep_ok and keep_ok(msg)):
                where = Where(entity=num, classname=cls, point=origin, modes=modes,
                              label=checker_label(cls, msg)) if num > 0 else Where(modes=modes)
                say("  Fine: %s: %s" % (where.describe(), sentence(plain_checker_text(msg))))
            continue
        for p in checker_problems(level, num, cls, origin, modes, msg, radiant, point_of):
            OUT.problem(p)
            if p.severity == "problem":
                problems += 1
            else:
                notes += 1
    return problems, notes


def checker_matches_map(out):
    """Whether the checker numbered entities as Radiant does (its --map read
    and matched)."""
    return not any("does not match the BSP" in s or "cannot be read: entity numbers" in s for s in out)


def bsp_numbering_note(path):
    """Says so once when a built map's problems cannot use Radiant's numbers
    (no matching .map beside it)."""
    if Path(path).suffix.lower() == ".bsp" and not load_entities(path)[2]:
        report("numbers-not-radiants", reason="There is no map file beside the built map that matches it")


def run_checker(exe, args):
    """Runs the map checker; returns (exit code, output lines, error text)."""
    r = subprocess.run([str(exe)] + [str(a) for a in args], stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    return (r.returncode, r.stdout.decode("utf-8", "replace").splitlines(),
            r.stderr.decode("utf-8", "replace").strip())


def physics(bsp, gametypes, mapfile=None, verbose=False, note=True, extra_errors=0):
    """Runs the map checker (mapping/check) for the game types: spawns,
    items, bomb sites, ladders and where players can go. Returns (problems,
    notes, fine lines). mapfile: the .map the built map was made from, for
    Radiant's numbers. extra_errors is kept for older callers."""
    exe = ensure_mapcheck()
    cmd = []
    for g in gametypes:
        cmd += ["--gametype", g]                  # the checker takes several
    if mapfile:
        cmd += ["--map", str(mapfile)]
    cmd.append(str(bsp))
    rc, out, err = run_checker(exe, cmd)
    if rc == 2:
        raise EnvError("the map checker could not read the built map %s: %s - build the map again"
                       % (shown(bsp), err or "no reason given"))
    radiant = bool(mapfile) and checker_matches_map(out)
    if not mapfile and note:
        report("numbers-not-radiants", reason="There is no map file beside the built map")
    problems, notes = say_checker(out, radiant, verbose)
    if rc not in (0, 1):
        raise EnvError("the map checker stopped part way (exit code %d%s) - run peace setup, which builds it "
                       "again, then try once more" % (rc, ": " + err if err else ""))
    fine = sum(1 for f in checker_findings(out) if f[0] == "OK")
    return problems, notes, fine


def newer_source(bsp):
    """The .map beside a BSP when it was saved after the BSP was compiled."""
    src = Path(bsp).with_suffix(".map")
    if src.is_file() and src.stat().st_mtime > Path(bsp).stat().st_mtime:
        return src
    return None


def stale_problem(bsp, src):
    return Problem("stale-build", Where(text="the built map %s" % shown(bsp)), map=src.name, built=Path(bsp).name)


def bsp_problems(bsp, stale=True):
    """The problems of a built map itself: older than its .map (stale:
    whether to ask), or left by a build that leaked."""
    found = []
    src = newer_source(bsp) if stale else None
    if src:
        found.append(stale_problem(Path(bsp), src))
    leak = leak_problem(bsp)
    if leak:
        found.append(leak)
    return found


def cmd_physics(args):
    bsp = Path(args.map)
    if bsp.suffix.lower() != ".bsp":
        bsp = bsp.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s is not built yet: build it first (peace build %s)" % (shown(bsp), bsp.stem))
    REPORT.begin(bsp, "physics")
    mapfile = bsp.with_suffix(".map")
    gts, how = gametype_list(args.gametype, bsp)
    say("Checking the spawns, items, bomb sites and ladders of %s for %s ..." % (bsp.stem, messages.modes_text(gts)))
    found = bsp_problems(bsp)
    for p in found:
        OUT.problem(p)
    e, w, _ = physics(bsp, gts, mapfile if mapfile.is_file() else None, args.verbose)
    e += sum(1 for p in found if p.severity == "problem")
    conclude("Checked %s: %s." % (bsp.stem, counted(e, w)), 3 if e else 1)
    return 1 if e else 0


# ---------------------------------------------------------------------------
# check
# ---------------------------------------------------------------------------

def scratch_compile(mapfile, mode="bsp-only"):
    """A geometry-only build of the .map as it is now, in a temporary
    folder, so check never reads a built map older than the map and never
    touches the mapper's own (lit) one. mode "bsp-vis" adds what can be seen
    from where (the balance review's). A leak's line and picture go beside
    the map itself. Returns (temp folder, built map), or (None, None) when
    it did not build (the problem was said); raises EnvError."""
    tmp = Path(tempfile.mkdtemp(prefix="peacemap-check-"))
    copy = tmp / mapfile.name
    shutil.copy2(str(mapfile), str(copy))
    try:
        rc = compile_map(copy, mode, quiet=True, relay=False, owner=mapfile)
    except EnvError:
        shutil.rmtree(str(tmp), ignore_errors=True)
        raise
    bsp = copy.with_suffix(".bsp")
    if rc or not bsp.is_file():
        shutil.rmtree(str(tmp), ignore_errors=True)
        return None, None
    return tmp, bsp


class CheckRun:
    """What check's steps share: the map, the built map they read (a
    temporary one when the map's own is missing or older), the game modes,
    and why the check could not finish (unfinished, a plain sentence, and
    fix), if it could not."""

    def __init__(self, path, gametypes, verbose=False):
        self.path = Path(path)
        self.ext = self.path.suffix.lower()
        if self.ext in (".map", ".reg"):
            self.mapfile, self.bsp = self.path, self.path.with_suffix(".bsp")
        elif self.ext == ".bsp":
            self.bsp, self.mapfile = self.path, self.path.with_suffix(".map")
        else:
            raise EnvError("%s is not a map - give the map's file (NAME.map) or its name" % shown(self.path))
        self.source = self.mapfile if self.mapfile.suffix.lower() == ".map" and self.mapfile.is_file() else None
        self.gametypes = gametypes
        self.verbose = verbose
        self.tmp = None
        self.built = True                # self.bsp is the map's: not a build that failed
        self.unfinished = self.fix = None
        self.entities = None             # the entities step's findings (the movement step may say some)
        self.bsp_problems = []

    def stop(self, why, fix):
        if not self.unfinished:
            self.unfinished, self.fix = why, fix

    def prepare(self):
        """Builds the map as it is now when its own built map is missing or
        older (geometry only, in a temporary folder), and finds the problems
        of the built map itself."""
        if self.ext != ".bsp" and (not self.bsp.is_file() or self.bsp.stat().st_mtime < self.mapfile.stat().st_mtime):
            if self.verbose:
                note("%s: checking a quick build of the map as it is now, made in a temporary folder (your own "
                     "built map is left alone)" % ("the built map is older than the map" if self.bsp.is_file()
                                                   else "the map is not built yet"))
            try:
                self.tmp, bsp = scratch_compile(self.mapfile)
                if bsp is None:
                    self.built = False
                    self.stop("The map did not build (see above)", "Fix what is said above, save, and check again.")
                else:
                    self.bsp = bsp
            except EnvError as err:
                self.built = False
                self.stop("The map could not be built: %s" % err, "Run peace setup to see what is missing.")
        if self.built and self.bsp.is_file():
            # a built map given to check: older than its map? its build leaked?
            self.bsp_problems = bsp_problems(self.bsp, stale=self.ext == ".bsp")
        if not self.unfinished:
            try:
                ensure_mapcheck()
            except EnvError as err:
                self.stop("The map checker is missing: %s" % err, "Run peace setup: it says how to get it.")

    def cleanup(self):
        if self.tmp:
            shutil.rmtree(str(self.tmp), ignore_errors=True)
            self.tmp = None


def check_files(run):
    """Every texture, model and sound the map uses is one of Peace's."""
    built = run.bsp if run.ext != ".bsp" and run.built and run.bsp.is_file() and not run.unfinished else None
    lint(run.path, compiled=built).emit()


def check_entities(run):
    """What the game does with each entity, in each mode."""
    run.entities = rules(run.path, run.gametypes)
    # the map checker says the problems both find (the counts, the sites'
    # keys) itself, so they are said once: here only when it cannot run
    (run.entities if run.unfinished else run.entities.without_physics()).emit()


def check_movement(run):
    """Spawns, items, bomb sites and ladders, with the game's own movement
    (the map checker, mapping/check)."""
    for p in run.bsp_problems:
        OUT.problem(p)
    if run.unfinished:
        return
    try:
        physics(run.bsp, run.gametypes, run.source, run.verbose, note=run.ext != ".bsp")
    except EnvError as err:
        run.stop("The map checker did not run: %s" % err, "Build the map again (peace build %s), then check "
                 "again." % run.path.stem)
        rest = Findings(run.gametypes)
        rest.items = [i for i in run.entities.items if i["physics"]]
        rest.emit()


# The checks peace check runs, in order (play and add-to-game run them too,
# through check()). Each takes the CheckRun and says its problems with
# report() (or OUT.problem); check counts them. To add a check (the mantle
# check from the mantle branch, for one), write its function, give its
# problems their messages in peacemap_messages.py, and add it to this list:
# nothing else needs to change.
CHECKS = [
    ("its textures, models and sounds", check_files),
    ("its entities", check_entities),
    ("its spawns, items, bomb sites and ladders", check_movement),
]


def check(path, gametype, verbose=False):
    """Checks the map as it is now, for the game modes (gametype: a mode,
    a list, or "arena" for its menu entry's): every check in CHECKS. Returns
    0 when nothing must be fixed (notes allowed), 1 otherwise; a check that
    could not finish is never a pass."""
    path = Path(path)
    if not path.is_file():
        raise EnvError("there is no map %s" % shown(path))
    gts, how = gametype_list(gametype, path)
    run = CheckRun(path, gts, verbose)
    if REPORT.map is None:
        REPORT.begin(path, "check")
    REPORT.modes = list(gts)
    before = OUT.counted()
    say("Checking %s for %s ..." % (path.stem, messages.modes_text(gts)))
    bsp_numbering_note(path)
    try:
        run.prepare()
        for name, step in CHECKS:
            if verbose:
                say("Checking %s ..." % name)
            step(run)
    finally:
        run.cleanup()
    if run.unfinished:
        report("check-not-finished", Where(text=shown(path)), reason=run.unfinished, fix=run.fix)
    problems, notes = OUT.counted(before)
    conclude("Checked %s: %s." % (path.stem, counted(problems, notes)), 3 if problems else 1)
    return 1 if problems else 0


# ---------------------------------------------------------------------------
# timings: mapcheck's movement graph as a table and an overhead picture
# ---------------------------------------------------------------------------

def timings_image_path(bsp):
    """<map>_timings.png beside the BSP, or in mapping/src for a BSP among
    the game's own data (assets/baseq3), which the game build copies whole."""
    bsp = Path(bsp).resolve()
    try:
        bsp.relative_to(ASSETS.resolve())
        return SOURCE_MAPS / (bsp.stem + "_timings.png")
    except ValueError:
        return bsp.with_name(bsp.stem + "_timings.png")


def fmt_s(ms):
    return "%4.1f s" % (ms / 1000.0)


def route_times(start):
    """(run, sprint) text of one start's route: the replays' times, or the
    graph's (marked ~) where a replay did not get there."""
    out = []
    for key in ("run", "sprint"):
        if start.get(key + "_ms") is not None:
            out.append(fmt_s(start[key + "_ms"]))
        else:
            out.append("~" + fmt_s(start["graph_ms"]).strip() + "*")
    return out


START_CLASSES = {"attackers": "team_CTF_redplayer", "defenders": "team_CTF_blueplayer",
                 "players": "info_player_deathmatch"}


def timings_table(d):
    """The readable table of a mapcheck --timings JSON, as lines."""
    lines = []
    teams = d["teams"]
    stuck = []
    # markers by entity: two markers with one targetname (a copied info_null)
    # are two places, each named with its entity
    names = [m["targetname"] for m in d["markers"]]

    def key(kind, name, entity):
        return (name, entity) if kind == "marker" else (name, None)

    def label(k):
        return "%s (entity %d)" % k if k[1] is not None and names.count(k[0]) > 1 else k[0]
    by_target = {}
    for r in d["routes"]:
        by_target.setdefault(key(r.get("kind"), r["to"], r.get("entity")), []).append(r)
    order = [(s["site"], None) for s in d["sites"]] + [("%s' starts" % t, None) for t in reversed(teams)] + \
        [(m["targetname"], m["entity"]) for m in d["markers"]]
    width = max([len(t) for t in teams] + [7]) + 4 + max([len(label(o)) for o in order] + [1])
    for k in order:
        routes = by_target.get(k, [])
        target = label(k)
        if not routes:
            continue
        best = {}
        for r in routes:
            head = ("%s -> %s" % (r["team"], target)).ljust(width)
            f, s = r["fastest"], r["slowest"]
            if not r["starts"]:
                lines.append("%s no starts: place %s" % (head, START_CLASSES.get(r["team"], "starts")))
                continue
            if f is None:
                lines.append("%s cannot get there from any of its %d starts" % (head, r["starts"]))
                continue
            run, sprint = route_times(f)
            best[r["team"]] = f
            text = "%s run %s  sprint %s" % (head, run, sprint)
            more = []
            if r["starts"] > 1:
                srun, ssprint = route_times(s)
                more.append("fastest start entity %d, slowest entity %d: run %s, sprint %s"
                            % (f["entity"], s["entity"], srun.strip(), ssprint.strip()))
            else:
                more.append("start entity %d" % f["entity"])
            if r["unreached"]:
                more.append("%d of its %d starts cannot get there" % (r["unreached"], r["starts"]))
            lines.append("%s   (%s)" % (text, "; ".join(more)))
            for st in (f, s):
                for key in ("run", "sprint"):
                    if st.get(key + "_ms") is None and st[key + "_status"] not in stuck:
                        stuck.append("%s -> %s from entity %d (%s): %s" % (r["team"], target, st["entity"], key,
                                                                            st[key + "_status"]))
        if len(teams) == 2 and all(t in best for t in teams):
            a, b = (best[t]["run_ms"] if best[t]["run_ms"] is not None else best[t]["graph_ms"] for t in teams)
            if a == b:
                lead = "%s: both sides get there together" % target
            else:
                first, by = (teams[0], b - a) if a < b else (teams[1], a - b)
                lead = "%s: %s lead by %.1f s" % (target, first, by / 1000.0)
            for r in routes:
                c = r.get("contact")
                if c and r["fastest"]:
                    other = teams[1] if r["team"] == teams[0] else teams[0]
                    feet = [round(c["at"][0]), round(c["at"][1]), round(c["at"][2] + d["player_mins_z"])]
                    lead += "; the %s' route meets the %s at %s, %.1f s in (the %s there by %.1f s)" % (
                        r["team"], other, fmt_point(feet), c["team_ms"] / 1000.0, other, c["other_ms"] / 1000.0)
            lines.append(lead)
        lines.append("")
    for r in d["rotations"]:
        head = ("rotation %s -> %s" % (r["from"], r["to"])).ljust(width)
        if r.get("graph_ms") is None:
            lines.append("%s no way from site %s's plant spot to site %s" % (head, r["from"], r["to"]))
            continue
        run, sprint = route_times(r)
        lines.append("%s run %s  sprint %s   (from site %s's plant spot into %s's plant zone; the same for "
                     "both sides)" % (head, run, sprint, r["from"], r["to"]))
        for key in ("run", "sprint"):
            if r.get(key + "_ms") is None:
                stuck.append("rotation %s -> %s (%s): %s" % (r["from"], r["to"], key, r[key + "_status"]))
    if d["rotations"]:
        lines.append("")
    for s in stuck:
        # "note: the replay of" is what .github/workflows/maps.yml looks for
        lines.append("note: the replay of %s did not reach its end - the time along the map of where players "
                     "can go is shown instead, marked ~ and *" % s)
    while lines and not lines[-1]:
        lines.pop()
    return lines


# a 5 x 7 pixel font for the picture's labels: rows top to bottom, bit 4 the left column
FONT = {
    "A": (14, 17, 17, 17, 31, 17, 17), "B": (30, 17, 17, 30, 17, 17, 30), "C": (14, 17, 16, 16, 16, 17, 14),
    "D": (28, 18, 17, 17, 17, 18, 28), "E": (31, 16, 16, 30, 16, 16, 31), "F": (31, 16, 16, 30, 16, 16, 16),
    "G": (14, 17, 16, 23, 17, 17, 15), "H": (17, 17, 17, 31, 17, 17, 17), "I": (14, 4, 4, 4, 4, 4, 14),
    "J": (7, 2, 2, 2, 2, 18, 12), "K": (17, 18, 20, 24, 20, 18, 17), "L": (16, 16, 16, 16, 16, 16, 31),
    "M": (17, 27, 21, 21, 17, 17, 17), "N": (17, 17, 25, 21, 19, 17, 17), "O": (14, 17, 17, 17, 17, 17, 14),
    "P": (30, 17, 17, 30, 16, 16, 16), "Q": (14, 17, 17, 17, 21, 18, 13), "R": (30, 17, 17, 30, 20, 18, 17),
    "S": (15, 16, 16, 14, 1, 1, 30), "T": (31, 4, 4, 4, 4, 4, 4), "U": (17, 17, 17, 17, 17, 17, 14),
    "V": (17, 17, 17, 17, 17, 10, 4), "W": (17, 17, 17, 21, 21, 21, 10), "X": (17, 17, 10, 4, 10, 17, 17),
    "Y": (17, 17, 17, 10, 4, 4, 4), "Z": (31, 1, 2, 4, 8, 16, 31),
    "0": (14, 17, 19, 21, 25, 17, 14), "1": (4, 12, 4, 4, 4, 4, 14), "2": (14, 17, 1, 2, 4, 8, 31),
    "3": (31, 2, 4, 2, 1, 17, 14), "4": (2, 6, 10, 18, 31, 2, 2), "5": (31, 16, 30, 1, 1, 17, 14),
    "6": (6, 8, 16, 30, 17, 17, 14), "7": (31, 1, 2, 4, 8, 8, 8), "8": (14, 17, 17, 14, 17, 17, 14),
    "9": (14, 17, 17, 15, 1, 2, 12), " ": (0, 0, 0, 0, 0, 0, 0), ".": (0, 0, 0, 0, 0, 12, 12),
    "-": (0, 0, 0, 31, 0, 0, 0), "_": (0, 0, 0, 0, 0, 0, 31), ":": (0, 12, 12, 0, 12, 12, 0),
    ">": (8, 4, 2, 1, 2, 4, 8), "<": (2, 4, 8, 16, 8, 4, 2), "(": (2, 4, 8, 8, 8, 4, 2),
    ")": (8, 4, 2, 2, 2, 4, 8), "/": (0, 1, 2, 4, 8, 16, 0), "+": (0, 4, 4, 31, 4, 4, 0),
    "'": (12, 4, 8, 0, 0, 0, 0), ",": (0, 0, 0, 0, 12, 4, 8),
}


class Picture:
    """An RGB canvas written as a PNG with the standard library (zlib): the
    same map gives the same bytes."""

    def __init__(self, width, height, colour):
        self.w, self.h = width, height
        self.px = bytearray(bytes(colour) * (width * height))

    def put(self, x, y, c):
        if 0 <= x < self.w and 0 <= y < self.h:
            i = (y * self.w + x) * 3
            self.px[i:i + 3] = bytes(c)

    def rect(self, x0, y0, x1, y1, c):
        for y in range(max(0, y0), min(self.h, y1)):
            i = (y * self.w + max(0, x0)) * 3
            n = min(self.w, x1) - max(0, x0)
            if n > 0:
                self.px[i:i + 3 * n] = bytes(c) * n

    def dot(self, x, y, r, c):
        self.rect(x - r, y - r, x + r + 1, y + r + 1, c)

    def line(self, x0, y0, x1, y1, c, r=0):
        dx, dy = abs(x1 - x0), -abs(y1 - y0)
        sx, sy = (1 if x0 < x1 else -1), (1 if y0 < y1 else -1)
        err = dx + dy
        while True:
            self.dot(x0, y0, r, c)
            if x0 == x1 and y0 == y1:
                break
            e2 = 2 * err
            if e2 >= dy:
                err += dy
                x0 += sx
            if e2 <= dx:
                err += dx
                y0 += sy

    def circle(self, cx, cy, radius, c):
        steps = max(16, int(radius * 6))
        for k in range(steps):
            a = 2 * math.pi * k / steps
            self.put(int(round(cx + radius * math.cos(a))), int(round(cy + radius * math.sin(a))), c)

    def text(self, x, y, s, c, scale=1, outline=None):
        if outline is not None:
            for ox, oy in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (1, 1), (-1, 1), (1, -1)):
                self.text(x + ox, y + oy, s, outline, scale)
        for ch in s.upper():
            rows = FONT.get(ch, FONT[" "])
            for ry, bits in enumerate(rows):
                for rx in range(5):
                    if bits & (16 >> rx):
                        self.rect(x + rx * scale, y + ry * scale, x + (rx + 1) * scale, y + (ry + 1) * scale, c)
            x += 6 * scale
        return x

    def png(self):
        raw = b"".join(b"\0" + bytes(self.px[y * self.w * 3:(y + 1) * self.w * 3]) for y in range(self.h))

        def chunk(tag, data):
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xffffffff)
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0)) +
                chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


NO_FLOOR = (28, 30, 34)
UNREACHED = (98, 100, 106)
NEUTRAL = (232, 230, 216)
TEAM_COLOURS = {"attackers": (206, 48, 40), "defenders": (40, 92, 206), "players": (40, 150, 70)}
ROUTE_COLOURS = {"attackers": (110, 0, 0), "defenders": (0, 24, 110), "players": (0, 80, 20)}
FRONT = (255, 210, 0)
LEAD_FULL_MS = 5000          # a lead this long or longer gets the full colour


def mix(a, b, f):
    return tuple(int(round(a[i] + (b[i] - a[i]) * f)) for i in range(3))


def timings_picture(d):
    """The overhead picture: each floor column coloured by which side gets
    there first and by how much (S&D), or by how soon anyone does (FFA, TDM)."""
    cols = d["columns"]
    w, h, step = cols["w"], cols["h"], cols["step"]
    shown = []
    rle = cols["rle"]
    for i in range(0, len(rle), 2):
        shown.extend([rle[i]] * rle[i + 1])
    nodes = d["nodes"]
    teams = d["teams"]
    scale = max(1, min(4, 1200 // max(w, h, 1)))           # about 1000 pixels across
    legend = 50
    width = max(w * scale, 560)
    height = h * scale + legend
    left = (width - w * scale) // 2
    pic = Picture(width, height, NO_FLOOR)
    times = [[n[4 + t] for t in range(len(teams))] for n in nodes]
    longest = max([t for ts in times for t in ts if t >= 0] + [1])

    def colour(n):
        if n < 0:
            return NO_FLOOR
        ts = times[n]
        if all(t < 0 for t in ts):
            return UNREACHED
        if len(teams) == 1:
            return mix((246, 236, 200), (92, 56, 120), min(1.0, ts[0] / float(longest)))
        a, b = ts
        if b < 0:
            return TEAM_COLOURS[teams[0]]
        if a < 0:
            return TEAM_COLOURS[teams[1]]
        lead = b - a           # > 0: the first team (attackers) is there first
        f = min(1.0, abs(lead) / float(LEAD_FULL_MS)) ** 0.7
        return mix(NEUTRAL, TEAM_COLOURS[teams[0] if lead > 0 else teams[1]], f)

    def sign(n):
        if n < 0 or len(teams) != 2:
            return 0
        a, b = times[n]
        if a < 0 or b < 0:
            return 0
        return 1 if b > a else -1 if a > b else 0

    # the floor, rows from the north
    for j in range(h):
        y = (h - 1 - j) * scale
        for i in range(w):
            pic.rect(left + i * scale, y, left + (i + 1) * scale, y + scale, colour(shown[j * w + i]))
    # where the two sides arrive together
    if len(teams) == 2:
        for j in range(h):
            for i in range(w):
                s0 = sign(shown[j * w + i])
                if not s0:
                    continue
                for di, dj in ((1, 0), (0, 1)):
                    if i + di < w and j + dj < h and sign(shown[(j + dj) * w + i + di]) == -s0:
                        x, y = left + i * scale, (h - 1 - j) * scale
                        pic.rect(x, y, x + scale, y + scale, FRONT)

    def to_px(p):
        x = left + int((p[0] - cols["x0"]) / step * scale)
        y = int((cols["y0"] + h * step - p[1]) / step * scale)
        return x, y

    # the fastest routes to the sites, then the sites, starts, markers and contacts
    r_line = 1 if scale >= 2 else 0
    for r in d["routes"]:
        if r["kind"] != "site" or not r["fastest"]:
            continue
        pts = [to_px(wp) for wp in r["fastest"]["waypoints"]]
        for (x0, y0), (x1, y1) in zip(pts, pts[1:]):
            pic.line(x0, y0, x1, y1, ROUTE_COLOURS.get(r["team"], (0, 0, 0)), r_line)
    for s in d["sites"]:
        x, y = to_px(s["origin"])
        rad = s["radius"] / step * scale
        pic.circle(x, y, rad + 1, (0, 0, 0))
        pic.circle(x, y, rad, (255, 255, 255))
        pic.text(x - 5, y - 7, s["site"], (0, 0, 0), 2, outline=(255, 255, 255))
    for st in d["starts"]:
        x, y = to_px(st["origin"])
        pic.dot(x, y, 4, (0, 0, 0))
        pic.dot(x, y, 3, (255, 255, 255))
        pic.dot(x, y, 2, TEAM_COLOURS.get(st["team"], (0, 0, 0)))
    for m in d["markers"]:
        x, y = to_px(m["origin"])
        for k in range(4, -1, -1):
            pic.rect(x - k, y - (4 - k), x + k + 1, y + (4 - k) + 1, (0, 0, 0) if k == 4 else (255, 214, 0))
        pic.text(x + 7, y - 3, m["label"], (255, 255, 255), outline=(0, 0, 0))
    for r in d["routes"]:
        c = r.get("contact")
        if c and r["kind"] == "site":
            x, y = to_px(c["at"])
            for k in range(-4, 5):
                pic.dot(x + k, y + k, 1, (0, 0, 0))
                pic.dot(x + k, y - k, 1, (0, 0, 0))
            for k in range(-3, 4):
                pic.put(x + k, y + k, FRONT)
                pic.put(x + k, y - k, FRONT)
    # the legend
    top = h * scale + 6
    grey = (230, 230, 230)
    bar = 260
    if len(teams) == 2:
        for k in range(bar):
            lead = (1 - 2.0 * k / (bar - 1)) * LEAD_FULL_MS
            f = min(1.0, abs(lead) / float(LEAD_FULL_MS)) ** 0.7
            pic.rect(8 + k, top, 9 + k, top + 10, mix(NEUTRAL, TEAM_COLOURS[teams[0] if lead > 0 else teams[1]], f))
        pic.rect(8 + bar // 2, top, 9 + bar // 2, top + 10, FRONT)
        pic.text(8, top + 14, "%s first" % teams[0], grey)
        right = "%s first" % teams[1]
        pic.text(8 + bar - 6 * len(right), top + 14, right, grey)
        pic.text(8, top + 26, "by %d s or more at the ends" % (LEAD_FULL_MS // 1000), grey)
        pic.text(8, top + 36, "yellow: together  x: first contact", grey)
    else:
        for k in range(bar):
            pic.rect(8 + k, top, 9 + k, top + 10, mix((246, 236, 200), (92, 56, 120), k / float(bar - 1)))
        pic.text(8, top + 14, "0 s", grey)
        last = "%.1f s" % (longest / 1000.0)
        pic.text(8 + bar - 6 * len(last), top + 14, last, grey)
        pic.text(8, top + 26, "from the nearest spawn", grey)
    x = 290
    pic.rect(x - 1, top - 1, x + 11, top + 11, grey)
    pic.rect(x, top, x + 10, top + 10, UNREACHED)
    pic.text(x + 15, top + 2, "floor nobody reaches", grey)
    pic.rect(x - 1, top + 13, x + 11, top + 25, grey)
    pic.rect(x, top + 14, x + 10, top + 24, NO_FLOOR)
    pic.text(x + 15, top + 16, "no floor: walls, void", grey)
    pic.text(x, top + 30, "north up, %d units a pixel" % (step // scale), grey)
    return pic.png()


def timings_findings(out, radiant):
    """The map checker's findings for the balance review's times, said as
    check says them (of its fine lines, only the floor map's and the
    spawns'); returns (problems, notes)."""
    return say_checker(out, radiant, keep_ok=lambda msg: "peacemap timings has the routes" not in msg and (
        "movement graph" in msg or "info_player_deathmatch reaches" in msg))


def cmd_timings(args):
    path = Path(args.map)
    if not path.is_file() and path.suffix.lower() == ".bsp":
        raise EnvError("%s is not built yet - build it first (peace build %s)" % (shown(path), path.stem))
    if not path.is_file():
        raise EnvError("there is no map %s - check the name and the folder" % shown(path))
    ext = path.suffix.lower()
    if ext in (".map", ".reg"):
        mapfile, bsp = path, path.with_suffix(".bsp")
    elif ext == ".bsp":
        bsp, mapfile = path, path.with_suffix(".map")
    else:
        raise EnvError("%s is not a map - give the map's file (NAME.map) or its name" % shown(path))
    if args.gametype == "arena":
        gts, how = gametype_list("arena", path)
        gt = "sd" if "sd" in gts else gts[0]
    else:
        gt, how = args.gametype, "asked"
    image = Path(args.image) if args.image else timings_image_path(bsp)
    json_out = json_target(args.json)
    source = mapfile if mapfile.suffix.lower() == ".map" and mapfile.is_file() else None
    if REPORT.map is None:
        REPORT.begin(path, "timings")
    say("Balance review, part 1 of 2: how long players take to get places (%s, in %s)"
        % (path.stem, messages.MODE_NAMES.get(gt, gt)))
    tmp = None
    problems = []
    timed = bsp
    try:
        if ext != ".bsp" and (not bsp.is_file() or bsp.stat().st_mtime < mapfile.stat().st_mtime):
            # as check: a geometry-only build of the .map as it is now
            note("Timing a quick build of the map as it is now, made in a temporary folder (your own built map "
                 "is left alone).")
            tmp, timed = scratch_compile(mapfile)
            if timed is None:
                say("The times could not be worked out: the map did not build (see above).", 3)
                old_verdict("timings", 1, 0)
                return 1
        else:
            problems = bsp_problems(bsp, stale=ext == ".bsp")
        for p in problems:
            OUT.problem(p)
        exe = ensure_mapcheck()
        fd, json_path = tempfile.mkstemp(prefix="peacemap-timings-", suffix=".json")
        os.close(fd)
        try:
            cmd = [str(exe), "--timings", json_path, "--gametype", gt]
            if source:
                cmd += ["--map", str(source)]
            if args.grid:
                cmd += ["--grid", str(args.grid)]
            cmd.append(str(timed))
            started = time.time()
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            out = r.stdout.decode("utf-8", "replace").splitlines()
            if r.returncode not in (0, 1) or not os.path.getsize(json_path):
                raise EnvError("the map checker could not time the map (exit code %d): %s" % (
                    r.returncode, r.stderr.decode("utf-8", "replace").strip() or "it gave no reason"))
            radiant = bool(source) and checker_matches_map(out)
            if not source:
                report("numbers-not-radiants", reason="There is no map file beside the built map")
            errors, warnings = timings_findings(out, radiant)
            with open(json_path, "rb") as fh:
                d = json.loads(fh.read().decode("utf-8"))
            if json_out:
                shutil.copyfile(json_path, str(json_out))
        finally:
            os.unlink(json_path)
    finally:
        if tmp:
            shutil.rmtree(str(tmp), ignore_errors=True)
    nodes = sum(1 for n in d["nodes"] if n[3] < 0)
    say("Where players can go: %d floor spots on a %d-unit grid, %d moves; running at %d u/s (class speed 1.0), sprinting x%s "
        "for %.0f s at a time; %.1f s" % (nodes, d["grid"], len(d["edges"]), d["speed"], fmt_num(d["sprint_scale"]),
                                          d["sprint_ms"] / 1000.0, time.time() - started))
    for line in timings_table(d):
        say(review_line(line))
    data = timings_picture(d)
    image.parent.mkdir(parents=True, exist_ok=True)
    image.write_bytes(data)
    say("Picture: %s" % shown(image))
    if args.json:
        say("Where players can go and the routes, as JSON: %s" % args.json)
    errors += sum(1 for p in problems if p.severity == "problem")
    return review_part_end("timings", "Balance review, part 1 of 2 (times): %s." % counted(errors, warnings),
                           errors, warnings, args)


# ---------------------------------------------------------------------------
# audit: sight lines, head-glitch watches, power positions, perches, shortcuts
# and escapes (mapping/check/audit.c)
# ---------------------------------------------------------------------------

def audit_image_path(bsp):
    """<map>_audit.png beside the BSP (in mapping/src for one among the
    game's data), as the timings picture."""
    p = timings_image_path(bsp)
    return p.with_name(p.name[:-len("_timings.png")] + "_audit.png")


def fmt_feet(p):
    return "(%s)" % " ".join(fmt_num(round(v)) for v in p)


def audit_line_text(l):
    """One listed line: its length, and both ends with the nearest timing
    marker of each."""
    def end(p, marker, dist):
        return "%s%s" % (fmt_feet(p), " [%s, %d away]" % (marker, dist) if marker else "")
    return "%5d  %s -> %s" % (l["len"], end(l["a"], l.get("a_marker"), l.get("a_marker_dist", 0)),
                              end(l["b"], l.get("b_marker"), l.get("b_marker_dist", 0)))


AUDIT_SECONDS = re.compile(r"^mapcheck: audit: graph ([\d.]+) s; sight ([\d.]+) s \([^)]*\); "
                           r"(?:watches ([\d.]+) s \([^)]*\); )?jumps ([\d.]+) s ")


def audit_seconds(out):
    """The seconds mapcheck spent (its own line; the JSON keeps only counts,
    so it is the same every run): {"graph", "sight", "watches" (S&D only),
    "jumps"}, or {}."""
    for line in out:
        m = AUDIT_SECONDS.match(line)
        if m:
            sec = {"graph": float(m.group(1)), "sight": float(m.group(2)), "jumps": float(m.group(4))}
            if m.group(3) is not None:
                sec["watches"] = float(m.group(3))
            return sec
    return {}


def audit_rates_text(f, rates):
    """A finding's command lengths: its example's, the others it works at
    and the ones it does not (as mapcheck words it)."""
    also = [r for r in f["rates"] if r != f["msec"]]
    nots = [r for r in rates if r not in f["rates"]]
    return "at %d ms commands%s%s" % (f["msec"], "; also at %s" % ", ".join(str(r) for r in also) if also else "",
                                      "; not at %s" % ", ".join(str(r) for r in nots) if nots else "")


def audit_report(d, seconds=None):
    """The readable report of a mapcheck --audit JSON, as lines. seconds:
    audit_seconds of mapcheck's output."""
    out = []
    cost = d["cost"]
    sd = d["gametype"] == "sd"
    sec = seconds or {}

    def took(key):
        return "%.1f s" % sec[key] if key in sec else "?"
    w = d.get("watches")
    watch_cost = ""
    if w:
        watch_cost = "watches %s (%d routes, %d pairs, %d past the PVS, %d traces); " % (
            took("watches"), sum(r["routes"] for r in w["routes"]), w["pairs"], w["pvs_pairs"], w["traces"])
    out.append("cost: graph %s; sight %s (%d pairs, %d past the PVS%s, %d traces); %sjumps %s (%d take-off spots, %d "
               "aims, %d runs, %d Pmove commands)" % (
                   took("graph"), took("sight"), cost["pairs"], cost["pvs_pairs"],
                   "" if d["pvs"] else ": the BSP has no vis, so every pair was traced", cost["traces"], watch_cost,
                   took("jumps"), cost["takeoffs"], cost["aims"], cost["runs"], cost["pmoves"]))
    lim = d["limits"]
    if sd:
        pts = d["points"]
        eyes, st, cr = pts["eyes"], pts["standing"], pts["crouched"]
        body = ("top", "eye", "chest", "waist", "knee")
        out.append("sight: a line is clear to a bullet (MASK_SHOT; clip lets it through), traced from the eye that "
                   "looks; a spot sees another when its standing, crouched or prone eye (%s) sees a point of the "
                   "other's standing body box: its top, eye, chest, waist or knee (%s), or its edges as seen (%s out) "
                   "at the %s; a crouched planter's %s; feet up" % (
                       ", ".join(fmt_num(eyes[k]) for k in ("standing", "crouched", "prone")),
                       ", ".join(fmt_num(st[k]) for k in body), fmt_num(pts["edge"]),
                       ", ".join(pts["edges_at"]), ", ".join(fmt_num(cr[k]) for k in body)))
        fc = d["first_contact"]
        for key, what in (("run", "running"), ("sprint", "sprinting")):
            c = fc.get(key)
            if not c:
                out.append("first contact %-9s none: no spot either side reaches sees one the other does" % what)
                continue
            out.append("first contact %-9s %4.1f s: the attackers at %s by %.1f s and the defenders at %s by %.1f s, "
                       "%d apart" % (what, c["ms"] / 1000.0, fmt_feet(c["attackers"]), c["attackers_ms"] / 1000.0,
                                     fmt_feet(c["defenders"]), c["defenders_ms"] / 1000.0, c["len"]))
        sa = d["start_areas"]
        out.append("start areas: %s; %d lines between floor each side reaches within %.1f s of its starts (of %d pairs); "
                   "%d within %.1f s" % ("%d spawn sight lines (ERROR)" % sa["spawn_lines"] if sa["spawn_lines"] else
                                         "no start sees the other side's", sa["lines"], lim["start_area_ms"] / 1000.0,
                                         sa["pairs"], sa["info_lines"], lim["start_info_ms"] / 1000.0))
        for l in sa["examples"][:3]:
            out.append("    " + audit_line_text(l))
        ss = d["site_to_site"]
        if len(d["plant"]) == 2:
            out.append("site to site: %d of %d lines between the two plant zones%s" % (
                ss["lines"], ss["pairs"], " (WARN)" if ss["lines"] else ""))
            for l in ss["longest"][:3]:
                out.append("    " + audit_line_text(l))
        for z in d["plant"]:
            marks = ", ".join("%s %d" % (k, v) for k, v in sorted(z["from_markers"].items()) if v) or "none"
            out.append("site %s plant zone: %d crouched plant spots; seen from the attackers' start area %d, the "
                       "defenders' %d%s; from the markers: %s" % (
                           z["site"], z["spots"], z["from_attackers_start"], z["from_defenders_start"],
                           ", the other site's zone %d" % z["from_other_site"] if len(d["plant"]) == 2 else "", marks))
            if z["far_viewers"]:
                out.append("    watched from afar (WARN): %d spots %s or more away see %d%% or more of it; the most "
                           "from %s (%d spots)" % (z["far_viewers"], fmt_num(lim["far_watch"]),
                                                   round(100 * lim["watch_share"]), fmt_feet(z["far_from"]), z["far_seen"]))
            for l in z["longest"][:3]:
                out.append("    longest: " + audit_line_text(l))
        cf = d["cross_front"]
        out.append("cross-front lines: %d of %d pairs of %d-unit spots (one the attackers reach first, one the "
                   "defenders do) %s or more apart see each other%s" % (
                       cf["lines"], cf["pairs"], d["coarse"], fmt_num(cf["over"]), "; the longest:" if cf["longest"]
                       else ""))
        for l in cf["longest"]:
            out.append("    " + audit_line_text(l))
    if w:
        out.extend(audit_watch_report(w))
    j = d["jumps"]
    top = max(range(len(j["rise"])), key=lambda k: j["rise"][k])
    out.append("jumps: at %s ms commands (a standing jump rises %s at %d ms, %s at %d ms); running and sprinting, "
               "pressed on the last command on the floor or 1 to %d before, and running off; held straight, steered "
               "or air-strafed (the view %s degrees off the way it flies) in the air; and standing" % (
                   ", ".join(str(r) for r in j["rates"]), fmt_num(j["max_rise"]), top + 1,
                   fmt_num(j["rise"][j["graph_msec"] - 1]), j["graph_msec"], j["early"], fmt_num(j["strafe_deg"])))
    for kind, level, what in (("escape", "ERROR", "escapes"), ("perch", "WARN", "perches"),
                              ("shortcut", "WARN", "shortcuts")):
        fs = [f for f in d["findings"] if f["kind"] == kind]
        if not fs:
            out.append("%s (%s): none" % (what, level))
            continue
        intended = sum(1 for f in fs if f.get("marker"))
        if intended:
            out.append("%s: %d (%d %s, %d intended)" % (what, len(fs), len(fs) - intended, level, intended))
        else:
            out.append("%s (%s): %d" % (what, level, len(fs)))
        for f in fs:
            extra = ""
            if kind == "shortcut":
                extra = ", %s%.1f s sooner than the graph" % ("at least " if f["saved_at_least"] else "",
                                                              f["saved_ms"] / 1000.0)
            elif kind == "escape":
                extra = ", %s" % f["why"]
            elif f.get("marker"):
                extra = ", intended (%s)" % f["marker"]
            out.append("    at %s from %s%s: %s; %s (%d runs)" % (
                fmt_feet(f["land"]), fmt_feet(f["from"]), extra, f["how_text"], audit_rates_text(f, j["rates"]),
                f["count"]))
    return out


def audit_watch_report(w):
    """The report's head-glitch watches and power positions (the JSON's
    "watches")."""
    def one(team):
        return team[:-1] if team.endswith("s") else team

    def dest(to):
        return "route to %s" % to if len(to) == 1 else "rotation from %s to %s" % (to[0], to[2])

    def s(ms):
        return "%.1f s" % (ms / 1000.0)

    def after(ms):
        return "%s %s" % (s(abs(ms)), "after" if ms >= 0 else "before")
    out = ["watches: a spot %s to under %s from a point of the other side's routes (each start's best way to each "
           "plant zone, and both rotations), its side there %d ms before them, running and sprinting (a stop from a run "
           "%d ms, the slowest sprint-out %d, the slowest aim-in %d); a stretch: %d%% (and %d) of the points of %s of "
           "one route, running; out of their way: they get to the spot %s or more after that route's end" % (
               fmt_num(w["near"]), fmt_num(w["far"]), w["lead_ms"], w["stop_ms"], w["sprint_out_ms"], w["aim_ms"],
               round(100 * w["stretch_share"]), w["stretch_min"], s(w["stretch_ms"]), s(w["way_round_ms"]))]
    for r in w["routes"]:
        extra = ""
        if r["candidate_spots"]:
            extra = "; %d more see a stretch of it so from their own way (the last they get to: %s the route's end)" % (
                r["candidate_spots"], after(r["candidate_latest_ms"]))
        out.append("    the %s' %s: %d route%s, %d points; %d head-glitch spots%s" % (
            r["team"], dest(r["to"]), r["routes"], "" if r["routes"] == 1 else "s", r["points"],
            r["watching_spots"], extra))
    hg = w["head_glitch"]
    intended = sum(1 for a in hg if a["marker"])
    if not hg:
        out.append("head-glitch watches (WARN): none")
    elif intended:
        out.append("head-glitch watches: %d (%d WARN, %d intended)" % (len(hg), len(hg) - intended, intended))
    else:
        out.append("head-glitch watches (WARN): %d" % len(hg))
    for a in hg:
        way = "never" if a["way_round_ms"] is None else s(a["way_round_ms"]) + " after its end"
        whose = ("the best way from %d of their %d starts" % (a["routes"], a["of"]) if len(a["to"]) == 1 else
                 "from site %s's plant spot" % a["to"][0])
        out.append("    %s at %s (%s; %d spot%s, x %s to %s, y %s to %s)%s: the %s' %s (%s), %d of %d points %s to %s "
                   "(%s), %d away, %s ahead; they see his %s; he sees their %s; they get to the spot %s"
                   % ("an " + one(a["team"]) if a["team"][0] in "aeiou" else "a " + one(a["team"]), fmt_feet(a["at"]),
                      a["stance"], a["spots"], "" if a["spots"] == 1 else "s", fmt_num(a["lo"][0]), fmt_num(a["hi"][0]),
                      fmt_num(a["lo"][1]), fmt_num(a["hi"][1]),
                      ", intended (%s)" % a["marker"] if a["marker"] else "", a["runners"], dest(a["to"]), whose,
                      a["watched"], a["points"], fmt_feet(a["first"]), fmt_feet(a["last"]), s(a["stretch_ms"]),
                      a["dist"], s(a["lead_ms"]), ", ".join(a["runners_see"]), ", ".join(a["watcher_sees"]), way))
    if w["power"]:
        out.append("power positions: each side's spot that watches the most of the other side's points of one "
                   "destination while showing them the least of himself (the share of his top to knee their standing "
                   "eye sees)")
    for p in w["power"]:
        out.append("    the %s over the %s' %s: %s, %d of its %d points, showing %d%% (%d standing, %d crouched)" % (
            p["team"], p["over"], dest(p["to"]), fmt_feet(p["at"]), p["watched"], p["of"],
            round(100 - 100 * p["hidden_share"]), p["standing"], p["crouched"]))
    return out


AUDIT_FLOOR = {"attackers": (226, 196, 192), "defenders": (190, 202, 228), "players": (214, 224, 212)}
AUDIT_COLOURS = {
    "contact_run": (255, 210, 0), "contact_sprint": (255, 140, 0), "spawn": (230, 0, 0), "start": (220, 0, 220),
    "site": (0, 200, 220), "plant": (250, 250, 250), "cross": (90, 40, 140), "perch": (255, 120, 0),
    "shortcut": (0, 170, 255), "escape": (255, 0, 0), "far": (150, 255, 150), "intended": (160, 160, 160),
    "watch": (130, 70, 20),
}


def audit_picture(d):
    """The overhead picture: the floor (pale red or blue by the side there
    first, grey nobody reaches, dark none), the sites, starts and markers, and
    over it the audit's lines, head-glitch watches, power positions and
    landings, and a legend laid out to the picture's width."""
    cols = d["columns"]
    w, h, step = cols["w"], cols["h"], cols["step"]
    shown = []
    rle = cols["rle"]
    for i in range(0, len(rle), 2):
        shown.extend([rle[i]] * rle[i + 1])
    nodes = d["nodes"]
    teams = d["teams"]
    sd = d["gametype"] == "sd"
    scale = max(1, min(4, 1200 // max(w, h, 1)))
    width = max(w * scale, 640)
    left = (width - w * scale) // 2
    grey = (230, 230, 230)

    # the legend's items: (kind of swatch, colour, label), laid out first so
    # the picture is as tall as the legend needs
    items = []
    if sd:
        items += [("line", AUDIT_COLOURS["contact_run"], "first contact running"),
                  ("line", AUDIT_COLOURS["contact_sprint"], "first contact sprinting"),
                  ("line", AUDIT_COLOURS["spawn"], "spawn sight line"), ("line", AUDIT_COLOURS["start"], "start areas"),
                  ("line", AUDIT_COLOURS["site"], "site to site"),
                  ("line", AUDIT_COLOURS["plant"], "longest into a plant zone"),
                  ("cross", AUDIT_COLOURS["far"], "plant zone watched from afar (to its site)"),
                  ("line", AUDIT_COLOURS["cross"], "longest cross-front")]
    watches = d.get("watches")
    if watches:
        items += [("area", AUDIT_COLOURS["watch"], "head-glitch watch (area, line to stretch)"),
                  ("area", AUDIT_COLOURS["intended"], "head-glitch watch marked intended")]
        items += [("power", TEAM_COLOURS[t], "%s power position (its destination)" % (
            t[:-1] if t.endswith("s") else t)) for t in teams]
    items += [("dot", AUDIT_COLOURS["perch"], "perch"), ("dot", AUDIT_COLOURS["intended"], "perch marked intended"),
              ("dot", AUDIT_COLOURS["shortcut"], "shortcut"), ("cross", AUDIT_COLOURS["escape"], "escape")]
    items += [("start", TEAM_COLOURS[t], "%s start" % (t[:-1] if t.endswith("s") else t)) for t in teams]
    if sd:
        items.append(("site", None, "bomb site and radius"))
    items.append(("marker", None, "timing marker"))
    item_w = 30 + 6 * max(len(label) for _, _, label in items)
    per_row = max(1, (width - 16) // item_w)
    rows = -(-len(items) // per_row)
    if len(teams) == 2:
        floor_lines = ["floor: pale %s where the %s arrive first, pale %s the %s," % (
            "red", teams[0], "blue", teams[1]), "grey where nobody does, dark where there is none"]
    else:
        floor_lines = ["floor: pale green where players go, grey where nobody does,", "dark where there is none"]
    floor_lines.append("north up, %d units a pixel" % (step // scale))
    legend = 8 + rows * 14 + 4 + 12 * len(floor_lines) + 4
    height = h * scale + legend
    pic = Picture(width, height, NO_FLOOR)

    def colour(n):
        if n < 0:
            return NO_FLOOR
        ts = nodes[n][4:4 + len(teams)]
        reached = [t for t in ts if t >= 0]
        if not reached:
            return UNREACHED
        if len(teams) == 1:
            return AUDIT_FLOOR["players"]
        a, b = ts
        if b < 0 or (0 <= a < b):
            return AUDIT_FLOOR[teams[0]]
        if a < 0 or b < a:
            return AUDIT_FLOOR[teams[1]]
        return NEUTRAL

    for j in range(h):
        y = (h - 1 - j) * scale
        for i in range(w):
            pic.rect(left + i * scale, y, left + (i + 1) * scale, y + scale, colour(shown[j * w + i]))

    def to_px(p):
        x = left + int((p[0] - cols["x0"]) / step * scale)
        y = int((cols["y0"] + h * step - p[1]) / step * scale)
        return x, y

    def seg(a, b, c, r=0):
        (x0, y0), (x1, y1) = to_px(a), to_px(b)
        pic.line(x0, y0, x1, y1, c, r)

    def cross_px(x, y, c, k=4):
        for t in range(-k, k + 1):
            pic.dot(x + t, y + t, 1, (0, 0, 0))
            pic.dot(x + t, y - t, 1, (0, 0, 0))
        for t in range(-k + 1, k):
            pic.put(x + t, y + t, c)
            pic.put(x + t, y - t, c)

    def cross(p, c, k=4):
        cross_px(*to_px(p), c, k)

    def site_px(x, y, rad):
        pic.circle(x, y, rad + 1, (0, 0, 0))
        pic.circle(x, y, rad, (255, 255, 255))

    def start_px(x, y, c):
        pic.dot(x, y, 4, (0, 0, 0))
        pic.dot(x, y, 3, (255, 255, 255))
        pic.dot(x, y, 2, c)

    def marker_px(x, y):
        for k in range(4, -1, -1):
            pic.rect(x - k, y - (4 - k), x + k + 1, y + (4 - k) + 1, (0, 0, 0) if k == 4 else (255, 214, 0))

    def area_px(x, y, c, k=2):
        pic.rect(x - k - 1, y - k - 1, x + k + 2, y + k + 2, (0, 0, 0))
        pic.rect(x - k, y - k, x + k + 1, y + k + 1, c)

    def power_px(x, y, c):
        for k in range(6, -1, -1):
            pic.rect(x - k, y - (6 - k), x + k + 1, y + (6 - k) + 1, (0, 0, 0) if k == 6 else
                     (255, 255, 255) if k == 5 else c)

    sites = {s["site"]: s for s in d["sites"]}
    for s in d["sites"]:
        x, y = to_px(s["origin"])
        site_px(x, y, s["radius"] / step * scale)
        pic.text(x - 5, y - 7, s["site"], (0, 0, 0), 2, outline=(255, 255, 255))
    for st in d["starts"]:
        x, y = to_px(st["origin"])
        start_px(x, y, TEAM_COLOURS.get(st["team"], (0, 0, 0)))
    for m in d["markers"]:
        x, y = to_px(m["origin"])
        marker_px(x, y)
        pic.text(x + 7, y - 3, m["label"], (255, 255, 255), outline=(0, 0, 0))
    r_line = 1 if scale >= 2 else 0
    if sd:
        for l in d["cross_front"]["longest"]:
            seg(l["a"], l["b"], AUDIT_COLOURS["cross"], r_line)
        for z in d["plant"]:
            for l in z["longest"]:
                seg(l["a"], l["b"], AUDIT_COLOURS["plant"], 0)
            if z.get("far_from"):
                # the watcher: an x, a line to the site it watches and the site's letter
                site = sites.get(z["site"])
                if site:
                    seg(z["far_from"], site["origin"], AUDIT_COLOURS["far"], 0)
                cross(z["far_from"], AUDIT_COLOURS["far"], 5)
                x, y = to_px(z["far_from"])
                pic.text(x + 8, y - 3, z["site"], (255, 255, 255), outline=(0, 0, 0))
        for l in d["site_to_site"]["longest"]:
            seg(l["a"], l["b"], AUDIT_COLOURS["site"], r_line)
        for l in d["start_areas"]["examples"]:
            seg(l["a"], l["b"], AUDIT_COLOURS["start"], r_line)
        for l in d["start_areas"]["spawn"]:
            seg(l["a"], l["b"], AUDIT_COLOURS["spawn"], r_line + 1)
        for key, c in (("sprint", "contact_sprint"), ("run", "contact_run")):
            fc = d["first_contact"].get(key)
            if fc:
                seg(fc["attackers"], fc["defenders"], AUDIT_COLOURS[c], r_line)
                for p in (fc["attackers"], fc["defenders"]):
                    x, y = to_px(p)
                    pic.dot(x, y, 3, (0, 0, 0))
                    pic.dot(x, y, 2, AUDIT_COLOURS[c])
    if watches:
        # a head-glitch watch: its area's spots, and lines from its example to
        # the stretch it watches; a power position: a diamond in its side's
        # colour, with what it watches
        for a in watches["head_glitch"]:
            c = AUDIT_COLOURS["intended"] if a["marker"] else AUDIT_COLOURS["watch"]
            for p in a["spot_list"]:
                x, y = to_px(p)
                pic.rect(x - 1, y - 1, x + 2, y + 2, c)
        for a in watches["head_glitch"]:
            c = AUDIT_COLOURS["intended"] if a["marker"] else AUDIT_COLOURS["watch"]
            seg(a["at"], a["first"], c, 0)
            seg(a["at"], a["last"], c, 0)
            for p in (a["first"], a["last"]):
                x, y = to_px(p)
                pic.dot(x, y, 2, (0, 0, 0))
                pic.dot(x, y, 1, c)
            x, y = to_px(a["at"])
            area_px(x, y, c)
        places = []
        for p in watches["power"]:
            key = (p["team"], tuple(p["at"]))
            for q in places:
                if q[0] == key:
                    q[1].append(p["to"])
                    break
            else:
                places.append((key, [p["to"]]))
        labels = []
        for (team, at), tos in places:
            x, y = to_px(at)
            power_px(x, y, TEAM_COLOURS.get(team, (0, 0, 0)))
        for (team, at), tos in places:
            # a label clear of the ones before it (several sit on one roof)
            x, y = to_px(at)
            text = " ".join(tos)
            ty = y - 3
            while any(x + 9 < lx1 and lx0 < x + 9 + 6 * len(text) and ty < ly1 and ly0 < ty + 9
                      for lx0, ly0, lx1, ly1 in labels):
                ty += 10
            labels.append((x + 9, ty, x + 9 + 6 * len(text), ty + 9))
            pic.text(x + 9, ty, text, (255, 255, 255), outline=(0, 0, 0))
    for f in d["findings"]:
        c = AUDIT_COLOURS[f["kind"]]
        if f["kind"] == "perch" and f.get("marker"):
            c = AUDIT_COLOURS["intended"]
        seg(f["from"], f["land"], (0, 0, 0), r_line)
        x, y = to_px(f["land"])
        if f["kind"] == "escape":
            cross(f["land"], c, 6)
        else:
            pic.dot(x, y, 5, (0, 0, 0))
            pic.dot(x, y, 4, c)
    # the legend: as many items a row as fit, then the floor's caption
    top = h * scale + 8
    for k, (kind, c, label) in enumerate(items):
        x = 8 + (k % per_row) * item_w
        y = top + (k // per_row) * 14
        if kind == "line":
            pic.rect(x, y + 2, x + 18, y + 6, c)
        elif kind == "dot":
            pic.dot(x + 9, y + 4, 5, (0, 0, 0))
            pic.dot(x + 9, y + 4, 4, c)
        elif kind == "cross":
            cross_px(x + 9, y + 4, c, 4)
        elif kind == "start":
            start_px(x + 9, y + 4, c)
        elif kind == "site":
            site_px(x + 9, y + 4, 5)
        elif kind == "area":
            area_px(x + 9, y + 4, c)
        elif kind == "power":
            power_px(x + 9, y + 4, c)
        else:
            marker_px(x + 9, y + 4)
        pic.text(x + 24, y + 1, label, grey)
    y = top + rows * 14 + 4
    for line in floor_lines:
        pic.text(8, y, line, grey)
        y += 12
    return pic.png()


# where a finding about the map as a whole (entity 0) is: its landing, or the
# line's defenders' end; a far watch, the watcher. Radiant marks the point.
AUDIT_POINTS = [re.compile(r"^(?:\[[^]]*\] )?" + p + r"(-?[\d.]+) (-?[\d.]+) (-?[\d.]+)") for p in (
    r"PERCH: .*? at ", r"SHORTCUT: .*? comes down at ", r"ESCAPE: a jump .*? comes down at ",
    r"ESCAPE: players walk onto a sky brush: .*? at ", r"the start areas see each other: .*? the defenders at ",
    r"the sites see each other: .*? the longest ", r"site .'s plant zone is watched from afar: .*?; from ",
    r"HEAD-GLITCH WATCH: an? \w+ at ")]


def audit_point(msg):
    for r in AUDIT_POINTS:
        m = r.match(msg)
        if m:
            return tuple(float(v) for v in m.groups())
    return None


def audit_findings(out, radiant):
    """The map checker's findings for the sight lines, said as check says
    them (of its fine lines, the floor map's and the intended perches' and
    watches'; the rest are in the report); returns (problems, notes). In
    Radiant, a finding at a place (a landing, a line's end, a far watcher)
    is a point a click marks; one about an entity (a start, a site) selects
    it."""
    keep = ("movement graph", "perch ", "watch ")
    return say_checker(out, radiant, keep_ok=lambda msg: any(k in msg for k in keep), point_of=audit_point)


def json_target(path):
    """--json's file: its folder must exist (a usage problem, exit 2, found
    before mapcheck runs)."""
    if not path:
        return None
    p = Path(path)
    if not p.parent.is_dir():
        raise EnvError("--json %s: the folder %s does not exist" % (path, p.parent))
    return p


def bsp_has_pvs(bsp):
    """Whether a BSP's vis gives the audit a PVS: a visibility lump with more
    than one cluster (mapcheck culls only then, CM_NumClusters() > 1)."""
    lump = bsp_lumps(bsp)[BSP_LUMPS["visibility"]]
    return len(lump) >= 8 and struct.unpack("<i", lump[:4])[0] > 1


def cmd_audit(args):
    path = Path(args.map)
    if not path.is_file() and path.suffix.lower() == ".bsp":
        raise EnvError("%s is not built yet - build it first (peace build %s)" % (shown(path), path.stem))
    if not path.is_file():
        raise EnvError("there is no map %s - check the name and the folder" % shown(path))
    ext = path.suffix.lower()
    if ext in (".map", ".reg"):
        mapfile, bsp = path, path.with_suffix(".bsp")
    elif ext == ".bsp":
        bsp, mapfile = path, path.with_suffix(".map")
    else:
        raise EnvError("%s is not a map - give the map's file (NAME.map) or its name" % shown(path))
    if args.gametype == "arena":
        gts, how = gametype_list("arena", path)
        gt = "sd" if "sd" in gts else gts[0]
    else:
        gt, how = args.gametype, "asked"
    image = Path(args.image) if args.image else audit_image_path(bsp)
    json_out = json_target(args.json)
    source = mapfile if mapfile.suffix.lower() == ".map" and mapfile.is_file() else None
    if REPORT.map is None:
        REPORT.begin(path, "audit")
    say("Balance review, part 2 of 2: sight lines and positions (%s, in %s)"
        % (path.stem, messages.MODE_NAMES.get(gt, gt)))
    tmp = None
    problems = []
    audited = bsp
    try:
        if ext != ".bsp":
            # A .map: its geometry and full vis compiled in a temporary folder,
            # always - the sight lines need the PVS a full vis makes (a quick
            # compile's fast vis lets nearly every pair through); the mapper's
            # own .bsp is left alone
            note("Building %s as it is now, with what can be seen from where, in a temporary folder (your own "
                 "built map is left alone)." % mapfile.stem)
            tmp, audited = scratch_compile(mapfile, "bsp-vis")
            if audited is None:
                say("The sight lines could not be reviewed: the map did not build (see above).", 3)
                old_verdict("audit", 1, 0)
                return 1
        else:
            problems = bsp_problems(bsp, stale=True)
            if not bsp_has_pvs(bsp):
                note("The built map %s does not record what can be seen from where, so every pair of spots is "
                     "tried (minutes on a big map): build it with --final, or review the .map." % bsp.name)
        for p in problems:
            OUT.problem(p)
        exe = ensure_mapcheck()
        fd, json_path = tempfile.mkstemp(prefix="peacemap-audit-", suffix=".json")
        os.close(fd)
        try:
            cmd = [str(exe), "--audit", json_path, "--gametype", gt]
            if source:
                cmd += ["--map", str(source)]
            if args.grid:
                cmd += ["--grid", str(args.grid)]
            cmd.append(str(audited))
            started = time.time()
            r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
            out = r.stdout.decode("utf-8", "replace").splitlines()
            if r.returncode not in (0, 1) or not os.path.getsize(json_path):
                raise EnvError("the map checker could not review the sight lines (exit code %d): %s" % (
                    r.returncode, r.stderr.decode("utf-8", "replace").strip() or "it gave no reason"))
            radiant = bool(source) and checker_matches_map(out)
            if not source:
                report("numbers-not-radiants", reason="There is no map file beside the built map")
            errors, warnings = audit_findings(out, radiant)
            with open(json_path, "rb") as fh:
                d = json.loads(fh.read().decode("utf-8"))
            if json_out:
                shutil.copyfile(json_path, str(json_out))
        finally:
            os.unlink(json_path)
    finally:
        if tmp:
            shutil.rmtree(str(tmp), ignore_errors=True)
    for line in audit_report(d, audit_seconds(out)):
        say(review_line(line))
    data = audit_picture(d)
    image.parent.mkdir(parents=True, exist_ok=True)
    image.write_bytes(data)
    say("Picture: %s" % shown(image))
    if args.json:
        say("The review's data, as JSON: %s" % args.json)
    say("The sight lines took %.1f s to review." % (time.time() - started))
    errors += sum(1 for p in problems if p.severity == "problem")
    return review_part_end("audit", "Balance review, part 2 of 2 (sight lines): %s." % counted(errors, warnings),
                           errors, warnings, args)


# ---------------------------------------------------------------------------
# compile
# ---------------------------------------------------------------------------

COMPILE_STAGES = {
    "bsp-only": [["-meta"]],
    "bsp-vis": [["-meta"], ["-vis", "-saveprt"]],          # the audit's scratch compile: geometry and the full PVS
    "quick": [["-meta"], ["-vis", "-fast", "-saveprt"], ["-light", "-fast", "-filter"]],
    "final": [["-meta"], ["-vis", "-saveprt"],
              ["-light", "-fast", "-patchshadows", "-samples", "2", "-filter", "-bounce", "2"]],
}


def start(cmd, what, **kw):
    """subprocess.Popen, with a program that cannot be run (not executable,
    another platform's, missing) reported as an environment error."""
    try:
        return subprocess.Popen(cmd, **kw)
    except OSError as e:
        raise EnvError("cannot run %s %s: %s - check that it is this platform's program and executable "
                       "(chmod +x)" % (what, cmd[0], e))


# q3map2's line for a leak (leakfile.cpp LeakFile); it is printed only then,
# and a leak is the only time it writes <map>.lin
LEAK_LINE = "******* leaked *******"


def run_q3map2(cmd, relay, quiet=False):
    """Runs one q3map2 stage; echoes its output (quiet: keeps it, to show
    only on failure), relays its monitor frames to Radiant over our one
    connection (Radiant counts a monitored line as done when ITS connection
    closes, so each stage gets -connect to us instead), and notes a leak.
    Returns (exit code, leaked, output lines)."""
    listener = None
    if relay:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        cmd = [cmd[0], "-connect", "127.0.0.1:%d" % listener.getsockname()[1]] + cmd[1:]
    try:
        p = start(cmd, "q3map2", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    except EnvError:
        if listener:
            listener.close()
        raise
    state = {"leaked": False, "lines": []}

    def pump():
        for raw in p.stdout:
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            if line.strip() == LEAK_LINE:
                state["leaked"] = True
            state["lines"].append(line)
            if not quiet:
                print(line, flush=True)

    t = threading.Thread(target=pump, daemon=True)
    t.start()
    if listener:
        conn = None
        listener.settimeout(0.2)
        while conn is None and p.poll() is None:
            try:
                conn, _ = listener.accept()
            except socket.timeout:
                continue
        listener.close()
        if conn is not None:
            conn.settimeout(None)
            first = True
            while True:
                head = recv_exact(conn, 4)
                if head is None:
                    break
                body = recv_exact(conn, struct.unpack("<i", head)[0])
                if body is None:
                    break
                # our header already opened Radiant's stream: drop q3map2's
                if first and b"<q3map_feedback" in body:
                    first = False
                    continue
                first = False
                # q3map2's errors and its leak are level 3, which ends Radiant's
                # reading (watchbsp.cpp): sent as level 2, so the tool's own
                # explanation still arrives; the run's last line stops the
                # build. Every node starts a frame (inout.cpp xml_SendNode).
                if body.startswith(b'<message level="3">'):
                    body = b'<message level="2">' + body[len(b'<message level="3">'):]
                relay.frame(body)
            conn.close()
    rc = p.wait()
    t.join(5)
    return rc, state["leaked"], state["lines"]


def recv_exact(conn, n):
    buf = b""
    while len(buf) < n:
        try:
            chunk = conn.recv(n - len(buf))
        except OSError:
            return None
        if not chunk:
            return None
        buf += chunk
    return buf


def in_stage(path):
    return inside(path, STAGE)


def inside(path, folder):
    """Whether path is in folder (both as they resolve)."""
    try:
        Path(path).resolve().relative_to(Path(folder).resolve())
        return True
    except (ValueError, OSError):
        return False


# what each of the compiler's steps works out, in the mapper's words
STEP_NAMES = {"-meta": "the brushes, and whether the map is sealed", "-vis": "what can be seen from where",
              "-light": "the lighting"}


def compile_map(path, mode="quick", threads=None, quiet=False, relay=True, owner=None, steps_shown=False):
    """Builds the map with the compiler (q3map2) from Peace's own files only
    (the folder stage() fills); the built map (.bsp) lands beside the map.
    quiet: the compiler's own output only when it fails; steps_shown: one
    line a step even then. relay: without quiet, the compiler's messages go
    to Radiant as they come. owner: the map the mapper edits when path is a
    copy of it (check's): a leak's line and picture go beside the owner, and
    problems name it. Returns 0, or 1 when it did not build (said)."""
    mapfile = Path(path).resolve()
    owner = Path(owner).resolve() if owner else mapfile
    if mapfile.suffix.lower() not in (".map", ".reg"):
        raise EnvError("%s is not a map: build takes a .map file (or a .reg region Radiant saved)" % shown(path))
    if not mapfile.is_file():
        raise EnvError("there is no map %s" % shown(mapfile))
    if in_stage(owner) and not inside(owner, STAGE_MAPS):
        # (Radiant's own maps folder is a plain one only where no link can
        # be made: link_stage_maps; maps saved there are fine)
        report("map-in-tool-folder", Where(text=shown(owner)), file=owner.name)
    try:
        ents = read_map(mapfile)
    except (MapReadError, ValueError) as e:
        report("map-unreadable", Where(text=shown(owner)), file=owner.name, error=str(e))
        return 1
    if not ents or not any(e.prims for e in ents):
        # q3map2 crashes on a map with no brushes (exit -11)
        report("no-brushes", Where(text=shown(owner)), file=owner.name)
        return 1
    q3map2, source = resolve_q3map2()
    stage(quiet=True)
    home = q3map2_home()
    base = [str(q3map2), "-game", "quake3", "-fs_basepath", str(STAGE.resolve()), "-fs_homepath", str(home)]
    if threads:
        base += ["-threads", str(threads)]
    stages = COMPILE_STAGES[mode]
    relay = relay and not quiet
    if not quiet:
        note("Building %s (%s): %d step%s, with the compiler %s (%s)"
             % (owner.name, mode, len(stages), "" if len(stages) == 1 else "s", q3map2, source))
    started = time.time()
    for n, extra in enumerate(stages):
        cmd = base[:1] + extra[:1] + base[1:] + extra[1:] + [str(mapfile)]
        what = STEP_NAMES.get(extra[0], extra[0])
        if not quiet:
            note("Step %d of %d: %s (the compiler's options: %s)" % (n + 1, len(stages), what, " ".join(extra)))
        elif steps_shown and len(stages) > 1:
            say("  step %d of %d: %s ..." % (n + 1, len(stages), what))
        rc, leaked, lines = run_q3map2(cmd, OUT.link if relay else None, quiet)
        if rc != 0:
            if quiet:
                say("The compiler's last lines:")
                for line in lines[-40:]:
                    say("  | " + line)
            fields = {"step": n + 1, "steps": len(stages), "stepname": what}
            if rc < 0:
                report("build-crashed", Where(text=shown(owner)), signal=" (signal %d)" % -rc, **fields)
            else:
                report("build-failed", Where(text=shown(owner)), code=rc, **fields)
            return 1
        if leaked:
            lin = mapfile.with_suffix(".lin")
            if owner != mapfile and lin.is_file():
                try:
                    shutil.copy2(str(lin), str(owner.with_suffix(".lin")))     # for Radiant's File, Pointfile
                except OSError:
                    pass
            OUT.problem(leak_problem_from_line(lin, owner, sent=bool(relay and OUT.link)))
            return 1
    clear_leak(owner)
    if not quiet:
        note("Built %s in %.1f s" % (shown(mapfile.with_suffix(".bsp")), time.time() - started))
    return 0


def cmd_compile(args):
    REPORT.begin(args.map, "compile")
    mode = "bsp-only" if args.bsp_only else "final" if args.final else "quick"
    return compile_map(args.map, mode, args.threads)


# ---------------------------------------------------------------------------
# test: start the game on the map
# ---------------------------------------------------------------------------

def has_default_cfg(game, homepath):
    """Whether the engine will find baseq3/default.cfg, which it needs to
    start at all (FS_InitFilesystem: "Couldn't load default.cfg",
    code/qcommon/files.c): as a file or inside a .pk3 (retail pak0 has one)."""
    for d in [game / BASEGAME] + ([homepath / BASEGAME] if homepath else []):
        if (d / "default.cfg").is_file():
            return True
        for pk3 in sorted(d.glob("*.pk3")) if d.is_dir() else []:
            try:
                with zipfile.ZipFile(str(pk3)) as z:
                    if any(n.lower() == "default.cfg" for n in z.namelist()):
                        return True
            except (OSError, zipfile.BadZipFile):
                continue
    return False


def in_game_data(game, homepath, rels):
    """Whether any of rels (paths under baseq3/) is in the game folder or the
    homepath, loose or inside a .pk3."""
    wanted = {r.lower() for r in rels}
    for d in [game / BASEGAME] + ([homepath / BASEGAME] if homepath else []):
        if any((d / r).is_file() for r in rels):
            return True
        for pk3 in sorted(d.glob("*.pk3")) if d.is_dir() else []:
            try:
                with zipfile.ZipFile(str(pk3)) as z:
                    if any(n.lower() in wanted for n in z.namelist()):
                        return True
            except (OSError, zipfile.BadZipFile):
                continue
    return False


# cgame registers DEFAULT_MODEL "sarge" (DEFAULT_TEAM_MODEL in team games)
# and stops the client with CG_Error when it cannot (cg_local.h:119-124,
# cg_players.c:692-697). Peace ships no player model yet.
PLAYER_MODEL = ["models/players/sarge/lower.md3", "models/players/sarge/lower.mdr"]


def player_model(game, homepath):
    return in_game_data(game, homepath, PLAYER_MODEL)


def temp_basepath(game):
    """A temporary basepath for Peace-only data, which has no default.cfg:
    links (or copies) of the game folder's baseq3 entries plus a one-line
    default.cfg. The repo's assets are never written."""
    tmp = Path(tempfile.mkdtemp(prefix="peacemap-base-"))
    dst = tmp / BASEGAME
    dst.mkdir()
    for entry in sorted((game / BASEGAME).iterdir()):
        target = dst / entry.name
        try:
            os.symlink(str(entry), str(target), target_is_directory=entry.is_dir())
        except (OSError, NotImplementedError):
            if entry.is_dir():
                shutil.copytree(str(entry), str(target))
            else:
                shutil.copy2(str(entry), str(target))
    (dst / "default.cfg").write_text("// peacemap: a temporary default.cfg for Peace-only data; "
                                     "the engine refuses to start without one\n", encoding="utf-8")
    return tmp


COLOR = re.compile(r"\^[^^]")

# Console lines that say a map did not load as made, from the code that
# prints them: (pattern, the catalogue's id, its fields from the match)
LOG_PROBLEMS = [(re.compile(rx), id, fields) for rx, id, fields in [
    (r"^ERROR: (.*)", "game-stopped-map", lambda m: {"detail": m.group(1)}),       # Com_Error
    (r"^Sys_Error: (.*)", "game-stopped-map", lambda m: {"detail": m.group(1)}),
    (r"Couldn't load default\.cfg", "game-stopped-map", lambda m: {"detail": m.group(0)}),
    (r"^SND: map has no peace_bombsite", "no-sites", None),                         # g_snd.c:155
    (r"^SND: invalid or duplicate bomb site (-?\d+)", "game-removed-site",          # g_snd.c:129-131
     lambda m: {"number": m.group(1)}),
    (r"^FinishSpawningItem: (\S+) startsolid at (.*)", "game-removed-item",         # g_items.c:1061-1066
     lambda m: {"item": m.group(1), "at": checker_point(m.group(2))}),
    (r"^(\S+) doesn't have a spawn function", "unknown-entity",                     # g_spawn.c:294
     lambda m: {"classname": m.group(1)}),
    (r"^G_PickTarget: target (.*) not found", "target-missing",                      # g_utils.c:216
     lambda m: {"target": m.group(1)}),
    (r"^(func_train .*|Train corner .*|path_corner with no targetname.*|untargeted .*|.* is a bad target|"
     r"Couldn't find teleporter destination|.*has random >= wait|Couldn't find target for misc_partal_surface)$",
     "game-said", lambda m: {"detail": m.group(1)}),
    # the game's own map warnings (g_utils.c:255, g_items.c:1110-1180); the
    # engine's other WARNING lines (sound, network, ...) are not the map's
    (r"^WARNING: (Entity used itself\.|No team_\w+ in map)", "game-said", lambda m: {"detail": m.group(1)}),
    (r"spawndummy: (.*)", "game-said", lambda m: {"detail": "the training dummy: " + m.group(1)}),
    (r"Received signal (\d+)", "game-crashed", lambda m: {"signal": m.group(1)}),
]]


NO_DISPLAY = re.compile(r"SDL_Init\( SDL_INIT_VIDEO \) FAILED|GLimp_Init\(\) - could not load OpenGL")
# a module that is there but does not load (another platform's, a broken
# build): sv_game.c, cl_cgame.c and cl_ui.c stop with this
NO_MODULE = re.compile(r"VM_Create on (\w+) failed")


def scan_log(lines, name, gt, dedicated, log="the output above"):
    """What the game's output says went wrong with the map, as problems.
    log: where the whole output is, for the fixes."""
    found = []
    loaded = False
    begun = 0
    where = Where(text="while the game ran %s" % name)
    for raw in lines:
        line = COLOR.sub("", raw).strip()
        if NO_DISPLAY.search(line):
            raise EnvError("the game could not open a window (%s) - play the map from your own desktop, not over "
                           "a remote connection" % line)
        m = NO_MODULE.search(line)
        if m:
            raise EnvError("the game could not load its %s part (\"%s\"; the lines above say why) - build the "
                           "game again, then run peace setup to see that the tool finds it" % (m.group(1), m.group(0)))
        if line == "------- Game Initialization -------":
            loaded = True
        if line.startswith("ClientBegin: "):
            begun += 1
        for rx, id, fields in LOG_PROBLEMS:
            m = rx.search(line)
            if not m:
                continue
            if id == "game-crashed" and m.group(1) in ("2", "15"):    # ours: SIGTERM, or Ctrl+C
                break
            if gt != GT_SND and id == "no-sites":
                break
            f = fields(m) if fields else {}
            f.setdefault("log", log)
            found.append(Problem(id, where, **f))
            break
    if not loaded:
        found.append(Problem("game-never-started", where, map=name, log=log))
    elif dedicated and begun < 2:
        found.append(Problem("dummy-missing", where, count=begun, log=log))
    return found


def test_setup(args, report=True):
    """What test needs besides the map, checked before anything runs (so
    playtest finds a setup problem before it compiles): the game folder with
    the binary and its modules, the homepath and, for the client, a display
    and a player model. Returns (game, binary, homepath, homepath explicit).
    report: say which game folder was found when none is configured."""
    want = "ioq3ded" if args.dedicated else "ioquake3"
    game, gsource = resolve_game(binary=want, report=report)
    binary = game / (want + EXE)
    if not binary.is_file():
        others = [str(c) for c in game_candidates(want) if not same_folder(c, game)]
        raise EnvError("no %s in the game folder %s [%s]: %s" % (
            binary.name, game, gsource,
            "Peace builds that have one: %s (peacemap.py config --game DIR)" % ", ".join(others) if others else
            "build the client too (-DBUILD_CLIENT=ON)%s" % ("" if args.dedicated else
                                                            ", or use 'test --dedicated', which needs ioq3ded")))
    home, hsource, explicit = resolve_homepath()
    if not home:
        raise EnvError("no homepath: set one with 'peacemap.py config --homepath DIR'")
    missing = missing_modules(game, home, SERVER_MODULES if args.dedicated else CLIENT_MODULES)
    if missing:
        raise EnvError("the game folder %s [%s] has no %s in its baseq3, so the engine cannot run a map: build the "
                       "whole project (cmake --build), or name a complete build with 'peacemap.py config --game DIR'"
                       % (game, gsource, ", ".join("%s module (%s%s or vm/%s.qvm)" % (m, m, DLL_EXT, m)
                                                   for m in missing)))
    if not args.dedicated:
        if not (WINDOWS or MACOS or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")):
            raise EnvError("no display (DISPLAY and WAYLAND_DISPLAY are unset): run test from your desktop "
                           "session, or use 'test --dedicated', which needs no display")
        if not player_model(game, home):
            raise EnvError(
                "the client cannot start a map here: cgame needs a player model, models/players/sarge/ "
                "(DEFAULT_MODEL, code/cgame/cg_local.h:119; it stops with \"DEFAULT_MODEL ... failed to "
                "register\"), and neither %s nor %s has one, loose or in a .pk3. Peace ships no player model "
                "(nor fonts and menu art) yet. Put your own Quake 3 pak0.pk3 in %s - the game folder only, never "
                "assets/baseq3 or the stage - or check the map without a client: 'test --dedicated'"
                % (game / BASEGAME, home / BASEGAME, game / BASEGAME))
    return game, binary, home, explicit


def cmd_test(args, setup=None):
    target = Path(args.map).resolve()
    bsp = target if target.suffix.lower() == ".bsp" else target.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s is not built yet - build it first (peace build %s)" % (shown(bsp), bsp.stem))
    if REPORT.map is None:
        REPORT.begin(bsp, "test")
    # about the built map, not the run: said first, counted with the game's
    pre = bsp_problems(bsp)
    for p in pre:
        OUT.problem(p)
    name = bsp.stem
    gt = GAMETYPES[args.gametype]
    game, binary, home, explicit = setup or test_setup(args)
    # the engine searches the homepath before the basepath, so this copy wins
    copies = [(bsp, home / BASEGAME / "maps" / bsp.name)]
    arena = find_beside(bsp, "scripts", name, (".arena",))
    if arena:
        copies.append((arena, home / BASEGAME / "scripts" / arena.name))
    shot = find_beside(bsp, "levelshots", name, LEVELSHOT_EXTS)
    if shot:
        copies.append((shot, home / BASEGAME / "levelshots" / shot.name))
    if bsp.parent.resolve() == (game / BASEGAME / "maps").resolve():
        copies = []                    # the game's own map: nothing to copy
    for s, d in copies:
        d.parent.mkdir(parents=True, exist_ok=True)
        if s.resolve() != d.resolve():
            shutil.copy2(str(s), str(d))
        note("copied %s -> %s" % (s.name, d))
    basepath = game
    tmp = None
    if not has_default_cfg(game, home):
        tmp = temp_basepath(game)
        basepath = tmp
        note("%s has no default.cfg (Peace-only data): using the temporary basepath %s" % (game / BASEGAME, tmp))
    cmd = [str(binary), "+set", "fs_basepath", str(basepath)]
    if explicit or args.dedicated:
        if WINDOWS or MACOS:
            cmd += ["+set", "fs_homepath", str(home)]
        else:
            # On Linux fs_homepath would move the config and state folders
            # too (~/.config/Quake3 with q3config.cfg, the binds); maps are
            # read from the data folder, which fs_homedatapath alone moves
            # (code/qcommon/files.c FS_Startup and FS_InitFilesystem)
            cmd += ["+set", "fs_homedatapath", str(home)]
    # no botlib: Peace ships no bot files, and the client would print
    # "bot library used before being setup" every frame
    cmd += ["+set", "bot_enable", "0"]
    if args.dedicated:
        # no network ports; two training dummies (g_svcmds.c
        # Svcmd_SpawnDummy_f) so spawns and the S&D round really start
        cmd += ["+set", "net_enabled", "0"]
    cmd += ["+set", "sv_pure", "0", "+set", "vm_game", "0", "+set", "vm_cgame", "0", "+set", "vm_ui", "0",
            "+set", "g_gametype", str(gt), "+devmap", name]
    if args.dedicated:
        cmd += (["+spawndummy", "red", "+spawndummy", "blue"] if gt >= GT_TEAM else ["+spawndummy", "+spawndummy"])
    note("starting %s" % " ".join('"%s"' % c if " " in c else c for c in cmd))
    lines = []
    try:
        p = start(cmd, "the game", cwd=str(game), stdin=subprocess.PIPE if args.dedicated else None,
                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)

        def pump():
            for raw in p.stdout:
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                lines.append(line)
                print(line, flush=True)

        t = threading.Thread(target=pump, daemon=True)
        t.start()
        if args.dedicated:
            deadline = time.time() + args.seconds
            while time.time() < deadline and p.poll() is None:
                time.sleep(0.2)
            if p.poll() is None:
                try:
                    p.stdin.write(b"quit\n")          # the console reads stdin (code/sys/con_tty.c)
                    p.stdin.flush()
                except OSError:
                    pass
                try:
                    p.wait(5)
                except subprocess.TimeoutExpired:
                    p.terminate()
        p.wait()
        t.join(5)
    finally:
        if tmp:
            shutil.rmtree(str(tmp), ignore_errors=True)
    found = scan_log(lines, name, gt, args.dedicated)
    for problem in found:
        OUT.problem(problem)
    found = pre + found
    errors = sum(1 for f in found if f.severity == "problem")
    notes = len(found) - errors
    mode = MENU.get(args.gametype, args.gametype)
    if args.dedicated:
        if errors:
            say("Tried %s in %s for %d s on a server: %s." % (name, mode, args.seconds, counted(errors, notes)), 3)
        else:
            say("Tried %s in %s for %d s on a server: it loaded, %s." % (name, mode, args.seconds,
                                                                         counted(0, notes)))
    elif errors:
        say("Played %s in %s: %s (the game's output is above)." % (name, mode, counted(errors, notes)), 3)
    else:
        say("Played %s in %s: it loaded, %s; the game closed (exit code %s)."
            % (name, mode, counted(0, notes), p.returncode))
    old_verdict("test", errors, notes)
    return 1 if errors else 0


# ---------------------------------------------------------------------------
# install, ci
# ---------------------------------------------------------------------------

def cmd_install(args):
    target = Path(args.map).resolve()
    bsp = target if target.suffix.lower() == ".bsp" else target.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s is not built yet - build it first (peace build %s --final)" % (shown(bsp), bsp.stem))
    REPORT.begin(bsp, "install")
    into = Path(args.into).resolve() if args.into else ASSETS
    name = bsp.stem
    stale = newer_source(bsp)
    if stale:
        OUT.problem(stale_problem(bsp, stale))
        say("Not installed: build it again first (peace build %s --final)." % name, 3)
        return 1
    leak = leak_problem(bsp)
    if leak:
        OUT.problem(leak)
        say("Not installed: the map leaks (above).", 3)
        return 1
    vis, light = bsp_vis_light(bsp)
    if not (vis and light):
        say("Not installed: %s was built without %s - build it with full lighting first (peace build %s "
            "--final)." % (bsp.name, "lighting or what can be seen from where" if not (vis or light) else
                           "what can be seen from where" if not vis else "lighting", name), 3)
        return 1
    # the built map, checked as it will be played: its textures (the built
    # map's own), entities and movement for the modes its menu entry lists
    if check(bsp, "arena"):
        say("Not installed: fix the problems above, build it again and install again.", 3)
        return 1
    copies = [(bsp, into / "maps" / bsp.name)]
    arena = find_beside(bsp, "scripts", name, (".arena",))
    shot = find_beside(bsp, "levelshots", name, LEVELSHOT_EXTS)
    if arena:
        copies.append((arena, into / "scripts" / arena.name))
    else:
        warn("no %s.arena: the map will not be in the server menu's list" % name)
    if shot:
        copies.append((shot, into / "levelshots" / shot.name))
    else:
        warn("no levelshot %s.tga: the menu shows no picture for it" % name)
    for s, d in copies:
        d.parent.mkdir(parents=True, exist_ok=True)
        if s.resolve() != d.resolve():
            if d.is_file() and not same_file_bytes(s, d):
                note("%s is being replaced: the old one is kept as %s" % (d, backup_copy(d)))
            shutil.copy2(str(s), str(d))
        note("installed %s" % d)
    home, _, _ = resolve_homepath()
    if home and (home / BASEGAME / "maps" / bsp.name).is_file():
        warn("%s also has %s from 'test': the engine prefers the homepath's copy - delete it once you are done "
             "testing" % (home / BASEGAME / "maps", bsp.name))
    if into == ASSETS:
        note("commit them; the peace_assets CMake target copies assets/baseq3 into the game folder on the "
             "next build")
    return 0


def cmd_playtest(args):
    """compile --quick, check, then test: the Build menu's one-step entry.
    One command, so the steps are gated the same way whether or not Radiant
    monitors the build (a monitored line has no shell for &&)."""
    mapfile = Path(args.map)
    setup = test_setup(args)            # a setup problem stops it before the compile
    if compile_map(mapfile, "quick"):
        return 1
    if check(mapfile, args.gametype):
        say("Not played: the check found problems (above), so the game was not started.", 3)
        return 1
    args.map = str(mapfile.with_suffix(".bsp"))
    return cmd_test(args, setup)


def is_autosave(path):
    """Radiant's autosaves: <name>.autosave.map beside a named map, and
    maps/autosave.map for an unnamed one (radiant/autosave.cpp)."""
    n = Path(path).name.lower()
    return n == "autosave.map" or n.endswith(".autosave.map")


def cmd_ci(args):
    stage()
    ensure_mapcheck()
    resolve_q3map2()
    maps = sorted(m for m in SOURCE_MAPS.glob("*.map") if not is_autosave(m))
    if not maps:
        raise EnvError("there are no example maps in %s - get a fresh copy of Peace (git pull)" % shown(SOURCE_MAPS))
    results = []
    for m in maps:
        # each example's problems go to its own problems file
        REPORT.begin(m, "ci")
        arena, block = arena_block(m)
        if not block:
            # an example is checked in the modes its menu entry offers, so it needs one
            say("")
            say("The example %s:" % m.stem)
            report("no-menu-entry", Where(text="the map %s" % m.name), name=m.stem)
            results.append((m.stem, "-", "has no menu entry"))
            REPORT.finish(1)
            continue
        gts, _ = gametype_list("arena", m)
        label = ",".join(gts)
        say("")
        say("The example %s, in %s (as its menu entry %s offers):" % (m.stem, messages.modes_text(gts), arena.name))
        rc = compile_map(m, "quick", args.threads)
        if rc:
            results.append((m.stem, label, "did not build"))
            REPORT.finish(1)
            continue
        rc = check(m, "arena")
        results.append((m.stem, label, "has problems" if rc else "fine"))
        REPORT.finish(rc)
    say("")
    say("The examples:")
    for name, gt, result in results:
        say("  %-28s %-11s %s" % (name, gt, result), 1 if result == "fine" else 2)
    failed = sum(1 for r in results if r[2] != "fine")
    say("ci: %s (%d of %d maps failed)" % ("FAIL" if failed else "PASS", failed, len(results)),
        3 if failed else 1)
    return 1 if failed else 0


# ---------------------------------------------------------------------------
# The mapper's commands: setup, new, edit, build, play, check, add-to-game,
# remove-from-game, balance, window. Built on the functions above. The older
# names (config, editor, stage, radiant, compile, lint, rules, physics,
# timings, audit, test, playtest, install, ci) still work; --help lists only
# these.
# ---------------------------------------------------------------------------

SCRIPTS = MAPPING / "scripts"           # .arena files: a map's entry in the game's menu
LEVELSHOTS = MAPPING / "levelshots"     # the menu's pictures
BACKUPS = MAPPING / "backups"           # a copy of whatever the tool replaced that someone may have edited
ADDED = MAPPING / ".added"              # what add-to-game did, so remove-from-game can undo it exactly
PLAY_LOG = MAPPING / ".play" / "last-game.log"
WINDOW = TOOLS / "peacemap_window.py"
MODES = ("sd", "tdm", "ffa")            # the mapper's names for the game modes
ARENA_TYPE = {"sd": "snd", "tdm": "team", "ffa": "ffa"}      # their .arena "type" words (ui_startserver.c)
DUMMY_NAME = "MNACulate"                # spawndummy's player (g_svcmds.c Svcmd_SpawnDummy_f)
NAME_MAX = 40


def generators():
    """mapgen.py and make_levelshot.py, beside this file."""
    sys.dont_write_bytecode = True
    if str(TOOLS) not in sys.path:
        sys.path.insert(0, str(TOOLS))
    import mapgen
    import make_levelshot
    return mapgen, make_levelshot


def shown(path):
    """A path as the mapper reads it: from the repo's top when inside it."""
    p = Path(path)
    try:
        return str(p.resolve().relative_to(REPO.resolve()))
    except (ValueError, OSError):
        return str(p)


def map_folders():
    """Where a bare map name is looked up, in order: the mapper's maps, the
    examples, and Radiant's own maps folder where it could not be made a
    link to mapping/maps (link_stage_maps)."""
    folders = [MY_MAPS, SOURCE_MAPS]
    if STAGE_MAPS.is_dir() and not is_link(STAGE_MAPS):
        folders.append(STAGE_MAPS)
    return folders


def map_name(text):
    """A map's file name from what the mapper typed: lower case letters,
    digits and _ (spaces, dashes and dots become _), starting with a letter."""
    s = re.sub(r"[\s\-.]+", "_", str(text).strip().lower())
    s = re.sub(r"[^a-z0-9_]", "", s)
    s = re.sub(r"_+", "_", s).strip("_")[:NAME_MAX].strip("_")
    if s and not s[0].isalpha():
        s = ("map_" + s)[:NAME_MAX]
    return s


def long_name(text):
    """The name players see in the menu: as typed when it has capitals,
    else each word capitalised (dust_yard -> Dust Yard)."""
    text = str(text).replace('"', "'")
    words = [w for w in re.split(r"[\s_]+", text) if w]
    if text != text.lower():
        return " ".join(words)
    return " ".join(w[:1].upper() + w[1:] for w in words)


def resolve_map(value):
    """The map a command names: the path of a .map or .bsp (spaces and all),
    or a bare name, looked up as NAME.map, then NAME.bsp, in map_folders()."""
    raw = str(value).strip().strip('"')
    if not raw:
        raise EnvError("give the map's name, for example: peace play dust_yard")
    p = Path(raw).expanduser()
    if p.is_file():
        return p.resolve()
    if "/" in raw or "\\" in raw:
        raise EnvError("there is no file %s - check the name and the folder" % p)
    ext = p.suffix.lower() if p.suffix.lower() in (".map", ".bsp") else ""
    stem = raw[:-len(ext)] if ext else raw
    for name in dict.fromkeys([stem, map_name(stem)]):
        for folder in map_folders():
            for e in ([ext] if ext else [".map", ".bsp"]):
                c = folder / (name + e)
                if c.is_file():
                    return c.resolve()
    raise EnvError("there is no map called %s in mapping/maps (your maps) or mapping/src (the examples) - "
                   "make one with: peace new %s" % (raw, map_name(stem) or "NAME"))


def source_of(path, doing):
    """The .map of a resolved map: itself, or the one beside a .bsp."""
    if path.suffix.lower() in (".map", ".reg"):
        return path
    m = path.with_suffix(".map")
    if m.is_file():
        return m
    raise EnvError("%s has no .map beside it, so there is nothing to %s - name the .map instead"
                   % (path.name, doing))


def is_example(path):
    return same_folder(Path(path).parent, SOURCE_MAPS)


def name_taken(name):
    """The first file that already uses a map name (in the mapper's maps, the
    examples, the menu entries and pictures, the game's own maps), or None."""
    places = [MY_MAPS / (name + ".map"), MY_MAPS / (name + ".bsp"), SOURCE_MAPS / (name + ".map"),
              SCRIPTS / (name + ".arena"), ASSETS / "maps" / (name + ".bsp"),
              ASSETS / "scripts" / (name + ".arena"), STAGE_MAPS / (name + ".map")]
    places += [d / (name + e) for d in (LEVELSHOTS, ASSETS / "levelshots") for e in LEVELSHOT_EXTS]
    for p in places:
        if p.exists():
            return p
    return None


def free_name(base):
    """base_2, base_3 ... the first that name_taken() does not find."""
    n = 2
    while True:
        name = "%s_%d" % (base[:NAME_MAX - 1 - len(str(n))], n)
        if not name_taken(name):
            return name
        n += 1


def write_new(path, data):
    """Writes a file that must not exist yet (never over anything)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    try:
        with open(str(path), "xb") as f:
            f.write(data)
    except FileExistsError:
        raise EnvError("%s already exists, and the tool never writes over a file - pick another name"
                       % shown(path))


def arena_text(name, longname, modes):
    """A map's .arena block, in the format of mapping/scripts' (q3_ui
    ui_gameinfo.c reads map, longname and type)."""
    return ('{\n\tmap\t\t"%s"\n\tlongname\t"%s"\n\ttype\t\t"%s"\n}\n'
            % (name, longname.replace('"', "'"), " ".join(ARENA_TYPE[g] for g in modes)))


def parse_modes(text):
    """--modes: sd, tdm and ffa (snd and team too), any order, at least one."""
    alias = {"sd": "sd", "snd": "sd", "s&d": "sd", "tdm": "tdm", "team": "tdm", "ffa": "ffa"}
    words = [w for w in re.split(r"[\s,;+/]+", (text or "").lower()) if w]
    wrong = [w for w in words if w not in alias]
    if wrong or not words:
        raise EnvError("modes are sd (Search and Destroy), tdm (Team Deathmatch) and ffa (Free For All), "
                       "separated by commas, for example --modes sd,tdm%s"
                       % (" - not %s" % ", ".join(wrong) if wrong else ""))
    return list(dict.fromkeys(alias[w] for w in words))


def map_modes(path):
    """The modes a map is set up for: its .arena's, in the .arena's order;
    with no .arena, what its entities allow (sites and team starts: S&D;
    deathmatch spots: TDM and FFA)."""
    _, block = arena_block(path)
    if block:
        found = [ARENA_WORDS[w] for w in block.get("type", "").lower().split() if w in ARENA_WORDS]
        if found:
            return list(dict.fromkeys(found))
    try:
        ents = load_entities(path)[0]
    except Exception:
        return ["sd"]
    classes = {e.classname for e in ents}
    modes = []
    if "peace_bombsite" in classes and classes & {"team_CTF_redplayer", "team_CTF_blueplayer"}:
        modes.append("sd")
    if classes & {"info_player_deathmatch", "info_player_start"}:
        modes += ["tdm", "ffa"]
    return modes or ["sd"]


# --- setup ------------------------------------------------------------------

def windows_build_line():
    return ("in the x64 Native Tools Command Prompt for VS run  cd /d %s  and then  "
            "cmake --build out\\build\\x64-Debug --clean-first" % REPO)


def game_build_fix():
    """One line: how to build the game the usual way."""
    if WINDOWS:
        return "build the game once with your usual build: " + windows_build_line()
    return ("build the game once: cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DBUILD_GAME_QVMS=OFF && "
            "cmake --build build -j4")


def no_screen():
    return not (WINDOWS or MACOS or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY"))


def play_setup(dedicated):
    """test_setup for play, in plain words: (game, binary, home folder,
    whether the home folder was set by hand)."""
    want = "ioq3ded" if dedicated else "ioquake3"
    game, _ = resolve_game(required=False, report=False, binary=want)
    if not game or not (game / (want + EXE)).is_file():
        raise EnvError("there is no build of the game to play in: " + game_build_fix())
    home, _, explicit = resolve_homepath()
    if not home:
        raise EnvError("the game's own folder for your files (APPDATA\\Quake3 on Windows) cannot be found: "
                       "set APPDATA, or run the game once")
    missing = missing_modules(game, home, SERVER_MODULES if dedicated else CLIENT_MODULES)
    if missing:
        raise EnvError("the game in %s is missing parts (%s): %s" % (shown(game), ", ".join(missing),
                                                                    game_build_fix()))
    if not dedicated:
        if no_screen():
            raise EnvError("there is no screen for the game's window here: play from your desktop")
        if not player_model(game, home):
            raise EnvError("the game in %s has no player model, so it cannot show you in a map: copy your own "
                           "Quake 3 pak0.pk3 into %s (only there, never into the repo)"
                           % (shown(game), game / BASEGAME))
    return game, game / (want + EXE), home, explicit


def setup_items(get=True):
    """What the tool needs, each {id, name, ready, detail, fix}: Python with
    Tk, the editor, a game build that can show a map, and the map checker.
    get: fetch the editor and build the checker when they are missing."""
    items = []

    def item(key, name, ready, detail, fix=None):
        items.append({"id": key, "name": name, "ready": bool(ready), "detail": detail,
                      "fix": None if ready else fix})

    v = sys.version_info
    try:
        import tkinter
        tk = str(tkinter.TkVersion)
    except Exception:
        tk = None
    version = "%d.%d.%d" % (v[0], v[1], v[2])
    if v < (3, 9):
        item("python", "Python", False, "Python %s is too old" % version,
             "get Python 3.9 or newer from https://www.python.org/downloads/ (tick \"Add python.exe to PATH\")")
    elif not tk:
        item("python", "Python", False, "Python %s, but without Tk, which the tool's window needs" % version,
             "run the Python installer from python.org again, choose Modify and tick \"tcl/tk and IDLE\""
             if WINDOWS else "install Tk for Python, for example: sudo apt install python3-tk")
    else:
        item("python", "Python", True, "Python %s with Tk %s" % (version, tk))

    layout, _ = resolve_nrc(required=False)
    problem = None
    if not (layout and layout.get("q3map2")) and get:
        try:
            cmd_editor(argparse.Namespace(dir=None, build=False, force=False))
            layout, _ = resolve_nrc(required=False)
        except EnvError as e:
            problem = str(e)
    if layout and layout.get("q3map2"):
        item("editor", "Editor", True, "NetRadiant-custom in %s" % shown(layout["folder"]))
    else:
        item("editor", "Editor", False,
             "NetRadiant-custom (Radiant, the map editor) is not here yet" + (": %s" % problem if problem else ""),
             "run setup again with an internet connection: it downloads the editor (about 40 MB) into "
             "mapping/.nrc" if get or not problem else problem)

    game, _ = resolve_game(required=False, report=False, binary="ioquake3")
    build_fix = game_build_fix()
    if not game or not (game / ("ioquake3" + EXE)).is_file():
        item("game", "Game", False, "no build of the game found", build_fix)
    else:
        home, _, _ = resolve_homepath()
        missing = missing_modules(game, home, CLIENT_MODULES)
        if missing:
            item("game", "Game", False, "the game in %s is missing parts (%s)" % (shown(game), ", ".join(missing)),
                 build_fix)
        elif not player_model(game, home):
            item("game", "Game", False, "the game in %s has no player model, so it cannot show you in a map"
                 % shown(game),
                 "copy your own Quake 3 pak0.pk3 into %s (only there, never into the repo)" % (game / BASEGAME))
        else:
            item("game", "Game", True, "the game in %s" % shown(game))

    # beside the game first (the game's own build makes it), then the tool's
    # own in out/build/mapcheck, built now when neither is up to date
    found, fresh = find_mapcheck()
    exe, problem = (found, None) if found and fresh else (None, None)
    if not exe and get:
        try:
            exe = build_mapcheck()
        except EnvError as e:
            problem = str(e)
    if exe:
        item("checker", "Checker", True, "the map checker, %s" % shown(exe))
    elif not get:
        item("checker", "Checker", False,
             "the map checker is older than the game's code" if found else "the map checker is not built yet",
             "run setup without --no-get: it builds the checker (well under a minute)")
    else:
        item("checker", "Checker", False,
             "the map checker could not be built" + ("; the older one in %s is used until it can"
                                                     % shown(found) if found else ""),
             problem)
    return items


def cmd_setup(args):
    if args.json:
        import contextlib
        with contextlib.redirect_stdout(sys.stderr):        # the JSON alone on stdout
            items = setup_items(get=not args.no_get)
        ready = all(i["ready"] for i in items)
        print(json.dumps({"ready": ready, "items": items}, indent=2))
        return 0 if ready else 1
    items = setup_items(get=not args.no_get)
    say("Peace map tool: what it needs")
    for i in items:
        say("  %-8s %s: %s" % (i["name"], "ready" if i["ready"] else "NOT READY", i["detail"]),
            1 if i["ready"] else 2)
        if i["fix"]:
            say("           to fix it: %s" % i["fix"], 2)
    if all(i["ready"] for i in items):
        say("All ready. Make a map with: peace new NAME")
        return 0
    say("Not ready yet: fix what is marked NOT READY, then run setup again.", 3)
    return 1


# --- new and edit -------------------------------------------------------------

def cmd_new(args):
    mapgen, shots = generators()
    typed = " ".join(args.name).strip()
    name = map_name(typed)
    if not name:
        raise EnvError("give the new map a name, for example: peace new dust_yard")
    modes = parse_modes(args.modes)
    taken = name_taken(name)
    if taken:
        raise EnvError("there is already a map called %s (%s) - pick another name, for example: peace new %s"
                       % (name, shown(taken), free_name(name)))
    longname = long_name(typed)
    try:
        room = mapgen.build_room(longname, modes, args.size)
        data = room.render(header=mapgen.ROOM_HEADER).encode("utf-8")
    except (mapgen.MapError, ValueError) as e:
        raise EnvError("the new room could not be made: %s" % e)
    mapfile = MY_MAPS / (name + ".map")
    arena = SCRIPTS / (name + ".arena")
    shot = LEVELSHOTS / (name + ".tga")
    write_new(mapfile, data)
    write_new(arena, arena_text(name, longname, modes).encode("utf-8"))
    shots.draw_map_levelshot(mapfile, longname, shot)
    parts = ["8 attacker and 8 defender spawns", "bomb sites A and B"] if "sd" in modes else []
    if set(modes) - {"sd"}:
        parts.append("8 spawns for %s" % " and ".join(MENU[g] for g in modes if g != "sd"))
    parts.append("a spectator view")
    say("Made %s (\"%s\"), a %s room for %s: closed and lit, with %s and %s."
        % (name, longname, args.size, " and ".join(MENU[g] for g in modes), ", ".join(parts[:-1]), parts[-1]))
    say("  the map:          %s" % shown(mapfile))
    say("  its menu entry:   %s and the picture %s" % (shown(arena), shown(shot)))
    say("Next: peace edit %s to change it in Radiant, or peace play %s to walk around in it." % (name, name))
    if args.edit:
        return cmd_radiant(argparse.Namespace(map=str(mapfile)))
    return 0


def copy_map(src, as_name=None):
    """A copy of the map src in mapping/maps, under as_name or the first free
    <name>_copy, with its own menu entry and picture. Returns the copy."""
    mapgen, shots = generators()
    if as_name:
        name = map_name(as_name)
        if not name:
            raise EnvError("give the copy a name, for example: --as my_starter")
        taken = name_taken(name)
        if taken:
            raise EnvError("there is already a map called %s (%s) - pick another name" % (name, shown(taken)))
        longname = long_name(as_name)
    else:
        name = map_name(src.stem + "_copy")
        if name_taken(name):
            name = free_name(name)
        _, block = arena_block(src)
        longname = "%s copy" % (block.get("longname") if block and block.get("longname") else long_name(src.stem))
    modes = map_modes(src)
    data = src.read_bytes()
    first, sep, rest = data.partition(b"\n")
    if first.rstrip(b"\r") == mapgen.HEADER.encode("ascii"):
        # the example's "do not hand-edit" line: the copy is the mapper's
        data = mapgen.ROOM_HEADER.encode("ascii") + sep + rest
    dest = MY_MAPS / (name + ".map")
    write_new(dest, data)
    write_new(SCRIPTS / (name + ".arena"), arena_text(name, longname, modes).encode("utf-8"))
    shot = LEVELSHOTS / (name + ".tga")
    try:
        if not shot.exists():
            shots.draw_map_levelshot(dest, longname, shot)
    except (ValueError, OSError):
        pass                                # a map with nothing to draw: no picture yet
    return dest


def cmd_edit(args):
    if not args.map:
        return cmd_radiant(argparse.Namespace(map=None))
    path = source_of(resolve_map(args.map), "edit")
    if is_example(path) or args.as_name:
        copy = copy_map(path, args.as_name)
        if is_example(path):
            say("%s is one of the examples, so you are editing your own copy of it: %s"
                % (path.stem, shown(copy)))
        else:
            say("Editing a copy of %s: %s" % (path.stem, shown(copy)))
        say("Next time open it with: peace edit %s" % copy.stem)
        path = copy
    return cmd_radiant(argparse.Namespace(map=str(path)))


# --- build, check, balance ----------------------------------------------------

def build_quietly(mapfile, mode, verbose=False):
    """compile_map for the mapper's commands: one line, and the compiler's
    own output only when it fails (or with --verbose). Returns the time."""
    started = time.time()
    if not verbose:
        say("Building %s%s ..." % (mapfile.stem, " with full lighting" if mode == "final" else ""))
    if compile_map(mapfile, mode, quiet=not verbose, steps_shown=True):
        return None
    return time.time() - started


def cmd_build(args):
    path = source_of(resolve_map(args.map), "build")
    REPORT.begin(path, "build")
    took = build_quietly(path, "final" if args.final else "quick", args.verbose)
    if took is None:
        conclude("%s did not build: fix what is said above, save, and build again." % path.stem, 3)
        return 1
    conclude("Built %s in %.1f s. Next: peace play %s" % (path.stem, took, path.stem))
    return 0


def cmd_check(args):
    path = resolve_map(args.map)
    REPORT.begin(path, "check")
    return check(path, args.mode or args.gametype or "arena", args.verbose)


def cmd_balance(args):
    """The optional balance review: today's timings and audit, as they are.
    What it finds stops nothing (exit 0; its findings go to NAME.review.json,
    not to the map's problems); a map that does not build stops it (1), and
    a review that cannot run is the tool's (2)."""
    path = resolve_map(args.map)
    REPORT.begin(path, "balance")
    say("Balance review of %s (optional: nothing in it stops the map being played or added to the game)."
        % path.stem)
    before = OUT.counted()
    for part in (cmd_timings, cmd_audit):
        if part(argparse.Namespace(map=str(path), gametype="arena", image=None, json=None, grid=None,
                                   optional=True)):
            conclude("No balance review of %s: the map does not build (see above)." % path.stem, 3)
            return 1
    problems, notes = OUT.counted(before)
    if problems:
        found = "%s to look at" % counted(problems, notes)
    elif notes:
        found = "%d note%s to look at" % (notes, "" if notes == 1 else "s")
    else:
        found = "nothing to look at"
    conclude("Balance review of %s: %s. The review is optional: nothing in it stops the map being played or "
             "added to the game." % (path.stem, found), 2 if problems else 1)
    return 0


def cmd_window(args):
    if not WINDOW.is_file():
        say("The map tool's window is not there yet. Until it is, use the commands: peace setup, peace new "
            "NAME, peace edit NAME, peace play NAME, peace add-to-game NAME (peace help lists them all). "
            "Here is what the tool needs:", 2)
        cmd_setup(argparse.Namespace(json=False, no_get=False))
        return 1
    return subprocess.call([sys.executable, str(WINDOW)])


# --- play -----------------------------------------------------------------------

def bsp_ready(mapfile):
    """Whether the map's .bsp can be played as it is: built after the .map
    was last saved, with vis and light, and not leaking."""
    bsp = mapfile.with_suffix(".bsp")
    if not bsp.is_file() or newer_source(bsp):
        return False
    vis, light = bsp_vis_light(bsp)
    return vis and light and not bsp_leaked(bsp)


def practice_settings():
    """S&D's solo practice (assets/baseq3/peace-snd-practice.cfg) as
    (name, value) pairs: its set lines; its devmap line is not run."""
    pairs = []
    try:
        text = (ASSETS / "peace-snd-practice.cfg").read_text(encoding="utf-8", errors="replace")
    except OSError:
        return pairs
    for line in text.splitlines():
        parts = line.split("//", 1)[0].strip().split(None, 2)
        if len(parts) == 3 and parts[0].lower() in ("set", "seta", "sets", "setu"):
            pairs.append((parts[1], parts[2].strip().strip('"')))
    return pairs


def choose_mode(name, modes):
    """Asks which mode to play: a small window, else a question in the
    console; the map's own modes first. None when nothing was chosen."""
    order = list(modes) + [g for g in MODES if g not in modes]
    try:
        import tkinter
        root = tkinter.Tk()
    except Exception:
        root = None
    if root is not None:
        chosen = []
        root.title("Play %s" % name)
        root.resizable(False, False)
        tkinter.Label(root, text="Play %s in which mode?" % name, padx=16, pady=10).pack()
        for g in order:
            label = MENU[g] if g in modes else "%s (this map is not set up for it)" % MENU[g]

            def pick(g=g):
                chosen.append(g)
                root.destroy()
            tkinter.Button(root, text=label, width=44, command=pick).pack(padx=16, pady=3)
        tkinter.Button(root, text="Cancel", command=root.destroy).pack(pady=(8, 12))
        root.bind("<Escape>", lambda e: root.destroy())
        root.after(1, root.focus_force)
        root.mainloop()
        return chosen[0] if chosen else None
    if not sys.stdin or not sys.stdin.isatty():
        say("No window to ask in: playing %s, the map's first mode." % MENU[order[0]])
        return order[0]
    for n, g in enumerate(order, 1):
        print("  %d  %s%s" % (n, MENU[g], "" if g in modes else " (this map is not set up for it)"))
    answer = input("Play %s in which mode (1-%d, Enter for %s)? " % (name, len(order), MENU[order[0]])).strip()
    if not answer:
        return order[0]
    if answer.isdigit() and 1 <= int(answer) <= len(order):
        return order[int(answer) - 1]
    return None


def in_the_map(line, dedicated):
    """Whether a console line says the player (on a dedicated server: the
    first client) has come into the map (ClientBegin, g_client.c:1077)."""
    if dedicated:
        return line.startswith("ClientBegin: ")
    return line.endswith("entered the game") and not line.startswith(DUMMY_NAME)


def cmd_play(args):
    started = time.time()
    path = resolve_map(args.map)
    mapfile = path if path.suffix.lower() in (".map", ".reg") else \
        path.with_suffix(".map") if path.with_suffix(".map").is_file() else None
    REPORT.begin(mapfile or path, "play")
    modes = map_modes(path)
    if args.choose_mode:
        mode = choose_mode(path.stem, modes)
        if not mode:
            say("Nothing started.")
            return 0
    else:
        mode = args.mode or modes[0]
    dedicated = args.dedicated
    setup = play_setup(dedicated)
    parts = []
    if mapfile:
        if bsp_ready(mapfile):
            say("%s is already built as it was last saved." % mapfile.stem)
        else:
            took = build_quietly(mapfile, "quick", args.verbose)
            if took is None:
                conclude("Not started: the map did not build (above).", 3)
                return 1
            parts.append(("build", took))
    t = time.time()
    if check(mapfile or path, mode):
        conclude("Not started: fix the problems above first, then play again.", 3)
        return 1
    parts.append(("check", time.time() - t))
    bsp = (mapfile or path).with_suffix(".bsp")
    return run_game(bsp, mode, setup, dedicated, args.seconds, started, parts, args.verbose)


def run_game(bsp, mode, setup, dedicated, seconds, started, parts, verbose=False):
    """Starts the game in bsp in mode, as 'test' does (the map copied where
    the game looks first, a temporary default.cfg for Peace-only data), with
    a training dummy: S&D on its solo practice settings, the player on the
    attackers and the dummy defending. Reports when the player is in the
    map; the client runs until it is closed, a dedicated server for seconds.
    The copies are taken away again afterwards, so they never hide the
    version add-to-game put in the game."""
    name = game_map_name(bsp.stem)
    renamed = name != bsp.stem
    gt = GAMETYPES[mode]
    game, binary, home, explicit = setup
    copies = [(bsp, home / BASEGAME / "maps" / (name + ".bsp"))]
    arena = None if renamed else find_beside(bsp, "scripts", name, (".arena",))
    if arena:
        copies.append((arena, home / BASEGAME / "scripts" / arena.name))
    shot = None if renamed else find_beside(bsp, "levelshots", name, LEVELSHOT_EXTS)
    if shot:
        copies.append((shot, home / BASEGAME / "levelshots" / shot.name))
    if not renamed and bsp.parent.resolve() == (game / BASEGAME / "maps").resolve():
        copies = []
    made = []
    for s, d in copies:
        d.parent.mkdir(parents=True, exist_ok=True)
        if s.resolve() != d.resolve():
            shutil.copy2(str(s), str(d))
            made.append((s, d))
    try:
        return start_game(bsp, name, mode, gt, setup, dedicated, seconds, started, parts, verbose)
    finally:
        for s, d in made:
            if same_file_bytes(s, d):
                try:
                    d.unlink()
                except OSError:
                    pass


SAFE_NAME = re.compile(r"^[A-Za-z0-9_\-]+$")


def game_map_name(stem):
    """The name the game knows a map by: its file's, unless that has spaces
    or other characters the game's console cannot pass (Radiant's File, Save
    as "my map"); then the tidy name map_name() makes of it."""
    return stem if SAFE_NAME.match(stem) else (map_name(stem) or "my_map")


def start_game(bsp, name, mode, gt, setup, dedicated, seconds, started, parts, verbose):
    """run_game's second half: the game itself, on the copies it made."""
    game, binary, home, explicit = setup
    basepath, tmp = game, None
    if not has_default_cfg(game, home):
        tmp = temp_basepath(game)
        basepath = tmp
    cmd = [str(binary), "+set", "fs_basepath", str(basepath)]
    if explicit or dedicated:
        cmd += ["+set", "fs_homepath" if WINDOWS or MACOS else "fs_homedatapath", str(home)]
    cmd += ["+set", "bot_enable", "0"]
    if dedicated:
        cmd += ["+set", "net_enabled", "0"]
    settings = practice_settings() if mode == "sd" else []
    if mode in ("sd", "tdm") and "g_localTeamPref" not in dict(settings):
        settings.append(("g_localTeamPref", "red"))          # the player attacks (g_session.c:112)
    for k, v in settings:
        cmd += ["+set", k, v]
    cmd += ["+set", "sv_pure", "0", "+set", "vm_game", "0", "+set", "vm_cgame", "0", "+set", "vm_ui", "0",
            "+set", "g_gametype", str(gt), "+devmap", name,
            "+spawndummy"] + (["blue"] if gt >= GT_TEAM else [])
    with_whom = {"sd": ": you attack, a training dummy defends, with the practice settings for playing alone",
                 "tdm": ", with a training dummy on the other team"}.get(mode, ", with a training dummy")
    note("starting the game in %s (%s)%s." % (name, MENU[mode], with_whom))
    PLAY_LOG.parent.mkdir(parents=True, exist_ok=True)
    # The game's console comes through its output; a Windows client (a
    # window program) may print it nowhere, so the console's own log in the
    # game's home folder (logfile 2, common.c) is followed as well
    console_log = home / BASEGAME / "qconsole.log"
    try:
        console_start = console_log.stat().st_size
    except OSError:
        console_start = 0
    lines, console = [], []
    state = {"in": None, "done": False}
    lock = threading.Lock()
    launched = time.time()

    def seen(line, into):
        with lock:
            into.append(line)
            if state["in"] is not None or not in_the_map(COLOR.sub("", line).strip(), dedicated):
                return
            state["in"] = time.time()
        times = parts + [("game start", state["in"] - launched)]
        say("In %s (%s) %.1f s after play started: %s." % (
            name, MENU[mode], state["in"] - started, ", ".join("%s %.1f s" % (what, s) for what, s in times)))

    try:
        p = start(cmd, "the game", cwd=str(game), stdin=subprocess.PIPE if dedicated else subprocess.DEVNULL,
                  stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        with open(str(PLAY_LOG), "w", encoding="utf-8") as log:
            log.write(" ".join(cmd) + "\n")

            def pump():
                for raw in p.stdout:
                    line = raw.decode("utf-8", "replace").rstrip("\r\n")
                    try:
                        log.write(line + "\n")
                        log.flush()
                    except (OSError, ValueError):
                        pass
                    if verbose:
                        print(line, flush=True)
                    seen(line, lines)

            t = threading.Thread(target=pump, daemon=True)
            t.start()
            follower = threading.Thread(target=follow_file, daemon=True, args=(
                console_log, console_start, lambda line: seen(line, console), lambda: state["done"]))
            follower.start()
            if dedicated:
                deadline = time.time() + seconds
                while time.time() < deadline and p.poll() is None:
                    time.sleep(0.2)
                if p.poll() is None:
                    try:
                        p.stdin.write(b"quit\n")
                        p.stdin.flush()
                    except OSError:
                        pass
                    try:
                        p.wait(5)
                    except subprocess.TimeoutExpired:
                        p.terminate()
            p.wait()
            t.join(5)
            state["done"] = True
            follower.join(5)
    finally:
        if tmp:
            shutil.rmtree(str(tmp), ignore_errors=True)
    if not lines:
        lines = console
    log = shown(PLAY_LOG)
    problems = scan_log(lines, name, gt, False, log)
    if state["in"] is None:
        problems.append(Problem("game-closed-early", Where(text="while the game ran %s" % name),
                                how="stopped" if dedicated else "closed", log=log))
    bad = any(problem.severity == "problem" for problem in problems)
    if bad:
        say("The game's last lines:")
        for line in lines[-15:]:
            say("  | " + line)
    for problem in problems:
        OUT.problem(problem)
    if bad:
        conclude("The game did not run %s as it should (above); its whole output is in %s" % (name, log), 3)
        return 1
    conclude("Played %s; the game %s." % (name, "ran %d s" % seconds if dedicated else "is closed"))
    return 0


def follow_file(path, offset, handle, done):
    """Calls handle(line) for each line added to path after offset (from
    its start if it was emptied), until done() is true; then reads the rest."""
    pos, buf = offset, b""
    while True:
        finished = done()
        try:
            with open(str(path), "rb") as f:
                if os.fstat(f.fileno()).st_size < pos:
                    pos = 0
                f.seek(pos)
                chunk = f.read()
                pos += len(chunk)
            buf += chunk
        except OSError:
            pass
        *complete, buf = buf.split(b"\n")
        for raw in complete:
            handle(raw.decode("utf-8", "replace").rstrip("\r"))
        if finished:
            return
        time.sleep(0.2)


# --- add-to-game and remove-from-game --------------------------------------------

def record_path(p):
    p = Path(p).resolve()
    try:
        return "repo:" + p.relative_to(REPO.resolve()).as_posix()
    except ValueError:
        return str(p)


def from_record(s):
    return REPO / s[len("repo:"):] if s.startswith("repo:") else Path(s)


def sha256_file(p):
    h = hashlib.sha256()
    with open(str(p), "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def own_file(mapfile, folder, exts):
    """A map's own .arena or picture: beside it, or in ../<folder>/ (never
    the copy add-to-game put among the game's files)."""
    d = Path(mapfile).resolve().parent
    for base in (d, d.parent / folder):
        if same_folder(base, ASSETS / folder):
            continue
        for ext in exts:
            p = base / (Path(mapfile).stem + ext)
            if p.is_file():
                return p
    return None


def game_folders():
    """(baseq3 folder, how the mapper knows it) add-to-game copies into:
    Peace's own files (assets/baseq3, which every game build copies into
    the game) and the game in use now, so the map is in its menu at once."""
    folders = [(ASSETS, "Peace's game files")]
    game, _ = resolve_game(required=False, report=False)
    if game and (game / BASEGAME).is_dir() and not same_folder(game / BASEGAME, ASSETS):
        folders.append((game / BASEGAME, "the game"))
    return folders


def cmd_add_to_game(args):
    mapgen, shots = generators()
    mapfile = source_of(resolve_map(args.map), "add")
    name = mapfile.stem
    REPORT.begin(mapfile, "add-to-game")
    if game_map_name(name) != name:
        # the game's menu and console name a map by its file's name
        raise EnvError("the game cannot use the name \"%s\" (it has spaces or other signs): save the map under a "
                       "name of letters, digits and _ only, for example %s (in Radiant: File, Save as %s.map), "
                       "then add that one" % (name, game_map_name(name), game_map_name(name)))
    if build_quietly(mapfile, "final") is None:
        conclude("Not added: the map did not build (above).", 3)
        return 1
    bsp = mapfile.with_suffix(".bsp")
    arena = own_file(mapfile, "scripts", (".arena",))
    if not arena:
        # a map made in Radiant: its menu entry, from what it is set up for
        arena = SCRIPTS / (name + ".arena")
        write_new(arena, arena_text(name, long_name(name), map_modes(mapfile)).encode("utf-8"))
        note("wrote its menu entry %s" % shown(arena))
    if check(mapfile, "arena"):
        conclude("Not added: fix the problems above first, then add it again.", 3)
        return 1
    # the picture: the tool's own drawing is drawn again from the map as it
    # is now; one the mapper made is kept as it is
    pictures = [p for p in (own_file(mapfile, "levelshots", (e,)) for e in LEVELSHOT_EXTS) if p]
    mine = [p for p in pictures if not shots.levelshot_is_ours(p)]
    if mine:
        pictures = mine
    else:
        shot = pictures[0] if pictures else LEVELSHOTS / (name + ".tga")
        _, block = arena_block(mapfile)
        try:
            shots.draw_map_levelshot(mapfile, block.get("longname", name) if block else name, shot)
            pictures = [shot]
        except (ValueError, OSError) as e:
            warn("the game's menu gets no picture of %s (%s): it shows its \"unknown map\" picture instead"
                 % (name, e))
            pictures = []
    record_file = ADDED / (name + ".json")
    record = {"map": name, "files": [], "folders": []}
    if record_file.is_file():
        try:
            record = json.loads(record_file.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            raise EnvError("%s cannot be read: remove-from-game needs it - delete it only if you have taken the "
                           "map out by hand" % shown(record_file))
    known = {f["path"]: f for f in record["files"]}
    saved = ADDED / name
    home, _, _ = resolve_homepath()

    def keep(target, how):
        """records target before it is written or removed (the state before
        the first add-to-game is the one remove-from-game brings back)"""
        key = record_path(target)
        if key in known:
            return known[key]
        entry = {"path": key, "was": "missing", "backup": None, "sha256": None}
        if target.exists():
            saved.mkdir(parents=True, exist_ok=True)
            copy = saved / ("%d-%s" % (len(record["files"]), target.name))
            shutil.copy2(str(target), str(copy))
            entry.update(was=how, backup=copy.name)
        record["files"].append(entry)
        known[key] = entry
        return entry

    written = []
    for folder, label in game_folders():
        for src, sub in [(bsp, "maps"), (arena, "scripts")] + [(p, "levelshots") for p in pictures]:
            dest = folder / sub / src.name
            missing = []
            d = dest.parent
            while not d.exists():
                missing.append(d)
                d = d.parent
            entry = keep(dest, "replaced")
            for d in reversed(missing):
                d.mkdir()
                record["folders"].append(record_path(d))
            if not dest.exists() or not same_file_bytes(src, dest):
                shutil.copy2(str(src), str(dest))
            entry["sha256"] = sha256_file(dest)
            written.append((label, dest))
    # copies 'play' left where the game looks first would hide the added map
    if home:
        for sub, n in [("maps", bsp.name), ("scripts", name + ".arena")] + \
                [("levelshots", name + e) for e in LEVELSHOT_EXTS]:
            stale = home / BASEGAME / sub / n
            if stale.is_file():
                keep(stale, "test copy")
                stale.unlink()
    ADDED.mkdir(parents=True, exist_ok=True)
    record["source"] = record_path(mapfile)
    record["added"] = time.strftime("%Y-%m-%d %H:%M:%S")
    record_file.write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")
    say("Added %s to the game:" % name)
    for label, dest in written:
        say("  %-18s %s" % (label + ":", shown(dest)))
    say("It is in the game's Start Server menu under %s. To take it out again: peace remove-from-game %s"
        % (" and ".join(MENU[g] for g in map_modes(mapfile)), name))
    return 0


def same_file_bytes(a, b):
    try:
        return a.stat().st_size == b.stat().st_size and sha256_file(a) == sha256_file(b)
    except OSError:
        return False


def cmd_remove_from_game(args):
    raw = str(args.map).strip().strip('"')
    name = Path(raw).stem if Path(raw).suffix.lower() in (".map", ".bsp") else map_name(raw) or raw
    record_file = ADDED / (name + ".json")
    if not record_file.is_file():
        say("%s is not in the game through add-to-game, so there is nothing to take out." % name, 2)
        return 1
    try:
        record = json.loads(record_file.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise EnvError("%s cannot be read (%s)" % (shown(record_file), e))
    saved = ADDED / name
    for entry in reversed(record.get("files", [])):
        target = from_record(entry["path"])
        backup = saved / entry["backup"] if entry.get("backup") else None
        if target.exists() and entry.get("sha256") and sha256_file(target) != entry["sha256"]:
            # changed since add-to-game: kept before it is undone
            note("%s changed after add-to-game: kept as %s" % (shown(target), shown(backup_copy(target))))
        if backup is not None:
            if not backup.is_file():
                raise EnvError("the copy of %s that add-to-game kept is missing (%s): nothing more was undone"
                               % (shown(target), shown(backup)))
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(str(backup), str(target))
        elif target.exists():
            target.unlink()
    for folder in sorted(record.get("folders", []), key=len, reverse=True):
        d = from_record(folder)
        try:
            if d.is_dir() and not any(d.iterdir()):
                d.rmdir()
        except OSError:
            pass
    shutil.rmtree(str(saved), ignore_errors=True)
    record_file.unlink()
    try:
        ADDED.rmdir()
    except OSError:
        pass
    say("Took %s out of the game: everything add-to-game changed is as it was before." % name)
    return 0


def backup_copy(path):
    """A copy of path in mapping/backups (mapgen.backup); returns it."""
    mapgen, _ = generators()
    return mapgen.backup(path, BACKUPS)


# ---------------------------------------------------------------------------
# command line
# ---------------------------------------------------------------------------

MAPPER_COMMANDS = ["setup", "new", "edit", "build", "play", "check", "add-to-game", "remove-from-game",
                   "balance", "window", "help"]


def plain_argument_error(prog, message):
    """argparse's complaint about a command line (its wording is the same
    in every Python from 3.9) in plain words; one it does not know as it is."""
    m = re.match(r"argument (\S+): invalid choice: '?(.*?)'? \(choose from (.*)\)$", message)
    if m:
        option, value, choices = m.groups()
        names = [c.strip().strip("'\"") for c in choices.split(",")]
        return "%s %s is not one of its choices, which are %s" % (option, value, ", ".join(
            "%s (%s)" % (c, messages.MODE_NAMES[c]) if c in messages.MODE_NAMES else c for c in names))
    m = re.match(r"the following arguments are required: (.*)$", message)
    if m:
        if m.group(1).split(",")[0].strip().lower() == "name":
            return "give the new map a name, for example: %s dust_yard" % prog
        return "give the map's name, for example: %s my_map" % prog
    m = re.match(r"unrecognized arguments: (.*)$", message)
    if m:
        return "%s does not take %s (peace help says what each command takes)" % (
            "the command" if prog == "peace" else prog, m.group(1))
    m = re.match(r"argument (\S+): invalid \w+ value: '?(.*?)'?$", message)
    if m:
        return "%s takes a number, not %s" % m.groups()
    m = re.match(r"argument (\S+): expected one argument$", message)
    if m:
        return "%s needs a value after it" % m.group(1)
    return message


class Parser(argparse.ArgumentParser):
    """argparse, with a plain line for a command that does not exist (its
    own lists every command, the hidden older names too) and for the rest
    of what it refuses."""

    def error(self, message):
        if "invalid choice" in message and self.prog == "peace":
            m = re.search(r"invalid choice: '?([^' ]*)'?", message)
            message = "there is no command %s - the commands are %s (peace help explains them)" % (
                m.group(1) if m else "like that", ", ".join(MAPPER_COMMANDS))
        else:
            message = plain_argument_error(self.prog, message)
        self.print_usage(sys.stderr)
        self.exit(2, "%s: %s\n" % (self.prog, message))


class CommandParser(argparse.ArgumentParser):
    """A command's own arguments, refused in plain words."""

    def error(self, message):
        self.print_usage(sys.stderr)
        self.exit(2, "%s: %s\n" % (self.prog, plain_argument_error(self.prog, message)))


def main(argv=None):
    ap = Parser(prog="peace", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="command", metavar="COMMAND", parser_class=CommandParser)

    def add(name, help_text, gametype=None, hidden=False):
        """A command. Every one takes --connect (Radiant's Build menu passes
        [MonitorAddress]). A hidden one (the older names) is not listed in
        --help but works as it always did."""
        p = sub.add_parser(name, description=help_text, **({} if hidden else {"help": help_text}))
        p.add_argument("--connect", metavar="ADDR",
                       help="send the output to Radiant's build window ([MonitorAddress])")
        if gametype:
            p.add_argument("--gametype", choices=gametype, default=gametype[0],
                           help="default %s%s" % (gametype[0], ": the game types the map's .arena lists (S&D "
                                                  "without one)" if gametype[0] == "arena" else ""))
        return p

    # --- the mapper's commands (peace help lists these) ---
    p = add("setup", "see whether the tool is ready to use, and get what is missing (the editor, the map "
                     "checker)")
    p.add_argument("--json", action="store_true", help="the answer as JSON (for the tool's window)")
    p.add_argument("--no-get", action="store_true", help="only look: download and build nothing")
    p.set_defaults(func=cmd_setup)

    p = add("new", "make a new map: a closed, lit room with both teams' spawns, bomb sites, a spectator view, "
                   "a menu entry and a picture")
    p.add_argument("name", nargs="+", metavar="NAME", help="the map's name (spaces are fine)")
    p.add_argument("--modes", default="sd", metavar="sd,tdm,ffa",
                   help="the game modes it is for: sd (Search and Destroy), tdm (Team Deathmatch), ffa (Free "
                        "For All); default sd")
    p.add_argument("--size", choices=["small", "medium", "large"], default="medium",
                   help="small: 8 s to run across, medium (default): 13 s, large: 19 s")
    p.add_argument("--edit", action="store_true", help="open it in Radiant straight away")
    p.set_defaults(func=cmd_new)

    p = add("edit", "open a map in Radiant (one of the examples opens as your own copy)")
    p.add_argument("map", nargs="?", metavar="MAP")
    p.add_argument("--as", dest="as_name", metavar="NAME", help="edit a copy under this name")
    p.set_defaults(func=cmd_edit)

    p = add("build", "build a map so the game can load it")
    p.add_argument("map", metavar="MAP")
    p.add_argument("--final", action="store_true", help="full lighting: slower, for adding it to the game")
    p.add_argument("--verbose", "-v", action="store_true", help="also show everything the compiler says")
    p.set_defaults(func=cmd_build)

    p = add("play", "build the map, check it and start the game in it (Search and Destroy alone: practice "
                    "settings and a training dummy)")
    p.add_argument("map", metavar="MAP")
    p.add_argument("--mode", choices=list(MODES), help="the game mode (default: the map's first)")
    p.add_argument("--choose-mode", action="store_true", help="ask which mode")
    p.add_argument("--verbose", "-v", action="store_true",
                   help="also show everything the compiler and the game say")
    p.add_argument("--dedicated", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--seconds", type=int, default=15, help=argparse.SUPPRESS)
    p.set_defaults(func=cmd_play)

    p = add("check", "look for problems in a map")
    p.add_argument("map", metavar="MAP")
    p.add_argument("--mode", choices=list(MODES) + ["all"],
                   help="the game mode to check it for (default: every mode it is set up for)")
    p.add_argument("--gametype", choices=["arena", "sd", "ffa", "tdm", "all"], help=argparse.SUPPRESS)
    p.add_argument("--verbose", "-v", action="store_true", help="also list everything that is fine")
    p.set_defaults(func=cmd_check)

    p = add("add-to-game", "put a finished map in the game's menu, with its picture (undo: remove-from-game)")
    p.add_argument("map", metavar="MAP")
    p.set_defaults(func=cmd_add_to_game)

    p = add("remove-from-game", "take a map that add-to-game put in the game out again, exactly as before")
    p.add_argument("map", metavar="MAP")
    p.set_defaults(func=cmd_remove_from_game)

    p = add("balance", "optional balance review: how long each team takes to reach places, and sight lines")
    p.add_argument("map", metavar="MAP")
    p.set_defaults(func=cmd_balance)

    p = add("window", "open the map tool's window")
    p.set_defaults(func=cmd_window)

    p = add("help", "explain the commands (peace help COMMAND: one of them)")
    p.add_argument("topic", nargs="?", metavar="COMMAND")
    p.set_defaults(func=None)

    # --- the older names: not listed, still working as before ---
    p = add("config", "write or print mapping/peacemap.local.json", hidden=True)
    p.add_argument("--nrc", metavar="DIR")
    p.add_argument("--game", metavar="DIR")
    p.add_argument("--homepath", metavar="DIR")
    p.set_defaults(func=cmd_config)

    p = add("editor", "get NetRadiant-custom %s into mapping/.nrc and record it" % NRC_TAG, hidden=True)
    p.add_argument("--dir", metavar="DIR", help="where to put it (default mapping/.nrc)")
    p.add_argument("--build", action="store_true", help="build it from source (Linux) instead of the release")
    p.add_argument("--force", action="store_true", help="get or build it again")
    p.set_defaults(func=cmd_editor)

    p = add("stage", "refresh the Peace-only stage (mapping/.stage)", hidden=True)
    p.set_defaults(func=cmd_stage)

    p = add("radiant", "install the gamepack and start Radiant", hidden=True)
    p.add_argument("map", nargs="?", metavar="MAP")
    p.set_defaults(func=cmd_radiant)

    p = add("compile", "compile a .map with q3map2 on the stage", hidden=True)
    p.add_argument("map", metavar="MAP")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--bsp-only", action="store_true", help="geometry and leaks only")
    mode.add_argument("--quick", action="store_true", help="fast vis and light (default)")
    mode.add_argument("--final", action="store_true", help="full vis and light")
    p.add_argument("--threads", type=int, metavar="N")
    p.set_defaults(func=cmd_compile)

    p = add("lint", "every asset the map names must be Peace's", hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.set_defaults(func=cmd_lint)

    gts = ["arena", "sd", "ffa", "tdm", "all"]
    p = add("rules", "entity rules from the game code", gametype=gts, hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.set_defaults(func=cmd_rules)

    p = add("physics", "run mapcheck (real Pmove) on a BSP", gametype=gts, hidden=True)
    p.add_argument("map", metavar="BSP")
    p.add_argument("--verbose", "-v", action="store_true", help="also print the OK lines")
    p.set_defaults(func=cmd_physics)

    p = add("timings", "S&D timings and reachability from mapcheck's movement graph: a table and a picture",
            gametype=["arena", "sd", "ffa", "tdm"], hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--image", metavar="FILE.png",
                   help="where the overhead picture goes (default: <map>_timings.png beside the BSP)")
    p.add_argument("--json", metavar="FILE.json", help="also keep the graph, arrival times and routes there")
    p.add_argument("--grid", type=int, choices=[16, 24, 32, 40, 48, 56, 64], metavar="N",
                   help="the graph's cell in units (16 to 64, a multiple of 8; default 32)")
    p.set_defaults(func=cmd_timings)

    p = add("audit", "S&D audit: sight lines, perches, shortcuts and escapes, with a picture",
            gametype=["arena", "sd", "ffa", "tdm"], hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--image", metavar="FILE.png",
                   help="where the overhead picture goes (default: <map>_audit.png beside the BSP)")
    p.add_argument("--json", metavar="FILE.json", help="also keep the audit's data there")
    p.add_argument("--grid", type=int, choices=[16, 24, 32, 40, 48, 56, 64], metavar="N",
                   help="the graph's cell in units (16 to 64, a multiple of 8; default 32)")
    p.set_defaults(func=cmd_audit)

    p = add("test", "copy the map to the homepath and start the game on it", gametype=["sd", "ffa", "tdm"],
            hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--dedicated", action="store_true", help="a dedicated server load check instead")
    p.add_argument("--seconds", type=int, default=15, metavar="N", help="how long --dedicated runs (15)")
    p.set_defaults(func=cmd_test)

    p = add("playtest", "compile --quick, check, then test (stops at the first failure)",
            gametype=["sd", "ffa", "tdm"], hidden=True)
    p.add_argument("map", metavar="MAP")
    p.add_argument("--dedicated", action="store_true", help="test on a dedicated server instead")
    p.add_argument("--seconds", type=int, default=15, metavar="N", help="how long --dedicated runs (15)")
    p.set_defaults(func=cmd_playtest)

    p = add("install", "check a finished map, then copy it into assets/baseq3", hidden=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--into", metavar="DIR", help="another baseq3 folder to install into")
    p.set_defaults(func=cmd_install)

    p = add("ci", "compile and check every mapping/src/*.map", hidden=True)
    p.add_argument("--threads", type=int, metavar="N")
    p.set_defaults(func=cmd_ci)

    args = ap.parse_args(argv)
    global RUNNING
    RUNNING = args.command
    if getattr(args, "verbose", False):
        OUT.fold_after = None                 # --verbose: every problem in full on the console too
    if args.command == "help":
        if args.topic:
            topic = sub.choices.get(args.topic)
            if topic is None:
                ap.error("invalid choice: '%s'" % args.topic)
            topic.print_help()
        else:
            ap.print_help()
        return 0
    if not getattr(args, "func", None):
        ap.print_help()
        return 2
    status = 2
    doing = COMMAND_VERBS.get(args.command, "do it")
    try:
        if getattr(args, "connect", None):
            OUT.link = RadiantLink(args.connect)
        status = args.func(args)
        return status
    except EnvError as e:
        # the tool could not do it (something missing, a name taken): one
        # plain line, what to do after its " - "
        what, sep, fix = str(e).rpartition(" - ")
        if not sep:
            what, fix = str(e), ""
        OUT.error("Could not %s: %s%s" % (doing, sentence(what), " " + sentence(fix) if fix else ""))
        REPORT.add(Problem("could-not", Where(text="the command peace %s" % args.command),
                           detail=sentence(what), fix=sentence(fix) if fix else ""))
        status = 2
        return status
    except subprocess.CalledProcessError as e:
        prog = Path(str(e.cmd[0] if isinstance(e.cmd, (list, tuple)) else e.cmd).split()[0]).name
        OUT.error("Could not %s: the program %s stopped with exit code %d (its output is above)."
                  % (doing, prog, e.returncode))
        REPORT.add(Problem("could-not", Where(text="the command peace %s" % args.command),
                           detail="The program %s stopped with exit code %d." % (prog, e.returncode),
                           fix="Its output is shown above the problem."))
        status = 2
        return status
    except KeyboardInterrupt:
        OUT.error("Stopped (Ctrl+C).")
        status = 2
        return status
    except BrokenPipeError:
        # what reads the output stopped reading (a pipe into a program that
        # ended): nothing more can be shown, and it is no fault of the tool's
        try:
            os.dup2(os.open(os.devnull, os.O_WRONLY), sys.stdout.fileno())
        except (OSError, ValueError):
            pass
        status = 2
        return status
    except Exception:
        # a fault in the tool itself: the details go to a file, never to the screen
        OUT.error(messages.report_fault(ERROR_LOG, "was trying to %s" % doing, argv))
        REPORT.add(Problem("tool-fault", Where(text="the command peace %s" % args.command),
                           doing="was trying to %s" % doing, log=str(ERROR_LOG.resolve())))
        status = 2
        return status
    finally:
        try:
            REPORT.finish(status)
        except Exception:
            pass                              # the problems file is the window's; never a fault of its own
        OUT.close(status, args.command)


ERROR_LOG = MAPPING / "peacemap-error.log"

# What each command does, for "Could not ..." and a fault's line
COMMAND_VERBS = {
    "setup": "set up the tool", "new": "make the map", "edit": "open the map in the editor",
    "build": "build the map", "play": "play the map", "check": "check the map",
    "add-to-game": "add the map to the game", "remove-from-game": "take the map out of the game",
    "balance": "run the balance review", "window": "open the tool's window", "config": "change the settings",
    "editor": "get the editor", "stage": "gather Peace's files for the editor", "radiant": "open the editor",
    "compile": "build the map", "lint": "check the map's textures, models and sounds",
    "rules": "check the map's entities", "physics": "check the map's spawns, items, bomb sites and ladders",
    "timings": "time the routes through the map", "audit": "review the map's sight lines",
    "test": "start the game in the map", "playtest": "play the map", "install": "install the map",
    "ci": "check the example maps",
}


def entry(argv=None):
    """The tool's start: main(), with a fault outside a command's own code
    (main says those itself) said as one plain line too, its details in
    mapping/peacemap-error.log, never as a stack trace."""
    try:
        return main(argv)
    except KeyboardInterrupt:
        print("Stopped (Ctrl+C).", file=sys.stderr)
        return 2
    except Exception:
        print(messages.report_fault(ERROR_LOG, "was starting", argv), file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(entry())
