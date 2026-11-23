# Two CPU writes to VRAM in quick succession: which byte lands where

## Background

An `OUT` to port 98h gives the VDP a byte and a *request*. The VDP serves the request in
one of the access slots of the line. The logic-analyser captures
(`../2026-measurement-analysis.md`, sections 2 and 8.2) give the rule: a request gets the
first slot at least 16 memory cycles after it is registered, and only one request can
wait. A request that arrives while another one still waits is lost: there is one access
instead of two.

The captures show which slot an access gets, but not the data. So: when a second write
comes while the first still waits, which byte is written?

## Test

`vdpvram.asm` with `vdpvram.bas`, by MBilderbeek (pull request 2303). Per trial:

1. wait for the start of the display (VR falls);
2. measure the phase in the line to one Z80 cycle: HR is read once in each of 48 lines,
   each read one Z80 cycle later in its line;
3. after a chosen delay write AAh and 55h to VRAM 7000h and 7001h (00h before) with two
   `OUT`s, the second one 14, 19, 21, 24, 28, 35 or 42 Z80 cycles after the first;
4. read 7000h to 7002h back.

The outcome is counted per *write moment*: the first `OUT`, in Z80 cycles from HR's
falling edge plus a constant. 368 write moments one Z80 cycle (6 VDP cycles) apart, 12
trials each.

Machines: Panasonic FS-A1GT (V9958; its S1990 adds a wait to VDP I/O), Philips NMS 8250
with a V9958, Sony HB-F700D (V9938). Screens: text 80 and 40, SCREEN 1, SCREEN 5 (sprites
on, sprites off, display off), SCREEN 8.

## Results

| outcome | 7000h, 7001h, 7002h | meaning |
|---|---|---|
| 0 | AAh, 55h, 00h | both writes as written |
| 1 | 55h, 00h, 00h | one access, with the second byte |
| 2 | 55h, 55h, 00h | two accesses, both with the second byte |

- From a gap of 24 Z80 cycles on, every trial gives outcome 0 on all three machines.
- At a gap of 14, the write moments that go wrong come in short windows that repeat with
  the slot pattern of the screen mode: every 16 Z80 cycles in the text modes, every 21
  or 22 in SCREEN 1 and in SCREEN 5 with sprites. Where the slots are close together
  (display off, sprites off, SCREEN 8) at most 2 write moments go wrong.
- Within a window, as the first write comes later: outcome 1 for 3 to 5 write moments,
  then outcome 2, then outcome 0 again. Outcome 2 lasts:

  | machine | text modes | SCREEN 1 and 5 |
  |---|---|---|
  | FS-A1GT (V9958) | 3 to 4 write moments | 2 to 3 |
  | NMS 8250 (V9958) | 3 | 2 to 3 |
  | HB-F700D (V9938) | 1 | 1 to 2 |

- At the very end of a window some trials give something else: (00h, 55h, 00h) on the
  FS-A1GT; (00h, 00h, 00h) and (AAh, AAh, 00h) on the HB-F700D, where these take the
  place of the V9958s' later outcome-2 moments; both, and rarely a byte with only some
  of its bits, on the NMS 8250.

## Conclusions

**1. There is one data register, and every write to port 98h loads it.** Certain.
Outcome 1 is the lost second request: one access, as the request rule says. But that
access writes 55h. So the access doesn't write "its" byte, it writes what the data
register holds when it happens, and the second `OUT` loaded that register although its
request was lost. This is the simplest hardware one can think of, and all three machines
show it.

**2. The byte is in the data register before the request is registered.** Certain as to
direction. In outcome 2 the second request is late enough to get its own access, and
still the first access writes 55h: the second byte was there before the first access,
its request only after it.

**3. How long before: not settled.** Outcome 2 lasts about as long as that lead.

- On the two V9958s that is 13 to 25 VDP cycles. A fit of the slot model to all write
  moments (`fit.py --k`) has its minimum at 16 to 20.
- On the V9938 it is one write moment, so about 6 to 11 VDP cycles. That equals what
  the captures (of a V9938) give for the simplest design: the byte is latched when /CSW
  rises, and the request is registered 10.9 cycles after that edge.
- Pull request 2303 uses 18 for both chips, and explains the V9938's shorter outcome 2
  by its requests arriving one Z80 cycle later. That is a choice, not a result. With
  one V9938 machine the tests can't tell the chip from the machine.

**4. Not understood:** the outcomes at the end of a window, in particular (AAh, AAh,
00h) and (00h, 00h, 00h) on the V9938. There the second `OUT` and the first access come
at about the same moment.

## In openMSX

Only conclusion 1 is implemented: when a write's request is lost, the write that is
still waiting stores the new byte (`VDP::scheduleV99x8VramAccess()`).

Checked with two `OUT (C),r` 14 Z80 cycles apart in text 80, at 700 moments spread over
the line: 520 give outcome 0 and 180 outcome 1, about the share of outcome 1 on the real
machines (3 to 5 of every 16 write moments). Before, those 180 left (AAh, 00h, 00h),
which the real machines don't do.

Outcome 2 is not emulated: when the second request is accepted, each access still stores
its own byte. openMSX keeps a copy of the byte per waiting request, which is not how the
chip works. A model with one data register that is loaded a fixed time after the port
write, and accesses that store what it holds, would give outcomes 1 and 2 and needs
conclusion 3 settled first.

## Files

- `vdpvram.asm`, `vdpvram.bas`: the test. `vdpvram2.bas`: SCREEN 5 with sprites and
  R#18 = 08h only. Assemble with sjasmplus, put the `.BIN` and `.BAS` files on a disk and
  `RUN` the `.BAS` file (see `../../vdp-status-race/README.md`).
- `summary.py`: lists the write moments that went wrong, per screen and gap.
- `fit.py`: simulates the slot model of section 8.2 over every write moment, with the
  lead of conclusion 3 as a parameter.
- All files are as they were in pull request 2303; they were not run here.
- Results: https://github.com/MBilderbeek/vdp-measurements, folder
  `vdp-vram-timing/cpu-write-pairs`, one file per machine.
