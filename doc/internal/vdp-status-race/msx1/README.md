# MSX1 VDPs: how wide is the window in which a read loses F

The method of `vdprace` (see the README one level up) needs S#2, so it
can't run on an MSX1. This is a cruder test for the MSX1 VDPs. It gives
the width of the window, not its position.

## Files

| File | What it is |
|------|------------|
| `flagtest.asm` | The test: a 16 KB cartridge ROM for any MSX. Build: `pasmo flagtest.asm flagtest.rom`. |
| [photos](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/vdp-status-race-msx1) | The results on the three real machines (kept outside this repository). |

## Method

The program waits for the frame by polling S#0 in a loop
(`in a,(99h)` / `and a` / `jp m`, plus padding) and counts the loop
iterations. A wait of 1.5 frames or more means the read that should have
seen F lost it. It does 1000 waits, each after a pseudo-random delay, for
8 loop lengths from 39 to 134 T-states. If a read loses F when it falls in
a window of w T-states, a loop of N T-states loses about 1000 * w / N
frames. The screen text is in Spanish: the first number is the number of
39 T loop iterations in one frame, then come the lost frames per 1000
waits for each loop length.

## Results

Lost frames per 1000 waits, for loops of 39, 44, 49, 54, 64, 74, 94 and
134 T-states.

| | 39 | 44 | 49 | 54 | 64 | 74 | 94 | 134 |
|---|---|---|---|---|---|---|---|---|
| Toshiba HX-21 (TMS9928A), real          |  50 |  46 |  33 |  38 |  28 |  31 |  17 |  16 |
| TMS9928A in openMSX (*), before         | 104 | 106 | 105 |  95 |  76 |  79 |  53 |  36 |
| TMS9928A in openMSX (*), after          |  50 |  56 |  38 |  41 |  23 |  29 |  20 |  15 |
| Toshiba HX-10D (TMS9918A), real         |  22 |  27 |  13 |  20 |  19 |  12 |   6 |   6 |
| Toshiba HX-10D in openMSX, before       | 113 | 126 |  95 |  95 |  76 |  79 |  53 |  36 |
| Toshiba HX-10D in openMSX, after        |  19 |  26 |  13 |  20 |  19 |  12 |   6 |   6 |
| Sony HB-20P (Toshiba T6950A), real      |  29 |  21 |  20 |  10 |  10 |  19 |  10 |   4 |
| Sony HB-20P in openMSX, before          | 144 | 122 | 104 |  94 |  83 |  74 |  56 |  36 |
| Sony HB-20P in openMSX, after           |  25 |  19 |  19 |  19 |  16 |  16 |  15 |   7 |

(*) Run on the Fujitsu FM-X machine of openMSX, which has the same VDP and
the same 60 Hz timing as the HX-21.

With 1000 waits per value the real numbers have a statistical error of
about the square root of the count. The pseudo-random delays are the same
in every run, so openMSX repeats exactly.

That gives a window of about 1.9 T-states (11 VDP cycles) for the
TMS9928A and about 1 T-state (6 VDP cycles) for the TMS9918A and the
T6950A. openMSX used the V9938 window (28 VDP cycles) for all of them.

## Not known

- The position of the window relative to the moment openMSX sets F. The
  values in `VDP.cc` split it like the V9938 window, scaled down.
- The TMS9929A (assumed like the TMS9928A), the TMS91xx and the T7937A
  (assumed like the TMS9918A).
- On the real HB-20P the 39 T loop runs 1684 times per frame, in openMSX
  1806 times: the loop is 7% slower on the real machine. Not explained.
  The other two machines give the same 1509 as openMSX.
