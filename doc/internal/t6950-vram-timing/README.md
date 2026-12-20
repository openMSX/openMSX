# Toshiba T6950: CPU access to the VRAM

## Result

The T6950 of a Sony HB-20P does not behave like the Texas TMS99x8 when the
CPU writes to the VRAM faster than the chip can follow, in graphic mode 1
and 2 with the display on:

- It has 14 access slots per line, not 19, at other positions, and none
  extra in the border.
- A lost write often leaves one address unwritten instead of shifting the
  bytes after it.
- Two writes 25 T-states apart are nearly always both done (openMSX loses
  1.6 % of them); from 26 T-states on neither loses anything.

Isolated pairs of writes N T-states apart, 2688 pairs per N. `S`: the first
byte is lost and the rest is shifted. `A`: the first byte is lost and one
address is left unwritten.

| N  | HB-20P S | HB-20P A | master S | master A | this change S | this change A |
|----|------|-----|------|---|------|-----|
| 12 | 1211 | 219 | 1590 | 0 | 1292 | 193 |
| 14 | 1042 | 224 | 1313 | 0 | 1054 | 198 |
| 17 |  661 | 217 |  921 | 0 |  656 | 192 |
| 19 |  453 | 184 |  663 | 0 |  447 | 152 |
| 20 |  355 | 178 |  569 | 0 |  350 | 154 |
| 21 |  242 | 183 |  485 | 0 |  315 | 151 |
| 22 |  133 | 182 |  365 | 0 |  110 | 152 |
| 23 |   40 | 165 |  251 | 0 |   39 | 140 |
| 24 |    2 | 101 |  159 | 0 |    1 |  70 |
| 25 |    4 |  23 |   42 | 0 |    0 |   0 |
| 26, 28, 30, 34 | 0 | 0 | 0 | 0 | 0 | 0 |

(master = d58df4c. The second write of a pair is never lost, in all three.)

## Files

- `VRAMMD6B.ASM`: the test, an MSX-DOS program (pasmo). It builds the exact
  program that was run on the real machine, so its texts are in Spanish.
- [VRAMMD6B_hb-20p.csv](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/t6950-vram-timing): what
  it wrote on a Sony HB-20P (T6950, PAL), 2026-12-01 (350 kB, kept outside
  this repository). `D` lines: cycle, row, start position, 1024 bytes read
  back.
- `pairs.py`: makes the table above from such a CSV (`python3 pairs.py < file.csv`).
- `rundos.tcl`: runs the test in openMSX without a disk drive:
  `COM=VRAMMD6B.COM OUTCSV=out.csv openmsx -machine Sony_HB-20P -script rundos.tcl`
- `vramtest5.asm`: the test for reads, see below.
  [Photos of the two runs on the HB-20P](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/t6950-vram-timing).

## Method

Each pass fills the VRAM with `EE`, then does 96 writes 17 T-states apart
and 224 pairs: two writes N T-states apart, then 74 T-states of pause. The
bytes are `00 01 02 ..`, and are read back slowly. 14 values of N, 4 start
positions inside the display, 3 cycles: 12 passes per N. The measured code
runs from the internal RAM and does not use the stack.

The test first measures the real length of its instructions against the
vertical blank. On this HB-20P one line lasts 229.22 Z80 cycles (the VDP
and the Z80 have separate crystals), so each pair falls at another place in
the line, and the 224 pairs of a pass sweep the line several times.

Because the timing is exact, each pass can be aligned with the line: the
loss of a pair depends only on where in the line it falls. The blocks of
lost pairs always start at the same 14 places (where the first write just
misses a slot) and end sooner for a larger N. That gives the slots: 10 slots
20.6 Z80 cycles apart, then 4 more after 6.7, 6.9, 14.2 and 3.9 cycles,
and 12.9 cycles to the first one of the next line. Only the distances are
measured; the position of the first slot is taken from the Texas table.

## The model

1. A request must arrive 17 VDP ticks (2.8 Z80 cycles) before a slot to
   use it. Otherwise it waits for the next one.
2. A request that arrives while the previous one is still waiting replaces
   it. (This is what openMSX already did.) This gives `S`.
3. An access lasts 10 ticks. A write that arrives in that time puts its
   data in the address that is being accessed, and its own access, at the
   next slot, is empty: the pointer advances and nothing is stored. An
   empty access is an access too. This gives `A`.

17 and 10 are fitted to the table above together with the stream test
below (grid search).

## Second test: streams

An older test (VRAMMED5) writes 1024 bytes in a row, N T-states apart. Mean
per pass inside the display, shifted + unwritten + skipped addresses:

| N   | HB-20P      | master   | this change |
|-----|-------------|----------|-------------|
| 17  | 159 + 13 + 0 | 197 + 0 + 0 | 160 + 9 + 0 |
| 18  | 121 + 12 + 0 | 188 + 0 + 0 | 127 + 9 + 0 |
| 19  | 112 + 7 + 1  | 171 + 0 + 0 | 142 + 0 + 0 |
| 20  | 86 + 4 + 5   | 132 + 0 + 0 | 84 + 0 + 0  |
| 21  | 78 + 9 + 14  | 99 + 0 + 0  | 76 + 4 + 18 |
| 22  | 53 + 26 + 5  | 78 + 0 + 0  | 51 + 23 + 1 |
| 23  | 32 + 53 + 2  | 66 + 0 + 0  | 34 + 50 + 3 |
| 24  | 4 + 35 + 1   | 54 + 0 + 0  | 11 + 52 + 2 |
| bursts of 8, 20 apart | 75 + 9 + 8 | 118 + 0 + 0 | 84 + 2 + 8 |

In a stream the fate of a write depends on the ones before it, and the
emulated line is exactly 228 Z80 cycles, so a stream with a period that
divides 228 (19 T-states) hits the same slots on every line. The real line
is 229.22 cycles and sweeps. The pairs are the better measurement; the
streams are here to show that the model, fitted on pairs, also gets the
kinds of failure right in a stream. (Source and data of this test are not
in this directory; they can be added.)

## Reads

`vramtest5.asm` (`pasmo vramtest5.asm vramtest5.rom`, 16 kB cartridge)
fills the VRAM with `00 01 02 ..` and reads 1024 bytes with `INI` loops
that are 18, 23, 25, 26 and 28 T-states apart (M1 wait included), from two
start positions. Per row: index of the first wrong byte (`FFFF`: none),
number of wrong bytes, and the six bytes from two before the first wrong
one. Graphic mode 2, display on.

Sony HB-20P, two runs, and the emulated HB-20P:

| loop, start | HB-20P run 1 | HB-20P run 2 | master | this change |
|---|---|---|---|---|
| 18 T, 0 | 0001 03FF `00 00 01 02 03 04` | 0001 03FF `00 00 01 02 03 04` | 0007 03F9 | 0007 03F9 |
| 18 T, 7 | 0007 03F9 `05 06 06 07 08 09` | 0004 03FC `02 03 03 04 05 06` | 0007 03F9 | 0001 03FF |
| 23 T, 0 | 0004 03F4 `02 03 03 05 06 07` | 0006 03C1 `04 05 07 07 08 09` | 0027 03D9 | 0037 03C9 |
| 23 T, 7 | 0045 02AA `43 44 44 46 47 48` | 000A 03DA `08 09 09 0B 0C 0D` | 0002 03FE | 005B 03A5 |
| 25 T, 26 T, 28 T | FFFF 0000 | FFFF 0000 | FFFF 0000 | FFFF 0000 |

Reads are safe from 25 T-states on and fail at 23 T-states, on the real
machine and in openMSX before and after this change. So reads keep the
existing rule (the request waits for a slot at least 28 VDP ticks away);
only the slot positions are the new ones. Not modelled: at 23 T-states the
real chip returns one byte twice and then skips one, so the stream is in
step again; openMSX stays one byte behind.

## Not changed

- V9938, V9958.
- `too_fast_vram_access ignore`.

## Not known

- Text mode, graphic mode 3 and display off were not measured. Rules 1 and
  3 are used there too, with the slot tables of the Texas chips.
- The T7937A was not measured. It gets the T6950 rules, on the
  assumption that the two Toshiba chips are closer to each other than to
  the Texas chips.
- The position of the slots in the line (only their distances).
- At N = 25 the real chip still leaves an address unwritten in 1 % of the
  pairs; the model does not.
- Bytes with a foreign value (column `W` of `pairs.py`, 0.1 % of the
  pairs) are not modelled.
- One machine was measured.
