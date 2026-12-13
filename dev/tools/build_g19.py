#!/usr/bin/env python3
"""Generate the original Peace G19 models, clips, materials and shared timing data."""
import argparse
import io
import json
import math
import random
import struct
import wave
from pathlib import Path

import build_m40a3 as art
import build_throwingknife as knife_art
from build_spas_sprint import keyed

ROOT = Path(__file__).resolve().parents[2]
SOURCE = 'assets/source/g19/weapon.json'
MODELS = 'assets/baseq3/models/weapons2/g19/'
GUN = (14, -3, -3.5)
THUMB = (-2.5, 1.4, -1.8)
LEVER = (-2.9, .85, .35)
NODES = [
    ('gun', -1, GUN),
    ('slide', 0, (0, 0, .8)),
    ('magazine', 0, (-1, 0, -3)),
    ('thumb', 0, THUMB),
    ('tag_flash', 0, (10, 0, .8)),
    ('selector', 0, LEVER),
]
# The left forearm crosses under the pistol. The blade sits on the player's
# right (-Y) and points forward along the barrel (+X).
ELBOW = (-5.3, 10.5, -5.9)
GRIP = (.9, -3.6, -4.15)
WRIST = (.2, -2.5, -4.42)
# The hand hangs on the wrist. The blade has a joint of its own under the gun's,
# as MW2's tag_knife hangs under j_gun, and every frame keys it into the hand.
KNIFE_NODES = NODES + [
    ('support_arm', 0, ELBOW),
    ('support_wrist', len(NODES), art.sub(WRIST, ELBOW)),
    ('support_knife', 0, GRIP),
]
ARM_JOINT, WRIST_JOINT, KNIFE_JOINT = len(NODES), len(NODES) + 1, len(NODES) + 2
COLORS = {
    'metal': (.19, .21, .22), 'steel': (.44, .47, .48),
    'rubber': (.065, .078, .07), 'stock': (.14, .17, .14), 'fabric': (.17, .19, .16),
}


def wrist_turn(v, pitch):
    """Pitch a vector about +Y, as the wrist joint's rotation does."""
    x, y, z = v
    c, s = math.cos(math.radians(pitch)), math.sin(math.radians(pitch))
    return (x*c + z*s, y, z*c - x*s)


def tactical_knife(m, zero):
    arm, wrist_joint = ARM_JOINT, WRIST_JOINT
    m.rod('fabric', (-9, 16, -7), ELBOW, 1.65, 1.38, sides=12)
    m.rod('fabric', ELBOW, WRIST, 1.45, .86, joint=arm, sides=12)
    m.rod('stock', art.add(WRIST, (-.35, .65, -.13)), WRIST, 1.04, .94, joint=arm)
    m.rod('rubber', WRIST, GRIP, .93, .90, joint=wrist_joint)
    # The fingers wrap across the handle, with the pinky on the blade side.
    def grip_point(x, y, z):
        return art.add(GRIP, (x, y, z))
    for i, x in enumerate((-.95, -.32, .32, .93)):
        r = .29 if i == 3 else .35
        m.rod('rubber', grip_point(x, .65, .25), grip_point(x, -.68, .18), r, joint=wrist_joint)
        m.rod('rubber', grip_point(x, -.68, .18), grip_point(x, -.54, -.46), r, r*.80, joint=wrist_joint)
    m.rod('rubber', grip_point(-1.25, .52, .55), grip_point(-.72, -.38, .60), .39, .32, joint=wrist_joint)
    # Reuse Peace's faceted blade and grip. Its original handle center is x=-3.5.
    materials = {'coat':'metal', 'edge':'steel', 'tang':'steel', 'grip':'rubber',
                 'rib':'stock', 'pin':'steel'}
    # Cant the flat so its bevel reads against the sleeve at hip and ADS.
    roll = math.radians(38)
    for material, (vertices, triangles) in knife_art.knife().parts.items():
        # Where the blade rests in the hand, then turned about its own joint to
        # that joint's zero (knife_zero): every clip's rotation turns it back.
        points = [grip_point(*wrist_turn(((x+3.5)*.84, .84*(y*math.cos(roll)-z*math.sin(roll)),
                                          .84*(y*math.sin(roll)+z*math.cos(roll))), zero))
                  for (x,y,z), _ in vertices]
        for triangle in triangles:
            m.face(materials[material], KNIFE_JOINT, [points[i] for i in triangle])


def wrist_pitch(clip, t, data):
    """Where a clip shows the wrist, in degrees of pitch from where it rests."""
    # The hand comes into view with the wrist cocked right over, the blade's
    # point up and back, and the draw swings it forward into its hold:
    # support_wrist.draw's keys, a fraction of the draw and the pitch there,
    # with a smooth curve through them (keyed). The holster is the draw run
    # backwards. The sprint carry tucks the wrist the other way, from rest and
    # back to it. Every other clip rests.
    wrist = data['support_wrist']
    if clip in ('raise', 'drop'):
        return keyed(wrist['draw'], t if clip == 'raise' else 1 - t, True)[0]
    if clip.startswith('sprint'):
        carry = 1 if clip == 'sprint_loop' else art.ease(t if clip == 'sprint_in' else 1 - t)
        return wrist['sprint_pitch'] * carry
    return 0


def knife_zero(data):
    """The blade's joint's zero: the pitch its mesh is built at, counted from
    where the blade rests, which every clip's rotation is counted from. It is
    just short of half a turn from the rest. art.iqm stores a clip's first key
    within half a turn of the zero and every later key on the side of the one
    before (art.tracks), so the zero decides which side of idle a clip is
    stored on. Idle, the holster, the shot, the reload, the SF and the sprint's
    three start at the rest, inside the half turn, and none of them takes the
    blade as far again from there: they are stored on idle's side throughout.
    The draw starts cocked right over, past the half turn from the zero, so
    its first key is stored the other way round and every key after follows
    it: the draw is on the far side of idle on every frame, and ends in
    idle's hold written the other way. That is how MW2's tactical knife
    pistol stores tag_knife: usp_tactical_mp's pullout on the far side of its
    idle on every frame, the last one idle's hold written the other way, and
    its putaway, its sprint's three, its shot and its reload on idle's side
    (dev/MW2_VIEWMODEL_ANIM.md).
    Nothing shows it until MW2's forced idle adds the draw to idle without
    asking (cg_anim.c): then the blade goes the rest of a full turn, on round
    the way the cock took it, while the hand, whose joint rests at its own
    zero, comes home the short way. That is MW2's tac flip."""
    return data['support_knife']['zero']


def support_pose(clip, t, data):
    """The arm, the wrist, and the blade keyed where the wrist holds it."""
    pitch = wrist_pitch(clip, t, data)
    return [art.channels(ELBOW),
            art.channels(art.sub(WRIST, ELBOW), (0, pitch, 0)),
            art.channels(art.add(WRIST, wrist_turn(art.sub(GRIP, WRIST), pitch)),
                         (0, pitch - knife_zero(data), 0))]


def geometry(hands=True, fitted=False, knife=False, zero=0):
    m = art.Mesh(GUN)
    # A beveled slide, open muzzle, undercut polymer frame and angled grip.
    m.loft('metal', [(-3, 0, 0.8, 0.65, 0.65), (-2.6, 0, 0.8, 0.82, 0.78), (8.9, 0, 0.8, 0.82, 0.78), (9.5, 0, 0.8, 0.65, 0.65)], joint=1, sides=8)
    m.loft('rubber', [(9.5, 0, 0.8, 0.46, 0.46), (9.6, 0, 0.8, 0.46, 0.46)], sides=16)
    m.loft('steel', [(9.55, 0, 0.8, 0.48, 0.48), (9.7, 0, 0.8, 0.4, 0.4)], sides=16, caps=False)
    m.loft('stock', [(-3, 0, -0.5, 0.65, 0.5), (7.5, 0, -0.5, 0.68, 0.45)], sides=8)
    m.rod('rubber', (-1, 0, -0.8), (-2.6, 0, -5.4), 1.0, 0.85, sides=8)
    m.rod('metal', (-2.6, 0, -5.4), (-2.7, 0, -5.8), 0.9, 0.92, joint=2, sides=8)
    for x in (-2, -1.5, -1, -.5, 0):
        m.rod('rubber', (x, -0.83, 0.3), (x, -0.83, 1.15), 0.04, sides=6)
    for a, b in [((1.4, 0, -.8), (3, 0, -1.6)), ((3, 0, -1.6), (2.6, 0, -3)), ((2.6, 0, -3), (-.5, 0, -3))]:
        m.rod('metal', a, b, 0.17, sides=8)
    m.rod('steel', (1.3, 0, -1), (1.1, 0, -2.3), 0.13, sides=8)
    # An open rear notch and a narrower front post; all ride the slide.
    for x, y, r in [(-2.5, -.45, .16), (-2.5, .45, .16), (8.6, 0, .12)]:
        m.loft('rubber', [(x, y, 1.8, r, 0.24), (x + 0.35, y, 1.8, r, 0.24)], joint=1, sides=8)
    if hands:
        m.rod('fabric', (-10, -1, -13), (-3, -0.3, -3), 1.5, 1.0, sides=12)
        m.rod('rubber', (-3, -0.3, -3), (-1, -0.1, -1.3), 1.0, 0.9, sides=12)
        for z in (-1.9, -2.55, -3.2):
            m.rod('rubber', (-2, -0.95, z), (0.4, -0.7, z), 0.32, sides=10)
        if knife:
            tactical_knife(m, zero)
            if fitted:
                # The pistol hand operates the selector in the supported grip.
                m.rod('rubber', THUMB, (-1.4, 1.05, -1.45), .36, .28, joint=3, sides=10)
        else:
            # The support thumb is its own joint so the sights stay still during a flip.
            m.rod('fabric', (-8, 4, -10), (-2, 2, -3), 1.3, 0.9, sides=12)
            m.rod('rubber', (-2, 2, -3), (-1.2, 1.15, -1.6), 0.9, 0.72, sides=10)
            m.rod('rubber', THUMB, (-1.4, 1.05, -1.45), 0.36, 0.28, joint=3, sides=10)
    if fitted:
        m.rod('steel', LEVER, (-3.7, 1.03, 0.35), 0.22, 0.27, joint=5, sides=8)
    return m


def draw_pose(keys, t):
    for start, end in zip(keys, keys[1:]):
        if t <= end['t']:
            amount = art.ease((t - start['t']) / (end['t'] - start['t']))
            return [
                tuple(a + (b - a) * amount for a, b in zip(start[field], end[field]))
                for field in ('gun_offset', 'gun_angles')
            ]
    raise ValueError(f'Draw keyframes do not cover time {t}')


def pose(name, t, data, auto, knife):
    gun_offset = gun_angles = thumb_offset = thumb_angles = (0, 0, 0)
    slide = magazine = 0
    detent = float(auto)
    if name in ('raise', 'drop'):
        phase = 1 - t if name == 'drop' else t
        if knife:
            # Bring both hands into frame before the wrist finishes its draw.
            phase = min(1, phase / data['support_wrist']['draw_into_view'])
        gun_offset, gun_angles = draw_pose(data['draw'], phase)
    elif name == 'fire':
        kick = math.sin(math.pi * t) ** 2
        gun_offset = (-.6 * kick, 0, .35 * kick)
        gun_angles = (0, -7 * kick, 0)
        slide = -.8 * kick
    elif name == 'reload_loop':
        tilt = math.sin(math.pi * t) ** 2
        gun_angles = (0, -22 * tilt, 13 * tilt)
        magazine = -5 * math.sin(math.pi * min(1, t / .73)) ** 2
    elif name.startswith('sprint'):
        if name == 'sprint_loop':
            carry = 1
            bob = .25 * math.sin(math.tau * t)
        else:
            carry = art.ease(t if name == 'sprint_in' else 1 - t)
            bob = 0
        gun_offset = (0, carry, -2 * carry + bob)
        gun_angles = (12 * carry, -18 * carry, 55 * carry)
    elif name in ('select_auto', 'select_semi'):
        click = data['click_ms'] / data['switch_ms']
        if t < click:
            reach = art.ease(min(1, t / (click - .1)))
        else:
            reach = 1 - art.ease((t - click) / (1 - click))
        thumb_offset = (-.38 * reach, -.25 * reach, 1.9 * reach)
        thumb_angles = (0, -23 * reach, 0)
        detent = art.ease(max(0, min(1, (t - click + .1) / .1)))
        if name == 'select_semi':
            detent = 1 - detent

    return [
        art.channels(art.add(GUN, gun_offset), gun_angles),
        art.channels((slide, 0, .8)),
        art.channels((-1, 0, -3 + magazine)),
        art.channels(art.add(THUMB, thumb_offset), thumb_angles),
        art.channels((10, 0, .8)),
        art.channels(LEVER, (0, 58 * detent, 0)),
    ]


def fire_sound():
    rng = random.Random(915)
    samples = []
    for i in range(8000):
        t = i / 22050
        noise = rng.uniform(-1, 1) * math.exp(-45 * t)
        tone = .5 * math.sin(620 * t) * math.exp(-25 * t)
        samples.append(round(32767 * max(-1, min(1, (noise + tone) * .7))))
    sound = io.BytesIO()
    with wave.open(sound, 'wb') as wav:
        wav.setnchannels(1)
        wav.setsampwidth(2)
        wav.setframerate(22050)
        wav.writeframes(struct.pack(f'<{len(samples)}h', *samples))
    return sound.getvalue()


def icon_pixel(x, y):
    visible = (20 < x < 112 and 15 < y < 29) or (24 < x < 42 and 25 < y < 53)
    return (205, 216, 202, 255 if visible else 0)


def check_knife_sides(animations):
    """The blade is stored on the far side of idle on every frame of the draw,
    which ends in idle's hold written the other way, and on idle's side in
    every other clip, and no other joint is ever on the far side. A retune
    that loses any of it stops here."""
    stored = {name: art.tracks(frames) for name, frames, _, _ in animations}
    rest = stored['idle'][0]
    for name, frames in stored.items():
        for joint in range(len(rest)):
            far = [art.dot(frame[joint][3:7], rest[joint][3:7]) < 0 for frame in frames]
            want = joint == KNIFE_JOINT and name in ('raise', 'first_raise')
            if want and not all(far):
                raise SystemExit(f'G19 knife: {name} does not store the blade on the far side of idle on every frame')
            if not want and any(far):
                raise SystemExit(f'G19 knife: {name} stores joint {joint} on the far side of idle')
            if want and art.dot(frames[-1][joint][3:7], rest[joint][3:7]) > -.9999:
                raise SystemExit(f'G19 knife: {name} does not end in idle\'s hold')


def build():
    data = json.loads((ROOT / SOURCE).read_text())
    # A clip's length here is the time it is authored over. The draw and the
    # holster are authored over the lengths of MW2's tactical USP's pullout and
    # putaway (28 and 30 frames at 30 a second), not the 550 and 449 they are
    # played in: the game fits a clip to its state's time, as MW2 does
    # (GetWeaponAnimRate, iw4x 0x59B1F0), and a forced idle lets it run on at
    # the speed it was authored at (StartWeaponAnim's rate of 1). Every other
    # clip is authored over its own time.
    clips = {
        'idle': 1000, 'raise': data['raise_clip_ms'], 'fire': data['fire_ms'],
        'drop': data['drop_clip_ms'], 'reload_loop': data['reload_ms'],
        'sprint_in': data['sprint_in_ms'], 'sprint_loop': data['sprint_loop_ms'],
        'sprint_out': data['sprint_out_ms'],
        'select_auto': data['switch_ms'], 'select_semi': data['switch_ms'],
    }
    outputs = {}
    for variant in ('view', 'semi', 'auto', 'knife', 'knife_semi', 'knife_auto'):
        knife = variant.startswith('knife')
        auto = variant.endswith('auto')
        fitted = auto or variant.endswith('semi')
        animations = []
        for name, duration in clips.items():
            count = max(2, round(duration * 60 / 1000))
            loop = name in ('idle', 'sprint_loop')
            intervals = count if loop else count - 1
            frames = [pose(name, i / intervals, data, auto, knife) for i in range(count)]
            if knife:
                frames = [frame + support_pose(name, i / intervals, data) for i, frame in enumerate(frames)]
            animations.append((name, frames, 1000 * count / duration, loop))
        model, config = art.iqm(geometry(fitted=fitted, knife=knife, zero=knife_zero(data)), animations,
                                KNIFE_NODES if knife else NODES, 'peace/g19_', SOURCE)
        outputs[MODELS + variant + '.iqm'] = model
        if variant == 'view':
            # Every variant shares these clips, and art.iqm writes each one's
            # rotations as a continuous track: say so, for the blend that
            # depends on it (CG_WeapAnim_RegisterClips).
            outputs[MODELS + 'view.cfg'] = config + b'tracks\n'
        if variant == 'knife':
            check_knife_sides(animations)

    shader = '// Original Peace G19 materials.\n'
    for name, color in COLORS.items():
        rgb = ' '.join(str(v) for v in color)
        shader += (
            f'peace/g19_{name}\n{{\n {{ map $whiteimage\n rgbGen lightingDiffuse\n }}\n'
            f' {{ map $whiteimage\n blendFunc GL_DST_COLOR GL_ZERO\n rgbGen const ( {rgb} )\n }}\n}}\n'
        )
    defines = ('mag_size', 'reserve', 'damage', 'raise_ms', 'drop_ms', 'quick_raise_ms',
               'fire_ms', 'reload_ms', 'mag_in_ms', 'sprint_in_ms', 'sprint_out_ms',
               'click_ms', 'switch_ms')
    header = f'/* Generated from {SOURCE}. */\n'
    header += ''.join(f'#define G19_{key.upper()} {data[key]}\n' for key in defines)
    header += (f'#define G19_ARM_JOINT {ARM_JOINT}\n'
               f'#define G19_WRIST_JOINT {WRIST_JOINT}\n'
               f'#define G19_KNIFE_JOINT {KNIFE_JOINT}\n')
    outputs.update({
        MODELS + 'world.md3': art.md3(geometry(False), 'peace/g19_', GUN, (10, 0, .8), 'Peace original G19'),
        MODELS + 'view.sights': (
            b'// Eye behind the rear notch, clear of the near plane.\n'
            b'iron 5 -3 -1.46 0 0 0\ntiming 150 150\nzoomfov 50\n'
        ),
        'assets/baseq3/scripts/peace_g19.shader': shader.encode(),
        'assets/baseq3/icons/peace_g19.tga': art.tga(128, 64, icon_pixel),
        'assets/baseq3/sound/weapons/g19/fire.wav': fire_sound(),
        'code/game/bg_g19_data.h': header.encode(),
    })
    return outputs


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true')
    args = parser.parse_args()
    for name, data in build().items():
        path = ROOT / name
        if args.check:
            if path.read_bytes() != data:
                raise SystemExit(f'Stale generated asset: {name}')
        else:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
    print('PASS: G19 source and assets agree' if args.check else 'Built original G19')
