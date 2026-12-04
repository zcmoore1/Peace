#!/usr/bin/env python3
"""peacemap: Peace's map tool.

Makes stock NetRadiant-custom (NRC) a Peace editor, compiles maps with
Peace-only data, checks them the way the game uses them and starts the game
on them. Standard library only, Python 3.8 or later, Linux first (the owner
maps on Linux) and Windows. Paths may hold spaces.

  python3 mapping/tools/peacemap.py COMMAND ...

  config [--nrc DIR] [--game DIR] [--homepath DIR]   write or print mapping/peacemap.local.json
  editor [--dir DIR] [--build] [--force]   get NetRadiant-custom 20260114 and record it
  stage                                    refresh mapping/.stage, the Peace-only data Radiant sees
  radiant [MAP]                            install the Peace gamepack and start Radiant
  compile MAP [--bsp-only|--quick|--final] [--threads N] [--connect ADDR]
  lint MAP|BSP                             every shader, model, sound the map names is Peace's
  rules MAP|BSP [--gametype sd|ffa|tdm|all]   entity rules read from the game code
  physics BSP [--gametype ...]             mapping/check's mapcheck: the real Pmove on the map
  check MAP|BSP [--gametype ...]           lint + rules + physics
  test MAP|BSP [--gametype sd|ffa|tdm] [--dedicated] [--seconds N]
  install MAP [--into DIR]                 copy a finished map into assets/baseq3
  ci                                       compile and check every mapping/src/*.map

Exit status: 0 ok, 1 problems found, 2 usage or environment error.

Findings read
  ERROR entity 12 peace_bombsite (256 256 40): [sd] what is wrong - how to fix it
where the entity number is Radiant's (the order in the .map, worldspawn 0)
and [..] names the game types the line is about. lint, rules, check and
test also take --connect ADDR, which Radiant's Build menu passes as
[MonitorAddress]: the lines then go to Radiant's console, an ERROR stops the
rest of the build, and a finding about an entity or brush selects it when
it is clicked in Radiant's compile feedback list.

Settings (mapping/peacemap.local.json, gitignored; the environment wins):
  nrc       PEACE_NRC       the NetRadiant-custom folder (the one holding radiant,
                            or an extracted AppImage holding usr/bin/radiant)
  game      PEACE_GAME      the folder holding ioquake3/ioq3ded and baseq3/
  homepath  PEACE_HOMEPATH  the engine's home folder (maps for test go in <homepath>/baseq3)
            Q3MAP2          an explicit q3map2 to use instead of the one in nrc
"""

import argparse
import hashlib
import json
import lzma
import os
import platform
import re
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from pathlib import Path
from xml.sax.saxutils import escape as xml_escape

TOOLS = Path(__file__).resolve().parent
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
NRC_APT = ("git make pkg-config gcc-14 g++-14 qtbase5-dev libqt5svg5-dev libglib2.0-dev "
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
    when it is clicked (radiant/feedback.cpp CSelectMsg, map.cpp SelectBrush)."""

    HEADER = b'<?xml version="1.0"?><q3map_feedback version="1">'

    def __init__(self, address):
        host, _, port = address.rpartition(":")
        try:
            self.sock = socket.create_connection((host or "127.0.0.1", int(port)), timeout=5)
        except (OSError, ValueError) as e:
            raise EnvError("cannot reach Radiant's build monitor at %s: %s" % (address, e))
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

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass


class Output:
    link = None

    def line(self, text, level=1):
        print(text, flush=True)
        if self.link:
            self.link.message(level, text)


OUT = Output()


def say(text, level=1):
    OUT.line(text, level)


def note(text):
    say("peacemap: " + text)


def warn(text):
    say("peacemap: warning: " + text, 2)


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


class Findings:
    """Findings of one step, merged over game types: the same line for several
    game types is printed once, tagged with all of them."""

    def __init__(self, gametypes=None):
        self.items = []
        self.index = {}
        self.order = gametypes or []

    def add(self, level, ent, text, gt=None, brushes=None, physics=False):
        """physics: mapcheck reports the same finding (check prints it once)."""
        key = (level, ent.num if ent is not None else -1, tuple(brushes or ()), text)
        if key in self.index:
            if gt:
                self.index[key]["gts"].add(gt)
            return
        item = {"level": level, "ent": ent, "text": text, "gts": {gt} if gt else set(),
                "brushes": list(brushes or []), "physics": physics}
        self.index[key] = item
        self.items.append(item)

    def count(self, level, physics=None):
        return sum(1 for i in self.items if i["level"] == level and (physics is None or i["physics"] == physics))

    def without_physics(self):
        """The findings mapcheck does not also report."""
        f = Findings(self.order)
        f.items = [i for i in self.items if not i["physics"]]
        return f

    def render(self, item):
        ent = item["ent"]
        tag = ""
        if item["gts"]:
            tag = "[%s] " % ",".join(g for g in self.order if g in item["gts"])
        if ent is None:
            where = "map"
        elif item["brushes"]:
            b = item["brushes"]
            shown = ", ".join(str(n) for n in b[:6])
            more = " (+%d more)" % (len(b) - 6) if len(b) > 6 else ""
            where = "entity %d %s %s %s%s" % (ent.num, ent.classname,
                                              "brush" if len(b) == 1 else "brushes", shown, more)
        else:
            where = "entity %d %s %s" % (ent.num, ent.classname, fmt_point(ent.where()))
        return "%s %s: %s%s" % (item["level"], where, tag, item["text"])

    def emit(self, select=True):
        order = {"ERROR": 0, "WARN": 1, "OK": 2}
        items = sorted(self.items, key=lambda i: (order[i["level"]],
                                                  i["ent"].num if i["ent"] is not None else -1))
        for item in items:
            text = self.render(item)
            say(text, LEVELS[item["level"]])
            ent = item["ent"]
            # a <select> selects the primitive when clicked in Radiant's
            # feedback list: an entity, or a brush of one; nothing for
            # findings about the map as a whole (worldspawn without brushes)
            if (select and OUT.link and ent is not None and ent.radiant and item["level"] != "OK"
                    and (ent.num > 0 or item["brushes"])):
                OUT.link.select(text, ent.num, item["brushes"][0] if item["brushes"] else 0)


# ---------------------------------------------------------------------------
# Config and the folders it names
# ---------------------------------------------------------------------------

def load_config():
    if not CONFIG_FILE.exists():
        return {}
    try:
        data = json.loads(CONFIG_FILE.read_text(encoding="utf-8"))
    except (OSError, ValueError) as e:
        raise EnvError("%s cannot be read (%s): fix or delete it" % (CONFIG_FILE, e))
    if not isinstance(data, dict):
        raise EnvError("%s is not a JSON object: fix or delete it" % CONFIG_FILE)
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
        raise EnvError("%s is an AppImage, whose folders are read-only: extract it with "
                       "'peacemap.py editor' (or '%s --appimage-extract') and give the extracted "
                       "folder" % (folder, folder))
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
            raise EnvError("NetRadiant-custom is not configured: run 'peacemap.py editor' to get it, or "
                           "'peacemap.py config --nrc DIR' for one you have")
        return None, None
    layout = nrc_layout(value)
    if not layout:
        if required:
            raise EnvError("no radiant%s in %s (from %s): give the NetRadiant-custom folder that holds "
                           "radiant, q3map2 and gamepacks/ (or an extracted AppImage)" % (EXE, value, source))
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
            raise EnvError("Q3MAP2=%s is not a file" % p)
        return p, "environment Q3MAP2"
    layout, _ = resolve_nrc(required=False)
    if layout and layout.get("q3map2"):
        return layout["q3map2"], "NetRadiant-custom (%s)" % layout["source"]
    found = shutil.which("q3map2")
    if found:
        return Path(found), "PATH"
    raise EnvError("no q3map2: run 'peacemap.py editor', or set nrc with 'peacemap.py config --nrc DIR', "
                   "or point Q3MAP2 at one")


def game_binaries(folder):
    return [folder / (n + EXE) for n in ("ioquake3", "ioq3ded") if (folder / (n + EXE)).is_file()]


def game_candidates():
    """Peace game folders built from this repo: CMake puts the binaries in
    <build>/<Config>/ beside baseq3/ (cmake/utils/set_output_dirs.cmake)."""
    found = []
    roots = [REPO / "out" / "build", REPO / "build"] + sorted(REPO.glob("build-*"))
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
    found.sort(key=lambda d: -max(b.stat().st_mtime for b in game_binaries(d)))
    return found


def resolve_game(required=True, report=True):
    value, source = setting("game", "PEACE_GAME")
    if value:
        return value, source
    default = REPO / "out" / "build" / "x64-Debug" / "Debug"
    if game_binaries(default):
        return default, "the default (Windows MSVC build)"
    cands = game_candidates()
    if cands:
        if report:
            note("game folder not configured; found %d Peace build%s, using the newest:"
                 % (len(cands), "" if len(cands) == 1 else "s"))
            for c in cands:
                note("  %s (%s)" % (c, ", ".join(b.name for b in game_binaries(c))))
            note("set one with: peacemap.py config --game DIR")
        return cands[0], "detected"
    if required:
        raise EnvError("no Peace game folder: build the game (CMake puts ioquake3/ioq3ded and baseq3/ in "
                       "out/build/<preset>/<Config>/), or 'peacemap.py config --game DIR'")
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
            if not p.exists():
                raise EnvError("%s: %s does not exist" % (key, p))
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
    else:
        say("game      not found: build the game or config --game DIR")
    home, hsrc, _ = resolve_homepath()
    say("homepath  %s  [%s]" % (home, hsrc))
    say("stage     %s" % STAGE)
    return 1 if problems else 0


# ---------------------------------------------------------------------------
# stage
# ---------------------------------------------------------------------------

def stage(quiet=False):
    """Mirrors assets/baseq3 into mapping/.stage/baseq3: what Radiant's
    EnginePath and q3map2's -fs_basepath see. Nothing retail ever: no .pk3 is
    copied (Peace ships none), so a retail pak dropped into assets by mistake
    never reaches the editor or the compiler."""
    if not ASSETS.is_dir():
        raise EnvError("%s is missing" % ASSETS)
    dst_root = STAGE / BASEGAME
    dst_root.mkdir(parents=True, exist_ok=True)
    wanted = set()
    copied = removed = 0
    for root, dirs, files in os.walk(str(ASSETS)):
        dirs[:] = sorted(d for d in dirs if not d.startswith("."))
        rel_root = Path(root).relative_to(ASSETS)
        for name in sorted(files):
            if name.startswith("."):
                continue
            rel = rel_root / name
            if name.lower().endswith(".pk3"):
                warn("not staging %s: the stage holds no .pk3 (Peace ships none; a retail pak "
                     "must never reach the editor)" % (ASSETS / rel))
                continue
            wanted.add(rel.as_posix())
            src = ASSETS / rel
            dst = dst_root / rel
            st = src.stat()
            if dst.is_file():
                dt = dst.stat()
                if dt.st_size == st.st_size and abs(dt.st_mtime - st.st_mtime) < 2:
                    continue
            dst.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(str(src), str(dst))
            copied += 1
    for root, dirs, files in os.walk(str(dst_root), topdown=False):
        for name in files:
            rel = (Path(root) / name).relative_to(dst_root)
            if rel.as_posix() not in wanted:
                (Path(root) / name).unlink()
                removed += 1
        for name in dirs:
            p = Path(root) / name
            try:
                if p.is_dir() and not any(p.iterdir()):
                    p.rmdir()
            except OSError:
                pass
    if not quiet:
        note("stage %s: %d files, %d copied, %d removed" % (STAGE, len(wanted), copied, removed))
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
        raise EnvError("%s does not have the expected SHA-256 (%s, got %s): not the release peacemap was "
                       "tested with" % (url, sha256, digest.hexdigest()))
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
            note("NetRadiant-custom %s is already in %s (--force gets it again)" % (NRC_TAG, target))
        else:
            try:
                archive = fetch_release(dirpath, "windows")
            except (urllib.error.URLError, OSError) as e:
                raise EnvError("the download failed (%s): download %s%s by hand, unzip it and run "
                               "'peacemap.py config --nrc DIR'" % (e, NRC_RELEASE, NRC_DOWNLOADS["windows"][0]))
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
        note("NetRadiant-custom %s is already in %s (--force gets it again)" % (NRC_TAG, target))
        return finish_editor(target)
    try:
        archive = fetch_release(dirpath, "linux")
    except (urllib.error.URLError, OSError, EnvError) as e:
        warn("the download failed (%s): building NetRadiant-custom %s from source instead" % (e, NRC_TAG))
        return finish_editor(build_nrc(dirpath, args.force))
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


def finish_editor(folder):
    layout = nrc_layout(folder)
    if not layout or not layout["q3map2"]:
        raise EnvError("%s holds no radiant and q3map2 after installing" % folder)
    r = subprocess.run([str(layout["q3map2"]), "-help"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    first = (r.stdout.decode("utf-8", "replace").strip().splitlines() or ["(nothing)"])[0]
    if r.returncode != 0 or "q3map2" not in r.stdout.decode("utf-8", "replace").lower():
        raise EnvError("%s -help did not run (exit %d): %s" % (layout["q3map2"], r.returncode, first))
    note("q3map2 runs: %s (version %s)" % (layout["q3map2"], first))
    cfg = load_config()
    cfg["nrc"] = str(folder)
    save_config(cfg)
    note("recorded nrc = %s in %s" % (folder, CONFIG_FILE))
    note("radiant: %s" % layout["radiant"])
    note("next: peacemap.py radiant [MAP]")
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
        raise EnvError("%s is not a 64-bit ELF AppImage" % path)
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


def build_nrc(dirpath, force):
    """Builds NetRadiant-custom at NRC_TAG from source: the release's own
    commands (.github/workflows/build.yml) with gcc-14, which q3map2 needs."""
    if WINDOWS or MACOS:
        raise EnvError("building NetRadiant-custom is supported on Linux only")
    missing = [t for t in ("git", "make", "pkg-config", "gcc-14", "g++-14") if not shutil.which(t)]
    if shutil.which("pkg-config"):
        missing += [m for m in NRC_PKGCONFIG
                    if subprocess.run(["pkg-config", "--exists", m]).returncode != 0]
    if missing:
        raise EnvError("building NetRadiant-custom needs: %s\n  on Debian/Ubuntu: sudo apt install %s"
                       % (", ".join(missing), NRC_APT))
    src = dirpath / "src"
    if force and src.exists():
        shutil.rmtree(str(src))
    if not (src / ".git").is_dir():
        note("cloning %s at %s" % (NRC_GIT, NRC_TAG))
        subprocess.run(["git", "-c", "advice.detachedHead=false", "clone", "--depth", "1", "--branch", NRC_TAG,
                        "--recurse-submodules",
                        NRC_GIT, str(src)], check=True)
    cmd = ["make", "-C", str(src), "CC=gcc-14", "CXX=g++-14",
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
    def _filter(coder):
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


def render_build_menu():
    template = GAMEPACK / GAMEFILE / "default_build_menu.xml.in"
    text = template.read_text(encoding="utf-8")
    python, script = build_menu_var()
    text = text.replace("@PYTHON@", xml_escape(python)).replace("@PEACEMAP@", xml_escape(script))
    if "@PYTHON@" in text or "@PEACEMAP@" in text:
        raise EnvError("could not render %s" % template)
    return text, '"%s" -u "%s"' % (python, script)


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
        raise EnvError("%s has no gamepacks/games/ folder: is it a NetRadiant-custom folder?" % layout["app"])
    if not os.access(str(games), os.W_OK):
        raise EnvError("%s is not writable (an AppImage's own folders are read-only): use an extracted "
                       "copy, e.g. 'peacemap.py editor'" % games)
    shutil.copy2(str(GAMEPACK / "games" / GAMEFILE), str(games / GAMEFILE))
    packdir = layout["app"] / "gamepacks" / GAMEFILE
    mirror_tree(GAMEPACK / GAMEFILE, packdir, skip=lambda p: p.name.endswith(".in"),
                keep=("default_build_menu.xml",))
    menu, var = render_build_menu()
    (packdir / "default_build_menu.xml").write_text(menu, encoding="utf-8")
    note("gamepack installed in %s (Build menu runs %s)" % (layout["app"] / "gamepacks", var))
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
            warn("%s is a customised Build menu without Peace's [peacemap] variable; Radiant uses it "
                 "instead of Peace's menu: delete it to get Peace's menu back" % copy)
            continue
        if xml_unescape(m.group(2)) == var:
            continue
        copy.write_text(text[:m.start(2)] + wanted + text[m.end(2):], encoding="utf-8")
        note("refreshed the [peacemap] variable in your customised Build menu %s" % copy)


def xml_unescape(s):
    return (s.replace("&quot;", '"').replace("&apos;", "'").replace("&lt;", "<")
             .replace("&gt;", ">").replace("&amp;", "&"))


def cmd_radiant(args):
    layout, _ = resolve_nrc()
    stage()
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
            raise EnvError("%s does not exist" % mp)
        if mp.suffix.lower() != ".map":
            raise EnvError("Radiant opens a .map given on its command line (environment.cpp cmdMap); "
                           "%s is not one" % mp)
        cmd.append(str(mp))
    note("starting %s" % " ".join('"%s"' % c if " " in c else c for c in cmd))
    kw = {"cwd": str(layout["app"])}
    if WINDOWS:
        kw["creationflags"] = getattr(subprocess, "DETACHED_PROCESS", 0x8)
    else:
        kw["start_new_session"] = True
    p = subprocess.Popen(cmd, **kw)
    try:
        code = p.wait(3)
    except subprocess.TimeoutExpired:
        note("Radiant is running (pid %d); its Build menu has Peace's entries" % p.pid)
        return 0
    raise EnvError("Radiant stopped at once (exit %d): read its output above%s" % (
        code, "" if WINDOWS or os.environ.get("DISPLAY") or os.environ.get("WAYLAND_DISPLAY")
        else " (no DISPLAY: run it from your desktop session)"))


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
        raise EnvError("cannot read %s: %s" % (path, e))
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
        # ( ... ), nested groups allowed; returns the numbers of a flat group
        nums, depth, flat = [], 0, True
        while True:
            t, _ = nxt()
            if t == "(":
                depth += 1
                if depth > 1:
                    flat = False
            elif t == ")":
                depth -= 1
                if depth == 0:
                    return nums if flat else None
            elif depth == 1:
                try:
                    nums.append(float(t))
                except ValueError:
                    pass

    def shader_name(t):
        t = t.replace("\\", "/")
        return t if t.lower().startswith("textures/") else "textures/" + t

    def faces(ent, prim):
        while peek() != "}":
            if peek() is None:
                raise MapReadError("the file ends inside a brush")
            pts = []
            while peek() == "(":
                g = group()
                if g is not None and len(g) >= 3:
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
                    while peek() != "}":
                        if peek() is None:
                            raise MapReadError("the file ends inside a patch")
                        if peek() == "(":
                            g = group()
                            if g is not None and len(g) >= 3:
                                ent.points.append(tuple(g[:3]))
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


BSP_LUMPS = {"entities": 0, "shaders": 1, "models": 7, "brushes": 8, "brushsides": 9, "fogs": 12,
             "surfaces": 13}


def read_bsp(path):
    """An IBSP 46 file (code/qcommon/qfiles.h): its entities, and which
    shaders each inline model's surfaces, brushes and brush sides use (model
    0 is worldspawn's; model *N belongs to the entity whose "model" is *N)."""
    try:
        data = Path(path).read_bytes()
    except OSError as e:
        raise EnvError("cannot read %s: %s" % (path, e))
    if len(data) < 8 + 17 * 8 or data[:4] != b"IBSP" or struct.unpack_from("<i", data, 4)[0] != 46:
        raise EnvError("%s is not a Quake 3 BSP (IBSP version 46)" % path)
    lumps = []
    for i in range(17):
        ofs, ln = struct.unpack_from("<ii", data, 8 + i * 8)
        if ofs < 0 or ln < 0 or ofs + ln > len(data):
            raise EnvError("%s is cut short (lump %d runs past its end)" % (path, i))
        lumps.append(data[ofs:ofs + ln])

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
        raise EnvError("%s: the entity lump cannot be read: %s" % (path, e))
    i = 0
    while i < len(toks):
        if toks[i][0] != "{":
            raise EnvError("%s: the entity lump has %r where { belongs" % (path, toks[i][0]))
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
            raise EnvError("%s cannot be read as a .map: %s" % (path, e))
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
    raise EnvError("%s: give a .map (or .reg) or a .bsp" % path)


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
        facts["note"] = "the game code cannot be read (%s)" % e
    try:
        r = subprocess.run([sys.executable, "-I", str(MAPPING / "radiant" / "make_entities.py"), "--json"],
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=60)
        data = json.loads(r.stdout.decode("utf-8"))
        facts["hidden"] = data.get("hidden", {})
        facts["missionpack"] = set(data.get("missionpack_only", []))
        facts["status"] = data.get("documented", {})
    except (OSError, ValueError, subprocess.SubprocessError) as e:
        facts["note"] = "mapping/radiant/make_entities.py --json failed (%s): dead classnames not checked" % e
    _GAME_FACTS = facts
    return facts


# Classnames only q3map2 reads (they never reach the game)
COMPILE_ONLY = ("_decal", "_skybox", "group_info", "misc_model", "func_group")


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


def lint(path, findings=None, assets=None):
    """Every shader, texture, model, sound and music file the map names must
    be in assets/baseq3: anything else is retail or missing. Returns Findings."""
    path = Path(path)
    ents, bsp, _ = load_entities(path)
    assets = assets or AssetIndex()
    f = findings or Findings()
    facts = game_facts()

    def shader_problem(ent, name, brushes=None, count=None, what="shader"):
        found, other = assets.shader(name)
        if found:
            return
        used = " (%d uses)" % count if count and count > 1 else ""
        if other:
            f.add("ERROR", ent, '%s "%s"%s is %s in assets/baseq3: the name must match the file\'s case, '
                  'or Linux does not find it - rename one of them' % (what, name, used, other), brushes=brushes)
        else:
            f.add("ERROR", ent, '%s "%s"%s does not resolve in assets/baseq3: no scripts/*.shader defines it '
                  'and there is no %s.tga/.jpg/.png - retexture with a Peace shader (common/*, peace_dev/*) '
                  'or add it to assets/baseq3' % (what, name, used, name), brushes=brushes)

    def file_problem(ent, key, rel, kind, alternatives=()):
        candidates = [rel] + list(alternatives)
        for c in candidates:
            exact, other = assets.file(c)
            if exact:
                return
        for c in candidates:
            exact, other = assets.file(c)
            if other:
                f.add("ERROR", ent, '"%s" names %s, but assets/baseq3 has %s: the case differs, so Linux does '
                      'not find it - make them match' % (key, rel, other))
                return
        f.add("ERROR", ent, '"%s" names the %s %s, which is not in assets/baseq3 - use a Peace %s or add '
              'the file to assets/baseq3' % (key, kind, rel, kind))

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
            shader_problem(ents[0] if ents else None, name, what="fog shader")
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
                shader_problem(ent, to.strip(), what='"%s" shader' % k)
            elif kl == "_celshader":
                shader_problem(ent, "textures/" + v if not v.lower().startswith("textures/") else v,
                               what='"_celshader"')
        model = ent.field("model")
        if model and not model.startswith("*"):
            file_problem(ent, "model", model, "model")
            exact, _ = assets.file(model)
            if exact and cls.lower() == "misc_model":
                inner = model_shaders(assets.root / exact)
                if inner is None:
                    f.add("WARN", ent, "the shaders inside %s are not checked (only MD3 and IQM are read): "
                          "check them by eye" % model)
                else:
                    for s in dict.fromkeys(inner):
                        if "*" in remaps:
                            continue
                        shader_problem(ent, remaps.get(norm(s), s), what='shader inside "model"')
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
                f.add("WARN", ent, "the game draws this item with %s, which is not in assets/baseq3 "
                      "(bg_misc.c bg_itemlist): retail art, so a Peace-only install shows nothing there - "
                      "place a Peace item or accept it" % world)
    return f


def cmd_lint(args):
    f = lint(args.map)
    return finish_step("lint", f)


def finish_step(name, f, extra_errors=0, extra_warnings=0, summary=True):
    f.emit()
    errors = f.count("ERROR") + extra_errors
    warnings = f.count("WARN") + extra_warnings
    if summary:
        if errors:
            say("%s: FAIL (%d errors, %d warnings)" % (name, errors, warnings), 3)
        else:
            say("%s: PASS (%d warnings)" % (name, warnings))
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
        f.add("ERROR", None, "the map has no entities: the game stops with G_Error \"SpawnEntities: no "
              "entities\" (g_spawn.c:632-634) - it needs a worldspawn")
        return f
    if world.classname.lower() != "worldspawn":
        f.add("ERROR", world, "the first entity is not worldspawn: the game stops with G_Error "
              "(SP_worldspawn, g_spawn.c:565-571) - make worldspawn the first entity", physics=True)
    for e in ents:
        if len(e.pairs) > 64:
            f.add("ERROR", e, "%d keys: the game stops with G_Error \"MAX_SPAWN_VARS\" over 64 "
                  "(g_spawn.c:545-546, g_local.h:351) - remove keys" % len(e.pairs), physics=True)
        size = sum(len(k) + len(v) + 2 for k, v in e.pairs)
        if size > 4096:
            f.add("ERROR", e, "its keys and values take %d bytes: the game stops with G_Error "
                  "\"MAX_SPAWN_VARS_CHARS\" over 4096 (g_spawn.c:487-489) - shorten them" % size, physics=True)
        cls = e.classname
        if not cls:
            f.add("WARN", e, "no classname: the game frees it (G_CallSpawn, g_spawn.c:273-276) - give it one "
                  "or delete it")
            continue
        if e.num > 0 and cls.lower() == "worldspawn":
            f.add("WARN", e, "a second worldspawn: it has no spawn function, so the game frees it "
                  "(g_spawn.c:294) - merge it into entity 0")
            continue
        if e.num == 0:
            continue
        low = cls.lower()
        if low in COMPILE_ONLY or low.startswith("light"):
            continue                       # q3map2's; the game never sees them
        if cls in facts["hidden"]:
            f.add("WARN", e, "a dead classname in Peace: %s - delete it" % facts["hidden"][cls])
        elif cls in facts["missionpack"]:
            f.add("WARN", e, "Team Arena only: the baseq3 game has no spawn function for it, so it is freed "
                  "(\"%s doesn't have a spawn function\", g_spawn.c:294) - delete it" % cls)
        elif facts["spawn"] and cls not in facts["spawn"] and cls not in facts["items"]:
            f.add("WARN", e, "unknown classname: the game has no spawn function for it and frees it "
                  "(\"%s doesn't have a spawn function\", g_spawn.c:294) - check the spelling (classnames "
                  "are case-sensitive) or delete it" % cls)
        if low == "target_speaker" and e.get("noise") is None:
            f.add("ERROR", e, "a target_speaker without \"noise\" stops the map loading with G_Error "
                  "(g_target.c:205-206) - give it a sound")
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
            f.add("WARN", e, "\"target\" %s names no entity's \"targetname\": nothing happens when it fires "
                  "(G_PickTarget prints \"target %s not found\", g_utils.c:216) - fix the name" % (t, t))

    for g in gametypes:
        rules_for(ents, g, f)
    rules_arena(path, ents, gametypes, f)
    return f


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
                f.add("ERROR", world, "no %s: the %s spawn on the deathmatch spots instead (SelectCTFSpawnPoint, "
                      "g_team.c:1018-1024)%s - place %s starts for the %s"
                      % (side, role, "" if dm else ", and there are none: the server stops with G_Error "
                         "\"Couldn't find a spawn point\" (g_client.c:244)", side, role), g, physics=True)
            elif len(lst) < 4:
                f.add("WARN", world, "only %d %s (%s' starts): S&D puts a whole team on its starts at once - "
                      "dev/SEARCH_AND_DESTROY.md asks for 4 or more a side" % (len(lst), side, role), g, physics=True)
            elif len(lst) > 32:
                f.add("WARN", world, "%d %s: only the first 32 free ones are ever picked "
                      "(MAX_TEAM_SPAWN_POINTS, g_team.c:967-1002) - remove some" % (len(lst), side), g)
    else:
        # FFA and TDM use the deathmatch spots (g_client.c:1133-1147; GT_TEAM < GT_CTF)
        if not dm:
            f.add("ERROR", world, "no info_player_deathmatch: the first player to spawn stops the server with "
                  "G_Error \"Couldn't find a spawn point\" (g_client.c:241-245) - place some", g, physics=True)
        elif len(dm) == 1:
            f.add("WARN", world, "only one info_player_deathmatch: a second player spawns onto the first and "
                  "kills them (SelectRandomFurthestSpawnPoint g_client.c:239-250, G_KillBox) - place more",
                  g, physics=True)
        elif len(dm) > 128:
            f.add("WARN", world, "%d info_player_deathmatch: only 128 are considered (MAX_SPAWN_POINTS, "
                  "g_client.c:111,188-231) - remove some" % len(dm), g)
        initial = [e for e in dm if e.spawnflags() & 1 and not as_int(e.get("nohumans"))]
        for e in initial[1:]:
            f.add("WARN", e, "flagged 'initial', but only the first such spot (entity %d) is ever used "
                  "(SelectInitialSpawnPoint, g_client.c:309-330) - clear the flag" % initial[0].num, g, physics=True)
        if dm and all(as_int(e.get("nohumans")) for e in dm):
            f.add("WARN", world, "every info_player_deathmatch has \"nohumans\": players always get the first "
                  "one (g_client.c:198-203,239-250) - remove the key", g, physics=True)

    # FindIntermissionPoint: the first info_player_intermission, else a
    # deathmatch spot (g_main.c:966-987); spectators start there
    if not inter:
        f.add("WARN" if dm else "ERROR", world, "no info_player_intermission: spectators and the end-of-game "
              "view use a deathmatch spot instead (g_main.c:971-973)%s - place one"
              % ("" if dm else ", and there are none, so the first spectator (in team games everyone joins "
                 "as one) stops the server with G_Error \"Couldn't find a spawn point\" (g_client.c:244)"),
              g, physics=True)
    for e in inter[1:]:
        f.add("WARN", e, "never used: the game takes the first info_player_intermission (entity %d, "
              "g_main.c:971) - remove it" % inter[0].num, g, physics=True)

    if gt != GT_SND:
        return
    # SP_peace_bombsite, in entity order (g_snd.c:124-138); freed outside S&D (g_snd.c:126)
    sites = {}
    for e in here:
        if e.classname != "peace_bombsite":
            continue
        raw = e.get("site")
        if raw is not None and not re.match(r"\s*[-+]?\d", raw):
            f.add("WARN", e, "\"site\" \"%s\" reads as %d (G_SpawnInt is atoi, g_snd.c:127) - use 0 for A "
                  "or 1 for B" % (raw, as_int(raw)), g)
        index = as_int(raw if raw is not None else "0")
        if index < 0 or index >= 2:
            f.add("ERROR", e, "\"site\" is %d: only 0 (A) and 1 (B) exist (SND_MAX_SITES 2, bg_public.h), so the "
                  "game frees it (\"SND: invalid or duplicate bomb site\", g_snd.c:129-131) - set \"site\" to 0 "
                  "or 1" % index, g, physics=True)
            continue
        if index in sites:
            f.add("ERROR", e, "site %s (\"site\" %d) is already entity %d, so the game frees this one (\"SND: "
                  "invalid or duplicate bomb site\", g_snd.c:129-131) - give each site its own \"site\" (0 = A, "
                  "1 = B; a missing key is 0)" % ("AB"[index], index, sites[index].num), g, physics=True)
            continue
        sites[index] = e
        rv = e.get("radius")
        if rv is not None and not re.match(r"\s*[-+]?(\d|\.\d)", rv):
            f.add("WARN", e, "\"radius\" \"%s\" reads as 0 (G_SpawnFloat is atof, g_snd.c:128) and is clamped "
                  "to 32 - give a number from 32 to 160" % rv, g)
        radius = as_float(rv if rv is not None else "72")
        if radius < 32 or radius > 160:
            f.add("WARN", e, "\"radius\" %s is clamped to %s (Com_Clamp(32, 160), g_snd.c:133) - use 32 to 160"
                  % (rv, fmt_num(min(160.0, max(32.0, radius)))), g, physics=True)
        known = ("classname", "origin", "site", "radius", "gametype", "notteam", "notfree", "notsingle",
                 "notq3a", "angle", "angles", "targetname")
        extra = [k for k, _ in e.pairs if k.lower() not in known]
        if e.get("spawnflags") not in (None, "0"):
            f.add("WARN", e, "\"spawnflags\" does nothing on a peace_bombsite (g_snd.c:124-138 reads only "
                  "\"site\" and \"radius\") - remove it", g)
        for k in extra:
            if k.lower() != "spawnflags":
                f.add("WARN", e, "\"%s\" does nothing on a peace_bombsite (SP_peace_bombsite reads only \"site\" "
                      "and \"radius\", g_snd.c:124-138) - remove it" % k, g)
        if e.origin() is None:
            f.add("ERROR", e, "no origin: the site sits at the world's origin - place it in the editor", g)
    if not sites:
        f.add("ERROR", world, "no peace_bombsite: S&D never starts a round on this map (\"SND: map has no "
              "peace_bombsite\", g_snd.c:155) - place site A (\"site\" \"0\") and site B (\"site\" \"1\")",
              g, physics=True)
    elif len(sites) == 1:
        f.add("WARN", world, "only one peace_bombsite: S&D plays with a single site (SND_MAX_SITES is 2: A and "
              "B) - place the other", g, physics=True)


def rules_arena(path, ents, gametypes, f):
    """scripts/<map>.arena puts the map in the server menu's list: both UIs
    read every scripts/*.arena (q3_ui ui_gameinfo.c:187-195), and the Start
    Server menu lists a map in a game type only when its "type" names it
    (GametypeBits, ui_startserver.c:114-158, 264-278: ffa, team, snd)."""
    name = Path(path).stem
    world = ents[0]
    arena = find_beside(path, "scripts", name, (".arena",))
    if not arena:
        f.add("WARN", world, "no %s.arena: the map is missing from the server menu's list (+devmap still "
              "loads it) - add mapping/scripts/%s.arena with map, longname and type" % (name, name))
        return
    blocks = [b for b in parse_arena(arena) if b.get("map", "").lower() == name.lower()]
    if not blocks:
        f.add("WARN", world, "%s has no block whose map is \"%s\": the menu cannot load the map from it - "
              "set map \"%s\"" % (arena, name, name))
        return
    types = blocks[0].get("type", "").lower().split()
    words = {"sd": "snd", "ffa": "ffa", "tdm": "team"}
    menu = {"sd": "Search and Destroy", "ffa": "Free For All", "tdm": "Team Deathmatch"}
    for g in gametypes:
        if words[g] not in types:
            f.add("WARN", world, "%s's type \"%s\" lacks \"%s\": the Start Server menu does not offer the map "
                  "in %s (ui_startserver.c:264-278) - add it" % (arena.name, " ".join(types), words[g], menu[g]),
                  g)


def gametype_list(value):
    return ["sd", "ffa", "tdm"] if value == "all" else [value]


def cmd_rules(args):
    gts = gametype_list(args.gametype)
    f = rules(args.map, gts)
    return finish_step("rules", f)


# ---------------------------------------------------------------------------
# physics: mapping/check's mapcheck
# ---------------------------------------------------------------------------

def mapcheck_exe():
    return MAPCHECK_OUT / ("mapcheck" + EXE)


def mapcheck_stale(exe):
    if not exe.is_file():
        return True
    t = exe.stat().st_mtime
    globs = [(MAPCHECK_DIR, "*"), (REPO / "code" / "game", "bg_*"), (REPO / "code" / "qcommon", "cm_*"),
             (REPO / "code" / "qcommon", "q_*"), (REPO / "code" / "qcommon", "qfiles.h"),
             (REPO / "code" / "qcommon", "surfaceflags.h")]
    for d, pattern in globs:
        for p in d.glob(pattern):
            if p.is_file() and p.stat().st_mtime > t:
                return True
    return False


def find_vcvars():
    """vcvars64.bat of the newest Visual Studio with the C++ tools (vswhere)."""
    pf = os.environ.get("ProgramFiles(x86)") or os.environ.get("ProgramFiles") or "C:/Program Files (x86)"
    vswhere = Path(pf) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        return None
    r = subprocess.run([str(vswhere), "-latest", "-products", "*", "-requires",
                        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
                       stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    path = r.stdout.decode("utf-8", "replace").strip().splitlines()
    if not path:
        return None
    bat = Path(path[0]) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    return bat if bat.is_file() else None


def build_mapcheck():
    """Builds the checker with mapping/check's own scripts: cc on Linux,
    MSVC's cl on Windows (from a Native Tools prompt, or found with
    vswhere)."""
    if WINDOWS:
        script = MAPCHECK_DIR / "run-mapcheck.cmd"
        if shutil.which("cl"):
            cmd = ["cmd", "/d", "/c", str(script)]
        else:
            bat = find_vcvars()
            if not bat:
                raise EnvError("cannot build the map checker: no cl.exe (run from an x64 Native Tools "
                               "Command Prompt for VS) and no Visual Studio found with vswhere")
            cmd = 'cmd /d /s /c ""%s" >nul && "%s""' % (bat, script)
    else:
        cc = os.environ.get("CC", "cc")
        if not shutil.which(cc.split()[0]):
            raise EnvError("cannot build the map checker: no C compiler (%s); install gcc or clang" % cc)
        cmd = ["sh", str(MAPCHECK_DIR / "run-mapcheck.sh")]
    note("building the map checker (%s)" % (MAPCHECK_DIR / ("run-mapcheck.cmd" if WINDOWS else "run-mapcheck.sh")))
    r = subprocess.run(cmd, cwd=str(REPO))
    if r.returncode != 0 or not mapcheck_exe().is_file():
        raise EnvError("the map checker did not build (exit %d)" % r.returncode)
    return mapcheck_exe()


def ensure_mapcheck():
    exe = mapcheck_exe()
    if mapcheck_stale(exe):
        try:
            return build_mapcheck()
        except EnvError:
            if exe.is_file():
                warn("the map checker is older than its sources and cannot be rebuilt here: using it as it is")
                return exe
            raise
    return exe


MAPCHECK_LINE = re.compile(r"^(ERROR|WARN|OK) (\d+) (\S+) (\([^)]*\)): (.*)$")


def physics(bsp, gametype, mapfile=None, verbose=False):
    """Runs mapcheck; returns (errors, warnings, ok_lines)."""
    exe = ensure_mapcheck()
    cmd = [str(exe), "--gametype", gametype]
    if mapfile:
        cmd += ["--map", str(mapfile)]
    cmd.append(str(bsp))
    r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    out = r.stdout.decode("utf-8", "replace").splitlines()
    if r.returncode == 2:
        raise EnvError("mapcheck cannot load %s: %s" % (bsp, r.stderr.decode("utf-8", "replace").strip()))
    radiant = bool(mapfile) and not any("does not match the BSP" in s or "cannot be read" in s for s in out)
    errors = warnings = oks = 0
    for line in out:
        m = MAPCHECK_LINE.match(line)
        if m:
            level, num, cls, where, msg = m.groups()
            text = "%s entity %s %s %s: %s" % (level, num, cls, where, msg)
            if level == "OK":
                oks += 1
                if verbose:
                    say(text)
                continue
            if level == "ERROR":
                errors += 1
            else:
                warnings += 1
            say(text, LEVELS[level])
            if OUT.link and radiant and int(num) > 0:
                OUT.link.select(text, int(num), 0)
        elif line.startswith(("PASS", "FAIL")):
            say("physics: " + line, 3 if line.startswith("FAIL") else 1)
        elif verbose and line.strip():
            say(line)
    if r.returncode not in (0, 1):
        raise EnvError("mapcheck exited %d: %s" % (r.returncode, r.stderr.decode("utf-8", "replace").strip()))
    return errors, warnings, oks


def cmd_physics(args):
    bsp = Path(args.map)
    if bsp.suffix.lower() != ".bsp":
        bsp = bsp.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s does not exist: compile the map first" % bsp)
    mapfile = bsp.with_suffix(".map")
    e, w, _ = physics(bsp, args.gametype, mapfile if mapfile.is_file() else None, args.verbose)
    return 1 if e else 0


# ---------------------------------------------------------------------------
# check
# ---------------------------------------------------------------------------

def check(path, gametype, verbose=False):
    """lint + rules + physics. Where physics runs, the rules mapcheck also
    reports (the counts and the sites' keys) are printed once, by physics."""
    path = Path(path)
    if not path.is_file():
        raise EnvError("%s does not exist" % path)
    gts = gametype_list(gametype)
    ext = path.suffix.lower()
    if ext in (".map", ".reg"):
        mapfile, bsp = path, path.with_suffix(".bsp")
    elif ext == ".bsp":
        bsp, mapfile = path, path.with_suffix(".map")
    else:
        raise EnvError("%s: give a .map or a .bsp" % path)
    source = mapfile if mapfile.suffix.lower() == ".map" and mapfile.is_file() else None
    errors = warnings = 0
    say("== lint %s" % path)
    f = lint(path)
    finish_step("lint", f, summary=False)
    errors += f.count("ERROR")
    warnings += f.count("WARN")

    skip = None
    if not bsp.is_file():
        skip = "no %s: physics skipped - compile the map, then check again" % bsp.name
    elif ext != ".bsp" and bsp.stat().st_mtime < mapfile.stat().st_mtime:
        skip = "%s is older than %s: physics skipped - compile again, then check" % (bsp.name, mapfile.name)
    else:
        try:
            ensure_mapcheck()
        except EnvError as err:
            skip = "physics skipped: %s" % err

    say("== rules %s [%s]" % (path, ",".join(gts)))
    f = rules(path, gts)
    shared = f if skip else f.without_physics()
    finish_step("rules", shared, summary=False)
    errors += shared.count("ERROR")
    warnings += shared.count("WARN")
    say("== physics %s [%s]" % (bsp, ",".join(gts)))
    if skip:
        say("WARN map: " + skip, 2)
        warnings += 1
    else:
        try:
            e, w, _ = physics(bsp, gametype, source, verbose)
            errors += e
            warnings += w
        except EnvError as err:
            say("WARN map: physics failed to run: %s" % err, 2)
            warnings += 1
            rest = Findings(gts)
            rest.items = [i for i in f.items if i["physics"]]
            finish_step("rules", rest, summary=False)
            errors += rest.count("ERROR")
            warnings += rest.count("WARN")
    if errors:
        say("check: FAIL (%d errors, %d warnings)" % (errors, warnings), 3)
        return 1
    say("check: PASS (%d warnings)" % warnings)
    return 0


def cmd_check(args):
    return check(args.map, args.gametype, args.verbose)


# ---------------------------------------------------------------------------
# compile
# ---------------------------------------------------------------------------

COMPILE_STAGES = {
    "bsp-only": [["-meta"]],
    "quick": [["-meta"], ["-vis", "-fast", "-saveprt"], ["-light", "-fast", "-filter"]],
    "final": [["-meta"], ["-vis", "-saveprt"],
              ["-light", "-fast", "-patchshadows", "-samples", "2", "-filter", "-bounce", "2"]],
}


def run_q3map2(cmd, relay):
    """Runs one q3map2 stage; echoes its output, relays its monitor frames to
    Radiant over our one connection (Radiant counts a monitored line as done
    when ITS connection closes, so each stage gets -connect to us instead),
    and notes a leak. Returns (exit code, leaked)."""
    listener = None
    if relay:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        cmd = [cmd[0], "-connect", "127.0.0.1:%d" % listener.getsockname()[1]] + cmd[1:]
    p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    state = {"leaked": False}

    def pump():
        for raw in p.stdout:
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            if "leaked" in line.lower():
                state["leaked"] = True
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
                relay.frame(body)
            conn.close()
    rc = p.wait()
    t.join(5)
    return rc, state["leaked"]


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


def compile_map(path, mode="quick", threads=None):
    mapfile = Path(path).resolve()
    if mapfile.suffix.lower() not in (".map", ".reg"):
        raise EnvError("%s: compile takes a .map (or a Radiant region .reg)" % path)
    if not mapfile.is_file():
        raise EnvError("%s does not exist" % mapfile)
    q3map2, source = resolve_q3map2()
    stage(quiet=True)
    home = q3map2_home()
    base = [str(q3map2), "-game", "quake3", "-fs_basepath", str(STAGE.resolve()), "-fs_homepath", str(home)]
    if threads:
        base += ["-threads", str(threads)]
    stages = COMPILE_STAGES[mode]
    note("compile %s (%s, %d stage%s) with %s [%s] on the Peace-only stage %s"
         % (mapfile.name, mode, len(stages), "" if len(stages) == 1 else "s", q3map2, source, STAGE))
    started = time.time()
    for n, extra in enumerate(stages):
        cmd = base[:1] + extra[:1] + base[1:] + extra[1:] + [str(mapfile)]
        note("stage %d/%d: q3map2 %s" % (n + 1, len(stages), " ".join(extra)))
        rc, leaked = run_q3map2(cmd, OUT.link)
        if rc != 0:
            say("ERROR map: q3map2 %s failed (exit %d) - read its output above" % (extra[0], rc), 3)
            return 1
        if leaked:
            say("ERROR map: the map leaks: the void outside reaches an entity, so q3map2 cannot tell inside "
                "from outside (no vis, broken light) - in Radiant use File, Pointfile to see the leak's line "
                "(%s) and seal the hole with a structural brush" % mapfile.with_suffix(".lin").name, 3)
            return 1
    bsp = mapfile.with_suffix(".bsp")
    note("compiled %s in %.1f s" % (bsp, time.time() - started))
    return 0


def cmd_compile(args):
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

# Console lines that say a map did not load as made, from the code that prints them
LOG_PROBLEMS = [
    (re.compile(r"^ERROR: (.*)"), "ERROR", "the server dropped the map (Com_Error): {0}"),
    (re.compile(r"^Sys_Error: (.*)|Couldn't load default\.cfg"), "ERROR", "the engine stopped: {0}"),
    (re.compile(r"^SND: map has no peace_bombsite"), "ERROR",
     "no peace_bombsite: S&D never starts a round (g_snd.c:155) - place sites A and B"),
    (re.compile(r"^SND: invalid or duplicate bomb site (-?\d+)"), "ERROR",
     "bomb site {0} was freed as invalid or a duplicate (g_snd.c:129-131) - fix the sites' \"site\" keys"),
    (re.compile(r"^FinishSpawningItem: (\S+) startsolid at (.*)"), "ERROR",
     "{0} at {1} starts in solid and was freed (g_items.c:1061-1066) - raise it off the floor and walls"),
    (re.compile(r"^(\S+) doesn't have a spawn function"), "WARN",
     "{0} has no spawn function and was freed (g_spawn.c:294)"),
    (re.compile(r"^G_PickTarget: target (.*) not found"), "WARN", "target {0} names no entity (g_utils.c:216)"),
    (re.compile(r"^(func_train .*|Train corner .*|path_corner with no targetname.*|untargeted .*|"
                r".* is a bad target|Couldn't find teleporter destination|.*has random >= wait|"
                r"Couldn't find target for misc_partal_surface)$"), "WARN", "{0}"),
    # the game's own map warnings (g_utils.c:255, g_items.c:1110-1180); the
    # engine's other WARNING lines (sound, network, ...) are not the map's
    (re.compile(r"^WARNING: (Entity used itself\.|No team_\w+ in map)"), "WARN", "{0}"),
    (re.compile(r"spawndummy: (.*)"), "WARN", "spawndummy: {0}"),
    (re.compile(r"Received signal (\d+)"), "SIGNAL", "{0}"),
]


def scan_log(lines, name, gt, dedicated):
    problems = []
    loaded = False
    begun = 0
    for raw in lines:
        line = COLOR.sub("", raw).strip()
        if line == "------- Game Initialization -------":
            loaded = True
        if line.startswith("ClientBegin: "):
            begun += 1
        for rx, level, msg in LOG_PROBLEMS:
            m = rx.search(line)
            if not m:
                continue
            if level == "SIGNAL":
                if m.group(1) not in ("2", "15"):       # ours: SIGTERM, or Ctrl+C
                    problems.append(("ERROR", "the engine crashed (signal %s)" % m.group(1)))
                break
            if gt != GT_SND and "peace_bombsite" in msg:
                break
            groups = [g or line for g in m.groups()] or [line]
            problems.append((level, msg.format(*groups)))
            break
    if not loaded:
        problems.append(("ERROR", "the game never initialised on %s: read the output above" % name))
    elif dedicated and begun < 2:
        problems.append(("WARN", "only %d of the 2 training dummies entered the game" % begun))
    return problems


def cmd_test(args):
    target = Path(args.map).resolve()
    bsp = target if target.suffix.lower() == ".bsp" else target.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s does not exist: compile the map first" % bsp)
    src = bsp.with_suffix(".map")
    if src.is_file() and src.stat().st_mtime > bsp.stat().st_mtime:
        warn("%s is older than %s: testing the old compile" % (bsp.name, src.name))
    name = bsp.stem
    gt = GAMETYPES[args.gametype]
    game, gsource = resolve_game()
    binary = game / (("ioq3ded" if args.dedicated else "ioquake3") + EXE)
    if not binary.is_file():
        raise EnvError("no %s in the game folder %s [%s]" % (binary.name, game, gsource))
    home, hsource, explicit = resolve_homepath()
    if not home:
        raise EnvError("no homepath: set one with 'peacemap.py config --homepath DIR'")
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
        cmd += ["+set", "fs_homepath", str(home)]
    if args.dedicated:
        # no network ports and no botlib (Peace ships no bot files); two
        # training dummies (g_svcmds.c Svcmd_SpawnDummy_f) so spawns and the
        # S&D round really start
        cmd += ["+set", "net_enabled", "0", "+set", "bot_enable", "0"]
    cmd += ["+set", "sv_pure", "0", "+set", "vm_game", "0", "+set", "vm_cgame", "0", "+set", "vm_ui", "0",
            "+set", "g_gametype", str(gt), "+devmap", name]
    if args.dedicated:
        cmd += (["+spawndummy", "red", "+spawndummy", "blue"] if gt >= GT_TEAM else ["+spawndummy", "+spawndummy"])
    note("starting %s" % " ".join('"%s"' % c if " " in c else c for c in cmd))
    lines = []
    try:
        p = subprocess.Popen(cmd, cwd=str(game), stdin=subprocess.PIPE if args.dedicated else None,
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
    problems = scan_log(lines, name, gt, args.dedicated)
    for level, msg in problems:
        say("%s map: %s" % (level, msg), LEVELS[level])
    errors = sum(1 for level, _ in problems if level == "ERROR")
    if args.dedicated:
        if errors:
            say("test: FAIL (%d errors, %d warnings) after %d s on the dedicated server"
                % (errors, len(problems) - errors, args.seconds), 3)
            return 1
        say("test: PASS (%d warnings): %s loaded in %s and ran %d s" %
            (len(problems), name, args.gametype, args.seconds))
        return 0
    return 1 if errors else 0


# ---------------------------------------------------------------------------
# install, ci
# ---------------------------------------------------------------------------

def cmd_install(args):
    target = Path(args.map).resolve()
    bsp = target if target.suffix.lower() == ".bsp" else target.with_suffix(".bsp")
    if not bsp.is_file():
        raise EnvError("%s does not exist: compile the map first" % bsp)
    into = Path(args.into).resolve() if args.into else ASSETS
    name = bsp.stem
    f = lint(bsp)
    if f.count("ERROR"):
        f.emit()
        say("install: refused: %s names assets that are not Peace's (above) - fix them, compile and "
            "install again" % bsp.name, 3)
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


def arena_gametype(mapfile):
    arena = find_beside(mapfile, "scripts", Path(mapfile).stem, (".arena",))
    if arena:
        for b in parse_arena(arena):
            if b.get("map", "").lower() == Path(mapfile).stem.lower():
                return "sd" if "snd" in b.get("type", "").lower().split() else "ffa"
    return "ffa"


def cmd_ci(args):
    stage()
    ensure_mapcheck()
    resolve_q3map2()
    maps = sorted((MAPPING / "src").glob("*.map"))
    if not maps:
        raise EnvError("no maps in %s" % (MAPPING / "src"))
    results = []
    for m in maps:
        gt = arena_gametype(m)
        say("==== %s (%s)" % (m.name, gt))
        rc = compile_map(m, "quick", args.threads)
        if rc:
            results.append((m.name, gt, "compile FAILED"))
            continue
        rc = check(m, gt)
        results.append((m.name, gt, "FAILED" if rc else "passed"))
    say("==== ci summary")
    for name, gt, result in results:
        say("  %-28s %-4s %s" % (name, gt, result), 3 if "FAIL" in result else 1)
    failed = sum(1 for r in results if "FAIL" in r[2])
    say("ci: %s (%d of %d maps failed)" % ("FAIL" if failed else "PASS", failed, len(results)))
    return 1 if failed else 0


# ---------------------------------------------------------------------------
# command line
# ---------------------------------------------------------------------------

def main(argv=None):
    ap = argparse.ArgumentParser(prog="peacemap.py", description="Peace's map tool (see the module doc).")
    sub = ap.add_subparsers(dest="command", metavar="COMMAND")

    def add(name, help_text, connect=False, gametype=None):
        p = sub.add_parser(name, help=help_text)
        if connect:
            p.add_argument("--connect", metavar="ADDR",
                           help="send the output to Radiant's build monitor ([MonitorAddress])")
        if gametype:
            p.add_argument("--gametype", choices=gametype, default=gametype[0])
        return p

    p = add("config", "write or print mapping/peacemap.local.json")
    p.add_argument("--nrc", metavar="DIR")
    p.add_argument("--game", metavar="DIR")
    p.add_argument("--homepath", metavar="DIR")
    p.set_defaults(func=cmd_config)

    p = add("editor", "get NetRadiant-custom %s into mapping/.nrc and record it" % NRC_TAG)
    p.add_argument("--dir", metavar="DIR", help="where to put it (default mapping/.nrc)")
    p.add_argument("--build", action="store_true", help="build it from source (Linux) instead of the release")
    p.add_argument("--force", action="store_true", help="get or build it again")
    p.set_defaults(func=cmd_editor)

    p = add("stage", "refresh the Peace-only stage (mapping/.stage)")
    p.set_defaults(func=cmd_stage)

    p = add("radiant", "install the gamepack and start Radiant")
    p.add_argument("map", nargs="?", metavar="MAP")
    p.set_defaults(func=cmd_radiant)

    p = add("compile", "compile a .map with q3map2 on the stage", connect=True)
    p.add_argument("map", metavar="MAP")
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--bsp-only", action="store_true", help="geometry and leaks only")
    mode.add_argument("--quick", action="store_true", help="fast vis and light (default)")
    mode.add_argument("--final", action="store_true", help="full vis and light")
    p.add_argument("--threads", type=int, metavar="N")
    p.set_defaults(func=cmd_compile)

    p = add("lint", "every asset the map names must be Peace's", connect=True)
    p.add_argument("map", metavar="MAP|BSP")
    p.set_defaults(func=cmd_lint)

    gts = ["sd", "ffa", "tdm", "all"]
    p = add("rules", "entity rules from the game code", connect=True, gametype=gts)
    p.add_argument("map", metavar="MAP|BSP")
    p.set_defaults(func=cmd_rules)

    p = add("physics", "run mapcheck (real Pmove) on a BSP", connect=True, gametype=gts)
    p.add_argument("map", metavar="BSP")
    p.add_argument("--verbose", "-v", action="store_true", help="also print the OK lines")
    p.set_defaults(func=cmd_physics)

    p = add("check", "lint + rules + physics", connect=True, gametype=gts)
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--verbose", "-v", action="store_true", help="also print physics' OK lines")
    p.set_defaults(func=cmd_check)

    p = add("test", "copy the map to the homepath and start the game on it", connect=True,
            gametype=["sd", "ffa", "tdm"])
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--dedicated", action="store_true", help="a dedicated server load check instead")
    p.add_argument("--seconds", type=int, default=15, metavar="N", help="how long --dedicated runs (15)")
    p.set_defaults(func=cmd_test)

    p = add("install", "copy a finished map into assets/baseq3")
    p.add_argument("map", metavar="MAP|BSP")
    p.add_argument("--into", metavar="DIR", help="another baseq3 folder to install into")
    p.set_defaults(func=cmd_install)

    p = add("ci", "compile and check every mapping/src/*.map")
    p.add_argument("--threads", type=int, metavar="N")
    p.set_defaults(func=cmd_ci)

    args = ap.parse_args(argv)
    if not getattr(args, "func", None):
        ap.print_help()
        return 2
    try:
        if getattr(args, "connect", None):
            OUT.link = RadiantLink(args.connect)
        return args.func(args)
    except EnvError as e:
        msg = "peacemap: error: %s" % e
        print(msg, file=sys.stderr, flush=True)
        if OUT.link:
            OUT.link.message(3, msg)      # level 3: Radiant stops the rest of the build
        return 2
    except KeyboardInterrupt:
        return 2
    finally:
        if OUT.link:
            OUT.link.close()
            OUT.link = None


if __name__ == "__main__":
    sys.exit(main())
