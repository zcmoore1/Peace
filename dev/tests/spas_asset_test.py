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


# The synthetic holster preserves the draw's endpoints but should visibly
# depart from ready during a quick cancellation. Compare actual shipped
# positions against the old straight reversed-draw samples; checking only
# clip clocks would pass even when the gun barely moves on screen.
draw = clip_frames("raise", 0)
drop = clip_frames("drop", 0)
assert len(drop) == len(draw)
# The draw is authored from idle's hold (draw.json) and ends in it; the first
# deployment is that same pullout (first_raise.json), key for key.
assert apart(draw[-1], idle) < .0001, "The draw does not end in idle's hold"
deploy = clip_frames("first_raise", 0)
assert len(deploy) == len(draw) and all(difference(a, b) == 0 for a, b in zip(deploy, draw))
assert apart(drop[0], draw[-1]) < .0001
assert apart(drop[-1], draw[0]) < .0001

# view.cfg says `tracks`: cgame's MW2 mix adds these rotations as they are
# stored, so the side of the half turn a key is stored on is part of the clip
# (dev/MW2_VIEWMODEL_ANIM.md). Every key is on the side of the one before it,
# and every clip starts within half a turn of its joint's zero: where idle's
# first frame holds the joint, except the gun's own joint, whose zero is
# gun.json's (idle's hold turned `zero` degrees about `axis`).
gun = json.loads((SOURCE / "gun.json").read_text())
gun_joint = joint_ids[gun["joint"]]
assert tracks and gun_joint == 0 and poses[gun_joint][0] < 0
half_zero = math.radians(gun["zero"])/2
zero = [c[3:7] for c in idle]
zero[gun_joint] = qmul((*[v*math.sin(half_zero) for v in gun["axis"]], math.cos(half_zero)),
                       idle[gun_joint][3:7])
far = set()
for label, (first, count, _, _) in clips.items():
    for i in range(len(poses)):
        keys = [f[i][3:7] for f in frames[first:first+count]]
        assert all(dot(a, b) > 0 for a, b in zip(keys, keys[1:])), f"{label}: a rotation track changes sides"
        assert dot(keys[0], zero[i]) > 0, f"{label}: starts over half a turn from its joint's zero"
        if dot(keys[0], idle[i][3:7]) < 0:
            far.add((label, i))
# The pullout brings the gun up canted far enough the other way that its track
# starts, and so ends, on the far side of idle's. No other clip does, and no
# joint but the gun's own: what a forced idle takes the long way round is the
# gun alone, out of a draw alone.
assert far == {("raise", gun_joint), ("first_raise", gun_joint)}, sorted(far)
assert dot(draw[-1][gun_joint][3:7], idle[gun_joint][3:7]) < 0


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

# The owner's rule: the SPAS never leaves the screen completely. Every frame
# of the pullout and of the holster keeps some of the gun inside the narrowest
# view the game draws: cg_fov 65 (CG_ClampFov's least) at 4:3, where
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


least_in_view = min(gun_in_view(frame) for frame in draw+drop)
assert least_in_view > 0, "The SPAS leaves the screen during its pullout or holster"
assert gun_in_view(idle) > .5


def sample_position(clip, fraction, bone):
    sample = min(fraction*len(clip), len(clip)-1)
    first = int(sample)
    blend = sample-first
    a, b = clip[first][bone], clip[min(first+1, len(clip)-1)][bone]
    return [a[k]+(b[k]-a[k])*blend for k in range(3)]


full_departure = max(math.dist(drop[0][i][:3], drop[-1][i][:3]) for i in roots)
for fraction in (1/16, 1/10):
    departure = max(math.dist(drop[0][i][:3], sample_position(drop, fraction, i))
                    for i in roots)
    previous = max(math.dist(drop[0][i][:3], sample_position(draw[::-1], fraction, i))
                   for i in roots)
    assert departure > previous*1.8, "Quick YY still lingers in the near-still tail"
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

print(f"PASS: {tested} SPAS triangles; clip metadata, tracks, pullout in view "
      f"(least {least_in_view:.1%} of the gun), holster departure, sprint entry/loop/exit and grips.")
