#!/usr/bin/env python3
"""The images disctest reads: games' directories as a CD has them, in the ways
a CD is kept, and archives of the directory and of the CD.

    make_discs.py <directory>              made-up games, and all of the ways
    make_discs.py <directory> <game dir> <cue|iso|cab|chd|zip|rar|7z>
                                           a game's own directory, one way

<directory>/list.txt says what is to be found in each: the image, a tab, the
directory with the same files, a tab, the pack it is known by ("-": it is to
be refused).
"""
import binascii
import gzip
import hashlib
import io
import lzma
import os
import random
import struct
import sys
import tarfile
import zipfile
import zlib

SECTOR = 2048


def both32(n):
    return struct.pack('<I', n) + struct.pack('>I', n)


def both16(n):
    return struct.pack('<H', n) + struct.pack('>H', n)


def record(name, at, size, directory):
    n = 33 + len(name)
    r = both32(at) + both32(size) + bytes(7) + bytes([2 if directory else 0, 0, 0])
    r = bytes([n + n % 2, 0]) + r + both16(1) + bytes([len(name)]) + name
    return r + bytes(n % 2)


def iso(files):
    """ISO 9660. files: {'DIR/NAME.EXT': bytes}"""
    dirs = {'': []}
    for path in files:
        parts = path.split('/')
        for i in range(1, len(parts)):
            d = '/'.join(parts[:i])
            if d not in dirs:
                dirs[d] = []
                dirs['/'.join(parts[:i - 1])].append((parts[i - 1], d, True))
        dirs['/'.join(parts[:-1])].append((parts[-1], path, False))
    at, where = 20, {}
    for d in dirs:
        where[d] = at
        at += 4
    for path, data in files.items():
        where[path] = at
        at += (len(data) + SECTOR - 1) // SECTOR
    out = bytearray(at * SECTOR)
    for path, data in files.items():
        out[where[path] * SECTOR:where[path] * SECTOR + len(data)] = data
    for d, entries in dirs.items():
        up = where['/'.join(d.split('/')[:-1])]
        b = record(b'\0', where[d], 4 * SECTOR, True) + record(b'\1', up, 4 * SECTOR, True)
        for name, path, is_dir in sorted(entries):
            r = record((name if is_dir else name + ';1').encode(), where[path],
                       4 * SECTOR if is_dir else len(files[path]), is_dir)
            if len(b) // SECTOR != (len(b) + len(r) - 1) // SECTOR:
                b += bytes(SECTOR - len(b) % SECTOR)
            b += r
        assert len(b) <= 4 * SECTOR
        out[where[d] * SECTOR:where[d] * SECTOR + len(b)] = b
    pvd = bytearray(SECTOR)
    pvd[0:7] = b'\1CD001\1'
    pvd[80:88] = both32(at)
    pvd[128:132] = both16(SECTOR)
    pvd[156:190] = record(b'\0', where[''], 4 * SECTOR, True)
    out[16 * SECTOR:17 * SECTOR] = pvd
    out[17 * SECTOR:17 * SECTOR + 7] = b'\xffCD001\1'
    return bytes(out)


def raw(image, mode):
    """All 2352 bytes of each sector (2336: but for its first 16)"""
    out = []
    for i in range(0, len(image), SECTOR):
        if mode != 2336:
            out.append(b'\0' + b'\xff' * 10 + b'\0' + bytes([0, 2, 0, mode]))
        if mode == 1:
            out.append(image[i:i + SECTOR] + bytes(288))
        else:
            out.append(bytes(8) + image[i:i + SECTOR] + bytes(280))
    return b''.join(out)


def deflated(data):
    z = zlib.compressobj(6, zlib.DEFLATED, -15)
    return z.compress(data) + z.flush()


def cabinet(files, block=10240):
    """InstallShield 5's: data1.hdr and data1.cab. files: {'dir/name': bytes};
    each is in blocks that are deflated by themselves."""
    dirs = sorted({os.path.dirname(n) for n in files})
    cab, about = bytearray(512), []
    for name, data in files.items():
        packed = b''
        for i in range(0, len(data), block):
            b = deflated(data[i:i + block])
            packed += struct.pack('<H', len(b)) + b
        about.append((name, len(data), len(packed), len(cab)))
        cab += packed
    count = len(dirs) + len(about)
    table, strings = [0] * count, b''
    base = count * 4
    room = len(about) * 0x3a
    text = base + room
    for i, d in enumerate(dirs):
        table[i] = text + len(strings)
        strings += d.replace('/', '\\').encode() + b'\0'
    entries = b''
    for i, (name, size, stored, at) in enumerate(about):
        table[len(dirs) + i] = base + len(entries)
        e = struct.pack('<IIHII', text + len(strings), dirs.index(os.path.dirname(name)), 4, size, stored)
        e = e.ljust(38, b'\0') + struct.pack('<I', at)
        entries += e.ljust(0x3a, b'\0')
        strings += os.path.basename(name).encode() + b'\0'
    body = struct.pack('<%dI' % count, *table) + entries + strings
    # (as on the disc: how long what is before the list is, without that)
    start = struct.pack('<IIIII', 0x28635349, 0x1005201, 0, 512, 256)
    about_it = bytearray(256)
    struct.pack_into('<I', about_it, 12, 256)
    struct.pack_into('<III', about_it, 20, len(body), len(body), len(dirs))
    struct.pack_into('<I', about_it, 40, len(about))
    hdr = start.ljust(512, b'\0') + bytes(about_it) + body
    cab[0:len(start)] = start
    struct.pack_into('<IIII', cab, 20, 512, 0, 0, len(about) - 1)
    return {'DATA1.HDR': hdr, 'DATA1.CAB': bytes(cab)}


def cabinets(files, version=5, piece=32768, lengths=True, split=0, scramble=False, header=True):
    """The other ways there are: version 6, several cabinets of no more than
    "split" bytes, blocks that end with a mark and have no length, the cipher,
    and data1.cab with the list in it. (unshield reads them.)"""
    dirs = []
    packed = []
    for path, data in files.items():
        d = path.rpartition('\\')[0]
        if d not in dirs:
            dirs.append(d)
        stored, at = b'', 0
        while at < len(data):
            size = piece
            z = zlib.compressobj(9, zlib.DEFLATED, -15)
            part = z.compress(data[at:at + size])
            part += z.flush() if lengths else z.flush(zlib.Z_SYNC_FLUSH)
            stored += (struct.pack('<H', len(part)) if lengths else b'') + part
            at += size
        if scramble:
            out = bytearray(len(stored))
            for i, c in enumerate(stored):
                c = (c + i % 0x47) & 255
                out[i] = ((c << 2 | c >> 6) & 255) ^ 0xd5
            stored = bytes(out)
        packed.append((path, data, stored))
    # which bytes are in which cabinet
    head = 20 + (40 if version == 5 else 64)
    volumes = [[]]
    room = split or 1 << 40
    where = []
    used = head
    for i, (path, data, stored) in enumerate(packed):
        at, first = 0, True
        while at < len(stored):
            if used + 16 >= room:
                volumes.append([])
                used = head
            n = min(len(stored) - at, room - used)
            volumes[-1].append((i, used, stored[at:at + n]))
            if first:
                where.append((len(volumes), used))
                first = False
            used += n
            at += n
    count = len(packed)
    # the list
    table = 4 * (len(dirs) + (count if version == 5 else 0))
    strings, offsets = b'', {}
    records = 0x3a * count if version == 5 else 0x57 * count
    for s in dirs + [p[0].rpartition('\\')[2] for p in packed]:
        if s not in offsets:
            offsets[s] = table + records + len(strings)
            strings += s.encode() + b'\0'
    body = b''.join(struct.pack('<I', offsets[d]) for d in dirs)
    if version == 5:
        body += b''.join(struct.pack('<I', table + 0x3a * i) for i in range(count))
    for i, (path, data, stored) in enumerate(packed):
        d, _, name = path.rpartition('\\')
        pieces = [v for v in range(len(volumes)) if any(p[0] == i for p in volumes[v])]
        flags = 4 | (1 if len(pieces) > 1 and version > 5 else 0) | (2 if scramble else 0)
        if version == 5:
            body += (struct.pack('<IHHHII', offsets[name], dirs.index(d), 0, flags, len(data), len(stored))
                     + bytes(20) + struct.pack('<I', where[i][1]) + hashlib.md5(data).digest())
        else:
            body += (struct.pack('<HQQQ', flags, len(data), len(stored), where[i][1])
                     + hashlib.md5(data).digest() + bytes(16)
                     + struct.pack('<IH', offsets[name], dirs.index(d)) + bytes(12)
                     + struct.pack('<IIBH', 0, 0, 0, where[i][0]))
    body += strings
    descriptor = bytearray(0x276)
    struct.pack_into('<I', descriptor, 0x0c, 0x276)
    struct.pack_into('<II', descriptor, 0x14, len(body), len(body))       # (without the group)
    struct.pack_into('<I', descriptor, 0x1c, len(dirs))
    struct.pack_into('<II', descriptor, 0x28, count, table)
    # (a group with all of the files: unshield, which these were held against,
    # goes by those)
    group = 0x276 + len(body)
    struct.pack_into('<I', descriptor, 0x3e, group)
    skip = 0x48 if version == 5 else 0x12
    body += struct.pack('<III', group + 24 + skip, group + 12, 0)
    body += struct.pack('<I', group + 24 + skip) + bytes(skip) + struct.pack('<II', 0, count - 1) + b'All\0'
    descriptor = bytes(descriptor) + body
    number = 0x01005000 if version == 5 else 0x01006000
    hdr = struct.pack('<IIIII', 0x28635349, number, 0, 512, len(descriptor)) + bytes(492) + descriptor
    out = {}
    if header:
        out['data1.hdr'] = hdr
    for v, parts in enumerate(volumes):
        def of(k):
            i, at, data = parts[k]
            whole = packed[i]
            return at, len(whole[1]) if len(data) == len(whole[2]) else 0, len(data)
        first, last = of(0), of(-1)
        if version == 5:
            vol = struct.pack('<10I', head, 0, parts[0][0], parts[-1][0], *first, *last)
        else:
            vol = struct.pack('<IIII6Q', head, 0, parts[0][0], parts[-1][0], *first, *last)
        cab = struct.pack('<IIIII', 0x28635349, number, 0, 0, 0) + vol
        cab += b''.join(p[2] for p in parts)
        if not header:          # (its list is in it, behind the files here)
            assert len(volumes) == 1
            cab = struct.pack('<IIIII', 0x28635349, number, 0, len(cab), len(descriptor)) + cab[20:] + descriptor
        out['data%d.cab' % (v + 1)] = cab
    return out


def rar(files, parts=None):
    """RAR 5, its files stored; or its volumes, of so many bytes of data each"""
    def vint(n):
        out = b''
        while n > 127:
            out += bytes([n & 127 | 128])
            n >>= 7
        return out + bytes([n])

    def block(body):
        body = vint(len(body)) + body
        return struct.pack('<I', zlib.crc32(body)) + body

    def start(n):
        way = 0 if parts is None else 3 if n else 1
        return b'Rar!\x1a\7\1\0' + block(vint(1) + vint(0) + vint(way) + (vint(n) if n else b''))

    out, now, room = [], start(0), parts
    for name, data in files.items():
        name, at, first = name.encode(), 0, True
        while first or at < len(data):
            if parts is not None and not room:
                out.append(now + block(vint(5) + vint(0) + vint(1)))
                now, room = start(len(out)), parts
            piece = data[at:] if parts is None else data[at:at + room]
            at += len(piece)
            if parts is not None:
                room -= len(piece)
            flags = 2 | (0 if first else 8) | (16 if at < len(data) else 0)
            now += block(vint(2) + vint(flags) + vint(len(piece)) + vint(4) + vint(len(data)) + vint(0)
                         + struct.pack('<I', zlib.crc32(data if at == len(data) else piece))
                         + vint(0) + vint(0) + vint(len(name)) + name) + piece
            first = False
    out.append(now + block(vint(5) + vint(0) + vint(0)))
    return out[0] if parts is None else out


def rar4(files, parts=None, ends=True):
    """The same of RAR 4. ends: False: it says nothing at the end of a volume,
    as those before RAR 3 do not"""
    def block(kind, flags, rest, data=b''):
        body = struct.pack('<BHH', kind, flags, 7 + len(rest)) + rest
        return struct.pack('<H', zlib.crc32(body) & 0xffff) + body + data

    def start(n):
        way = 0 if parts is None else 0x11 if n else 0x111
        return b'Rar!\x1a\7\0' + block(0x73, way, bytes(6))

    out, now, room = [], start(0), parts
    for name, data in files.items():
        name, at, first = name.replace('/', '\\').encode(), 0, True
        while first or at < len(data):
            if parts is not None and not room:
                out.append(now + (block(0x7b, 0x4001, b'') if ends else b''))
                now, room = start(len(out)), parts
            piece = data[at:] if parts is None else data[at:at + room]
            at += len(piece)
            if parts is not None:
                room -= len(piece)
            flags = 0x8000 | (0 if first else 1) | (2 if at < len(data) else 0)
            now += block(0x74, flags, struct.pack('<IIBIIBBHI', len(piece), len(data), 2,
                                                  zlib.crc32(data if at == len(data) else piece), 0, 29,
                                                  0x30, len(name), 0x20) + name, piece)
            first = False
        # (and something that is of no file)
        now += block(0x7a, 0x8000, struct.pack('<I', 5) + b'CMT', b'Rar!x')
    out.append(now + (block(0x7b, 0x4000, b'') if ends else b''))
    return out[0] if parts is None else out


def sevenzip(files):
    """7z, its files one after another in one LZMA stream"""
    def num(n):
        return bytes([n]) if n < 128 else b'\xff' + struct.pack('<Q', n)

    names = b''.join(n.encode('utf-16-le') + b'\0\0' for n in files)
    whole = b''.join(files.values())
    how = {'id': lzma.FILTER_LZMA1, 'preset': 0, 'dict_size': 1 << 20, 'lc': 3, 'lp': 0, 'pb': 2}
    packed = lzma.compress(whole, lzma.FORMAT_RAW, filters=[how])
    header = (b'\1\4' + b'\6\0\1\x09' + num(len(packed)) + b'\0'
              + b'\7\x0b\1\0\1\x23\3\1\1\5\x5d' + struct.pack('<I', 1 << 20)
              + b'\x0c' + num(len(whole)) + b'\0'
              + b'\x08\x0d' + num(len(files)) + b'\x09'
              + b''.join(num(len(d)) for d in list(files.values())[:-1])
              + b'\x0a\1' + b''.join(struct.pack('<I', zlib.crc32(d)) for d in files.values()) + b'\0\0'
              + b'\5' + num(len(files)) + b'\x11' + num(len(names) + 1) + b'\0' + names + b'\0\0')
    start = struct.pack('<QQI', len(packed), len(header), zlib.crc32(header))
    return (b'7z\xbc\xaf\x27\x1c\0\4' + struct.pack('<I', zlib.crc32(start)) + start + packed + header)


def cue(name, tracks):
    """tracks: (kind, minute's 75ths it begins at)"""
    return ('FILE "%s" BINARY\r\n' % name + ''.join(
        '  TRACK %02d %s\r\n    INDEX 01 %02d:%02d:%02d\r\n' % (n + 1, kind, at // 4500, at // 75 % 60, at % 75)
        for n, (kind, at) in enumerate(tracks))).encode()


def crc16(data):
    return binascii.crc_hqx(data, 0xffff)


def flac_frames(data, block=1176):
    """Samples with the high byte first, as FLAC that is not packed"""
    out = b''
    for n, at in enumerate(range(0, len(data), block * 4)):
        part = data[at:at + block * 4]
        # (the length is in 16 bits; 44.1 kHz, two channels, 16 bits)
        head = bytes([0xff, 0xf8, 0x79, 0x18, n]) + struct.pack('>H', len(part) // 4 - 1)
        crc = 0
        for c in head:
            crc ^= c
            for _ in range(8):
                crc = (crc << 1 ^ (7 if crc & 128 else 0)) & 255
        frame = head + bytes([crc])
        for channel in (0, 2):
            frame += b'\2' + b''.join(part[i + channel:i + channel + 2] for i in range(0, len(part), 4))
        crc = 0
        for c in frame:
            crc ^= c << 8
            for _ in range(8):
                crc = (crc << 1 ^ (0x8005 if crc & 0x8000 else 0)) & 0xffff
        out += frame + struct.pack('>H', crc)
    return out


def zstd_raw(data):
    out = b'\x28\xb5\x2f\xfd\xa0' + struct.pack('<I', len(data))
    for at in range(0, len(data), 65536):
        part = data[at:at + 65536]
        out += struct.pack('<I', (at + 65536 >= len(data)) | len(part) << 3)[:3] + part
    return out


def lzma_raw(data, hunk):
    most = 2048
    while most < hunk:
        most *= 2
    return lzma.compress(data, lzma.FORMAT_RAW, filters=[{'id': lzma.FILTER_LZMA1, 'lc': 3, 'lp': 0, 'pb': 2, 'dict_size': most}])


def chd(tracks, codecs, packed=True, parent=False):
    """MAME's, version 5. tracks: [(type, sectors, pregap, whether that is
    there)], each sector as long as its type says - or an .iso by itself. A
    hunk is packed by the next of the codecs (None: not at all)."""
    cd = not isinstance(tracks, bytes)
    unit, hunk = (2448, 2448 * 8) if cd else (2048, 4096)
    image, metas = b'', []
    for i, (kind, data, pregap, there) in enumerate(tracks if cd else []):
        size = {'MODE1': 2048, 'MODE2': 2336}.get(kind, 2352)
        n = len(data) // size
        if kind == 'AUDIO':
            data = b''.join(data[k + 1:k + 2] + data[k:k + 1] for k in range(0, len(data), 2))
        image += b''.join(data[k * size:(k + 1) * size].ljust(unit, b'\0') for k in range(n))
        image += bytes(unit * (-n % 4))
        metas.append((b'CHT2', b'TRACK:%d TYPE:%s SUBTYPE:NONE FRAMES:%d PREGAP:%d PGTYPE:%s PGSUB:NONE POSTGAP:0\0'
                      % (i + 1, kind.encode(), n, pregap, (b'' if there else b'V') + kind.encode())))
    if not cd:
        image, metas = tracks, [(b'DVD ', b'\0')]
    size = len(image)
    image += bytes(-size % hunk)
    out, entries = bytearray(124), []
    if not packed:
        codecs = [None]
    used = [c for c in codecs if c]
    at = 124 + (0 if packed else len(image) // hunk * 4)
    at += -at % hunk if not packed else 0
    out += bytes(at - 124)
    for i in range(0, len(image), hunk):
        part, codec = image[i:i + hunk], codecs[i // hunk % len(codecs)]
        if codec and codec.startswith(b'cd'):
            frames = [part[k:k + unit] for k in range(0, hunk, unit)]
            base, sub = [f[:2352] for f in frames], b''.join(f[2352:] for f in frames)
            bits = 0
            if codec != b'cdfl':        # (its sync is known, and the parity can be made)
                for k, b in enumerate(base):
                    if b[:12] == b'\0' + b'\xff' * 10 + b'\0' and b[15] == 1:
                        bits |= 1 << k
                        base[k] = bytes(12) + b[12:2076] + bytes(276)
            base = b''.join(base)
            if codec == b'cdfl':
                body = flac_frames(base) + deflated(sub)
            else:
                body = {b'cdzl': deflated, b'cdzs': zstd_raw, b'cdlz': lambda d: lzma_raw(d, hunk)}[codec](base)
                body = bytes([bits]) + struct.pack('>H', len(body)) + body + (zstd_raw if codec == b'cdzs' else deflated)(sub)
        elif codec:
            body = {b'zlib': deflated, b'zstd': zstd_raw, b'lzma': lambda d: lzma_raw(d, hunk)}[codec](part)
        else:
            body = part
        entries.append((used.index(codec) if codec else 4, len(body), len(out), crc16(part)))
        out += body
    mapat = 124
    if packed:
        # the map: a tree whose codes are all of four bits, then each hunk's
        bits = '0100' * 16 + ''.join(format(e[0], '04b') for e in entries)
        for kind, length, _, crc in entries:
            bits += (format(length, '017b') if kind < 4 else '') + format(crc, '016b')
        bits += '0' * (-len(bits) % 8)
        body = bytes(int(bits[k:k + 8], 2) for k in range(0, len(bits), 8))
        whole = b''.join(bytes([e[0]]) + struct.pack('>I', e[1])[1:] + struct.pack('>Q', e[2])[2:] + struct.pack('>H', e[3])
                         for e in entries)
        mapat = len(out)
        out += struct.pack('>I', len(body)) + struct.pack('>Q', 124)[2:] + struct.pack('>HBBBB', crc16(whole), 17, 0, 0, 0) + body
    else:
        for k, e in enumerate(entries):
            struct.pack_into('>I', out, 124 + k * 4, e[2] // hunk)
    meta = len(out)
    for k, (tag, text) in enumerate(metas):
        last = k == len(metas) - 1
        out += tag + struct.pack('>I', 1 << 24 | len(text)) + struct.pack('>Q', 0 if last else len(out) + 16 + len(text)) + text
    out[0:124] = (b'MComprHD' + struct.pack('>II', 124, 5) + b''.join((used + [bytes(4)] * 4)[:4]) + struct.pack('>QQQII', size, mapat, meta, hunk, unit)
                  + hashlib.sha1(image).digest() * 2 + (b'x' * 20 if parent else bytes(20)))
    return bytes(out)


def tone(seconds, step):
    """What an audio track has: sixteen bits, two channels"""
    return b''.join(struct.pack('<hh', (i * step) % 20000 - 10000, 10000 - (i * step) % 20000)
                    for i in range(588 * 75 * seconds))


def wav(data):
    return (b'RIFF' + struct.pack('<I', 36 + len(data)) + b'WAVEfmt ' + struct.pack('<IHHIIHH', 16, 1, 2, 44100, 176400, 4, 16)
            + b'data' + struct.pack('<I', len(data)) + data)


def pak(files):
    data, table = b'', b''
    for name, body in files.items():
        table += name.encode().ljust(56, b'\0') + struct.pack('<ii', 12 + len(data), len(body))
        data += body
    return b'PACK' + struct.pack('<ii', 12 + len(data), len(table)) + data + table


def targz(files, form=tarfile.GNU_FORMAT):
    b = io.BytesIO()
    with tarfile.open(fileobj=b, mode='w', format=form) as t:
        for name, data in files.items():
            about = tarfile.TarInfo('./' + name)
            about.size = len(data)
            t.addfile(about, io.BytesIO(data))
    return gzip.compress(b.getvalue(), 6, mtime=0)


def for_rar():
    """A game's directory and a disc of it, for the archives in solid/, which
    are packed from just these:
      rar a -s -ds [-vn] [-v<size>b] <archive> <files>"""
    def lines(n, step):
        return b''.join(b'%d is the line, and %d what is in it\n' % (k, k * k * step % 99991) for k in range(n))

    small = {'base/Htic2-0.pak': pak({'a/b.txt': lines(3000, 7), 'c.txt': lines(400, 11)}),
             'base/Htic2-1.pak': pak({'d.txt': lines(900, 7)}), 'base/empty.txt': b'',
             'base/Default.cfg': b'exec x\n' * 9}
    return small, {'d.bin': raw(iso({n.upper(): d for n, d in small.items()}), 1),
                   'd.cue': cue('d.bin', [('MODE1/2352', 0)])}


class Out:
    def __init__(self, path):
        self.path, self.list = path, []
        os.makedirs(path, exist_ok=True)

    def put(self, name, data):
        path = os.path.join(self.path, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'wb') as f:
            f.write(data)

    def game(self, name, files):
        """the same files as they are: what an image is held against"""
        for path, data in files.items():
            self.put('as/%s/%s' % (name, path.lower()), data)

    def image(self, name, game, pack):
        self.list.append('%s\t%s\t%s' % (name, game, pack))

    def end(self):
        self.put('list.txt', ('\n'.join(self.list) + '\n').encode())


def zipped(files, how, method=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(how, 'w', method) as z:
        z.writestr('readme.txt', b'')
        for path, data in files.items():
            z.writestr(path, data)
        z.comment = b'PK\5\6 is not it'


def made_up(out):
    rnd = random.Random(3)

    def stuff(size):    # (it packs, and not to nothing)
        return b''.join(bytes([rnd.randrange(256)] * rnd.randrange(1, 9)) for _ in range(size // 5))

    quake = {'baseq2/pak0.pak': stuff(60000), 'baseq2/pak1.pak': stuff(1900000),
             'baseq2/players/male/grunt.txt': b'a file of its own\n', 'baseq2/empty.txt': b''}
    pack = {'xatrix/pak0.pak': stuff(30000)}
    sof = {'base/pak0.pak': stuff(900000), 'base/pak1.pak': stuff(10240 * 3), 'base/x.txt': b'x'}
    heretic = {'base/Htic2-0.pak': stuff(200000), 'base/Htic2-1.pak': stuff(5000), 'base/Default.cfg': b'exec x\n'}
    out.game('quake', quake)
    out.game('pack', {**pack, **quake})
    out.game('sof', sof)
    out.game('heretic', heretic)

    # Quake II, in the open on its disc, with more in its directory than a
    # sector has room for
    def on_disc(files, top):
        return {top + n.upper(): d for n, d in files.items()}

    more = {'INSTALL/DATA/BASEQ2/F%d.TXT' % n: b'%d' % n for n in range(90)}
    out.game('quakecd', {**quake, **{'baseq2/f%d.txt' % n: b'%d' % n for n in range(90)}})
    disc = {'AUTORUN.INF': b'[autorun]', **on_disc(quake, 'INSTALL/DATA/'), **more, 'DOCS/README.TXT': b'text' * 900}
    plain = iso(disc)
    out.put('plain.iso', plain)
    out.image('plain.iso', 'quakecd', 'baseq2/pak0.pak')
    out.put('mode1.bin', raw(plain, 1))
    out.image('mode1.bin', 'quakecd', 'baseq2/pak0.pak')
    # (its own name for the file is one it had elsewhere)
    out.put('mode1.cue', cue('D:\\Discs\\Some Name.bin', [('MODE1/2352', 0)]))
    out.image('mode1.cue', 'quakecd', 'baseq2/pak0.pak')
    out.put('mode 2 (data).bin', raw(plain, 2))
    out.put('mode2.cue', b'\xef\xbb\xbfCATALOG 0000000000000\n' + cue('mode 2 (data).bin', [('MODE2/2352', 0)]))
    out.image('mode2.cue', 'quakecd', 'baseq2/pak0.pak')
    out.put('cooked.img', plain)
    out.put('cooked.cue', cue('cooked.img', [('MODE1/2048', 0)]))
    out.image('cooked.cue', 'quakecd', 'baseq2/pak0.pak')
    out.put('xa.img', raw(plain, 2336))
    out.put('xa.cue', cue('xa.img', [('MODE2/2336', 0)]))
    out.image('xa.cue', 'quakecd', 'baseq2/pak0.pak')
    out.put('clone.ccd', b'[CloneCD]\nVersion=3\n')
    out.put('clone.img', raw(plain, 1))
    out.image('clone.ccd', 'quakecd', 'baseq2/pak0.pak')

    # its music, in the one file and in its own
    one, two = tone(1, 300), tone(2, 700)
    first = len(plain) // SECTOR
    out.game('quakemusic', {**quake, **{'baseq2/f%d.txt' % n: b'%d' % n for n in range(90)},
                            'baseq2/music/track02.wav': wav(one), 'baseq2/music/track03.wav': wav(two)})
    out.put('music.bin', raw(plain, 1) + one + two)
    out.put('music.cue', cue('music.bin', [('MODE1/2352', 0), ('AUDIO', first), ('AUDIO', first + 75)]))
    out.image('music.cue', 'quakemusic', 'baseq2/pak0.pak')
    out.put('tracks 1.bin', raw(plain, 1))
    out.put('tracks 2.bin', one)
    out.put('tracks 3.bin', two)
    out.put('tracks.cue', cue('tracks 1.bin', [('MODE1/2352', 0)])
            + b''.join(cue('tracks %d.bin' % n, [('AUDIO', 0)]).replace(b'TRACK 01', b'TRACK %02d' % n) for n in (2, 3)))
    out.image('tracks.cue', 'quakemusic', 'baseq2/pak0.pak')

    # a mission pack, by itself on a disc and beside the game
    both = iso({**on_disc(pack, ''), **on_disc(quake, 'DATA/')})
    out.put('two.iso', both)
    out.image('two.iso', 'quake', 'baseq2/pak0.pak')
    out.image('two.iso#xatrix', 'pack', 'xatrix/pak0.pak')

    # Soldier of Fortune, in its setup program's cabinet; another by it
    setup = {'SETUP/' + n: d for n, d in cabinet(sof).items()}
    setup.update({'EXTRAS/SOFEAX/' + n: d for n, d in cabinet({'lib/eax.dll': b'eax' * 99}).items()})
    cab = iso(setup)
    out.put('cab.bin', raw(cab, 1))
    out.put('cab.cue', cue('cab.bin', [('MODE1/2352', 0)]))
    out.image('cab.cue', 'sof', 'base/pak0.pak')
    out.put('cab64.iso', iso({'SETUP/' + n: d for n, d in cabinet(sof, 32768).items()}))
    out.image('cab64.iso', 'sof', 'base/pak0.pak')

    # (the last file is in several cabinets as well)
    backslash = {n.replace('/', '\\'): d for n, d in sof.items()}
    turned = dict(reversed(list(backslash.items())))
    for name, how in (('split', {'split': 300000}), ('last', {'split': 300000, 'files': turned}),
                      ('marked', {'lengths': False}), ('alone', {'header': False}), ('six', {'version': 6}),
                      ('sixsplit', {'version': 6, 'split': 300000, 'scramble': True})):
        how = {'files': backslash, **how}
        out.put('cab%s.iso' % name, iso({'SETUP/' + n.upper(): d for n, d in cabinets(**how).items()}))
        out.image('cab%s.iso' % name, 'sof', 'base/pak0.pak')

    # Its disc for Linux; a demo's pack on a disc beside the game's; and packs
    # that are known by what is in them alone, in two directories, or in none
    bulk = {'base/pak0.pak': rnd.randbytes(1300000) + stuff(900000), 'base/pak1.pak': stuff(30000)}
    out.game('linux', bulk)
    out.put('linux.iso', iso({'PAKS_TAR.GZ': targz(bulk), 'SETUP.SH': b'#!/bin/sh\n'}))
    out.image('linux.iso', 'linux', 'base/pak0.pak')
    out.put('linux2.iso', iso({'PAKS.TGZ': targz(bulk, tarfile.USTAR_FORMAT)}))
    out.image('linux2.iso', 'linux', 'base/pak0.pak')
    out.put('demo.iso', iso({'A/DEMO/BASE/PAK0.PAK': b'demo' * 99, **on_disc(sof, 'FULL/')}))
    out.image('demo.iso', 'sof', 'base/pak0.pak')
    known = {'base/pak0.pak': pak({'pics/colormap.pcx': b'x', 'ghoul/a.ghb': stuff(90000)}), 'base/pak1.pak': pak({'ghoul/b.ghb': stuff(20000)})}
    out.game('known', known)
    apart = {'One\\pak0.pak': known['base/pak0.pak'], 'Two\\pak1.pak': known['base/pak1.pak'], 'Three\\pak2.pak': pak({'x': b'x'})}
    out.put('apart.iso', iso({'SETUP/' + n.upper(): d for n, d in cabinets(apart).items()}))
    out.image('apart.iso', 'known', 'base/pak0.pak')
    out.put('bare.rar', rar({n[5:]: d for n, d in known.items()}))
    out.image('bare.rar', 'known', 'base/pak0.pak')

    # Archives: of a game's directory, and of a disc
    there = {'Some Game/' + n: d for n, d in heretic.items()}
    zipped(there, os.path.join(out.path, 'dir.zip'))
    zipped(there, os.path.join(out.path, 'stored.zip'), zipfile.ZIP_STORED)
    zipped(quake, os.path.join(out.path, 'top.zip'))
    out.put('dir.rar', rar(there))
    out.put('dir.7z', sevenzip(there))
    for name in ('dir.zip', 'stored.zip', 'dir.rar', 'dir.7z'):
        out.image(name, 'heretic', 'base/htic2-0.pak')
    out.image('top.zip', 'quake', 'baseq2/pak0.pak')
    image = {'The Disc.cue': cue('The Disc.bin', [('MODE1/2352', 0)]), 'The Disc.bin': raw(cab, 1)}
    zipped(image, os.path.join(out.path, 'disc.zip'))
    out.put('disc.rar', rar(image))
    out.put('disc.7z', sevenzip({'sub/' + n: d for n, d in image.items()}))
    zipped({'game.iso': cab}, os.path.join(out.path, 'iso.zip'))
    for name in ('disc.zip', 'disc.rar', 'disc.7z', 'iso.zip'):
        out.image(name, 'sof', 'base/pak0.pak')
    zipped({'m.cue': cue('m.bin', [('MODE1/2352', 0), ('AUDIO', first), ('AUDIO', first + 75)]),
            'm.bin': raw(plain, 1) + one + two}, os.path.join(out.path, 'music.zip'))
    out.image('music.zip', 'quakemusic', 'baseq2/pak0.pak')
    out.put('music.rar', rar({'m.cue': cue('m.bin', [('MODE1/2352', 0), ('AUDIO', first), ('AUDIO', first + 75)]),
                              'm.bin': raw(plain, 1) + one + two}))
    out.image('music.rar', 'quakemusic', 'baseq2/pak0.pak')
    for name, size in (('split.part%d.rar', 400000), ('split__part%02d.rar', 90000)):
        for n, data in enumerate(rar(image, size)):
            out.put(name % (n + 1), data)
        out.image(name % 1, 'sof', 'base/pak0.pak')

    for name, size in (('four.part%d.rar', 400000), ('fours.part%02d.rar', 90000)):
        for n, data in enumerate(rar4(image, size, ends=size < 100000)):
            out.put(name % (n + 1), data)
        out.image(name % 1, 'sof', 'base/pak0.pak')
    for name, ends in (('old', True), ('older', False)):
        for n, data in enumerate(rar4(image, 300000, ends=ends)):
            out.put('%s.%s' % (name, 'r%02d' % (n - 1) if n else 'rar'), data)
        out.image(name + '.rar', 'sof', 'base/pak0.pak')
    out.put('dir4.rar', rar4(there))
    out.image('dir4.rar', 'heretic', 'base/htic2-0.pak')
    # What RAR itself made of these two, 4.20 and 6.23: solid, and in volumes
    small, disc = for_rar()
    out.game('small', small)
    here = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'solid')
    for name in sorted(os.listdir(here)):
        with open(os.path.join(here, name), 'rb') as f:
            out.put(name, f.read())
    for name in ('game4.rar', 'game5.part1.rar', 'disc4.part1.rar', 'disc5.rar'):
        out.image(name, 'small', 'base/htic2-0.pak')

    # A CHD: of a CD with its music, packed in each way there is; of a DVD; not
    # packed; in an archive; and one that is nothing without another
    silence = bytes(2352 * 150)
    music = [('MODE1_RAW', raw(plain, 1), 0, True), ('AUDIO', one, 150, False), ('AUDIO', silence + two, 150, True)]
    out.put('music.chd', chd(music, [b'cdlz', b'cdzl', b'cdfl', b'cdzs', None]))
    out.image('music.chd', 'quakemusic', 'baseq2/pak0.pak')
    out.put('flat.chd', chd(music, [], False))
    out.image('flat.chd', 'quakemusic', 'baseq2/pak0.pak')
    out.put('cooked.chd', chd([('MODE1', cab, 0, True)], [b'cdzl']))
    out.image('cooked.chd', 'sof', 'base/pak0.pak')
    out.put('mode2.chd', chd([('MODE2_RAW', raw(cab, 2), 0, True)], [b'cdlz', b'cdzs']))
    out.image('mode2.chd', 'sof', 'base/pak0.pak')
    out.put('dvd.chd', chd(cab, [b'zlib', b'lzma', b'zstd']))
    out.image('dvd.chd', 'sof', 'base/pak0.pak')
    zipped({'x/disc.chd': chd(cab, [b'zlib'])}, os.path.join(out.path, 'chd.zip'))
    out.image('chd.zip', 'sof', 'base/pak0.pak')
    out.put('child.chd', chd(cab, [b'zlib'], parent=True))
    out.image('child.chd', '-', '-')

    # What there is no game in, or not all of
    out.put('none.iso', iso({'GAME/PAK0.PAK': b'PACK' * 9}))
    out.image('none.iso', '-', '-')
    # (a directory that has itself in it, twenty times)
    ring = bytearray(iso({'A/B.TXT': b'x'}))
    root, = struct.unpack_from('<I', ring, 16 * SECTOR + 156 + 2)
    ways = b''.join(record(name, root, 2048, True) for name in [b'\0', b'\1'] + [bytes([65 + n]) for n in range(20)])
    ring[root * SECTOR:root * SECTOR + len(ways)] = ways
    out.put('ring.iso', bytes(ring))
    out.image('ring.iso', '-', '-')
    out.put('none.cue', cue('nowhere.bin', [('MODE1/2352', 0)]))
    out.image('none.cue', '-', '-')
    out.put('gone.part1.rar', rar(image, 400000)[0])
    out.image('gone.part1.rar', '-', '-')
    out.put('gone4.rar', rar4(image, 400000)[0])
    out.image('gone4.rar', '-', '-')
    # (the second volume is one of RAR 5)
    out.put('mixed.part1.rar', rar4(image, 400000)[0])
    out.put('mixed.part2.rar', rar(image, 400000)[1])
    out.image('mixed.part1.rar', '-', '-')
    out.put('text.zip', b'this is none')
    out.image('text.zip', '-', '-')


def one_way(out, game, how):
    """A game's own directory (its name says which it is)"""
    files, name = {}, os.path.basename(game.rstrip('/'))
    for top, _, names in os.walk(game):
        for n in names:
            path = os.path.join(top, n)
            files[name + '/' + os.path.relpath(path, game).replace(os.sep, '/')] = open(path, 'rb').read()
    if how == 'cab':
        files = {'SETUP/' + n: d for n, d in cabinet(files).items()}
    upper = {n.upper(): d for n, d in files.items()}
    if how in ('cab', 'cue'):
        out.put('disc.bin', raw(iso(upper), 1))
        out.put('disc.cue', cue('disc.bin', [('MODE1/2352', 0)]))
    elif how == 'iso':
        out.put('disc.iso', iso(upper))
    elif how == 'chd':
        out.put('disc.chd', chd([('MODE1_RAW', raw(iso(upper), 1), 0, True)], [b'cdlz', b'cdzl']))
    elif how == 'zip':
        zipped(files, os.path.join(out.path, 'disc.zip'))
    elif how == 'rar':
        out.put('disc.rar', rar(files))
    else:
        out.put('disc.7z', sevenzip(files))


def main():
    out = Out(sys.argv[1])
    if len(sys.argv) > 3:
        one_way(out, sys.argv[2], sys.argv[3])
    else:
        made_up(out)
        out.end()


main()
