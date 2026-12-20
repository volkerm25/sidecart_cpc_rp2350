#!/usr/bin/env python3
"""Writes a CPC disc image in AMSDOS data format (40 tracks, one side, nine
512-byte sectors C1-C9 per track, directory in the first four sectors) with
the given files, for tools/host/cpctest. No Amstrad software involved.

  mkdsk.py [--extended] out.dsk NAME.EXT=hostfile ...
  mkdsk.py [--extended] out.dsk --hello

Without files it writes an empty disc.
--hello puts in HELLO.BAS, an ASCII BASIC program that spans two tracks and
prints "HELLO FROM DISC" and, at its end, "END OK".
--extended writes an extended DSK (EDSK) instead of a standard one.
"""

import sys

TRACKS = 40
SECTORS = 9
SECTOR_SIZE = 512
TRACK_SIZE = 256 + SECTORS * SECTOR_SIZE
FIRST_ID = 0xC1
BLOCK = 1024
DIR_BLOCKS = 2  # 64 entries of 32 bytes


def hello_program():
    lines = ['10 MODE 1', '20 PRINT "HELLO FROM DISC"',
             '30 FOR I=1 TO 5:PRINT I;:NEXT:PRINT', '40 GOTO 9000']
    for n in range(100, 100 + 160 * 10, 10):
        lines.append('%d REM %s' % (n, 'PADDING TO THE NEXT TRACK ' * 1))
    lines.append('9000 PRINT "END OK"')
    return ('\r\n'.join(lines) + '\r\n').encode('ascii') + b'\x1a'


def build(files):
    sectors = bytearray(b'\xe5' * (TRACKS * SECTORS * SECTOR_SIZE))
    directory = bytearray(b'\xe5' * (DIR_BLOCKS * BLOCK))
    block = DIR_BLOCKS
    for index, (name, data) in enumerate(files):
        base, _, ext = name.upper().partition('.')
        blocks = (len(data) + BLOCK - 1) // BLOCK
        if blocks > 16:
            raise SystemExit('%s: more than 16 KB' % name)
        records = (len(data) + 127) // 128
        entry = bytearray(32)
        entry[0] = 0
        entry[1:9] = base.ljust(8)[:8].encode('ascii')
        entry[9:12] = ext.ljust(3)[:3].encode('ascii')
        entry[15] = records
        for i in range(blocks):
            entry[16 + i] = block + i
        directory[index * 32:index * 32 + 32] = entry
        padded = data + b'\x1a' * (blocks * BLOCK - len(data))
        start = block * BLOCK
        sectors[start:start + len(padded)] = padded
        block += blocks
    sectors[0:len(directory)] = directory
    return sectors


def write(path, sectors, extended):
    out = bytearray(256)
    if extended:
        out[0:34] = b'EXTENDED CPC DSK File\r\nDisk-Info\r\n'
    else:
        out[0:34] = b'MV - CPCEMU Disk-File\r\nDisk-Info\r\n'
    out[0x22:0x30] = b'mkdsk.py'.ljust(14, b' ')
    out[0x30] = TRACKS
    out[0x31] = 1
    if extended:
        for t in range(TRACKS):
            out[0x34 + t] = TRACK_SIZE // 256
    else:
        out[0x32] = TRACK_SIZE & 0xFF
        out[0x33] = TRACK_SIZE >> 8
    for t in range(TRACKS):
        header = bytearray(256)
        header[0:12] = b'Track-Info\r\n'
        header[0x10] = t
        header[0x11] = 0
        header[0x14] = 2  # 512 bytes
        header[0x15] = SECTORS
        header[0x16] = 0x4E
        header[0x17] = 0xE5
        # Interleaved as AMSDOS formats them: C1 C6 C2 C7 ...
        order = [FIRST_ID + (i // 2 if i % 2 == 0 else 5 + i // 2)
                 for i in range(SECTORS)]
        data = bytearray()
        for i, sector_id in enumerate(order):
            info = 0x18 + i * 8
            header[info:info + 4] = bytes([t, 0, sector_id, 2])
            if extended:
                header[info + 6] = SECTOR_SIZE & 0xFF
                header[info + 7] = SECTOR_SIZE >> 8
            linear = (t * SECTORS + sector_id - FIRST_ID) * SECTOR_SIZE
            data += sectors[linear:linear + SECTOR_SIZE]
        out += header + data
    with open(path, 'wb') as f:
        f.write(out)


def main(args):
    extended = '--extended' in args
    args = [a for a in args if a != '--extended']
    if len(args) < 1:
        raise SystemExit(__doc__)
    files = []
    for spec in args[1:]:
        if spec == '--hello':
            files.append(('HELLO.BAS', hello_program()))
        else:
            name, _, host = spec.partition('=')
            with open(host, 'rb') as f:
                files.append((name, f.read()))
    write(args[0], build(files), extended)


if __name__ == '__main__':
    main(sys.argv[1:])
