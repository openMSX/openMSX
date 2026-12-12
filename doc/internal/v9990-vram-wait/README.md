# V9990: the CPU waits on back-to-back VRAM accesses

These are the test programs and the measurements behind
`V9990::waitVRAMAccess()` (`src/video/v9990/V9990.cc`).

## Result

On a GFX9000 the V9990 makes the CPU wait (WAIT line) when it accesses
the VRAM data port (60h) again before the previous access has completed.
A single access never waits. The palette and register ports never wait.

The wait comes from the sprites and the cursor, not from the pixels:

- Nothing waits with the display off or in the vertical border.
- A bitmap mode with the cursor disabled (R#8 bit 6) never waits.
- With the cursor enabled all bitmap modes wait the same small amount,
  whatever the resolution and the bits per pixel. With MCS=1 (B2, B4)
  they wait more.
- P1 and P2 with the sprites enabled wait five to ten times more. With
  the sprites disabled they wait like a bitmap mode, or less.

openMSX did not emulate any wait. The model added here is a fit to the
Z80 measurements below; it is close for the Z80 and only rough for the
R800 (see "Not known").

## Files

| File | What it is |
|------|------------|
| `v9test.asm` | Test 1: 2048 accesses with OTIR/INIR, in Z80 and R800 modes. |
| `v9test2.asm` | Test 2 (Z80): 4096 accesses, 12 to 48 T-states apart. |
| `v9test3.asm` | Test 3 (R800): one access per line, at 32 positions in the line. |
| `v9test4.asm` | Test 4 (Z80): test 2 in 19 modes (sprites on/off, display off, vertical border). |
| [photos](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/v9990-vram-wait) | The screens of the real machine (kept outside this repository). |

Build with pasmo (`pasmo v9test.asm v9test.rom`). They are 16 KB
cartridge ROMs for a turbo R with a V9990 at ports 60h-6Fh; the test
loops run in RAM. The screen text of tests 1 to 3 is in Spanish; the rows
are in the order of the tables below.

Real machine: a Panasonic FS-A1ST with a GFX9000. openMSX:
`-machine Panasonic_FS-A1ST -ext gfx9000`.

Times are counts of the S1990 timer (E6h/E7h), 3.911 us per count.

## Test 1: 2048 accesses, block I/O

Z80 / R800 ROM mode / R800 DRAM mode.

| Test | Real | openMSX before | openMSX after |
|------|------|----------------|---------------|
| Port 00h (reference)        | 3387 /  996 /  996 | 3387 / 1007 / 1006 | 3386 / 1007 / 1006 |
| VRAM write, display off     | 3387 / 1408 / 1557 | 3387 / 1008 / 1006 | 3387 / 1067 / 1076 |
| VRAM write, P1              | 3580 / 1553 / 1105 | 3386 / 1006 / 1006 | 3595 / 1313 / 1312 |
| VRAM write, B1 (8 bpp)      | 3387 / 1043 / 1073 | 3386 / 1007 / 1007 | 3386 / 1080 / 1029 |
| Palette write (61h), P1     | 3387 /  995 /  996 | 3386 / 1007 / 1007 | 3387 / 1007 / 1006 |
| VRAM read, P1               | 3642 / 1922 / 1475 | 3387 / 1006 / 1007 | 3635 / 1315 / 1312 |
| Register write (63h), P1    | 3387 /  996 /  996 | 3387 / 1007 / 1008 | 3386 / 1007 / 1007 |
| Port 00h again              | 3387 /  996 /  996 | 3387 / 1006 / 1007 | 3387 / 1007 / 1007 |

## Test 2: Z80, 4096 accesses N T-states apart

Extra counts compared with the same code on port 00h. Display off / P1 /
B1 (8 bpp), sprites and cursor enabled. openMSX before the change gives 0
or 1 everywhere.

| Access | Real | openMSX after |
|--------|------|---------------|
| OUT, 12 T | 0 /   0 /  78 | 0 /  13 / 95 |
| OUT, 17 T | 0 / 423 /  60 | 0 / 404 / 52 |
| OUT, 20 T | 0 / 658 /  12 | 0 / 670 /  0 |
| OUT, 24 T | 0 / 293 /   0 | 0 / 271 /  0 |
| OUT, 28 T | 0 /  75 /   1 | 0 /  69 /  1 |
| OUT, 32 T | 0 /  68 /   0 | 1 /   0 /  0 |
| OUT, 40 T | 0 /   0 /   0 | 0 /   0 /  0 |
| OUT, 48 T | 0 /   0 /   0 | 0 /   0 /  0 |
| IN, 12 T  | 0 / 724 / 132 | 0 / 721 / 80 |
| IN, 17 T  | 0 / 415 /  98 | 0 / 408 / 52 |
| IN, 20 T  | 0 / 673 /  19 | 0 / 672 /  1 |
| IN, 24 T  | 0 / 289 /   0 | 0 / 269 /  0 |
| IN, 28 T  | 0 /  70 /   1 | 0 /  70 /  0 |
| IN, 32 T  | 0 /  68 /   0 | 0 /   0 /  0 |
| IN, 40 T  | 0 /   1 /   0 | 0 /   0 /  0 |
| IN, 48 T  | 0 /   0 /   0 | 1 /   0 /  0 |

This test enables the display just before every measurement. The first
P1 row (OUT, 12 T) is 0 on the real machine and 13 in openMSX, but test 4,
which leaves the display on for a while first, gives 719 and 719. This
suggests that on both the display enable takes effect at a later moment
(in openMSX at the start of the next frame), and that measurement is over
before it.

## Test 3: R800, one access per line

Lost loop iterations in 256 lines, for 32 positions of the access in the
line, write and read, P1 and B1. On the real machine all 128 values are
between -7 and +9, with no pattern (see the photo of v9test3): a single access does
not wait, wherever it falls. openMSX gives -1 to +2, the same before and
after the change.

## Test 4: Z80, 4096 accesses, 19 modes

The method of test 2. OUT every 12, 17 and 20 T-states, IN every 12 and 20.
"-s" is with the sprites / the cursor disabled (R#8 bit 6 = 1), "off" with
the display off, "vb" with the accesses only in the vertical border (16
bursts of 256 accesses, each started when VR in the status port goes
high). B2 and B4 use MCS=1. Each cell: real / openMSX after. openMSX
before the change gives 0 to 2 everywhere.

| Mode | OUT 12 T | OUT 17 T | OUT 20 T | IN 12 T | IN 20 T |
|------|----------|----------|----------|---------|---------|
| P1, display off    |   0 /   0 |   0 /   0 |   0 /   0 |   0 /   1 |   0 /   0 |
| P1                 | 719 / 719 | 488 / 487 | 669 / 631 | 718 / 723 | 733 / 984 |
| P1 -s              |  87 /  92 |   7 /  23 |   0 /   1 | 140 /  78 |   1 /   0 |
| P2                 | 721 / 713 | 488 / 489 | 608 / 608 | 721 / 721 | 623 / 608 |
| P2 -s              |  71 /  77 |   6 /  17 |   1 /   0 | 139 /  74 |   1 /   0 |
| B1 2 bpp           | 100 /  81 |  57 /  53 |  11 /   0 | 133 /  81 |  19 /   1 |
| B1 4 bpp           | 130 /  91 |  53 /  51 |   9 /   0 | 130 /  78 |  20 /   0 |
| B1 8 bpp           | 115 /  80 |  43 /  52 |   8 /   0 | 141 /  90 |  19 /   0 |
| B1 16 bpp          |  75 /  80 |  43 /  51 |   8 /   0 | 150 /  83 |  16 /   0 |
| B1 8 bpp -s        |   0 /   0 |   0 /   0 |   0 /   0 |   0 /   0 |   0 /   0 |
| B3 4 bpp           |  69 /  86 |  49 /  53 |  12 /   0 | 132 /  80 |  20 /   1 |
| B3 8 bpp           | 111 /  85 |  54 /  52 |  10 /   0 | 134 /  76 |  20 /   1 |
| B3 16 bpp          | 118 /  81 |  50 /  52 |  10 /   0 | 131 /  91 |  18 /   0 |
| B7 4 bpp           | 101 /  77 |  43 /  49 |   9 /   0 | 156 /  78 |  15 /   1 |
| B2 8 bpp           | 153 / 211 | 150 / 140 | 133 /  64 | 214 / 210 | 175 /  61 |
| B4 4 bpp           | 165 / 213 | 152 / 140 | 132 /  64 | 214 / 212 | 200 /  65 |
| B1 8 bpp, display off |   0 /   0 |   0 /   0 |   1 /   1 |   0 /   0 |   1 /   0 |
| P1 vb              |   0 /   0 |   0 /   0 |   2 /   0 |   0 /   0 |   0 /   2 |
| B1 8 bpp vb        |   0 /   0 |   0 /   1 |   0 /   0 |   0 /   0 |   0 /   1 |

In openMSX the CPU and the V9990 share one clock, so the accesses of a
test fall on a fixed grid in the line and the result depends on where the
test starts (P1, IN 20 T gives 984 with the FS-A1ST and 723 with the
FS-A1GT). The real GFX9000 has its own crystal.

## Model

The model is not a description of the chip. It is the simplest thing found
that gives about the same totals as the real machine in tests 2 and 4.

In every displayed line the VRAM is busy from the start of the line for
`busy` Z80 T-states. A CPU access in that part completes at the next
multiple of `slot` T-states, or at the end of the busy part. One access is
buffered: the CPU only waits when it accesses the port again before the
previous access has completed.

| Case | busy | slot | Same result in openMSX for |
|------|------|------|----------------------------|
| P1, P2, sprites enabled         | 64 T | 32 T | busy 64 to 80 T |
| P1, P2, sprites disabled        | 19 T | -    | 19 to 19.5 T |
| Bitmap, cursor enabled          | 20 T | -    | 20 to 21.5 T |
| Bitmap, cursor enabled, MCS=1   | 25 T | -    | 23.5 to 26.5 T |
| Bitmap, cursor disabled         | 0    | -    | |

The numbers are in T-states of the 3.58 MHz Z80 (12 "UC ticks" of openMSX)
because that is the clock of the measurements. In clocks of the V9990 the
two bitmap values are 120 cycles of 21.48 MHz (MCS=0) and 100 cycles of
14.32 MHz (MCS=1). The start of the busy part is put at the start of the
line; the tests do not show where it is.

## Accuracy

- The timer counts 14 T-states, and each cell of tests 2 and 4 is the
  difference of two readings: one or two counts of error. A cell with 100
  counts is a mean wait of 0.34 T-states per access, so the tests see only
  totals over thousands of accesses, not single waits.
- Each real cell was measured once. Rows of test 4 that should be equal
  give the spread: the eight bitmap rows with MCS=0 give 69 to 130 for OUT
  12 T, 43 to 57 for OUT 17 T, 8 to 12 for OUT 20 T, 130 to 156 for IN
  12 T and 15 to 20 for IN 20 T. P1 and P2 differ by up to 110 (IN 20 T:
  733 and 623).
- In openMSX the results move in steps when a value of the model changes
  (last column of the table above), because the CPU and the V9990 share a
  clock and the accesses fall on a fixed grid. So each value is known to
  about 2 T-states at best. For P1/P2 with sprites a slot of 30 T or 36 T
  is clearly worse than 32 T (30 T gives 460 for OUT 12 T, real 719; 36 T
  gives 904 for OUT 17 T, real 488).
- Reads wait more than writes on the real machine in every case but P1/P2
  with sprites (bitmap, MCS=0: IN 12 T is 130 to 156 in all eight rows,
  OUT 12 T is 69 to 130; P1/P2 without sprites: 140 against 71 to 87;
  MCS=1: 214 against 153 to 165). That is more than the spread, but it is
  small and the model ignores it: reads and writes use the same values.

## Not known

- The R800 numbers (test 1) are not reproduced well. On the real machine
  block writes wait even with the display off, and ROM mode and DRAM mode
  differ a lot (P1 write: 1553 and 1105). The model gives a wait of the
  right order but not those details.
- Where the busy part is in the line, and what the V9990 does in it.
- B5 and B6 (not emulated), interlace, and P1/P2 with MCS=1: not measured.
- Why reads wait a little more than writes (see "Accuracy").
- Why MCS=1 waits more.
- Whether other V9990 cartridges connect WAIT. The GFX9000 does. The
  change applies to every V9990 in openMSX.
- Z80 at 3.58 MHz in an MSX2: measured only with the Z80 of the turbo R.
