#!/usr/bin/env python3
"""Bake the SPAS IQM's clips using only Python's stdlib.

Geometry, materials and original clip ranges are retained. All animation
channels are rebuilt from the sources, so repeated bakes do not accumulate
quantization error. Sprint authoring lives in sprint.json; the draw and the
holster in draw.json, each the gun's own path in keys, with the hands' part
in it. No Blender installation is needed; the Blender importer invokes this
too.

The gun's own joint is moved to where gun.json puts it on the gun (reorigin):
its grip, where MW2's gun joint is, so a blend of two poses turns the gun
about its grip. Nothing drawn moves for that: the bind and every clip are
moved alike.

Every clip's rotations are written as continuous tracks (tracks), each
starting within half a turn of where idle's first frame holds its joint, and
view.cfg says so with the line `tracks`: cgame's MW2 mix adds rotations as
they are stored (dev/MW2_VIEWMODEL_ANIM.md). The pullout swings the gun
through more than half a turn, so its track ends on the far side of idle's.
"""
import argparse
import json
import math
from pathlib import Path
import re
import struct

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "assets/source/spas12"
OUTPUT = ROOT / "assets/baseq3/models/weapons2/spas12"
SOURCE_CLIPS = [
    ("idle", "idle.smd", True), ("raise", "draw.smd", False),
    ("fire", "Shoot.smd", False), ("reload_start", "start_reload.smd", False),
    ("reload_loop", "insert.smd", False), ("reload_end", "after_reload.smd", False),
]
SPRINT_NAMES = ("sprint_in", "sprint_loop", "sprint_out")
BAKED_NAMES = SPRINT_NAMES + ("first_raise",)
# The clip draw.json authors, in place of the pack's (draw.smd, 26 frames too).
DRAW_NAME = "raise"


def mul(a, b):
    x, y, z, w = a
    X, Y, Z, W = b
    return (w*X+x*W+y*Z-z*Y, w*Y-x*Z+y*W+z*X,
            w*Z+x*Y-y*X+z*W, w*W-x*X-y*Y-z*Z)


def rotate(q, v):
    result = mul(mul(q, (*v, 0)), (-q[0], -q[1], -q[2], q[3]))
    return result[:3]


def unit(q):
    scale = (1 if q[3] >= 0 else -1) / math.sqrt(sum(v*v for v in q))
    return tuple(v*scale for v in q)


def inverse(q):
    return (-q[0], -q[1], -q[2], q[3])


def turn(axis, degrees):
    """A rotation about a unit axis, on the side its angle says: not unit()'s."""
    half = math.radians(degrees)/2
    return (*[v*math.sin(half) for v in axis], math.cos(half))


def euler(x, y, z):
    return unit(mul(mul((0, 0, math.sin(z/2), math.cos(z/2)),
                        (0, math.sin(y/2), 0, math.cos(y/2))),
                    (math.sin(x/2), 0, 0, math.cos(x/2))))


def skeleton(path):
    nodes, frames = [], []
    section, current = None, None
    for raw in path.read_text().splitlines():
        line = raw.strip()
        if line in ("nodes", "skeleton", "end"):
            section = None if line == "end" else line
        elif section == "nodes":
            m = re.fullmatch(r'(\d+)\s+"(.*)"\s+(-?\d+)', line)
            assert m and int(m[1]) == len(nodes)
            nodes.append((m[2], int(m[3])))
        elif section == "skeleton":
            if line.startswith("time "):
                assert int(line.split()[1]) == len(frames)
                current = list(frames[-1]) if frames else [None]*len(nodes)
                frames.append(current)
            else:
                fields = line.split()
                p = tuple(map(float, fields[1:4]))
                q = euler(*map(float, fields[4:7]))
                # Same reflected axis conversion as import_spas.py:
                # translation (-y,-x,z), quaternion (qy,qx,-qz,qw).
                current[int(fields[0])] = (-p[1], -p[0], p[2],
                                          q[1], q[0], -q[2], q[3], 1., 1., 1.)
    assert nodes and frames and all(all(c is not None for c in f) for f in frames)
    return nodes, frames


def holster_samples(count):
    """The Blender preview's holster: the pack's draw backwards, with a quicker
    departure from ready (import_spas.py). The shipped holster is authored in
    draw.json and does not use this.
    """
    assert count >= 2
    for i in range(count):
        f = i/(count-1)
        sample = f*(2-f)*(count-1)
        first = int(sample)
        yield first, min(first+1, count-1), sample-first


def eased(fraction, span, ease):
    """0 until a span of the clip starts, 1 once it has ended. "out" leaves at
    full speed and settles; "inout" eases both ends.
    """
    start, end = span
    assert 0 <= start < end <= 1
    f = min(1, max(0, (fraction-start)/(end-start)))
    return {"out": 1-(1-f)*(1-f), "inout": f*f*(3-2*f)}[ease]


def keyed(keys, fraction, from_rest):
    """The keys' values at a fraction of the clip: a cubic through them. A key
    is its fraction, then its values. The curve passes a key at the mean of
    the slopes either side of it, arrives at the last key at rest, and leaves
    the first one at rest or already moving at the first stretch's slope.
    """
    assert keys[0][0] == 0 and keys[-1][0] == 1
    assert all(a[0] < b[0] and len(a) == len(b) for a, b in zip(keys, keys[1:]))
    slopes = [[(b[k]-a[k])/(b[0]-a[0]) for k in range(1, len(a))] for a, b in zip(keys, keys[1:])]
    still = [0.0]*(len(keys[0])-1)
    tangents = [still if from_rest else slopes[0]]
    tangents += [[(a+b)/2 for a, b in zip(before, after)] for before, after in zip(slopes, slopes[1:])]
    tangents.append(still)
    i = max(k for k in range(len(keys)-1) if keys[k][0] <= fraction)
    width = keys[i+1][0]-keys[i][0]
    t = (fraction-keys[i][0])/width
    return [(2*t**3-3*t**2+1)*a + (t**3-2*t**2+t)*width*ma + (-2*t**3+3*t**2)*b + (t**3-t**2)*width*mb
            for a, b, ma, mb in zip(keys[i][1:], keys[i+1][1:], tangents[i], tangents[i+1])]


def swing(over, side, cant):
    """The gun's rotation from where idle holds it: canted about its barrel
    (+X), turned to a side (about +Z) and swung over (about +Y; 0 is idle's
    hold, -90 the muzzle straight up, -180 the gun upside down and pointing
    back). On the side its angles say: not unit()'s.
    """
    return mul(mul(turn((0, 1, 0), over), turn((0, 0, 1), side)), turn((1, 0, 0), cant))


def part_way(q, share):
    """A share of a rotation, from none of it, the short way."""
    q = unit(q)
    angle = math.acos(min(1, q[3]))
    if angle < 1e-9:
        return (0.0, 0.0, 0.0, 1.0)
    scale = math.sin(angle*share)/math.sin(angle)
    return (*[v*scale for v in q[:3]], math.cos(angle*share))


def gun_clip(nodes, idle, recipe, name):
    """The draw, or the holster: the gun on its own path, and the hands.

    The gun's joint (gun.json's, at its grip) is keyed: how far it is swung
    over, turned and canted from idle's hold (swing), and where it is from
    idle's place. The pullout starts behind the shoulder with the gun upside
    down, comes over the top muzzle first, down level on its side, and rolls
    upright into idle's hold; the holster goes back up and over.

    The hands are the pack's two arms, each a root of its own. The trigger
    hand stays on the grip: its arm turns and moves as the gun does. No arm
    can swing as far as a gun can be swung, so past `reach` the arms' swing
    falls behind the gun's and never passes `limit`: every joint of an arm
    stays within half a turn of idle's hold, and only the gun's own goes
    through it. The support hand is on the gun for a part of the clip only:
    off it, it waits `away` from where idle holds it, and comes on over
    `span`, its wrist straight to its place on the gun.

    The loose shell idle parks behind the eye stays parked there. Authored
    pose data: no gameplay time, note or state is in it.
    """
    part = recipe[name]
    count = recipe["frames"]
    names = [n for n, _ in nodes]
    gun = names.index(recipe["gun"])
    hands = recipe["hands"]
    support = recipe["support"]
    assert nodes[gun][1] < 0 and 0 < hands["reach"] < hands["limit"] < 180
    assert all(nodes[names.index(n)][1] < 0 for n in support["joints"])
    assert all(nodes[names.index(n)][1] == gun for n in recipe["parked"])
    pivot = idle[gun][:3]
    world = []
    for (_, parent), c in zip(nodes, idle):
        if parent < 0:
            world.append((c[:3], c[3:7]))
        else:
            p, q = world[parent]
            world.append((tuple(a+b for a, b in zip(p, rotate(q, c[:3]))), mul(q, c[3:7])))
    wrist = world[names.index(support["wrist"])][0]

    def about(q, at, point):
        """A point of idle's pose, turned by q about the gun's joint, the joint at `at`."""
        turned = rotate(q, [point[k]-pivot[k] for k in range(3)])
        return [at[k]+turned[k] for k in range(3)]

    result = []
    for i in range(count):
        f = i/(count-1)
        over, side, cant, *offset = keyed(part["gun"], f, part["from_rest"])
        at = [pivot[k]+offset[k] for k in range(3)]
        q = swing(over, side, cant)
        reach, limit = hands["reach"], hands["limit"]
        if abs(over) > reach:
            over = math.copysign(reach+(limit-reach)*math.tanh((abs(over)-reach)/(limit-reach)), over)
        arm = unit(swing(over, side, cant))
        on = eased(f, part["support"]["span"], part["support"]["ease"])
        if part["support"]["leaves"]:
            on = 1-on
        partly = part_way(arm, on)
        held = about(arm, at, wrist)
        held = [wrist[k]+support["away"][k]+(held[k]-wrist[k]-support["away"][k])*on for k in range(3)]
        frame = []
        for (label, parent), c in zip(nodes, idle):
            if label == recipe["gun"]:
                frame.append((*at, *mul(q, c[3:7]), *c[7:10]))
            elif label in recipe["parked"]:
                # where idle holds it in the view, whatever the gun does
                place = rotate(inverse(q), [world[names.index(label)][0][k]-at[k] for k in range(3)])
                frame.append((*place, *c[3:]))
            elif parent >= 0:
                frame.append(c)
            elif label in support["joints"]:
                turned = rotate(partly, [c[k]-wrist[k] for k in range(3)])
                frame.append((*[held[k]+turned[k] for k in range(3)], *unit(mul(partly, c[3:7])), *c[7:10]))
            else:
                frame.append((*about(arm, at, c[:3]), *unit(mul(arm, c[3:7])), *c[7:10]))
        result.append(frame)
    return result


def reorigin(nodes, frame, gun, origin):
    """The same pose with the gun's joint moved to `origin`, a place in the
    joint's own frame: the joint goes there and its children are told so.
    Nothing drawn moves when the bind and every clip are moved alike.
    """
    c = frame[gun]
    moved = rotate(c[3:7], origin)
    result = list(frame)
    result[gun] = (*[c[k]+moved[k] for k in range(3)], *c[3:])
    for i, (_, parent) in enumerate(nodes):
        if parent == gun:
            result[i] = (*[frame[i][k]-origin[k] for k in range(3)], *frame[i][3:])
    return result


def tracks(poses, zero):
    """One clip's rotations as continuous tracks. MW2's mix adds rotations as
    they are stored, so which of q and -q a key is stored as is part of the
    clip: the first key is the one within half a turn of its joint's zero, and
    each later key is on the side of the one before it. Two clips whose first
    frames hold a joint on opposite sides of the half turn from its zero are
    therefore stored on opposite sides, and that mix takes the joint between
    them the long way round.
    """
    result = []
    for pose in poses:
        frame = []
        for i, c in enumerate(pose):
            scale = 1/math.sqrt(sum(v*v for v in c[3:7]))
            q = [v*scale for v in c[3:7]]
            before = result[-1][i][3:7] if result else zero[i]
            if sum(a*b for a, b in zip(q, before)) < 0:
                q = [-v for v in q]
            frame.append((*c[:3], *q, *c[7:]))
        result.append(frame)
    return result


def sprint_clips(nodes, idle, recipe):
    pivot = recipe["pivot"]
    stowed = recipe.get("stowed_offsets", {})
    assert all(any(name == key and parent >= 0 for name, parent in nodes) for key in stowed)
    pitch, yaw, roll = map(math.radians, recipe["pitch_yaw_roll"])
    carry = euler(roll, pitch, yaw)
    angle = math.acos(min(1, max(-1, carry[3])))

    def turn_forearms(frame, fraction):
        # Swing an elbow around its wrist, then compensate the wrist's local
        # transform. The hand/fingers keep exactly the same world-space grip.
        # This is authored pose data, not a runtime IK or gameplay rule.
        indices = {name: i for i, (name, _) in enumerate(nodes)}
        for adjustment in recipe.get("forearm_turns", []):
            arm, hand = (indices[adjustment[key]] for key in ("forearm", "hand"))
            assert nodes[hand][1] == arm and nodes[arm][1] >= 0
            world = []
            for (_, parent), c in zip(nodes, frame):
                if parent < 0:
                    world.append((c[:3], c[3:7]))
                else:
                    p, q = world[parent]
                    world.append((tuple(a+b for a, b in zip(p, rotate(q, c[:3]))), mul(q, c[3:7])))
            wrist, wrist_q = world[hand]
            elbow, elbow_q = world[arm]
            pitch, yaw, roll = [math.radians(v)*fraction for v in adjustment["pitch_yaw_roll"]]
            turn = euler(roll, pitch, yaw)
            elbow = tuple(a+b for a, b in zip(wrist, rotate(turn, tuple(a-b for a, b in zip(elbow, wrist)))))
            elbow_q = unit(mul(turn, elbow_q))
            for index, position, rotation, parent in (
                    (arm, elbow, elbow_q, world[nodes[arm][1]]),
                    (hand, wrist, wrist_q, (elbow, elbow_q))):
                p, q = parent
                inverse = (-q[0], -q[1], -q[2], q[3])
                local = rotate(inverse, tuple(a-b for a, b in zip(position, p)))
                frame[index] = (*local, *unit(mul(inverse, rotation)), *frame[index][7:])
        return frame

    def pose(fraction, phase=0):
        # Quaternion interpolation keeps the gun and both hands as one rig.
        f = fraction*fraction*(3-2*fraction)
        scale = math.sin(angle*f)/math.sin(angle) if angle else 0
        q = (*[v*scale for v in carry[:3]], math.cos(angle*f))
        wave = math.sin(phase)
        sway = [math.radians(v)*wave for v in recipe["sway_pitch_yaw_roll"]]
        q = unit(mul(euler(sway[2], sway[0], sway[1]), q))
        rp = rotate(q, pivot)
        offset = [pivot[k]-rp[k]+f*recipe["offset"][k]+recipe["bob"][k]*wave
                  for k in range(3)]
        result = []
        for (name, parent), c in zip(nodes, idle):
            if parent >= 0:
                # The loose reload shell and its holder normally sit behind
                # the eye. Keep them behind the gun as it turns across the
                # view; the hands and working gun joints retain their grip.
                delta = stowed.get(name, (0, 0, 0))
                result.append((*[c[k]+f*delta[k] for k in range(3)], *c[3:]))
            else:
                p = rotate(q, c[:3])
                result.append((*[p[k]+offset[k] for k in range(3)],
                               *unit(mul(q, c[3:7])), *c[7:10]))
        return turn_forearms(result, f)

    result = []
    for name, duration in zip(SPRINT_NAMES, (recipe["in_ms"], recipe["loop_ms"], recipe["out_ms"])):
        count = max(2, round(duration*recipe["fps"]/1000))
        if name == "sprint_loop":
            frames = [pose(1, 2*math.pi*i/count) for i in range(count)]
        else:
            frames = [pose(i/(count-1) if name == "sprint_in" else 1-i/(count-1))
                      for i in range(count)]
        result.append((name, frames, count*1000/duration, name == "sprint_loop"))
    return result


def build(model=None, config=None):
    model = (OUTPUT / "view.iqm").read_bytes() if model is None else model
    config = (OUTPUT / "view.cfg").read_text() if config is None else config
    h = list(struct.unpack_from("<27I", model, 16))
    assert model[:16] == b"INTERQUAKEMODEL\0" and h[0] == 2 and h[1] == len(model)
    assert h[12] == h[23] == h[24] == h[25] == h[26] == 0  # this export has no extensions
    text = model[h[4]:h[4]+h[3]]

    def label(offset):
        return text[offset:].split(b"\0", 1)[0].decode()

    joints = [struct.unpack_from("<Ii10f", model, h[14]+48*i) for i in range(h[13])]
    metadata = [struct.unpack_from("<3IfI", model, h[18]+20*i) for i in range(h[17])]
    rates = {label(a[0]): a[3] for a in metadata}
    configured = {}
    for line in config.splitlines():
        fields = line.split("//", 1)[0].split()
        if len(fields) == 5:
            name, first, count, fps, loop = fields
            configured[name] = (int(first), int(count), float(fps), int(loop))
    old_sprint = [a[0] for a in metadata if label(a[0]) in BAKED_NAMES]
    text = bytearray(text[:min(old_sprint)] if old_sprint else text)

    # The gun's own joint goes where gun.json puts it on the gun. The bind is
    # the reference pose's, so a bake over an earlier bake moves nothing
    # twice; the muzzle's joint, which the importer adds, is moved by what
    # the joint table at hand has not been moved yet.
    gun = json.loads((SOURCE / "gun.json").read_text())
    nodes, reference = skeleton(SOURCE / "Ref.smd")
    assert nodes == [(label(j[0]), j[1]) for j in joints[:-1]]
    assert label(joints[-1][0]) == "tag_flash" and joints[-1][1] == 0
    base = [name for name, _ in nodes].index(gun["joint"])
    origin = gun["origin"]
    assert nodes[base][1] < 0 and joints[-1][1] == base
    bind = reorigin(nodes, reference[0], base, origin)
    applied = rotate(inverse(reference[0][base][3:7]),
                     [a-b for a, b in zip(joints[base][2:5], reference[0][base][:3])])
    owed = [0.0 if abs(o-a) < 1e-4 else o-a for o, a in zip(origin, applied)]
    for i, j in enumerate(joints[:-1]):
        assert abs(sum(a*b for a, b in zip(j[5:9], bind[i][3:7]))) > 1-1e-6, "the bind is not Ref.smd's"
        moved = i == base or nodes[i][1] == base
        assert moved or all(abs(a-b) < 1e-3 for a, b in zip(j[2:5], bind[i][:3])), "the bind is not Ref.smd's"
        if moved:
            joints[i] = (*j[:2], *struct.unpack("<3f", struct.pack("<3f", *bind[i][:3])), *j[5:])
    joints[-1] = (*joints[-1][:2], *[v-o for v, o in zip(joints[-1][2:5], owed)], *joints[-1][5:])
    flash = joints[-1][2:]

    clips = []
    recipe = json.loads((SOURCE / "draw.json").read_text())
    assert recipe["gun"] == gun["joint"]
    for name, filename, loop in SOURCE_CLIPS:
        clip_nodes, frames = skeleton(SOURCE / filename)
        assert clip_nodes == nodes
        frames = [reorigin(nodes, frame, base, origin) for frame in frames]
        if name == DRAW_NAME:
            # The draw is authored from idle's hold (draw.json), as the sprint is.
            frames = gun_clip(nodes, clips[0][1][0], recipe, "raise")
        clips.append((name, frames, rates[name], loop))
    draw = dict((clip[0], clip[1]) for clip in clips)[DRAW_NAME]
    clips.append(("drop", gun_clip(nodes, clips[0][1][0], recipe, "drop"), rates["drop"], False))
    clips.extend(sprint_clips(nodes, clips[0][1][0], json.loads((SOURCE / "sprint.json").read_text())))
    recipe = json.loads((SOURCE / "first_raise.json").read_text())
    deployment = []
    for segment in recipe["segments"]:
        if segment["source"] == DRAW_NAME:
            poses = draw
        else:
            segment_nodes, poses = skeleton(SOURCE / segment["source"])
            assert segment_nodes == nodes
            poses = [reorigin(nodes, frame, base, origin) for frame in poses]
        deployment.extend(poses[segment["start"]:segment.get("end")])
    clips.append(("first_raise", deployment, len(deployment)*1000/recipe["duration_ms"], False))
    # A joint's zero: where idle's first frame holds it (tracks).
    zero = [unit(c[3:7]) for c in clips[0][1][0]] + [unit(flash[3:7])]
    frames, anims, rows = [], [], []
    for name, poses, fps, loop in clips:
        poses = tracks([list(pose)+[flash] for pose in poses], zero)
        if name not in BAKED_NAMES:
            # Preserve hand-tuned rates and comments in the existing table.
            # A changed source frame layout needs an explicit table review,
            # not a silent overwrite of the author's non-sprint clip ranges.
            first, count, fps, loop = configured[name]
            assert (first, count) == (len(frames), len(poses)), \
                f"Review {name} in view.cfg against view.generated.cfg before rebaking"
        assert math.isfinite(fps) and fps > 0
        encoded = name.encode()+b"\0"
        name_offset = text.find(encoded)
        if name_offset < 0:
            name_offset = len(text)
            text.extend(encoded)
        anims.append((name_offset, len(frames), len(poses), fps, int(loop)))
        rows.append(f"{name} {len(frames)} {len(poses)} {fps:.8g} {int(loop)}")
        frames.extend(poses)

    offsets, scales, masks = [], [], []
    for bone in range(len(joints)):
        lo = [min(f[bone][k] for f in frames) for k in range(10)]
        hi = [max(f[bone][k] for f in frames) for k in range(10)]
        scale = [(b-a)/65535 if b-a > 1e-7 else 0 for a, b in zip(lo, hi)]
        offsets.append(lo)
        scales.append(scale)
        masks.append(sum(1 << k for k in range(10) if scale[k]))
    packed = bytearray()
    for frame in frames:
        for bone, c in enumerate(frame):
            for k in range(10):
                if scales[bone][k]:
                    value = round((c[k]-offsets[bone][k])/scales[bone][k])
                    packed.extend(struct.pack("<H", max(0, min(65535, value))))

    # The largest bind-local point plus the largest posed joint displacement
    # bounds every weighted vertex (all source scales are unit). This is a
    # conservative viewmodel box, including all clips and their layer blends.
    def world(frame):
        result = []
        for j, c in zip(joints, frame):
            assert all(abs(v-1) < .0001 for v in c[7:10])
            if j[1] < 0:
                result.append((c[:3], c[3:7]))
            else:
                pp, pq = result[j[1]]
                t = rotate(pq, c[:3])
                result.append((tuple(pp[k]+t[k] for k in range(3)), mul(pq, c[3:7])))
        return result

    def length(v):
        return math.sqrt(sum(x*x for x in v))

    bind_radius = max(length(p) for p, _ in world([j[2:] for j in joints]))
    posed_radius = max(length(p) for f in frames for p, _ in world(f))
    for i in range(h[7]):
        kind, flags, fmt, size, offset = struct.unpack_from("<5I", model, h[9]+20*i)
        if kind == 0:
            assert fmt == 7 and size == 3
            vertex_radius = max(length(v) for v in struct.iter_unpack("<3f", model[offset:offset+12*h[8]]))
    radius = math.ceil(bind_radius+posed_radius+vertex_radius+1)

    # Retain the export's geometry. Do not append to an earlier generated
    # animation section: repeated runs must be byte-identical. The joint table
    # is written again: the gun's joint and its children are where gun.json
    # has them.
    data = bytearray(model[:h[14]])
    data.extend(b"".join(struct.pack("<Ii10f", *j) for j in joints))
    assert len(data) == h[14]+48*h[13]

    def append(blob):
        data.extend(b"\0" * (-len(data) % 4))
        offset = len(data)
        data.extend(blob)
        return offset

    h[3], h[4] = len(text), append(text)
    h[15], h[16] = len(joints), append(b"".join(
        struct.pack("<iI20f", j[1], masks[i], *offsets[i], *scales[i]) for i, j in enumerate(joints)))
    h[17], h[18] = len(anims), append(b"".join(struct.pack("<3IfI", *a) for a in anims))
    h[19], h[20], h[21] = len(frames), sum(m.bit_count() for m in masks), append(packed)
    h[22] = append(struct.pack("<8f", *([-radius]*3+[radius]*3+[radius, radius]))*len(frames))
    h[1] = len(data)
    data[:124] = struct.pack("<16s27I", b"INTERQUAKEMODEL\0", *h)
    by_name = {r.split()[0]: r for r in rows}
    lines, used = [], set()
    for line in config.splitlines():
        fields = line.split("//", 1)[0].split()
        if fields and fields[0] in BAKED_NAMES:
            line = by_name[fields[0]]
            used.add(fields[0])
        lines.append(line)
    lines.extend(by_name[name] for name in BAKED_NAMES if name not in used)
    # The rotations above are continuous tracks: cgame's MW2 mix reads this line.
    if not any(line.split("//", 1)[0].split() == ["tracks"] for line in lines):
        lines.append("tracks")
    return bytes(data), "\n".join(lines)+"\n"


def write(check=False):
    model, config = build()
    for path, data in ((OUTPUT / "view.iqm", model), (OUTPUT / "view.cfg", config.encode())):
        if check:
            assert path.read_bytes() == data, f"Stale sprint export: {path}"
        else:
            path.write_bytes(data)
    print("SPAS sprint entry/carry/exit: " + ("verified" if check else "baked"))
    return model, config


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    write(parser.parse_args().check)
