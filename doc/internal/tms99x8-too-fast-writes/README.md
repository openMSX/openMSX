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

## Not changed

- The Toshiba MSX1 VDPs (T6950, T7937A). A Sony HB-20P (T6950A) gives
  the same numbers before and after.
- Reads, and `too_fast_vram_access ignore`.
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
- What a too fast read does.
