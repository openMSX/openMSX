#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Make a TSX test tape: one BLOAD file (4096 bytes at C000h, pattern
(i*7+i//256) & 255) in two KCS blocks (#4B). Usage:
    maketsx.py PILOT BIT0 BIT1 > OUT.tsx
with the pulse lengths in T-states of 3.5 MHz, as MAKETSX writes them.
1200 baud is 729 1458 729; 2400 baud is 364 729 364 (nominal)."""
import struct, sys

def block(data, pilot, npilot, bit0, bit1, pause):
    body = struct.pack('<HHHHHBB', pause, pilot, npilot, bit0, bit1, 0x24, 0x54) + data
    return b'\x4b' + struct.pack('<I', len(body)) + body

pilot, bit0, bit1 = map(int, sys.argv[1:4])
payload = bytes((i * 7 + i // 256) & 255 for i in range(4096))
header = b'\xd0' * 10 + b'TEST  '
data = struct.pack('<HHH', 0xC000, 0xCFFF, 0xC000) + payload
secs = lambda s: int(s * 3500000 / pilot)   # pilot pulses for s seconds
tsx = (b'ZXTape!\x1a\x01\x15'
       + block(header, pilot, secs(5.0), bit0, bit1, 1000)
       + block(data, pilot, secs(1.6), bit0, bit1, 2000))
sys.stdout.buffer.write(tsx)
