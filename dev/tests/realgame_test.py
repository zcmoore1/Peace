#!/usr/bin/env python3
"""The real game, with no screen.

Every other test drives pieces of the game: Pmove, the client's input code,
the server's use step, a model of the clocks. This one starts the built client
itself (dev/tools/play_bind.py: xvfb and Mesa's software GL), hosts a map and
plays lines as a key would, then reads the game's own `peacedump` of every
command. It is here for what only the whole game has: the listen server's
frame, the loopback, the host's snapshots and the client's clock on them.

What it holds the game to, on your own host:

- the clock (MW2's CL_DriftTimeDelta on one snapshot a server frame): a
  command is the frame's whole length, give or take the drift's millisecond,
  and most are exactly it; the clock sits a snapshot interval and 16ms behind
  a new snapshot on the frame it is read. A second snapshot of one server
  frame (the listen server sending at every one of its frames) moves the
  clock at every frame: no command is the frame's length then, and the clock
  is a frame nearer the snapshot.
- a NAC with room in its frame (`internac`) is the instant swap at every
  place in the clock's drift.
- the fake shot: the trigger a frame after X fires on the client at every
  place and never on the server; six frames after X nobody fires.
- the public zoomload line: the client plays a reload the server never
  begins, at every place.
- the barrel roll's line: the NAC, the sprint in the raise, Y's holster and
  the gun READY on Y's way back, in that order.
- the tac flip's line and the glide's: Y's holster begun in the sprint and
  the gun READY on Y's way back with the sprint over (ended in the holster for
  the tac flip, on Y's own command for the glide).

Every frame is the frame rate's whole length (fixedtime), so a run does not
depend on how fast the machine is, and the same build gives the same commands
every time. Linux only; run-realgame.sh builds the client and runs this.
"""
import argparse
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOL = os.path.join(ROOT, 'dev', 'tools', 'play_bind.py')
CONFIG = os.path.join(ROOT, 'assets', 'baseq3', 'peace-macros.cfg')

SV_FRAME = 50           # sv_fps 20, MW2's fixed server frame
BACKOFF = 16            # CL_DriftTimeDelta's TIMEDELTA_BACKOFF
# Five places in the 50 frames the clock's drift takes at 57 a second: the
# lead before the line, in buffer runs (two a frame).
LEADS = (700, 720, 740, 760, 780)

ROW = re.compile(r'(before|cmd\s+\d+)\s+(\S+)\s+(\S+)\s+wTime\s+(-?\d+)\s+sprint (\S)\s+aim (\S)\s+'
                 r'selected (\S+)\s+mag (\d+)/(\d+)')
CLOCK = re.compile(r'clock\s+time (-?\d+)\s+command (-?\d+)\s+next (-?\d+)\s+latest (-?\d+)')

checks = 0
failures = []


def check(ok, what):
    global checks
    checks += 1
    if not ok:
        failures.append(what)
        print('FAIL: ' + what)


def config_line(name):
    with open(CONFIG, encoding='utf-8') as f:
        for line in f:
            m = re.match(r'set %s "(.*)"\s*$' % re.escape(name), line)
            if m:
                return m.group(1)
    sys.exit('no line %s in %s' % (name, CONFIG))


class Run:
    """One play of a line: the state every command left, and the clock."""

    def __init__(self, args, name, text, cls, lead=LEADS[0], fps=None, tail=30):
        self.name = name
        out = os.path.join(args.scratch, name)
        cmd = [sys.executable, TOOL, '--engine', args.engine, '--text', text, '--class', cls,
               '--out', out, '--tail', str(tail), '--lead', str(lead), '--size', '160x90']
        if fps:
            cmd += ['--fps', str(fps)]
        done = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if done.returncode:
            print(done.stdout)
            sys.exit('%s: the game did not play the line (exit %d); see %s' % (name, done.returncode, out))
        self.rows = []      # (command, gun, state, wTime, sprint, aim, selected, mag, reserve)
        with open(os.path.join(out, 'states.txt'), encoding='utf-8') as f:
            for line in f:
                m = ROW.match(line)
                if m:
                    n = -1 if m.group(1) == 'before' else int(m.group(1).split()[1])
                    self.rows.append((n, m.group(2), m.group(3), int(m.group(4)), m.group(5), m.group(6),
                                      m.group(7), int(m.group(8)), int(m.group(9))))
        self.clock = []     # (time, command time, latest snapshot)
        with open(os.path.join(out, 'qconsole.log'), encoding='utf-8', errors='replace') as f:
            for line in f:
                m = CLOCK.match(line)
                if m:
                    self.clock.append((int(m.group(1)), int(m.group(2)), int(m.group(4))))
        if not args.keep:
            shutil.rmtree(out, ignore_errors=True)
        if len(self.rows) < 10 or len(self.clock) < 10:
            sys.exit('%s: the game wrote no dump of its commands' % name)

    def since(self, command):
        return [r for r in self.rows if r[0] >= command]

    def first(self, gun, state, start=0):
        for r in self.rows:
            if r[0] >= start and r[1] == gun and r[2] == state:
                return r[0]
        return None


def test_clock(args, fps):
    """The host's clock on its own server's snapshots."""
    frame = 1000 // fps
    run = Run(args, 'clock%d' % fps, 'wait 400', 'class_spas', fps=fps, tail=20)
    lengths = [b[1] - a[1] for a, b in zip(run.clock, run.clock[1:])]
    exact = sum(1 for d in lengths if d == frame)
    check(all(abs(d - frame) <= 2 for d in lengths),
          '%d a second: a command is %dms give or take the drift (found %s)' % (fps, frame, sorted(set(lengths))))
    check(exact * 10 >= len(lengths) * 6,
          '%d a second: most commands are exactly the frame, %dms (%d of %d were)' % (fps, frame, exact, len(lengths)))
    # On the frame a new snapshot is read the clock is a snapshot interval and
    # 16ms behind it, more while it drifts back and never a whole frame less.
    reads = [b[2] - b[0] for a, b in zip(run.clock, run.clock[1:]) if b[2] != a[2]]
    steps = [b[2] - a[2] for a, b in zip(run.clock, run.clock[1:]) if b[2] != a[2]]
    check(len(reads) >= 5 and all(s == SV_FRAME for s in steps),
          '%d a second: each new snapshot is the next server frame (steps %s)' % (fps, sorted(set(steps))))
    base = SV_FRAME + BACKOFF
    check(reads and min(reads) >= base - frame and max(reads) <= base + frame + 1,
          '%d a second: the clock is %dms behind a new snapshot, within a frame (found %d to %d)' % (
              fps, base, min(reads) if reads else 0, max(reads) if reads else 0))
    mean = sum(reads) / float(len(reads)) if reads else 0
    check(mean >= base - 3,
          '%d a second: on average the clock is at least %dms behind a new snapshot (found %.1f)' % (fps, base - 3, mean))
    return run


def test_nac(args):
    """A NAC with room in its frame lands wherever the clock's drift is."""
    text = config_line('internac')
    for lead in LEADS:
        run = Run(args, 'internac_%d' % lead, text, 'class_m300mm', lead=lead, tail=20)
        swap = [i for i in range(1, len(run.rows)) if run.rows[i][1] == 'SPAS' and run.rows[i][2] == 'RAISING'
                and run.rows[i - 1][1] == 'M300']
        dropped = [r for r in run.rows if r[1] == 'M300' and r[2] == 'DROPPING']
        check(swap and run.rows[swap[0] - 1][2] == 'RELOADING' and not dropped,
              'internac, lead %d: the SPAS comes up straight out of the reload, no drop' % lead)


def test_fake_shot(args):
    """X, then the trigger: the client's shot that the server never fires."""
    shot = 70       # frames after the first shot: its pump long over
    for frames, fires in ((1, True), (6, False)):
        for lead in LEADS:
            text = '+attack;-attack;wait %d;+usereload;wait 1;-usereload;wait %d;+attack;-attack' % (2 * shot, 2 * frames)
            run = Run(args, 'fakeshot_%d_%d' % (frames, lead), text, 'class_spas', lead=lead, tail=40)
            start = run.rows[0][7] + run.rows[0][8]
            after = run.since(shot)
            fired = [r for r in after if r[2] == 'FIRING']
            reloading = [r for r in after if r[2] == 'RELOADING']
            # a round fired by the server is gone from the magazine and the reserve together
            check(after[-1][7] + after[-1][8] == start - 1,
                  'fake shot, trigger %d frames after X, lead %d: the server fires nothing' % (frames, lead))
            check(bool(reloading), 'fake shot, trigger %d frames after X, lead %d: the server reloads' % (frames, lead))
            check(bool(fired) == fires,
                  'fake shot, trigger %d frames after X, lead %d: the client %s' % (
                      frames, lead, 'fires a shot of its own' if fires else 'fires nothing either'))


def test_zoomload(args):
    """The public zoomload line: a reload only the client plays."""
    text = '+attack;-attack;wait 200;' + config_line('zoomloadtk')
    for lead in LEADS:
        run = Run(args, 'zoomload_%d' % lead, text, 'class_zoomload', lead=lead, tail=160)
        knife = run.first('knife', 'READY')
        check(knife is not None, 'zoomload, lead %d: the throwing knife is in hand' % lead)
        after = [r for r in run.since(knife or 0) if r[1] == 'M300']
        reloading = [r for r in after if r[2] == 'RELOADING']
        check(bool(reloading), 'zoomload, lead %d: the client plays a reload' % lead)
        check(after and after[-1][2] == 'READY' and after[-1][7] == after[0][7] and after[-1][8] == after[0][8],
              'zoomload, lead %d: the server never reloads (the magazine and reserve as they were)' % lead)
        check(any(r[5] == 'Y' for r in after if r[0] > (reloading[-1][0] if reloading else 0)),
              'zoomload, lead %d: the rifle aims once prediction is corrected' % lead)


def test_roll(args):
    """The barrel roll's line reaches the states its picture comes out of."""
    run = Run(args, 'shotroll', config_line('shotroll'), 'class_m300mm', tail=30)
    raise_ = run.first('SPAS', 'RAISING')
    check(raise_ is not None and not [r for r in run.rows if r[1] == 'M300' and r[2] == 'DROPPING'],
          'shotroll: the NAC brings the SPAS up with no drop')
    raise_ = raise_ or 0
    sprint = [r[0] for r in run.since(raise_) if r[1] == 'SPAS' and r[2] == 'RAISING' and r[4] == 'Y']
    check(bool(sprint), 'shotroll: a sprint begins in the raise, which goes on')
    drop = run.first('SPAS', 'DROPPING', raise_)
    check(drop is not None and bool(sprint) and drop > sprint[0], 'shotroll: Y holsters the SPAS in the sprint')
    ready = run.first('SPAS', 'READY', drop or 0)
    check(ready is not None and drop is not None and ready - drop <= 8,
          'shotroll: Y back readies the SPAS at once, a few commands into its holster')
    if ready is not None:
        row = [r for r in run.rows if r[0] == ready][0]
        check(row[4] == 'n' and row[6] == 'SPAS', 'shotroll: READY with the sprint over and the SPAS selected')


def test_sprint_lines(args):
    """The tac flip's line and the glide's: Y's holster begun in a sprint, and
    the gun READY on Y's way back with the sprint over."""
    for name, cls, gun, ended in (('Tacflip', 'class_tacflip', 'G19', 'n'), ('glide', 'class_spas', 'SPAS', 'Y')):
        for lead in LEADS[::2]:
            run = Run(args, '%s_%d' % (name.lower(), lead), config_line(name), cls, lead=lead, tail=20)
            entry = run.first(gun, 'SPRINT_IN')
            check(entry is not None, '%s, lead %d: the sprint begins' % (name, lead))
            drop = run.first(gun, 'DROPPING', entry or 0)
            at = dict((r[0], r) for r in run.rows)
            check(drop is not None and at[drop][4] == 'Y', '%s, lead %d: Y holsters the gun in the sprint' % (name, lead))
            ready = run.first(gun, 'READY', drop or 0)
            check(ready is not None and drop is not None and ready - drop <= 3 and at[ready][4] == 'n'
                  and at[ready][6] == gun,
                  '%s, lead %d: Y back readies it at once, the sprint over' % (name, lead))
            # the tac flip's sprint ends a command before Y is back, in the
            # holster; the glide's on Y's own command
            check(ready is not None and at.get(ready - 1, (0, '', '', 0, ''))[2] == 'DROPPING'
                  and at[ready - 1][4] == ended,
                  '%s, lead %d: the sprint ends %s' % (
                      name, lead, 'in the holster, before Y is back' if ended == 'n' else 'on the command Y is back'))


def main():
    ap = argparse.ArgumentParser(description='Checks on the real game, played with no screen.')
    ap.add_argument('--engine', required=True, help='the built client (ioquake3)')
    ap.add_argument('--scratch', required=True, help='a scratch directory outside the repository')
    ap.add_argument('--keep', action='store_true', help='keep every run (pictures, logs) in the scratch directory')
    args = ap.parse_args()
    args.engine = os.path.abspath(args.engine)
    args.scratch = os.path.abspath(args.scratch)
    if not os.path.exists(args.engine):
        sys.exit('no engine at %s' % args.engine)
    if not shutil.which('xvfb-run'):
        sys.exit('this needs xvfb-run (and SDL2 and Mesa\'s software GL)')

    test_clock(args, 57)        # the public binds' rate
    test_clock(args, 85)        # Peace's default
    test_clock(args, 125)
    test_nac(args)
    test_fake_shot(args)
    test_zoomload(args)
    test_roll(args)
    test_sprint_lines(args)

    if failures:
        print('%d of %d real game checks failed' % (len(failures), checks))
        sys.exit(1)
    print('PASS: %d real game checks (the host\'s clock, a NAC, the fake shot, the zoomload, the roll, tac flip and glide lines)' % checks)


if __name__ == '__main__':
    main()
