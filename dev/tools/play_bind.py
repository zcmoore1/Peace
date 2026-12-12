#!/usr/bin/env python3
"""Play one bind line in the real game with no screen, and keep every frame.

    python3 dev/tools/play_bind.py --engine <built ioquake3> --line shotroll \\
        --class class_m300mm --out <a scratch directory>

The line is a variable of assets/baseq3/peace-macros.cfg (or --text "...").
The game is started under xvfb-run with Mesa's software GL, the map loaded
with devmap, and the line run as the client would run it from a key: its own
tokens, in a frame's first run of the command buffer. Beside it, at the start
of every frame, the script asks for `peacedump` and a screenshot. What comes
out, in --out:

    frames/before.jpg, frames/cmd000.jpg ...   the picture after each command
    states.txt                                 the weapon state it left
    qconsole.log                               the game's own log

Command 0 is the command of the frame the line starts in. Nothing here is
part of the game or of its tests; it is a way to look at what they describe.
Linux only (dev/MACROS.md, "Watching a line in the real game").

How it counts. The client runs the command buffer twice a frame and takes one
off a `wait` each run, so the script writes every `wait N` as N single waits
and captures on every second run. The script is started from the command
line, so its first text runs in the first frame's first run, and an even
--lead leaves the line there too, where a key's bind starts. `fixedtime` makes
every frame the frame rate's length however slowly the pictures are drawn.
A screenshot asked for at the start of frame f is read before that frame is
drawn: it is the draw of frame f-1, the state command f-1 left, which is the
dump printed beside it. (That holds for a GL that copies on a swap, as Mesa's
software one does under Xvfb.)

Without Quake 3's pak0.pk3 beside the engine the client has no default.cfg
and cgame has no player model, and both are fatal; the tool then writes a
default.cfg and a one-triangle stand-in player into its own scratch homepath,
never into the repository or the build.
"""
import argparse
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WEAPONS = {2: 'MG', 3: 'SPAS', 12: 'frag', 13: 'flash', 14: 'Semtex', 15: 'M300',
           16: 'knife', 17: 'TI', 18: 'M16', 19: 'Masterkey', 20: 'G19'}


def read_config(path):
    """The config's `set <name> "<value>"` lines, as text."""
    sets = {}
    with open(path, encoding='utf-8') as f:
        for line in f:
            m = re.match(r'\s*set\s+(\S+)\s+"([^"]*)"', line)
            if m:
                sets[m.group(1).lower()] = m.group(2)
            else:
                m = re.match(r'\s*set\s+(\S+)\s+(\S+)\s*$', line)
                if m:
                    sets[m.group(1).lower()] = m.group(2)
    return sets


def write_script(path, name, text, lead, tail):
    """The line's tokens with a dump and a screenshot at every frame's start."""
    out = ['wait %d' % lead]
    runs = 0

    def capture():
        frame = runs // 2
        out.append('echo FRAME %d' % frame)
        out.append('peacedump')
        out.append('screenshotJPEG %s%03d' % (name, frame))

    def wait():
        nonlocal runs
        out.append('wait 1')
        runs += 1
        if runs % 2 == 0:
            capture()

    capture()
    for token in text.split(';'):
        token = token.strip()
        m = re.match(r'wait(?:\s+(-?\d+))?$', token)
        if m:
            n = 1 if m.group(1) is None else int(m.group(1))
            for _ in range(1 if n < 0 else n):      # as cmd.c reads it
                wait()
        elif token:
            out.append(token)
    for _ in range(tail * 2 + (runs & 1)):
        wait()
    out += ['wait 4', 'quit']
    with open(path, 'w') as f:
        f.write('\n'.join(out) + '\n')
    return runs // 2


def write_standin_player(directory):
    """Three one-triangle MD3s with the tags the client attaches by."""
    os.makedirs(directory, exist_ok=True)

    def name64(s):
        return s.encode().ljust(64, b'\0')

    def md3(part, tags):
        verts = [(-4, -4, 0), (4, -4, 0), (0, 4, 8)]
        tri = struct.pack('<3i', 0, 1, 2)
        shader = name64('models/players/sarge/body') + struct.pack('<i', 0)
        st = b''.join(struct.pack('<2f', *t) for t in [(0, 0), (1, 0), (0.5, 1)])
        xyz = b''.join(struct.pack('<4h', x * 64, y * 64, z * 64, 0) for x, y, z in verts)
        head = 4 + 64 + 4 * 10
        ofs_shader = head + len(tri)
        ofs_st = ofs_shader + len(shader)
        ofs_xyz = ofs_st + len(st)
        surface = struct.pack('<4s64s10i', b'IDP3', name64('body'), 0, 1, 1, len(verts), 1,
                              head, ofs_shader, ofs_st, ofs_xyz, ofs_xyz + len(xyz))
        surface += tri + shader + st + xyz
        frame = struct.pack('<10f16s', -8, -8, -8, 8, 8, 8, 0, 0, 0, 16, b'f0'.ljust(16, b'\0'))
        tagdata = b''
        for tag, origin in tags:
            tagdata += name64(tag) + struct.pack('<12f', *origin, 1, 0, 0, 0, 1, 0, 0, 0, 1)
        hsize = 4 + 4 + 64 + 4 * 9
        ofs_tags = hsize + len(frame)
        ofs_surfaces = ofs_tags + len(tagdata)
        header = struct.pack('<4si64s9i', b'IDP3', 15, name64(part + '.md3'), 0, 1, len(tags), 1, 0,
                             hsize, ofs_tags, ofs_surfaces, ofs_surfaces + len(surface))
        with open(os.path.join(directory, part + '.md3'), 'wb') as f:
            f.write(header + frame + tagdata + surface)
        with open(os.path.join(directory, part + '_default.skin'), 'w') as f:
            f.write('body,models/players/sarge/body\n')

    md3('lower', [('tag_torso', (0, 0, 8))])
    md3('upper', [('tag_head', (0, 0, 16)), ('tag_weapon', (8, -4, 8)), ('tag_flag', (-8, 0, 8))])
    md3('head', [])
    with open(os.path.join(directory, 'animation.cfg'), 'w') as f:
        f.write('sex m\n' + '0\t1\t0\t10\n' * 25)
    tga = struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, 8, 8, 24, 0) + bytes([90, 90, 90]) * 64
    for image in ('icon_default.tga', 'body.tga'):
        with open(os.path.join(directory, image), 'wb') as f:
            f.write(tga)


def read_states(log):
    """Each frame's dump: the state the command before that frame left."""
    states = {}
    frame = None
    with open(log, encoding='utf-8', errors='replace') as f:
        for line in f:
            m = re.match(r'FRAME (\d+)', line)
            if m:
                frame = int(m.group(1))
                states[frame] = {}
                continue
            if frame is None:
                continue
            s = states[frame]
            m = re.match(r'weapon\s+(\d+)\s+state (\S+)\s+wTime (-?\d+)', line)
            if m:
                s['weapon'], s['state'], s['wTime'] = int(m.group(1)), m.group(2), int(m.group(3))
            m = re.match(r'flags\s+sprint (\S)\s+ads (\S)', line)
            if m:
                s['sprint'], s['ads'] = m.group(1), m.group(2)
            m = re.match(r'selection requested (\d+)', line)
            if m:
                s['selection'] = int(m.group(1))
            m = re.match(r'ammo\s+mag (\d+) / reserve (\d+)', line)
            if m:
                s['mag'], s['reserve'] = int(m.group(1)), int(m.group(2))
            m = re.match(r'action\s+type (\d+)\s+fired (\d+)', line)
            if m:
                s['action'] = int(m.group(1))
            m = re.match(r'ladder\s+attached (\d)', line)
            if m:
                s['ladder'] = int(m.group(1))
            m = re.match(r'clock\s+time (-?\d+)\s+command (-?\d+)\s+next (-?\d+)\s+latest (-?\d+)', line)
            if m:
                s['time'], s['command'], s['latest'] = int(m.group(1)), int(m.group(2)), int(m.group(4))
    return states


def state_line(frame, s, before=None):
    who = 'before  ' if frame == 0 else 'cmd %3d ' % (frame - 1)
    gun = WEAPONS.get(s.get('weapon'), str(s.get('weapon')))
    line = '%s %-9s %-11s wTime %5s  sprint %s  aim %s  selected %-9s mag %s/%s  action %s%s' % (
        who, gun, s.get('state'), s.get('wTime'), s.get('sprint'), s.get('ads'),
        WEAPONS.get(s.get('selection'), str(s.get('selection'))), s.get('mag'), s.get('reserve'),
        s.get('action'), '  on a ladder' if s.get('ladder') else '')
    # the command's length, and how far the client's clock is behind the
    # newest snapshot it has read (the dump's clock line)
    if 'command' in s and before is not None and 'command' in before:
        line += '  %2dms' % (s['command'] - before['command'])
    if 'time' in s:
        line += '  clock %d behind' % (s['latest'] - s['time'])
    return line


def main():
    ap = argparse.ArgumentParser(description='Play one bind line in the real game, headless.')
    ap.add_argument('--engine', required=True, help='the built client (ioquake3)')
    ap.add_argument('--out', required=True, help='a scratch directory for the frames and the log')
    ap.add_argument('--line', help='a variable of the config, as `shotroll`')
    ap.add_argument('--text', help='a line given here instead of --line')
    ap.add_argument('--config', default=os.path.join(ROOT, 'assets', 'baseq3', 'peace-macros.cfg'))
    ap.add_argument('--class', dest='cls', help='a class variable of the config, as class_m300mm')
    ap.add_argument('--map', default='peace_ladder')
    ap.add_argument('--fps', type=int, help="the frame rate (the config's com_maxfps if not given)")
    ap.add_argument('--lead', type=int, default=700, help='buffer runs before the line (even)')
    ap.add_argument('--tail', type=int, default=45, help='frames kept after the line')
    ap.add_argument('--size', default='640x360')
    ap.add_argument('--renderer', default='opengl1')
    ap.add_argument('--hud', action='store_true', help='leave the HUD on')
    ap.add_argument('--all', action='store_true', help='print every command, not only the changes')
    ap.add_argument('--gif', type=int, metavar='SLOW', help='also write a GIF, SLOW times slower (needs ffmpeg)')
    ap.add_argument('--timeout', type=int, default=300)
    args = ap.parse_args()

    if bool(args.line) == bool(args.text):
        sys.exit('give --line or --text, one of them')
    if args.lead & 1:
        sys.exit('--lead is in buffer runs, two a frame: an odd one starts the line in a second run')
    sets = read_config(args.config)
    name = (args.line or 'line').lower()
    text = args.text if args.text else sets.get(name)
    if not text:
        sys.exit('%s has no line named %s' % (args.config, args.line))
    if args.cls and args.cls.lower() not in sets:
        sys.exit('%s has no class named %s' % (args.config, args.cls))
    fps = args.fps or int(sets.get('com_maxfps', '57'))
    width, height = (int(v) for v in args.size.lower().split('x'))
    engine = os.path.abspath(args.engine)
    if not os.path.isfile(engine):
        sys.exit('no engine at %s' % engine)

    out = os.path.abspath(args.out)
    if out == ROOT or out.startswith(ROOT + os.sep):
        sys.exit('--out is inside the repository; give a scratch directory')
    home = os.path.join(out, 'home')
    base = os.path.join(home, 'baseq3')
    frames_dir = os.path.join(out, 'frames')
    for d in (home, frames_dir):
        shutil.rmtree(d, ignore_errors=True)
    os.makedirs(base)
    os.makedirs(frames_dir)

    if not os.path.exists(os.path.join(os.path.dirname(engine), 'baseq3', 'pak0.pk3')):
        with open(os.path.join(base, 'default.cfg'), 'w') as f:
            f.write('// a headless run without Quake 3\'s pak0.pk3\n')
        write_standin_player(os.path.join(base, 'models', 'players', 'sarge'))
    frames = write_script(os.path.join(base, 'playbind.cfg'), name, text, args.lead, args.tail)

    cmd = [engine,
           '+set', 'fs_homepath', home, '+set', 'cl_renderer', args.renderer,
           '+set', 'vm_ui', '0', '+set', 'vm_cgame', '0', '+set', 'vm_game', '0',
           '+set', 'sv_pure', '0', '+set', 's_initsound', '0', '+set', 'in_nograb', '1',
           '+set', 'r_fullscreen', '0', '+set', 'r_mode', '-1',
           '+set', 'r_customwidth', str(width), '+set', 'r_customheight', str(height),
           '+set', 'logfile', '2', '+set', 'con_notifytime', '-1',
           '+set', 'cg_draw2D', '1' if args.hud else '0',
           '+exec', os.path.basename(args.config),
           '+set', 'com_maxfps', str(fps), '+set', 'fixedtime', str(1000 // fps)]
    if args.cls:
        cmd += ['+vstr', args.cls]
    cmd += ['+devmap', args.map, '+exec', 'playbind']
    env = dict(os.environ)
    if shutil.which('xvfb-run'):
        cmd = ['xvfb-run', '-a', '-s', '-screen 0 %dx%dx24' % (max(width, 800), max(height, 600))] + cmd
        env.update(SDL_AUDIODRIVER='dummy', LIBGL_ALWAYS_SOFTWARE='1')
    elif not (env.get('DISPLAY') or env.get('WAYLAND_DISPLAY')):
        sys.exit('no xvfb-run and no display: install xvfb')
    with open(os.path.join(out, 'engine.out'), 'w') as f:
        try:
            code = subprocess.call(cmd, stdout=f, stderr=subprocess.STDOUT, env=env,
                                   cwd=out, timeout=args.timeout)
        except subprocess.TimeoutExpired:
            code = 'timeout'

    log = os.path.join(base, 'qconsole.log')
    if not os.path.exists(log):
        sys.exit('the game wrote no log (exit %s); see %s' % (code, os.path.join(out, 'engine.out')))
    shutil.copy(log, os.path.join(out, 'qconsole.log'))
    states = read_states(log)
    shots = os.path.join(base, 'screenshots')
    kept = 0
    for frame in sorted(states):
        src = os.path.join(shots, '%s%03d.jpg' % (name, frame))
        if os.path.exists(src):
            dst = 'before.jpg' if frame == 0 else 'cmd%03d.jpg' % (frame - 1)
            shutil.move(src, os.path.join(frames_dir, dst))
            kept += 1
    lines = []
    last = None
    for frame in sorted(states):
        s = states[frame]
        key = tuple(s.get(k) for k in ('weapon', 'state', 'sprint', 'ads', 'selection', 'mag', 'reserve', 'action', 'ladder'))
        lines.append((state_line(frame, s, states.get(frame - 1)), key != last))
        last = key
    with open(os.path.join(out, 'states.txt'), 'w') as f:
        f.write('\n'.join(l for l, _ in lines) + '\n')
    for l, changed in lines:
        if changed or args.all:
            print(l)
    print('%s: %d frames of the line and %d after it at %d a second, %d pictures in %s (exit %s)' % (
        name, frames - args.tail, args.tail, fps, kept, frames_dir, code))
    if len(states) < frames:
        print('the game stopped early; see %s' % os.path.join(out, 'qconsole.log'))
        sys.exit(1)

    if args.gif:
        if not shutil.which('ffmpeg'):
            sys.exit('--gif needs ffmpeg')
        gif = os.path.join(out, name + '.gif')
        subprocess.check_call(
            ['ffmpeg', '-v', 'error', '-y', '-framerate', '%.3f' % (fps / float(args.gif)),
             '-i', os.path.join(frames_dir, 'cmd%03d.jpg'),
             '-vf', 'split[a][b];[a]palettegen=max_colors=128[p];[b][p]paletteuse=dither=bayer:bayer_scale=4',
             '-loop', '0', gif])
        print(gif)


if __name__ == '__main__':
    main()
