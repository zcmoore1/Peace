#!/usr/bin/env python3
"""mw2_xanim.py -- read MW2's animations and skeletons as the game stores them.

  python3 dev/tools/mw2_xanim.py SOURCE list [PREFIX]       what is there
  python3 dev/tools/mw2_xanim.py SOURCE show CLIP           every joint's track
  python3 dev/tools/mw2_xanim.py SOURCE sides CLIP IDLE     which side of IDLE's rotation CLIP stores each joint on
  python3 dev/tools/mw2_xanim.py SOURCE mix CLIP IDLE [--from FRAME] [--time SECONDS]
                                 [--world JOINT ...] [--model SKELETON ...]
                                                            MW2's forced idle begun while CLIP shows FRAME
  python3 dev/tools/mw2_xanim.py SOURCE json CLIP [...]     the decoded tracks, for other tools
  python3 dev/tools/mw2_xanim.py SOURCE rule                how the converter chose each stored side
  python3 dev/tools/mw2_xanim.py SOURCE check               decode everything and say what did not fit
  python3 dev/tools/mw2_xanim.py REPORT mentions            the names the dump found outside any asset it knows
  python3 dev/tools/mw2_xanim.py REPORT catalog [TEXT]      every view model animation and skeleton the zones
                                                            the dump read hold, by name

SOURCE is a zone file (.ff), an inflated zone, or the report dev/tools/mw2_animdump.ps1 writes
from the owner's own install. Nothing here is MW2's data: it only reads it.

A zone file is 21 bytes of header (version 276) and one zlib stream. In an unsigned zone
(IWffu100: single player's and IW4x's) the stream follows the header. A signed zone (IWff0100:
multiplayer's, common_mp.ff among them) is taken from there in blocks of 0x2000 bytes, as MW2's
own loader takes it (iw4x.exe 0x5BA560 and its twin 0x5B9870; the first block, 0x5BA3E0 and
0x5B96F0): first the auth header, which starts IWffs100, then groups of one block of 0x100
hashes and up to 0x100 blocks of the stream. Nothing is encrypted, and no hash or signature is
checked here. In the inflated
zone an asset's struct is followed at once by what its pointers name, in the order the game's
loader takes them, with no padding. Layouts and that order are IW4x's (iw4x-client
src/Game/Structs.hpp: XAnimParts, 88 bytes; XModel, 304; AssetInterfaces/IXAnimParts.cpp and
IXModel.cpp). How the keys are packed is read from MW2's own decoder, iw4x.exe 0x656970 (frame
numbers in bytes, clips of up to 255 frames) and 0x657B20 (in shorts), with their key lookup
0x654240 / 0x654320 and translation 0x653FB0: a rotation is int16s over 32767 (0x719BB8), two
keys are mixed in a straight line with no test of which of q and -q either is, and so are two
clips (CLAUDE.md, "The turns emerge from the mix"). dev/MW2_VIEWMODEL_ANIM.md, "Reading MW2's
animations", has the whole format and what it showed.
"""
import base64
import json
import math
import os
import re
import struct
import sys
import zlib

PART = ['NO_QUAT', 'HALF_QUAT', 'FULL_QUAT', 'HALF_QUAT_NO_SIZE', 'FULL_QUAT_NO_SIZE',
        'SMALL_TRANS', 'TRANS', 'TRANS_NO_SIZE', 'NO_TRANS', 'ALL']
INLINE = 0xFFFFFFFF             # a pointer whose data follows in the stream
ANIM_SIZE = 88                  # XAnimParts
MODEL_SIZE = 304                # XModel
Q = 1.0 / 32767.0               # iw4x.exe 0x719BB8
IDENTITY = (0.0, 0.0, 0.0, 1.0)
NAME = re.compile(rb'[A-Za-z0-9_@\-\.\$\+/]{3,100}')

BLOCK = 0x2000                  # a signed zone is taken in blocks of this many bytes, iw4x.exe 0x5BA560
GROUP_BLOCKS = 0x100            # blocks of its stream that follow each block of their hashes
AUTH_START = b'IWffs100'        # what a signed zone's first block starts with, 0x5BA3E0

FORCED_IDLE_TIME = 0.5          # WeaponRunXModelAnims, iw4x.exe 0x59B5E0
FIRST_WEIGHT = 0.001            # a weight of exactly 0 starts at this much of its goal, 0x652380


# ---- rotations, (x, y, z, w) ----

def qdot(a, b):
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3]


def qnorm(a):
    n = math.sqrt(qdot(a, a))
    if n == 0.0:
        return IDENTITY
    return (a[0] / n, a[1] / n, a[2] / n, a[3] / n)


def qmul(a, b):
    """The rotation b, then a."""
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def qangle(a, b):
    """Degrees between two rotations, whichever of q and -q each is stored as."""
    d = abs(qdot(qnorm(a), qnorm(b)))
    return math.degrees(2.0 * math.acos(min(1.0, d)))


# ---- what a source holds ----

class Zone:
    def __init__(self, name, strings):
        self.name = name
        self.strings = strings          # script strings: joint and note names are numbers into it

    def string(self, i):
        if 0 <= i < len(self.strings) and self.strings[i] is not None:
            return self.strings[i]
        return 'string_%d' % i


class Anim:
    """One XAnimParts. quat[i] and trans[i] are joint i's (frames, keys); trans[i] is None for a
    joint the clip does not move."""


class Model:
    """An XModel's skeleton: joints, parents (an index, None for a root), and each joint's rotation
    and offset from its parent in the model's own pose."""


class Library:
    def __init__(self):
        self.zones = []
        self.anims = []
        self.models = []
        self.contexts = []              # (zone, offset, bytes): a name the dump found in no asset it knows
        self.catalog = []               # ('animation' or 'skeleton', name): what the zones a dump read hold
        self.notes = []

    def anim(self, name):
        found = [a for a in self.anims if a.name.lower() == name.lower()]
        if not found:
            close = sorted(set(a.name for a in self.anims if name.lower() in a.name.lower()))
            raise SystemExit('no animation %s%s' % (name, ('; there is ' + ', '.join(close[:12])) if close else ''))
        return found[0]

    def model(self, name):
        found = [m for m in self.models if m.name.lower() == name.lower()]
        if not found:
            raise SystemExit('no skeleton %s; there is %s' % (name, ', '.join(sorted(set(m.name for m in self.models))) or 'none'))
        return found[0]


# ---- reading ----

def read_anim(z, s, zone):
    """The XAnimParts whose struct is at s, decoded."""
    a = Anim()
    a.zone, a.offset = zone, s
    (name_ptr, a.dataByteCount, a.dataShortCount, a.dataIntCount, a.randomDataByteCount,
     a.randomDataIntCount, a.numframes, a.flags) = struct.unpack_from('<IHHHHHHB', z, s)
    a.boneCount = list(z[s + 0x11:s + 0x1B])
    a.notifyCount, a.assetType, a.isDefault = z[s + 0x1B], z[s + 0x1C], z[s + 0x1D]
    a.randomDataShortCount, a.indexCount = struct.unpack_from('<II', z, s + 0x20)
    a.framerate, a.frequency = struct.unpack_from('<ff', z, s + 0x28)
    (p_names, p_byte, p_short, p_int, p_rshort, p_rbyte, p_rint, p_indices, p_notify,
     p_delta) = struct.unpack_from('<10I', z, s + 0x30)
    a.loop = bool(a.flags & 1)
    pos = s + ANIM_SIZE
    e = z.index(b'\0', pos)
    a.name = z[pos:e].decode('latin-1')
    pos = e + 1
    count = a.boneCount[9]
    a.names = []
    if p_names == INLINE:
        a.names = list(struct.unpack_from('<%dH' % count, z, pos))
        pos += 2 * count
    a.joints = [zone.string(i) for i in a.names] if a.names else ['joint_%d' % i for i in range(count)]
    a.notify = []
    if p_notify == INLINE:
        for i in range(a.notifyCount):
            n, t = struct.unpack_from('<Hxxf', z, pos)
            pos += 8
            a.notify.append((zone.string(n), t))
    a.delta = None
    if p_delta == INLINE:
        pos, a.delta = read_delta(z, pos, a.numframes)

    def take(ptr, n, size):
        nonlocal pos
        if ptr != INLINE:
            return b''
        b = bytes(z[pos:pos + n * size])
        pos += n * size
        return b
    a.dataByte = take(p_byte, a.dataByteCount, 1)
    a.dataShort = take(p_short, a.dataShortCount, 2)
    a.dataInt = take(p_int, a.dataIntCount, 4)
    a.randomDataShort = take(p_rshort, a.randomDataShortCount, 2)
    a.randomDataByte = take(p_rbyte, a.randomDataByteCount, 1)
    a.randomDataInt = take(p_rint, a.randomDataIntCount, 4)
    a.indices = take(p_indices, a.indexCount, 2 if a.numframes > 0xFF else 1)
    a.end = pos
    if pos > len(z):
        raise ValueError('%s runs past the end of what was read' % a.name)
    decode(a)
    return a


def read_delta(z, pos, numframes):
    """An animation's delta part (IXAnimParts::saveXAnimDeltaPart). View model clips have none."""
    trans, quat2, quat = struct.unpack_from('<III', z, pos)
    pos += 12
    d = {'trans': None, 'quat2': None, 'quat': None}
    fmt, width = ('H', 2) if numframes > 0xFF else ('B', 1)
    if trans == INLINE:
        size, small = struct.unpack_from('<HB', z, pos)
        pos += 4
        if size:
            mins = struct.unpack_from('<3f', z, pos)
            ext = struct.unpack_from('<3f', z, pos + 12)
            frames_ptr = struct.unpack_from('<I', z, pos + 24)[0]
            pos += 28
            idx = list(struct.unpack_from('<%d%s' % (size + 1, fmt), z, pos))
            pos += width * (size + 1)
            keys = []
            if frames_ptr == INLINE:
                if small:
                    raw = struct.unpack_from('<%dB' % (3 * (size + 1)), z, pos)
                    pos += 3 * (size + 1)
                else:
                    raw = struct.unpack_from('<%dH' % (3 * (size + 1)), z, pos)
                    pos += 6 * (size + 1)
                keys = [tuple(mins[c] + ext[c] * raw[3 * k + c] for c in range(3)) for k in range(size + 1)]
            d['trans'] = (idx, keys)
        else:
            d['trans'] = ([0], [struct.unpack_from('<3f', z, pos)])
            pos += 12
    for key, ptr, n in (('quat2', quat2, 2), ('quat', quat, 4)):
        if ptr != INLINE:
            continue
        size = struct.unpack_from('<H', z, pos)[0]
        pos += 4
        if size:
            frames_ptr = struct.unpack_from('<I', z, pos)[0]
            pos += 4
            idx = list(struct.unpack_from('<%d%s' % (size + 1, fmt), z, pos))
            pos += width * (size + 1)
            keys = []
            if frames_ptr == INLINE:
                raw = struct.unpack_from('<%dh' % (n * (size + 1)), z, pos)
                pos += 2 * n * (size + 1)
                keys = [tuple(raw[n * k + c] * Q for c in range(n)) for k in range(size + 1)]
            d[key] = (idx, keys)
        else:
            raw = struct.unpack_from('<%dh' % n, z, pos)
            pos += 2 * n
            d[key] = ([0], [tuple(v * Q for v in raw)])
    return pos, d


def decode(a):
    """The tracks, walked as the engine walks them (iw4x.exe 0x656970, 0x657B20)."""
    big = a.numframes > 0xFF
    db, ds, di = a.dataByte, a.dataShort, a.dataInt
    rs, rb = a.randomDataShort, a.randomDataByte
    at = {'byte': 0, 'short': 0, 'int': 0, 'rshort': 0, 'rbyte': 0, 'index': 0}
    c = a.boneCount
    count = c[9]
    a.quat = [None] * count
    a.trans = [None] * count
    a.kind = [''] * count
    a.tkind = ['NO_TRANS'] * count

    def short():
        v = struct.unpack_from('<H', ds, 2 * at['short'])[0]
        at['short'] += 1
        return v

    def frames(n):
        """A track's n key frames."""
        if not big:
            v = list(db[at['byte']:at['byte'] + n])
            if len(v) != n:
                raise ValueError('dataByte is short')
            at['byte'] += n
            return v
        size = n - 1
        if size < 0x40:                             # 0x657CE8: the frames sit in dataShort
            v = list(struct.unpack_from('<%dH' % n, ds, 2 * at['short']))
            at['short'] += n
            return v
        at['short'] += ((size - 1) >> 8) + 2        # 0x657D30: a coarse table there, the frames in indices
        v = list(struct.unpack_from('<%dH' % n, a.indices, 2 * at['index']))
        at['index'] += n
        return v

    def shorts(buf, key, n, fmt):
        v = struct.unpack_from('<%d%s' % (n, fmt), buf, 2 * at[key])
        at[key] += n
        return v

    bone = 0
    for _ in range(c[0]):
        a.quat[bone] = ([0], [IDENTITY])
        a.kind[bone] = PART[0]
        bone += 1
    for part, n in ((1, 2), (2, 4)):
        for _ in range(c[part]):
            size = short()
            fr = frames(size + 1)
            raw = shorts(rs, 'rshort', n * (size + 1), 'h')
            if n == 2:
                keys = [(0.0, 0.0, raw[2 * k] * Q, raw[2 * k + 1] * Q) for k in range(size + 1)]
            else:
                keys = [tuple(raw[4 * k + i] * Q for i in range(4)) for k in range(size + 1)]
            a.quat[bone] = (fr, keys)
            a.kind[bone] = PART[part]
            bone += 1
    for _ in range(c[3]):
        raw = shorts(ds, 'short', 2, 'h')
        a.quat[bone] = ([0], [(0.0, 0.0, raw[0] * Q, raw[1] * Q)])
        a.kind[bone] = PART[3]
        bone += 1
    for _ in range(c[4]):
        raw = shorts(ds, 'short', 4, 'h')
        a.quat[bone] = ([0], [tuple(v * Q for v in raw)])
        a.kind[bone] = PART[4]
        bone += 1
    if bone != count:
        raise ValueError('%d joints with a rotation kind, %d joints' % (bone, count))

    def joint():
        i = db[at['byte']]
        at['byte'] += 1
        if i >= count:
            raise ValueError('a translation names joint %d of %d' % (i, count))
        return i

    for part in (5, 6):
        for _ in range(c[part]):
            i = joint()
            size = short()
            fr = frames(size + 1)
            mins = struct.unpack_from('<3f', di, 4 * at['int'])
            ext = struct.unpack_from('<3f', di, 4 * at['int'] + 12)
            at['int'] += 6
            if part == 5:
                raw = rb[at['rbyte']:at['rbyte'] + 3 * (size + 1)]
                if len(raw) != 3 * (size + 1):
                    raise ValueError('randomDataByte is short')
                at['rbyte'] += 3 * (size + 1)
            else:
                raw = shorts(rs, 'rshort', 3 * (size + 1), 'H')
            a.trans[i] = (fr, [tuple(mins[k] + ext[k] * raw[3 * j + k] for k in range(3)) for j in range(size + 1)])
            a.tkind[i] = PART[part]
    for _ in range(c[7]):
        i = joint()
        a.trans[i] = ([0], [struct.unpack_from('<3f', di, 4 * at['int'])])
        at['int'] += 3
        a.tkind[i] = PART[7]
    for _ in range(c[8]):
        i = joint()
        a.trans[i] = None
        a.tkind[i] = PART[8]
    a.unread = {
        'dataByte': len(db) - at['byte'], 'dataShort': len(ds) // 2 - at['short'], 'dataInt': len(di) // 4 - at['int'],
        'randomDataShort': len(rs) // 2 - at['rshort'], 'randomDataByte': len(rb) - at['rbyte'],
        'indices': (len(a.indices) // 2 - at['index']) if big else 0,
    }
    a.whole = not any(a.unread.values())


def anim_at(z, s):
    """The name of the XAnimParts whose struct is at s, or None."""
    if s < 0 or s + ANIM_SIZE > len(z) or struct.unpack_from('<I', z, s)[0] != INLINE:
        return None
    fps = struct.unpack_from('<f', z, s + 0x28)[0]
    if not 0.0 < fps < 1000.0:
        return None
    if any(p not in (0, INLINE) for p in struct.unpack_from('<10I', z, s + 0x30)):
        return None
    return name_at(z, s + ANIM_SIZE)


def model_at(z, s):
    """The name of the XModel whose struct is at s, or None."""
    if s < 0 or s + MODEL_SIZE > len(z) or struct.unpack_from('<I', z, s)[0] != INLINE:
        return None
    bones, roots = z[s + 4], z[s + 5]
    if bones == 0 or roots == 0 or roots > bones:
        return None
    if not 0.001 < struct.unpack_from('<f', z, s + 8)[0] < 1000.0:
        return None
    ptrs = struct.unpack_from('<6I', z, s + 36)
    if ptrs[0] != INLINE or any(p not in (0, INLINE) for p in ptrs[1:]):
        return None
    return name_at(z, s + MODEL_SIZE)


def name_at(z, pos):
    e = z.find(b'\0', pos, pos + 128)
    if e < 0 or not NAME.fullmatch(z, pos, e):
        return None
    return z[pos:e].decode('latin-1')


def read_model(z, s, zone):
    m = Model()
    m.zone, m.offset = zone, s
    bones, roots = z[s + 4], z[s + 5]
    m.scale = struct.unpack_from('<f', z, s + 8)[0]
    ptrs = struct.unpack_from('<6I', z, s + 36)     # boneNames, parentList, quats, trans, partClassification, baseMat
    pos = s + MODEL_SIZE
    e = z.index(b'\0', pos)
    m.name = z[pos:e].decode('latin-1')
    pos = e + 1
    m.joints = [zone.string(i) for i in struct.unpack_from('<%dH' % bones, z, pos)]
    pos += 2 * bones
    n = bones - roots
    m.parents = [None] * roots
    m.quats = [IDENTITY] * roots
    m.trans = [(0.0, 0.0, 0.0)] * roots
    if ptrs[1] == INLINE:                           # how far back each joint's parent is
        m.parents += [k + roots - z[pos + k] for k in range(n)]
        pos += n
    else:
        m.parents += [None] * n
    if ptrs[2] == INLINE:
        raw = struct.unpack_from('<%dh' % (4 * n), z, pos)
        pos += 8 * n
        m.quats += [tuple(raw[4 * k + i] * Q for i in range(4)) for k in range(n)]
    else:
        m.quats += [IDENTITY] * n
    if ptrs[3] == INLINE:
        raw = struct.unpack_from('<%df' % (3 * n), z, pos)
        pos += 12 * n
        m.trans += [tuple(raw[3 * k:3 * k + 3]) for k in range(n)]
    else:
        m.trans += [(0.0, 0.0, 0.0)] * n
    m.end = pos
    if pos > len(z):
        raise ValueError('%s runs past the end of what was read' % m.name)
    return m


def script_strings(z):
    """The zone's script strings (the XAssetList at 0x28 of the inflated zone)."""
    if len(z) < 0x38:
        return []
    count, ptr = struct.unpack_from('<II', z, 0x28)
    if ptr != INLINE or count > 200000 or 0x38 + 4 * count > len(z):
        return []
    out = []
    pos = 0x38 + 4 * count
    for p in struct.unpack_from('<%dI' % count, z, 0x38):
        if p != INLINE:
            out.append(None)
            continue
        e = z.index(b'\0', pos)
        out.append(z[pos:e].decode('latin-1'))
        pos = e + 1
    return out


def signed_stream(data):
    """The zlib stream of a signed zone: what follows its 21 bytes of header, less the auth
    block and each group's block of hashes."""
    body = memoryview(data)[21:]
    if len(body) < BLOCK:
        raise SystemExit('a signed zone file that ends inside its first block, %d bytes in' % len(body))
    group = BLOCK * (1 + GROUP_BLOCKS)
    return b''.join(body[at + BLOCK:at + group] for at in range(BLOCK, len(body), group))


def inflate(data):
    """The zone inside a .ff. A zone whose body starts IWffs100 is a signed one, whatever its
    header's first eight letters (the dump tool takes it the same way)."""
    if len(data) < 29:
        raise SystemExit('not an MW2 zone file: %d bytes' % len(data))
    magic, version = data[:8], struct.unpack_from('<I', data, 8)[0]
    signed = version == 276 and data[21:29] == AUTH_START
    if not signed and (version != 276 or magic != b'IWffu100'):
        raise SystemExit('not an MW2 zone file this reads: %r, version %d, then %r' % (magic, version, data[21:29]))
    stream = signed_stream(data) if signed else data[21:]
    kind = 'a signed zone file' if signed else 'a zone file'
    if signed and stream[:1] != b'\x78':
        raise SystemExit('%s whose stream starts %s, which is not how zlib\'s does' %
                         (kind, ' '.join('%02X' % b for b in stream[:16])))
    z = zlib.decompressobj()
    try:
        zone = z.decompress(stream)
    except zlib.error as ex:
        raise SystemExit('%s whose stream is damaged: %s' % (kind, ex))
    if signed and not z.eof:
        raise SystemExit('%s that ends before its stream does, %d bytes into the zone' % (kind, len(zone)))
    return zone


def load_zone(z, name, lib):
    zone = Zone(name, script_strings(z))
    lib.zones.append(zone)
    pos = 0
    while True:
        i = z.find(b'\xff\xff\xff\xff', pos)
        if i < 0:
            break
        pos = i + 1
        try:
            if anim_at(z, i):
                lib.anims.append(read_anim(z, i, zone))
            elif model_at(z, i):
                lib.models.append(read_model(z, i, zone))
        except (ValueError, struct.error, IndexError) as ex:
            lib.notes.append('%s at 0x%x: %s' % (name, i, ex))


def load_report(data, lib):
    """What mw2_animdump.ps1 wrote: a line of numbers, a deflated stream of records in base64, END."""
    lines = data.decode('ascii', 'replace').replace('\r', '').split('\n')
    head = lines[0].split()
    if len(head) < 4 or head[1] not in ('1', '2'):
        raise SystemExit('this is not a report this reader knows: %r' % lines[0][:60])
    sizes = dict(f.split('=') for f in head[2:])
    if 'END' not in lines:
        raise SystemExit('the report is cut short: it has no END line. Attach the file itself instead of pasting its text.')
    packed = base64.b64decode(''.join(lines[1:lines.index('END')]))
    if len(packed) != int(sizes['packed']):
        raise SystemExit('the report is damaged: %d bytes of %s' % (len(packed), sizes['packed']))
    raw = zlib.decompress(packed, -15)
    if len(raw) != int(sizes['raw']):
        raise SystemExit('the report is damaged: %d bytes of %s inflated' % (len(raw), sizes['raw']))
    pos = 0
    zones = {}

    def text():
        nonlocal pos
        n = struct.unpack_from('<H', raw, pos)[0]
        s = raw[pos + 2:pos + 2 + n]
        pos += 2 + n
        return s

    while pos < len(raw):
        tag = raw[pos:pos + 1]
        pos += 1
        if tag == b'Z':
            index = struct.unpack_from('<I', raw, pos)[0]
            pos += 4
            name = text().decode('utf-8', 'replace')
            total, count = struct.unpack_from('<QI', raw, pos)
            pos += 12
            zone = Zone(name, [text().decode('latin-1') for _ in range(count)])
            zone.size = total
            zones[index] = zone
            lib.zones.append(zone)
        elif tag == b'A':
            kind, index, offset, name_at_, n = struct.unpack_from('<BIQII', raw, pos)
            pos += 21
            body = raw[pos:pos + n]
            pos += n
            zone = zones[index]
            try:
                if kind == 1:
                    a = read_anim(body, 0, zone)
                    a.offset, a.end = offset, offset + a.end
                    lib.anims.append(a)
                elif kind == 2:
                    m = read_model(body, 0, zone)
                    m.offset = offset
                    lib.models.append(m)
                else:
                    lib.contexts.append((zone, offset, body))
            except (ValueError, struct.error, IndexError) as ex:
                lib.notes.append('%s at 0x%x: %s' % (zone.name, offset, ex))
                lib.contexts.append((zone, offset, body))
        elif tag == b'C':
            count = struct.unpack_from('<I', raw, pos)[0]
            pos += 4
            for _ in range(count):
                entry = text().decode('latin-1')
                lib.catalog.append(('animation' if entry[:1] == 'a' else 'skeleton', entry[1:]))
        elif tag == b'N':
            lib.notes.append(text().decode('utf-8', 'replace').rstrip())
        elif tag == b'E':
            break
        else:
            raise SystemExit('the report is damaged: record %r at %d' % (tag, pos - 1))


def load(path):
    """Every animation and skeleton in a .ff, an inflated zone or a dump report."""
    lib = Library()
    with open(path, 'rb') as f:
        data = f.read()
    if data[:11] == b'MW2ANIMDUMP':
        load_report(data, lib)
    else:
        if data[:4] == b'IWff':
            data = inflate(data)
        load_zone(data, os.path.basename(path), lib)
    return lib


# ---- what the engine makes of a clip ----

def sample(track, frame):
    """One track at a frame: a straight line between the two keys around it (0x654240)."""
    fr, keys = track
    if len(keys) == 1:
        return keys[0]
    k = 0
    while k + 2 < len(fr) and fr[k + 1] <= frame:
        k += 1
    f = (frame - fr[k]) / float(fr[k + 1] - fr[k])
    f = min(max(f, 0.0), 1.0)
    return tuple(x + (y - x) * f for x, y in zip(keys[k], keys[k + 1]))


def pose(anim, frame):
    """Each joint's rotation at a frame, as stored: {joint: (x, y, z, w)}, not normalized."""
    return {anim.joints[i]: sample(anim.quat[i], frame) for i in range(len(anim.joints))}


def play(anim, start, seconds):
    """The frame a clip started at `start` shows `seconds` later at rate 1."""
    frame = start + seconds * anim.framerate
    if anim.loop and anim.numframes:
        return frame % anim.numframes
    return min(frame, float(anim.numframes))


def forced_idle(clip, idle, start, blend=FORCED_IDLE_TIME, step=0.001):
    """MW2's forced idle begun while `clip` shows frame `start`: idle's weight goes from 0.001 to 1
    and the clip's from 1 to 0 in straight lines over `blend` seconds, the clip playing on at its
    own speed; the mix is each clip's rotation, normalized, times its weight, added with no sign
    test and normalized. Yields (seconds, {joint: rotation})."""
    steps = int(round(blend / step))
    for n in range(steps + 1):
        t = n * step
        f = min(t / blend, 1.0)
        w_idle = FIRST_WEIGHT + (1.0 - FIRST_WEIGHT) * f
        w_clip = 1.0 - f
        a = pose(clip, play(clip, start, t))
        b = pose(idle, play(idle, 0.0, t))
        out = {}
        for j in set(a) | set(b):
            parts = []
            if j in a and w_clip > 0.0:
                parts.append((w_clip, qnorm(a[j])))
            if j in b:
                parts.append((w_idle, qnorm(b[j])))
            out[j] = qnorm(tuple(sum(w * q[i] for w, q in parts) for i in range(4)))
        yield t, out


class Skeleton:
    """The joints of several models as the game's DObj joins them: a later model's root hangs on
    `attach` (the view hands' tag_weapon carries the gun), and a joint two models share is the
    earlier model's."""

    def __init__(self, models, attach='tag_weapon'):
        self.parent = {}
        self.bind = {}
        for m in models:
            for i, j in enumerate(m.joints):
                if j in self.parent:
                    continue
                if m.parents[i] is None:
                    self.parent[j] = attach if attach in self.parent else None
                else:
                    self.parent[j] = m.joints[m.parents[i]]
                self.bind[j] = m.quats[i]

    def chain(self, joint):
        out = []
        while joint is not None and joint not in out:
            out.append(joint)
            joint = self.parent.get(joint)
        return out[::-1]

    def world(self, joint, local):
        """A joint's rotation in the view model's space, given each joint's own (a joint no clip
        moves keeps the model's)."""
        q = IDENTITY
        for j in self.chain(joint):
            q = qmul(q, qnorm(local.get(j, self.bind.get(j, IDENTITY))))
        return qnorm(q)


def turned(seq):
    """Degrees a rotation travels through a list of rotations."""
    return sum(qangle(seq[i], seq[i + 1]) for i in range(len(seq) - 1))


# ---- commands ----

def describe(a):
    return '%-46s %4d frames %5.1f fps %6.3fs %-4s %3d joints  %s' % (
        a.name, a.numframes, a.framerate, a.numframes / a.framerate if a.framerate else 0.0,
        'loop' if a.loop else '', len(a.joints), a.zone.name)


def unique(items):
    """Assets by name; a zone built by IW4x holds the same asset many times over."""
    seen = {}
    for x in items:
        seen.setdefault(x.name.lower(), x)
    return [seen[k] for k in sorted(seen)]


def cmd_list(lib, args):
    prefix = args[0].lower() if args else ''
    for a in unique(lib.anims):
        if a.name.lower().startswith(prefix):
            print('animation ' + describe(a))
    for m in unique(lib.models):
        if m.name.lower().startswith(prefix):
            print('skeleton  %-46s %4d joints  %s' % (m.name, len(m.joints), m.zone.name))
    if lib.contexts:
        print('%d other mentions the dump did not know as assets' % len(lib.contexts))
    for n in lib.notes:
        print(n)


def cmd_show(lib, args):
    for name in args:
        if any(m.name.lower() == name.lower() for m in lib.models) and not any(a.name.lower() == name.lower() for a in lib.anims):
            m = lib.model(name)
            print('skeleton %s, %d joints, %s' % (m.name, len(m.joints), m.zone.name))
            for i, j in enumerate(m.joints):
                parent = m.joints[m.parents[i]] if m.parents[i] is not None else '-'
                print('  %2d %-24s %-24s (%+.4f %+.4f %+.4f %+.4f)  (%.3f %.3f %.3f)' % ((i, j, parent) + m.quats[i] + m.trans[i]))
            continue
        a = lib.anim(name)
        print(describe(a))
        for n, t in a.notify:
            print('  note %-24s %.4f (frame %.1f)' % (n, t, t * a.numframes))
        for i, j in enumerate(a.joints):
            fr, keys = a.quat[i]
            t = a.trans[i]
            print('  %2d %-24s %-18s %3d keys  first (%+.4f %+.4f %+.4f %+.4f)  last (%+.4f %+.4f %+.4f %+.4f)  %s' % (
                (i, j, a.kind[i], len(keys)) + keys[0] + keys[-1] +
                (('%s %d keys, first (%.3f %.3f %.3f)' % ((a.tkind[i], len(t[1])) + tuple(t[1][0]))) if t else 'not moved',)))


def far_frames(clip, idle, joint):
    """The whole frames of `clip` on which it stores `joint` on the far side of idle's rotation."""
    rest = qnorm(pose(idle, 0.0)[joint])
    i = clip.joints.index(joint)
    return [f for f in range(clip.numframes + 1) if qdot(qnorm(sample(clip.quat[i], f)), rest) < 0.0]


def cmd_sides(lib, args):
    if len(args) != 2:
        raise SystemExit('sides CLIP IDLE')
    clip, idle = lib.anim(args[0]), lib.anim(args[1])
    rest = pose(idle, 0.0)
    print('%s against %s' % (clip.name, idle.name))
    print('  %-24s %8s %8s  %s' % ('joint', 'first', 'last', 'frames on the far side of idle'))
    far = 0
    for i, j in enumerate(clip.joints):
        if j not in rest:
            continue
        r = qnorm(rest[j])
        first = qdot(qnorm(sample(clip.quat[i], 0)), r)
        last = qdot(qnorm(sample(clip.quat[i], clip.numframes)), r)
        frames = far_frames(clip, idle, j)
        if frames:
            far += 1
            runs = []
            for f in frames:
                if runs and runs[-1][1] == f - 1:
                    runs[-1][1] = f
                else:
                    runs.append([f, f])
            where = ', '.join('%d' % x if x == y else '%d-%d' % (x, y) for x, y in runs)
            print('  %-24s %+8.3f %+8.3f  %s' % (j, first, last, where))
    print('  %d of %d joints are on the far side somewhere in the clip' % (far, len(clip.joints)))


def clip_models(lib, clip):
    """The skeletons a view model clip plays on: the view hands, then the gun whose name the
    clip's begins most like."""
    models = [m for m in unique(lib.models) if m.name.lower() == 'viewmodel_base_viewhands']
    best, most = None, len('viewmodel_')
    for m in unique(lib.models):
        if m in models:
            continue
        n = len(os.path.commonprefix([m.name.lower(), clip.name.lower()]))
        if n > most:
            best, most = m, n
    return models + ([best] if best else [])


def cmd_mix(lib, args):
    start, blend, world, names, models = 0.0, FORCED_IDLE_TIME, [], [], []
    it = iter(args)
    for x in it:
        if x == '--from':
            start = float(next(it))
        elif x == '--time':
            blend = float(next(it))
        elif x == '--world':
            world.append(next(it))
        elif x == '--model':
            models.append(lib.model(next(it)))
        else:
            names.append(x)
    if len(names) != 2:
        raise SystemExit('mix CLIP IDLE [--from FRAME] [--time SECONDS] [--world JOINT ...] [--model SKELETON ...]')
    clip, idle = lib.anim(names[0]), lib.anim(names[1])
    seq = list(forced_idle(clip, idle, start, blend))
    print('%s from frame %g of %d into %s over %gs' % (clip.name, start, clip.numframes, idle.name, blend))
    print('  %-24s %10s %10s %10s' % ('joint', 'stored dot', 'short way', 'turned'))
    a0, b0 = pose(clip, start), pose(idle, 0.0)
    rows = []
    for j in clip.joints:
        if j not in b0:
            continue
        dot = qdot(qnorm(a0[j]), qnorm(b0[j]))
        path = turned([p[j] for _, p in seq])
        rows.append((dot, j, qangle(a0[j], seq[-1][1][j]), path))
    for dot, j, short, path in sorted(rows):
        if dot < 0.0 or path > 1.0:
            print('  %-24s %+10.3f %9.1f° %9.1f°%s' % (j, dot, short, path, '  the long way' if dot < 0.0 else ''))
    if world:
        models = models or clip_models(lib, clip)
        skel = Skeleton(models)
        print('  on %s' % ' + '.join(m.name for m in models))
        for j in world:
            if j not in skel.parent:
                raise SystemExit('%s is not a joint of %s' % (j, ' or '.join(m.name for m in models) or 'any skeleton read here'))
            path = [skel.world(j, p) for _, p in seq]
            print('  %s in the view model\'s space (%s): %.1f° between its first and last pose, %.1f° turned' % (
                j, ' > '.join(skel.chain(j)), qangle(path[0], path[-1]), turned(path)))


def cmd_mentions(lib, args):
    """The names around each mention the dump found outside the assets it knows: a weapon's list of
    its clips is one."""
    for zone, offset, body in lib.contexts:
        print('%s at 0x%x, %d bytes' % (zone.name, offset, len(body)))
        for m in re.finditer(rb'[\x20-\x7e]{4,}', body):
            print('  +%-5d %s' % (m.start(), m.group().decode('ascii')))


def cmd_catalog(lib, args):
    """Every view model animation and skeleton the zones a dump read hold, by name: what to ask
    the dump for next. From a zone file, the names of what is in it."""
    entries = lib.catalog or ([('animation', a.name) for a in unique(lib.anims)] +
                              [('skeleton', m.name) for m in unique(lib.models)])
    want = args[0].lower() if args else ''
    shown = sorted(set(e for e in entries if want in e[1].lower()), key=lambda e: (e[1].lower(), e[0]))
    for kind, name in shown:
        print('%-9s %s' % (kind, name))
    print('%d of %d' % (len(shown), len(set(entries))))


def cmd_json(lib, args):
    out = []
    for name in args:
        a = lib.anim(name)
        out.append({
            'name': a.name, 'frames': a.numframes, 'fps': a.framerate, 'loop': a.loop, 'zone': a.zone.name,
            'notes': [{'name': n, 'time': t} for n, t in a.notify],
            'joints': [{
                'name': j, 'kind': a.kind[i], 'frames': a.quat[i][0], 'rotations': [list(k) for k in a.quat[i][1]],
                'offset_kind': a.tkind[i],
                'offset_frames': a.trans[i][0] if a.trans[i] else None,
                'offsets': [list(k) for k in a.trans[i][1]] if a.trans[i] else None,
            } for i, j in enumerate(a.joints)],
        })
    json.dump(out, sys.stdout, indent=1)
    print()


def binds(lib, kind):
    """{joint: every rotation a model of this kind gives it}: view model clips are held against
    the view models' skeletons, not the bodies' (which share the arms' joint names). Guns share
    joint names too, not poses, so a joint can have several."""
    seen = {}
    for m in lib.models:
        if m.name.split('_')[0].lower() != kind:
            continue
        for j, q in zip(m.joints, m.quats):
            qs = seen.setdefault(j, [])
            if not any(qdot(qnorm(q), qnorm(x)) > 0.9999 for x in qs):
                qs.append(q)
    return seen


def cmd_rule(lib, args):
    """The converter's choice of q or -q, counted over everything read."""
    anims = unique(lib.anims)
    pairs = flips = 0
    for a in anims:
        for fr, keys in a.quat:
            for x, y in zip(keys, keys[1:]):
                pairs += 1
                flips += qdot(x, y) < 0.0
    print('%d animations, %d pairs of keys that follow one another in a track: %d on opposite sides' % (len(anims), pairs, flips))
    kinds = {}
    same = other = level = split = unknown = w_neg = 0
    against = {}
    for a in anims:
        kind = a.name.split('_')[0].lower()
        if kind not in kinds:
            kinds[kind] = binds(lib, kind)
        bind = kinds[kind]
        for i, j in enumerate(a.joints):
            if a.kind[i] == 'NO_QUAT':
                continue
            first = a.quat[i][1][0]
            w_neg += first[3] < 0.0
            if j not in bind:
                unknown += 1
                continue
            dots = [qdot(qnorm(first), qnorm(b)) for b in bind[j]]
            near, far = any(d > 0.02 for d in dots), any(d < -0.02 for d in dots)
            if near and far:
                split += 1
            elif near:
                same += 1
            elif far:
                other += 1
                against.setdefault(a.name, []).append('%s %+.3f' % (j, min(dots)))
            else:
                level += 1
    print('first keys: %d with w below 0' % w_neg)
    print('first keys against the joint\'s rotation in its model: %d on its side, %d on the other, %d within 0.02 '
          'of neither, %d where the models read here disagree, %d of joints none of them has' % (same, other, level, split, unknown))
    for name in sorted(against):
        print('  the other side: %s: %s' % (name, ', '.join(against[name])))


def cmd_check(lib, args):
    starts = set(a.offset for a in lib.anims) | set(m.offset for m in lib.models)
    whole = sum(a.whole for a in lib.anims)
    joined = sum(a.end in starts for a in lib.anims)
    for a in lib.anims:
        if not a.whole:
            print('NOT WHOLE %s at 0x%x: left unread %s' % (a.name, a.offset, {k: v for k, v in a.unread.items() if v}))
    print('%d animations (%d names), %d decoded with nothing left over; %d end where the next asset read begins' % (
        len(lib.anims), len(unique(lib.anims)), whole, joined))
    print('%d skeletons (%d names)' % (len(lib.models), len(unique(lib.models))))
    for n in lib.notes:
        print(n)
    return 0 if whole == len(lib.anims) else 1


COMMANDS = {'list': cmd_list, 'show': cmd_show, 'sides': cmd_sides, 'mix': cmd_mix, 'json': cmd_json,
            'rule': cmd_rule, 'check': cmd_check, 'mentions': cmd_mentions, 'catalog': cmd_catalog}


def main(argv):
    if len(argv) < 3 or argv[2] not in COMMANDS:
        print(__doc__)
        return 2
    return COMMANDS[argv[2]](load(argv[1]), argv[3:]) or 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
