"""Packs an Annex-B H.264 stream into MoonX360's benchmark recording (moonlight/capture.bin, MLC1): one access
unit per picture, split where a slice starts with first_mb_in_slice 0 or a parameter set follows a slice.

    python xdk/scripts/annexb_to_mlc1.py in.h264 capture.bin WIDTH HEIGHT
"""
import re
import struct
import sys


def main():
    src, dst, width, height = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4])
    data = open(src, 'rb').read()
    starts = [m.start() for m in re.finditer(b'\x00\x00\x01', data)]
    starts = [s - 1 if s and data[s - 1] == 0 else s for s in starts]   # keep 4-byte start codes whole
    units, cur, has_slice = [], [], False
    for i, s in enumerate(starts):
        e = starts[i + 1] if i + 1 < len(starts) else len(data)
        nal = data[s:e]
        hdr = nal.index(b'\x00\x00\x01') + 3
        t = nal[hdr] & 31
        first = t in (1, 5) and nal[hdr + 1] & 0x80          # ue(v) first_mb_in_slice == 0
        if has_slice and (first or t in (6, 7, 8, 9)):
            units.append(b''.join(cur))
            cur, has_slice = [], False
        cur.append(nal)
        has_slice |= t in (1, 5)
    if cur:
        units.append(b''.join(cur))
    units = units[:600]
    with open(dst, 'wb') as f:
        f.write(b'MLC1' + struct.pack('>III', width, height, len(units)))
        for u in units:
            f.write(struct.pack('>I', len(u)) + u)
    print(len(units), 'pictures')


if __name__ == '__main__':
    main()
