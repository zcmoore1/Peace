#!/usr/bin/env python3
"""The map tool's own commands, run as a mapper runs them, in a copy of the
repo whose path has spaces in it.

    python3 mapping/tests/test_mapper.py [-v] [-k PATTERN]
    (Windows: py -3 mapping\\tests\\test_mapper.py)

It copies the repo (what git tracks, and new files it does not ignore, but
not your own maps in mapping/maps and not code/thirdparty) into
<temp>/peace map tests .../Peace copy, and runs mapping/tools/peacemap.py
there against this repo's editor, a stand-in game folder and a stand-in
home folder in the same temporary folder:

  --help lists only the mapper's commands, and the older names still work;
  setup's lines and setup --json;
  new, for every set of modes and every size, then build, then check passes;
  a taken name and a wrong mode are refused, and nothing is written over;
  edit of an example opens the mapper's own copy, never the example;
  add-to-game then remove-from-game leaves every file as it was, byte for
  byte, also when add-to-game replaced files and ran twice;
  mapgen.py --force and make_levelshot.py keep a copy of what they replace;
  a map whose path and name have spaces builds and checks;
  play --choose-mode asks in the console when there is no window;
  play on the dedicated server in every mode, the training dummy in it, when
  this repo has a dedicated server built (PEACE_TEST_GAME names a game
  folder to use instead);
  the balance review of a new map reports what it finds and stops nothing;
  everything the mapper's commands print is plain words: none of the
  tool's own words for its parts (stage, lint, rules, physics, ...) and
  never a stack trace.

Standard library only. Building, checking and playing need the editor's map
compiler: the one this repo uses (peacemap.py setup gets it); without one
those tests are skipped and say so. The map checker this repo built is used
while it is up to date; the copy builds its own when it is not. The whole
run takes about two minutes. PEACE_TEST_KEEP=1 keeps the temporary folder.
"""

import contextlib
import hashlib
import io
import itertools
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from unittest import mock
from pathlib import Path

HERE = Path(__file__).resolve().parent
ORIGINAL = HERE.parent.parent                   # the repo these tests belong to
WINDOWS = os.name == "nt"
EXE = ".exe" if WINDOWS else ""

MAPPER_COMMANDS = ["setup", "new", "edit", "build", "play", "check", "add-to-game", "remove-from-game",
                   "balance", "window", "help"]
OLD_COMMANDS = ["config", "editor", "stage", "radiant", "compile", "lint", "rules", "physics", "timings",
                "audit", "test", "playtest", "install", "ci"]
MODES = ["sd", "tdm", "ffa"]
ARENA_TYPE = {"sd": "snd", "tdm": "team", "ffa": "ffa"}
SIZES = ["small", "medium", "large"]

# set by setUpModule
TMP = COPY = TOOL = GAME = HOME = None
ENV = {}
NRC = None                  # this repo's editor folder, or None
pm = mapgen = shots = None  # the copy's peacemap, mapgen and make_levelshot


def find_nrc():
    """The editor this repo uses: PEACE_NRC, its local config's, or the
    default install in mapping/.nrc."""
    if os.environ.get("PEACE_NRC"):
        return Path(os.environ["PEACE_NRC"])
    try:
        value = json.loads((ORIGINAL / "mapping" / "peacemap.local.json").read_text(encoding="utf-8")).get("nrc")
        if value and Path(value).exists():
            return Path(value)
    except (OSError, ValueError):
        pass
    found = sorted((ORIGINAL / "mapping" / ".nrc").glob("netradiant-custom-*"))
    return found[-1] if found else None


def find_game():
    """A built dedicated server of this repo with its game module, for play:
    PEACE_TEST_GAME, or the newest found under out/build and build."""
    if os.environ.get("PEACE_TEST_GAME"):
        return Path(os.environ["PEACE_TEST_GAME"])
    found = []
    for root in (ORIGINAL / "out" / "build", ORIGINAL / "build"):
        for exe in list(root.glob("ioq3ded" + EXE)) + list(root.glob("*/ioq3ded" + EXE)) + \
                list(root.glob("*/*/ioq3ded" + EXE)):
            base = exe.parent / "baseq3"
            if any(base.glob("qagame*")) or (base / "vm" / "qagame.qvm").is_file():
                found.append(exe.parent)
    return max(found, key=lambda d: (d / ("ioq3ded" + EXE)).stat().st_mtime) if found else None


def repo_files():
    """The repo's files to copy (relative paths): what git tracks and the new
    files it does not ignore, but not the mapper's own maps in progress and
    not code/thirdparty (the tool never reads it)."""
    try:
        def ls(*extra):
            r = subprocess.run(["git", "ls-files", "-z"] + list(extra), cwd=str(ORIGINAL),
                               stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, check=True)
            return [p for p in r.stdout.decode("utf-8").split("\0") if p]
        tracked = ls()
        others = [p for p in ls("--others", "--exclude-standard")
                  if not p.startswith(("mapping/maps/", "mapping/scripts/", "mapping/levelshots/"))]
    except (OSError, subprocess.CalledProcessError):
        tracked, others = [], []
        for top in ("mapping", "assets", "code", "cmake"):
            for p in (ORIGINAL / top).rglob("*"):
                rel = p.relative_to(ORIGINAL).as_posix()
                if p.is_file() and not re.search(r"(^|/)(\.nrc|\.stage|\.added|\.play|backups|__pycache__)/", rel):
                    tracked.append(rel)
        tracked.append("CMakeLists.txt")
    return [p for p in dict.fromkeys(tracked + others)
            if not p.startswith("code/thirdparty/") and (ORIGINAL / p).is_file()]


def setUpModule():
    global TMP, COPY, TOOL, GAME, HOME, NRC, pm, mapgen, shots
    # resolved, as the tool resolves its own paths (a short Windows name, a
    # linked temporary folder)
    TMP = Path(tempfile.mkdtemp(prefix="peace map tests ")).resolve()
    COPY = TMP / "Peace copy"
    for rel in repo_files():
        dest = COPY / rel
        dest.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(str(ORIGINAL / rel), str(dest))
    TOOL = COPY / "mapping" / "tools" / "peacemap.py"
    # the map checker this repo built already (its own, or the game build's),
    # dates kept: the copy's tool uses it while it is newer than the code, and
    # builds its own when it is not
    built = [p for p in [ORIGINAL / "out" / "build" / "mapcheck" / ("mapcheck" + EXE)] +
             list((ORIGINAL / "out" / "build").glob("*/*/mapcheck" + EXE)) if p.is_file()]
    if built:
        (COPY / "out" / "build" / "mapcheck").mkdir(parents=True)
        shutil.copy2(str(max(built, key=lambda p: p.stat().st_mtime)),
                     str(COPY / "out" / "build" / "mapcheck" / ("mapcheck" + EXE)))
    GAME = TMP / "game folder"                  # a stand-in: add-to-game copies into its baseq3
    (GAME / "baseq3").mkdir(parents=True)
    HOME = TMP / "home folder"                  # a stand-in for the game's folder for your files
    (HOME / "baseq3").mkdir(parents=True)
    NRC = find_nrc()
    ENV.clear()
    ENV.update({k: v for k, v in os.environ.items() if not k.startswith("PEACE_") and k != "Q3MAP2"})
    ENV.update({"PEACE_GAME": str(GAME), "PEACE_HOMEPATH": str(HOME), "PYTHONDONTWRITEBYTECODE": "1",
                "PYTHONIOENCODING": "utf-8"})
    if os.environ.get("Q3MAP2"):
        ENV["Q3MAP2"] = os.environ["Q3MAP2"]
    if NRC:
        ENV["PEACE_NRC"] = str(NRC)
    # the copy's own modules, for what is easier to test from inside
    sys.dont_write_bytecode = True
    sys.path.insert(0, str(TOOL.parent))
    import peacemap as _pm
    import mapgen as _mapgen
    import make_levelshot as _shots
    pm, mapgen, shots = _pm, _mapgen, _shots
    assert Path(pm.__file__).resolve() == TOOL.resolve(), "imported the wrong peacemap: %s" % pm.__file__


def tearDownModule():
    if TMP and os.environ.get("PEACE_TEST_KEEP") != "1":
        shutil.rmtree(str(TMP), ignore_errors=True)


def run(*args, env=None, tool=None, timeout=600):
    """Runs the copy's peacemap.py (or another tool) as the mapper would;
    returns (exit status, everything it printed). What a mapper's command
    prints is held to plain words (plain_words)."""
    r = subprocess.run([sys.executable, str(tool or TOOL)] + [str(a) for a in args], cwd=str(COPY),
                       env=env or ENV, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, timeout=timeout)
    out = r.stdout.decode("utf-8", "replace")
    if tool is None:
        plain_words(args, out)
    return r.returncode, out


def in_process(*args):
    """The copy's peacemap.main() in this process; (status, output)."""
    out = io.StringIO()
    saved = {k: os.environ.get(k) for k in ENV}
    os.environ.update(ENV)
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
            status = pm.main([str(a) for a in args])
    finally:
        for k, v in saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
    plain_words(args, out.getvalue())
    return status, out.getvalue()


# A path (it names the tool's folders as they are: out/build/mapcheck, ...)
PATH = re.compile(r"\S*[/\\]\S*")


def plain_words(args, out):
    """The mapper's commands speak plain words: none of the tool's own words
    for its parts (peacemap_messages.INTERNAL_WORDS: stage, lint, rules,
    physics, navgraph, q3map2, ...) and never a stack trace. Paths, and the
    lines quoted from the game, the editor or the compiler ("  | "), are
    theirs. The older command names are the developer's and keep their
    words."""
    if not args or str(args[0]) not in MAPPER_COMMANDS + ["--help"]:
        return
    words = re.compile(r"(?i)(?<![.\w-])(%s)\b(?!-)" % "|".join(map(re.escape, pm.messages.INTERNAL_WORDS)))
    found = ["%s: %s" % (m.group(1), line) for line in out.splitlines() if not line.startswith("  | ")
             for m in words.finditer(PATH.sub(" ", line))]
    if found or "Traceback" in out:
        raise AssertionError("%s printed words the mapper should not see:\n  %s\n--- all it printed:\n%s"
                             % (" ".join(map(str, args)), "\n  ".join(found) or "a stack trace", out))


def sha(p):
    return hashlib.sha256(Path(p).read_bytes()).hexdigest()


def snapshot(*folders):
    """Every file under folders, with its SHA-256, and every folder."""
    files, dirs = {}, set()
    for top in folders:
        for p in Path(top).rglob("*"):
            key = str(p)
            if p.is_dir():
                dirs.add(key)
            else:
                files[key] = sha(p)
    return files, dirs


def needs_editor(test):
    return unittest.skipUnless(find_nrc() or os.environ.get("Q3MAP2"),
                               "no editor to build maps with: run peacemap.py setup first")(test)


class Help(unittest.TestCase):
    def listed(self, text):
        """The commands --help lists (argparse's lines under COMMAND)."""
        return re.findall(r"^    ([a-z][a-z-]+)\s", text, re.M)

    def test_help_lists_only_the_mapper_commands(self):
        for args in (["--help"], ["help"]):
            status, out = run(*args)
            self.assertEqual(status, 0, out)
            self.assertEqual(sorted(self.listed(out)), sorted(MAPPER_COMMANDS), out)
            for old in OLD_COMMANDS:
                self.assertNotRegex(out, r"(?m)^    %s\s" % re.escape(old))

    def test_help_on_a_command(self):
        status, out = run("help", "new")
        self.assertEqual(status, 0, out)
        self.assertIn("--modes", out)
        self.assertIn("--size", out)

    def test_old_names_still_work(self):
        for old in OLD_COMMANDS:
            status, out = run(old, "--help")
            self.assertEqual(status, 0, "%s --help: %s" % (old, out))
        status, out = run("config")                     # it counts what it could not find
        self.assertIn(status, (0, 1), out)
        self.assertIn("homepath", out)
        self.assertNotIn("Traceback", out)
        for old in ("lint", "rules"):
            status, out = run(old, Path("mapping") / "src" / "box2guns.map")
            self.assertEqual(status, 0, "%s: %s" % (old, out))

    def test_a_command_that_does_not_exist(self):
        status, out = run("frobnicate")
        self.assertEqual(status, 2)
        self.assertIn("there is no command frobnicate", out)
        self.assertNotIn("Traceback", out)


class Setup(unittest.TestCase):
    def test_json(self):
        r = subprocess.run([sys.executable, str(TOOL), "setup", "--json", "--no-get"], cwd=str(COPY), env=ENV,
                           stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        data = json.loads(r.stdout.decode("utf-8"))
        self.assertEqual([i["id"] for i in data["items"]], ["python", "editor", "game", "checker"])
        for i in data["items"]:
            self.assertEqual(set(i), {"id", "name", "ready", "detail", "fix"})
            self.assertTrue(i["detail"])
            self.assertEqual(i["fix"] is None, i["ready"], i)
        self.assertEqual(data["ready"], all(i["ready"] for i in data["items"]))
        self.assertEqual(r.returncode, 0 if data["ready"] else 1)

    def test_lines(self):
        status, out = run("setup", "--no-get")
        for name in ("Python", "Editor", "Game", "Checker"):
            self.assertRegex(out, r"(?m)^  %s\s+(ready|NOT READY): " % name)
        for line in re.findall(r"(?m)^  \w+\s+NOT READY: .*\n(.*)", out):
            self.assertTrue(line.strip().startswith("to fix it: "), out)
        self.assertNotIn("Traceback", out)


class NewMaps(unittest.TestCase):
    """Every set of modes at every size: made, built and checked untouched."""

    def made(self, name):
        return [COPY / "mapping" / "maps" / (name + ".map"), COPY / "mapping" / "scripts" / (name + ".arena"),
                COPY / "mapping" / "levelshots" / (name + ".tga")]

    @needs_editor
    def test_every_mode_set_and_size(self):
        sets = [list(c) for n in (1, 2, 3) for c in itertools.combinations(MODES, n)]
        sets.append(["ffa", "sd"])              # the order given is the menu's order
        for size in SIZES:
            for modes in sets:
                name = "t_%s_%s" % (size, "_".join(modes))
                with self.subTest(size=size, modes=modes):
                    status, out = run("new", name, "--modes", ",".join(modes), "--size", size)
                    self.assertEqual(status, 0, out)
                    mapfile, arena, picture = self.made(name)
                    first = mapfile.read_bytes().split(b"\n", 1)[0].decode("ascii").rstrip("\r")
                    self.assertNotEqual(first, mapgen.HEADER)      # the mapper's, never an example
                    block = pm.parse_arena(arena)
                    self.assertEqual(len(block), 1)
                    self.assertEqual(block[0]["map"], name)
                    self.assertEqual(block[0]["type"].split(), [ARENA_TYPE[g] for g in modes])
                    self.assertTrue(shots.levelshot_is_ours(picture))
                    status, out = run("build", name)
                    self.assertEqual(status, 0, out)
                    self.assertTrue(mapfile.with_suffix(".bsp").is_file())
                    status, out = run("check", name)
                    self.assertEqual(status, 0, out)
                    self.assertIn("Checked %s: no problems" % name, out)
                    found = json.loads((COPY / "mapping" / "maps" / (name + ".problems.json")).read_text())
                    self.assertEqual((found["name"], found["result"], found["problems"]), (name, "fine", []))
                    ents = [e.classname for e in pm.read_map(mapfile)]
                    self.assertIn("info_player_intermission", ents)
                    self.assertEqual("peace_bombsite" in ents, "sd" in modes)
                    if "sd" in modes:
                        self.assertEqual(ents.count("team_CTF_redplayer"), 8)
                        self.assertEqual(ents.count("team_CTF_blueplayer"), 8)
                    if set(modes) & {"tdm", "ffa"}:
                        self.assertGreaterEqual(ents.count("info_player_deathmatch"), 8)

    def test_a_taken_name_is_refused(self):
        status, out = run("new", "Taken Yard", "--size", "small")
        self.assertEqual(status, 0, out)
        before = [sha(p) for p in self.made("taken_yard")]
        status, out = run("new", "taken_yard", "--modes", "tdm")
        self.assertEqual(status, 2, out)
        self.assertIn("already a map called taken_yard", out)
        self.assertIn("taken_yard_2", out)               # a free name is suggested
        self.assertEqual([sha(p) for p in self.made("taken_yard")], before)
        status, out = run("new", "peace_sd_starter")     # an example's name
        self.assertEqual(status, 2, out)

    def test_wrong_modes_are_refused(self):
        status, out = run("new", "odd_modes", "--modes", "ctf")
        self.assertEqual(status, 2, out)
        self.assertIn("sd (Search and Destroy)", out)
        self.assertFalse(self.made("odd_modes")[0].exists())

    def test_the_menu_name_is_kept(self):
        status, out = run("new", "Dust", "Yard", "Two", "--size", "small")
        self.assertEqual(status, 0, out)
        block = pm.parse_arena(self.made("dust_yard_two")[1])[0]
        self.assertEqual(block["longname"], "Dust Yard Two")


class Edit(unittest.TestCase):
    """edit opens Radiant; here Radiant is replaced by a note of what it was given."""

    def setUp(self):
        self.opened = []
        self.real = pm.cmd_radiant
        pm.cmd_radiant = lambda args: self.opened.append(args.map) or 0

    def tearDown(self):
        pm.cmd_radiant = self.real

    def test_an_example_opens_as_a_copy(self):
        example = COPY / "mapping" / "src" / "peace_sd_starter.map"
        before = sha(example)
        status, out = in_process("edit", "peace_sd_starter")
        self.assertEqual(status, 0, out)
        copy = COPY / "mapping" / "maps" / "peace_sd_starter_copy.map"
        self.assertEqual(self.opened, [str(copy)])
        self.assertEqual(sha(example), before)
        # the copy is the example but for mapgen's "do not hand-edit" line
        a, b = example.read_bytes().split(b"\n", 1), copy.read_bytes().split(b"\n", 1)
        self.assertEqual(a[1], b[1])
        self.assertNotEqual(b[0].decode("ascii"), mapgen.HEADER)
        arena = pm.parse_arena(COPY / "mapping" / "scripts" / "peace_sd_starter_copy.arena")[0]
        self.assertEqual(arena["map"], "peace_sd_starter_copy")
        self.assertEqual(arena["type"], pm.parse_arena(COPY / "mapping" / "scripts" /
                                                       "peace_sd_starter.arena")[0]["type"])
        self.assertTrue((COPY / "mapping" / "levelshots" / "peace_sd_starter_copy.tga").is_file())
        # again: another copy, never over the first
        status, out = in_process("edit", "peace_sd_starter")
        self.assertEqual(status, 0, out)
        self.assertEqual(self.opened[-1], str(COPY / "mapping" / "maps" / "peace_sd_starter_copy_2.map"))
        # the copy itself opens as it is
        status, out = in_process("edit", "peace_sd_starter_copy")
        self.assertEqual(self.opened[-1], str(copy))
        # under a name of one's own
        status, out = in_process("edit", "dm_outpost", "--as", "My Outpost")
        self.assertEqual(status, 0, out)
        self.assertEqual(self.opened[-1], str(COPY / "mapping" / "maps" / "my_outpost.map"))
        status, out = in_process("edit", "dm_outpost", "--as", "My Outpost")
        self.assertEqual(status, 2, out)                  # taken: refused, nothing written over
        self.assertIn("already a map called my_outpost", out)

    def test_a_name_finds_your_map_before_an_example(self):
        mine = COPY / "mapping" / "maps" / "box2guns.map"
        shutil.copy2(str(COPY / "mapping" / "src" / "box2guns.map"), str(mine))
        try:
            self.assertEqual(pm.resolve_map("box2guns"), mine.resolve())
            self.assertEqual(pm.resolve_map("dm_outpost"),
                             (COPY / "mapping" / "src" / "dm_outpost.map").resolve())
        finally:
            mine.unlink()


class AddToGame(unittest.TestCase):
    @needs_editor
    def test_add_then_remove_restores_every_byte(self):
        status, out = run("new", "Round Trip", "--modes", "sd,tdm", "--size", "small")
        self.assertEqual(status, 0, out)
        # what was there before: an older menu entry in the game folder, and a
        # copy 'play' left in the home folder
        (GAME / "baseq3" / "scripts").mkdir(exist_ok=True)
        (GAME / "baseq3" / "scripts" / "round_trip.arena").write_bytes(b"// an older entry\n")
        (HOME / "baseq3" / "maps").mkdir(exist_ok=True)
        (HOME / "baseq3" / "maps" / "round_trip.bsp").write_bytes(b"an old test copy")
        folders = [COPY / "assets" / "baseq3", GAME / "baseq3", HOME / "baseq3"]
        before = snapshot(*folders)
        for n in (1, 2):                                    # twice, then one undo
            status, out = run("add-to-game", "round_trip")
            self.assertEqual(status, 0, out)
            self.assertIn("Added round_trip to the game", out)
            for base in (COPY / "assets" / "baseq3", GAME / "baseq3"):
                for rel in ("maps/round_trip.bsp", "scripts/round_trip.arena", "levelshots/round_trip.tga"):
                    self.assertTrue((base / rel).is_file(), "%s: %s" % (base / rel, out))
            self.assertEqual(sha(GAME / "baseq3" / "maps" / "round_trip.bsp"),
                             sha(COPY / "mapping" / "maps" / "round_trip.bsp"))
            self.assertFalse((HOME / "baseq3" / "maps" / "round_trip.bsp").exists())
            self.assertTrue((COPY / "mapping" / ".added" / "round_trip.json").is_file())
        status, out = run("remove-from-game", "round_trip")
        self.assertEqual(status, 0, out)
        self.assertEqual(snapshot(*folders), before)
        self.assertFalse((COPY / "mapping" / ".added" / "round_trip.json").exists())
        status, out = run("remove-from-game", "round_trip")
        self.assertEqual(status, 1, out)                  # nothing more to take out
        self.assertNotIn("Traceback", out)


class NeverLoseWork(unittest.TestCase):
    def test_mapgen_force_keeps_your_version(self):
        example = COPY / "mapping" / "src" / "box2guns.map"
        generated = example.read_bytes()
        edited = b"// my change\n" + generated.split(b"\n", 1)[1]
        example.write_bytes(edited)
        backups = COPY / "mapping" / "backups"
        had = set(backups.glob("*")) if backups.is_dir() else set()
        gen = TOOL.parent / "mapgen.py"
        status, out = run("--only", "box2guns", tool=gen)
        self.assertEqual(status, 1, out)                  # refused without --force
        self.assertEqual(example.read_bytes(), edited)
        status, out = run("--only", "box2guns", "--force", tool=gen)
        self.assertEqual(status, 0, out)
        self.assertEqual(example.read_bytes(), generated)
        kept = set(backups.glob("box2guns-*.map")) - had
        self.assertEqual(len(kept), 1, out)
        self.assertEqual(kept.pop().read_bytes(), edited)
        self.assertIn("kept as", out)

    def test_make_levelshot_keeps_a_changed_picture(self):
        picture = COPY / "mapping" / "levelshots" / "box2guns.tga"
        drawn = picture.read_bytes()
        mine = drawn[:-4] + b"mine"
        picture.write_bytes(mine)
        status, out = run(tool=TOOL.parent / "make_levelshot.py")
        self.assertEqual(status, 0, out)
        self.assertEqual(picture.read_bytes(), drawn)
        kept = [p for p in (COPY / "mapping" / "backups").glob("box2guns-*.tga") if p.read_bytes() == mine]
        self.assertEqual(len(kept), 1, out)


class Paths(unittest.TestCase):
    @needs_editor
    def test_a_map_in_a_folder_with_spaces(self):
        status, out = run("new", "space_source", "--size", "small")
        self.assertEqual(status, 0, out)
        folder = TMP / "my maps"
        folder.mkdir(exist_ok=True)
        mapfile = folder / "a yard.map"
        shutil.copy2(str(COPY / "mapping" / "maps" / "space_source.map"), str(mapfile))
        status, out = run("build", mapfile)
        self.assertEqual(status, 0, out)
        self.assertTrue((folder / "a yard.bsp").is_file())
        status, out = run("check", mapfile)
        self.assertEqual(status, 0, out)
        self.assertIn("Checked a yard: no problems", out)
        self.assertTrue((folder / "a yard.problems.json").is_file())
        status, out = run("add-to-game", mapfile)       # the game cannot load a name with a space
        self.assertEqual(status, 2, out)
        self.assertIn("a_yard", out)
        self.assertNotIn("Traceback", out)


class Balance(unittest.TestCase):
    """The balance review is optional: it says what it finds, keeps it in a
    file of its own and stops nothing."""

    @needs_editor
    def test_a_new_map(self):
        status, out = run("new", "review_yard", "--modes", "sd,tdm", "--size", "small")
        self.assertEqual(status, 0, out)
        status, out = run("check", "review_yard")
        self.assertEqual(status, 0, out)
        problems = COPY / "mapping" / "maps" / "review_yard.problems.json"
        before = problems.read_bytes()
        status, out = run("balance", "review_yard")
        self.assertEqual(status, 0, out)                  # whatever it found
        self.assertIn("Balance review of review_yard (optional: nothing in it stops the map being played or "
                      "added to the game).", out)
        last = out.rstrip().splitlines()[-1]
        self.assertRegex(last, r"^Balance review of review_yard: (.+ to look at|nothing to look at)\. The review "
                               r"is optional: nothing in it stops the map being played or added to the game\.$")
        review = json.loads((COPY / "mapping" / "maps" / "review_yard.review.json").read_text(encoding="utf-8"))
        self.assertEqual((review["kind"], review["command"], review["name"], review["summary"]),
                         ("review", "balance", "review_yard", last))
        self.assertIn(review["result"], ("fine", "notes", "problems"))
        self.assertEqual(problems.read_bytes(), before)  # the map's own list is left alone
        # the same problem many times over is said three times, then where the rest are
        unwrapped = out.replace("\n    ", " ")
        for severity, label, like in (("problem", "PROBLEM", "problems"), ("note", "NOTE", "notes")):
            titles = [p["title"] for p in review["problems"] if p["severity"] == severity]
            for title in set(titles):
                said = out.count("%s: %s\n" % (label, title))
                self.assertEqual(said, min(titles.count(title), pm.Output.fold_after), title)
                folded = re.findall(r'\.\.\.and (\d+) more %s like "%s", at ' % (like, re.escape(title)), unwrapped)
                self.assertEqual(said + sum(map(int, folded)), titles.count(title), title)


class ChooseMode(unittest.TestCase):
    """play --choose-mode with no window to ask in: the console asks, and
    with no console either the map's first mode is played."""

    class Typed(io.StringIO):
        tty = True

        def isatty(self):
            return self.tty

    def ask(self, typed, tty=True):
        stdin = self.Typed(typed)
        stdin.tty = tty
        no_tk = types.ModuleType("tkinter")

        def no_window(*args, **kwargs):
            raise RuntimeError("no display")
        no_tk.Tk = no_window
        with mock.patch.dict(sys.modules, {"tkinter": no_tk}), mock.patch.object(sys, "stdin", stdin), \
                contextlib.redirect_stdout(io.StringIO()) as out:
            return pm.choose_mode("a_yard", ["tdm", "ffa"]), out.getvalue()

    def test_console(self):
        self.assertEqual(self.ask("\n")[0], "tdm")              # Enter: the map's first mode
        self.assertEqual(self.ask("2\n")[0], "ffa")
        chosen, out = self.ask("3\n")
        self.assertEqual(chosen, "sd")                          # offered, marked as not set up
        self.assertIn("Search and Destroy (this map is not set up for it)", out)
        self.assertIsNone(self.ask("x\n")[0])                   # nothing started
        chosen, out = self.ask("", tty=False)
        self.assertEqual(chosen, "tdm")
        self.assertIn("playing Team Deathmatch", out)


class Play(unittest.TestCase):
    """play on the dedicated server: the map built, checked and loaded, with
    S&D's practice settings, and its copies taken away afterwards."""

    @needs_editor
    def test_play_on_the_dedicated_server(self):
        game = find_game()
        if not game:
            self.skipTest("no built dedicated server in this repo (set PEACE_TEST_GAME to a game folder)")
        home = TMP / "play home"
        env = dict(ENV, PEACE_GAME=str(game), PEACE_HOMEPATH=str(home))
        status, out = run("new", "play_yard", "--modes", "sd,tdm,ffa", "--size", "small")
        self.assertEqual(status, 0, out)
        log = COPY / "mapping" / ".play" / "last-game.log"
        for mode, menu in (("sd", "Search and Destroy"), ("tdm", "Team Deathmatch"), ("ffa", "Free For All")):
            with self.subTest(mode=mode):
                status, out = run("play", "play_yard", "--mode", mode, "--dedicated", "--seconds", "5", env=env)
                self.assertEqual(status, 0, out)
                self.assertRegex(out, r"In play_yard \(%s\) [\d.]+ s after play started" % menu)
                self.assertNotIn("Traceback", out)
                game_said = log.read_text(encoding="utf-8", errors="replace")
                self.assertRegex(game_said, r"%s\^7 entered the game" % pm.DUMMY_NAME)   # the training dummy
                self.assertEqual("+set g_sndPractice 1" in game_said.splitlines()[0], mode == "sd")
                self.assertFalse((home / "baseq3" / "maps" / "play_yard.bsp").exists())
        # a file name with a space plays under a tidy name
        folder = TMP / "play maps"
        folder.mkdir(exist_ok=True)
        shutil.copy2(str(COPY / "mapping" / "maps" / "play_yard.map"), str(folder / "Play Yard.map"))
        status, out = run("play", folder / "Play Yard.map", "--dedicated", "--seconds", "5", env=env)
        self.assertEqual(status, 0, out)
        self.assertIn("In play_yard (Search and Destroy)", out)
        self.assertFalse((home / "baseq3" / "maps" / "play_yard.bsp").exists())


if __name__ == "__main__":
    unittest.main()
