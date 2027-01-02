#!/usr/bin/env python3
"""make_pak.py OUT_DIR [console|save|load|longline|door|cin|cincut|cinheader|heavy|busy|still|busyarrays|stillarrays|linkhost|linkjoin|linkjoin1|linkidle|linkmenu|flags|linkflags|linkflagged|menustart|hub]

A stand-in for Quake II's data, enough for the core to start and draw:
OUT_DIR/baseq2/pak0.pak with a palette and colour map (pics/colormap.pcx), console
characters (pics/conchars.pcx: each character a block of its own shade), a
map of one room (maps/box.bsp, with its wall texture) - a sky for its
ceiling, a wall of water, a wall whose light flickers, a model standing
in it, a laser's beam, a teleporter with its particles, a sound that
loops, a view weapon - and a default.cfg
that starts that map where the game would start its attract loop - or,
with "console", brings the console up instead; with "save", saves the
game once the map is up and loads it again; with "load", loads that save; with "longline", the config has lines longer
than the engine's command line first; with "door", nothing tints the view,
so the panel in the room - a brush model, as a door is - shows its colours;
with "heavy", the level names hundreds of textures and sounds, as one of the
game's does; with "busy", there is about as much in view as in a level of the
game's: a room of a thousand faces, animated models of hundreds of triangles,
the blaster fired; with "still", the same, nothing fired and
the models' shadows on the floor; "busyarrays" and "stillarrays" are those
with everything drawn from the arrays the CPU fills; with "cin", a cinematic plays first; with "cincut" and "cinheader", one
that is cut short or lies about itself.
Nothing of the game's own is in it: every byte is made here."""
import os
import struct
import sys

# (Soldier of Fortune's layout)
SOF_MODES = ('sof', 'softv', 'sofroom', 'soffish', 'softruck', 'sofstand', 'sofshelf', 'sofpasses', 'sofrail', 'sofchair', 'softurned', 'sofshove', 'soflit', 'sofwatch', 'sofscreen', 'sofsteps', 'sofmiss', 'sofcase', 'sofkneel', 'sofroll', 'sofhand', 'sofleg', 'sofdark', 'sofblind', 'sofdown', 'sofwrithe', 'sofaside', 'sofheels', 'sofarmor', 'sofgreet', 'sofface', 'soffirm', 'sofhear', 'sofhush', 'soflean', 'sofscope', 'sofbare', 'sofman', 'sofpast', 'soffoe', 'sofscene', 'sofsound', 'sofeffect', 'sofequip', 'sofmission', 'sofdog', 'sofmenu', 'sofpage', 'sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofblown', 'sofgren', 'sofbreak', 'soflamp', 'sofgun', 'sofdekker', 'sofuse', 'sofgone',
             'soforder', 'sofkill', 'sofhostage', 'sofhostages', 'sofmonitor', 'sofbang', 'sofsides', 'sofbody', 'sofshine', 'sofaim', 'sofaims', 'sofglass', 'sofhalf', 'soffog', 'sofedge', 'sofneck', 'sofgroin', 'sofsaves', 'sofcarry', 'sofalarm', 'sofself')


def pcx(width, height, pixels, palette):
    """8-bit run-length PCX with a 256-colour palette."""
    header = struct.pack('<BBBBHHHHHH', 10, 5, 1, 8, 0, 0, width - 1, height - 1, 72, 72)
    header += bytes(48) + bytes([0, 1]) + struct.pack('<HH', width, 1) + bytes(58)
    body = bytearray()
    for y in range(height):
        row = pixels[y * width:(y + 1) * width]
        x = 0
        while x < width:
            run = 1
            while x + run < width and run < 63 and row[x + run] == row[x]:
                run += 1
            if run > 1 or row[x] >= 0xc0:
                body.append(0xc0 | run)
            body.append(row[x])
            x += run
    return header + bytes(body) + bytes([12]) + bytes(palette)


def wal(name, size, texel):
    """A wall texture: 8-bit, four mip levels."""
    data = bytearray()
    offsets = []
    for level in range(4):
        n = size >> level
        offsets.append(100 + len(data))
        data += bytes(texel(x << level, y << level) for y in range(n) for x in range(n))
    return (name.encode().ljust(32, b'\0') + struct.pack('<II4I', size, size, *offsets)
            + bytes(32) + struct.pack('<iii', 0, 0, 0) + bytes(data))


def m8(name, width, height, levels, palette):
    """A Heretic II texture: 8-bit, up to sixteen mip levels, its own palette."""
    data = bytearray()
    widths, heights, offsets = [0] * 16, [0] * 16, [0] * 16
    for index, level in enumerate(levels):
        widths[index], heights[index] = max(width >> index, 1), max(height >> index, 1)
        offsets[index] = 1040 + len(data)
        data += level
    return (struct.pack('<I', 2) + name.encode().ljust(32, b'\0') + struct.pack('<16I16I16I', *(widths + heights + offsets))
            + bytes(32) + bytes(palette) + struct.pack('<iii', 0, 0, 0) + bytes(data))


def wal_to_m8(data, palette):
    """The same wall as Heretic II holds one."""
    width, height = struct.unpack('<II', data[32:40])
    offsets = struct.unpack('<4I', data[40:56])
    levels = [data[offsets[i]:offsets[i] + (width >> i) * (height >> i)] for i in range(4)]
    return m8(data[:32].split(b'\0')[0].decode(), width, height, levels, palette)


def md2_to_fm(data):
    """The same model as Heretic II holds one: its tables in named chunks,
    its draw commands those of two mesh nodes, each with an end of its own."""
    (ident, version, skinwidth, skinheight, framesize, num_skins, num_xyz, num_st, num_tris, num_glcmds, num_frames,
     ofs_skins, ofs_st, ofs_tris, ofs_frames, ofs_glcmds, ofs_end) = struct.unpack('<17i', data[:68])
    commands = data[ofs_glcmds:ofs_glcmds + (num_glcmds - 1) * 4]
    half = (num_glcmds - 1) // 20 * 10 * 4
    parts = [commands[:half] + bytes(4), commands[half:] + bytes(4)]
    nodes = bytearray()
    start = 0
    first = 0
    for part in parts:
        # (a node: a bit for each of its triangles - ten numbers of its
        # commands to a triangle here - and for each of its vertices)
        count = (len(part) // 4 - 1) // 10
        bits = sum(1 << t for t in range(first, first + count))
        nodes += bits.to_bytes(256, 'little') + bytes([255]) * 256 + struct.pack('<hh', start, len(part) // 4)
        start += len(part) // 4
        first += count

    def chunk(name, version, body):
        return name.encode().ljust(32, b'\0') + struct.pack('<ii', version, len(body)) + body

    skins = data[ofs_skins:ofs_skins + num_skins * 64].replace(b'.pcx', b'.m8\0')
    return (chunk('header', 2, struct.pack('<10i', skinwidth, skinheight, framesize, num_skins, num_xyz, num_st,
                                           num_tris, start, num_frames, len(parts)))
            + chunk('skin', 1, skins)
            + chunk('st coord', 1, data[ofs_st:ofs_st + num_st * 4])
            + chunk('tris', 1, data[ofs_tris:ofs_tris + num_tris * 12])
            + chunk('frames', 1, data[ofs_frames:ofs_frames + num_frames * framesize])
            + chunk('glcmds', 1, b''.join(parts))
            + chunk('mesh nodes', 3, bytes(nodes)))


def tga(width, height, pixel):
    """An uncompressed TGA, top row first; pixel(x, y) gives (r, g, b), or
    (r, g, b, a) for one of 32 bits."""
    bits = 8 * len(pixel(0, 0))
    out = bytearray(struct.pack('<BBBHHBHHHHBB', 0, 0, 2, 0, 0, 0, 0, 0, width, height, bits, 0x20 | (8 if bits == 32 else 0)))
    for y in range(height):
        for x in range(width):
            r, g, b, *a = pixel(x, y)
            out += bytes((b, g, r, *a))
    return bytes(out)


def md2(skins):
    """An alias model of two frames: a pyramid 24 units across whose apex
    rises from 20 to 32 between them. Every triangle is there in both
    windings, so it shows whichever way a renderer culls."""
    points = [(-12, -12, 0), (12, -12, 0), (12, 12, 0), (-12, 12, 0), (0, 0, 20)]
    st = [(2, 2), (29, 2), (29, 29), (2, 29), (16, 16)]
    tris = [(0, 1, 4), (1, 2, 4), (2, 3, 4), (3, 0, 4), (0, 2, 1), (0, 3, 2)]
    tris += [(a, c, b) for a, b, c in tris]
    frames = bytearray()
    for index, apex in enumerate((20.0, 32.0)):
        scale = (24.0 / 255.0, 24.0 / 255.0, apex / 255.0)
        frames += struct.pack('<6f16s', scale[0], scale[1], scale[2], -12.0, -12.0, 0.0, b'frame%d' % index)
        for x, y, z in points:
            frames += bytes((round((x + 12) / scale[0]), round((y + 12) / scale[1]),
                             255 if z else 0, (len(frames) * 7) % 162))
    commands = bytearray()
    for tri in tris:
        commands += struct.pack('<i', 3)
        for v in tri:
            commands += struct.pack('<ffi', st[v][0] / 32.0, st[v][1] / 32.0, v)
    commands += struct.pack('<i', 0)
    skin_data = b''.join(name.encode().ljust(64, b'\0') for name in skins)
    st_data = b''.join(struct.pack('<hh', *c) for c in st)
    tri_data = b''.join(struct.pack('<3h3h', *(t + t)) for t in tris)
    at = 68
    offsets = []
    for part in (skin_data, st_data, tri_data, frames, commands):
        offsets.append(at)
        at += len(part)
    header = struct.pack('<17i', 0x32504449, 8, 32, 32, 40 + 4 * len(points), len(skins), len(points), len(st),
                         len(tris), len(commands) // 4, 2, offsets[0], offsets[1], offsets[2], offsets[3],
                         offsets[4], at)
    return header + skin_data + st_data + tri_data + bytes(frames) + bytes(commands)


def md2_ball(skins, frames, size=10.0, centre=(0.0, 0.0, 0.0), rings=10, around=16):
    """An alias model of the size a monster is: a ball in strips and fans,
    320 triangles, its frames each squashed and swelled another way."""
    import math
    points, st = [], []
    for r in range(rings + 1):
        for a in range(around):
            polar, turn = math.pi * r / rings, 2 * math.pi * a / around
            points.append((math.sin(polar) * math.cos(turn), math.sin(polar) * math.sin(turn), math.cos(polar)))
    count = len(points)
    index = lambda r, a: r * around + a % around
    coord = lambda r, a: (a / around, r / rings)
    commands, tris = bytearray(), []
    for r in range(rings):
        # (a strip about the ball; the caps, where one side is a point, too)
        commands += struct.pack('<i', 2 * (around + 1))
        for a in range(around + 1):
            for row in (r, r + 1):
                commands += struct.pack('<ffi', *coord(row, a), index(row, a))
        for a in range(around):
            tris += [(index(r, a), index(r + 1, a), index(r, a + 1)), (index(r, a + 1), index(r + 1, a), index(r + 1, a + 1))]
    # (and a fan to close it: a lid over the top)
    commands += struct.pack('<i', -around)
    for a in range(around):
        commands += struct.pack('<ffi', *coord(1, a), index(1, around - a))
    tris += [(index(1, 0), index(1, around - a), index(1, around - a - 1)) for a in range(1, around - 1)]
    commands += struct.pack('<i', 0)
    body = bytearray()
    for f in range(frames):
        swell = [size * (1.0 + 0.3 * math.sin(f * 0.7 + axis * 2.0)) for axis in range(3)]
        body += struct.pack('<6f16s', *[2 * v / 255.0 for v in swell], *[c - v for c, v in zip(centre, swell)], b'frame%d' % f)
        for i, point in enumerate(points):
            body += bytes([min(255, max(0, round((v + 1) * 127.5))) for v in point] + [(i * 7 + f) % 162])
    skin_data = b''.join(name.encode().ljust(64, b'\0') for name in skins)
    st_data = bytes(4)
    tri_data = b''.join(struct.pack('<3h3h', *t, 0, 0, 0) for t in tris)
    offsets, at = [], 68
    for part in (skin_data, st_data, tri_data, body, commands):
        offsets.append(at)
        at += len(part)
    return (struct.pack('<17i', 0x32504449, 8, 32, 32, 40 + 4 * count, len(skins), count, 1, len(tris),
                        len(commands) // 4, frames, *offsets, at)
            + skin_data + st_data + tri_data + bytes(body) + bytes(commands))


def wav(rate, seconds, hertz, bits=16):
    """Mono PCM, 16-bit or 8: a sine at a fifth of full scale. The tones
    are low, so a click in what the core plays stands out of them (the
    hosts' audio check): a sample's step is at most 2 pi hertz / rate of
    its height."""
    import math
    count = int(rate * seconds)
    wave = [6000 * math.sin(2 * math.pi * hertz * i / rate) for i in range(count)]
    if bits == 16:
        data = b''.join(struct.pack('<h', int(round(v))) for v in wave)
    else:
        data = bytes(int(round(v / 256.0)) + 128 for v in wave)
        data += bytes(len(data) & 1)
    return (b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt '
            + struct.pack('<IHHIIHH', 16, 1, 1, rate, rate * bits // 8, bits // 8, bits)
            + b'data' + struct.pack('<I', count * bits // 8) + data)


def cin_bad(kind):
    """A film that is not what it says: "cut" ends inside a frame whose
    data says it decodes to more than there is of it and than a frame
    holds; "header" has a sound rate no buffer is sized for. Neither is
    played into memory that is not the film's; the room follows."""
    good = cin(1)
    if kind == 'header':
        return good[:8] + struct.pack('<i', 0x7fffff00) + good[12:]
    at = 20 + 65536
    frame = at + 4 + 768
    # (the first frame: a size, then the count of bytes it decodes to)
    out = bytearray(good[:frame + 8 + 600])
    out[frame + 4:frame + 8] = struct.pack('<i', 0x7fffffff)
    return bytes(out)


def cin(seconds):
    """A cinematic, video/*.cin: 64x64 frames of two colours, fourteen a
    second, each with its fourteenth of a second of sound - a 220 Hz tone
    in 16-bit stereo at 22.05 kHz, one wave through the whole film, so a
    join that is heard between two frames' sound is the player's.
    The frames are Huffman coded by the byte before: with two values in
    use, the tree of every row that is reached has two leaves and a root,
    and a pixel is one bit."""
    import math
    width = height = 64
    rate = 22050
    out = bytearray(struct.pack('<5i', width, height, rate, 2, 2))
    for prev in range(256):
        row = bytearray(256)
        if prev in (0, 1, 2):
            row[1] = row[2] = 1
        out += row
    palette = bytearray(768)
    palette[3:6] = bytes((255, 200, 0))
    palette[6:9] = bytes((0, 60, 160))
    frames = int(seconds * 14)
    for frame in range(frames):
        out += struct.pack('<i', 1 if frame == 0 else 0)
        if frame == 0:
            out += palette
        bits = bytearray(width * height // 8)
        for y in range(height):
            for x in range(width):
                if ((x + frame) // 8 + y // 8) & 1:
                    bits[(y * width + x) >> 3] |= 1 << ((y * width + x) & 7)
        packed = struct.pack('<i', width * height) + bytes(bits)
        out += struct.pack('<i', len(packed)) + packed
        first, last = frame * rate // 14, (frame + 1) * rate // 14
        for i in range(first, last):
            v = int(round(6000 * math.sin(2 * math.pi * 220 * i / rate)))
            out += struct.pack('<hh', v, v)
    out += struct.pack('<i', 2)
    return bytes(out)


HEAVY_TEXTURES, HEAVY_SOUNDS, HEAVY_FACES = 300, 120, 6000


def script(*lines):
    """One of Heretic II's scripts (ds/...os): a line is an operation's
    number and what follows it - bytes as they are, ('to', name) where a
    ('at', name) is - and 'push' of a value."""
    out, places, holes = bytearray(struct.pack('<i', 3)), {}, []
    for line in lines:
        if line[0] == 'at':
            places[line[1]] = len(out)
            continue
        if line[0] == 'push':
            value = line[1]
            line = (17, bytes([4]) + value.encode() + b'\0' if isinstance(value, str) else
                    b'\x02' + struct.pack('<3f', *value) if isinstance(value, tuple) else
                    b'\x01' + struct.pack('<f', value) if isinstance(value, float) else
                    b'\x00' + struct.pack('<i', value))
        elif line[0] == 'var':
            line = (17, b'\x05' + struct.pack('<i', line[1]))
        out.append(line[0])
        for part in line[1:]:
            if isinstance(part, tuple):
                holes.append((len(out), part[1]))
                part = bytes(4)
            out += part
    for at, name in holes:
        out[at:at + 4] = struct.pack('<i', places[name])
    return bytes(out)


def scene():
    """What h2scene's room is run by: seen through a camera, the panel
    goes up and down twice, as someone acts; then line 2 of levelmsg.txt,
    and with the scene over line 3."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    return script(
        name(4, b'panel', 3, 0), name(2, b'who', 3, 1), name(2, b'cam', 3, 2),
        name(2, b'moved', 0, 3), name(2, b'acted', 0, 4), name(2, b'times', 0, 5), name(2, b'by', 2, 6),
        ('push', 'tome'), (17, b'\x07\x00'), ('var', 1), (7,),
        ('push', 'cam'), (17, b'\x07\x00'), ('var', 2), (7,),
        ('push', (0.0, 0.0, 16.0)), ('var', 6), (7,),
        (31, b'\x02'), ('var', 2), (27,),
        ('at', 'again'),
        ('var', 0), ('var', 6), ('push', 1.0), ('var', 3), (25, b'\x05'),
        ('var', 1), ('push', 30), ('push', 3), ('var', 4), (33, b'\x09'),
        ('var', 3), ('var', 4), (23, b'\x82'),
        ('push', -1), ('var', 6), (14,),
        ('push', 1), ('var', 5), (12,),
        # (four times: up and down, and again)
        ('var', 5), ('push', 4), (19, b'\x01', ('to', 'over')), (16, ('to', 'again')),
        ('at', 'over'),
        ('push', 2), (29, b'\x08'), ('push', 1), (22,),
        ('var', 2), (27,), (32, b'\x02'),
        ('push', 3), (29, b'\x08'), (20,))


def adp(rate, seconds, hertz):
    """A tone in the IMA's ADPCM as Soldier of Fortune has it, and at its end
    what is not of it."""
    import math
    steps = [7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97,
             107, 118, 130, 143, 157, 173, 190, 209, 230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796,
             876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327, 3660, 4026, 4428,
             4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
             22385, 24623, 27086, 29794, 32767]
    value, at, codes = 0, 0, []
    for i in range(int(rate * seconds)):
        step = steps[at]
        off = int(6000 * math.sin(2 * math.pi * hertz * i / rate)) - value
        code, off = (8, -off) if off < 0 else (0, off)
        change = step >> 3
        for bit in (4, 2, 1):
            part = step * bit >> 2
            if off >= part:
                code, off, change = code | bit, off - part, change + part
        value = max(-32768, min(32767, value - change if code & 8 else value + change))
        at = max(0, min(88, at + (-1, -1, -1, -1, 2, 4, 6, 8)[code & 7]))
        codes.append(code)
    codes += [7, 15] * 20
    return struct.pack('<I', rate) + bytes(a << 4 | b for a, b in zip(codes[::2], codes[1::2]))


def sound_sets(groups):
    """sound/sound.ams: a group is of sets, a set a name, what goes on, what
    is heard now and then, and how far."""
    waves = sorted({w for sets in groups for s in sets for w in [s[1]] + s[2] if w})
    out = struct.pack('<B4I', 11, len(waves), *(len(sets) for sets in groups))
    out += b''.join(w.encode() + b'\0' for w in waves)
    for sets in groups:
        for name, loop, others, distance in sets:
            out += name.encode() + b'\0\1\3' + struct.pack('<2fhH', 0.5, 1.0, waves.index(loop) if loop else -1, len(others))
            out += b''.join(struct.pack('<H', waves.index(w)) for w in others) + struct.pack('<f2B', distance, 200, 200)
    return out


# a thing that does something: what is in the room, its model and what is heard
SOF_THINGS = {
    'sofshove': (b'{\n"classname" "misc_generic_barrel_chemical"\n"origin" "-10 0 -54"\n}\n', 'generic/barrel_chemical/barrel', None),
    'soflit': (b'{\n"classname" "light_generic_emergency"\n"origin" "0 0 0"\n"spawnflags" "1"\n"style" "40"\n"targetname" "lit"\n}\n'
               b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "lit"\n"delay" "2"\n}\n', 'light/emergency/emergency', 'ambient/models/alarm/alarm1'),
    'sofwatch': (b'{\n"classname" "misc_generic_security_camera"\n"origin" "20 40 20"\n"angle" "180"\n"spawnflags" "8"\n"attenuation" "60"\n}\n', 'generic/security_camera/test/arm', 'ambient/models/camera/alarm'),
    'sofscreen': (b'{\n"classname" "misc_generic_comp_monitor"\n"origin" "0 0 -5"\n"angle" "180"\n"health" "5000"\n}\n', 'generic/comp_monitor/monitor', 'impact/glassbreak/monitor'),
    'sofrail': (b'{\n"classname" "misc_generic_train"\n"origin" "-600 0 1"\n"angle" "270"\n"spawnflags" "1"\n"targetname" "train"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "train"\n"delay" "1"\n}\n', 'generic/train_generic/train', 'ambient/locs/subway/train/impact'),
    'sofshelf': (b'{\n"classname" "misc_generic_bookshelf"\n"origin" "0 0 -24"\n"angle" "270"\n"spawnflags" "2"\n}\n', 'generic/bookcase/case', None),
    'softruck': (b'{\n"classname" "misc_iraq_flatbed"\n"origin" "90 0 -10"\n"angle" "180"\n"spawnflags" "4"\n"speed" "40"\n"distance" "60"\n"targetname" "truck"\n}\n'
                 b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "truck"\n"delay" "1"\n}\n', 'iraq/flatbed/off', None),
    'sofstand': (b'{\n"classname" "misc_iraq_fruit_stand"\n"health" "10"\n"origin" "0 0 -4"\n"angle" "180"\n}\n', 'iraq/fruit_stand/fruit_stand', None),
    'sofroom': (b'{\n"classname" "light_generic_emergency"\n"origin" "0 50 0"\n"spawnflags" "1"\n"targetname" "lit"\n}\n', 'light/emergency/emergency', None),
    'soffish': (b'{\n"classname" "misc_generic_fish"\n"origin" "60 60 0"\n"angles" "60 -60 10"\n}\n', 'generic/fish/fish', None),
    'softv': (b'{\n"classname" "misc_generic_tv_ceiling"\n"origin" "0 0 2"\n"angle" "180"\n}\n', 'generic/tv_ceiling/tv', None),
    'sofchair': (b'{\n"classname" "misc_generic_chair_legs"\n"origin" "0 -7 -1"\n"angle" "180"\n"spawnflags" "2"\n}\n', 'generic/chair_legs/legs', None),
}


# (a train that only goes by)
SOF_THINGS['sofpasses'] = (SOF_THINGS['sofrail'][0].replace(b'-600 0 1', b'-600 72 1'), *SOF_THINGS['sofrail'][1:])
# (what is seen through, where the fog hides all: nothing of it is seen)
SOF_THINGS['soffog'] = (b'{\n"classname" "misc_generic_barrel_chemical"\n"origin" "115 40 10"\n"spawnflags" "2"\n}\n', 'generic/barrel_chemical/barrel', None)


def sof_scene():
    """What sofscene's room is run by: a scene in which line 1 of box.sp is
    said and line 2 four seconds after; then line 3, a credit (4), and what
    it waits for to be seen: that the man is where he was sent. Then the
    level is over."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    line = lambda n: 200 * 256 + n
    return script(
        name(0, b'there', 0, 0), name(2, b'man', 3, 1),
        ('push', 'man'), (17, b'\x07\x00'), ('var', 1), (7,),
        (31, b'\x02'),
        ('push', line(1)), (29, b'\0'), ('push', 4.0), (22,),
        ('push', line(2)), (29, b'\0'), ('push', 1.0), (22,),
        (32, b'\x02'),
        ('push', line(3)), (29, b'\0'),
        ('push', line(4)), (29, b'\0'),
        ('var', 1), (27,),
        ('at', 'again'),
        ('push', 0.5), (22,),
        ('var', 0), ('push', 1), (19, b'\0', ('to', 'again')),
        ('push', 'menu_nextmap'), ('push', 'box2'), (43,),
        ('push', 'intermission blankscreen'), (49,), (20,))


def sof_ride():
    """What sofmission's script has done: the helicopter rises and is waited
    for, which it says; then the tank goes up."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    return script(
        name(0, b'there', 0, 0), name(2, b'heli', 3, 1), name(2, b'tank', 3, 2),
        ('push', 'heli'), (17, b'\x07\x00'), ('var', 1), (7,),
        ('push', 'tank'), (17, b'\x07\x00'), ('var', 2), (7,),
        ('var', 1), ('push', 10), ('push', (0.0, 0.0, 24.0)), ('var', 0), (0x28, b'\x0a'),
        ('var', 0), (27,),
        ('push', 200 * 256 + 1), (29, b'\0'), ('push', 1.5), (22,),
        ('var', 2), ('push', 4), (0x2d, b'\0'), (20,))


def sof_aim(told):
    """What sofaim's script has done: the tank looks at a point high over the
    player, and the helicopter, which may not fly so far, goes to its right.
    Without @told, neither is told anything."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    return script(
        name(2, b'heli', 3, 0), name(2, b'tank', 3, 1),
        ('push', 'heli'), (17, b'\x07\x00'), ('var', 0), (7,),
        ('push', 'tank'), (17, b'\x07\x00'), ('var', 1), (7,), *((
            ('var', 1), ('push', 5), ('push', (-60.0, 60.0, 300.0)), (0x2d, b'\x02'),
            ('var', 0), ('push', 35), ('push', (-500.0, -85.0, -500.0)), (0x28, b'\x02'),
            ('var', 0), ('push', 22), ('push', 80.0), (0x28, b'\x04')) if told else ()), (20,))


def sof_gone():
    """What sofgone's man sets off as he dies: he is taken away at once, and
    a second later the game is over."""
    return script(
        (2, b'him\0\3' + struct.pack('<i', 0)),
        ('push', 'him'), (17, b'\x07\x00'), ('var', 0), (7,),
        ('var', 0), (39,), ('push', 1.0), (22,),
        ('push', 'disconnect;intermission endgame'), (49,), (20,))


def sof_order():
    """What soforder's man is told: to walk to where he never gets; when he
    is done with that, line 1 of box.sp is said."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    return script(
        name(0, b'there', 0, 0), name(2, b'man', 3, 1),
        ('push', 'him'), (17, b'\x07\x00'), ('var', 1), (7,),
        ('var', 1), ('push', 51), ('push', (2000.0, 0.0, -30.0)), ('var', 0), (33, struct.pack('<i', 44)),
        ('var', 0), (23, b'\x81'),
        ('push', 200 * 256 + 1), (29, b'\0'), (20,))


def sof_kill():
    """What sofkill's man is told: to shoot the other, who is to die of it."""
    def name(kind, what, type_, index):
        return (kind, what + b'\0' + bytes([type_]) + struct.pack('<i', index))
    return script(
        name(2, b'man', 3, 0), name(2, b'other', 3, 1),
        ('push', 'him'), (17, b'\x07\x00'), ('var', 0), (7,),
        ('push', 'other'), (17, b'\x07\x00'), ('var', 1), (7,),
        ('var', 0), ('push', 58), ('var', 1), (33, struct.pack('<i', 384)), (20,))


def box_map(mode=''):
    """maps/box.bsp: a room of six walls, 256 units a side and 128 high,
    with a player start in it. One empty leaf, a solid one behind each wall
    with the wall's brush, lightmaps that shade from corner to corner."""
    # (h2shot: Heretic II's room with a wall before the player, to be
    # broken by what he shoots)
    shot = mode == 'h2shot'
    # (h2rat: the room with a rat in it that bites, and says so as it dies)
    # (h2spell: the same, for a spell to kill it. h2lead: one of the
    # monsters' leaders there instead, not long for this world)
    leader = mode == 'h2lead'
    rat = mode in ('h2rat', 'h2spell') or leader
    # (h2scene: the room with a script that plays a scene in it, and two
    # that are damaged)
    played = mode == 'h2scene'
    # (h2fire: the room with a fire where the player stands, among what
    # else drips and smokes. h2lit: the same, and it burns nobody. h2out:
    # it is out)
    fire = {'h2fire': b'0', 'h2lit': b'1', 'h2out': b'3'}.get(mode)
    # (h2rope: a rope beside the player)
    rope = mode == 'h2rope'
    # (h2errand: a rat is sent to a place, and says so when it is there)
    errand = mode == 'h2errand'
    # (h2fog: the player stands in what gives the level its fog)
    foggy = mode == 'h2fog'
    props = mode in SOF_MODES
    if shot or rat or played or fire or rope or errand or mode in ('h2fog', 'h2holes'):
        mode = 'h2base'
    busy = mode in ('busy', 'still', 'busyarrays', 'stillarrays')
    lo, hi = (-128.0, -128.0, -64.0), (128.0, 128.0, 64.0)
    # (sofalarm: a long room, that goes on behind the player)
    if mode in ('sofalarm', 'sofrail', 'sofpasses'):
        lo = (-896.0, -128.0, -64.0)
    planes = []

    def plane(normal, dist):
        axis = [i for i in range(3) if normal[i] == 1.0]
        planes.append(struct.pack('<4fi', normal[0], normal[1], normal[2], dist, axis[0] if axis else 3))
        return len(planes) - 1

    vertices, edges, surfedges, faces, texinfos = [], [(0, 0)], [], [], []
    nodes, leafs, brushes, brushsides, leafbrushes, lighting = [], [], [], [], [], bytearray()
    # leaf 0: the solid leaf every map starts with; leaf 1: the room
    leafs.append(struct.pack('<ihh6h4H', 1, -1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0))
    leafs.append(None)
    for axis in range(3):
        for side in range(2):
            # the wall's plane, its normal along +axis; the room is behind it
            # for the high wall and in front of it for the low one
            dist = hi[axis] if side else lo[axis]
            normal = [0.0, 0.0, 0.0]
            normal[axis] = 1.0
            wall_plane = plane(normal, dist)
            u, v = [a for a in range(3) if a != axis]
            wall_faces = len(faces)
            # (the ceiling and the water are one face each, the walls and
            # the floor one, or in a busy room as many as a level's)
            grid = 16 if busy and (axis, side) not in ((2, 1), (1, 1)) else 4 if mode in ('sofalarm', 'sofrail', 'sofpasses') else 1

            def cell_corners(i, j):
                out = []
                for cu, cv in ((0, 0), (1, 0), (1, 1), (0, 1)):
                    c = [0.0, 0.0, 0.0]
                    c[axis] = dist
                    c[u] = lo[u] + (hi[u] - lo[u]) * (i + cu) / grid
                    c[v] = lo[v] + (hi[v] - lo[v]) * (j + cv) / grid
                    out.append(tuple(c))
                return out
            corners = cell_corners(0, 0)
            # wound clockwise as seen from inside the room
            inward = -1.0 if side else 1.0
            a_ = [corners[1][i] - corners[0][i] for i in range(3)]
            b_ = [corners[2][i] - corners[1][i] for i in range(3)]
            cross = [a_[1] * b_[2] - a_[2] * b_[1], a_[2] * b_[0] - a_[0] * b_[2], a_[0] * b_[1] - a_[1] * b_[0]]
            turned = cross[axis] * inward > 0
            svec = [0.0, 0.0, 0.0, 128.0]
            tvec = [0.0, 0.0, 0.0, 128.0]
            svec[u] = 1.0
            tvec[v] = 1.0
            # the ceiling is sky, one wall is water seen through (warped,
            # translucent), and one wall's light flickers (a second style)
            kind = {(2, 1): 'sky', (1, 1): 'water', (0, 1): 'flicker'}.get((axis, side), 'wall')
            flags = {'sky': 0x4, 'water': 0x8 | 0x10}.get(kind, 0)
            # (...and the floor is snow)
            if mode in ('sofsteps', 'sofheels') and (axis, side) == (2, 0):
                flags = 9 << 24
            texinfos.append(struct.pack('<8fii32si', *(svec + tvec), flags, 0, b'rhitest/wall', -1))
            # a lightmap sample every 16 units, 17 a side at most
            for cell in range(grid * grid):
                corners = cell_corners(cell % grid, cell // grid)
                if turned:
                    corners.reverse()
                first = len(vertices)
                vertices += corners
                first_edge = len(surfedges)
                for i in range(4):
                    edges.append((first + i, first + (i + 1) % 4))
                    surfedges.append(len(edges) - 1)
                su = -int(-(hi[u] - lo[u]) / grid // 16) + 1
                sv = -int(-(hi[v] - lo[v]) / grid // 16) + 1
                light_at = len(lighting)
                styles = (0, 255, 255, 255)
                for y in range(sv):
                    for x in range(su):
                        light = [60 + (x + cell % grid) * 11, 60 + (y + cell // grid) * 11, 90 + axis * 60]
                        # (dim, in a busy room: what lights a model shows)
                        lighting += bytes(v // 6 for v in light) if busy else bytes(min(v, 255) for v in light)
                if kind == 'flicker':
                    # (style 1 is the game's first flicker: its samples follow)
                    styles = (0, 1, 255, 255)
                    for y in range(sv):
                        for x in range(su):
                            lighting += bytes([90, 20 + x * 6, 10])
                if kind in ('sky', 'water'):
                    light_at = -1
                faces.append(struct.pack('<Hhihh4Bi', wall_plane, side, first_edge, 4, len(texinfos) - 1,
                                         styles[0], styles[1], styles[2], styles[3], light_at))
            # the solid behind the wall, with a brush 16 thick
            out = 1.0 if side else -1.0
            first_side = len(brushsides)
            for a in range(3):
                for s2 in range(2):
                    n = [0.0, 0.0, 0.0]
                    n[a] = 1.0 if s2 else -1.0
                    if a == axis:
                        d = (dist + 16.0 * out if (s2 == side) else dist) * n[a]
                    else:
                        d = (hi[a] + 16.0 if s2 else lo[a] - 16.0) * n[a]
                    brushsides.append(struct.pack('<Hh', plane(n, d), len(texinfos) - 1))
            brushes.append(struct.pack('<iii', first_side, 6, 1))
            leafbrushes.append(len(brushes) - 1)
            leafs.append(struct.pack('<ihh6h4H', 1, -1, 0, -4096, -4096, -4096, 4096, 4096, 4096,
                                     0, 0, len(leafbrushes) - 1, 1))
            # the wall's node: the solid on one side, the next wall's node
            # (or the room) on the other
            index = len(nodes)
            solid = -(len(leafs) - 1 + 1)
            inside = index + 1 if index < 5 else -(1 + 1)
            children = (solid, inside) if side else (inside, solid)
            nodes.append(struct.pack('<iii6hHH', wall_plane, children[0], children[1],
                                     -4096, -4096, -4096, 4096, 4096, 4096, wall_faces, len(faces) - wall_faces))
    room_faces = len(faces)
    leafs[1] = struct.pack('<ihh6h4H', 0, 0, 1, -128, -128, -64, 128, 128, 64, 0, room_faces, 0, 0)
    # a second model, as a door or a lift is one: a panel standing in the
    # room, facing the player, of one flat colour and lit at half - what a
    # brush model looks like when its lightmap is left out is that colour
    # at full
    panel_x, panel_lo, panel_hi = 100.0, (-48.0, -56.0), (48.0, 8.0)
    panel_plane = plane([1.0, 0.0, 0.0], panel_x)
    corners = [(panel_x, panel_lo[0], panel_lo[1]), (panel_x, panel_hi[0], panel_lo[1]),
               (panel_x, panel_hi[0], panel_hi[1]), (panel_x, panel_lo[0], panel_hi[1])]
    a_ = [corners[1][i] - corners[0][i] for i in range(3)]
    b_ = [corners[2][i] - corners[1][i] for i in range(3)]
    if (a_[1] * b_[2] - a_[2] * b_[1]) * -1.0 > 0:
        corners.reverse()
    first = len(vertices)
    vertices += corners
    first_edge = len(surfedges)
    for i in range(4):
        edges.append((first + i, first + (i + 1) % 4))
        surfedges.append(len(edges) - 1)
    texinfos.append(struct.pack('<8fii32si', 0.0, 1.0, 0.0, 48.0, 0.0, 0.0, 1.0, 56.0, 0, 0, b'rhitest/door', -1))
    light_at = len(lighting)
    lighting += bytes([40, 40, 40]) * ((96 // 16 + 1) * (64 // 16 + 1))
    faces.append(struct.pack('<Hhihh4Bi', panel_plane, 1, first_edge, 4, len(texinfos) - 1, 0, 255, 255, 255, light_at))
    # a model that stands in the room, a laser's beam, a teleporter (its
    # model and the particles it throws) and a sound that loops
    entities = (b'{\n"classname" "worldspawn"\n"sky" "rhitest"\n}\n'
                b'{\n"classname" "info_player_start"\n"origin" "-64 0 -40"\n"angle" "20"\n}\n'
                b'{\n"classname" "misc_explobox"\n"origin" "40 30 -40"\n}\n'
                b'{\n"classname" "target_laser"\n"origin" "20 -60 -20"\n"angle" "90"\n"spawnflags" "3"\n}\n'
                # (a second one from behind, into the player: the view's
                # flash of damage for as long as the room is up)
                b'{\n"classname" "target_laser"\n"origin" "-64 -100 -30"\n"angle" "90"\n"spawnflags" "3"\n}\n'
                b'{\n"classname" "misc_teleporter"\n"origin" "70 -40 -40"\n"target" "dest"\n}\n'
                b'{\n"classname" "misc_teleporter_dest"\n"origin" "-100 -100 -40"\n"targetname" "dest"\n}\n'
                b'{\n"classname" "target_speaker"\n"origin" "0 0 0"\n"noise" "world/hum.wav"\n"spawnflags" "1"\n}\n'
                b'{\n"classname" "func_wall"\n"model" "*1"\n}\n\0')
    if mode == 'heavy':
        # (what a level of the game's own size brings with it: textures
        # by the hundred - a renderer loads every one a level names, on a
        # face or not - and sounds by the dozen)
        for index in range(HEAVY_TEXTURES):
            texinfos.append(struct.pack('<8fii32si', 1.0, 0.0, 0.0, 5120.0, 0.0, 1.0, 0.0, 5120.0, 0, 0,
                                        b'rhitest/t%03d' % index, -1))
        entities = entities[:-1] + b''.join(
            b'{\n"classname" "target_speaker"\n"origin" "0 0 0"\n"noise" "world/s%03d.wav"\n}\n' % index
            for index in range(HEAVY_SOUNDS)) + b'\0'
        # (...and faces by the thousand, each with its lightmap: in no
        # leaf, so never drawn, but loaded as every face of a level is)
        first_info = len(texinfos) - HEAVY_TEXTURES
        floor = plane([0.0, 0.0, 1.0], -2000.0)
        for index in range(HEAVY_FACES):
            x0, y0 = (index % 80) * 128.0 - 5120.0, (index // 80) * 128.0 - 5120.0
            first = len(vertices)
            vertices += [(x0, y0, -2000.0), (x0 + 128.0, y0, -2000.0),
                         (x0 + 128.0, y0 + 128.0, -2000.0), (x0, y0 + 128.0, -2000.0)]
            first_edge = len(surfedges)
            for i in range(4):
                edges.append((first + i, first + (i + 1) % 4))
                surfedges.append(len(edges) - 1)
            light_at = len(lighting)
            lighting += bytes([40 + index % 100, 60, 90]) * (9 * 9)
            faces.append(struct.pack('<Hhihh4Bi', floor, 0, first_edge, 4, first_info + index % HEAVY_TEXTURES,
                                     0, 255, 255, 255, light_at))
    # (the panel as a mover with solid of its own - a lift's cage, with a
    # floor under the player and a roof over them and the player inside its
    # bounds but in none of its solid; or a door's slab through the player
    # where they stand, which opens to well above them)
    panel_model = None
    if mode in ('cage', 'crush', 'hubload') or shot or props:
        slabs = [((21.0, -60.0, -60.0), (23.0, 60.0, 40.0))] if shot else [((99.0, -48.0, -56.0), (101.0, 48.0, 8.0))] if props else ([((-100.0, -36.0, -64.0), (-28.0, 36.0, -60.0)), ((-100.0, -36.0, 40.0), (-28.0, 36.0, 44.0))]
                 if mode in ('cage', 'hubload') else [((-80.0, -16.0, -50.0), (-48.0, 16.0, -30.0))])

        def slab_tree(blo, bhi):
            first_side = len(brushsides)
            for a in range(3):
                for s2 in range(2):
                    n = [0.0, 0.0, 0.0]
                    n[a] = 1.0 if s2 else -1.0
                    brushsides.append(struct.pack('<Hh', plane(n, (bhi[a] if s2 else blo[a]) * n[a]), 0))
            brushes.append(struct.pack('<iii', first_side, 6, 1))
            leafbrushes.append(len(brushes) - 1)
            leafs.append(struct.pack('<ihh6h4H', 1, -1, 0, int(blo[0]), int(blo[1]), int(blo[2]),
                                     int(bhi[0]), int(bhi[1]), int(bhi[2]), 0, 0, len(leafbrushes) - 1, 1))
            inside = -(len(leafs) - 1 + 1)
            head = len(nodes)
            for index in range(6):
                a, high = index // 2, index % 2
                n = [0.0, 0.0, 0.0]
                n[a] = 1.0
                nxt = head + index + 1 if index < 5 else inside
                # (in front of a +axis plane is the greater coordinate:
                # outside past the high face, on the way in past the low)
                children = (-2, nxt) if high else (nxt, -2)
                nodes.append(struct.pack('<iii6hHH', plane(n, bhi[a] if high else blo[a]), children[0], children[1],
                                         int(blo[0]), int(blo[1]), int(blo[2]), int(bhi[0]), int(bhi[1]), int(bhi[2]), 0, 0))
            return head

        heads = [slab_tree(blo, bhi) for blo, bhi in slabs]
        head = heads[0]
        if len(heads) == 2:
            # (the roof above a level between the two, the floor below it)
            head = len(nodes)
            nodes.append(struct.pack('<iii6hHH', plane([0.0, 0.0, 1.0], 0.0), heads[1], heads[0],
                                     -100, -36, -64, -28, 36, 44, 0, 0))
        mlo = [min(b[0][i] for b in slabs) for i in range(3)]
        mhi = [max(b[1][i] for b in slabs) for i in range(3)]
        panel_model = struct.pack('<9fiii', mlo[0], mlo[1], mlo[2], mhi[0], mhi[1], mhi[2], 0, 0, 0, head, room_faces, 1)
        entities = entities.replace(b'{\n"classname" "target_laser"\n"origin" "-64 -100 -30"\n"angle" "90"\n"spawnflags" "3"\n}\n', b'')
        entities = entities.replace(b'{\n"classname" "func_wall"\n"model" "*1"\n}\n',
                                    b'{\n"classname" "func_door"\n"model" "*1"\n"angle" "-1"\n"targetname" "lift"\n"lip" "-70"\n}\n')
        assert b'func_door' in entities
        if mode == 'hubload':
            # (the cage is sent down a second into the level, slowly, and
            # does not stop for what is under its roof: left on its way, it
            # is at the bottom ten seconds later, and on its way if not)
            entities = entities.replace(b'"targetname" "lift"\n"lip" "-70"\n}\n',
                                        b'"targetname" "lift"\n"lip" "-70"\n"speed" "20"\n"wait" "-1"\n"dmg" "20"\n}\n'
                                        b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "lift"\n"delay" "1"\n}\n')
            assert b'trigger_always' in entities
    if busy:
        # (nothing burns the player; what stands about moves)
        entities = entities.replace(b'"origin" "-64 -100 -30"', b'"origin" "-120 -100 40"')
        entities = entities[:-1] + b''.join(
            b'{\n"classname" "misc_banner"\n"origin" "%d %d %d"\n"angle" "%d"\n}\n'
            % (-20 + index % 6 * 24, -90 + index // 6 * 60, -40 + index % 3 * 20, index * 40) for index in range(24)) + b'\0'
    if mode == 'unhurt':
        # (without the laser that burns the player: no flash)
        entities = entities.replace(b'"origin" "-64 -100 -30"', b'"origin" "-120 -100 40"')
    if props:
        entities = entities.replace(b'"classname" "misc_explobox"', b'"classname" "misc_iraq_pottery"')
        entities = entities.replace(b'"classname" "misc_teleporter"\n"origin" "70 -40 -40"\n"target" "dest"',
                                    b'"classname" "misc_generic_chair_office"\n"origin" "40 -30 -50"')
        # (the panel is what breaks, and says so; rounds lie about; and what
        # burns the player and stands before it is not there)
        for was in (b'func_wall', b'func_door'):
            entities = entities.replace(b'"classname" "' + was + b'"', b'"classname" "func_breakable_brush"\n"material" "7"\n"message" "The panel is broken."')
        entities = entities.replace(b'"origin" "-64 -100 -30"', b'"origin" "-120 -100 40"')
        entities = entities.replace(b'"classname" "misc_teleporter_dest"', b'"classname" "item_ammo_sp_pistol"')
        entities = entities.replace(b'"angle" "20"', b'"angle" "0"')
        if mode in ('sofman', 'softurned', 'sofpast', 'soffoe', 'sofmiss', 'sofkneel', 'sofroll', 'sofhand', 'sofleg', 'sofdark', 'sofblind', 'sofdown', 'sofwrithe', 'sofaside', 'sofheels', 'sofarmor', 'sofgreet', 'sofface', 'soflean', 'soffirm', 'sofhear', 'sofhush', 'sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofneck', 'sofgroin', 'sofgren', 'sofshine'):
            # (somebody before the player, whose death is told of: with his
            # back to him, or - soffoe - facing him, and he has seen him)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"\n"killtarget" "said"\n' + (
                                            b'"angle" "180"' if mode in ('soffoe', 'sofmiss', 'soflean', 'sofkneel', 'sofroll', 'sofhand', 'sofaside', 'sofheels', 'sofface') else b'"angle" "180"\n"health" "5000"' if mode in ('sofleg', 'sofdark', 'sofdown') else b'"angle" "180"\n"health" "20"' if mode == 'sofwrithe' else b'"angle" "180"\n"spawnflags" "128"' if mode in ('soffirm', 'sofblind') else b'"angle" "180"\n"spawnflags" "524288"' if mode == 'sofgren' else b'"angle" "0"\n"spawnflags" "6"')
                                        + b'\n}\n{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "The man is dead."')
            assert b'm_irq_msoldier2b' in entities
            if mode == 'softurned':
                # (that is told only when he looks where he does not)
                entities = entities.replace(b'"killtarget" "said"\n', b'"killtarget" "said"\n"killfacing" "aside"\n', 1)
                entities = entities.rstrip(b'\0') + b'{\n"classname" "info_notnull"\n"origin" "40 90 -30"\n"targetname" "aside"\n}\n\0'
        if mode in ('sofhear', 'sofhush'):
            # (...with his back to him, blind but not deaf, and the player with
            # his to him: he has a pistol, or a rifle that is not heard)
            entities = entities.replace(b'"angle" "0"\n"spawnflags" "6"', b'"angle" "0"\n"spawnflags" "2"')
            entities = entities.replace(b'"origin" "-64 0 -40"\n"angle" "0"', b'"origin" "-64 0 -40"\n"angle" "180"')
            assert b'"spawnflags" "2"' in entities and b'"angle" "180"' in entities
            if mode == 'sofhush':
                entities = entities.rstrip(b'\0') + b'{\n"classname" "item_weapon_sniper_rifle"\n"origin" "-64 0 -40"\n}\n\0'
        if mode == 'sofarmor':
            # (...one who wears armor)
            entities = entities.replace(b'm_irq_msoldier2b', b'm_irq_mbodyguard')
        if mode == 'sofgreet':
            # (...one who has no quarrel with the player, near by)
            entities = entities.replace(b'"m_irq_msoldier2b"\n"origin" "40 0 -30"', b'"m_irq_moilworker"\n"origin" "-6 0 -30"')
            assert b'm_irq_moilworker' in entities
        if mode == 'sofdown':
            # (...and the player has the larger pistol)
            entities = entities.rstrip(b'\0') + b'{\n"classname" "item_weapon_pistol2"\n"origin" "-64 0 -40"\n}\n\0'
        if mode == 'sofdark':
            # (...and the player has what dazzles)
            entities = entities.rstrip(b'\0') + b'{\n"classname" "item_equip_flashpack"\n"origin" "-64 0 -40"\n}\n\0'
        if mode == 'sofroll':
            # (...and the player looks past him)
            entities = entities.replace(b'"origin" "-64 0 -40"\n"angle" "0"', b'"origin" "-64 0 -40"\n"angle" "-14"')
            assert b'"angle" "-14"' in entities
        if mode in ('soflean', 'soffirm', 'sofblind'):
            # (...or would have, but for the panel, which the player can
            # lean past to his left)
            entities = entities.replace(b'"classname" "func_breakable_brush"', b'"classname" "func_wall"\n"origin" "-130 -40 0"')
            assert b'-130 -40' in entities
            entities = entities.replace(b'"origin" "20 -60 -20"', b'"origin" "120 -100 40"')
        if mode == 'sofshine':
            # (farther off: the lamp is behind him, and his shadow before him)
            entities = entities.replace(b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"', b'"classname" "m_irq_msoldier2b"\n"origin" "84 0 -30"')
        if mode == 'sofgren':
            # (one of those who throw, across the room, where the panel was)
            entities = entities.replace(b'"classname" "func_breakable_brush"', b'"classname" "info_notnull"')
            entities = entities.replace(b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"', b'"classname" "m_irq_mrepguard1b"\n"origin" "108 0 -26"')
            entities = entities.replace(b'"origin" "-64 0 -40"\n"angle" "0"', b'"origin" "-108 0 -40"\n"angle" "0"')
            assert b'-108 0 -40' in entities
        if mode in ('sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofneck', 'sofgroin'):
            # (at the player's feet: what takes a limb off)
            entities = entities.rstrip(b'\0') + b'{\n"classname" "item_weapon_pistol2"\n"origin" "-64 0 -40"\n}\n\0'
        if mode == 'sofblown':
            # (a man where the player's grenade goes off)
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "item_equip_grenade"\n"origin" "-64 0 -40"\n}\n'
                b'{\n"classname" "m_irq_msoldier2b"\n"origin" "90 0 -26"\n"angle" "0"\n"spawnflags" "6"\n"health" "10"\n}\n\0')
        if mode == 'sofsound':
            # (two parts of a level, one gone to after another; what is
            # heard near the player, and what is too far; and a hum less)
            entities = entities.replace(b'{\n"classname" "worldspawn"\n', b'{\n"classname" "worldspawn"\n"musicset" "BOX"\n', 1)
            entities = entities.replace(b'"classname" "target_speaker"', b'"classname" "info_notnull"')
            entities = entities.rstrip(b'\0') + b''.join(
                b'{\n"classname" "func_ambientset"\n"origin" "0 0 0"\n"targetname" "%s"\n"soundname" "%s"\n}\n'
                b'{\n"classname" "trigger_once"\n"model" "*1"\n"origin" "-164 0 0"\n"target" "%s"\n"delay" "%d"\n}\n' % (name, of, name, when)
                for name, of, when in ((b'one', b'ROOM', 1), (b'two', b'Yard', 6))) + b''.join(
                b'{\n"classname" "environ_soundgen"\n"origin" "%s"\n"soundname" "%s"\n"spawnflags" "%d"\n}\n' % what
                for what in ((b'-64 60 -20', b'Engine', 0), (b'110 -60 -20', b'Clock', 0), (b'-64 0 -20', b'Alarm', 1))) + b''.join(
                # (...and more in view than is sorted without room for it)
                b'{\n"classname" "misc_iraq_pottery"\n"origin" "%d %d 20"\n}\n' % (60 + n % 5 * 12, n // 5 * 12 - 80)
                for n in range(70)) + b'\0'
        if mode == 'sofequip':
            # (at the player's feet: something to throw, a rifle and rounds)
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "item_equip_grenade"\n"origin" "-64 0 -40"\n}\n'
                b'{\n"classname" "item_weapon_sniper_rifle"\n"origin" "-64 0 -40"\n}\n'
                b'{\n"classname" "item_ammo_sp_auto"\n"origin" "-60 0 -40"\n}\n\0')
        if mode in SOF_THINGS:
            # (a thing before the player, and what sets it going)
            entities = entities.rstrip(b'\0') + SOF_THINGS[mode][0] + b'\0'
        if mode == 'sofcarry':
            # (two that he can carry, at his feet, and one that is too much)
            entities = entities.rstrip(b'\0') + b''.join(
                b'{\n"classname" "item_weapon_%s"\n"origin" "%d 0 -40"\n}\n' % (name, x)
                for name, x in ((b'shotgun', -64), (b'assault_rifle', -64), (b'machinegun', -58))) + b'\0'
        if mode == 'sofalarm':
            entities = entities.replace(b'"classname" "worldspawn"\n', b'"classname" "worldspawn"\n"spawn1" "m_irq_msoldier2b"\n', 1)
        if mode == 'sofdog':
            # (a dog across the room, that has seen the player)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_x_rottweiler"\n"origin" "10 0 -40"\n"angle" "180"\n"killtarget" "said"\n}\n'
                                        b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "The dog is dead."')
            assert b'm_x_rottweiler' in entities
        if mode == 'sofgun':
            # (a gun nobody holds: it looks aside, and has its second skin)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "misc_generic_gun_auto"\n"origin" "64 0 -20"\n"angle" "90"\n"spawnflags" "13"\n"minpitch" "45"\n"skin" "1"\n"target" "said"\n}\n'
                                        b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "The gun is gone."')
            assert b'gun_auto' in entities
        if mode == 'sofdekker':
            # (the last of them, who sets guns on the player when he has had
            # enough; and is torn apart when a scene has it so)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_x_mraiderboss2"\n"origin" "40 0 -30"\n"angle" "180"\n"killtarget" "split"\n}\n'
                                        b'{\n"classname" "func_Dekker_console"\n"origin" "60 0 -30"\n}\n'
                                        b'{\n"classname" "func_Dekker_diehere"\n"origin" "40 20 -30"\n}\n'
                                        b'{\n"classname" "func_Dekker_split"\n"origin" "0 0 0"\n"targetname" "split"\n}\n'
                                        b'{\n"classname" "misc_generic_gun_castle"\n"origin" "60 90 -30"\n"angle" "180"\n"targetname" "dekkergun2"\n"spawnflags" "52"\n"wait" "5"')
            assert b'Dekker_split' in entities
        if mode in ('sofaim', 'sofaims'):
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"', b'"classname" "info_notnull"\n"origin" "40 30 -40"')
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "m_x_tank"\n"origin" "90 60 -20"\n"angle" "180"\n"targetname" "tank"\n}\n'
                b'{\n"classname" "m_x_chopper_green"\n"origin" "60 -60 0"\n"spawnflags" "1"\n"targetname" "heli"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/aim"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"\n}\n\0')
        if mode == 'sofhalf':
            # (the last of them, who is cut in two after a second)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_x_mraiderboss2"\n"origin" "120 20 -30"\n"angle" "180"')
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "func_Dekker_split"\n"origin" "0 0 0"\n"targetname" "split"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "split"\n"delay" "1"\n}\n\0')
        if mode == 'sofglass':
            # (a helicopter in a box that is half holes, with a gun that a
            # script tells to look up; and a crate that leans to one side)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "misc_iraq_pottery"\n"origin" "40 60 -30"\n"angles" "0 0 40"')
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "m_x_chopper_green"\n"origin" "120 10 20"\n"angle" "180"\n"spawnflags" "1"\n"targetname" "heli"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/look"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"\n}\n\0')
        if mode == 'sofmission':
            # (two seconds, and what comes of them; a tank and a helicopter
            # that a script has something for; and something new to do)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"', b'"classname" "info_notnull"\n"origin" "40 30 -40"')
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "trigger_countdown"\n"model" "*1"\n"origin" "0 0 300"\n"spawnflags" "3"\n"count" "2"\n"targetname" "begin"\n"target" "late"\n}\n'
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "late"\n"message" "Time is up."\n}\n'
                b'{\n"classname" "m_x_tank"\n"origin" "90 60 -20"\n"angle" "180"\n"targetname" "tank"\n"killtarget" "gone"\n}\n'
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "gone"\n"message" "The tank is gone."\n}\n'
                b'{\n"classname" "m_x_chopper_green"\n"origin" "60 -60 0"\n"spawnflags" "1"\n"targetname" "heli"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/ride"\n}\n'
                b'{\n"classname" "trigger_objectives"\n"model" "*1"\n"origin" "-164 0 0"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"\n}\n\0')
        if mode == 'sofgone':
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"\n"angle" "0"\n"spawnflags" "6"\n"targetname" "him"\n"killtarget" "gone"\n}\n'
                                        b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "gone"\n"script" "rhitest/gone"')
            assert b'rhitest/gone' in entities
        if mode in ('soforder', 'sofkill', 'sofhostage', 'sofhostages'):
            # (one who is not to die, in a level where one is one too many;
            # and in one that does not say)
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"\n"angle" "0"\n"spawnflags" "6"\n"targetname" "him"\n}\n'
                                        b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/order"\n}\n'
                                        b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"'
                                        if mode in ('soforder', 'sofkill') else
                                        b'"classname" "m_irq_msoldier2b"\n"origin" "40 0 -30"\n"angle" "0"\n"spawnflags" "16390"')
            assert b'"spawnflags" "6"' in entities or b'16390' in entities
            if mode == 'sofkill':
                entities = entities.rstrip(b'\0') + (
                    b'{\n"classname" "m_irq_msoldier2b"\n"origin" "40 90 -30"\n"angle" "0"\n"spawnflags" "6"\n"health" "5000"\n"targetname" "other"\n"killtarget" "said"\n}\n'
                    b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "said"\n"script" "rhitest/dead"\n}\n\0')
            if mode == 'sofhostage':
                entities = entities.replace(b'"classname" "worldspawn"', b'"classname" "worldspawn"\n"maxDeadHostages" "1"', 1)
                assert b'maxDeadHostages' in entities
        if mode in ('sofmonitor', 'sofbang', 'sofscope'):
            # (a monitor is looked at from the first second on, by who stands
            # where the use key says something; and there is a bang)
            a = entities.index(b'{\n"classname" "func_breakable_brush"')
            entities = entities[:a] + entities[entities.index(b'}\n', a) + 2:]
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "trigger_once"\n"model" "*1"\n"origin" "-164 0 0"\n"spawnflags" "8"\n"target" "said"\n}\n'
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "He uses it."\n}\n'
                b'{\n"classname" "func_remote_camera"\n"origin" "60 60 30"\n"volume" "4"\n"targetname" "begin"\n"target" "there"\n}\n'
                b'{\n"classname" "info_notnull"\n"origin" "0 0 0"\n"targetname" "there"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"\n}\n')
            if mode == 'sofscope':
                # (...through a scope, which is made nearer)
                entities = entities.replace(b'"volume" "4"', b'"volume" "16"') + (
                    b'{\n"classname" "func_snipercam_zoom"\n"origin" "0 0 0"\n"wait" "20"\n"targetname" "near"\n}\n'
                    b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "near"\n"delay" "2"\n}\n')
            if mode == 'sofbang':
                entities += (b'{\n"classname" "target_explosion"\n"origin" "-20 0 -20"\n"dmg" "60"\n"targetname" "bang"\n}\n'
                             b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "bang"\n"delay" "2"\n}\n')
            entities += b'\0'
        if mode == 'sofbody':
            # (a door that slides away from between the player and somebody,
            # over one who lies there dead)
            a = entities.index(b'{\n"classname" "func_breakable_brush"')
            entities = entities[:a] + entities[entities.index(b'}\n', a) + 2:]
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_irq_msoldier2b"\n"origin" "90 0 -30"\n"angle" "0"\n"spawnflags" "6"\n"killtarget" "said"\n}\n'
                                        b'{\n"classname" "m_irq_msoldier2b"\n"origin" "40 80 -30"\n"spawnflags" "65536"\n}\n'
                                        b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "The way is free."\n}\n'
                                        b'{\n"classname" "func_door"\n"model" "*1"\n"origin" "-60 0 0"\n"angle" "90"\n"wait" "-1"\n"targetname" "slide"\n}\n'
                                        b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "slide"\n"delay" "1"')
            assert b'"targetname" "slide"' in entities
        if mode == 'sofsides':
            # (what is for the key on this side of a door, between two that
            # are on the other)
            a = entities.index(b'{\n"classname" "func_breakable_brush"')
            entities = entities[:a] + entities[entities.index(b'}\n', a) + 2:]
            entities = entities.rstrip(b'\0') + b''.join(
                b'{\n"classname" "trigger_multiple"\n"model" "*1"\n"origin" "%d 0 0"\n"spawnflags" "8"\n"target" "%s"\n}\n' % what
                for what in ((-190, b'locked'), (-148, b'opens'), (-190, b'locked'))) + (
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "locked"\n"message" "It is locked."\n}\n'
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "opens"\n"message" "It opens."\n}\n\0')
        if mode == 'sofuse':
            # (where the player stands, two that the key is for: the first
            # says a line of the level's file and unlocks a pair of doors
            # before him, whose first has a name that nothing calls it by
            # hand; and one that opens, says so)
            a = entities.index(b'{\n"classname" "func_breakable_brush"')
            entities = entities[:a] + entities[entities.index(b'}\n', a) + 2:]
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "trigger_once"\n"model" "*1"\n"origin" "-164 0 0"\n"spawnflags" "8"\n"target" "null"\n"sp_message" "51201"\n}\n'
                b'{\n"classname" "func_door"\n"model" "*1"\n"origin" "-98 0 0"\n"angle" "-1"\n"wait" "-1"\n"team" "pair"\n"spawnflags" "16"\n"targetname" "null"\n}\n'
                b'{\n"classname" "func_door"\n"model" "*1"\n"origin" "-104 0 0"\n"angle" "-1"\n"wait" "-1"\n"team" "pair"\n"spawnflags" "16"\n"target" "said"\n}\n'
                b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "The doors are open."\n}\n\0')
        if mode == 'sofeffect':
            # (one that stays; one that falls, and is another where it lands;
            # one there is no file of; and sparks)
            entities = entities.rstrip(b'\0') + b''.join(
                b'{\n"classname" "%s"\n"origin" "%s"\n"angle" "-1"\n%s}\n' % what for what in (
                    (b'environ_effect_continual', b'0 34 0', b'"soundname" "rhitest/glow"\n'),
                    (b'environ_effect_continual', b'60 0 0', b'"soundname" "rhitest/drop"\n'),
                    (b'environ_fire', b'60 -60 -40', b''),
                    (b'environ_sparkgen', b'100 60 -20', b'"delay" "0.3"\n"wait" "0.2"\n'))) + b'\0'
        if mode == 'sofscene':
            # (somebody who goes to the first corner when he is told, does
            # what there is to do there, and goes on to the last)
            entities = entities.replace(b'{\n"classname" "target_laser"\n"origin" "20 -60 -20"\n"angle" "90"\n"spawnflags" "3"\n}\n', b'')
            entities = entities.replace(b'"classname" "misc_iraq_pottery"\n"origin" "40 30 -40"',
                                        b'"classname" "m_x_msam"\n"origin" "40 60 -30"\n"targetname" "man"\n"target" "first"\n"spawnflags" "6"')
            entities = entities.rstrip(b'\0') + (
                b'{\n"classname" "point_combat"\n"origin" "110 60 -50"\n"targetname" "first"\n"target" "last"\n"spawnflags" "2"\n"waitaction1" "STD_IWAVE_N_A_A"\n"moveaction" "std_wfast_n_a_n"\n}\n'
                b'{\n"classname" "point_combat"\n"origin" "110 -60 -50"\n"targetname" "last"\n"pathtarget" "he"\n"spawnflags" "1"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "he"\n"script" "rhitest/there"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/scene"\n}\n'
                b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"targetname" "begin"\n"script" "rhitest/cut"\n}\n'
                b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "begin"\n"delay" "1"\n}\n\0')
            assert b'm_x_msam' in entities
    if mode in ('sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofneck', 'sofgroin', 'sofdekker'):
        # (he looks down a little: what he shoots is not to be their heads)
        entities = entities.replace(b'"origin" "-64 0 -40"\n"angle" "0"', b'"origin" "-64 0 -40"\n"angles" "7 0 0"')
        assert b'"angles" "7 0 0"' in entities
    if mode == 'h2base':
        # (a thing of Heretic II's in the room: a barrel, by the game's
        # name for one and in its second skin)
        entities = entities.replace(b'{\n"classname" "misc_explobox"\n"origin" "40 30 -40"\n}\n',
                                    b'{\n"classname" "obj_barrel"\n"origin" "40 30 -40"\n"skinnum" "1"\n}\n')
        assert b'obj_barrel' in entities
        if shot:
            entities = entities.replace(b'{\n"classname" "func_door"\n"model" "*1"\n"angle" "-1"\n"targetname" "lift"\n"lip" "-70"\n}\n',
                                        b'{\n"classname" "breakable_brush"\n"model" "*1"\n"health" "20"\n"target" "said"\n}\n'
                                        b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "2"\n}\n')
            assert b'breakable_brush' in entities
        # (and a lever before the player, who stands in its trigger: pushed,
        # it breaks the panel, whose breaking says line 2 of levelmsg.txt)
        entities = entities.replace(b'{\n"classname" "func_wall"\n"model" "*1"\n}\n',
                                    b'{\n"classname" "breakable_brush"\n"model" "*1"\n"spawnflags" "16"\n"targetname" "panel"\n"target" "said"\n}\n'
                                    b'{\n"classname" "trigger_playerpushlever"\n"model" "*1"\n"origin" "-164 0 0"\n"target" "lever"\n}\n'
                                    b'{\n"classname" "obj_lever3"\n"origin" "60 0 -20"\n"targetname" "lever"\n"target" "panel"\n}\n'
                                    b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "said"\n"message" "2"\n"target" "spitter"\n}\n'
                                    # (...and out of it comes a key, thrown up from
                                    # where the player stands; the way in it opens
                                    # says line 3)
                                    b'{\n"classname" "item_spitter"\n"origin" "-64 0 -10"\n"targetname" "spitter"\n"target" "item_puzzle_townkey"\n}\n'
                                    b'{\n"classname" "trigger_playerusepuzzle"\n"model" "*1"\n"origin" "-164 0 0"\n"target" "lock"\n}\n'
                                    b'{\n"classname" "trigger_puzzle"\n"origin" "0 0 0"\n"targetname" "lock"\n"item" "item_puzzle_townkey"\n"target" "opened"\n}\n'
                                    b'{\n"classname" "trigger_relay"\n"origin" "0 0 0"\n"targetname" "opened"\n"message" "3"\n}\n'
                                    b'{\n"classname" "shrine_mana"\n"model" "*1"\n"origin" "-164 0 0"\n}\n')
        if rat:
            entities = entities.replace(b'{\n"classname" "obj_barrel"\n"origin" "40 30 -40"\n"skinnum" "1"\n}\n',
                                        b'{\n"classname" "monster_rat"\n"origin" "60 40 -40"\n"angle" "200"\n"target" "said"\n}\n')
            assert b'monster_rat' in entities
            if leader:
                entities = entities.replace(b'"monster_rat"\n"origin" "60 40 -40"\n', b'"monster_mssithra"\n"origin" "60 40 -56"\n"health" "30"\n')
                assert b'monster_mssithra' in entities
        if foggy:
            entities = entities.rstrip(b'\0') + b'{\n"classname" "trigger_fogdensity"\n"model" "*1"\n"origin" "-164 0 0"\n"target" ".008"\n}\n\0'
        if rope:
            entities = entities.rstrip(b'\0') + b'{\n"classname" "obj_rope"\n"model" "*1"\n"origin" "-164 0 0"\n}\n\0'
        if errand:
            entities = entities.rstrip(b'\0') + (b'{\n"classname" "monster_rat"\n"origin" "0 70 -40"\n"angle" "200"\n"targetname" "rat"\n}\n'
                         b'{\n"classname" "info_buoy"\n"origin" "0 -70 -40"\n"targetname" "place"\n"pathtarget" "said"\n}\n'
                         b'{\n"classname" "trigger_goto_buoy"\n"model" "*1"\n"targetname" "send"\n"target" "rat"\n"pathtarget" "place"\n}\n'
                         b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "send"\n"delay" "1"\n}\n\0')
        if fire:
            entities = entities.replace(b'{\n"classname" "target_laser"\n"origin" "-64 -100 -30"\n"angle" "90"\n"spawnflags" "3"\n}\n', b'')
            entities = entities.rstrip(b'\0') + (b'{\n"classname" "env_fire"\n"origin" "-64 0 -30"\n"scale" "8"\n"spawnflags" "' + fire + b'"\n}\n'
                         b'{\n"classname" "env_water_drip"\n"origin" "0 60 60"\n"count" "120"\n}\n'
                         b'{\n"classname" "env_water_fountain"\n"origin" "20 -60 40"\n"angles" "30 0 0"\n"delay" "100"\n}\n'
                         b'{\n"classname" "env_smoke"\n"origin" "60 0 -60"\n"angle" "-1"\n"wait" "1"\n}\n'
                         b'{\n"classname" "misc_magic_portal"\n"origin" "100 60 0"\n"angle" "180"\n"count" "3"\n}\n'
                         b'{\n"classname" "sound_ambient_mine"\n"origin" "0 0 0"\n"style" "3"\n"spawnflags" "1"\n}\n'
                         b'{\n"classname" "sound_ambient_silverspring"\n"origin" "0 0 0"\n"style" "3"\n"wait" "1"\n}\n'
                         b'{\n"classname" "light_walltorch"\n"origin" "120 0 20"\n"angle" "180"\n"spawnflags" "2"\n"style" "32"\n"targetname" "torch"\n}\n'
                         b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "torch"\n"delay" "1"\n}\n\0')
        if played:
            entities = entities.replace(b'"target" "panel"\n}\n', b'"target" "nothing"\n}\n', 1)
            # (nothing burns the player: it is a long scene)
            entities = entities.replace(b'{\n"classname" "target_laser"\n"origin" "-64 -100 -30"\n"angle" "90"\n"spawnflags" "3"\n}\n', b'')
            entities = entities.rstrip(b'\0') + (b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"script" "rhitest/scene"\n"parm1" "panel"\n}\n'
                         b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"script" "rhitest/endless"\n}\n'
                         b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"script" "rhitest/cut"\n}\n'
                         # (one that ends is used twice, half a second apart)
                         b'{\n"classname" "script_runner"\n"origin" "0 0 0"\n"script" "rhitest/once"\n"targetname" "once"\n}\n'
                         b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "once"\n"delay" "1.5"\n}\n'
                         b'{\n"classname" "trigger_always"\n"origin" "0 0 0"\n"target" "once"\n"delay" "2"\n}\n'
                         b'{\n"classname" "misc_remote_camera"\n"origin" "100 100 40"\n"targetname" "cam"\n"target" "tome"\n"spawnflags" "2"\n}\n'
                         b'{\n"classname" "character_tome"\n"origin" "0 60 0"\n"targetname" "tome"\n}\n\0')
        assert shot or b'obj_lever3' in entities
    if mode in ('fight', 'beaten'):
        # (some of everybody who fights, for a state of the game to have
        # what each is in the middle of)
        entities = entities.replace(b'"origin" "-64 -100 -30"', b'"origin" "-120 -100 40"')
        entities = entities[:-1] + b''.join(
            b'{\n"classname" "monster_%s"\n"origin" "%d %d %d"\n"angle" "180"\n}\n' % (name, x, y, z)
            for name, x, y, z in ((b'soldier', 90, 90, -36), (b'infantry', 90, 30, -36), (b'flyer', 40, -90, 20), (b'berserk', 40, 90, -36),
                                  (b'gunner', 90, -90, -36), (b'soldier_ss', -20, 90, -36), (b'floater', -20, -90, 20),
                                  # (...and of a mission pack's own, which the others do not know)
                                  (b'stalker', 20, 0, -30), (b'medic_commander', -80, 90, -36), (b'gekk', 20, 0, -30), (b'gladb', -80, 90, -36),
                                  (b'hound', 20, 0, -30), (b'sentien', -80, 90, -30))) + b'\0'
    if mode in ('flags', 'linkflags', 'linkflagged'):
        # (Capture the Flag: the flags, where who starts for one of them is
        # soon at the other, and somewhere to start for each)
        entities = entities[:-1] + b''.join(
            b'{\n"classname" "%s"\n"origin" "%d %d -36"\n"angle" "%d"\n}\n' % at
            for at in ((b'info_player_team1', -30, -80, 0), (b'item_flag_team2', 10, -80, 0),
                       (b'info_player_team2', 90, 60, 180), (b'item_flag_team1', 40, 60, 0),
                       (b'info_player_deathmatch', 0, 0, 90), (b'weapon_rocketlauncher', -40, 60, 0))) + b'\0'
    if mode in ('door', 'walk', 'hubload'):
        # (the panel's colours are looked for as they are: nothing burns
        # the player, so nothing tints the view)
        entities = entities.replace(b'{\n"classname" "target_laser"\n"origin" "-64 -100 -30"\n"angle" "90"\n"spawnflags" "3"\n}\n', b'')
    lumps = [
        entities,
        b''.join(planes),
        b''.join(struct.pack('<3f', *v) for v in vertices),
        struct.pack('<iii', 1, 12, 13) + b'\x01\x01',
        b''.join(nodes),
        b''.join(texinfos),
        b''.join(faces),
        bytes(lighting),
        b''.join(leafs),
        b''.join(struct.pack('<H', i) for i in range(room_faces)),
        b''.join(struct.pack('<H', i) for i in leafbrushes),
        b''.join(struct.pack('<HH', *e) for e in edges),
        b''.join(struct.pack('<i', e) for e in surfedges),
        # (the panel's head "node" is the room's leaf: nothing to walk into)
        struct.pack('<9fiii', -144, -144, -80, 144, 144, 80, 0, 0, 0, 0, 0, room_faces)
        + (panel_model or struct.pack('<9fiii', panel_x - 1, panel_lo[0], panel_lo[1], panel_x + 1, panel_hi[0], panel_hi[1],
                                      0, 0, 0, -2, room_faces, 1)),
        b''.join(brushes),
        b''.join(brushsides),
        b'',
        struct.pack('<iiii', 0, 0, 0, 0),
        struct.pack('<ii', 0, 0),
    ]
    header = b'IBSP' + struct.pack('<i', 38)
    at = 8 + 19 * 8
    body = bytearray()
    for lump in lumps:
        header += struct.pack('<ii', at + len(body), len(lump))
        body += lump + bytes(-len(lump) % 4)
    return header + bytes(body)


def m32(name, width, height, pixels):
    """A 32-bit texture: Soldier of Fortune's and, as a picture, Heretic II's."""
    return (struct.pack('<I', 4) + name.encode().ljust(128, b'\0') + bytes(384)
            + struct.pack('<16I16I16I', *([width] + [0] * 15 + [height] + [0] * 15 + [968] + [0] * 15))
            + bytes(968 - 4 - 512 - 192) + bytes(pixels))


def eft(*parts):
    """One of Soldier of Fortune's effects (.eft, version 3), of a part each
    for ("emit", picture, what it is as a dict), ("sound", name) and
    ("mark", picture, size)."""
    def floats(*v):
        return struct.pack('<%df' % len(v), *v)
    out = floats(3, 0, 5000, 5000, len(parts))
    for part in parts:
        name = part[1].encode().ljust(64, b'\0')
        if part[0] == 'sound':
            out += floats(1) + name + floats(0.01, 0.01, 1, 1)
        elif part[0] == 'mark':
            out += floats(3) + bytes(4) + name + floats(part[2], part[2], 0, 0) + struct.pack('<i', 1)
        else:
            is_ = dict(look=0, fall=0, size=8, color=(255, 255, 255), how=0x21, life=4000, hit='', trail='')
            is_.update(part[2])
            size, life = is_['size'], is_['life']
            out += (floats(0, 3, 9, 9, 0, 0) + struct.pack('<4i', 0, 1, 0, 0) + bytes(36) + floats(64, 1, 0, 1, 0)
                    + floats(7) + bytes(24) + bytes(16) + floats(is_['fall'], is_['fall'])
                    + struct.pack('<i', is_['look']) + floats(*[size] * 8) + struct.pack('<i', 0) + floats(20, 20)
                    + name + floats(life, life) + floats(*[c for c in is_['color'] for _ in range(2)])
                    + floats(255, 255, 1, 0.5, 0, 0, 0, 0) + struct.pack('<i', is_['how']))
            out += bytes(24) + floats(0.7) + is_['hit'].encode().ljust(64, b'\0')
            out += floats(10) + is_['trail'].encode().ljust(64, b'\0') + bytes(48) + struct.pack('<2i', 0, 0)
            out += floats(9, 9, 0) + floats(0, 0)
        out += floats(0, 0)
    return out + floats(5000, 5000)


def bsp46(data, lamps=(), fog=None, edge=False):
    """The level as Soldier of Fortune has it: version 46, faces that say how
    their light samples lie and have one for every 32 texels where they can,
    leafs with a volume of fog, and three lumps more, of which one has the
    lamps (an origin, a color, how far, a kind). All of it is in a fog, if there
    is one, and the wall farthest along x is where it ends with an edge."""
    lumps = []
    for i in range(19):
        at, size = struct.unpack('<ii', data[8 + i * 8:16 + i * 8])
        lumps.append(data[at:at + size])
    points = [struct.unpack('<3f', lumps[2][i:i + 12]) for i in range(0, len(lumps[2]), 12)]
    edges = [struct.unpack('<2H', lumps[11][i:i + 4]) for i in range(0, len(lumps[11]), 4)]
    faces, lighting, pieces = bytearray(), bytearray(), bytearray()
    end = max(p[0] for p in points)
    for i in range(0, len(lumps[6]), 20):
        plane, side, first, count, tex = struct.unpack('<Hhihh', lumps[6][i:i + 12])
        styles, light_at = lumps[6][i + 12:i + 16], struct.unpack('<i', lumps[6][i + 16:i + 20])[0]
        if edge and all(points[edges[abs(e)][e < 0]][0] == end for e in struct.unpack('<%di' % count, lumps[12][first * 4:(first + count) * 4])):
            old = lumps[5][tex * 76:tex * 76 + 76]
            tex = len(lumps[5]) // 76
            lumps[5] += old[:32] + struct.pack('<i', 0x10000) + old[36:]
        out = struct.pack('<HhihhhHiH', plane, side, first, count, tex, -1, 0, -1, 0)
        if fog:
            out = struct.pack('<HhihhhHiH', plane, side, first, count, tex, 0, 0, len(pieces) // 8, 1)
            pieces += struct.pack('<ii', first, count)
        if light_at < 0:
            faces += out + bytes(22)
            continue
        axes = struct.unpack('<8f', lumps[5][tex * 76:tex * 76 + 32])
        low, size = [], []
        for j in range(2):
            values = []
            for e in struct.unpack('<%di' % count, lumps[12][first * 4:(first + count) * 4]):
                p = points[edges[e][0]] if e >= 0 else points[edges[-e][1]]
                values.append(sum(p[k] * axes[j * 4 + k] for k in range(3)) + axes[j * 4 + 3])
            low.append(int(min(values) // 16) * 16)
            size.append(-int(-max(values) // 16) * 16 - low[j])
        samples = [v // 16 + 1 for v in size]
        scale = [2 if n & 1 else 1 for n in samples]
        out += styles + struct.pack('<Hi', 0, len(lighting))
        out += bytes(((samples[0] - 1) // scale[0] + 1, (samples[1] - 1) // scale[1] + 1, scale[0], scale[1]))
        out += struct.pack('<4h', low[0], low[1], size[0], size[1])
        for style in styles:
            if style == 255:
                break
            for y in range(0, samples[1], scale[1]):
                for x in range(0, samples[0], scale[0]):
                    at = light_at + (y * samples[0] + x) * 3
                    lighting += lumps[7][at:at + 3]
            light_at += samples[0] * samples[1] * 3
        faces += out
    lumps[6], lumps[7] = bytes(faces), bytes(lighting)
    lumps[8] = b''.join(lumps[8][i:i + 8] + struct.pack('<h', 0 if fog else -1) + lumps[8][i + 8:i + 28] + bytes(2)
                        for i in range(0, len(lumps[8]), 28))
    lumps += [bytes(pieces), b''.join(struct.pack('<7f2i', *lamp, 0) for lamp in lamps), fog or b'']
    header, body = b'IBSP' + struct.pack('<i', 46), bytearray()
    for lump in lumps:
        header += struct.pack('<ii', 8 + 22 * 8 + len(body), len(lump))
        body += lump + bytes(-len(lump) % 4)
    return header + bytes(body)


def sof_menus():
    """Soldier of Fortune's menus, as few as show what they are made of: a
    page of what there is to do, one to choose arms on, one that pops up over
    that and goes to the level, and a font of which each letter is a block."""
    def page(*lines):
        return ('<stm>\r\n' + '\r\n'.join(lines) + '\r\n</stm>\r\n').encode()

    letters = b''.join(struct.pack('<4f3i', 0.25, 0.25, 0.75, 0.75, 6, 8, 8) for _ in range(224))
    files = {'pics/menus/fonts/%s.fnt' % name: letters for name in ('font1', 'font2', 'font4', 'inttext')}
    for name in ('fonts/font1', 'fonts/font2', 'fonts/font4', 'fonts/inttext', 'cursor/cursor', 'weapons/open', 'weapons/box'):
        files['pics/menus/%s.m32' % name] = m32(name, 32, 32, b'\xff' * 4096)
    files['ghoul/menus/panel.ghb'] = ghb('PANEL', 100.0, [('NULL_LEFT', (-150.0, 100.0, 0.0)), ('NULL_RIGHT', (150.0, 100.0, 0.0))])
    files['ghoul/menus/knob.ghb'] = ghb('KNOB', 40.0, [('MIDDLE', (0.0, 0.0, 0.0))])
    files['ghoul/menus/panel.tga'] = tga(32, 32, lambda x, y: (0, 255, 0))
    files['ghoul/menus/knob.tga'] = tga(32, 32, lambda x, y: (0, 0, 255))
    files['strip/menu_rhi.sp'] = (b'VERSION 1\r\nID 202\r\nREFERENCE MENU_RHI\r\n'
                                  b'INDEX 1\r\n{\r\n   REFERENCE SAID\r\n   TEXT_ENGLISH "It is "so" said."\r\n}\r\n')
    files['menus/tints.rmf'] = b'<tint red 0xff0000ff>\r\n<tint blue 0xffff0000>\r\n'
    files['menus/main.rmf'] = page('<text "main" key mouse1 "menu outfit">')
    files['menus/objectives.rmf'] = page(
        '<include tints>', '<strings menu_rhi>', '<ikey "menu objectives" "popmenu">', '<cbuf "shotgun;sv getgamestats;stat_guyskilled;stat_throatshots;stat_nutshots;stat_headshots;stat_cashearned">', '<backdrop bgcolor red>',
        '<bghoul "panel" xoff 320 yoff 160 time 0.0>', '<ghoul "knob" bgbolt "NULL_LEFT" "MIDDLE">',
        '<frame said 200 0 page said border 4 1 blue>', '<center>', '<text "^MENU_RHI_SAID^" tint blue>',
        '<blank 40 40 bbolt "NULL_RIGHT" key mouse1 "menu outfit" tip "on">').replace(b'<stm>', b'<stm command updateinven>')
    files['menus/said.rmf'] = page('<vbar>', *['a line of it that goes on<br>'] * 60)
    files['menus/outfit.rmf'] = page(
        '<set shotgun 0>', '<set shotgun_info "weapons/box,1,shells,2">', '<set shells_info "weapons/box,20,none,1">',
        '<center>', '<hbr>' * 20, '<selection "weapons/open" 320 64>', '<hbr>' * 4, '<text "take it" key mouse1 "select shotgun">',
        '<hbr>' * 4, '<text "go" key mouse1 "menu sure">', '<slider min 0 max 1 cvar menu_rhi>', '<list "a,b" cvar menu_rhi>',
        '<input cvar name>', '<loadbox cvar menu_save>')
    files['menus/sure.rmf'] = page('<center>', '<hbr>' * 10, '<text "yes" key mouse1 "loading;gamemap box">').replace(
        b'<stm>', b'<stm resize 200 200>')
    return files


def ghb(texture, size, bolts=(), sequences=(('BOX', ()),), place=(0.0, 0.0, 0.0), parts=None, shine=(0, 0, 0), holes=False, opacity=1, goes=('STD_W',)):
    """A model of Soldier of Fortune's: a box that grows by half over the
    second half of a sequence, one frame to a chunk; with a node for each of
    the bolts. A sequence is a name and what happens in it, and when; what
    begins with one of `goes` goes 5 units a frame, by its QUAKE_ORIGIN. Its parts,
    if it is not one box: a name, a texture and two corners of each, 0 to 1. What
    shines of it: how red it is, how narrow, and how much. With holes, its
    picture's alpha counts; and its opacity."""
    parts = parts or (('BOX', texture, (0, 0, 0), (1, 1, 1)),)
    def string(text):
        return struct.pack('<I', len(text)) + text.encode()

    def const(value):
        return b'\x01' + value

    unit = struct.pack('<16f', *(1.0 if i % 5 == 0 else 0.0 for i in range(16))) + struct.pack('<I', 1)
    frames, corners, points = 4 * len(sequences), [], [
        (hi[0] if x else lo[0], hi[1] if y else lo[1], hi[2] if z else lo[2])
        for _, _, lo, hi in parts for z in (0, 1) for y in (0, 1) for x in (0, 1)]
    indexes, lists = [], []
    for part in range(len(parts)):
        at = len(indexes)
        for a, b, c, d in ((0, 2, 3, 1), (4, 5, 7, 6), (0, 1, 5, 4), (2, 6, 7, 3), (0, 4, 6, 2), (1, 3, 7, 5)):
            first = len(corners)
            corners += [(part * 8 + p, part * 8 + p, -1 - uv) for uv, p in enumerate((a, b, c, d))]
            # (a fan of four, and no triangles by themselves)
            indexes += [-4, first, first + 1, first + 2, first + 3]
        indexes += [0, 0]
        lists.append((at, len(indexes) - at))
    chunk_data, chunks = bytearray(), bytearray()
    for frame in range(frames):
        at = len(chunk_data)
        bits, value = 0, 0
        for p in points:
            for axis in range(3):
                value |= int(p[axis] * 255) << bits
                bits += 8
        chunk_data += value.to_bytes(bits // 8, 'little') + bytes(4)
        normals = len(chunk_data)
        chunk_data += bytes(4 for _ in points) + bytes(4)
        width = size * (1.5 if frame % 4 >= 2 else 1.0)
        chunks += struct.pack('<II6f3B2I', frame, 1, *([width / 255] * 3 + [-width / 2 + v for v in place] + [8] * 3 + [at, normals]))
    sections = [b''.join(struct.pack('<3I', part, part, 1) for part in range(len(parts))), b'', struct.pack('<8f', 0, 0, 1, 0, 1, 1, 0, 1), b'',
                b''.join(struct.pack('<3h', part, *lists[part]) for part in range(len(parts))), struct.pack('<%dh' % len(indexes), *indexes),
                b''.join(struct.pack('<3h', *c) for c in corners), b'', b'', b'']
    static, offsets = bytearray(), []
    for section in sections:
        static += bytes(-len(static) % 4)
        offsets.append(len(static))
        static += section
    box = struct.pack('<6f', *([v - size * 0.75 for v in place] + [v + size * 0.75 for v in place]))
    a = string('rhitest') + struct.pack('<II', frames, len(sequences))
    for number, (name, events) in enumerate(sequences):
        a += struct.pack('<3ff', 0, 0, 0, 50.0) + string(name) + struct.pack('<I', len(events))
        for ms, kind, what in events:
            a += struct.pack('<fi', ms, -1) + string(kind) + string(what)
        a += struct.pack('<II', number * 4, 4)
    a += struct.pack('<I', len(parts))
    for name, picture, _, _ in parts:
        a += string(name) + bytes((0, holes, 0, 0, 0, 0)) + struct.pack('<I', 2)
        a += string(picture) + string('') + bytes((1, 0, 1, 1)) + const(b'\0') + const(unit) + b'\x01'
        a += string('') + string('') + bytes(4) + const(b'\0') + const(unit) + b'\x01'
        a += const(struct.pack('<3f', 1, 1, 1)) + const(struct.pack('<3f', shine[0], 0, 0))
        a += b''.join(const(struct.pack('<f', v)) for v in (shine[1], shine[2], 0, opacity))
    a += bytes(2) + box
    a += struct.pack('<II', 0x05DC159C, len(bolts))
    for name, bolt in bolts:
        matrix = [1.0 if i % 5 == 0 else 0.0 for i in range(16)]
        matrix[12:15] = bolt
        a += string(name) + string('') + b'\x01\x01' + bytes(5) + struct.pack('<6f', *(tuple(bolt) * 2)) + bytes(4)
        if name == 'QUAKE_ORIGIN':
            a += b'\0' + struct.pack('<I', frames)
            for frame in range(frames):
                walks = sequences[frame // 4][0].startswith(goes)
                a += struct.pack('<16f', *(matrix[:13] + [bolt[1] - (frame % 4) * 5.0 * walks] + matrix[14:])) + bytes(4)
            continue
        # (a heel is up half of the way)
        if name.startswith('SBOLT_HEEL'):
            a += b'\0' + struct.pack('<I', frames)
            for frame in range(frames):
                up = 12.0 * (sequences[frame // 4][0].startswith(goes) and frame % 4 < 2)
                a += struct.pack('<16f', *(matrix[:14] + [bolt[2] + up] + matrix[15:])) + bytes(4)
            continue
        a += const(struct.pack('<16f', *matrix) + bytes(4))
    a += struct.pack('<IIII', 0x05DC159D, 0, 0x05DC159E, len(parts))
    for name, _, _, _ in parts:
        a += string(name) + string('') + b'\x01\x01' + bytes(5) + bytes(24) + bytes(4) + const(unit) + bytes(2) + box
    a += struct.pack('<i13I', -1, 1, 1, len(parts), 0, 4, 0, len(parts), len(indexes), len(corners), len(points), 0, len(points), offsets[0])
    a += struct.pack('<9I', *offsets[1:]) + bytes(2) + box + struct.pack('<12f', *([1] * 6 + [0] * 3 + [1 / 256] * 3))
    a += b'\x01' + struct.pack('<III', len(points), len(points), frames) + struct.pack('<%dI' % frames, *range(frames))
    a += struct.pack('<III', len(chunk_data), 0, frames) + chunks
    a += struct.pack('<II', len(static), len(chunk_data))
    a += struct.pack('<II', 0x05DC159F, 0)
    head = struct.pack('<6I', 0x198237FE, 24 + len(a), len(chunk_data) + len(static), 0x033FB1A3, 74, 0)
    return head + a + bytes(chunk_data) + bytes(static)


def main():
    # (Heretic II's own layout: base/Htic2-0.pak)
    out = os.path.join(sys.argv[1], 'base' if (len(sys.argv) > 2 and sys.argv[2] in ('h2base', 'h2shot', 'h2rat', 'h2spell', 'h2lead', 'h2scene', 'h2fire', 'h2lit', 'h2out', 'h2rope', 'h2errand', 'h2fog', 'h2holes') + SOF_MODES) else 'baseq2')
    os.makedirs(out, exist_ok=True)
    palette = []
    for i in range(256):
        # a colour cube with a grey ramp: index 255 is the transparent one
        palette += [(i & 7) * 36, ((i >> 3) & 7) * 36, ((i >> 6) & 3) * 85]
    files = {}
    # (the software renderer reads 64 rows of shades and a 256x256 blend
    # table out of it as well as the palette: every row maps a colour to
    # itself)
    files['pics/colormap.pcx'] = pcx(256, 320, bytes(range(256)) * 320, palette)
    chars = bytearray([255] * (128 * 128))
    for c in range(256):
        cx, cy = (c % 16) * 8, (c // 16) * 8
        if c == 32:
            continue
        for y in range(1, 7):
            for x in range(1, 7):
                chars[(cy + y) * 128 + cx + x] = 0x3f if (x + y + c) & 1 else (c % 200) + 16
    files['pics/conchars.pcx'] = pcx(128, 128, bytes(chars), palette)
    files['textures/rhitest/wall.wal'] = wal('rhitest/wall', 64, lambda x, y: 0x12 if ((x ^ y) & 16) else 0x2d + (x >> 3 & 3))
    files['textures/rhitest/door.wal'] = wal('rhitest/door', 64, lambda x, y: 0xc7)
    files['maps/box.bsp'] = box_map(sys.argv[2] if len(sys.argv) > 2 else '')
    # (a second level, the same room: a unit has more than one)
    files['maps/box2.bsp'] = files['maps/box.bsp']
    # what the room's entities and the view weapon are drawn from
    skin = pcx(32, 32, bytes((0x1c if (x // 8 + y // 8) & 1 else 0xe0) for y in range(32) for x in range(32)), palette)
    for model in ('objects/barrels', 'objects/dmspot', 'weapons/v_blast'):
        files['models/%s/tris.md2' % model] = md2(['models/%s/skin.pcx' % model, 'models/%s/skin.pcx' % model])
        files['models/%s/skin.pcx' % model] = skin
    if sys.argv[2:3] in (['busy'], ['still'], ['busyarrays'], ['stillarrays']):
        files['models/objects/banner/tris.md2'] = md2_ball(['models/objects/barrels/skin.pcx'], 16)
        files['models/weapons/v_blast/tris.md2'] = md2_ball(['models/weapons/v_blast/skin.pcx'], 40, 3.0, (20.0, -7.0, -8.0))
    for index, side in enumerate(('rt', 'bk', 'lf', 'ft', 'up', 'dn')):
        shade = 40 + index * 30
        files['env/rhitest%s.tga' % side] = tga(64, 64, lambda x, y: (shade, (x * 4) & 255, 255 - shade))
        files['env/rhitest%s.pcx' % side] = pcx(256, 256, bytes(((x >> 5) + index * 8 + 8) for y in range(256) for x in range(256)), palette)
    files['sound/world/hum.wav'] = wav(22050, 0.25, 220)
    # what the laser and the teleporter hum with (whole waves: they loop),
    # and the player's cries as the laser burns: at other rates and in 8
    # bits, cut off mid-wave by their end and by the next cry
    files['sound/world/laser.wav'] = wav(11025, 0.5, 110)
    files['sound/world/amb10.wav'] = wav(22050, 0.5, 160, 8)
    for index, name in enumerate(('pain25_1', 'pain25_2', 'pain50_1', 'pain50_2',
                                  'pain75_1', 'pain75_2', 'pain100_1', 'pain100_2')):
        files['sound/player/male/%s.wav' % name] = wav((11025, 22050, 44100)[index % 3], 0.83 + index * 0.01,
                                                      130 + index * 7, 8 if index % 4 == 3 else 16)
    # (the game runs "d1" once it is up: its attract loop. Here the room,
    # or with "console" as the second argument only the console)
    mode = sys.argv[2] if len(sys.argv) > 2 else ''
    played = mode == 'h2scene'
    # (a spell is cast, and saved and loaded with what it called up about)
    cast = mode == 'h2spell'
    burns = mode in ('h2fire', 'h2lit', 'h2out')
    # (the barrel's skin: one half of it is red, and of the other, which is
    # yellow, nothing is to be seen)
    holes = mode == 'h2holes'
    if mode in ('h2shot', 'h2rat', 'h2spell', 'h2lead', 'h2scene', 'h2fire', 'h2lit', 'h2out', 'h2rope', 'h2errand', 'h2fog', 'h2holes'):
        mode = 'h2base'
    # (a "wait" puts the rest of the line off by a frame)
    later = b'w100;w100'
    if mode == 'heavy':
        base = bytearray(wal('rhitest/t000', 128, lambda x, y: 0x12 if ((x ^ y) & 16) else 0x2d + (x >> 3 & 3)))
        for index in range(HEAVY_TEXTURES):
            base[:32] = (b'rhitest/t%03d' % index).ljust(32, b'\0')
            base[100 + index] = index & 0xff
            files['textures/rhitest/t%03d.wal' % index] = bytes(base)
        for index in range(HEAVY_SOUNDS):
            files['sound/world/s%03d.wav' % index] = wav((11025, 22050, 22050)[index % 3], 1.5,
                                                         100 + index, 8 if index % 2 else 16)
    if mode == 'cin':
        files['video/rhitest.cin'] = cin(5)
    elif mode in ('attract', 'linkfilm', 'linkjoin', 'linkidle'):
        files['video/rhitest.cin'] = cin(8)
    elif mode in ('cincut', 'cinheader'):
        files['video/rhitest.cin'] = cin_bad(mode[3:])
    if mode in ('fight', 'beaten', 'flags', 'linkflags', 'linkflagged'):
        files['maps/box2.bsp'] = files['maps/box.bsp']
    start = {'console': b'toggleconsole',
             # (the player does not die of it; tools/rhitest/host_state.c)
             'fight': b'set cheats 1;map box;w10;god;give all;w1000;w100;gamemap box2',
             # (...or does, soon)
             'beaten': b'map box',
             # (...and in Capture the Flag, with its menu gone through)
             'flags': b'set cheats 1;set deathmatch 1;set maxclients 4;map box;w10;inven;w10;invnext;w10;invnext;w100;team red;w100;god;give all;inven;w100;inven;w1000;gamemap box2',
             'linkflags': b'l1;map box;w10;team red;l2;l3',
             'linkflagged': b'set name joinman;menu_joinserver;w10;w10;connect link:0;w10;team blue',
             # (a film, and the room after it)
             'cin': b'map rhitest.cin+box',
             # (a game across the link bus, tools/rhitest/host_link.c: one
             # console hosts a deathmatch and the other opens the menu of
             # games to join, which gets it on the bus and asks who is
             # there, and then joins. The host says something
             # for the joiner to read and asks how long ago each client
             # was heard from, twice: "status")
             'linkhost': b'l1;map box;l2;l3',
             'linkjoin': b'set name joinman;menu_joinserver;w10;w10;connect link:0',
             # (...and leaves it, for its menu or a game of its own: a save
             # state brings it back)
             'linkleaves': b'set name joinman;bind AUX3 disconnect;menu_joinserver;w10;w10;connect link:0',
             'linkaway': b'set name joinman;bind AUX3 own;menu_joinserver;w10;w10;connect link:0',
             # (...with a third console on the bus before the host's, its
             # multiplayer menu up and nothing more)
             'linkjoin1': b'set name joinman;menu_joinserver;w10;w10;connect link:1',
             # (a cooperative game hosted across the link, and taken to
             # the unit's other level with the joiner in it)
             'linkcoop': b'l1c;map box;l2;w10;gamemap box2;l3',
             # (...with a film on the way there)
             'linkfilm': b'l1c;map box;w100;w10;w10;gamemap rhitest.cin+box2',
             # (...and saved and loaded with the joiner in it)
             'linkcoopsave': b'l1c;map box;l2;w10;save coop1;w10;w10;load coop1;l3',
             # (...and one that joins the same game a little after)
             'linkjoin2': b'set name thirdman;menu_joinserver;w10;w10;w10;w10;connect link:0',
             'linkidle': b'set name idleman;menu_multiplayer',
             # (the multiplayer menu over the room, which says what the
             # link bus has, and then the menu of games to join)
             # (a menu with no level behind it and none coming)
             'menustart': b'menu_multiplayer',
             # (a unit of two levels walked back and forth, as a player
             # does through a level's exits: each change saves the level
             # left and brings the autosave slot up to date)
             'hub': b'map box;w100;gamemap box2;w100;gamemap box;w100;gamemap box2',
             'linkmenu': b'map box;w10;menu_multiplayer;w100;menu_joinserver',
             # (a pad button bound to a command there is not: its release,
             # "-rhitest", is unknown, and said to be each time it is run)
             'keyup': b'map box;w10;bind AUX3 +rhitest',
             # (the room with the blaster fired at its wall: the sparks are
             # where the engine's random numbers put them, on any platform)
             'fire': b'map box;+attack',
             'busy': b'map box;+attack',
             'busyarrays': b'map box;+attack',
             # (saved and loaded where a mover is about the player: the
             # position before, the load, the position after, and a step)
             # (the level is left with its cage on the way down and come
             # back to, and the autosave of the way back in is loaded)
             'hubload': b'map box;w100;gamemap box2;w10;gamemap box;w100;load save0',
             'cage': b'map box;w100;viewpos;save mover;w10;load mover;w100;viewpos;+forward;w100;viewpos',
             'crush': b'map box;w100;viewpos;+forward;w100;viewpos;-forward;save mover;w10;load mover;w100;viewpos;+forward;w100;viewpos',
             # (where the player stands a good while in: run.sh walks them
             # a quarter of a second with the stick, at one frame rate and
             # another)
             'walk': b'map box;w1000;w1000;viewpos',
             # (the Options menu up over the room: run.sh turns "always run"
             # on with the pad, and the variable says what it is after)
             'autorun': b'map box;w10;menu_options;w100;w100;cl_run',
             # (the room, for the keyboard and mouse: run.sh types in the
             # console, presses a weapon's number and turns the wheel)
             'keyboard': b'map box',
             # (the room, and then an error nothing can go on after)
             'fatal': b'map box;w10;w10;error rhitest-fatal',
             # (what the game starts with: a film as a demo, behind which
             # any key is the menu. run.sh works the menu from there with
             # the pad, to the autosave a run of 'hub' left in this
             # directory)
             'attract': b'demomap rhitest.cin',
             'cincut': b'map rhitest.cin+box',
             'cinheader': b'map rhitest.cin+box',
             'save': b'map box;' + later + b';save rhitest;' + later + b';load rhitest',
             'load': b'map box;' + later + b';load rhitest'}.get(mode, b'map box')
    # (a scene is saved and loaded in the middle of it)
    if cast:
        start = b'map box;w100;give Meteor swarm;w10;use Meteor swarm;w10;save cast;w10;load cast'
    if burns:
        start = b'map box;w10;w10;save fire;w10;load fire'
    if played or mode == 'sofscene':
        start = b'map box;w100;w100;save scene;w10;load scene'
    if mode == 'sofcarry':
        start = b'set skill 3;map box'
    if mode == 'sofgreet':
        start = b'map irq1a'
    if mode == 'sofalarm':
        start = b'set skill 4;map box;w10;ai_spawnfrequency 10'
    if mode == 'sofsaves':
        # (three to a level, and a fourth that is refused; the first of them
        # has two behind it; and where there is no end to them)
        start = b'set skill 5;set sk_saving 3;map box;w100;quicksave;w10;quicksave;w10;q2'
    files['default.cfg'] = (b'alias l1 "set name hostman;set hostname rhitest;set deathmatch 1;set maxclients 4"\n'
                            + b'alias own "map box"\n'
                            + b'alias w1000 "w100;w100;w100;w100;w100;w100;w100;w100;w100;w100"\n'
                            + b'alias l1c "set name hostman;set hostname rhitest;set deathmatch 0;set coop 1;set maxclients 4"\n'
                            + b'alias l2 "w100;w100;say hello-host;status"\n'
                            + b'alias l3 "w100;w100;w100;say again-host;status"\n'
                            + (b'alias q2 "quicksave;w10;quicksave;w10;sv savesleft;quickload;w10;q3"\n'
                               b'alias q3 "load quick1;w100;sv savesleft;set skill 0;map box;w100;sv savesleft"\n' if mode in SOF_MODES else b'')
                            + b'alias w10 "' + b'wait;' * 9 + b'wait"\n'
                            + b'alias w100 "' + b'w10;' * 9 + b'w10"\n'
                            + b'alias d1 "' + start + (b';w10;w10;w10;w10;menu objectives' if mode == 'sofpage' else b';+lookdown' if mode == 'sofsteps' else b';w10;w10;w10;w10;god;use .44 pistol' if mode == 'sofdown' else b';w10;w10;w10;w10;god' if mode in ('sofkneel', 'sofpasses', 'sofroll', 'sofhand', 'sofleg', 'sofdark', 'sofblind', 'sofdown', 'sofwrithe', 'sofaside', 'sofheels', 'sofface') else b'') + b'"\n'
                            # (the room has nothing behind its water and
                            # sky: without a clear OpenGL keeps there what
                            # the frames before left, and the others black)
                            + b'set gl_clear 1\n')
    if os.environ.get('MAKE_PAK_QUIET'):
        # (what the console says is not over the picture: that the numbers of
        # the status bar are missing is said for each time they are drawn)
        files['default.cfg'] += b'set con_notifytime -1\n'
    if mode in ('still', 'stillarrays'):
        files['default.cfg'] += b'set gl_shadows 1\n'
    if mode in ('busyarrays', 'stillarrays'):
        files['default.cfg'] += b'set gl_gpu 0\n'
    if sys.argv[2:3] == ['h2rope']:
        files['default.cfg'] += b'bind F6 "save rope"\nbind F7 "load rope"\n'
    if mode == 'longline':
        # (a line of 3000 characters, and an alias whose words fill a
        # command line to the last character)
        words = b'alias longalias ' + b'a ' * 503
        # (...and before them a file that does not fit in the command
        # buffer with what is still to run of this one: it is left out,
        # and the rest runs)
        files['big.cfg'] = b'echo yyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyyy\n' * 2350
        files['default.cfg'] = (b'exec big.cfg\n' + b'echo ' + b'x' * 3000 + b'\n' + words[:1023] + b'\n'
                                + files['default.cfg'])
    if mode == 'sof46' or mode in SOF_MODES:
        # (Soldier of Fortune's files for the room's own: the level in its
        # version of the format, every wall an .m32 - the picture is the
        # room's)
        for name in ('maps/box.bsp', 'maps/box2.bsp'):
            # (soflamp: a blue lamp each way of the thing before the player;
            # one of them is the sun, green, which shines on no figure, and
            # one, red, is too far away)
            files[name] = bsp46(files[name], [
                (40.0 + x, 30.0 + y, -40.0 + z, 0.0, 0.0, 1.0, 200.0, 1)
                for x, y, z in ((60.0, 0.0, 0.0), (-60.0, 0.0, 0.0), (0.0, 0.0, 90.0))] + [
                (40.0, 30.0, 0.0, 0.0, 1.0, 0.0, 200.0, 3), (40.0, 30.0, 0.0, 1.0, 0.0, 0.0, 1600.0, 0)
            ] if mode == 'soflamp' else [(120.0, 0.0, 56.0, 0.3, 0.3, 0.3, 400.0, 1)] if mode == 'sofshine' else (),
                # (a fog from 0 on, all there is of it 160 units away)
                struct.pack('<i5f4Bi3f32x', 0, 0.0 if mode == 'sofedge' else 1.0, 0.0, 0.0, 100.0, 0.0, 200, 0, 200, 255, 0, 1.0, 0.0, 0.0)
                if mode in ('soffog', 'sofedge') else None, mode == 'sofedge')
        for name in list(files):
            if name.startswith('textures/') and name.endswith('.wal'):
                wall = files.pop(name)
                files[name[:-4] + '.m32'] = m32(name[9:-4], 64, 64, b''.join(
                    bytes(palette[c * 3:c * 3 + 3]) + b'\xff' for c in wall[100:100 + 64 * 64]))
    if mode in SOF_MODES:
        # (as the game is laid out: its directory and pack, its letters, a
        # sky that is a list, and props - a crate, and a chair of a base
        # and a top. sofbare: the same with none of the models)
        del files['pics/colormap.pcx']
        del files['pics/conchars.pcx']
        files['pics/console/conchars.m32'] = m32('conchars', 128, 128, b''.join(
            bytes(4) if c == 255 else bytes((184, 184, 184, 255)) if n < 128 * 64 else bytes((255, 40, 40, 255))
            for n, c in enumerate(chars)))
        files['pics/sky/rhitest.txt'] = b'textures/sky/side\r\n' * 5 + b'none\r\n'
        files['textures/sky/side.m32'] = m32('sky/side', 256, 256, bytes((60, 90, 150, 255)) * 65536)
        if mode == 'sofscene':
            files['ds/rhitest/scene.os'] = sof_scene()
            files['ds/rhitest/cut.os'] = sof_scene()[:30]
            files['ds/rhitest/there.os'] = script((0, b'there\0\0' + struct.pack('<i', 0)),
                                                  ('push', 1), ('var', 0), (7,), (20,))
            files['strip/box.sp'] = b'VERSION 1\r\nID 200\r\nREFERENCE BOX\r\n' + b''.join(
                b'INDEX %d\r\n{\r\n   REFERENCE L%d\r\n   TEXT_ENGLISH "%s"\r\n}\r\n' % (n, n, text) for n, text in (
                    (1, b'SAM: Say "hello" to him.'), (2, b'JOHN: This is said and no more.'), (3, b'It is over.'),
                    (4, b'50;50;3;1;0.5;255;255;255;console/conchars')))
        if mode == 'sofgone':
            files['ds/rhitest/gone.os'] = sof_gone()
        if mode == 'sofkill':
            files['ds/rhitest/order.os'] = sof_kill()
            files['ds/rhitest/dead.os'] = script(('push', 200 * 256 + 1), (29, b'\0'), (20,))
            files['strip/box.sp'] = (b'VERSION 1\r\nID 200\r\nREFERENCE BOX\r\n'
                                     b'INDEX 1\r\n{\r\n   REFERENCE L1\r\n   TEXT_ENGLISH "The other is dead."\r\n}\r\n')
        if mode == 'soforder':
            files['ds/rhitest/order.os'] = sof_order()
            files['strip/box.sp'] = (b'VERSION 1\r\nID 200\r\nREFERENCE BOX\r\n'
                                     b'INDEX 1\r\n{\r\n   REFERENCE L1\r\n   TEXT_ENGLISH "He is done."\r\n}\r\n')
        if mode in ('sofhostage', 'sofhostages'):
            files['strip/singleplr.sp'] = (b'VERSION 1\r\nID 6\r\nREFERENCE SINGLEPLR\r\n'
                                           b'INDEX 0\r\n{\r\n   REFERENCE HOSTAGE_HIT\r\n   TEXT_ENGLISH "Not her."\r\n}\r\n')
        if mode == 'sofcarry':
            files['strip/items.sp'] = b'VERSION 1\r\nID 3\r\nREFERENCE ITEMS\r\nINDEX 50\r\n{\r\n   TEXT_ENGLISH "That is too much.\\n"\r\n}\r\n'
            for name in ('shotgun', 'assault_rifle', 'machinegun', 'pistol1'):
                files['ghoul/enemy/bolt/w_%s.ghb' % name] = ghb('BOX', 4.0)
            files['ghoul/enemy/bolt/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
        if mode == 'sofalarm':
            # (its places: none, where he is, and one behind him, of which
            # each leads to the other)
            files['maps/box.nvb'] = struct.pack('<2i', 40, 3) + b''.join(
                struct.pack('<2i3fi', 1, n, *at, len(to)) + b''.join(struct.pack('<ifi', t, 640.0, 0) for t in to)
                + bytes(3 * 3) + struct.pack('<if5i', 0, 60.0, 0, 0, 0, 0, 0)
                for n, at, to in ((0, (9999.0, 9999.0, 9999.0), ()), (1, (-64.0, 0.0, -40.0), (2,)), (2, (-600.0, 0.0, -40.0), (1,)))) + bytes(12)
        if mode == 'sofsaves':
            files['strip/singleplr.sp'] = b'VERSION 1\r\nID 6\r\nREFERENCE SINGLEPLR\r\n' + b''.join(
                b'INDEX %d\r\n{\r\n   TEXT_ENGLISH "%s\\n"\r\n}\r\n' % (n, text) for n, text in (
                    (2, b'$P_REDNone at all'), (3, b'$P_CYANOne to go'), (4, b'$P_CYANAnother %d of them'), (5, b'$P_CYANThat was it'), (13, b'No end')))
        if mode == 'sofuse':
            files['strip/box.sp'] = (b'VERSION 1\r\nID 200\r\nREFERENCE BOX\r\n'
                                     b'INDEX 1\r\n{\r\n   REFERENCE L1\r\n   TEXT_ENGLISH "It is unlocked."\r\n}\r\n')
        if mode == 'sofglass':
            files['ds/rhitest/look.os'] = script(
                (2, b'heli\0' + bytes([3]) + struct.pack('<i', 0)), ('push', 'heli'), (17, b'\x07\x00'), ('var', 0), (7,),
                ('var', 0), ('push', 30), ('push', (-500.0, 0.0, 500.0)), ('push', 1000.0), (0x28, b'\x06'), (20,))
        if mode in ('sofaim', 'sofaims'):
            files['ds/rhitest/aim.os'] = sof_aim(mode == 'sofaim')
        if mode == 'sofmission':
            files['ds/rhitest/ride.os'] = sof_ride()
            files['strip/menu_box.sp'] = b'VERSION 1\r\nID 201\r\n' + b''.join(
                b'INDEX %d\r\n{\r\n   REFERENCE %s\r\n   TEXT_ENGLISH "%s"\r\n}\r\n' % (n, what, text)
                for n, (what, text) in enumerate(((b'MISTITLE', b'MISSION: A BOX'), (b'INFO1', b'word ' * 60),
                                                  (b'OBJHEADER', b'OBJECTIVES:'), (b'OBJ1', b'- Leave'), (b'OBJ10', b'none'))))
            files['strip/box.sp'] = (b'VERSION 1\r\nID 200\r\nREFERENCE BOX\r\n'
                                     b'INDEX 1\r\n{\r\n   REFERENCE L1\r\n   TEXT_ENGLISH "It is up there."\r\n}\r\n')
        if mode in ('sofmenu', 'sofpage', 'sofman', 'softurned', 'sofneck', 'sofgroin'):
            files.update(sof_menus())
        if mode == 'sofsound':
            files['sound/sound.ams'] = sound_sets([
                [('Empty', None, [], 0.0), ('Room', 'amb/room.wav', ['amb/drip.wav'], 0.0), ('Yard', 'amb/yard.wav', [], 0.0)],
                [('Engine', 'amb/engine.wav', [], 300.0), ('Clock', 'amb/clock.wav', [], 60.0), ('Alarm', 'amb/alarm.wav', [], 300.0)],
                []])
            for name, hertz in (('room', 60), ('drip', 80), ('yard', 100), ('engine', 140), ('clock', 160), ('alarm', 180)):
                files['sound/amb/%s.wav' % name] = wav(22050, 0.5, hertz)
            pieces = [('Tension', 1), ('Action', 3)]
            files['sound/music/BOX.dms'] = struct.pack('<2BH5B', 11, len(pieces), 0, 120, 50, 200, 160, 255) + b''.join(
                b''.join(b'sound/music/BOX/%s%s.adp\0' % (ear, name.encode()) for ear in (b'l', b'r'))
                + struct.pack('<4B8x', kind, 0, 0, 200) for name, kind in pieces)
            for name, hertz in (('lTension', 40), ('rTension', 50), ('lAction', 120), ('rAction', 120)):
                files['sound/music/BOX/%s.adp' % name] = adp(22050, 2.0, hertz)
        if mode == 'sofeffect':
            files['textures/sprites/white.m32'] = m32('sprites/white', 32, 32, b'\xff' * 4096)
            white = 'textures/sprites/white'
            files['effects/rhitest/glow.eft'] = eft(('emit', white, dict(color=(0, 255, 255))), ('sound', 'world/hum.wav'))
            files['effects/rhitest/drop.eft'] = eft(('emit', white + '.m32', dict(
                color=(255, 0, 0), size=2, fall=-300, how=0x8031, hit='rhitest/land', trail='rhitest/trail')))
            files['effects/rhitest/land.eft'] = eft(('emit', white, dict(color=(128, 0, 255), look=2)), ('mark', white, 14))
            # (what a shot is seen as: a flash at the weapon, and a hole)
            files['effects/rhitest/flash.eft'] = eft(('emit', white, dict(color=(255, 0, 128), size=1)))
            files['textures/sprites/bhole2.m32'] = files['textures/sprites/white.m32']
            files['effects/rhitest/trail.eft'] = eft(('emit', white, dict(color=(0, 0, 255), size=1)))
        if mode != 'sofbare':
            crate = 'ghoul/objects/iraq/pottery/pottery'
            files[crate + '.ghb'] = ghb('POTTERY', 24.0)
            files['ghoul/objects/iraq/pottery/pottery.ifl'] = b'pot.tga\r\n'
            files['ghoul/objects/iraq/pottery/pot.tga'] = tga(32, 32, lambda x, y: (230, 40, 200))
            files['ghoul/objects/generic/chair_office/base.ghb'] = ghb('OFFICE', 10.0, [('DUMMY02', (0.0, 0.0, 20.0))])
            files['ghoul/objects/generic/chair_office/top.ghb'] = ghb('OFFICE', 14.0, [('DUMMY01', (0.0, 0.0, 0.0))])
            # (the pistol: its shot comes a frame into its sequence)
            gun = 'ghoul/weapon/inview/pistol1/pistol1'
            files[gun + '.ghb'] = ghb('PISTOL1', 2.0, [('FLASH', (6.0, -24.0, 0.0))], place=(-4.0, -12.0, -5.0), sequences=(
                ('READY_A', ()), ('IDLE_A', ()), ('FIRE1_A', ((50.0, 'fire', ''),) + (
                    ((50.0, 'effect', 'rhitest/flash flash'),) if mode == 'sofeffect' else ())),
                ('RELOAD_A', ((0.0, 'sound', '/weapons/gpistol/reloadout'),)), ('DONE_A', ()), ('DRYFIRE_1HAND', ())))
            if mode in ('sofblown', 'sofgren'):
                files['sound/weapons/gren/throw.wav'] = wav(22050, 0.4, 230)
                files['ghoul/items/projectiles/grenade.ghb'] = ghb('BOX', 4.0)
                files['ghoul/items/projectiles/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
            if mode == 'sofdark':
                files['ghoul/items/projectiles/flashpak.ghb'] = ghb('BOX', 4.0)
                files['ghoul/items/projectiles/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
            if mode in ('sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofneck', 'sofgroin', 'sofdown'):
                files['ghoul/weapon/inview/pistol2/pistol2.ghb'] = files[gun + '.ghb']
                files['ghoul/weapon/inview/pistol2/pistol1.tga'] = tga(32, 32, lambda x, y: (200, 200, 60))
                files['ghoul/enemy/bolt/w_pistol2.ghb'] = ghb('B', 4.0)
            if mode == 'sofbreak':
                # (what the panel comes apart into)
                for size in ('sm', 'med', 'lrg'):
                    files['ghoul/objects/generic/chunks_glass/glass_%s.ghb' % size] = ghb('GLASS', 12.0, parts=[
                        ('GLASS0%d' % n, 'GLASS', (0, 0, 0), (1, 1, 1)) for n in (1, 2, 3)])
                files['ghoul/objects/generic/chunks_glass/glass.tga'] = tga(32, 32, lambda x, y: (0, 255, 255))
            if mode in ('sofequip', 'sofscope', 'sofhush'):
                # (through its scope: black but in the middle, and its rounds)
                files['pics/scope/vinette.m32'] = m32('vinette', 128, 128, b''.join(
                    bytes((0, 0, 0, 255 if (127 - x) ** 2 + (127 - y) ** 2 > 100 ** 2 else 0)) for y in range(128) for x in range(128)))
                # (the first of its marks: that of 60 degrees, and not of 6)
                files['pics/scope/arrows128_1.m32'] = m32('marks', 128, 128, b''.join(
                    bytes((0, 128, 0, 255 if 48 <= x < 80 and 48 <= y < 80 else 0)) for y in range(128) for x in range(128)))
                files['pics/scope/bullet.m32'] = m32('bullet', 64, 16, b'\xff' * 4096)
            if mode in ('sofequip', 'sofhush'):
                rifle = 'ghoul/weapon/inview/sniperrifle/'
                files[rifle + 'sniperrifle.ghb'] = ghb('PISTOL1', 2.0, place=(-4.0, -12.0, -5.0), sequences=[
                    (name, ((50.0, 'fire', ''), (150.0, 'sound', '/weapons/after')) if name == 'FIRE1' else ())
                    for name in ('READY', 'IDLE_A', 'FIRE1', 'RELOAD', 'DONE_A', 'DRYFIRE', 'SCOPEIN', 'SCOPEOUT')])
                files['sound/weapons/after.wav'] = wav(22050, 0.4, 230)
                files[rifle + 'pistol1.tga'] = tga(32, 32, lambda x, y: (200, 200, 60))
                files['ghoul/enemy/bolt/w_sniperrifle.ghb'] = files['ghoul/items/projectiles/grenade.ghb'] = ghb('BOX', 4.0)
                files['ghoul/enemy/bolt/box.tga'] = files['ghoul/items/projectiles/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
            if mode == 'sofdog':
                files['ghoul/enemy/rottweiler/rottweiler.ghb'] = ghb('ROTTWEILER', 24.0, [('QUAKE_ORIGIN', (0.0, 0.0, 0.0))], sequences=(
                    ('STD_IPANT_N', ()), ('STD_W_N', ()), ('STD_R_N', ()), ('STD_JATTACK_N', ((50.0, 'fire', ''),)), ('STD_STOSIDE_RT', ())))
                files['ghoul/enemy/rottweiler/rottweiler.tga'] = tga(32, 32, lambda x, y: (60, 40, 20))
                files['sound/enemy/dog/bite1.wav'] = files['sound/enemy/dog/bite2.wav'] = wav(22050, 0.4, 230)
            if mode == 'sofgun':
                auto = 'ghoul/objects/generic/gun_auto/'
                files[auto + 'base.ghb'], files[auto + 'gun.ghb'] = ghb('GUN', 12.0), ghb('GUN', 20.0)
                files[auto + 'gun.ifl'] = b'gun.tga gun2.tga\r\n'
                files[auto + 'gun.tga'] = tga(32, 32, lambda x, y: (255, 0, 0))
                files[auto + 'gun2.tga'] = tga(32, 32, lambda x, y: (40, 230, 230))
                files['sound/weapons/autoshot/fire.wav'] = wav(22050, 0.4, 230)
            if mode == 'sofdekker':
                for name in ('base', 'shield', 'gunright', 'gunleft'):
                    files['ghoul/objects/generic/gun_big/%s.ghb' % name] = ghb('GUN', 20.0)
                files['ghoul/objects/generic/gun_big/gun.tga'] = tga(32, 32, lambda x, y: (40, 230, 230))
                files['sound/enemy/mgun/wake2.wav'] = wav(22050, 0.4, 230)
            if mode == 'sofglass':
                box = 'ghoul/enemy/chopper/'
                files[box + 'cobrass.ghb'] = ghb('BOX', 30.0, [('ROTOR_MAIN', (0.0, 0.0, 0.0))])
                files[box + 'box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
                files[box + 'rotor_anim.ghb'] = ghb('BLADES', 36.0, [('TO_ROTOR', (0.0, 0.0, 0.0))], holes=True)
                files[box + 'blades.tga'] = tga(32, 32, lambda x, y: (230, 40, 40, 255 if y < 16 else 0))
                files[box + 'barrel.ghb'] = ghb('BARREL', 10.0, place=(0.0, 158.0, 27.0))
                files[box + 'head.ghb'] = ghb('BARREL', 4.0)
                files[box + 'barrel.tga'] = tga(32, 32, lambda x, y: (40, 230, 230))
                files['ghoul/objects/iraq/pottery/pottery.ghb'] = ghb('POTTERY', 12.0, place=(0.0, 0.0, 18.0))
            if mode in ('sofmission', 'sofaim', 'sofaims'):
                for name in ('chopper/cobrass', 'tank/tank', 'tank/turret'):
                    files['ghoul/enemy/%s.ghb' % name] = ghb('BOX', 30.0, [('BOLT_CANON', (20.0, 0.0, 0.0)), ('ROTOR_MAIN', (0.0, 0.0, 20.0))])
                files['ghoul/enemy/tank/canon.ghb'] = ghb('CANON', 12.0)
                files['ghoul/enemy/tank/machine_gun.ghb'] = ghb('GUN', 12.0)
                files['ghoul/enemy/tank/canon.tga'] = tga(32, 32, lambda x, y: (40, 230, 230))
                files['ghoul/enemy/tank/gun.tga'] = tga(32, 32, lambda x, y: (230, 40, 40))
                files['ghoul/enemy/chopper/rotor_anim.ghb'] = ghb('BOX', 6.0, [('TO_ROTOR', (0.0, 0.0, 0.0))])
                for name in ('chopper', 'tank'):
                    files['ghoul/enemy/%s/box.tga' % name] = tga(32, 32, lambda x, y: (90, 90, 90))
            files[gun + '.tga'] = tga(32, 32, lambda x, y: (200, 200, 60))
            files['sound/weapons/gpistol/fire.wav'] = wav(22050, 0.2, 90)
            files['ghoul/items/pick-ups/ammo/box.ghb'] = ghb('BOX', 6.0)
            files['ghoul/items/pick-ups/ammo/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
            # (a man: a box that stands on the ground, with a gun. sofpast:
            # that box is not one of his parts)
            man = 'ghoul/enemy/meso/'
            bolts = [('QUAKE_GROUND', (0.0, 0.0, -24.0)), ('QUAKE_ORIGIN', (0.0, 0.0, 0.0)), ('WBOLT_HAND_R', (0.0, -28.0, 0.0))]
            parts = None
            if mode in ('sofhead', 'sofarm', 'sofsleeve', 'sofmask', 'sofblown'):
                # (what is shot at is a head, or an arm where one would be:
                # its stump is red, the arm's own end blue. sofsleeve: a
                # jacket, with stumps for two kinds of sleeve; the other's is
                # cyan. sofmask: a chest that keeps the head)
                limb, cut = ('LBICEP', {'sofarm': '_T', 'sofsleeve': '_BULKY'}[mode]) if mode in ('sofarm', 'sofsleeve') else ('HEAD', '')
                parts = [({'sofsleeve': '_CHEST_B_T', 'sofmask': '_MASKCHEST'}.get(mode, '_CHEST'), 'B', (0, 0, 0), (1, 1, 0.7)), ('_LBICEP_B_T' if mode == 'sofsleeve' else '_' + limb + cut, 'LIMB', (0.2, 0.2, 0.75), (0.8, 0.8, 1)),
                         ('_CAP_CHEST_' + limb + cut, 'STUMP', (0.3, 0.3, 0.7), (0.7, 0.7, 0.74)),
                         ('_CAP_%s_CHEST%s' % (limb, cut), 'END', (0.2, 0.2, 0.7), (0.8, 0.8, 0.74))]
                if mode == 'sofsleeve':
                    parts.append(('_CAP_CHEST_LBICEP_TIGHT', 'LIMB2', (0.3, 0.3, 0.7), (0.7, 0.7, 0.74)))
                bolts += [('GBOLT_CAP_CHEST_' + limb, (0.0, 0.0, 10.0)), ('GBOLT_CAP_%s_CHEST' % limb, (0.0, 0.0, 10.0))]
                for name, colour in (('limb', (230, 200, 40)), ('limb2', (0, 255, 255)), ('stump', (255, 0, 0)), ('end', (0, 0, 255))):
                    files[man + name + '.tga'] = tga(32, 32, lambda x, y: colour)
            if mode in ('sofhand', 'sofleg', 'sofwrithe'):
                # (all there is of him is one limb)
                parts = [('_RFOREARM_T_T' if mode == 'sofhand' else '_LCALF_T_B', 'B', (0, 0, 0), (1, 1, 1))]
            if mode == 'sofarmor':
                parts = [('_HEADCREW', 'B', (0, 0, 0), (1, 1, 1))]
                files[man + 'irqbguard_poff.gsq'] = b'#everyone_poff\r\n'
                files['ghoul/items/pick-ups/armor/armor.ghb'] = ghb('BOX', 8.0)
                files['ghoul/items/pick-ups/armor/box.tga'] = tga(32, 32, lambda x, y: (90, 90, 90))
                files['pics/interface2/armor.m32'] = m32('armor', 256, 32, bytes((0, 250, 120, 255)) * 8192)
            if mode in ('sofgreet', 'sofface'):
                # (his face is green, red when he is angry, and blue when his
                # mouth is open; over it is what is seen when he is wounded)
                parts = [('F', 'F', (0, 0, 0), (1, 1, 0.8)), ('_BALDHEAD', 'B', (0.4, 0.4, 0.4), (0.5, 0.5, 0.5)),
                         ('GZ_BALDHEAD_F', 'WOUND', (0, 0, 0.85), (1, 1, 1))]
                files[man + 'wound.tga'] = tga(32, 32, lambda x, y: (200, 0, 200))
                for face in ('f_m_1_', 'f_m_2_', 'f_m_3_', 'f_m_4_'):
                    for kind, colour in (('n', (0, 200, 0)), ('m', (200, 0, 0)), ('nt1', (0, 0, 200)), ('nt2', (0, 0, 200)), ('nt3', (0, 0, 200))):
                        files['ghoul/comskin/' + face + kind + '.tga'] = tga(32, 32, lambda x, y: colour)
            if mode == 'sofgreet':
                # (it is a level of the game's that has greetings)
                files[man + 'irqworker_poff.gsq'] = b'#everyone_poff\r\n'
                files['maps/irq1a.bsp'] = files['maps/box.bsp']
                files['sound/enemy/npc1/irq1a/greet1.adp'] = adp(22050, 0.8, 230)
            if mode in ('sofneck', 'sofgroin'):
                # (all there is of him is what is counted by itself)
                parts = [('_NECK' if mode == 'sofneck' else '_TIGHTHIPS', 'B', (0, 0, 0), (1, 1, 1))]
                bolts += [('GBOLT_GROIN', (0.0, 0.0, 24.0))]
            if mode == 'sofhalf':
                # (his legs are yellow and red where he was cut, the rest of
                # him green and blue there)
                parts = [('_TIGHTCHEST', 'B', (0, 0, 0.5), (1, 1, 1)), ('_TIGHTHIPS', 'LIMB', (0, 0, 0), (1, 1, 0.5)),
                         ('_CAP_HIPS_CHEST_TIGHT', 'STUMP', (0.1, 0.1, 0.45), (0.9, 0.9, 0.6)),
                         ('_CAP_CHEST_HIPS_TIGHT', 'END', (0.1, 0.1, 0.4), (0.9, 0.9, 0.55))]
                bolts += [('GBOLT_CAP_CHEST_HIPS_TIGHT', (0.0, 0.0, 0.0)), ('GBOLT_CAP_HIPS_CHEST_TIGHT', (0.0, 0.0, 0.0))]
                for name, colour in (('limb', (230, 200, 40)), ('stump', (255, 0, 0)), ('end', (0, 0, 255))):
                    files[man + name + '.tga'] = tga(32, 32, lambda x, y: colour)
                files['sound/impact/gore/limbfall.wav'] = wav(22050, 0.3, 230)
            if mode in ('soflean', 'soffirm', 'sofblind'):
                # (he runs, and the level has places that lead around the panel)
                bolts = [b for b in bolts if b[0] != 'QUAKE_ORIGIN'] + [('QUAKE_ORIGIN', (0.0, 0.0, 0.0))]
                spots = [(9999, 9999, 9999), (40, 0, -64), (0, 60, -64), (-60, 60, -64), (-64, 0, -64)]
                links = [(), (2,), (1, 3), (2, 4), (3,)]
                files['maps/box.nvb'] = struct.pack('<ii', 40, len(spots)) + b''.join(
                    struct.pack('<ii3fi', n, 0, *spot, len(links[n])) + b''.join(struct.pack('<ifi', to, 60, 0) for to in links[n])
                    + bytes(3 * len(spots) + 28) for n, spot in enumerate(spots))
            if mode == 'sofheels':
                bolts += [('SBOLT_HEEL_R', (0.0, 0.0, -24.0))]
            files[man + 'meso.ghb'] = ghb('B', 48.0, bolts, goes=('STD_W', 'STD_RBACK', 'STD_RAIMSTRAF') if mode in ('sofaside', 'sofheels') else ('STD_W', 'STD_R_') if mode in ('soflean', 'soffirm', 'sofblind') else ('STD_W',), parts=parts, shine=(1, 0.1, 1) if mode == 'sofshine' else (0, 0, 0), sequences=(
                ('STD_ISTAND_N_MRS_2', ()), ('STD_R_N_MRS_2', ()), ('STD_A_FWD_MS_2', ()),
                ('STD_F_FWD_M_2', ((0.0, 'fire', ''),) + (((50.0, 'sound', '/weapons/after'),) if mode == 'sofblind' else ())),
                ('STD_L_N_MS_2', ()), ('STD_SUNHURT_BK_MRS_2', ()), ('STD_STOKNEES_2BK_N_N', ()), ('STD_WNORMAL_N_PK_A', ()), ('STD_WFAST_N_A_N', ()), ('STD_IWAVE_N_A_A', ()))
                + ((('STD_TGRENADE_N_A_N', ((50.0, 'throw', ''),)),) if mode == 'sofgren' else ())
                # (as is that he lets go of his weapon, hops about, sees nothing)
                + ({'sofhand': (('STD_SGUNFROMHAND_N_N_N', ((50.0, 'sound', '/weapons/after'),)),),
                    'sofleg': (('STD_PHOP_RT_N_N', ((50.0, 'sound', '/weapons/after'),)),),
                    'sofdown': (('STD_SBLOWN_2BK_N_N', ()), ('LB_XGETUP_N_A_N', ((50.0, 'sound', '/weapons/after'),))),
                    'sofwrithe': (('STD_SLEGLT_2BK_N_N', ()), ('LB_PHOLDLEGTO_LT_N_N', ()), ('LB_PHOLDLEG_LT_N_N', ((50.0, 'sound', '/weapons/after'),)),
                                  ('LB_PHOLDLEGDIE_LT_N_N', ())),
                    'sofaside': (('STD_RBACKAIM_N_MRS_2', ()),) + tuple(('STD_RAIMSTRAF_%s_MRS_2' % side, ((50.0, 'sound', '/weapons/after'),)) for side in ('LT', 'RT')),
                    'sofdark': (('STD_PBLINDED_TO_A_N', ()), ('STD_PBLINDED_LOOP_A_N', ((50.0, 'sound', '/weapons/after'),)), ('STD_PBLINDED_FRM_A_N', ()))}.get('sofaside' if mode == 'sofheels' else mode, ()))
                # (what he does on his knee is heard; and that he rolls)
                + ((('CCH_A_FWD_MS_2', ()), ('STD_XCROUCH_DWN_MRS_2', ()), ('CCH_F_FWD_M_2', ((0.0, 'fire', ''), (50.0, 'sound', '/weapons/after')))) if mode == 'sofkneel' else ())
                + (tuple((name, ((50.0, 'sound', '/weapons/after'),)) for name in ('STD_XROLL_LT_A_A', 'STD_XROLL_RT_A_A')) if mode == 'sofroll' else ()))
            if mode == 'sofgreet':
                files[man + 'meso_irq1a.ghb'] = files[man + 'meso.ghb']
            if mode in ('sofkneel', 'sofroll', 'sofhand', 'sofleg', 'sofdark', 'sofblind', 'sofdown', 'sofwrithe', 'sofaside'):
                files['sound/weapons/after.wav'] = wav(22050, 0.4, 230)
            files[man + 'b.tga'] = tga(32, 32, lambda x, y: (120, 160, 90))
            if mode in SOF_THINGS:
                _, model, heard = SOF_THINGS[mode]
                files['ghoul/objects/%s.ghb' % model] = ghb('BOX', 12.0 if mode == 'sofshove' else 24.0)
                files['ghoul/objects/%s/box.tga' % model.rsplit('/', 1)[0]] = tga(32, 32, lambda x, y: (200, 0, 220))
                if mode == 'sofchair':
                    # (the seat is the room's yellow, and its legs are not)
                    files['ghoul/objects/generic/chair_legs/legs.ghb'] = ghb('BOX', 6.0, [('DUMMY01', (8.0, -7.0, 4.0))], place=(8.0, -7.0, -4.0))
                    files['ghoul/objects/generic/chair_legs/chair.ghb'] = ghb('SEAT', 8.0, [
                        ('DUMMY01', (8.0, -7.0, 4.0)), ('DUMMY02', (8.0, 7.0, 4.0)), ('DUMMY03', (-8.0, 7.0, 4.0)), ('DUMMY04', (-8.0, -7.0, 4.0))], place=(0.0, 0.0, 14.0))
                    files['ghoul/objects/generic/chair_legs/seat.tga'] = tga(32, 32, lambda x, y: (220, 200, 0))
                if mode == 'softruck':
                    # (a wheel that is not round where it turns)
                    files['ghoul/objects/iraq/flatbed/off.ghb'] = ghb('BOX', 24.0, [
                        ('DUMMY0%d' % (i + 1), (30.0 if i < 2 else -30.0, 30.0 if i % 2 else -30.0, 0.0)) for i in range(4)])
                    files['ghoul/objects/iraq/flatbed/tire.ghb'] = ghb('TIRE', 16.0, [('DUMMY05', (0.0, 0.0, 0.0))], place=(0.0, 0.0, 12.0))
                    files['ghoul/objects/iraq/flatbed/tire.tga'] = tga(32, 32, lambda x, y: (40, 200, 240))
                if mode == 'sofstand':
                    for fruit, size, color in (('melon', 8.0, (40, 200, 240)), ('orange', 4.0, (240, 120, 0))):
                        files['ghoul/objects/iraq/fruit_%s/%s.ghb' % (fruit, fruit)] = ghb('FRUIT', size)
                        files['ghoul/objects/iraq/fruit_%s/fruit.tga' % fruit] = tga(32, 32, lambda x, y, color=color: color)
                if mode == 'sofshelf':
                    # (the case's box is before its shelves, and nothing of it is)
                    files['ghoul/objects/generic/bookcase/case.ghb'] = ghb('BOX', 24.0, [
                        ('DUMMY01', (0.0, 0.0, 36.0)), ('DUMMY02', (0.0, 0.0, 24.0)), ('DUMMY03', (0.0, 0.0, 12.0))], place=(0.0, 0.0, 24.0), parts=(
                        ('BACK', 'BOX', (0, 0.9, 0), (1, 1, 1)), ('SILL', 'BOX', (0, 0, 0), (1, 1, 0.04))))
                    files['ghoul/objects/generic/bookcase/box.tga'] = tga(32, 32, lambda x, y: (40, 120, 40))
                    files['ghoul/objects/generic/bookshelf/shelf.ghb'] = ghb('SHELF', 16.0, [
                        ('DUMMY01', (0.0, 0.0, 0.0)), ('DUMMY04', (0.0, 0.0, 0.0))], parts=(('SHELF', 'SHELF', (0, 0.1, 0.45), (1, 0.9, 0.55)),))
                    files['ghoul/objects/generic/bookshelf/shelf.tga'] = tga(32, 32, lambda x, y: (200, 0, 220))
                if mode == 'soffog':
                    files['ghoul/objects/generic/barrel_chemical/barrel.ghb'] = ghb('BOX', 24.0, opacity=0.5)
                    files['ghoul/objects/generic/barrel_chemical/box.tga'] = tga(32, 32, lambda x, y: (40, 230, 20))
                if mode == 'softv':
                    # (wide by its face, and flat: it is seen to have turned)
                    files['ghoul/objects/generic/tv_ceiling/tv.ghb'] = ghb('BOX', 12.0, [('DUMMY01', (0.0, 0.0, 0.0))], parts=(
                        ('TV', 'BOX', (0.3, 0, 0), (0.7, 1, 1)),))
                    files['ghoul/objects/generic/tv_ceiling/supports.ghb'] = ghb('SUPPORTS', 12.0, [('DUMMY01', (0.0, 0.0, 0.0))], parts=(
                        ('SUPPORT1', 'SUPPORTS', (0.4, 0.45, 0.9), (0.6, 0.55, 1)),))
                    files['ghoul/objects/generic/tv_ceiling/supports.tga'] = tga(32, 32, lambda x, y: (40, 200, 240))
                if mode == 'sofroom':
                    # (its light is as wide as the room, and it is not)
                    files['ghoul/objects/light/emergency/emergency.ghb'] = ghb('BOX', 60.0)
                    files['ghoul/objects/light/emergency/emergency_off.ghb'] = ghb('BOX', 6.0)
                if mode == 'soflit':
                    files['ghoul/objects/light/emergency/emergency_off.ghb'] = ghb('BOX', 24.0)
                if heard:
                    files['sound/%s.wav' % heard] = wav(22050, 0.4, 230)
            # (who walks is heard, and where he was is seen; who is hit is
            # heard, and what only just missed him, and what a round was in)
            for names in {'sofsteps': ('player/foot/snow/snow%d',), 'sofheels': ('player/foot/snow/snow%d',), 'soffoe': ('impact/player/hit%d',),
                          'sofmiss': ('weapons/fx/flyby/flyby%d', 'weapons/fx/crack/crack%d'), 'sofcase': ('weapons/fx/tink/gen%d',)}.get(mode, ()):
                for n in range(1, 5):
                    files['sound/' + names % n + '.wav'] = wav(22050, 0.3, 230)
            if mode == 'sofsteps':
                for name in ('footstep', 'footstp2'):
                    files['textures/sprites/%s.m32' % name] = m32(name, 32, 32, bytes((255, 0, 255, 255)) * 1024)
            if mode == 'sofalarm':
                files['pics/interface2/health.m32'] = m32('health', 128, 16, bytes((250, 0, 0, 255)) * 2048)
            if mode == 'sofself':
                # (the player's own body, where a level has none for him)
                files[man + 'meso_player.ghb'] = ghb('B', 48.0, bolts, sequences=(('STD_ISTAND_N_A_N', ()), ('CCH_A_FWD_P_2', ())))
                files[man + 'john_poff.gsq'] = b'#everyone_poff\r\n'
                # (how he is: the health's picture, and the armor's)
                files['pics/interface2/health.m32'] = m32('health', 128, 16, bytes((250, 0, 120, 255)) * 2048)
                # (a tray's lid when it is up, and when it is shut)
                files['pics/interface2/frame_top.m32'] = m32('frame_top', 128, 64, bytes((250, 120, 0, 255)) * 8192)
                files['pics/interface2/frame_top2.m32'] = m32('frame_top2', 128, 32, bytes((0, 120, 250, 255)) * 4096)
                files['pics/interface2/armor.m32'] = m32('armor', 256, 32, bytes((0, 250, 120, 255)) * 8192)
                # (...and something so thin that it is hardly there)
                files['ghoul/objects/generic/chair_office/base.ghb'] = ghb('OFFICE', 30.0, [('DUMMY02', (0.0, 0.0, 20.0))], opacity=0.1)
            files[man + ('irqrepgdb' if mode == 'sofgren' else 'irqsoldier2b') + '_poff.gsq'] = b'#everyone_poff\r\n'
            files[man + 'dekker2_poff.gsq'] = b'#everyone_poff\r\n'
            files[man + 'everyone_poff.gsq'] = b'box\r\n' if mode == 'sofpast' else b'_crewhead\r\n'
            files['ghoul/enemy/bolt/w_machinegun.ghb'] = ghb('B', 8.0, [('TO_WBOLT_HAND_R', (0.0, 0.0, 0.0))])
            files['ghoul/enemy/bolt/b.tga'] = tga(32, 32, lambda x, y: (40, 40, 40))
            files['ghoul/objects/generic/chair_office/office.tga'] = tga(32, 32, lambda x, y: (40, 230, 60))
    if mode in ('h2', 'h2base'):
        # (Heretic II's files for the room's own: every wall an .m8, every
        # model an .fm's chunks with an .m8 for its skin - the picture is
        # the room's)
        for name in list(files):
            if name.startswith('textures/') and name.endswith('.wal'):
                files[name[:-4] + '.m8'] = wal_to_m8(files.pop(name), palette)
            elif name.endswith('/tris.md2'):
                files[name] = md2_to_fm(files[name])
            elif name.startswith('models/') and name.endswith('/skin.pcx'):
                del files[name]
                files[name[:-4] + '.m8'] = m8('skin', 32, 32, [bytes((0x1c if (x // 8 + y // 8) & 1 else 0xe0)
                                                                   for y in range(32) for x in range(32))], palette)
    if mode == 'h2base':
        # (the player's own model and skin, by the names the game asks for
        # them: seen from behind, it is in the picture)
        files['players/male/tris.md2'] = files['models/objects/barrels/tris.md2']
        files['models/objects/barrel/normal/tris.fm'] = files['models/objects/barrels/tris.md2']
        if holes:
            files['models/objects/barrel/normal/tris.fm'] = files['models/objects/barrels/tris.md2'].replace(b'skin.m8\0', b'hole.m32')
            files['models/objects/barrels/hole.m32'] = m32('hole', 32, 32, b''.join(
                bytes((230, 20, 20, 255) if y < 16 else (230, 230, 20, 0)) for y in range(32) for x in range(32)))
        # (the rat's file speaks of a skin larger than its picture, as the
        # game's own do)
        rat_fm = files['models/objects/barrels/tris.md2']
        assert struct.unpack('<2i', rat_fm[40:48]) == (32, 32)
        files['models/monsters/rat/tris.fm'] = rat_fm[:40] + struct.pack('<2i', 36, 33) + rat_fm[48:]
        files['models/monsters/mutantsithra/tris.fm'] = files['models/objects/barrels/tris.md2']
        files['models/spells/meteorbarrier/tris.fm'] = files['models/objects/barrels/tris.md2']
        files['models/objects/levers/lever3/tris.fm'] = files['models/objects/barrels/tris.md2']
        # (a sprite says it is 48 across, and its picture is 32)
        files['sprites/fx/redexpl.sp2'] = b'IDS2' + struct.pack('<ii', 2, 6) + b''.join(
            struct.pack('<4i', 48, 48, 24, 24) + b'sprites/fx/redexpl_0.m8'.ljust(64, b'\0') for _ in range(6))
        files['sprites/fx/redexpl_0.m8'] = files['models/objects/barrels/skin.m8']
        if burns:
            for name in ('fire', 'waterdrop', 'wfall', 'steam', 'portal1', 'haloblue'):
                files['sprites/fx/%s.sp2' % name] = files['sprites/fx/redexpl.sp2']
            files['models/objects/lights/walltorch/tris.fm'] = files['models/objects/barrels/tris.md2']
            for name in ('waterdrop1', 'waterdrop2', 'waterdrop3', 'gull1', 'gull2', 'gull3', 'windeerie', 'smallfire', 'fireplace'):
                files['sound/ambient/%s.wav' % name] = files['sound/world/hum.wav']
        files['levelmsg.txt'] = b'// # signifies a .wav file\r\nThe panel@is broken.#corvus\\locked.wav\r\n'
        files['levelmsg.txt'] += b'It is open.\r\n'
        if played:
            files['models/spells/book/tris.fm'] = files['models/objects/barrels/tris.md2']
            files['ds/rhitest/scene.os'] = scene()
            files['ds/rhitest/endless.os'] = script(('at', 'here'), (16, ('to', 'here')))
            files['levelmsg.txt'] += b'It was run.\r\n'
            files['ds/rhitest/once.os'] = script(('push', 4), (29, b'\x08'), (20,))
            files['ds/rhitest/cut.os'] = scene()[:122]
        files['gamemsg.txt'] = b';\r\n' * 86 + b'You need the key.\r\n'
        files['models/items/puzzles/townkey/tris.fm'] = files['models/objects/barrels/tris.md2']
        files['players/male/Corvus.m8'] = files['models/objects/barrels/skin.m8']
        files['players/male/Corvus_i.m8'] = files['models/objects/barrels/skin.m8']
        # (and as the game itself is laid out: no palette or colour map, the
        # console's letters a 32-bit picture in pics/misc, a skin's
        # directories written with a backslash)
        del files['pics/colormap.pcx']
        del files['pics/conchars.pcx']
        letters = bytearray()
        for y in range(128):
            for x in range(128):
                # (the other half are letters with accents: green, for
                # whoever takes them for bright ones)
                letters += bytes(4) if chars[y * 128 + x] == 255 else bytes((184, 184, 184, 255) if y < 64 else (20, 230, 20, 255))
        files['pics/misc/conchars.m32'] = (struct.pack('<I', 4) + b'conchars'.ljust(128, b'\0') + bytes(384)
                                           + struct.pack('<16I16I16I', *([128] + [0] * 15 + [128] + [0] * 15 + [968] + [0] * 15))
                                           + bytes(968 - 4 - 512 - 192) + bytes(letters))
        for name in list(files):
            if name.endswith('/tris.md2'):
                files[name] = files[name].replace(b'/skin.m8', b'\\skin.m8')
    directory = bytearray()
    data = bytearray()
    for name, content in files.items():
        directory += name.encode().ljust(56, b'\0') + struct.pack('<ii', 12 + len(data), len(content))
        data += content
    with open(os.path.join(out, 'Htic2-0.pak' if mode == 'h2base' else 'pak0.pak'), 'wb') as f:
        f.write(b'PACK' + struct.pack('<ii', 12 + len(data), len(directory)) + data + directory)


if __name__ == '__main__':
    main()
