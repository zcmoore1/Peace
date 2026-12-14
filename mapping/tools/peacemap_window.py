#!/usr/bin/env python3
r"""Peace's map tool window: the front door to the map tool.

Double-click mapping\Peace Mapping.cmd on Windows (mapping/peace-mapping.sh
elsewhere), or run  peace window. From top to bottom it shows:

  What the tool needs   Python, the editor (Radiant), the game and the map
                        checker: each ready or not, with one line on how to
                        fix it and a button where the tool can fix it itself.
                        The first time, it gets the editor and builds the map
                        checker by itself.
  Maps                  your maps (mapping/maps) with their pictures, and the
                        examples (mapping/src), which open as your own copy.
  The map               its picture, its modes and whether it is in the game;
                        Edit in Radiant, Build and Play (in the mode chosen
                        beside it), Check, Add to game or Remove from game.
                        More: a final build and the optional Balance review.
  Problems              what the last build, check or play found: what is
                        wrong, where, how to fix it, and how to select it in
                        Radiant.
  At the bottom         what the tool is doing, in its own words.

Everything it does is a command of mapping/tools/peacemap.py (peace new,
edit, play, check, add-to-game, ...), run in the background so the window
never freezes; it reads  peace setup --json  and the problems files the
commands write beside each map (NAME.problems.json, NAME.review.json).

For checking it (continuous integration, screenshots):
  --smoke-test [SECONDS]   open with the real data, select a map, show its
                           problems, then close after SECONDS (default 6).
                           Prints what it showed; exit 0 when everything
                           loaded, 1 when something did not
  --select NAME            the map to select first (a name or a .map path)
  --view VIEW              what to open on top: new (the New map window) or
                           copy (the name of a copy of the selected example)
  --screenshot FILE.png    with --smoke-test: a picture of the window, taken
                           just before it closes (Windows: PowerShell; Linux:
                           ImageMagick's import)

Standard library only (Tkinter), Python 3.9 or later; Windows and Linux.
"""

import argparse
import base64
import json
import os
import queue
import re
import struct
import subprocess
import sys
import threading
import time
import zlib
from pathlib import Path

TOOLS = Path(__file__).resolve().parent
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))
sys.dont_write_bytecode = True          # no __pycache__ beside the tools
PEACEMAP = TOOLS / "peacemap.py"
WINDOWS = os.name == "nt"
MACOS = sys.platform == "darwin"
CREATE_NO_WINDOW = 0x08000000           # winbase.h: a console process with no console window

try:
    import peacemap as pm                       # the map tool: its folders and what it knows of maps
    import peacemap_messages as messages
    TOOL_PROBLEM = None
except Exception as _e:                         # a damaged copy: main() says so plainly
    pm = messages = None
    TOOL_PROBLEM = ("The map tool is incomplete: %s or %s is missing or damaged (%s). Get the repository's copy "
                    "back (git checkout -- mapping/tools), then try again."
                    % (TOOLS / "peacemap.py", TOOLS / "peacemap_messages.py", _e))

try:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
    from tkinter import font as tkfont
except Exception:                               # a Python without Tk: main() says how to get it
    tk = None

MODE_SHORT = {"sd": "S&D", "tdm": "TDM", "ffa": "FFA"}
MODE_NAMES = {"sd": "Search and Destroy", "tdm": "Team Deathmatch", "ffa": "Free For All"}
MODE_ORDER = ("sd", "tdm", "ffa")
SIZES = [("small", "Small", "about 8 s to run across"),
         ("medium", "Medium", "about 13 s to run across"),
         ("large", "Large", "about 19 s to run across")]

# sizes at 100 % scaling; everything is scaled with the screen
THUMB = (64, 48)                        # a map's picture in the list
PREVIEW = (256, 192)                    # the selected map's picture
LIST_BG = (255, 255, 255)
PLACEHOLDER = (214, 216, 220)
PLACEHOLDER_EDGE = (160, 164, 170)
PROBLEM_RED = (196, 43, 28)
NOTE_AMBER = (214, 150, 0)

# what a command was, for "Last checked ... (by Build and Play)"
COMMAND_LABELS = {"build": "Build", "check": "Check", "play": "Build and Play", "add-to-game": "Add to game",
                  "balance": "Balance review", "timings": "Balance review", "audit": "Balance review",
                  "ci": "the check of the examples", "compile": "Build", "test": "Play", "playtest": "Play",
                  "install": "Add to game"}


# ---------------------------------------------------------------------------
# Pictures: Tk cannot read the game's TGA pictures, so they are decoded here
# and handed to Tk as a PPM (or a PNG for an older Tk) in memory
# ---------------------------------------------------------------------------

def read_tga(data):
    """(width, height, rgb) of a TGA picture: rgb is 3 bytes a pixel, rows
    from the top. Reads what painting programs and the game's own pictures
    use: true colour (16, 24 or 32 bit), grey and colour-mapped, plain or
    run-length packed, from either corner. ValueError for anything else."""
    data = bytes(data)
    if len(data) < 18:
        raise ValueError("too short to be a TGA picture")
    id_len, cmap_type, kind = data[0], data[1], data[2]
    cmap_first, cmap_len, cmap_bits = struct.unpack_from("<HHB", data, 3)
    w, h, bits, desc = struct.unpack_from("<HHBB", data, 12)
    base, packed = kind & ~8, bool(kind & 8)
    if base not in (1, 2, 3) or not w or not h or w > 16384 or h > 16384:
        raise ValueError("not a TGA picture this window can show (type %d, %dx%d)" % (kind, w, h))
    if base == 1 and cmap_type != 1:
        raise ValueError("a colour-mapped TGA picture without its colours")
    pos = 18 + id_len
    palette = None
    if cmap_type == 1:
        entry = (cmap_bits + 7) // 8
        table = data[pos:pos + cmap_len * entry]
        pos += cmap_len * entry
        if len(table) < cmap_len * entry or entry not in (2, 3, 4):
            raise ValueError("a TGA picture with a damaged colour table")
        palette = [b"\0\0\0"] * cmap_first + [_tga_colour(table[i:i + entry]) for i in range(0, len(table), entry)]
    size = (bits + 7) // 8
    if size not in (1, 2, 3, 4):
        raise ValueError("a TGA picture with %d bits a pixel" % bits)
    n = w * h
    if packed:
        raw = bytearray()
        end = len(data)
        while len(raw) < n * size:
            if pos >= end:
                raise ValueError("a TGA picture cut short")
            c = data[pos]
            pos += 1
            count = (c & 0x7f) + 1
            if c & 0x80:
                raw += data[pos:pos + size] * count
                pos += size
            else:
                raw += data[pos:pos + count * size]
                pos += count * size
        raw = bytes(raw[:n * size])
        if len(raw) < n * size:
            raise ValueError("a TGA picture cut short")
    else:
        raw = data[pos:pos + n * size]
        if len(raw) < n * size:
            raise ValueError("a TGA picture cut short")
    rgb = bytearray(n * 3)
    if base == 2 and size in (3, 4):
        rgb[0::3] = raw[2::size]
        rgb[1::3] = raw[1::size]
        rgb[2::3] = raw[0::size]
    elif base == 2 and size == 2:
        for i in range(n):
            v = raw[2 * i] | raw[2 * i + 1] << 8
            rgb[3 * i:3 * i + 3] = bytes(((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31))
    elif base == 3:
        grey = raw[0::size]                     # a second byte is alpha
        rgb[0::3] = grey
        rgb[1::3] = grey
        rgb[2::3] = grey
    else:
        out = bytearray()
        for i in range(n):
            index = raw[i] if size == 1 else raw[2 * i] | raw[2 * i + 1] << 8
            out += palette[index] if index < len(palette) else b"\0\0\0"
        rgb = out
    stride = w * 3
    if desc & 0x10:                             # stored right to left
        rgb = bytearray(b"".join(_reverse_pixels(rgb[y * stride:(y + 1) * stride]) for y in range(h)))
    if not desc & 0x20:                         # stored from the bottom row up (the usual way)
        rgb = bytearray(b"".join(rgb[(h - 1 - y) * stride:(h - y) * stride] for y in range(h)))
    return w, h, bytes(rgb)


def _tga_colour(entry):
    if len(entry) == 2:
        v = entry[0] | entry[1] << 8
        return bytes(((v >> 10 & 31) * 255 // 31, (v >> 5 & 31) * 255 // 31, (v & 31) * 255 // 31))
    return bytes((entry[2], entry[1], entry[0]))


def _reverse_pixels(row):
    return b"".join(bytes(row[i:i + 3]) for i in range(len(row) - 3, -1, -3))


def fit(w, h, box_w, box_h):
    """The size of a w x h picture shrunk (never grown more than twice) to fit
    box_w x box_h, keeping its shape."""
    f = min(box_w / float(w), box_h / float(h), 2.0)
    return max(1, int(round(w * f))), max(1, int(round(h * f)))


def scale_rgb(w, h, rgb, tw, th):
    """rgb (w x h) as tw x th, each new pixel the average of the old pixels
    under it (a box filter: thin lines stay visible when shrunk)."""
    if (w, h) == (tw, th):
        return bytes(rgb)
    xs = []
    for x in range(tw):
        x0 = x * w // tw
        xs.append((x0 * 3, max(x0 + 1, (x + 1) * w // tw) * 3))
    stride = w * 3
    rows = []
    for y in range(h):
        row = rgb[y * stride:(y + 1) * stride]
        out = []
        for a, b in xs:
            seg = row[a:b]
            n = (b - a) // 3
            out += (sum(seg[0::3]) / n, sum(seg[1::3]) / n, sum(seg[2::3]) / n)
        rows.append(out)
    result = bytearray()
    for y in range(th):
        y0 = y * h // th
        y1 = max(y0 + 1, (y + 1) * h // th)
        acc = rows[y0]
        for r in rows[y0 + 1:y1]:
            acc = [p + q for p, q in zip(acc, r)]
        n = y1 - y0
        result += bytes(min(255, int(v / n + 0.5)) for v in acc)
    return bytes(result)


def pad_rgb(w, h, rgb, box_w, box_h, bg):
    """rgb (w x h) in the middle of a box_w x box_h picture of colour bg."""
    if (w, h) == (box_w, box_h):
        return bytes(rgb)
    left, top = (box_w - w) // 2, (box_h - h) // 2
    fill = bytes(bg) * box_w
    out = bytearray()
    for y in range(box_h):
        sy = y - top
        if 0 <= sy < h:
            out += bytes(bg) * left + rgb[sy * w * 3:(sy + 1) * w * 3] + bytes(bg) * (box_w - w - left)
        else:
            out += fill
    return bytes(out)


def placeholder_rgb(w, h, fill=PLACEHOLDER, edge=PLACEHOLDER_EDGE):
    """A plain picture with a border, where a map has no picture yet."""
    row = bytes(fill) * w
    edge_row = bytes(edge) * w
    out = bytearray()
    for y in range(h):
        if y in (0, h - 1):
            out += edge_row
        else:
            out += bytes(edge) + row[3:-3] + bytes(edge) if w > 1 else row
    return bytes(out)


def picture_rgb(path, box_w, box_h, bg=LIST_BG):
    """A map's picture fitted into box_w x box_h (padded with bg): (rgb, note),
    rgb None when there is no picture to show, note saying why."""
    if path is None:
        return None, "no picture yet"
    if Path(path).suffix.lower() != ".tga":
        return None, "a %s picture (the game shows it; this window shows only TGA pictures)" % (
            Path(path).suffix.lstrip(".").upper() or "picture")
    try:
        w, h, rgb = read_tga(Path(path).read_bytes())
    except (OSError, ValueError) as e:
        return None, "its picture cannot be read (%s)" % e
    tw, th = fit(w, h, box_w, box_h)
    return pad_rgb(tw, th, scale_rgb(w, h, rgb, tw, th), box_w, box_h, bg), None


def ppm_bytes(w, h, rgb):
    return b"P6\n%d %d\n255\n" % (w, h) + bytes(rgb)


def png_bytes(w, h, pixels, alpha=False):
    """A PNG of pixels (rows from the top; 3 bytes a pixel, or 4 with alpha)."""
    size = 4 if alpha else 3
    raw = b"".join(b"\0" + bytes(pixels[y * w * size:(y + 1) * w * size]) for y in range(h))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body) & 0xffffffff)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6 if alpha else 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


def dot_rgba(size, colour):
    """A round dot of colour on a clear background, size x size, its edge
    smoothed: the mark of a problem or a note in the list."""
    out = bytearray()
    r = size / 2.0 - 0.5
    c = (size - 1) / 2.0
    for y in range(size):
        for x in range(size):
            d = ((x - c) ** 2 + (y - c) ** 2) ** 0.5
            a = max(0.0, min(1.0, r - d + 0.5))
            out += bytes(colour) + bytes((int(a * 255),))
    return bytes(out)


def photo(w, h, rgb):
    """A Tk picture of rgb: a PPM in memory, or a PNG where Tk cannot read
    a PPM from memory (Tk older than 8.6)."""
    try:
        return tk.PhotoImage(data=ppm_bytes(w, h, rgb), format="PPM")
    except tk.TclError:
        return tk.PhotoImage(data=base64.b64encode(png_bytes(w, h, rgb)))


# ---------------------------------------------------------------------------
# What the window shows of a map, from the files (no Tk here)
# ---------------------------------------------------------------------------

class MapEntry:
    """One map in the list."""

    def __init__(self, path, example):
        self.path = Path(path)
        self.name = self.path.stem
        self.example = example
        self.title = self.name
        self.modes = ["sd"]
        self.picture = None
        self.added = None               # add-to-game's record, when the map is in the game
        self.problems = None            # NAME.problems.json
        self.review = None              # NAME.review.json (the balance review's)
        self.saved = 0.0                # when the .map was last saved

    @property
    def key(self):
        return ("example:" if self.example else "mine:") + self.name.lower()

    def short_modes(self):
        return " ".join(MODE_SHORT.get(m, m) for m in self.modes)

    def long_modes(self):
        return ", ".join(MODE_NAMES.get(m, m) for m in self.modes)

    def problem_counts(self, which="problems"):
        data = self.problems if which == "problems" else self.review
        items = (data or {}).get("problems") or []
        problems = sum(1 for p in items if p.get("severity") == "problem")
        return problems, len(items) - problems

    def changed_since(self, data):
        """Whether the map was saved after the command that wrote data ran."""
        try:
            finished = time.mktime(time.strptime(data.get("finished", ""), "%Y-%m-%d %H:%M:%S"))
        except (ValueError, OverflowError, TypeError):
            return False
        return self.saved > finished + 1


def map_entry(path, example):
    """A MapEntry for the .map at path, from its menu entry (.arena), its
    picture, add-to-game's record and its problems files."""
    e = MapEntry(path, example)
    try:
        _, block = pm.arena_block(path)
    except Exception:
        block = None
    e.title = (block or {}).get("longname") or pm.long_name(e.name)
    try:
        e.modes = pm.map_modes(path) or ["sd"]
    except Exception:
        e.modes = ["sd"]
    try:
        e.picture = pm.own_file(path, "levelshots", pm.LEVELSHOT_EXTS)
    except OSError:
        e.picture = None
    record = pm.ADDED / (e.name + ".json")
    if record.is_file():
        try:
            e.added = json.loads(record.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            e.added = {}
    e.problems = messages.load_problems(messages.problems_path(path, pm.ASSETS, pm.SOURCE_MAPS))
    e.review = messages.load_problems(messages.problems_path(path, pm.ASSETS, pm.SOURCE_MAPS, "review"), "review")
    try:
        e.saved = path.stat().st_mtime
    except OSError:
        e.saved = 0.0
    return e


def scan_maps():
    """(your maps, the examples): MapEntry lists sorted by name. Your maps
    are mapping/maps (and Radiant's own maps folder where it could not be
    made a link to it); the examples mapping/src. Radiant's autosaves are
    left out."""
    mine, examples, seen = [], [], set()
    for folder in pm.map_folders():
        example = pm.same_folder(folder, pm.SOURCE_MAPS)
        try:
            files = sorted((p for p in folder.glob("*.map") if p.is_file()), key=lambda p: p.name.lower())
        except OSError:
            continue
        for p in files:
            key = (example, p.stem.lower())
            if pm.is_autosave(p) or key in seen:
                continue
            seen.add(key)
            (examples if example else mine).append(map_entry(p.resolve(), example))
    return mine, examples


def folders_signature():
    """Something that changes whenever a map, its menu entry, its picture,
    its problems or add-to-game's records change (cheap: file names, sizes
    and times in a few folders)."""
    folders = [pm.MY_MAPS, pm.SOURCE_MAPS, pm.SCRIPTS, pm.LEVELSHOTS, pm.ADDED]
    folders += [f for f in pm.map_folders() if f not in folders]
    sig = []
    for d in folders:
        try:
            with os.scandir(str(d)) as it:
                for de in it:
                    try:
                        st = de.stat()
                    except OSError:
                        continue
                    sig.append((str(d), de.name, st.st_size, st.st_mtime_ns))
        except OSError:
            sig.append((str(d), None))
    return tuple(sorted(sig, key=repr))


def plain_time(text):
    """'2026-12-14 15:40:02' as '14 Dec 15:40' (today: 'today 15:40')."""
    try:
        t = time.strptime(text, "%Y-%m-%d %H:%M:%S")
    except (ValueError, TypeError):
        return text or ""
    if time.strftime("%Y-%m-%d") == time.strftime("%Y-%m-%d", t):
        return time.strftime("today %H:%M", t)
    return "%d %s" % (t.tm_mday, time.strftime("%b %H:%M", t))


def results_line(entry, which="problems"):
    """One line about the map's last problems (or balance review) file."""
    data = entry.problems if which == "problems" else entry.review
    if not data:
        if which == "review":
            return "No balance review yet. More, Balance review makes one (it is optional)."
        return "Not checked yet: Build and Play or Check looks for problems."
    by = COMMAND_LABELS.get(data.get("command"), "the tool")
    when = plain_time(data.get("finished"))
    problems, notes = entry.problem_counts(which)
    if data.get("result") == "could not":
        found = "the tool could not finish"
    elif problems or notes:
        parts = []
        if problems:
            parts.append("%d problem%s" % (problems, "" if problems == 1 else "s"))
        if notes:
            parts.append("%d note%s" % (notes, "" if notes == 1 else "s"))
        found = " and ".join(parts)
    else:
        found = "nothing to look at" if which == "review" else "no problems"
    line = "%s (%s, %s): %s." % ("Balance review" if which == "review" else "Last result", by, when, found)
    if entry.changed_since(data):
        line += " The map has been saved since: check it again to see what is still there."
    return line


def radiant_steps(problem):
    """How to find a problem in Radiant, in a sentence or two ('' when it is
    not about a place in the map)."""
    where = problem.get("where") or {}
    entity, brush = where.get("entity"), where.get("brush")
    if problem.get("leak"):
        return ("In Radiant the leak's line is drawn in the views as soon as Build and Play or Check runs from "
                "Radiant's Build menu (if it is not, use File, Pointfile). The picture shows it from above.")
    if where.get("radiant_numbers") and entity is not None and (entity > 0 or brush is not None):
        return ("To select it in Radiant: Misc, Find brush..., then Entity number %d and Brush number %d, and "
                "Find. Or run Check from Radiant's Build menu and click this problem in the list it shows."
                % (entity, brush if brush is not None else 0))
    point = where.get("point")
    if point:
        return ("To find it in Radiant: run Check from Radiant's Build menu and click this problem in the list it "
                "shows: Radiant marks the place (%s) in its top view." % messages.plain_point(point))
    return ""


def leak_picture(problem):
    """The overhead picture of a leak, when the problem has one that exists."""
    leak = problem.get("leak") or {}
    p = leak.get("picture")
    if p and Path(p).is_file():
        return Path(p)
    return None


def tool_python():
    """The Python that runs the map tool's commands: this one, but
    python.exe for pythonw.exe on Windows (a window program has no output
    for the window to read; python.exe runs with no console window)."""
    exe = Path(sys.executable or "python")
    if WINDOWS and exe.name.lower().startswith("pythonw"):
        console = exe.with_name("python" + exe.name[len("pythonw"):])
        if console.is_file():
            return str(console)
    return str(exe)


def open_path(path):
    """Opens a file or folder the way the desktop does; raises OSError."""
    path = str(path)
    if WINDOWS:
        os.startfile(path)                  # noqa: the desktop's own way
    elif MACOS:
        subprocess.Popen(["open", path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    else:
        subprocess.Popen(["xdg-open", path], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         start_new_session=True)


# ---------------------------------------------------------------------------
# Running the map tool's commands
# ---------------------------------------------------------------------------

class Job:
    """One command of the map tool, run in the background. Its lines and its
    end come to the window through a queue (Tk is only touched by the
    window's own thread)."""

    def __init__(self, args, title, about=None, json_out=False, quiet=False, done=None):
        self.args = list(args)
        self.title = title
        self.about = about                  # the MapEntry it is about, if any
        self.json_out = json_out            # stdout is JSON (setup --json): kept, not shown
        self.quiet = quiet                  # a quick look in the background: no progress shown
        self.done = done
        self.out = []
        self.lines = []
        self.code = None
        self.started = time.time()
        self.proc = None

    def start(self, q):
        cmd = [tool_python(), "-u", str(PEACEMAP)] + self.args
        env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1")
        kw = {"cwd": str(pm.REPO), "stdin": subprocess.DEVNULL, "stdout": subprocess.PIPE,
              "stderr": subprocess.PIPE if self.json_out else subprocess.STDOUT, "env": env}
        if WINDOWS:
            kw["creationflags"] = CREATE_NO_WINDOW
        self.proc = subprocess.Popen(cmd, **kw)
        readers = [threading.Thread(target=self._read, args=(self.proc.stdout, not self.json_out, q), daemon=True)]
        if self.json_out:
            readers.append(threading.Thread(target=self._read, args=(self.proc.stderr, True, q), daemon=True))
        for t in readers:
            t.start()

        def wait():
            for t in readers:
                t.join()
            q.put(("done", self, self.proc.wait()))
        threading.Thread(target=wait, daemon=True).start()

    def _read(self, stream, shown, q):
        try:
            for raw in iter(stream.readline, b""):
                line = raw.decode("utf-8", "replace").rstrip("\r\n")
                if "\r" in line:
                    line = line.rsplit("\r", 1)[-1]
                if shown:
                    q.put(("line", self, line))
                else:
                    self.out.append(line)
        except (OSError, ValueError):
            pass


# ---------------------------------------------------------------------------
# The window
# ---------------------------------------------------------------------------

class App:
    def __init__(self, root, opts):
        self.root = root
        self.opts = opts
        self.queue = queue.Queue()
        self.busy = None                    # the Job the buttons wait for
        self.jobs = set()
        self.setup = None                   # setup --json's answer
        self.setup_failed = None
        self.got_once = False               # whether the window has tried to get what is missing
        self.entries = {}                   # tree item -> MapEntry
        self.selected = None
        self.problem_items = {}             # problems list item -> problem
        self.view = "problems"              # or "review": which file the problems list shows
        self.mode_of = {}                   # map key -> the mode chosen to play it in
        self.images = {}                    # Tk pictures by key (kept alive)
        self.pending = 0                    # pictures being made
        self.picture_queue = queue.Queue()
        self.signature = None
        self.scanning = False
        self.scanned = False
        self.faults = []
        self.exit_code = 0
        self.closing = False
        self.dialog = None
        self.scale = max(1.0, root.winfo_fpixels("1i") / 96.0)
        self._style()
        self._build()
        messages.install_tk_handler(root, pm.ERROR_LOG, self.show_fault)
        root.protocol("WM_DELETE_WINDOW", self.close)
        threading.Thread(target=self._picture_worker, daemon=True).start()
        root.after(40, self._poll)
        self.check_setup(get=False)
        self.rescan()
        root.after(2000, self._watch)
        if opts.smoke_test is not None:
            root.after(100, self._smoke_step)

    # --- looks -----------------------------------------------------------------

    def px(self, n):
        return int(round(n * self.scale))

    def _style(self):
        style = ttk.Style(self.root)
        themes = style.theme_names()
        for theme in (("vista", "winnative") if WINDOWS else ("aqua",) if MACOS else ("clam",)):
            if theme in themes:
                style.theme_use(theme)
                break
        base = tkfont.nametofont("TkDefaultFont")
        size = base.cget("size") or 9
        self.font_bold = base.copy()
        self.font_bold.configure(weight="bold")
        self.font_title = base.copy()
        self.font_title.configure(weight="bold", size=int(round(size * 1.4)))
        self.font_head = base.copy()
        self.font_head.configure(weight="bold", size=int(round(size * 1.1)))
        self.font_italic = base.copy()
        self.font_italic.configure(slant="italic")
        self.line = base.metrics("linespace")
        self.thumb = (self.px(THUMB[0]), self.px(THUMB[1]))
        self.preview = (self.px(PREVIEW[0]), self.px(PREVIEW[1]))
        style.configure("Maps.Treeview", rowheight=max(self.thumb[1] + self.px(8), self.line + self.px(6)))
        style.configure("Problems.Treeview", rowheight=self.line + self.px(8))
        style.configure("Title.TLabel", font=self.font_title)
        style.configure("Head.TLabel", font=self.font_head)
        style.configure("Bold.TLabel", font=self.font_bold)
        style.configure("Ready.TLabel", foreground="#1b7f2a", font=self.font_bold)
        style.configure("NotReady.TLabel", foreground="#b3261e", font=self.font_bold)
        style.configure("Waiting.TLabel", foreground="#7a7a7a", font=self.font_bold)
        style.configure("Fix.TLabel", foreground="#8a1c12")
        style.configure("Dim.TLabel", foreground="#5f6368")
        style.configure("Bad.TLabel", foreground="#b3261e")
        style.configure("Good.TLabel", foreground="#1b7f2a")
        style.configure("Play.TButton", font=self.font_bold)
        self.root.option_add("*tearOff", False)

    def _build(self):
        root = self.root
        root.title("Peace Mapping")
        sw, sh = root.winfo_screenwidth(), root.winfo_screenheight()
        w = min(self.px(1080), int(sw * 0.92))
        h = min(self.px(760), int(sh * 0.88))
        root.geometry("%dx%d+%d+%d" % (w, h, max(0, (sw - w) // 2), max(0, (sh - h) // 3)))
        root.minsize(min(self.px(820), w), min(self.px(560), h))
        try:
            icon = photo(32, 32, self._icon_rgb(32))
            root.iconphoto(True, icon)
            self.images["icon"] = icon
        except tk.TclError:
            pass
        self.images["dot-problem"] = tk.PhotoImage(data=base64.b64encode(
            png_bytes(self.px(12), self.px(12), dot_rgba(self.px(12), PROBLEM_RED), alpha=True)))
        self.images["dot-note"] = tk.PhotoImage(data=base64.b64encode(
            png_bytes(self.px(12), self.px(12), dot_rgba(self.px(12), NOTE_AMBER), alpha=True)))
        tw, th = self.thumb
        self.images["thumb-none"] = photo(tw, th, placeholder_rgb(tw, th))
        pw, ph = self.preview
        self.images["preview-none"] = photo(pw, ph, placeholder_rgb(pw, ph))
        self._menus()
        root.columnconfigure(0, weight=1)
        root.rowconfigure(1, weight=1)
        pad = self.px(8)

        # what the tool needs
        self.setup_frame = ttk.LabelFrame(root, text="What the tool needs", padding=(pad, self.px(4)))
        self.setup_frame.grid(row=0, column=0, sticky="ew", padx=pad, pady=(pad, self.px(4)))
        self.setup_frame.columnconfigure(2, weight=1)
        self.setup_rows = []
        self.setup_open = False             # all ready: one line, unless the mapper opens the details
        self.setup_buttons = ttk.Frame(self.setup_frame)
        self.setup_buttons.grid(row=0, column=4, rowspan=2, sticky="ne", padx=(pad, 0))
        self.setup_more = ttk.Button(self.setup_buttons, text="Details", command=self._setup_toggle)
        self.setup_again = ttk.Button(self.setup_buttons, text="Look again", command=lambda: self.check_setup(False))
        self.setup_again.grid(row=0, column=1, sticky="e")
        ttk.Label(self.setup_frame, text="Looking ...", style="Dim.TLabel").grid(row=0, column=0, columnspan=3,
                                                                                sticky="w")
        self.setup_frame.bind("<Configure>", self._setup_wrap)

        # the maps and the selected map, side by side
        panes = ttk.PanedWindow(root, orient="horizontal")
        panes.grid(row=1, column=0, sticky="nsew", padx=pad, pady=self.px(4))
        self.panes = panes
        left = ttk.Frame(panes)
        right = ttk.Frame(panes)
        panes.add(left, weight=2)
        panes.add(right, weight=5)
        self._build_maps(left)
        self._build_details(right)
        self._sash_placed = False
        panes.bind("<Configure>", self._place_sash)

        # progress and what the tool says
        bottom = ttk.Frame(root)
        bottom.grid(row=2, column=0, sticky="ew", padx=pad, pady=(self.px(4), pad))
        bottom.columnconfigure(0, weight=1)
        self.status = ttk.Label(bottom, text="Ready.", anchor="w")
        self.status.grid(row=0, column=0, sticky="ew")
        self.elapsed = ttk.Label(bottom, text="", style="Dim.TLabel")
        self.elapsed.grid(row=0, column=1, padx=(pad, pad))
        self.progress = ttk.Progressbar(bottom, mode="indeterminate", length=self.px(160))
        self.progress.grid(row=0, column=2, sticky="e")
        self.progress.grid_remove()
        logf = ttk.Frame(bottom)
        logf.grid(row=1, column=0, columnspan=3, sticky="ew", pady=(self.px(4), 0))
        logf.columnconfigure(0, weight=1)
        self.log = tk.Text(logf, height=4, wrap="word", relief="solid", borderwidth=1, padx=self.px(6),
                           pady=self.px(4), font="TkDefaultFont", takefocus=False)
        self.log.grid(row=0, column=0, sticky="ew")
        scroll = ttk.Scrollbar(logf, orient="vertical", command=self.log.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        self.log.configure(yscrollcommand=scroll.set, state="disabled")
        self.log.tag_configure("head", font=self.font_bold)
        self.log.tag_configure("good", foreground="#1b7f2a", font=self.font_bold)
        self.log.tag_configure("bad", foreground="#b3261e", font=self.font_bold)
        self.log.tag_configure("dim", foreground="#5f6368")
        self.say("The map tool's window. Pick a map on the left, or press New map.", "dim")
        root.bind("<F5>", lambda e: self.play())
        root.bind("<Control-n>", lambda e: self.new_map())
        root.bind("<Control-e>", lambda e: self.edit())
        root.bind("<Control-o>", lambda e: self.open_file())

    def _icon_rgb(self, n):
        """The window's icon: a map's plan, two bomb sites on a floor."""
        out = bytearray()
        for y in range(n):
            for x in range(n):
                edge = x in (0, n - 1) or y in (0, n - 1)
                if edge or x in (1, n - 2) or y in (1, n - 2):
                    out += bytes((40, 44, 52))
                elif (x - 9) ** 2 + (y - 10) ** 2 <= 12:
                    out += bytes((206, 48, 40))
                elif (x - 22) ** 2 + (y - 21) ** 2 <= 12:
                    out += bytes((40, 92, 206))
                else:
                    out += bytes((232, 230, 216))
        return bytes(out)

    def _menus(self):
        bar = tk.Menu(self.root)
        self.map_menu = tk.Menu(bar)
        m = self.map_menu
        self.menu_items = {}            # what -> (menu, index), for greying out and renaming

        def item(menu, what, **kw):
            menu.add_command(**kw)
            self.menu_items[what] = (menu, menu.index("end"))
        item(m, "new", label="New map...", accelerator="Ctrl+N", command=self.new_map)
        item(m, "open", label="Open a map file...", accelerator="Ctrl+O", command=self.open_file)
        m.add_separator()
        item(m, "edit", label="Edit in Radiant", accelerator="Ctrl+E", command=self.edit)
        item(m, "play", label="Build and Play", accelerator="F5", command=self.play)
        item(m, "check", label="Check", command=self.check)
        item(m, "game", label="Add to game", command=self.toggle_game)
        m.add_separator()
        m.add_command(label="Close", command=self.close)
        bar.add_cascade(label="Map", menu=m)
        self.more_menu = tk.Menu(bar)
        m = self.more_menu
        item(m, "final", label="Final build (full lighting)", command=self.final_build)
        item(m, "balance", label="Balance review (optional)", command=self.balance)
        m.add_separator()
        m.add_command(label="Open the folder of my maps", command=lambda: self.open_folder(pm.MY_MAPS))
        m.add_command(label="Open the game's folder", command=self.open_game_folder)
        m.add_command(label="Open the tool's error log", command=self.open_error_log)
        m.add_separator()
        item(m, "get", label="Get what the tool needs again", command=lambda: self.check_setup(True))
        m.add_command(label="Read the guide", command=self.open_guide)
        bar.add_cascade(label="More", menu=m)
        self.root.configure(menu=bar)

    def _menu(self, what, **kw):
        menu, index = self.menu_items[what]
        menu.entryconfigure(index, **kw)

    def _build_maps(self, frame):
        frame.columnconfigure(0, weight=1)
        frame.rowconfigure(1, weight=1)
        head = ttk.Frame(frame)
        head.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, self.px(4)))
        head.columnconfigure(0, weight=1)
        ttk.Label(head, text="Maps", style="Head.TLabel").grid(row=0, column=0, sticky="w")
        self.new_button = ttk.Button(head, text="New map...", command=self.new_map)
        self.new_button.grid(row=0, column=1, sticky="e")
        self.tree = ttk.Treeview(frame, style="Maps.Treeview", show="tree", columns=("modes",),
                                 selectmode="browse")
        modes_width = tkfont.nametofont("TkDefaultFont").measure("S&D TDM FFA") + self.px(16)
        self.tree.column("#0", width=self.px(230), minwidth=self.px(150), stretch=True)
        self.tree.column("modes", width=modes_width, minwidth=modes_width, stretch=False, anchor="w")
        self.tree.grid(row=1, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(frame, orient="vertical", command=self.tree.yview)
        scroll.grid(row=1, column=1, sticky="ns")
        self.tree.configure(yscrollcommand=scroll.set)
        self.tree.tag_configure("group", font=self.font_head)
        self.tree.tag_configure("hint", foreground="#5f6368", font=self.font_italic)
        self.tree.insert("", "end", iid="mine", text=" My maps", open=True, tags=("group",))
        self.tree.insert("", "end", iid="examples", text=" Examples", open=True, tags=("group",))
        self.tree.bind("<<TreeviewSelect>>", lambda e: self._tree_selected())
        self.tree.bind("<Double-1>", lambda e: self._tree_open(e))
        self.tree.bind("<Return>", lambda e: self.edit())
        ttk.Label(frame, text="Double-click a map to open it in Radiant.", style="Dim.TLabel").grid(
            row=2, column=0, columnspan=2, sticky="w", pady=(self.px(4), 0))

    def _build_details(self, frame):
        pad = self.px(8)
        frame.columnconfigure(0, weight=1)
        frame.rowconfigure(1, weight=1)
        top = ttk.Frame(frame, padding=(pad, 0, 0, 0))
        top.grid(row=0, column=0, sticky="ew")
        top.columnconfigure(1, weight=1)
        self.picture = ttk.Label(top, image=self.images["preview-none"], relief="solid", borderwidth=1)
        self.picture.grid(row=0, column=0, rowspan=2, sticky="nw")
        info = ttk.Frame(top, padding=(pad * 2, 0, 0, 0))
        info.grid(row=0, column=1, sticky="new")
        info.columnconfigure(0, weight=1)
        self.title = ttk.Label(info, text="No map chosen", style="Title.TLabel")
        self.title.grid(row=0, column=0, sticky="w")
        self.file = ttk.Label(info, text="Pick a map on the left, or press New map.", style="Dim.TLabel",
                              justify="left")
        self.file.grid(row=1, column=0, sticky="w", pady=(self.px(2), 0))
        self.modes = ttk.Label(info, text="")
        self.modes.grid(row=2, column=0, sticky="w", pady=(self.px(8), 0))
        self.ingame = ttk.Label(info, text="")
        self.ingame.grid(row=3, column=0, sticky="w", pady=(self.px(2), 0))
        actions = ttk.Frame(top, padding=(pad * 2, pad, 0, 0))
        actions.grid(row=1, column=1, sticky="sw")
        first = ttk.Frame(actions)
        first.grid(row=0, column=0, sticky="w")
        self.play_button = ttk.Button(first, text="Build and Play", style="Play.TButton", command=self.play)
        self.play_button.grid(row=0, column=0, sticky="w")
        ttk.Label(first, text="in").grid(row=0, column=1, padx=self.px(6))
        self.mode = ttk.Combobox(first, state="readonly", width=26)
        self.mode.grid(row=0, column=2, sticky="w")
        self.mode.bind("<<ComboboxSelected>>", lambda e: self._mode_chosen())
        second = ttk.Frame(actions)
        second.grid(row=1, column=0, sticky="w", pady=(self.px(6), 0))
        self.edit_button = ttk.Button(second, text="Edit in Radiant", command=self.edit)
        self.edit_button.grid(row=0, column=0, sticky="w")
        self.check_button = ttk.Button(second, text="Check", command=self.check)
        self.check_button.grid(row=0, column=1, sticky="w", padx=(self.px(6), 0))
        self.game_button = ttk.Button(second, text="Add to game", command=self.toggle_game)
        self.game_button.grid(row=0, column=2, sticky="w", padx=(self.px(6), 0))
        top.bind("<Configure>", lambda e: self.file.configure(
            wraplength=max(self.px(160), e.width - self.preview[0] - self.px(40))))

        box = ttk.LabelFrame(frame, text="Problems", padding=(pad, self.px(4)))
        box.grid(row=1, column=0, sticky="nsew", padx=(pad, 0), pady=(pad, 0))
        self.problems_box = box
        box.columnconfigure(0, weight=1)
        box.rowconfigure(1, weight=2)
        box.rowconfigure(2, weight=3)
        head = ttk.Frame(box)
        head.grid(row=0, column=0, columnspan=2, sticky="ew")
        head.columnconfigure(0, weight=1)
        self.results = ttk.Label(head, text="", wraplength=self.px(420), justify="left")
        self.results.grid(row=0, column=0, sticky="w")
        self.view_var = tk.StringVar(value="problems")
        self.view_problems = ttk.Radiobutton(head, text="Problems", value="problems", variable=self.view_var,
                                             command=self._view_chosen)
        self.view_review = ttk.Radiobutton(head, text="Balance review", value="review", variable=self.view_var,
                                           command=self._view_chosen)
        self.view_problems.grid(row=0, column=1, sticky="ne", padx=(pad, 0))
        self.view_review.grid(row=0, column=2, sticky="ne", padx=(self.px(4), 0))
        head.bind("<Configure>", lambda e: self.results.configure(wraplength=max(
            self.px(200), e.width - self.view_problems.winfo_reqwidth() - self.view_review.winfo_reqwidth() -
            self.px(24))))
        self.plist = ttk.Treeview(box, style="Problems.Treeview", columns=("title", "where"), show="tree headings",
                                  selectmode="browse", height=3)
        self.plist.heading("#0", text="")
        self.plist.heading("title", text="What", anchor="w")
        self.plist.heading("where", text="Where", anchor="w")
        self.plist.column("#0", width=self.px(30), minwidth=self.px(30), stretch=False, anchor="center")
        self.plist.column("title", width=self.px(260), minwidth=self.px(120), stretch=True)
        self.plist.column("where", width=self.px(260), minwidth=self.px(120), stretch=True)
        self.plist.grid(row=1, column=0, sticky="nsew", pady=(self.px(4), 0))
        scroll = ttk.Scrollbar(box, orient="vertical", command=self.plist.yview)
        scroll.grid(row=1, column=1, sticky="ns", pady=(self.px(4), 0))
        self.plist.configure(yscrollcommand=scroll.set)
        self.plist.bind("<<TreeviewSelect>>", lambda e: self._problem_selected())
        self.plist.tag_configure("hint", foreground="#5f6368", font=self.font_italic)
        self.detail = tk.Text(box, height=5, wrap="word", relief="solid", borderwidth=1, padx=self.px(8),
                              pady=self.px(6), font="TkDefaultFont", takefocus=False, cursor="arrow")
        self.detail.grid(row=2, column=0, sticky="nsew", pady=(self.px(6), 0))
        scroll = ttk.Scrollbar(box, orient="vertical", command=self.detail.yview)
        scroll.grid(row=2, column=1, sticky="ns", pady=(self.px(6), 0))
        self.detail.configure(yscrollcommand=scroll.set)
        self.detail.tag_configure("title", font=self.font_bold)
        self.detail.tag_configure("problem", foreground="#b3261e", font=self.font_bold)
        self.detail.tag_configure("note", foreground="#9a6a00", font=self.font_bold)
        self.detail.tag_configure("label", font=self.font_bold)
        self.detail.tag_configure("radiant", foreground="#1f4e8c")
        self.detail.tag_configure("dim", foreground="#5f6368")
        self.detail.configure(state="disabled")
        self.leak_button = ttk.Button(box, text="Show the leak from above", command=self.show_leak)
        self.leak_button.grid(row=3, column=0, sticky="w", pady=(self.px(4), 0))
        self.leak_button.grid_remove()
        self._set_detail([("Choose a problem in the list to read it in full.", "dim")])
        self._actions_state()

    def _place_sash(self, event):
        """The first time the window is drawn: the list of maps gets a third
        of the width (the mapper can drag the line between them)."""
        if self._sash_placed or event.width < 100:
            return
        self._sash_placed = True
        try:
            self.panes.sashpos(0, max(self.px(320), int(event.width * 0.36)))
        except tk.TclError:
            pass

    def _setup_wrap(self, event):
        wrap = max(self.px(200), event.width - self.px(380))
        for row in self.setup_rows:
            for label in row:
                if isinstance(label, ttk.Label) and str(label.cget("wraplength")) not in ("", "0"):
                    label.configure(wraplength=wrap)

    # --- writing in the log and the status line ----------------------------------

    def say(self, text, tag=None):
        self.log.configure(state="normal")
        if self.log.index("end-1c") != "1.0":
            self.log.insert("end", "\n")
        self.log.insert("end", text, tag or ())
        lines = int(self.log.index("end-1c").split(".")[0])
        if lines > 2000:
            self.log.delete("1.0", "%d.0" % (lines - 1500))
        self.log.see("end")
        self.log.configure(state="disabled")

    def set_status(self, text, style=None):
        self.status.configure(text=text, style=style or "TLabel")

    def show_fault(self, line):
        """A fault of the window's own (install_tk_handler): one plain line."""
        self.faults.append(line)
        self.say(line, "bad")
        self.set_status(line, "Bad.TLabel")

    # --- the queue from the background ------------------------------------------

    def _poll(self):
        try:
            for _ in range(400):
                kind, *rest = self.queue.get_nowait()
                if kind == "line":
                    job, line = rest
                    job.lines.append(line)
                    if not job.quiet:
                        self.say(line)
                        if line.strip():
                            self._progress_line(job, line)
                elif kind == "done":
                    self._finished(*rest)
                elif kind == "scanned":
                    self._scanned(*rest)
                elif kind == "picture":
                    self._picture_made(*rest)
                elif kind == "fault":
                    self.show_fault(rest[0])
        except queue.Empty:
            pass
        if self.busy is not None:
            self.elapsed.configure(text="%d s" % (time.time() - self.busy.started))
        if not self.closing:
            self.root.after(40, self._poll)

    def _progress_line(self, job, line):
        if re.match(r"^In .* after play started", line):
            self.set_status("You are in the map. Close the game to come back here.", "Good.TLabel")
        elif self.busy is job:
            self.set_status("%s: %s" % (job.title, line.strip()[:160]))

    # --- running commands ----------------------------------------------------------

    def run(self, args, title, about=None, done=None, json_out=False, quiet=False):
        """Runs a command of the map tool in the background; done(job) when
        it ends. Only one command the buttons start runs at a time."""
        if not quiet and self.busy is not None:
            self.set_status("Wait for %s to finish first." % self.busy.title, "Bad.TLabel")
            return None
        job = Job(args, title, about=about, json_out=json_out, quiet=quiet, done=done)
        try:
            job.start(self.queue)
        except OSError as e:
            line = "Could not start the map tool (%s): %s." % (tool_python(), e.strerror or e)
            self.show_fault(line)
            return None
        self.jobs.add(job)
        if not quiet:
            self.busy = job
            self.say(title, "head")
            self.set_status(title + " ...")
            self.progress.grid()
            self.progress.start(12)
            self._actions_state()
        return job

    def _finished(self, job, code):
        job.code = code
        self.jobs.discard(job)
        if self.busy is job:
            self.busy = None
            self.progress.stop()
            self.progress.grid_remove()
            self.elapsed.configure(text="")
            last = next((l.strip() for l in reversed(job.lines) if l.strip()), "")
            if code == 0:
                self.set_status(last or "%s: done." % job.title, "Good.TLabel")
            elif code == 1:
                self.set_status(last or "%s: problems found." % job.title, "Bad.TLabel")
            else:
                self.set_status(last or "%s: the tool could not do it." % job.title, "Bad.TLabel")
            took = time.time() - job.started
            self.say("%s %s (%.0f s)." % (job.title, "finished" if code == 0 else
                                         "found problems" if code == 1 else "could not finish", took),
                     "good" if code == 0 else "bad")
        try:
            if job.done:
                job.done(job)
        finally:
            self._actions_state()

    # --- what the tool needs -------------------------------------------------------

    def check_setup(self, get):
        """setup --json: a quick look (get False), or getting the editor and
        building the map checker when they are missing (get True)."""
        if get:
            self.got_once = True
            self.run(["setup", "--json"], "Getting what the tool needs (the editor is about 40 MB)",
                     json_out=True, done=self._setup_done)
        else:
            self.run(["setup", "--json", "--no-get"], "Looking at what the tool needs", json_out=True,
                     quiet=True, done=self._setup_done)

    def _setup_done(self, job):
        try:
            data = json.loads("\n".join(job.out))
            items = data["items"]
        except (ValueError, KeyError, TypeError):
            last = next((l for l in reversed(job.lines) if l.strip()), "")
            self.setup_failed = last or "the tool did not answer"
            self._show_setup_failed()
            return
        self.setup, self.setup_failed = data, None
        self._show_setup()
        auto = [i for i in items if not i["ready"] and i["id"] in ("editor", "checker")]
        if auto and not self.got_once and self.opts.smoke_test is None and self.busy is None:
            # the first time: get the editor and build the checker by itself
            self.check_setup(True)

    def _clear_setup(self):
        for row in self.setup_rows:
            for widget in row:
                widget.destroy()
        self.setup_rows = []
        for child in self.setup_frame.grid_slaves():
            if child is not self.setup_buttons:
                child.destroy()

    def _show_setup_failed(self):
        self._clear_setup()
        label = ttk.Label(self.setup_frame, text="The tool could not say what it needs: %s" % self.setup_failed,
                          style="Bad.TLabel", wraplength=self.px(700))
        label.grid(row=0, column=0, columnspan=3, sticky="w")
        self.setup_rows.append([label])
        self.setup_more.grid_remove()

    def _setup_toggle(self):
        self.setup_open = not self.setup_open
        if self.setup is not None:
            self._show_setup()

    def _show_setup(self):
        self._clear_setup()
        pad = self.px(8)
        items = self.setup["items"]
        all_ready = all(i["ready"] for i in items)
        if all_ready and not self.setup_open:
            # everything is ready: one line, the details a click away
            line = ttk.Frame(self.setup_frame)
            line.grid(row=0, column=0, columnspan=3, sticky="w")
            for n, item in enumerate(items):
                ttk.Label(line, text="\u25cf", style="Ready.TLabel").grid(row=0, column=2 * n, padx=(0, self.px(4)))
                ttk.Label(line, text=item["name"], style="Bold.TLabel").grid(row=0, column=2 * n + 1,
                                                                             padx=(0, self.px(14)))
            ttk.Label(line, text="Everything the tool needs is ready.").grid(row=0, column=2 * len(items))
            self.setup_rows.append([line])
            self.setup_more.configure(text="Details")
            self.setup_more.grid(row=0, column=0, sticky="e", padx=(0, self.px(6)))
            self._actions_state()
            return
        wrap = max(self.px(200), self.setup_frame.winfo_width() - self.px(380))
        r = 0
        for item in items:
            ready = item["ready"]
            dot = ttk.Label(self.setup_frame, text="\u25cf", style="Ready.TLabel" if ready else "NotReady.TLabel")
            name = ttk.Label(self.setup_frame, text=item["name"], style="Bold.TLabel")
            state = "Ready" if ready else "Not ready"
            detail = ttk.Label(self.setup_frame, text="%s: %s" % (state, item["detail"]), wraplength=wrap,
                               justify="left")
            dot.grid(row=r, column=0, sticky="nw", padx=(0, self.px(4)))
            name.grid(row=r, column=1, sticky="nw", padx=(0, pad))
            detail.grid(row=r, column=2, sticky="nw")
            row = [dot, name, detail]
            button = self._setup_button(item)
            if button is not None:
                button.grid(row=r, column=3, sticky="ne", padx=(pad, 0), pady=(0, self.px(2)))
                row.append(button)
            r += 1
            if not ready and item.get("fix"):
                fix = ttk.Label(self.setup_frame, text="To fix it: %s" % item["fix"], style="Fix.TLabel",
                                wraplength=wrap, justify="left")
                fix.grid(row=r, column=2, sticky="nw", pady=(0, self.px(4)))
                row.append(fix)
                r += 1
            self.setup_rows.append(row)
        if all_ready:
            self.setup_more.configure(text="Fewer details")
            self.setup_more.grid(row=0, column=0, sticky="e", padx=(0, self.px(6)))
        else:
            self.setup_more.grid_remove()
        self._actions_state()

    def _setup_button(self, item):
        """The button beside an item the tool can fix by itself, or None."""
        if item["ready"]:
            return None
        if item["id"] == "editor":
            text, command = "Get the editor", lambda: self.check_setup(True)
        elif item["id"] == "checker":
            text, command = "Build the checker", lambda: self.check_setup(True)
        elif item["id"] == "game" and item.get("fix") and "pak0.pk3" in item["fix"]:
            text, command = "Open that folder", self.open_game_folder
        else:
            return None
        button = ttk.Button(self.setup_frame, text=text, command=command)
        if self.busy is not None:
            button.state(["disabled"])
        return button

    # --- the maps ----------------------------------------------------------------------

    def rescan(self, select=None):
        """Reads the maps again (in the background); select: a map's name to
        select when done."""
        if self.scanning:
            self._rescan_select = select or getattr(self, "_rescan_select", None)
            self._rescan_again = True
            return
        self.scanning = True
        self._rescan_again = False
        self._rescan_select = select
        signature = folders_signature()

        def work():
            try:
                mine, examples = scan_maps()
                self.queue.put(("scanned", signature, mine, examples))
            except Exception:
                self.queue.put(("fault", messages.report_fault(pm.ERROR_LOG, "read the list of maps")))
                self.queue.put(("scanned", signature, None, None))
        threading.Thread(target=work, daemon=True).start()

    def _watch(self):
        """Notices maps saved, built or checked outside the window (Radiant's
        File, Save; its Build menu) and reads the list again."""
        if self.closing:
            return
        try:
            if not self.scanning and self.signature is not None and folders_signature() != self.signature:
                self.rescan()
        except Exception:
            self.show_fault(messages.report_fault(pm.ERROR_LOG, "looked for changed maps"))
        self.root.after(2000, self._watch)

    def _scanned(self, signature, mine, examples):
        self.scanning = False
        select = self._rescan_select
        if mine is not None:
            self.signature = signature
            self._fill_tree(mine, examples)
            self.scanned = True
        if self._rescan_again:
            self.rescan(select)
            return
        if select:
            self.select_map(select)

    def _fill_tree(self, mine, examples):
        keep = self.selected.key if self.selected else None
        for group in ("mine", "examples"):
            for iid in self.tree.get_children(group):
                self.tree.delete(iid)
        self.entries = {}
        for group, entries in (("mine", mine), ("examples", examples)):
            if not entries:
                text = "None yet: press New map." if group == "mine" else "None here."
                self.tree.insert(group, "end", iid=group + ":none", text="  " + text, tags=("hint",))
                continue
            for e in entries:
                iid = e.key
                self.entries[iid] = e
                image = self._thumbnail(e)
                title = e.title + ("  (in the game)" if e.added is not None else "")
                self.tree.insert(group, "end", iid=iid, text="  " + title, image=image, values=(e.short_modes(),))
        if keep in self.entries:
            self.tree.selection_set(keep)
            self.tree.see(keep)
            self.selected = self.entries[keep]
            self._show_details(self.selected)
        elif keep is not None:
            self.selected = None
            self._show_details(None)

    def select_map(self, name):
        """Selects a map by its name or the path of its .map."""
        wanted = Path(str(name)).stem.lower() if str(name).lower().endswith(".map") else pm.map_name(name)
        for iid, e in self.entries.items():
            if e.name.lower() in (wanted, str(name).lower()) and not e.example:
                break
        else:
            for iid, e in self.entries.items():
                if e.name.lower() in (wanted, str(name).lower()):
                    break
            else:
                return False
        self.tree.selection_set(iid)
        self.tree.focus(iid)
        self.tree.see(iid)
        return True

    def _tree_selected(self):
        sel = self.tree.selection()
        entry = self.entries.get(sel[0]) if sel else None
        self.selected = entry
        self._show_details(entry)

    def _tree_open(self, event):
        iid = self.tree.identify_row(event.y)
        if iid in self.entries:
            self.edit()

    # --- pictures, made in the background ------------------------------------------

    def _picture_key(self, entry, size):
        try:
            stamp = entry.picture.stat().st_mtime_ns if entry.picture else 0
        except OSError:
            stamp = 0
        return ("pic", str(entry.picture), stamp, size)

    def _thumbnail(self, entry):
        key = self._picture_key(entry, self.thumb)
        if key in self.images:
            return self.images[key]
        if entry.picture is None:
            return self.images["thumb-none"]
        self._ask_picture(key, entry, self.thumb, ("tree", entry.key))
        return self.images["thumb-none"]

    def _ask_picture(self, key, entry, size, target):
        self.pending += 1
        self.picture_queue.put((key, entry.picture, size, target))

    def _picture_worker(self):
        while True:
            key, path, size, target = self.picture_queue.get()
            try:
                rgb, note = picture_rgb(path, size[0], size[1])
            except Exception:
                rgb, note = None, None
                self.queue.put(("fault", messages.report_fault(pm.ERROR_LOG, "drew a map's picture")))
            self.queue.put(("picture", key, size, rgb, note, target))

    def _picture_made(self, key, size, rgb, note, target):
        self.pending -= 1
        if rgb is None:
            image = self.images["thumb-none" if size == self.thumb else "preview-none"]
        else:
            image = photo(size[0], size[1], rgb)
            self.images[key] = image
        kind, ref = target
        if kind == "tree" and self.tree.exists(ref):
            self.tree.item(ref, image=image)
        elif kind == "preview" and self.selected is not None and self.selected.key == ref:
            self.picture.configure(image=image)
            if note:
                self.file.configure(text=self._file_text(self.selected) + " (" + note + ")")

    # --- the selected map -----------------------------------------------------------

    def _file_text(self, e):
        where = pm.shown(e.path)
        if e.example:
            return "An example, %s: editing it makes your own copy" % where
        return where

    def _show_details(self, e):
        if e is None:
            self.picture.configure(image=self.images["preview-none"])
            self.title.configure(text="No map chosen")
            self.file.configure(text="Pick a map on the left, or press New map.")
            self.modes.configure(text="")
            self.ingame.configure(text="")
            self.mode.configure(values=[])
            self.mode.set("")
            self._show_problems()
            self._actions_state()
            return
        self.title.configure(text=e.title)
        self.file.configure(text=self._file_text(e))
        self.modes.configure(text="Modes: %s" % e.long_modes())
        if e.added is not None:
            when = plain_time(e.added.get("added", "")) if isinstance(e.added, dict) else ""
            self.ingame.configure(text="In the game's menu%s." % (" (added %s)" % when if when else ""),
                                  style="Good.TLabel")
        else:
            self.ingame.configure(text="Not in the game's menu yet.", style="TLabel")
        key = self._picture_key(e, self.preview)
        if key in self.images:
            self.picture.configure(image=self.images[key])
        else:
            self.picture.configure(image=self.images["preview-none"])
            if e.picture is not None:
                self._ask_picture(key, e, self.preview, ("preview", e.key))
            else:
                self.file.configure(text=self._file_text(e) + " (no picture yet)")
        order = list(e.modes) + [m for m in MODE_ORDER if m not in e.modes]
        labels = [MODE_NAMES[m] if m in e.modes else "%s (not set up for it)" % MODE_NAMES[m] for m in order]
        self._mode_order = order
        self.mode.configure(values=labels)
        chosen = self.mode_of.get(e.key, order[0])
        self.mode.current(order.index(chosen) if chosen in order else 0)
        if self.view == "review" and not e.review:
            self.view = "problems"
            self.view_var.set("problems")
        self._show_problems()
        self._actions_state()

    def _mode_chosen(self):
        if self.selected is not None and self.mode.current() >= 0:
            self.mode_of[self.selected.key] = self._mode_order[self.mode.current()]

    def current_mode(self):
        e = self.selected
        if e is None:
            return None
        i = self.mode.current()
        order = getattr(self, "_mode_order", list(e.modes))
        return order[i] if 0 <= i < len(order) else e.modes[0]

    def _actions_state(self):
        e = self.selected
        busy = self.busy is not None
        on = e is not None and not busy
        for b in (self.play_button, self.edit_button, self.check_button, self.game_button):
            b.state(["!disabled"] if on else ["disabled"])
        self.mode.state(["readonly"] + (["!disabled"] if e is not None else ["disabled"]))
        self.new_button.state(["disabled"] if busy else ["!disabled"])
        self.setup_again.state(["disabled"] if busy else ["!disabled"])
        for row in self.setup_rows:
            for w in row:
                if isinstance(w, ttk.Button):
                    w.state(["disabled"] if busy else ["!disabled"])
        if e is not None:
            self.edit_button.configure(text="Edit a copy..." if e.example else "Edit in Radiant")
            self.game_button.configure(text="Remove from game" if e.added is not None else "Add to game")
        state = "normal" if on else "disabled"
        free = "disabled" if busy else "normal"
        for what in ("play", "check", "final", "balance"):
            self._menu(what, state=state)
        self._menu("edit", state=state, label="Edit a copy..." if e is not None and e.example else "Edit in Radiant")
        self._menu("game", state=state, label="Remove from game" if e is not None and e.added is not None else
                   "Add to game")
        for what in ("new", "open", "get"):
            self._menu(what, state=free)
        has_review = e is not None and bool(e.review)
        self.view_review.state(["!disabled"] if has_review else ["disabled"])

    # --- problems -----------------------------------------------------------------------

    def _view_chosen(self):
        self.view = self.view_var.get()
        self._show_problems()

    def _show_problems(self, select_first=False):
        e = self.selected
        self.plist.delete(*self.plist.get_children())
        self.problem_items = {}
        self.leak_button.grid_remove()
        if e is None:
            self.problems_box.configure(text="Problems")
            self.results.configure(text="", style="TLabel")
            self._set_detail([("Choose a map to see its problems.", "dim")])
            return
        which = self.view
        data = e.problems if which == "problems" else e.review
        self.problems_box.configure(text="Problems" if which == "problems" else
                                    "Balance review (optional: nothing in it stops the map)")
        problems, notes = e.problem_counts(which)
        line = results_line(e, which)
        style = "Bad.TLabel" if problems or (data or {}).get("result") == "could not" else \
            "Good.TLabel" if data and which == "problems" else "TLabel"
        self.results.configure(text=line, style=style)
        width = max(self.px(240), self.problems_box.winfo_width() - self.px(260))
        self.results.configure(wraplength=width)
        items = (data or {}).get("problems") or []
        for n, p in enumerate(items):
            iid = "p%d" % n
            dot = self.images["dot-problem" if p.get("severity") == "problem" else "dot-note"]
            where = (p.get("where") or {}).get("text") or "the whole map"
            self.plist.insert("", "end", iid=iid, image=dot, values=(p.get("title", ""), where))
            self.problem_items[iid] = p
        if not items:
            self.plist.insert("", "end", iid="none", values=(
                "Nothing to fix." if data and which == "problems" else "Nothing yet." if not data else
                "Nothing to look at.", ""), tags=("hint",))
            if data:
                self._set_detail([(data.get("summary") or line, "dim")])
            else:
                self._set_detail([("Build and Play, or Check, looks for problems: what is wrong, where, and how to "
                                   "fix it.", "dim")])
        else:
            self._set_detail([("Choose a problem in the list to read it in full.", "dim")])
            if select_first:
                self.plist.selection_set("p0")
                self.plist.focus("p0")

    def _problem_selected(self):
        sel = self.plist.selection()
        p = self.problem_items.get(sel[0]) if sel else None
        self.leak_button.grid_remove()
        if p is None:
            return
        severity = "problem" if p.get("severity") == "problem" else "note"
        parts = [("PROBLEM: " if severity == "problem" else "NOTE: ", severity), (p.get("title", ""), "title"),
                 ("\n", None), ("Where: ", "label"), ((p.get("where") or {}).get("text") or "the whole map", None)]
        if p.get("what"):
            parts += [("\n", None), (p["what"], None)]
        if p.get("fix"):
            parts += [("\n", None), ("To fix it: ", "label"), (p["fix"], None)]
        steps = radiant_steps(p)
        if steps:
            parts += [("\n\n", None), (steps, "radiant")]
        self._set_detail(parts)
        if leak_picture(p) is not None:
            self.leak_button.grid()

    def _set_detail(self, parts):
        self.detail.configure(state="normal")
        self.detail.delete("1.0", "end")
        for text, tag in parts:
            self.detail.insert("end", text, tag or ())
        self.detail.configure(state="disabled")

    def show_leak(self):
        sel = self.plist.selection()
        p = self.problem_items.get(sel[0]) if sel else None
        path = leak_picture(p) if p else None
        if path is None:
            self.set_status("The leak's picture is not there any more: build the map again to draw it.",
                            "Bad.TLabel")
            return
        try:
            image = tk.PhotoImage(file=str(path))
        except tk.TclError as e:
            self.set_status("The leak's picture cannot be shown (%s); it is %s." % (e, path), "Bad.TLabel")
            return
        top = tk.Toplevel(self.root)
        top.title("The leak, seen from above: %s" % (self.selected.title if self.selected else ""))
        top.transient(self.root)
        limit = (int(self.root.winfo_screenwidth() * 0.8), int(self.root.winfo_screenheight() * 0.8))
        factor = 1
        while image.width() // factor > limit[0] or image.height() // factor > limit[1]:
            factor += 1
        if factor > 1:
            image = image.subsample(factor)
        self.images["leak"] = image
        ttk.Label(top, image=image).pack(padx=self.px(8), pady=(self.px(8), self.px(4)))
        ttk.Label(top, text="The red line runs from outside the map to the gap. %s" % path, style="Dim.TLabel",
                  wraplength=image.width()).pack(padx=self.px(8), pady=(0, self.px(4)), anchor="w")
        ttk.Button(top, text="Close", command=top.destroy).pack(pady=(0, self.px(8)))
        top.bind("<Escape>", lambda e: top.destroy())

    # --- the buttons ---------------------------------------------------------------------

    def _need_map(self):
        if self.selected is None:
            self.set_status("Choose a map first.", "Bad.TLabel")
            return None
        if self.busy is not None:
            self.set_status("Wait for %s to finish first." % self.busy.title, "Bad.TLabel")
            return None
        return self.selected

    def _after_map_command(self, job, show_problems=True, view="problems"):
        e = job.about
        self.rescan(select=e.path if e is not None else None)
        if show_problems and job.code == 1:
            self.view = view
            self.view_var.set(view)
            self._select_first_problem = True

    def _scanned_hook(self):
        pass

    def play(self):
        e = self._need_map()
        if e is None:
            return
        mode = self.current_mode() or e.modes[0]
        self.run(["play", str(e.path), "--mode", mode], "Build and Play %s in %s" % (e.title, MODE_NAMES[mode]),
                 about=e, done=self._after_map_command)

    def check(self):
        e = self._need_map()
        if e is None:
            return
        self.run(["check", str(e.path)], "Checking %s" % e.title, about=e, done=self._after_map_command)

    def final_build(self):
        e = self._need_map()
        if e is None:
            return
        self.run(["build", str(e.path), "--final"], "Final build of %s (full lighting)" % e.title, about=e,
                 done=self._after_map_command)

    def balance(self):
        e = self._need_map()
        if e is None:
            return

        def done(job):
            self.view = "review"
            self.view_var.set("review")
            self._after_map_command(job, show_problems=False)
        self.run(["balance", str(e.path)], "Balance review of %s (optional)" % e.title, about=e, done=done)

    def edit(self):
        e = self._need_map()
        if e is None:
            return
        if e.example:
            self.copy_dialog(e)
            return
        self.run(["edit", str(e.path)], "Opening %s in Radiant" % e.title, about=e,
                 done=lambda job: self.rescan(select=e.path))

    def edit_copy(self, e, name):
        def done(job):
            made = pm.map_name(name)
            self.rescan(select=made)
        self.run(["edit", str(e.path), "--as", name], "Making your copy of %s and opening it in Radiant" % e.title,
                 about=e, done=done)

    def toggle_game(self):
        e = self._need_map()
        if e is None:
            return
        if e.added is not None:
            if not messagebox.askyesno("Remove from game", "Take %s out of the game?\n\nEverything Add to game "
                                       "changed goes back exactly as it was before." % e.title, parent=self.root):
                return
            self.run(["remove-from-game", e.name], "Taking %s out of the game" % e.title, about=e,
                     done=lambda job: self._after_map_command(job, show_problems=False))
            return
        game = "Peace's game files (assets/baseq3)"
        if not messagebox.askyesno(
                "Add to game", "Add %s to the game?\n\nThe tool builds it with full lighting, checks it in every "
                "mode it is set up for, and puts it in the game's menu with its picture, in %s and in the game you "
                "have built. Remove from game takes it out again, exactly as before." % (e.title, game),
                parent=self.root):
            return
        self.run(["add-to-game", str(e.path)], "Adding %s to the game" % e.title, about=e,
                 done=self._after_map_command)

    def open_file(self):
        if self.busy is not None:
            self.set_status("Wait for %s to finish first." % self.busy.title, "Bad.TLabel")
            return
        path = filedialog.askopenfilename(parent=self.root, title="Open a map", initialdir=str(pm.MY_MAPS),
                                          filetypes=[("Maps", "*.map"), ("Every file", "*.*")])
        if not path:
            return
        self.run(["edit", path], "Opening %s in Radiant" % Path(path).name,
                 done=lambda job: self.rescan(select=path))

    def open_folder(self, folder):
        try:
            Path(folder).mkdir(parents=True, exist_ok=True)
            open_path(folder)
        except OSError as e:
            self.set_status("Could not open %s (%s)." % (folder, e.strerror or e), "Bad.TLabel")

    def open_game_folder(self):
        try:
            game, _ = pm.resolve_game(required=False, report=False, binary="ioquake3")
        except Exception:
            game = None
        if not game:
            self.set_status("There is no build of the game yet: build the game with your usual build first.",
                            "Bad.TLabel")
            return
        self.open_folder(Path(game) / pm.BASEGAME)

    def open_error_log(self):
        if not pm.ERROR_LOG.is_file():
            self.set_status("The tool has no faults of its own to show (no error log).", "Good.TLabel")
            return
        try:
            open_path(pm.ERROR_LOG)
        except OSError as e:
            self.set_status("Could not open %s (%s)." % (pm.ERROR_LOG, e.strerror or e), "Bad.TLabel")

    def open_guide(self):
        guide = pm.MAPPING / "README.md"
        try:
            open_path(guide)
        except OSError:
            if WINDOWS:
                subprocess.Popen(["notepad.exe", str(guide)])
            else:
                self.set_status("The guide is %s." % guide)

    # --- new map and an example's copy ------------------------------------------------

    def new_map(self):
        if self.busy is not None:
            self.set_status("Wait for %s to finish first." % self.busy.title, "Bad.TLabel")
            return
        self.dialog = NewMapDialog(self)

    def make_map(self, typed, modes, size, open_after):
        name = pm.map_name(typed)

        def done(job):
            self.rescan(select=name)
            if job.code == 0 and open_after:
                self.root.after(300, lambda: self.run(["edit", name], "Opening %s in Radiant" % typed,
                                                      done=lambda j: self.rescan(select=name)))
        self.run(["new", typed, "--modes", ",".join(modes), "--size", size],
                 "Making the new map %s" % typed, done=done)

    def copy_dialog(self, e):
        self.dialog = CopyDialog(self, e)

    # --- closing ---------------------------------------------------------------------------

    def close(self):
        if self.busy is not None and self.opts.smoke_test is None:
            if not messagebox.askyesno("Close the window", "%s is still running. Close the window anyway?\n\nIt goes "
                                       "on without the window." % self.busy.title, parent=self.root):
                return
        self.closing = True
        self.root.destroy()

    # --- the smoke test -------------------------------------------------------------------

    def _smoke_step(self, stage=0):
        """--smoke-test: waits for the real data, selects a map, shows its
        problems, takes the picture, prints what it showed and closes."""
        if self.closing:
            return
        waited = time.time() - self.opts.started
        if waited > 60:
            self._smoke_end("the window did not finish loading within a minute")
            return
        if stage == 0:
            if (self.setup is None and self.setup_failed is None) or not self.scanned:
                self.root.after(100, lambda: self._smoke_step(0))
                return
            wanted = self.opts.select
            if wanted and not self.select_map(wanted):
                self._smoke_end("there is no map called %s in the list" % wanted)
                return
            if not wanted:
                first = next((iid for iid in self.tree.get_children("mine") if iid in self.entries), None) or \
                    next((iid for iid in self.tree.get_children("examples") if iid in self.entries), None)
                if first is None:
                    self._smoke_end("there are no maps in the list")
                    return
                self.tree.selection_set(first)
                self.tree.see(first)
            self.root.after(100, lambda: self._smoke_step(1))
        elif stage == 1:
            if self.pending > 0:
                self.root.after(100, lambda: self._smoke_step(1))
                return
            if self.problem_items:
                self.plist.selection_set("p0")
                self.plist.focus("p0")
            if self.opts.view == "new":
                self.new_map()
            elif self.opts.view == "copy":
                e = self.selected
                if e is None or not e.example:
                    self._smoke_end("--view copy needs an example selected (--select one of them)")
                    return
                self.copy_dialog(e)
            self.root.after(700, lambda: self._smoke_step(2))
        elif stage == 2:
            self.root.update()
            if self.opts.screenshot:
                problem = screenshot(self.root, self.dialog, self.opts.screenshot)
                if problem:
                    self.faults.append(problem)
            remaining = max(0.0, self.opts.smoke_test - (time.time() - self.opts.started))
            self.root.after(int(remaining * 1000), lambda: self._smoke_end(None))

    def _smoke_end(self, problem):
        if problem:
            self.faults.append(problem)
        s = self.setup
        mine = len([i for i in self.tree.get_children("mine") if i in self.entries])
        examples = len([i for i in self.tree.get_children("examples") if i in self.entries])
        if s:
            ready = sum(1 for i in s["items"] if i["ready"])
            print("What the tool needs: %d of %d ready (%s)." % (ready, len(s["items"]), ", ".join(
                "%s %s" % (i["name"], "ready" if i["ready"] else "not ready") for i in s["items"])))
        else:
            print("What the tool needs: not known (%s)." % (self.setup_failed or "no answer"))
        print("Maps: %d of yours and %d examples." % (mine, examples))
        e = self.selected
        if e is not None:
            problems, notes = e.problem_counts()
            print("Showing %s (%s): %s" % (e.title, pm.shown(e.path), results_line(e)))
            sel = self.plist.selection()
            if sel and sel[0] in self.problem_items:
                print("Problem shown in full: %s" % self.problem_items[sel[0]].get("title"))
        if self.opts.screenshot and not self.faults:
            print("Picture of the window: %s" % self.opts.screenshot)
        for f in self.faults:
            print("Did not work: %s" % f)
        self.exit_code = 1 if self.faults or s is None or e is None else 0
        self.closing = True
        self.root.destroy()


class NewMapDialog:
    """New map: a name, the modes, a size; then the map is made (peace new)
    and, if asked, opened in Radiant."""

    def __init__(self, app):
        self.app = app
        px = app.px
        top = self.top = tk.Toplevel(app.root)
        top.title("New map")
        top.transient(app.root)
        top.resizable(False, False)
        frame = ttk.Frame(top, padding=px(14))
        frame.grid(row=0, column=0, sticky="nsew")
        frame.columnconfigure(1, weight=1)
        ttk.Label(frame, text="A new map", style="Title.TLabel").grid(row=0, column=0, columnspan=2, sticky="w")
        ttk.Label(frame, text="A closed, lit room with both teams' spawns, the bomb sites, a spectator view, its "
                              "menu entry and its picture, ready to play and to change in Radiant.",
                  wraplength=px(420), style="Dim.TLabel").grid(row=1, column=0, columnspan=2, sticky="w",
                                                               pady=(px(2), px(10)))
        ttk.Label(frame, text="Name", style="Bold.TLabel").grid(row=2, column=0, sticky="w", padx=(0, px(10)))
        self.name = tk.StringVar()
        entry = ttk.Entry(frame, textvariable=self.name, width=36)
        entry.grid(row=2, column=1, sticky="ew")
        self.hint = ttk.Label(frame, text=" ", style="Dim.TLabel", wraplength=px(330))
        self.hint.grid(row=3, column=1, sticky="w", pady=(px(2), px(8)))
        ttk.Label(frame, text="Modes", style="Bold.TLabel").grid(row=4, column=0, sticky="nw", padx=(0, px(10)))
        modes = ttk.Frame(frame)
        modes.grid(row=4, column=1, sticky="w")
        self.modes = {}
        for n, m in enumerate(MODE_ORDER):
            var = tk.BooleanVar(value=(m == "sd"))
            ttk.Checkbutton(modes, text=MODE_NAMES[m], variable=var, command=self.validate).grid(
                row=n, column=0, sticky="w")
            self.modes[m] = var
        ttk.Label(frame, text="Size", style="Bold.TLabel").grid(row=5, column=0, sticky="nw", padx=(0, px(10)),
                                                                 pady=(px(8), 0))
        sizes = ttk.Frame(frame)
        sizes.grid(row=5, column=1, sticky="w", pady=(px(8), 0))
        self.size = tk.StringVar(value="medium")
        for n, (value, label, about) in enumerate(SIZES):
            ttk.Radiobutton(sizes, text="%s: %s" % (label, about), value=value, variable=self.size).grid(
                row=n, column=0, sticky="w")
        self.open_after = tk.BooleanVar(value=True)
        ttk.Checkbutton(frame, text="Open it in Radiant when it is made", variable=self.open_after).grid(
            row=6, column=1, sticky="w", pady=(px(10), 0))
        buttons = ttk.Frame(frame)
        buttons.grid(row=7, column=0, columnspan=2, sticky="e", pady=(px(14), 0))
        self.ok = ttk.Button(buttons, text="Make the map", command=self.accept, default="active")
        self.ok.grid(row=0, column=0, padx=(0, px(6)))
        ttk.Button(buttons, text="Cancel", command=self.cancel).grid(row=0, column=1)
        self.name.trace_add("write", lambda *a: self.validate())
        top.bind("<Return>", lambda e: self.accept())
        top.bind("<Escape>", lambda e: self.cancel())
        top.protocol("WM_DELETE_WINDOW", self.cancel)
        self.validate()
        place_over(top, app.root)
        entry.focus_set()
        try:
            top.grab_set()
        except tk.TclError:
            pass

    def chosen_modes(self):
        return [m for m in MODE_ORDER if self.modes[m].get()]

    def validate(self):
        typed = self.name.get().strip()
        name = pm.map_name(typed)
        problem = None
        if not typed:
            problem = "Type a name: letters, digits and spaces."
            text = problem
        elif not name:
            problem = "Use letters or digits in the name."
            text = problem
        else:
            taken = pm.name_taken(name)
            if taken:
                problem = "There is already a map called %s: try %s." % (name, pm.free_name(name))
                text = problem
            else:
                text = "Saved as %s" % pm.shown(pm.MY_MAPS / (name + ".map"))
        if not self.chosen_modes():
            problem = "Pick at least one mode."
            text = problem
        self.hint.configure(text=text, style="Bad.TLabel" if problem and typed else "Dim.TLabel")
        self.ok.state(["disabled"] if problem else ["!disabled"])
        return problem is None

    def accept(self):
        if not self.validate():
            return
        typed, modes = self.name.get().strip(), self.chosen_modes()
        size, open_after = self.size.get(), self.open_after.get()
        self.close()
        self.app.make_map(typed, modes, size, open_after)

    def cancel(self):
        self.close()

    def close(self):
        try:
            self.top.grab_release()
        except tk.TclError:
            pass
        self.top.destroy()
        if self.app.dialog is self:
            self.app.dialog = None


class CopyDialog:
    """An example opens as the mapper's own copy: its name is asked here."""

    def __init__(self, app, entry):
        self.app = app
        self.entry = entry
        px = app.px
        top = self.top = tk.Toplevel(app.root)
        top.title("Edit a copy")
        top.transient(app.root)
        top.resizable(False, False)
        frame = ttk.Frame(top, padding=px(14))
        frame.grid(row=0, column=0, sticky="nsew")
        frame.columnconfigure(1, weight=1)
        ttk.Label(frame, text="Your own copy of %s" % entry.title, style="Title.TLabel").grid(
            row=0, column=0, columnspan=2, sticky="w")
        ttk.Label(frame, text="%s is one of the examples. You edit your own copy of it, with its own menu entry "
                              "and picture, so the example itself never changes." % entry.title,
                  wraplength=px(420), style="Dim.TLabel").grid(row=1, column=0, columnspan=2, sticky="w",
                                                               pady=(px(2), px(10)))
        ttk.Label(frame, text="Name", style="Bold.TLabel").grid(row=2, column=0, sticky="w", padx=(0, px(10)))
        base = pm.map_name(entry.name + "_copy")
        self.name = tk.StringVar(value=pm.free_name(base) if pm.name_taken(base) else base)
        field = ttk.Entry(frame, textvariable=self.name, width=36)
        field.grid(row=2, column=1, sticky="ew")
        self.hint = ttk.Label(frame, text=" ", style="Dim.TLabel", wraplength=px(330))
        self.hint.grid(row=3, column=1, sticky="w", pady=(px(2), 0))
        buttons = ttk.Frame(frame)
        buttons.grid(row=4, column=0, columnspan=2, sticky="e", pady=(px(14), 0))
        self.ok = ttk.Button(buttons, text="Make my copy and open it", command=self.accept, default="active")
        self.ok.grid(row=0, column=0, padx=(0, px(6)))
        ttk.Button(buttons, text="Cancel", command=self.cancel).grid(row=0, column=1)
        self.name.trace_add("write", lambda *a: self.validate())
        top.bind("<Return>", lambda e: self.accept())
        top.bind("<Escape>", lambda e: self.cancel())
        top.protocol("WM_DELETE_WINDOW", self.cancel)
        self.validate()
        place_over(top, app.root)
        field.focus_set()
        field.select_range(0, "end")
        try:
            top.grab_set()
        except tk.TclError:
            pass

    def validate(self):
        typed = self.name.get().strip()
        name = pm.map_name(typed)
        problem = None
        if not name:
            problem = "Type a name for your copy: letters, digits and spaces."
        else:
            taken = pm.name_taken(name)
            if taken:
                problem = "There is already a map called %s: try %s." % (name, pm.free_name(name))
        text = problem or "Saved as %s" % pm.shown(pm.MY_MAPS / (name + ".map"))
        self.hint.configure(text=text, style="Bad.TLabel" if problem else "Dim.TLabel")
        self.ok.state(["disabled"] if problem else ["!disabled"])
        return problem is None

    def accept(self):
        if not self.validate():
            return
        typed = self.name.get().strip()
        self.close()
        self.app.edit_copy(self.entry, typed)

    def cancel(self):
        self.close()

    def close(self):
        try:
            self.top.grab_release()
        except tk.TclError:
            pass
        self.top.destroy()
        if self.app.dialog is self:
            self.app.dialog = None


def place_over(top, parent):
    """Puts a small window in the middle of its parent."""
    top.update_idletasks()
    w, h = top.winfo_reqwidth(), top.winfo_reqheight()
    x = parent.winfo_rootx() + max(0, (parent.winfo_width() - w) // 2)
    y = parent.winfo_rooty() + max(0, (parent.winfo_height() - h) // 3)
    top.geometry("+%d+%d" % (x, y))


# ---------------------------------------------------------------------------
# A picture of the window, for --smoke-test --screenshot
# ---------------------------------------------------------------------------

def window_box(widget):
    """(left, top, right, bottom) of a top-level window on the screen, its
    frame included where the desktop can say (Windows)."""
    widget.update_idletasks()
    if WINDOWS:
        try:
            import ctypes
            from ctypes import wintypes
            hwnd = int(widget.wm_frame(), 16)
            rect = wintypes.RECT()
            # DWMWA_EXTENDED_FRAME_BOUNDS (9): the frame as drawn, without its shadow
            if ctypes.windll.dwmapi.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(rect), ctypes.sizeof(rect)) != 0:
                ctypes.windll.user32.GetWindowRect(hwnd, ctypes.byref(rect))
            return rect.left, rect.top, rect.right, rect.bottom
        except Exception:
            pass
    x, y = widget.winfo_rootx(), widget.winfo_rooty()
    return x, y, x + widget.winfo_width(), y + widget.winfo_height()


def screenshot(root, dialog, path):
    """Saves a picture of the window (and a dialog open on it) as a PNG.
    Returns None, or a plain line saying why it could not."""
    boxes = [window_box(root)]
    if dialog is not None:
        try:
            boxes.append(window_box(dialog.top))
        except tk.TclError:
            pass
    left, top = min(b[0] for b in boxes), min(b[1] for b in boxes)
    right, bottom = max(b[2] for b in boxes), max(b[3] for b in boxes)
    left, top = max(0, left), max(0, top)
    w, h = right - left, bottom - top
    path = Path(path).resolve()
    path.parent.mkdir(parents=True, exist_ok=True)
    if WINDOWS:
        script = ("Add-Type -AssemblyName System.Windows.Forms, System.Drawing; "
                  "Add-Type -Namespace Peace -Name Dpi -MemberDefinition "
                  "'[System.Runtime.InteropServices.DllImport(\"user32.dll\")] public static extern bool "
                  "SetProcessDPIAware();'; [Peace.Dpi]::SetProcessDPIAware() | Out-Null; "
                  "$b = New-Object System.Drawing.Bitmap %d, %d; "
                  "$g = [System.Drawing.Graphics]::FromImage($b); "
                  "$g.CopyFromScreen(%d, %d, 0, 0, $b.Size); "
                  "$b.Save($env:PEACE_SHOT, [System.Drawing.Imaging.ImageFormat]::Png)" % (w, h, left, top))
        cmd = ["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", script]
        kw = {"creationflags": CREATE_NO_WINDOW}
    else:
        cmd = ["import", "-window", "root", "-crop", "%dx%d+%d+%d" % (w, h, left, top), "+repage", str(path)]
        kw = {}
    env = dict(os.environ, PEACE_SHOT=str(path))
    try:
        r = subprocess.run(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           env=env, timeout=60, **kw)
    except (OSError, subprocess.TimeoutExpired) as e:
        return "the picture of the window could not be taken (%s: %s)" % (cmd[0], e)
    if r.returncode != 0 or not path.is_file():
        said = r.stdout.decode("utf-8", "replace").strip().splitlines()
        return "the picture of the window could not be taken (%s said: %s)" % (cmd[0], said[-1] if said else
                                                                                r.returncode)
    return None


# ---------------------------------------------------------------------------
# Starting
# ---------------------------------------------------------------------------

def tell(text):
    """A plain message where the window cannot open: on the console, and on
    Windows in a message box too (started by pythonw there is no console)."""
    try:
        print(text, file=sys.stderr)
    except (OSError, ValueError, AttributeError):
        pass
    if WINDOWS and (sys.stderr is None or not getattr(sys.stderr, "isatty", lambda: False)()):
        try:
            import ctypes
            ctypes.windll.user32.MessageBoxW(None, text, "Peace Mapping", 0x40)
        except Exception:
            pass


def no_tk_text():
    fix = ("run the Python installer from python.org again, choose Modify and tick \"tcl/tk and IDLE\", or install "
           "Python again from python.org with Install Now" if WINDOWS else
           "install Tk for Python, for example: sudo apt install python3-tk")
    return ("This Python (%s) has no Tk, which the map tool's window needs. To fix it: %s. The map tool's commands "
            "work without it (peace help lists them)." % (sys.executable, fix))


def dpi_aware():
    """On Windows: draws the window sharp at 125 and 150 percent scaling
    (Tk then sizes its letters to the screen) instead of letting Windows
    stretch a blurred copy."""
    if not WINDOWS:
        return
    try:
        import ctypes
        try:
            ctypes.windll.shcore.SetProcessDpiAwareness(1)
        except Exception:
            ctypes.windll.user32.SetProcessDPIAware()
    except Exception:
        pass


def parse_args(argv):
    ap = argparse.ArgumentParser(prog="peacemap_window.py", description="Peace's map tool window.")
    ap.add_argument("--smoke-test", nargs="?", type=float, const=6.0, default=None, metavar="SECONDS",
                    help="open with the real data, select a map, show its problems, close after SECONDS (6)")
    ap.add_argument("--select", metavar="NAME", help="the map to select first")
    ap.add_argument("--view", choices=["main", "new", "copy"], default="main",
                    help="with --smoke-test: what to open on top of the window")
    ap.add_argument("--screenshot", metavar="FILE.png", help="with --smoke-test: save a picture of the window")
    opts = ap.parse_args(argv)
    opts.started = time.time()
    return opts


def main(argv=None):
    opts = parse_args(sys.argv[1:] if argv is None else argv)
    if TOOL_PROBLEM:
        tell(TOOL_PROBLEM)
        return 2
    if tk is None:
        tell(no_tk_text())
        return 2
    dpi_aware()
    try:
        root = tk.Tk(className="PeaceMapping")
    except tk.TclError as e:
        tell("The map tool's window cannot open here (%s). The commands work without it: peace help lists them."
             % e)
        return 2
    try:
        app = App(root, opts)
    except Exception:
        tell(messages.report_fault(pm.ERROR_LOG, "was opening the window"))
        try:
            root.destroy()
        except tk.TclError:
            pass
        return 2
    try:
        root.mainloop()
    except KeyboardInterrupt:
        pass
    return app.exit_code


def entry(argv=None):
    """main(), with any fault of the window's own said as one plain line (the
    details in mapping/peacemap-error.log), never as a stack trace."""
    try:
        return main(argv)
    except SystemExit:
        raise
    except KeyboardInterrupt:
        return 2
    except Exception:
        if messages is not None and pm is not None:
            tell(messages.report_fault(pm.ERROR_LOG, "ran the window", argv))
        else:
            tell("The map tool's window hit a fault of its own while it started.")
        return 2


if __name__ == "__main__":
    sys.exit(entry())
