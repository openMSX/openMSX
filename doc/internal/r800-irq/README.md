# R800: the cost of accepting an interrupt

This is the test program and the measurement behind `CC_IRQ0`, `CC_IRQ1`
and `CC_IRQ2` in `src/cpu/R800.hh`.

Build with pasmo (`pasmo irqtest.asm irqtest.rom`). It is a 16 KB cartridge
ROM for a turbo R; it needs about 90 seconds. One timer count is 3.911 us:
14 T-states of the Z80, 28 cycles of the R800.

## Method

A loop in RAM (C000h) runs a fixed number of iterations and is timed with
the S1990 timer, 32 times, in four ways:

- run A: interrupts disabled;
- run CALL: the loop does `CALL 0038h` once per iteration in the place of
  three NOPs;
- run IM n: interrupts enabled in IM 0, IM 1 or IM 2, with the vertical
  interrupt of the VDP as the source.

Page 0 is main RAM during the runs, and 0038h holds `INC DE` / `RET`. The
handler does not touch the VDP: the loop itself reads the status register
and does `EI` in every iteration, in all the runs, so the VDP access costs
the same everywhere and drops out. DE counts the events (N). D is the time
of the run minus the time of run A, in timer counts. D / N is the cost of
one event: the interrupt entry plus `INC DE` and `RET`, or for the CALL
row `CALL` + `INC DE` + `RET` - 3 `NOP`.

Real machine: a Panasonic FS-A1ST
([photo](https://github.com/araubi/OpenMSX_Ferpect/tree/main/ferpect/measurements/r800-timing),
`irqtest3_fs-a1st.jpg`, kept outside this repository). openMSX:
`-machine Panasonic_FS-A1ST -carta irqtest.rom`. N / D:

| Row | Real | openMSX before | openMSX after |
|-----|------|----------------|---------------|
| Z80 CALL        |  5760 /  8640 |  5760 /  8639 |  5760 /  8639 |
| Z80 IM 1        |   352 /   776 |   351 /   777 |   351 /   777 |
| Z80 IM 2        |   351 /   926 |   352 /   929 |   352 /   929 |
| Z80 IM 0        |   352 /   782 |   349 /   773 |   349 /   773 |
| R800 ROM CALL   | 51200 / 22676 | 51200 / 23050 | 51200 / 23050 |
| R800 ROM IM 1   |   737 /   397 |   388 /   176 |   388 /   208 |
| R800 ROM IM 2   |   742 /   728 |   390 /   234 |   387 /   384 |
| R800 DRAM CALL  | 51200 / 22690 | 51200 / 23049 | 51200 / 23048 |
| R800 DRAM IM 1  |   733 /   394 |   388 /   168 |   385 /   208 |
| R800 DRAM IM 2  |   743 /   728 |   386 /   229 |   388 /   383 |

Cost of one event (D / N, in T-states for the Z80 and in cycles of
7.16 MHz for the R800):

| Row | Real | openMSX before | openMSX after |
|-----|------|----------------|---------------|
| Z80 CALL        | 21.0 | 21.0 | 21.0 |
| Z80 IM 1        | 30.9 | 31.0 | 31.0 |
| Z80 IM 2        | 36.9 | 37.0 | 37.0 |
| Z80 IM 0        | 31.1 | 31.0 | 31.0 |
| R800 ROM CALL   | 12.4 | 12.6 | 12.6 |
| R800 ROM IM 1   | 15.1 | 12.7 | 15.0 |
| R800 ROM IM 2   | 27.5 | 16.8 | 27.8 |
| R800 DRAM CALL  | 12.4 | 12.6 | 12.6 |
| R800 DRAM IM 1  | 15.1 | 12.1 | 15.1 |
| R800 DRAM IM 2  | 27.4 | 16.6 | 27.6 |

The Z80 rows are 13 / 19 / 13 T-states for the entry (IM 1 / IM 2 / IM 0)
after taking off `INC DE` and `RET`, on the real machine and in openMSX;
this checks the method. The R800 takes about 3 cycles more than openMSX
had in IM 1 and about 11 more in IM 2. In openMSX the IM 2 row does not
move one for one with the constant (0 gives 16.6 to 16.9, 9 gives 27.4 to
27.9, 11 gives 28.9), so `CC_IRQ2` has 9 more and `CC_IRQ1` has 3 more.

## Not known

- IM 0 in R800 mode. The second version of the test hung there on the
  real machine, after the IM 2 row of the same block had shown that the
  bus gives FFh; the Z80 passes the same row. The third version (the one
  here) skips it. `CC_IRQ0` gets the 3 cycles of IM 1 without a
  measurement, because on a Z80 IM 0 and IM 1 take the same time.
- On the real machine the R800 rows count about two interrupts per frame
  (N = 737, openMSX 384). Probably the INT line is still low when the
  R800 samples it, two cycles after the status read; the second
  interrupt is a real entry and costs the same, so D / N still holds.
  openMSX does not do this.
- Where the extra cycles go inside the entry sequence.
