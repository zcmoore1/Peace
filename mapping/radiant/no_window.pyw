"""Starts the map tool for Radiant's Build menu with no console window.

On Windows, Radiant starts every monitored Build menu line in a console of
its own: radiant/watchbsp.cpp (CWatchBSP::DoEBeginStep) calls Q_Exec with
bCreateConsole, which libs/commandlib.cpp turns into CREATE_NEW_CONSOLE. So
python.exe would put a console window on the screen for every build and keep
it there while the game runs. pythonw.exe is a window program, which gets no
console from that, and it runs this file; this file starts python.exe on the
map tool with CREATE_NO_WINDOW, a console that has no window. Everything the
tool starts in turn (the map compiler, the map checker, Visual Studio's tools
when it builds the checker) shares that console, so the game's own window is
the only one that opens. The tool sends all it says to Radiant (--connect),
so nothing is lost; its own output goes nowhere.

With build monitoring turned off in Radiant's preferences there is no
--connect, and the tool runs in a console window of its own, as it always
did. Away from Windows this file only hands over to the tool.

    pythonw no_window.pyw PYTHON PEACEMAP ARGUMENTS...

mapping/tools/peacemap.py writes this line into the Build menu
(render_build_menu) when pythonw.exe is beside the python.exe that runs it.
Standard library only.
"""

import os
import subprocess
import sys

CREATE_NO_WINDOW = 0x08000000           # winbase.h; subprocess has it from Python 3.7


def tool_command(argv):
    """The map tool's command line, from this file's arguments."""
    if len(argv) < 2:
        raise SystemExit("usage: no_window.pyw PYTHON PEACEMAP ARGUMENTS...")
    return [argv[0], "-u", argv[1]] + list(argv[2:])


def main(argv):
    cmd = tool_command(argv)
    try:
        if os.name != "nt":
            os.execvp(cmd[0], cmd)
        if "--connect" not in cmd[3:]:
            return subprocess.call(cmd)
        # no input: a question the tool would ask in a console could never be
        # answered (it asks in a window, or takes the first answer, without one)
        return subprocess.call(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                               stderr=subprocess.DEVNULL, creationflags=CREATE_NO_WINDOW)
    except OSError as e:
        if sys.stderr:
            sys.stderr.write("Could not start the map tool with %s: %s. Start Radiant with the map tool "
                             "again (peace edit) so its Build menu names this computer's Python.\n"
                             % (cmd[0], e.strerror or e))
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
