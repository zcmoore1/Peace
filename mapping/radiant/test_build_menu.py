#!/usr/bin/env python3
"""Radiant's Build menu as the map tool writes it, run as Radiant runs it.

    python mapping/radiant/test_build_menu.py

- The menu has the five entries, in order, each one monitored command of the
  map tool ending in [connect], and Build and Play first: Build, Run recent
  build (F5) runs the first entry until another has run.
- An entry's line, filled in as Radiant fills it in (radiant/qe3.cpp
  build_init_variables) and started as Radiant starts a monitored line
  (libs/commandlib.cpp Q_Exec: /bin/sh -c through system(); CreateProcess
  with CREATE_NEW_CONSOLE on Windows), connects to a stand-in for Radiant's
  build monitor and sends it the tool's lines, from a folder with spaces.
- On Windows the line runs pythonw.exe and no_window.pyw, and neither the
  tool nor a program it starts has a console window (GetConsoleWindow),
  where python.exe started the same way has one.

Standard library only; exit status 0 when every check passes.
"""

import os
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import xml.etree.ElementTree as ET
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
sys.path.insert(0, str(TOOLS))
sys.dont_write_bytecode = True
import peacemap  # noqa: E402

WINDOWS = os.name == "nt"
CREATE_NEW_CONSOLE = 0x10
ENTRIES = [
    ("Build and Play", 'play "[MapFile]"'),
    ("Build and Play in another mode...", 'play "[MapFile]" --choose-mode'),
    ("Check", 'check "[MapFile]"'),
    ("Final build", 'build "[MapFile]" --final'),
    ("Balance review", 'balance "[MapFile]"'),
]
FAILED = []


def check(ok, what):
    print("%s %s" % ("ok  " if ok else "FAIL", what))
    if not ok:
        FAILED.append(what)


class Monitor:
    """Radiant's build monitor in miniature (radiant/watchbsp.cpp): listens,
    takes ONE connection and reads q3map2's frames (an int32 length, then
    the payload) until it closes."""

    def __init__(self):
        self.server = socket.socket()
        self.server.bind(("127.0.0.1", 0))
        self.server.listen(1)
        self.server.settimeout(60)
        self.address = "127.0.0.1:%d" % self.server.getsockname()[1]
        self.data = b""
        self.connected = False
        self.thread = threading.Thread(target=self.run, daemon=True)
        self.thread.start()

    def run(self):
        try:
            conn, _ = self.server.accept()
        except OSError:
            return
        self.connected = True
        with conn:
            while True:
                head = conn.recv(4, socket.MSG_WAITALL)
                if len(head) < 4:
                    break
                size = struct.unpack("<i", head)[0]
                body = b""
                while len(body) < size:
                    more = conn.recv(size - len(body))
                    if not more:
                        break
                    body += more
                self.data += body

    def wait(self):
        self.thread.join(90)
        self.server.close()
        return self.data.decode("utf-8", "replace")


def radiant_line(command, mapfile, address):
    """The line as Radiant builds it: vars first, then its own variables."""
    return (command.replace("[peacemap]", VARS["peacemap"])
            .replace("[connect]", " --connect %s" % address if address else "")
            .replace("[MapFile]", mapfile))


def run_as_radiant(line, cwd):
    if WINDOWS:
        # CreateProcess(NULL, line, ..., CREATE_NEW_CONSOLE | NORMAL_PRIORITY_CLASS)
        return subprocess.Popen(line, creationflags=CREATE_NEW_CONSOLE, cwd=cwd)
    return subprocess.Popen(["/bin/sh", "-c", line], cwd=cwd)


def test_entries(root):
    builds = [b for b in root if b.tag == "build"]
    names = [b.get("name") for b in builds]
    check(names == [n for n, _ in ENTRIES], "the menu's entries are the five, in order: %s" % names)
    for (name, tail), b in zip(ENTRIES, builds):
        cmds = [c.text for c in b.iter("command")]
        check(cmds == ["[peacemap] %s[connect]" % tail],
              "%s is one monitored command of the map tool: %s" % (name, cmds))
    check(builds and builds[0].get("name") == "Build and Play", "Build and Play is first (F5 runs it)")


def test_connects():
    """The Check entry with a map that is not there: the tool connects,
    says so in plain words on a level-3 line, and closes."""
    with tempfile.TemporaryDirectory(prefix="peace build menu ") as tmp:
        mapfile = (Path(tmp) / "no such map.map").as_posix()
        monitor = Monitor()
        line = radiant_line("[peacemap] %s[connect]" % dict(ENTRIES)["Check"], mapfile, monitor.address)
        p = run_as_radiant(line, tmp)
        try:
            p.wait(90)
        except subprocess.TimeoutExpired:
            p.kill()
        said = monitor.wait()
    check(monitor.connected, "the Check line connects to Radiant's build monitor")
    check(said.startswith('<?xml version="1.0"?><q3map_feedback'), "it opens q3map2's feedback stream")
    check('<message level="3">' in said and "no such map" in said,
          "it ends on a level-3 line naming the map: %r" % said[-200:])
    check("Traceback" not in said, "no stack trace")


PROBE = r'''
import ctypes, subprocess, sys
out = sys.argv[sys.argv.index("--out") + 1]
own = ctypes.windll.kernel32.GetConsoleWindow()
child = subprocess.run([sys.executable, "-c",
                        "import ctypes; print(ctypes.windll.kernel32.GetConsoleWindow())"],
                       stdout=subprocess.PIPE, universal_newlines=True).stdout.strip()
with open(out, "w") as f:
    f.write("%d %s" % (own, child))
'''


def test_no_window():
    """Windows: the line runs pythonw.exe and no_window.pyw; the tool's
    process and a program it starts have no console window."""
    python = os.path.abspath(sys.executable)
    pythonw = peacemap.windowless_python(python)
    check(pythonw is not None, "pythonw.exe is beside %s" % python)
    if not pythonw:
        return
    check(VARS["peacemap"].startswith('"%s" "%s"' % (pythonw, (HERE / "no_window.pyw").resolve())),
          "the Build menu runs pythonw.exe on no_window.pyw: %s" % VARS["peacemap"])
    with tempfile.TemporaryDirectory(prefix="peace console ") as tmp:
        probe = Path(tmp) / "probe.py"
        probe.write_text(PROBE, encoding="utf-8")
        results = {}
        for how, line in (
                ("python.exe as Radiant starts it",
                 '"%s" "%s" --out "%s"' % (python, probe, Path(tmp) / "plain.txt")),
                ("pythonw.exe on no_window.pyw as Radiant starts it",
                 '"%s" "%s" "%s" "%s" --connect 127.0.0.1:1 --out "%s"'
                 % (pythonw, HERE / "no_window.pyw", python, probe, Path(tmp) / "quiet.txt"))):
            p = run_as_radiant(line, tmp)
            p.wait(60)
            out = Path(tmp) / ("plain.txt" if how.startswith("python.exe") else "quiet.txt")
            results[how] = out.read_text().split() if out.is_file() else None
        plain = results["python.exe as Radiant starts it"]
        quiet = results["pythonw.exe on no_window.pyw as Radiant starts it"]
        check(plain is not None and plain[0] != "0",
              "python.exe started as Radiant starts it has a console window: %s" % plain)
        check(quiet is not None and quiet == ["0", "0"],
              "through no_window.pyw neither the tool nor a program it starts has one: %s" % quiet)


def main():
    global VARS
    text, var = peacemap.render_build_menu()
    root = ET.fromstring(text)
    VARS = {v.get("name"): "".join(v.itertext()) for v in root if v.tag == "var"}
    check(VARS.get("peacemap") == var, "[peacemap] is the command the tool reports")
    check(set(VARS) == {"peacemap", "connect"}, "the menu's variables are [peacemap] and [connect]")
    test_entries(root)
    test_connects()
    if WINDOWS:
        test_no_window()
    print("%d checks failed" % len(FAILED) if FAILED else "all checks passed")
    return 1 if FAILED else 0


VARS = {}
if __name__ == "__main__":
    sys.exit(main())
