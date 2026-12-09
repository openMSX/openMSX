#!/usr/bin/env python3
"""Make TSX test tapes that hold the same MSX binary file (4096 bytes at
C000h, pattern (i*7+i//256) & 255, 1200 baud) written with different
block types. Usage: maketsx_blocks.py OUTDIR

  base.tsx   two KCS blocks (#4B): the reference
  info.tsx   base.tsx plus the blocks #33, #31 and #2A, which add no signal
  loop.tsx   pilot tones as a loop (#24, #12, #25), data as #4B without pilot
  b14.tsx    pilot tones as #12, data as pure data blocks (#14)
"""
import struct, sys, os

P = 729                       # half period of 1200 Hz, in T-states of 3.5 MHz
payload = bytes((i * 7 + i // 256) & 255 for i in range(4096))
header = b'\xd0' * 10 + b'TEST  '
data = struct.pack('<HHH', 0xC000, 0xCFFF, 0xC000) + payload
N_LONG, N_SHORT = 24000, 8000 # pilot pulses of the header and data blocks

def b4b(d, npilot, pause):
    body = struct.pack('<HHHHHBB', pause, P, npilot, 2 * P, P, 0x24, 0x54) + d
    return b'\x4b' + struct.pack('<I', len(body)) + body

def b12(n):                   # pure tone
    return b'\x12' + struct.pack('<HH', P, n)

def loop(n, count):           # the same tone as 'count' passes of n/count pulses
    return b'\x24' + struct.pack('<H', count) + b12(n // count) + b'\x25'

def b14(d, pause):
    # KCS as a string of bits for block #14, where every bit is 2 pulses:
    # a KCS 0 is one "0" (2 pulses of 2P), a KCS 1 is "11" (4 pulses of P).
    bits = []
    for byte in d:
        kcs = [0] + [(byte >> i) & 1 for i in range(8)] + [1, 1]
        for k in kcs:
            bits += [1, 1] if k else [0]
    last = len(bits) % 8 or 8
    bits += [0] * (-len(bits) % 8)
    raw = bytes(sum(bits[i + j] << (7 - j) for j in range(8)) for i in range(0, len(bits), 8))
    return (b'\x14' + struct.pack('<HHBH', 2 * P, P, last, pause)
            + len(raw).to_bytes(3, 'little') + raw)

HEAD = b'ZXTape!\x1a\x01\x15'
tapes = {
    'base.tsx': b4b(header, N_LONG, 1000) + b4b(data, N_SHORT, 2000),
    'info.tsx': (b'\x33\x01\x00\x00\x00' + b'\x31\x05\x04TEST'
                 + b4b(header, N_LONG, 1000) + b'\x2a\x00\x00\x00\x00'
                 + b4b(data, N_SHORT, 2000)),
    'loop.tsx': (loop(N_LONG, 100) + b4b(header, 0, 1000)
                 + loop(N_SHORT, 100) + b4b(data, 0, 2000)),
    'b14.tsx': (b12(N_LONG) + b14(header, 1000)
                + b12(N_SHORT) + b14(data, 2000)),
}
for name, body in tapes.items():
    open(os.path.join(sys.argv[1], name), 'wb').write(HEAD + body)
