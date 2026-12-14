#!/usr/bin/env python3
"""What the map tool tells the mapper: its message catalogue
(mapping/tools/peacemap_messages.py), the problems it finds in plain words,
where they go (the console, Radiant's build window, NAME.problems.json),
leaks, and faults of the tool itself.

    python3 mapping/tests/test_messages.py [-v] [-k PATTERN]
    (Windows: py -3 mapping\\tests\\test_messages.py)

  the catalogue: every message complete, its title unique, no internal word
  (stage, lint, rules, physics, navgraph, q3map2, BSP, ...) or code name in
  it; every id the tool uses is in it and every id in it is used; the
  troubleshooting page it prints, and every troubleshooting entry in
  mapping/README.md naming a title the catalogue has;
  a problem as the console's paragraph, as Radiant's frames (a click
  selects the entity or brush, a point is marked, a leak's line is drawn at
  once, only the last line ends the build) and in the problems file;
  every message the map checker (mapping/check/*.c) can print about a map
  read as the catalogue's, in plain words; what the game's output says;
  a leak's line, the gap it comes in through, its picture;
  a fault of the tool: one plain line and the details in a log, from the
  command line and from the window's helpers;
  a new check added to the list check runs (the mantle check's place);
  check on a broken map and a leaking one, end to end, when this repo has
  the editor's map compiler and the map checker (skipped otherwise).

Standard library only; the end-to-end part takes a few seconds, the rest
well under one. Temporary files go in a folder whose path has spaces.
"""

import ast
import contextlib
import io
import json
import os
import re
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
REPO = HERE.parent.parent
TOOLS = REPO / "mapping" / "tools"
CHECKER_SOURCES = sorted((REPO / "mapping" / "check").glob("*.c"))
README = REPO / "mapping" / "README.md"
sys.path.insert(0, str(TOOLS))

import peacemap_messages as messages  # noqa: E402
import peacemap as pm  # noqa: E402

# An internal word as a word of its own; a file's extension (".bsp") is a name, not a word
INTERNAL = re.compile(r"(?i)(?<![.\w])(%s)\b" % "|".join(re.escape(w) for w in messages.INTERNAL_WORDS))
# A name from the code: a source file, a C identifier with an underscore in
# it, or a CamelCase function name
CODE_NAME = re.compile(r"\b\w+\.(?:c|h|cpp)\b|\b[A-Z][A-Za-z0-9]*_[A-Za-z0-9_]+\b|\b[A-Z][a-z]+[A-Z]\w*\b|"
                       r"\bG_Error\b|\\\"")

TMP = None


def setUpModule():
    global TMP
    TMP = tempfile.TemporaryDirectory(prefix="peace message tests ")


def tearDownModule():
    TMP.cleanup()


def scratch(name):
    """A new empty folder in the module's temporary folder."""
    d = Path(TMP.name) / name
    d.mkdir(parents=True, exist_ok=False)
    return d


def plain(test, text, what):
    """Fails when text has an internal word or a code name in it."""
    test.assertFalse(INTERNAL.findall(text), "%s has an internal word: %s" % (what, text))
    test.assertFalse(CODE_NAME.findall(text), "%s names the code: %s" % (what, text))
    test.assertNotIn("Traceback", text, what)


@contextlib.contextmanager
def quiet():
    """Captures what the tool prints: (stdout, stderr) as StringIOs."""
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        yield out, err


@contextlib.contextmanager
def fresh_report():
    """The tool's report and console counts as a new run has them."""
    with mock.patch.object(pm, "REPORT", pm.Report()), mock.patch.object(pm, "OUT", pm.Output()):
        yield


# ---------------------------------------------------------------------------
# The catalogue
# ---------------------------------------------------------------------------

def string_constants(path, skip_catalogue=False):
    """Every string constant in a Python file; skip_catalogue: not the ids
    the catalogue's own _m(...) calls define."""
    tree = ast.parse(Path(path).read_text(encoding="utf-8"))
    skip = set()
    if skip_catalogue:
        for node in ast.walk(tree):
            if isinstance(node, ast.Call) and getattr(node.func, "id", None) == "_m" and node.args:
                skip.add(id(node.args[0]))
    return {n.value for n in ast.walk(tree)
            if isinstance(n, ast.Constant) and isinstance(n.value, str) and id(n) not in skip}


def ids_the_code_uses(path):
    """The catalogue ids a file passes to report(), Problem() or a findings'
    add(): a string, or either string of an if-else, as the first argument."""
    tree = ast.parse(Path(path).read_text(encoding="utf-8"))
    used = set()

    def strings(node):
        if isinstance(node, ast.Constant) and isinstance(node.value, str):
            return [node.value]
        if isinstance(node, ast.IfExp):
            return strings(node.body) + strings(node.orelse)
        return []
    for node in ast.walk(tree):
        if not isinstance(node, ast.Call) or not node.args:
            continue
        name = getattr(node.func, "id", None) or getattr(node.func, "attr", None)
        if name in ("report", "Problem") or (name == "add" and isinstance(node.func, ast.Attribute)):
            for s in strings(node.args[0]):
                if re.match(r"^[a-z][a-z0-9]*(-[a-z0-9]+)*$", s):
                    used.add((s, node.lineno))
    return used


class Catalogue(unittest.TestCase):

    def test_every_message_is_complete(self):
        self.assertGreater(len(messages.CATALOGUE), 50)
        for m in messages.CATALOGUE.values():
            with self.subTest(m.id):
                self.assertRegex(m.id, r"^[a-z][a-z0-9]*(-[a-z0-9]+)*$")
                self.assertIn(m.severity, messages.SEVERITIES)
                self.assertTrue(m.title and m.what.strip() and m.fix.strip())
                # a title is one line that never changes: no fields in it
                self.assertNotIn("{", m.title)
                self.assertNotIn("\n", m.title)
                self.assertLessEqual(len(m.title), 72)
                self.assertTrue(m.title[0].isupper(), m.title)
                self.assertFalse(m.title.endswith("."), m.title)
                # every field is a plain name the code can pass
                for text in (m.what, m.fix):
                    for _, field, spec, conv in messages._FORMATTER.parse(text):
                        if field is not None:
                            self.assertRegex(field, r"^[a-z_]+$", "%s: {%s}" % (m.id, field))

    def test_titles_are_unique(self):
        titles = [m.title for m in messages.CATALOGUE.values()]
        self.assertEqual(sorted(t for t in set(titles) if titles.count(t) > 1), [])

    def test_a_message_twice_is_refused(self):
        with self.assertRaises(ValueError):
            messages._m("leak", "problem", "Again", "what", "fix")
        with self.assertRaises(ValueError):
            messages._m("a-new-one", "warning", "Title", "what", "fix")
        self.assertNotIn("a-new-one", messages.CATALOGUE)

    def test_plain_words(self):
        for m in messages.CATALOGUE.values():
            for part, text in (("title", m.title), ("what", m.what), ("fix", m.fix)):
                with self.subTest(m.id, part=part):
                    plain(self, text, "%s's %s" % (m.id, part))

    def test_every_id_the_tool_uses_is_in_the_catalogue(self):
        used = set()
        for path in sorted(TOOLS.glob("*.py")):
            used |= {(s, path.name, line) for s, line in ids_the_code_uses(path)}
        for _, id, _ in pm.CHECKER_MESSAGES + pm.LOG_PROBLEMS:
            used.add((id, "peacemap.py", 0))
        self.assertGreater(len(used), 50)
        missing = sorted("%s (%s:%d)" % u for u in used if u[0] not in messages.CATALOGUE)
        self.assertEqual(missing, [], "add these to peacemap_messages.py")

    def test_every_id_in_the_catalogue_is_used(self):
        """So every message the catalogue (and the troubleshooting page made
        from it) documents is one the tool can say."""
        constants = set()
        for path in sorted(TOOLS.glob("*.py")):
            constants |= string_constants(path, skip_catalogue=path.name == "peacemap_messages.py")
        unused = sorted(i for i in messages.CATALOGUE if i not in constants)
        self.assertEqual(unused, [], "nothing says these: use them or take them out")

    def test_fill(self):
        self.assertEqual(messages.fill("{a} and {b}", {"a": 1}), "1 and ?")
        self.assertEqual(messages.fill("no fields", {}), "no fields")
        self.assertEqual(messages.fill("{broken", {}), "{broken")
        for m in messages.CATALOGUE.values():
            with self.subTest(m.id):
                title, what, fix = pm.Problem(m.id).texts()
                self.assertEqual(title, m.title)
                self.assertNotIn("{", what + fix)

    def test_troubleshooting_page(self):
        page = messages.troubleshooting_markdown()
        listed = [m for m in messages.CATALOGUE.values() if m.what.strip() != "{detail}"]
        self.assertGreater(len(listed), 50)
        for m in listed:
            self.assertIn("### %s\n" % m.title, page)
            self.assertIn("`%s`" % m.id, page)
        self.assertNotIn("{", page)
        wrapped = "# Map tool\n\n## Troubleshooting\n\n" + page + "\n## Something else\n\n### Not an entry\n"
        self.assertEqual(messages.documented_titles(wrapped), [m.title for m in listed])

    def test_documented_titles(self):
        md = ("# Peace maps\n### Not inside\n## Troubleshooting\n\nText.\n\n### The map leaks\n\n"
              "#### A detail\n### `A bomb site cannot be planted.`\n## Next part\n### Outside again\n")
        self.assertEqual(messages.documented_titles(md), ["The map leaks", "A bomb site cannot be planted"])
        self.assertEqual(messages.documented_titles("# Nothing here\n"), [])

    def test_readme_names_only_titles_the_tool_has(self):
        """Every troubleshooting entry in mapping/README.md is a message the
        tool can show (none yet is fine)."""
        titles = {m.title for m in messages.CATALOGUE.values()}
        documented = messages.documented_titles(README.read_text(encoding="utf-8")) if README.is_file() else []
        self.assertEqual([t for t in documented if t not in titles], [],
                         "README troubleshooting entries whose title is not a message's title")

    def test_the_page_prints(self):
        r = subprocess.run([sys.executable, str(TOOLS / "peacemap_messages.py")], stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=60)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertIn("### The map leaks", r.stdout.decode("utf-8"))


# ---------------------------------------------------------------------------
# A problem: the paragraph, the problems file
# ---------------------------------------------------------------------------

class ProblemModel(unittest.TestCase):

    def test_paragraph(self):
        p = pm.Problem("site-cannot-plant", pm.Where(entity=9, classname="peace_bombsite", point=(512, -256, 40),
                                                     modes=["sd"], label="bomb site B"),
                       site="B", detail="Nothing sees it.", fix="Move it.")
        text = p.paragraph({"name": "a yard"})
        lines = text.splitlines()
        self.assertEqual(lines[0], "PROBLEM: A bomb site cannot be planted")
        self.assertEqual(lines[1], "  Where: bomb site B (entity 9) at x 512, y -256, z 40, in Search and Destroy")
        self.assertTrue(any(line.startswith("  To fix it: ") for line in lines))
        self.assertTrue(all(len(line) <= 100 for line in lines))
        self.assertEqual(pm.Problem("retail-item").paragraph().splitlines()[0],
                         "NOTE: An item is drawn with retail art")
        head, details = p.radiant_lines({"name": "a yard"})
        self.assertEqual(head, "PROBLEM: A bomb site cannot be planted - bomb site B (entity 9) at x 512, y -256, "
                               "z 40, in Search and Destroy")
        self.assertTrue(details[-1].startswith("  To fix it: "))

    def test_where(self):
        W = pm.Where
        self.assertEqual(W().describe(), "the whole map")
        self.assertEqual(W(point=(1, 2.25, -3)).describe(), "at x 1, y 2.2, z -3")
        self.assertEqual(W(entity=0, brushes=[7]).describe(), "brush 7 of the world")
        self.assertEqual(W(entity=4, classname="func_group", brushes=list(range(9))).describe(),
                         "brushes 0, 1, 2, 3, 4, 5 and 3 more of func_group 4")
        self.assertEqual(W(entity=3, classname="team_CTF_redplayer", modes=["ffa", "sd"]).describe(),
                         "attackers' spawn (entity 3), in Search and Destroy and Free For All")
        self.assertEqual(W(text="the map a b.map").describe(), "the map a b.map")
        # what a click in Radiant selects: the entity, or a brush of the world
        self.assertEqual(W(entity=3).select(), (3, 0))
        self.assertEqual(W(entity=0, brushes=[7]).select(), (0, 7))
        self.assertEqual(W(entity=5, brushes=[2, 4]).select(), (5, 2))
        self.assertIsNone(W(entity=0).select())
        self.assertIsNone(W(point=(0, 0, 0)).select())
        self.assertIsNone(W(entity=3, radiant=False).select())
        j = W(entity=3, classname="team_CTF_redplayer", point=(1, 2, 3)).to_json()
        self.assertEqual(j, {"text": "attackers' spawn (entity 3) at x 1, y 2, z 3", "entity": 3, "brush": None,
                             "brushes": [], "point": [1, 2, 3], "classname": "team_CTF_redplayer", "modes": [],
                             "radiant_numbers": True})

    def test_an_id_not_in_the_catalogue_is_still_said_plainly(self):
        p = pm.Problem("no-such-message", detail="Something is odd.", fix="Look at it.")
        self.assertEqual(p.severity, "problem")
        self.assertIn("Something is odd.", p.paragraph())

    def test_problems_file(self):
        d = scratch("problems file")
        mapfile = d / "my yard.map"
        path = messages.problems_path(mapfile)
        self.assertEqual(path, d / "my yard.problems.json")
        # a map among the game's own files has its file with the examples
        self.assertEqual(messages.problems_path(pm.ASSETS / "maps" / "x.map", pm.ASSETS, pm.SOURCE_MAPS),
                         pm.SOURCE_MAPS / "x.problems.json")
        self.assertIsNone(messages.load_problems(mapfile))
        data = {"version": messages.PROBLEMS_VERSION, "problems": [pm.Problem("leak").to_json()]}
        messages.write_problems(path, data)
        self.assertEqual(messages.load_problems(mapfile), data)
        self.assertEqual(messages.load_problems(path), data)
        self.assertEqual([p.name for p in d.iterdir()], ["my yard.problems.json"])     # no .tmp left
        path.write_text("{not json", encoding="utf-8")
        self.assertIsNone(messages.load_problems(mapfile))
        path.write_text("[1, 2]", encoding="utf-8")
        self.assertIsNone(messages.load_problems(mapfile))

    def test_a_command_writes_the_problems_file(self):
        d = scratch("report")
        mapfile = d / "a yard.map"
        mapfile.write_text("{\n\"classname\" \"worldspawn\"\n}\n", encoding="utf-8")
        with fresh_report(), quiet() as (out, _):
            pm.REPORT.begin(mapfile, "check")
            pm.REPORT.modes = ["sd"]
            pm.report("retail-item", pm.Where(entity=3, classname="weapon_railgun", point=(0, 0, 24)),
                      model="models/x.md3")
            pm.conclude("Checked a yard: no problems (1 note).")
            written = pm.REPORT.finish(0)
        self.assertIn("NOTE: An item is drawn with retail art", out.getvalue())
        data = messages.load_problems(mapfile)
        self.assertEqual(written, d / "a yard.problems.json")
        self.assertEqual((data["name"], data["command"], data["result"], data["modes"]),
                         ("a yard", "check", "notes", ["sd"]))
        self.assertEqual(data["summary"], "Checked a yard: no problems (1 note).")
        self.assertEqual(data["problems"][0]["id"], "retail-item")
        self.assertEqual(data["problems"][0]["where"]["entity"], 3)
        for status, result in ((1, "problems"), (2, "could not")):
            with fresh_report(), quiet():
                pm.REPORT.begin(mapfile, "build")
                pm.REPORT.finish(status)
            self.assertEqual(messages.load_problems(mapfile)["result"], result)
        with fresh_report(), quiet():
            pm.REPORT.begin(mapfile, "build")
            pm.REPORT.finish(0)
        self.assertEqual(messages.load_problems(mapfile)["result"], "fine")
        self.assertEqual(messages.load_problems(mapfile)["kind"], "problems")

    def test_the_balance_review_has_a_file_of_its_own(self):
        """The review is optional and stops nothing: what it finds never
        stands in the map's list of problems."""
        d = scratch("review")
        mapfile = d / "a yard.map"
        mapfile.write_text("{\n\"classname\" \"worldspawn\"\n}\n", encoding="utf-8")
        with fresh_report(), quiet():
            pm.REPORT.begin(mapfile, "check")
            pm.conclude("Checked a yard: no problems.")
            pm.REPORT.finish(0)
        problems = (d / "a yard.problems.json").read_bytes()
        for command in pm.REVIEW_COMMANDS:
            with fresh_report(), quiet():
                pm.REPORT.begin(mapfile, command)
                pm.report("spawns-see-each-other", pm.Where(entity=3, classname="team_CTF_redplayer"),
                          detail="They see each other.", fix="Block the line.")
                written = pm.REPORT.finish(0)              # the review ends with 0 whatever it found
            self.assertEqual(written, d / "a yard.review.json")
            data = messages.load_problems(mapfile, "review")
            self.assertEqual((data["kind"], data["command"], data["result"]), ("review", command, "problems"))
            self.assertEqual([p["id"] for p in data["problems"]], ["spawns-see-each-other"])
            self.assertEqual(messages.load_problems(d / "a yard.review.json"), data)
        self.assertEqual((d / "a yard.problems.json").read_bytes(), problems)       # left alone
        self.assertEqual(messages.load_problems(mapfile)["command"], "check")
        self.assertEqual(messages.problems_path(mapfile, kind="review"), d / "a yard.review.json")
        self.assertEqual(messages.problems_path(pm.ASSETS / "maps" / "x.map", pm.ASSETS, pm.SOURCE_MAPS, "review"),
                         pm.SOURCE_MAPS / "x.review.json")


class Console(unittest.TestCase):
    """The same problem many times over (an open room where every attackers'
    spawn sees every defenders' spawn) is not a page of the same words."""

    def spawns(self, n, verbose=False):
        mon = Monitor()
        with fresh_report(), quiet() as (out, _):
            if verbose:
                pm.OUT.fold_after = None
            pm.OUT.link = pm.RadiantLink(mon.address)
            for i in range(n):
                pm.report("spawn-in-solid", pm.Where(entity=3 + i % 4, classname="team_CTF_redplayer",
                                                     point=(0, 0, 24)))
            pm.report("no-sites")
            pm.conclude("Checked a yard: %d problems." % (n + 1), 3)
            pm.OUT.close(1, "check")
        return out.getvalue(), mon.stream()

    def test_repeats_are_folded(self):
        out, root = self.spawns(9)
        title = messages.CATALOGUE["spawn-in-solid"].title
        self.assertEqual(out.count("PROBLEM: %s\n" % title), pm.Output.fold_after)
        self.assertEqual(out.count("PROBLEM: The map has no bomb sites\n"), 1)
        fold = re.search(r"^\.\.\.and (\d+) more problems like \"(.*?)\", at (.*?)\. Radiant's build list and the "
                         r"tool's window show each one in full\.$", out.replace("\n    ", " "), re.M)
        self.assertIsNotNone(fold, out)
        self.assertEqual(fold.group(1), str(9 - pm.Output.fold_after))
        self.assertEqual(fold.group(2), title)
        # each place once, never split over two lines
        self.assertEqual(fold.group(3), "attackers' spawn (entity 6), attackers' spawn (entity 3), attackers' "
                                        "spawn (entity 4), attackers' spawn (entity 5)")
        self.assertNotRegex(out, r"\(entity\n")
        # said before the next ordinary line, and everything else as before
        self.assertLess(out.index("...and "), out.index("Checked a yard: 10 problems."))
        plain(self, out, "the console")
        # Radiant's list still has every one, each selecting its spawn
        self.assertEqual(sorted(b.text for b in root.iter("brush")),
                         sorted("%d 0" % (3 + i % 4) for i in range(9)))

    def test_a_few_are_never_folded(self):
        out, _ = self.spawns(pm.Output.fold_after)
        self.assertNotIn("...and ", out)

    def test_verbose_shows_every_one(self):
        out, _ = self.spawns(9, verbose=True)
        self.assertEqual(out.count("PROBLEM: A spawn is inside a wall or the floor\n"), 9)
        self.assertNotIn("...and ", out)

    def test_every_run_folds_on_its_own(self):
        """ci checks one example after another: a run's count starts at 0."""
        with fresh_report(), quiet() as (out, _):
            for name in ("one", "two"):
                pm.REPORT.begin(Path(TMP.name) / ("%s.map" % name), "check")
                for _ in range(pm.Output.fold_after):
                    pm.report("no-sites")
        self.assertEqual(out.getvalue().count("PROBLEM: The map has no bomb sites\n"), 2 * pm.Output.fold_after)
        self.assertNotIn("...and ", out.getvalue())


# ---------------------------------------------------------------------------
# Radiant's build window
# ---------------------------------------------------------------------------

class Monitor:
    """A stand-in for Radiant's build monitor: takes one connection and
    keeps every frame (an int32 little-endian length, then the payload)."""

    def __init__(self):
        self.server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.address = "127.0.0.1:%d" % self.server.getsockname()[1]
        self.data = b""
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        self.server.settimeout(120)
        try:
            conn, _ = self.server.accept()
        except OSError:
            return
        with conn:
            while True:
                chunk = conn.recv(65536)
                if not chunk:
                    break
                self.data += chunk
        self.server.close()

    def frames(self):
        self.thread.join(120)
        out, data = [], self.data
        while data:
            n = struct.unpack_from("<i", data)[0]
            out.append(data[4:4 + n])
            data = data[4 + n:]
        return out

    def stream(self):
        """The whole XML stream, closed so it parses (Radiant's never is)."""
        frames = self.frames()
        for f in frames:
            assert len(f) <= pm.MAX_FRAME, len(f)
        text = b"".join(frames).decode("utf-8")
        assert text.startswith(pm.RadiantLink.HEADER.decode("ascii")), text[:80]
        return ET.fromstring(text + "</q3map_feedback>")


def messages_at_level(root, level):
    return [m for m in root.iter("message") if m.get("level") == str(level)]


class Radiant(unittest.TestCase):

    def test_frames(self):
        mon = Monitor()
        with fresh_report(), quiet():
            pm.OUT.link = pm.RadiantLink(mon.address)
            pm.say("Checking a yard ...")
            pm.report("spawn-in-solid", pm.Where(entity=3, classname="team_CTF_redplayer", point=(520, 0, 24)))
            pm.report("texture-missing", pm.Where(entity=0, brushes=[7]), texture="peace_dev/nope")
            pm.report("spawns-see-each-other", pm.Where(point=(100, 200, 64)), detail="They see.", fix="Wall.")
            pm.report("no-menu-entry", pm.Where(text="the map a yard.map"), name="a yard")
            pm.report("leak", pm.Where(entity=19, classname="info_player_intermission", point=(0, 0, 208)),
                      line=[(536, -392, 128), (520, -390, 128), (0, 0, 208)])
            pm.say("Checked a yard: 4 problems and 1 note.", 3)
            pm.OUT.close(1, "check")
        root = mon.stream()
        selects = [(s.text.strip(), s.find("brush").text) for s in root.iter("select")]
        self.assertEqual([b for _, b in selects], ["3 0", "0 7", "19 0"])
        self.assertTrue(selects[0][0].startswith("PROBLEM: A spawn is inside a wall or the floor - attackers' "
                                                 "spawn (entity 3)"))
        points = [(p.text.strip(), p.find("point").text) for p in root.iter("pointmsg")]
        self.assertEqual(len(points), 1)
        self.assertTrue(points[0][0].startswith("PROBLEM: Players can see each other as they spawn"))
        self.assertEqual(points[0][1].split(), ["100", "200", "64"])
        # the leak's line is drawn at once: a polyline inside a message, as q3map2 sends it
        lines = [(m, m.find("polyline")) for m in root.iter("message") if m.find("polyline") is not None]
        self.assertEqual(len(lines), 1)
        self.assertNotEqual(lines[0][0].get("level"), "3")
        self.assertEqual([[float(v) for v in p.text.split()] for p in lines[0][1].iter("point")],
                         [[536, -392, 128], [520, -390, 128], [0, 0, 208]])
        texts = [(m.text or "").strip() for m in root.iter("message")]
        self.assertIn("PROBLEM: The map leaks - spectator view (entity 19) at x 0, y 0, z 208", texts)
        self.assertTrue(any(t.startswith("To fix it: ") for t in texts))
        self.assertIn("NOTE: The map has no menu entry - the map a yard.map", texts)
        # Radiant stops at the first level-3 message: only the run's last line is one
        last = messages_at_level(root, 3)
        self.assertEqual([(m.text or "").strip() for m in last], ["Checked a yard: 4 problems and 1 note."])
        self.assertIs(list(root.iter("message"))[-1], last[0])

    def test_a_long_line_is_cut_into_frames(self):
        mon = Monitor()
        with fresh_report(), quiet():
            pm.OUT.link = pm.RadiantLink(mon.address)
            pm.say("x" * 5000)
            pm.OUT.close(0, "check")
        root = mon.stream()
        self.assertEqual([(m.text or "").strip() for m in root.iter("message")], ["x" * 5000])
        self.assertEqual(messages_at_level(root, 3), [])

    def test_no_radiant_to_send_to(self):
        port = socket.socket()
        port.bind(("127.0.0.1", 0))
        address = "127.0.0.1:%d" % port.getsockname()[1]
        port.close()                          # nothing listens there now
        with self.assertRaises(pm.EnvError) as e:
            pm.RadiantLink(address)
        self.assertIn("Radiant's build window", str(e.exception))
        self.assertIn(" - run it again from Radiant's Build menu", str(e.exception))


# ---------------------------------------------------------------------------
# What the map checker says
# ---------------------------------------------------------------------------

def c_literals(src, i):
    """The C string literals that follow one another from src[i] (a format
    written over several lines), joined; and where they end."""
    parts = []
    while True:
        while i < len(src) and src[i] in " \t\r\n":
            i += 1
        if i >= len(src) or src[i] != '"':
            return "".join(parts), i
        j, s = i + 1, []
        while src[j] != '"':
            if src[j] == "\\":
                s.append({'"': '"', "'": "'", "\\": "\\", "n": "\n"}.get(src[j + 1], src[j + 1]))
                j += 2
                continue
            s.append(src[j])
            j += 1
        parts.append("".join(s))
        i = j + 1


def checker_formats():
    """Every Report( level, entity, mask, "format", ... ) of the map
    checker's sources: (file, level, format)."""
    found = []
    for path in CHECKER_SOURCES:
        src = path.read_text(encoding="utf-8", errors="replace")
        for m in re.finditer(r"\bReport\(\s*(MC_OK|MC_WARN|MC_ERROR)\s*,", src):
            i, depth, commas = m.end(), 0, 0
            while commas < 2:                 # past the entity and the mask
                c = src[i]
                depth += c in "(["
                depth -= c in ")]"
                commas += c == "," and depth == 0
                i += 1
            text, _ = c_literals(src, i)
            found.append((path.name, m.group(1), text))
    return found


def sample(fmt, s):
    """A format with its fields filled: numbers, the letter A, and s for
    every %s."""
    values = {"i": "3", "d": "3", "u": "3", "f": "1.5", "g": "1.5", "c": "A", "%": "%"}
    return re.sub(r"%[-+ 0#]*\d*(?:\.\d+)?([idufgsc%])", lambda m: s if m.group(1) == "s" else values[m.group(1)],
                  fmt)


# what a %s of the checker's stands for: a distance, a point, a side, a classname
S_VALUES = ["12.5", "1 2 3", "attackers", "team_CTF_redplayer"]


class CheckerWords(unittest.TestCase):

    def test_the_checker_sources_are_read(self):
        found = checker_formats()
        self.assertEqual({f for f, _, _ in found}, {p.name for p in CHECKER_SOURCES})
        self.assertGreater(len(found), 60)
        self.assertTrue(all(text for _, _, text in found), [f for f in found if not f[2]])

    def test_every_checker_message_is_the_catalogue_s(self):
        """Whatever the checker says about a map reaches the mapper as one of
        the catalogue's messages, in plain words."""
        for name, level, fmt in checker_formats():
            if level == "MC_OK":
                continue
            with self.subTest(fmt[:70], file=name):
                level = "ERROR" if level == "MC_ERROR" else "WARN"
                cls = "peace_bombsite" if "site %c" in fmt else "info_player_deathmatch"
                for s in S_VALUES:
                    made = pm.checker_problems(level, 5, cls, (1.0, 2.0, 3.0), ["sd"], sample(fmt, s), True)
                    if all(p.id not in ("checker-problem", "checker-note") for p in made):
                        break
                self.assertTrue(made)
                self.assertEqual([p.id for p in made if p.id in ("checker-problem", "checker-note")], [],
                                 "add the message to CHECKER_MESSAGES in peacemap.py")
                for p in made:
                    text = p.paragraph({"name": "a yard"})
                    plain(self, text, "the paragraph of %s" % p.id)
                    self.assertEqual(p.where.select(), (5, 0))

    def test_fine_lines_are_plain(self):
        """--verbose's lines about what is fine."""
        for name, level, fmt in checker_formats():
            if level == "MC_OK":
                for s in S_VALUES[:2]:
                    text = pm.sentence(pm.plain_checker_text(sample(fmt, s)))
                    self.assertFalse(INTERNAL.findall(text), text)
                    self.assertFalse(re.findall(r"\b\w+\.(?:c|h)\b|G_Error", text), text)

    def test_lines(self):
        out = ["mapcheck: something else it says",
               "ERROR 2 peace_bombsite (320 448 32): [sd] site B cannot be planted: nowhere within its radius "
               "64 can a player stand (a standing player's origin is 24 above the feet and must be within "
               "\"radius\" of the site origin, SND_Near g_snd.c:370-373) - put the origin 24 to 48 above the "
               "floor it marks, or raise \"radius\"",
               "WARN 31 info_null (0 0 40): [sd,ffa] ladder marker without an angle: give it \"angle\", the yaw "
               "that faces the ladder",
               "ERROR 0 worldspawn (0 0 0): [sd] no team_CTF_redplayer or team_CTF_blueplayer: in S&D the "
               "attackers and defenders spawn on the deathmatch spots instead (SelectCTFSpawnPoint, "
               "g_team.c:1018-1024), and there are none - place team_CTF_redplayer starts",
               "OK 3 team_CTF_redplayer (-192 -704 24): [sd] clear; the player stands where it is placed (x)"]
        found = pm.checker_findings(out)
        self.assertEqual([(f[0], f[1], f[2], f[4]) for f in found],
                         [("ERROR", 2, "peace_bombsite", ["sd"]), ("WARN", 31, "info_null", ["sd", "ffa"]),
                          ("ERROR", 0, "worldspawn", ["sd"]), ("OK", 3, "team_CTF_redplayer", ["sd"])])
        site = pm.checker_problems(*found[0], radiant=True)
        self.assertEqual([p.id for p in site], ["site-cannot-plant"])
        self.assertEqual(site[0].where.describe(), "bomb site B (entity 2) at x 320, y 448, z 32, in Search and "
                                                   "Destroy")
        self.assertEqual(site[0].where.select(), (2, 0))
        marker = pm.checker_problems(*found[1], radiant=True)
        self.assertEqual([p.id for p in marker], ["ladder-marker-no-angle"])
        self.assertTrue(marker[0].where.describe().startswith("ladder marker (entity 31)"))
        teams = pm.checker_problems(*found[2], radiant=True)
        self.assertEqual([(p.id, p.fields["team"]) for p in teams],
                         [("no-team-spawns", "attackers"), ("no-team-spawns", "defenders")])
        self.assertIsNone(teams[0].where.select())
        # numbers that are not Radiant's (no map file beside the built map) select nothing
        self.assertIsNone(pm.checker_problems(*found[0], radiant=False)[0].where.select())

    def test_a_message_the_table_does_not_know(self):
        made = pm.checker_problems("WARN", 4, "info_player_deathmatch", (0, 0, 0), [],
                                   "the BSP's worldspawn is odd (g_spawn.c:12) - recompile with q3map2", True)
        self.assertEqual([p.id for p in made], ["checker-note"])
        text = made[0].paragraph()
        self.assertIn("The built map's the world entity is odd.", text)
        self.assertIn("To fix it: Recompile with the compiler.", text)
        plain(self, text, "a message the table does not know")


# ---------------------------------------------------------------------------
# What the game says when it runs the map
# ---------------------------------------------------------------------------

class GameOutput(unittest.TestCase):

    def scan(self, lines, gt=None, dedicated=False):
        loaded = ["------- Game Initialization -------"] + lines + (["ClientBegin: 0", "ClientBegin: 1"]
                                                                    if dedicated else [])
        return pm.scan_log(loaded, "a_yard", pm.GT_SND if gt is None else gt, dedicated, log="/x/game.log")

    def test_lines(self):
        found = self.scan(["^1SND: invalid or duplicate bomb site 5",
                           "FinishSpawningItem: weapon_railgun startsolid at (128 0 24)",
                           "foo_bar doesn't have a spawn function",
                           "G_PickTarget: target door1 not found",
                           "WARNING: Entity used itself.",
                           "WARNING: something about sound",
                           "Received signal 15",
                           "ERROR: something stopped it"])
        self.assertEqual([p.id for p in found], ["game-removed-site", "game-removed-item", "unknown-entity",
                                                 "target-missing", "game-said", "game-stopped-map"])
        self.assertEqual(found[0].fields["number"], "5")
        self.assertEqual(found[1].fields["at"], "x 128, y 0, z 24")
        for p in found:
            self.assertEqual(p.where.describe(), "while the game ran a_yard")
            if "{log}" in p.message.what + p.message.fix:
                self.assertIn("/x/game.log", p.paragraph())

    def test_crashes_and_starts(self):
        self.assertEqual([p.id for p in self.scan(["Received signal 11"])], ["game-crashed"])
        self.assertEqual([p.id for p in pm.scan_log(["nothing"], "a_yard", pm.GT_SND, False)],
                         ["game-never-started"])
        self.assertEqual([p.id for p in pm.scan_log(["------- Game Initialization -------", "ClientBegin: 0"],
                                                    "a_yard", pm.GT_SND, True)], ["dummy-missing"])
        self.assertEqual(self.scan(["SND: map has no peace_bombsite"], gt=pm.GT_FFA), [])
        self.assertEqual([p.id for p in self.scan(["SND: map has no peace_bombsite"])], ["no-sites"])

    def test_no_window(self):
        with self.assertRaises(pm.EnvError) as e:
            self.scan(["SDL_Init( SDL_INIT_VIDEO ) FAILED: no screen"])
        self.assertIn(" - play the map from your own desktop", str(e.exception))


# ---------------------------------------------------------------------------
# Leaks
# ---------------------------------------------------------------------------

def room_text(walls, extra=()):
    """A 1024 x 1024 room 256 high (floor and ceiling, then the walls named:
    west, east, south, north), a spawn (entity 1) and a spectator view
    (entity 2) inside it, then the extra entities ((classname, origin))."""
    import mapgen
    boxes = {"floor": ((-528, -528, -16), (528, 528, 0)), "ceiling": ((-528, -528, 256), (528, 528, 272)),
             "west": ((-528, -528, 0), (-512, 528, 256)), "east": ((512, -528, 0), (528, 528, 256)),
             "south": ((-512, -528, 0), (512, -512, 256)), "north": ((-512, 512, 0), (512, 528, 256))}
    room = mapgen.Q3Map()
    for w in ["floor", "ceiling"] + list(walls):
        room.box(boxes[w][0], boxes[w][1], "common/caulk")
    room.entity("team_CTF_redplayer", (0, -256, 24))
    room.entity("info_player_intermission", (0, 0, 128))
    for classname, origin in extra:
        room.entity(classname, origin)
    return room.render(validate=False, caulk=False)


class Leaks(unittest.TestCase):

    def write(self, folder, walls, line):
        mapfile = folder / "leaky yard.map"
        mapfile.write_text(room_text(walls), encoding="utf-8")
        lin = folder / "leaky yard.lin"
        lin.write_text("".join("%g %g %g\n" % p for p in line), encoding="utf-8")
        return mapfile, lin

    def test_the_line_through_the_gap(self):
        d = scratch("leak east")
        # no east wall: the line comes in from outside on the east, to the spectator view
        mapfile, lin = self.write(d, ["west", "south", "north"], [(600, 40, 128), (520, 30, 128), (0, 0, 128)])
        leak = pm.Leak(lin, mapfile)
        self.assertEqual(leak.entity.num, 2)
        self.assertFalse(leak.outside)
        self.assertEqual(leak.side, "the right-hand side of the top view")
        self.assertAlmostEqual(leak.gap[0], 528)
        with fresh_report(), quiet():
            p = pm.leak_problem_from_line(lin, mapfile)
        self.assertEqual(p.id, "leak")
        self.assertEqual(p.where.select(), (2, 0))
        self.assertEqual(p.line, [(600, 40, 128), (520, 30, 128), (0, 0, 128)])
        picture = d / "leaky yard_leak.png"
        self.assertEqual(picture.read_bytes()[:8], b"\x89PNG\r\n\x1a\n")
        extra = p.to_json()["leak"]
        self.assertEqual(extra["line"], [[600, 40, 128], [520, 30, 128], [0, 0, 128]])
        self.assertEqual((extra["start"], extra["entity"], extra["outside"], extra["picture"]),
                         ([600, 40, 128], 2, False, str(picture)))
        self.assertEqual(extra["side"], "the right-hand side of the top view")
        text = p.paragraph()
        self.assertIn("the spectator view (entity 2)", text)
        self.assertIn("(at x 600, y 40, z 128)", " ".join(text.split()))
        self.assertIn("coming in through the right-hand side of the top view", " ".join(text.split()))
        self.assertIn(str(picture), " ".join(text.split()))
        plain(self, text.replace(str(picture), "PICTURE"), "the leak's paragraph")
        # sent in Radiant already (q3map2's own line): not drawn twice
        with fresh_report(), quiet():
            self.assertIsNone(pm.leak_problem_from_line(lin, mapfile, sent=True).line)
        # built again without the leak: the old picture and line go
        pm.clear_leak(mapfile)
        self.assertFalse(picture.exists() or lin.exists())

    def test_every_side(self):
        lo, hi = (-512, -512, 0), (512, 512, 256)
        for start, side in (((-600, 0, 100), "the left-hand side of the top view"),
                            ((600, 0, 100), "the right-hand side of the top view"),
                            ((0, -600, 100), "the bottom of the top view"),
                            ((0, 600, 100), "the top of the top view"),
                            ((0, 0, -100), "the floor, from underneath"),
                            ((0, 0, 400), "the ceiling or sky, from above")):
            t, axis, s = pm.box_entry(start, (0, 0, 100), lo, hi)
            self.assertEqual(pm.LEAK_SIDES[(axis, s)], side)
        self.assertIsNone(pm.box_entry((-600, 0, 100), (-700, 0, 100), lo, hi))
        self.assertEqual(pm.box_entry((0, 0, 100), (10, 0, 100), lo, hi)[1], None)      # starts inside

    def test_an_entity_outside_the_map(self):
        d = scratch("leak outside")
        mapfile = d / "outside.map"
        mapfile.write_text(room_text(["west", "east", "south", "north"], [("light", (900, 0, 128))]),
                           encoding="utf-8")
        lin = d / "outside.lin"
        lin.write_text("950 0 128\n900 0 128\n", encoding="utf-8")
        with fresh_report(), quiet():
            p = pm.leak_problem_from_line(lin, mapfile)
        self.assertEqual(p.id, "leak-entity-outside")
        self.assertEqual(p.where.select(), (3, 0))
        self.assertTrue(p.to_json()["leak"]["outside"])

    def test_no_line(self):
        d = scratch("leak no line")
        mapfile, lin = self.write(d, ["west"], [])
        with fresh_report(), quiet():
            p = pm.leak_problem_from_line(lin, mapfile)
        self.assertEqual(p.id, "leak-earlier")


# ---------------------------------------------------------------------------
# Faults of the tool itself
# ---------------------------------------------------------------------------

class Faults(unittest.TestCase):

    def fault(self, log, **kw):
        try:
            {}["no such key"]
        except KeyError:
            return messages.report_fault(log, "checked the map", ["peace", "check", "a yard"], **kw)

    def test_one_plain_line_and_the_details_in_the_log(self):
        log = scratch("fault") / "a folder" / "tool errors.log"
        line = self.fault(log)
        self.assertNotIn("\n", line)
        self.assertNotIn("Traceback", line)
        self.assertIn("while it checked the map (this is not a problem in your map)", line)
        self.assertTrue(line.endswith("The details are in %s." % log.resolve()), line)
        self.assertTrue(Path(str(log.resolve())).is_absolute())
        text = log.read_text(encoding="utf-8")
        self.assertIn("==== ", text)
        self.assertIn(": peace check a yard\n", text)
        self.assertIn("Traceback (most recent call last)", text)
        self.assertIn("KeyError: 'no such key'", text)
        self.fault(log)
        self.assertEqual(log.read_text(encoding="utf-8").count("==== "), 2)       # added to, never replaced

    def test_a_log_that_cannot_be_written(self):
        folder = scratch("fault folder")
        line = self.fault(folder)                 # a folder, not a file
        self.assertIn("Its details could not be saved in %s" % folder.resolve(), line)

    def test_run_safely(self):
        log = scratch("run safely") / "errors.log"
        self.assertEqual(messages.run_safely(log, "added two numbers", lambda a, b: a + b, 2, 3), (5, None))
        result, line = messages.run_safely(log, "read the problems", lambda: 1 / 0)
        self.assertIsNone(result)
        self.assertIn("while it read the problems", line)
        self.assertIn("ZeroDivisionError", log.read_text(encoding="utf-8"))

    def test_the_window_s_handler(self):
        """Tk calls root.report_callback_exception(type, value, traceback)
        for a fault in a button's or a timer's code."""
        log = scratch("window") / "errors.log"
        shown = []
        root = type("Root", (), {})()
        handler = messages.install_tk_handler(root, log, shown.append)
        self.assertIs(root.report_callback_exception, handler)
        try:
            raise RuntimeError("a button broke")
        except RuntimeError:
            info = sys.exc_info()
        root.report_callback_exception(*info)           # outside the except block, as Tk may call it
        self.assertEqual(len(shown), 1)
        self.assertIn("while it ran the window", shown[0])
        self.assertIn("RuntimeError: a button broke", log.read_text(encoding="utf-8"))

        def show_breaks(line):
            raise ValueError("the label is gone")
        messages.install_tk_handler(root, log, show_breaks)
        root.report_callback_exception(*info)          # goes no further than the log
        self.assertIn("ValueError: the label is gone", log.read_text(encoding="utf-8"))

    def run_main(self, exc):
        log = scratch("main %s" % type(exc).__name__) / "peacemap-error.log"

        def boom(args):
            raise exc
        with fresh_report(), mock.patch.object(pm, "cmd_check", boom), mock.patch.object(pm, "ERROR_LOG", log), \
                quiet() as (out, err):
            status = pm.main(["check", "a yard"])
        return status, out.getvalue(), err.getvalue(), log

    def test_a_fault_in_a_command(self):
        status, out, err, log = self.run_main(RuntimeError("the tool went wrong"))
        self.assertEqual(status, 2)
        self.assertEqual(out, "")
        self.assertEqual(err.count("\n"), 1)
        self.assertNotIn("Traceback", err)
        self.assertIn("The map tool hit a fault of its own while it was trying to check the map (this is not a "
                      "problem in your map). The details are in %s." % log.resolve(), err)
        self.assertIn("RuntimeError: the tool went wrong", log.read_text(encoding="utf-8"))

    def test_what_the_tool_could_not_do(self):
        status, out, err, log = self.run_main(pm.EnvError("there is no map a yard - check the name"))
        self.assertEqual(status, 2)
        self.assertEqual(err, "Could not check the map: There is no map a yard. Check the name.\n")
        self.assertFalse(log.exists())

    def test_ctrl_c(self):
        status, out, err, log = self.run_main(KeyboardInterrupt())
        self.assertEqual((status, err), (2, "Stopped (Ctrl+C).\n"))

    def test_a_pipe_that_closes(self):
        status, out, err, log = self.run_main(BrokenPipeError())
        self.assertEqual((status, out, err), (2, "", ""))
        self.assertFalse(log.exists())

    def test_a_fault_outside_a_command(self):
        """A fault before a command runs (reading the command line, the
        tool's start) is caught at the very top: entry()."""
        log = scratch("entry") / "peacemap-error.log"

        def broken_main(argv=None):
            raise AttributeError("the parser broke")
        with mock.patch.object(pm, "main", broken_main), mock.patch.object(pm, "ERROR_LOG", log), \
                quiet() as (out, err):
            status = pm.entry(["check", "a yard"])
        self.assertEqual((status, out.getvalue()), (2, ""))
        self.assertEqual(err.getvalue().count("\n"), 1)
        self.assertIn("The map tool hit a fault of its own while it was starting (this is not a problem in your "
                      "map). The details are in %s." % log.resolve(), err.getvalue())
        self.assertIn("AttributeError: the parser broke", log.read_text(encoding="utf-8"))

        def interrupted(argv=None):
            raise KeyboardInterrupt()
        with mock.patch.object(pm, "main", interrupted), quiet() as (out, err):
            self.assertEqual(pm.entry([]), 2)
        self.assertEqual(err.getvalue(), "Stopped (Ctrl+C).\n")
        with quiet() as (out, err):                       # a refused command line is argparse's own exit
            with self.assertRaises(SystemExit):
                pm.entry(["no-such-command"])

    def test_the_command_line_entry_is_entry(self):
        text = (TOOLS / "peacemap.py").read_text(encoding="utf-8")
        self.assertTrue(text.rstrip().endswith('if __name__ == "__main__":\n    sys.exit(entry())'), text[-200:])

    def test_a_damaged_copy_of_the_tool(self):
        """The catalogue module missing: one plain line, never a stack trace."""
        d = scratch("damaged copy")
        (d / "peacemap.py").write_bytes((TOOLS / "peacemap.py").read_bytes())
        r = subprocess.run([sys.executable, "-I", str(d / "peacemap.py"), "help"], stdout=subprocess.PIPE,
                           stderr=subprocess.PIPE, timeout=60)
        err = r.stderr.decode("utf-8", "replace")
        self.assertEqual(r.returncode, 2, err)
        self.assertNotIn("Traceback", err)
        self.assertIn("The map tool is incomplete: %s is missing or damaged." % (d / "peacemap_messages.py"), err)


class CommandLine(unittest.TestCase):
    """A command line the tool refuses: argparse's usage line, then one
    plain line; exit status 2."""

    def refused(self, *argv):
        with fresh_report(), quiet() as (out, err), self.assertRaises(SystemExit) as e:
            pm.main(list(argv))
        self.assertEqual(e.exception.code, 2)
        self.assertNotIn("error:", err.getvalue())
        return err.getvalue().rstrip("\n").splitlines()[-1]

    def test_refusals(self):
        self.assertEqual(self.refused("chek"), "peace: there is no command chek - the commands are setup, new, "
                                               "edit, build, play, check, add-to-game, remove-from-game, balance, "
                                               "window, help (peace help explains them)")
        self.assertEqual(self.refused("check", "a_yard", "--mode", "ctf"),
                         "peace check: --mode ctf is not one of its choices, which are sd (Search and Destroy), "
                         "tdm (Team Deathmatch), ffa (Free For All), all")
        self.assertEqual(self.refused("new", "x", "--size", "huge"),
                         "peace new: --size huge is not one of its choices, which are small, medium, large")
        self.assertEqual(self.refused("check"), "peace check: give the map's name, for example: peace check my_map")
        self.assertEqual(self.refused("new"), "peace new: give the new map a name, for example: peace new dust_yard")
        self.assertEqual(self.refused("build", "a_yard", "--bogus"),
                         "peace: the command does not take --bogus (peace help says what each command takes)")
        self.assertEqual(self.refused("check", "--mode"), "peace check: --mode needs a value after it")
        self.assertEqual(self.refused("compile", "a_yard", "--threads", "many"),
                         "peace compile: --threads takes a number, not many")


# ---------------------------------------------------------------------------
# The checks check runs: where a new one (the mantle check) goes
# ---------------------------------------------------------------------------

class Checks(unittest.TestCase):

    def test_the_list(self):
        self.assertEqual([name for name, _ in pm.CHECKS],
                         ["its textures, models and sounds", "its entities",
                          "its spawns, items, bomb sites and ladders"])
        self.assertTrue(all(callable(step) for _, step in pm.CHECKS))

    def test_a_check_added_to_the_list_is_run_and_counted(self):
        d = scratch("checks")
        mapfile = d / "a yard.map"
        mapfile.write_text(room_text(["west", "east", "south", "north"]), encoding="utf-8")
        ran = []

        def a_new_check(run):
            ran.append((run.path, run.gametypes))
            pm.report(severity, pm.Where(entity=1, classname="team_CTF_redplayer"), detail="New.", fix="Fix.")
        for severity, status in (("checker-problem", 1), ("checker-note", 0)):
            with fresh_report(), mock.patch.object(pm, "CHECKS", [("a new check", a_new_check)]), \
                    mock.patch.object(pm.CheckRun, "prepare", lambda run: None), quiet() as (out, _):
                self.assertEqual(pm.check(mapfile, "sd"), status)
                self.assertEqual(pm.REPORT.items[0].id, severity)
            self.assertIn("Checked a yard: %s." % ("1 problem" if status else "no problems (1 note)"),
                          out.getvalue())
        self.assertEqual(ran, [(mapfile, ["sd"])] * 2)


# ---------------------------------------------------------------------------
# End to end: check on a broken map and a leaking one
# ---------------------------------------------------------------------------

def tool_ready():
    """Why the end-to-end tests cannot run here, or None."""
    try:
        pm.resolve_q3map2()
    except pm.EnvError as e:
        return "no map compiler (%s): peacemap.py setup gets the editor" % e
    found, _ = pm.find_mapcheck()
    if not found:
        return "no map checker: peacemap.py setup builds it"
    return None


class WholeTool(unittest.TestCase):

    @classmethod
    def setUpClass(cls):
        why = tool_ready()
        if why:
            raise unittest.SkipTest(why)
        import mapgen
        cls.dir = scratch("whole tool")
        room = mapgen.build_room("Broken yard", ["sd"], "small")
        room.entities[1]["site"] = "5"                  # entity 2, site B: numbered 5
        room.entities[2]["origin"] = "520 -704 24"      # entity 3, an attackers' spawn: inside the east wall
        (cls.dir / "broken yard.map").write_text(room.render(validate=False, header=mapgen.ROOM_HEADER),
                                                 encoding="utf-8")
        room = mapgen.build_room("Leaky yard", ["sd"], "small")
        east = [b for b in room.world_brushes if getattr(b, "mins", (0,))[0] == 512 and b.maxs[0] == 528]
        assert len(east) == 1, "the east wall"
        room.world_brushes.remove(east[0])
        (cls.dir / "leaky yard.map").write_text(room.render(validate=False, header=mapgen.ROOM_HEADER),
                                                encoding="utf-8")

    def check(self, name):
        mon = Monitor()
        r = subprocess.run([sys.executable, str(TOOLS / "peacemap.py"), "check", name, "--connect", mon.address],
                           cwd=str(self.dir), stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=600)
        out = r.stdout.decode("utf-8", "replace") + r.stderr.decode("utf-8", "replace")
        self.assertNotIn("Traceback", out)
        data = messages.load_problems(self.dir / name)
        self.assertIsNotNone(data, out)
        return r.returncode, out, data, mon.stream()

    def paragraphs(self, out):
        return re.findall(r"^(?:PROBLEM|NOTE): .*?(?=\n\n|\Z)", out, re.M | re.S)

    def test_a_broken_map(self):
        status, out, data, root = self.check("broken yard.map")
        self.assertEqual(status, 1, out)
        self.assertEqual(len(self.paragraphs(out)), 3, out)
        for para in self.paragraphs(out):
            self.assertIn("\n  Where: ", para)
            self.assertIn("\n  To fix it: ", para)
            plain(self, para, "a paragraph of check")
        self.assertIn("Checked broken yard: 2 problems and 1 note.", out)
        self.assertEqual(data["result"], "problems")
        self.assertEqual(data["summary"], "Checked broken yard: 2 problems and 1 note.")
        found = {(p["id"], p["where"]["entity"]) for p in data["problems"]}
        self.assertLessEqual({("site-number-wrong", 2), ("spawn-in-solid", 3), ("no-menu-entry", 0)}, found)
        self.assertEqual({b.text for b in root.iter("brush")}, {"2 0", "3 0"})
        self.assertEqual([(m.text or "").strip() for m in messages_at_level(root, 3)],
                         ["Checked broken yard: 2 problems and 1 note."])

    def test_a_leaking_map(self):
        status, out, data, root = self.check("leaky yard.map")
        self.assertEqual(status, 1, out)
        leak = [p for p in data["problems"] if p["id"] == "leak"]
        self.assertEqual(len(leak), 1, out)
        line = leak[0]["leak"]
        self.assertGreaterEqual(len(line["line"]), 2)
        self.assertEqual(line["side"], "the right-hand side of the top view")
        self.assertEqual(line["entity"], leak[0]["where"]["entity"])
        self.assertTrue(Path(line["picture"]).is_file())
        self.assertTrue((self.dir / "leaky yard.lin").is_file())             # for Radiant's File, Pointfile
        drawn = [m for m in root.iter("message") if m.find("polyline") is not None]
        self.assertTrue(drawn, "the leak's line was not sent to Radiant")
        self.assertNotIn(drawn[0].get("level"), ("3",))
        self.assertIn("%d 0" % line["entity"], {b.text for b in root.iter("brush")})
        para = [p for p in self.paragraphs(out) if "The map leaks" in p][0]
        self.assertIn("Follow the red line from where it starts outside the map", " ".join(para.split()))


if __name__ == "__main__":
    unittest.main()
