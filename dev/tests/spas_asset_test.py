#!/usr/bin/env python3
"""Check the shipped IQM, not a second exporter implementation.

Quake's default material culls GL_FRONT. Regressing to Blender's CCW order
renders the interior and makes the front sight post disappear in ADS.
"""
from pathlib import Path
import ast
import json
import math
import struct

ROOT = Path(__file__).resolve().parents[2]
MODEL = ROOT / "assets/baseq3/models/weapons2/spas12"
SOURCE = ROOT / "assets/source/spas12"
data = (MODEL / "view.iqm").read_bytes()
assert data[:16] == b"INTERQUAKEMODEL\0"
h = struct.unpack_from("<27I", data, 16)
assert h[0] == 2 and h[1] == len(data)
text = data[h[4]:h[4] + h[3]]


def name(offset):
    return text[offset:].split(b"\0", 1)[0].decode()


arrays = {}
for i in range(h[7]):
    kind, flags, fmt, size, offset = struct.unpack_from("<5I", data, h[9] + 20*i)
    if kind in (0, 2):
        assert fmt == 7 and size == 3  # IQM_FLOAT positions/normals
        arrays[kind] = list(struct.iter_unpack("<3f", data[offset:offset + h[8]*12]))
    elif kind in (4, 5):
        assert fmt == 1 and size == 4  # IQM_UBYTE blend indexes/weights
        arrays[kind] = list(struct.iter_unpack("<4B", data[offset:offset + h[8]*4]))

tested = 0
gun_vertices = []
for i in range(h[5]):
    mesh = struct.unpack_from("<6I", data, h[6] + 24*i)
    assert name(mesh[1]) in ("models/weapons2/spas12/gun", "models/weapons2/spas12/hands")
    if name(mesh[1]).endswith("/gun"):
        gun_vertices.extend(range(mesh[2], mesh[2] + mesh[3]))
    clockwise = 0
    for tri in range(mesh[4], mesh[4] + mesh[5]):
        ids = struct.unpack_from("<3I", data, h[11] + 12*tri)
        assert all(mesh[2] <= j < mesh[2] + mesh[3] for j in ids)
        a, b, c = (arrays[0][j] for j in ids)
        u, v = [b[k]-a[k] for k in range(3)], [c[k]-a[k] for k in range(3)]
        cross = (u[1]*v[2]-u[2]*v[1], u[2]*v[0]-u[0]*v[2], u[0]*v[1]-u[1]*v[0])
        normal = [sum(arrays[2][j][k] for j in ids) for k in range(3)]
        clockwise += sum(cross[k]*normal[k] for k in range(3)) < 0
        tested += 1
    # A few source triangles have unusual smoothed normals. The overwhelming
    # majority of each surface must nevertheless face outward under Q3 culling.
    assert clockwise / mesh[5] > .98, f"Inside-out surface: {name(mesh[0])}"

clips = {}
tracks = False
for line in (MODEL / "view.cfg").read_text().splitlines():
    fields = line.split("//", 1)[0].split()
    if fields == ["tracks"]:
        # One word, not a clip: the rotations are continuous tracks (below).
        tracks = True
    elif fields:
        clip, first, count, fps, loop = fields
        clips[clip] = (int(first), int(count), float(fps), int(loop))
for i in range(h[17]):
    label, first, count, fps, loop = struct.unpack_from("<3IfI", data, h[18] + 20*i)
    expected = clips[name(label)]
    assert (first, count, loop) == (expected[0], expected[1], expected[3])
    assert abs(fps - expected[2]) < .0001

# Reimporting the mesh must preserve the same retimed draw/holster as the
# shipped clip table. Read its plain data without requiring Blender's bpy.
importer = ast.parse((ROOT / "dev/tools/import_spas.py").read_text())
durations = next(ast.literal_eval(node.value) for node in importer.body
                 if isinstance(node, ast.Assign) and any(
                     isinstance(target, ast.Name) and target.id == "CLIP_SECONDS"
                     for target in node.targets))
for label, seconds in durations.items():
    _, count, fps, _ = clips[label]
    assert abs(count/fps - seconds) < .000001, f"Importer timing differs: {label}"

# Decode the shipped channels independently of the animation baker. This tests
# the actual engine input, including quantization and clip offsets/loop flags.
poses = [struct.unpack_from("<iI20f", data, h[16] + 88*i) for i in range(h[15])]
assert h[15] == h[13]
assert sum(p[1].bit_count() for p in poses) == h[20]
frames = []
offset = h[21]
for _ in range(h[19]):
    frame = []
    for p in poses:
        channels = list(p[2:12])
        for k in range(10):
            if p[1] & (1 << k):
                channels[k] += struct.unpack_from("<H", data, offset)[0]*p[12+k]
                offset += 2
        assert all(math.isfinite(c) for c in channels)
        frame.append(channels)
    frames.append(frame)
assert offset == h[21] + 2*h[19]*h[20]


def clip_frames(label, loop):
    first, count, _, flags = clips[label]
    assert flags == loop and count > 1 and first+count <= len(frames)
    return frames[first:first+count]


def difference(a, b):
    return max(abs(x-y) for aa, bb in zip(a, b) for x, y in zip(aa, bb))


idle = frames[clips["idle"][0]]
entry = clip_frames("sprint_in", 0)
carry = clip_frames("sprint_loop", 1)
leave = clip_frames("sprint_out", 0)
for a, b in [(idle, entry[0]), (entry[-1], carry[0]),
             (carry[0], leave[0]), (leave[-1], idle)]:
    assert difference(a, b) < .0001, "Sprint endpoint pop"
assert difference(entry[0], entry[-1]) > 1, "Sprint entry is still idle"
assert difference(carry[0], carry[len(carry)//4]) > .05, "Carry must move, not freeze"
steps = [difference(a, b) for a, b in zip(carry, carry[1:])]
assert difference(carry[-1], carry[0]) <= max(steps)*1.05, "Carry loop seam pops"

roots = [i for i, p in enumerate(poses) if p[0] < 0]
joint_ids = {name(struct.unpack_from("<I", data, h[14]+48*i)[0]): i for i in range(h[13])}
stowed = {joint_ids[n] for n in ("Shell", "Holder")}
reposed = {joint_ids[n] for n in ("Left_L_Arm", "Left_Hand")}


def qmul(a, b):
    x, y, z, w = a
    X, Y, Z, W = b
    return (w*X+x*W+y*Z-z*Y, w*Y-x*Z+y*W+z*X,
            w*Z+x*Y-y*X+z*W, w*W-x*X-y*Y-z*Z)


def inverse(q):
    length = sum(x*x for x in q)
    return (-q[0]/length, -q[1]/length, -q[2]/length, q[3]/length)


def rotated(q, p):
    return qmul(qmul(q, (*p, 0)), inverse(q))[:3]


def grips(frame):
    world = []
    for pose, c in zip(poses, frame):
        if pose[0] < 0:
            world.append((c[:3], c[3:7]))
        else:
            p, q = world[pose[0]]
            world.append((tuple(a+b for a, b in zip(p, rotated(q, c[:3]))), qmul(q, c[3:7])))
    p, q = world[joint_ids["Base"]]
    result = []
    for label in ("Left_Hand", "Right_Hand"):
        hand, rotation = world[joint_ids[label]]
        local = rotated(inverse(q), tuple(a-b for a, b in zip(hand, p)))
        rotation = qmul(inverse(q), rotation)
        if rotation[3] < 0:
            rotation = tuple(-x for x in rotation)
        result.append((*local, *rotation))
    return result


idle_grips = grips(idle)


def dot(a, b):
    return sum(x*y for x, y in zip(a, b))


def apart(a, b):
    """The largest difference between two frames as poses: q and -q are one rotation."""
    worst = 0
    for aa, bb in zip(a, b):
        side = 1 if dot(aa[3:7], bb[3:7]) >= 0 else -1
        worst = max(worst, max(abs(x - (y*side if 3 <= k < 7 else y))
                               for k, (x, y) in enumerate(zip(aa, bb))))
    return worst


# The pullout and the holster are authored (draw.json), each the gun's own
# path. Both rest in idle's hold: the draw ends in it and the holster starts
# in it. The first deployment is that same pullout (first_raise.json), key
# for key.
draw = clip_frames("raise", 0)
drop = clip_frames("drop", 0)
assert len(drop) == len(draw)
assert apart(draw[-1], idle) < .0001, "The draw does not end in idle's hold"
deploy = clip_frames("first_raise", 0)
assert len(deploy) == len(draw) and all(difference(a, b) == 0 for a, b in zip(deploy, draw))
assert apart(drop[0], idle) < .0001, "The holster does not start in idle's hold"

# view.cfg says `tracks`: cgame's MW2 mix adds these rotations as they are
# stored, so the side of the half turn a key is stored on is part of the clip
# (dev/MW2_VIEWMODEL_ANIM.md). Every key is on the side of the one before it,
# and every clip starts within half a turn of where idle's first frame holds
# the joint, the gun's own joint like any other.
gun = json.loads((SOURCE / "gun.json").read_text())
gun_joint = joint_ids[gun["joint"]]
assert tracks and gun_joint == 0 and poses[gun_joint][0] < 0
far = {}
for label, (first, count, _, _) in clips.items():
    for i in range(len(poses)):
        keys = [f[i][3:7] for f in frames[first:first+count]]
        assert all(dot(a, b) > 0 for a, b in zip(keys, keys[1:])), f"{label}: a rotation track changes sides"
        assert dot(keys[0], idle[i][3:7]) > 0, f"{label}: starts over half a turn from idle's hold"
        # A reload is never what a forced idle takes, and a hand may wind on
        # past the half turn in one: only where the others go is pinned.
        sides = [dot(key, idle[i][3:7]) < 0 for key in keys]
        if any(sides) and not label.startswith("reload_"):
            far[label, i] = sides
# The pullout swings the gun over the shoulder, through more than half a turn
# in all: its track passes to the far side of idle's early on, stays there and
# ends there, in idle's hold written the other way. That is what a forced idle
# out of a raise takes the long way round (MW2's barrel roll), and it is the
# gun alone: no arm joint is ever past the half turn. The holster swings it
# back over, and passes the half turn only as it ends.
assert set(far) == {("raise", gun_joint), ("first_raise", gun_joint), ("drop", gun_joint)}, sorted(far)
for label in ("raise", "first_raise"):
    sides = far[label, gun_joint]
    crossed = sides.index(True)
    assert all(sides[crossed:]) and 0 < crossed < len(sides)/4, f"{label}: the gun passes the half turn at frame {crossed}"
assert dot(draw[-1][gun_joint][3:7], idle[gun_joint][3:7]) < -.9999
sides = far["drop", gun_joint]
assert all(sides[sides.index(True):]) and sides.index(True) > len(sides)*7/8
# The gun's joint is at its grip (gun.json's origin): the muzzle's joint, its
# child and the model's last, is a barrel's length ahead of it and a little
# over it, as MW2's is from its gun joint. A blend turns the gun about there.
muzzle = struct.unpack_from("<Ii10f", data, h[14]+48*(h[13]-1))
assert name(muzzle[0]) == "tag_flash" and muzzle[1] == gun_joint
assert max(abs(a-b) for a, b in zip(muzzle[2:5], (23.55, 0, 1.32))) < .01, muzzle[2:5]


def matrix(q):
    x, y, z, w = q
    return ((1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)),
            (2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)),
            (2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)))


def placed(channels):
    """Every joint's place in the model (position, rotation). All scales are 1."""
    world = []
    for pose, c in zip(poses, channels):
        assert all(abs(v-1) < .0001 for v in c[7:10])
        length = math.sqrt(dot(c[3:7], c[3:7]))
        q = tuple(v/length for v in c[3:7])
        if pose[0] < 0:
            world.append((tuple(c[:3]), q))
        else:
            p, parent = world[pose[0]]
            world.append((tuple(a+b for a, b in zip(p, rotated(parent, c[:3]))), qmul(parent, q)))
    return world


bind = placed([struct.unpack_from("<10f", data, h[14]+48*i+8) for i in range(h[13])])

# The pullout starts where MW2's does, behind the shoulder and off the screen,
# and the holster ends there. The owner's rule is that the SPAS never leaves
# the screen completely: once the pullout has brought any of the gun into the
# narrowest view the game draws it stays in it, and the holster takes it out
# once. That view is cg_fov 65 (CG_ClampFov's least) at 4:3, where
# tan(fovY/2) = 0.75 tan(fov/2) (CG_ProjectFov) and a wider screen only adds
# width, in front of the near plane (r_znear 4). The model's coordinates are
# the view's: +X forward from the eye, +Y left, +Z up (cg_gunX/Y/Z are 0).
VIEW_SIDE = math.tan(math.radians(65)/2)
VIEW_UP = .75*VIEW_SIDE
VIEW_NEAR = 4


def gun_in_view(channels):
    """The share of the gun's own vertices drawn inside the view."""
    skin = []
    for (p, q), (bp, bq) in zip(placed(channels), bind):
        m = matrix(qmul(q, inverse(bq)))
        skin.append((m, tuple(p[k]-dot(m[k], bp) for k in range(3))))
    seen = 0
    for v in gun_vertices:
        at = [0, 0, 0]
        for joint, weight in zip(arrays[4][v], arrays[5][v]):
            if weight:
                m, t = skin[joint]
                for k in range(3):
                    at[k] += (dot(m[k], arrays[0][v])+t[k])*weight/255
        seen += at[0] > VIEW_NEAR and abs(at[1]) < at[0]*VIEW_SIDE and abs(at[2]) < at[0]*VIEW_UP
    return seen/len(gun_vertices)


shown = [gun_in_view(frame) > 0 for frame in draw]
first_shown = shown.index(True)
assert all(shown[first_shown:]), "The SPAS leaves the screen again during its pullout"
assert len(draw)/5 < first_shown < len(draw)*2/5, f"The pullout first shows the gun at frame {first_shown}"
shown = [gun_in_view(frame) > 0 for frame in drop]
last_shown = len(shown)-1-shown[::-1].index(True)
assert all(shown[:last_shown+1]), "The SPAS comes back onto the screen during its holster"
assert len(drop)/4 < last_shown < len(drop)/2, f"The holster last shows the gun at frame {last_shown}"
assert gun_in_view(idle) > .5
# The loose shell idle parks behind the eye is never drawn in either.
shell_vertices = [v for v in gun_vertices
                  if arrays[4][v][max(range(4), key=lambda k: arrays[5][v][k])] == joint_ids["Shell"]]
assert shell_vertices


def vertices_in_view(channels, vertices):
    skin = []
    for (p, q), (bp, bq) in zip(placed(channels), bind):
        m = matrix(qmul(q, inverse(bq)))
        skin.append((m, tuple(p[k]-dot(m[k], bp) for k in range(3))))
    seen = 0
    for v in vertices:
        at = [0, 0, 0]
        for joint, weight in zip(arrays[4][v], arrays[5][v]):
            if weight:
                m, t = skin[joint]
                for k in range(3):
                    at[k] += (dot(m[k], arrays[0][v])+t[k])*weight/255
        seen += at[0] > VIEW_NEAR and abs(at[1]) < at[0]*VIEW_SIDE*4/3 and abs(at[2]) < at[0]*VIEW_UP
    return seen


assert not any(vertices_in_view(frame, shell_vertices) for frame in draw+drop+[idle]), "The parked shell shows"


def turned(a, b):
    """Degrees between two rotations."""
    la, lb = math.sqrt(dot(a, a)), math.sqrt(dot(b, b))
    return math.degrees(2*math.acos(min(1, abs(dot(a, b))/(la*lb))))


# The hands. The trigger hand is on the grip through the whole pullout once
# the gun has come within the arms' reach (draw.json's `reach`), and the
# support hand is on the pump from half way. Off the gun or on it, no arm
# joint is ever a half turn from where idle holds it (above): what goes round
# in a forced idle is the gun, in the hands.
recipe = json.loads((SOURCE / "draw.json").read_text())
assert recipe["gun"] == gun["joint"]
for i, frame in enumerate(draw):
    swung = turned(frame[gun_joint][3:7], idle[gun_joint][3:7])
    held = [math.dist(a[:3], b[:3]) for a, b in zip(grips(frame), idle_grips)]
    if all(turned(f[gun_joint][3:7], idle[gun_joint][3:7]) < recipe["hands"]["reach"]-5 for f in draw[i:]):
        assert held[0] < .01, f"The trigger hand is {held[0]:.2f} off the grip at frame {i}"
    if i >= len(draw)/2:
        assert held[1] < .01, f"The support hand is {held[1]:.2f} off the pump at frame {i}"
assert math.dist(grips(draw[0])[1][:3], idle_grips[1][:3]) > 20, "The support hand starts on the gun"
for i, frame in enumerate(drop):
    if i <= len(drop)/3:
        assert max(math.dist(a[:3], b[:3]) for a, b in zip(grips(frame), idle_grips)) < .01
assert math.dist(grips(drop[-1])[1][:3], idle_grips[1][:3]) > 20, "The support hand goes over the shoulder with the gun"


def sample_position(clip, fraction, bone):
    sample = min(fraction*len(clip), len(clip)-1)
    first = int(sample)
    blend = sample-first
    a, b = clip[first][bone], clip[min(first+1, len(clip)-1)][bone]
    return [a[k]+(b[k]-a[k])*blend for k in range(3)]


# A quick YY shows the holster's first moments: the gun leaves its hold at
# once, without lurching.
full_departure = math.dist(drop[0][gun_joint][:3], drop[-1][gun_joint][:3])
departure = math.dist(drop[0][gun_joint][:3], sample_position(drop, 1/10, gun_joint))
assert departure > .5, "Quick YY lingers at the holster's start"
assert departure < full_departure*.25, "Quick YY makes an oversized holster movement"

for frame in entry+carry+leave:
    # Fingers, pump and attachments keep their locals. The loose reload props
    # move behind the gun, and the trigger-side forearm bends around the wrist.
    for i, p in enumerate(poses):
        if p[0] >= 0:
            start = 7 if i in reposed else (3 if i in stowed else 0)
            assert max(abs(x-y) for x, y in zip(idle[i][start:], frame[i][start:])) < .0001
    # Compensating the wrist must preserve BOTH complete grips relative to the
    # gun, including rotation, despite the changed forearm-local transforms.
    assert difference(idle_grips, grips(frame)) < .005, "Sprint moves a hand off its grip"
    # All independent hand/gun roots undergo the same rigid motion. Their
    # mutual distances must remain unchanged after export/quantization.
    for a in roots:
        for b in roots:
            before = math.dist(idle[a][:3], idle[b][:3])
            after = math.dist(frame[a][:3], frame[b][:3])
            assert abs(before-after) < .005, "Sprint separates gun and hands"

print(f"PASS: {tested} SPAS triangles; clip metadata, tracks, the gun's joint at its grip, pullout "
      f"(on screen from frame {first_shown}, past the half turn at frame {far['raise', gun_joint].index(True)}) "
      f"and holster (off screen after frame {last_shown}), hands, sprint entry/loop/exit and grips.")
