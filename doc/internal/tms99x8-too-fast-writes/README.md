# TMS99x8: what a too fast VRAM write does

## Result

On a real Texas TMS9928A a VRAM write that comes too soon after the previous
one damages one or two bytes. All later bytes land at their own address.
openMSX dropped the write and did not advance the VRAM pointer for it, so all
later bytes moved one address down.

Wrong bytes per 1024 writes (two start positions in the frame per loop):

| loop                      | 24 T      | 25 T      | WME (7x 25 T + 46 T) | 27 T  |
|---------------------------|-----------|-----------|----------------------|-------|
| Toshiba HX-21, real       | 108 / 97  | 89 / 78   | 69 / 64              | 0 / 0 |
| TMS9928A, master d58df4c  | 1011/1012 | 995/1006  | 870 / 934            | 0 / 0 |
| TMS9928A, this change     | 162 / 80  | 89 / 63   | 67 / 64              | 0 / 0 |

The bytes around the first failure (written: 00 01 02 03 .., `EE` = not
written):

| | read back |
|---|---|
| HX-21, pattern A | `00 01 03 EE 04 05` |
| HX-21, pattern B | `00 01 03 03 04 05` |
| master           | `0A 0B 0D 0E 0F 10` |
| this change, A   | `0E 0F 11 EE 12 13` |
| this change, B   | `05 06 08 08 09 0A` |

## Files

- `vramtest4.asm`: the test (pasmo). It builds the exact ROM that was run on
  the real machine, so the texts on screen are still in Spanish.
- [photo](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/tms99x8-too-fast-writes): the
  screen of a Toshiba HX-21 (TMS9928A, NTSC), 2026-11-21 (kept outside this
  repository; its numbers are in the tables above).

## Method

SCREEN 2, display on, interrupts off. The test fills the VRAM with `EE`,
writes 1024 bytes `00 01 02 ..` with OUTs a fixed number of T-states apart
(M1 wait included), reads them back slowly and compares. Columns on screen:
loop and start position, index of the first wrong byte (`FFFF`: none), number
of wrong bytes, and six bytes from two before the first failure.

The `WME` loop is the one 'War in Middle Earth' draws its map with: 8 writes
25 T-states apart, then 46 T-states.

The emulated rows were run on the Fujitsu FM-X machine (TMS9928A, NTSC, as
the HX-21). The numbers were read from the name table with a Tcl script
after 20 s.

## The two patterns

A. `00 01 03 EE 04 05`: one byte holds the next value and the address after
   it is not written. The new write found the previous one still waiting. The
   waiting write is done with the new data, and the pointer advances for
   both.

B. `00 01 03 03 04 05`: one byte holds the next value and nothing is left
   unwritten. The previous write had just been done. The new data still goes
   to that address, and the new write is then done normally at the next one.

On the HX-21 three of the six failing rows start with A and three with B.

The model: A needs no parameter. For B a write changes the previous byte if
it arrives less than 8 VDP ticks (2 TMS cycles) after that byte went to
VRAM. With 7 or 8 the counts are as in the table; with 6 the 25 T rows give
71 / 53, with 9 the 27 T rows start to fail (0 / 11), which the real machine
does not do. When the VDP accepts a write (`Delta::CPU_28`) is not changed.

## Reads

`../t6950-vram-timing/vramtest5.asm` reads 1024 bytes (`00 01 02 ..`) with
`INI` loops 18, 23, 25, 26 and 28 T-states apart, from two start positions.
Per row: index of the first wrong byte (`FFFF`: none) and number of wrong
bytes. Toshiba HX-10D, four runs
([photos](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/tms99x8-too-fast-writes)),
and the emulated HX-10D:

| loop, start | run 1 | run 2 | run 3 | run 4 | master | this change |
|---|---|---|---|---|---|---|
| 18 T, 0 | 0002 03FE | 0004 03FC | 0005 03FB | 0003 03FD | 0006 03FA | 0001 03FF |
| 18 T, 7 | 0006 03FA | 0003 03FD | 0004 03FC | 0005 03FB | 0007 03F9 | 0007 03F3 |
| 23 T, 0 | 0003 03FD | 0003 03FD | 0002 03FE | 0030 03C9 | 0005 03FB | 0003 03BE |
| 23 T, 7 | 0005 03FB | 0029 03D0 | 001F 03DA | 001F 03D1 | 0016 03EA | 0002 03FE |
| 25 T, 0 | 0031 001E | 0014 0020 | 0027 001F | 001E 001F | FFFF 0000 | 0016 0020 |
| 25 T, 7 | 0020 001A | 002A 001A | 0008 001B | 0024 001B | FFFF 0000 | 002D 0016 |
| 26 T, 28 T | FFFF 0000 | FFFF 0000 | FFFF 0000 | FFFF 0000 | FFFF 0000 | FFFF 0000 |

A Mitsubishi ML-FX1, three runs (first wrong byte and count, for the two
start positions):

| loop | run 1 | run 2 | run 3 |
|---|---|---|---|
| 18 T | 0001 03FF, 0006 03FA | 0001 03FF, 0006 03FA | 0001 03FF, 0004 03FB |
| 23 T | 000A 0374, 002B 03B3 | 000A 037D, 005D 0381 | 0057 0391, 003F 03C1 |
| 25 T | 0028 0022, 0012 0021 | 001E 0021, 0012 0022 | 000A 0025, 0012 0023 |
| 26 T | 006C 0004, 004F 0003 | 0058 0005, 018D 0002 | 0060 0005, 018D 0003 |
| 28 T | FFFF 0000, 0359 00A7 | FFFF 0000, FFFF 0000 | FFFF 0000, FFFF 0000 |

The same picture at 25 T-states, with the same pattern (`26 27 27 29`),
and a few failures (2 to 5 of 1024) at 26 T-states, which the HX-10D and
the model do not have. Some of those are a single foreign byte
(`56 57 50 59`, `5E 5F 40 61`), not a repeated one. The failure at 28 T-states in run 1 did not come
back; the screen of that run also had a line of garbage below the
results, so that row is not trusted.

A Japanese Toshiba HX-20, one run: 18 T `0007 03F9` / `0001 03FF`, 23 T
`0009 03E7` / `0006 03DC`, 25 T `0006 001F` / `0013 001C`, 26 T and 28 T
no failures. The same as the HX-10D.

So on these chips reads still fail at 25 T-states, about 3 % of them, and
openMSX had none. Two patterns show up in the bytes around the first
failure:

- `2F 30 30 32 33 34`: one byte comes twice and the next one is missing;
  after that the stream is in step. All failures at 25 T-states are like
  this, and part of those at 23.
- `01 02 02 03 04 05`: one byte comes twice and all later bytes are one
  read late. All first failures at 18 T-states, and part of those at 23.

Model: a read request looks for a slot 9 VDP ticks later than a write
does. A read that arrives while another one waits replaces it (second
pattern), except in the last 20 ticks before the slot: then the waiting
read is done one address further and the pointer advances for both
(first pattern). Both numbers were fitted to this table. The Toshiba
chips do not get this rule: on the HB-20P reads are already clean at 25
T-states.

## Not changed

- `too_fast_vram_access ignore`.
- V9938 and V9958.

## Not known

- Only one machine with a Texas chip ran this test. The TMS9918A and
  TMS9929A get the same rule without a measurement.
- The 24 T row at start position 0 gives 162 instead of 108. The share of A
  and B depends on the phase between the CPU and the VDP slots, which was
  not measured.
- The loop labelled `26T` takes 27 T-states (`OUT (C),A` has two M1 cycles).
  So this test has no 26 T-state loop, and says nothing about the limit
  between 25 and 27.
- Reads were measured only with the display on in graphic mode 2. The
  limit is close to 26 T-states: one machine has no failures there, the
  other has 0.3 %.
