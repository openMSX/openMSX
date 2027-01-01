# SPDX-License-Identifier: GPL-2.0-or-later
# rundos.tcl: run an MSX-DOS .COM test in openMSX without a disk drive.
# The few BDOS calls the test uses are served from Tcl; the file it writes
# goes to the host.
#   COM=VRAMMD6B.COM OUTCSV=out.csv openmsx -machine Sony_HB-20P -script rundos.tcl
set throttle off
set ::dma 0
set ::f ""
proc bdos {} {
  set c [reg C]; set de [reg DE]
  switch $c {
    22 { set ::f [open $::env(OUTCSV) w]; fconfigure $::f -translation binary; reg A 0 }
    26 { set ::dma $de }
    21 { puts -nonewline $::f [debug read_block memory $::dma 128]; reg A 0 }
    16 { close $::f; reg A 0 }
    11 { reg A 0 }
    12 { reg HL 0x22 }
    9  { set s ""; set a $de; while {[peek $a] != 36} { append s [format %c [peek $a]]; incr a }; puts stderr "DOS: $s" }
  }
}
proc start_com {} {
  debug write ioports 0xA8 0xFF
  set f [open $::env(COM) r]; fconfigure $f -translation binary; set d [read $f]; close $f
  debug write_block memory 0x100 $d
  poke 0x0005 0xC9
  poke 0x001C 0xC9
  poke 0x0024 0xC9
  poke 0xF342 0x01
  debug set_bp 0x0024 {} {set v [debug read ioports 0xA8]; debug write ioports 0xA8 [expr {($v & 0xF3) | (([reg A] & 3) << 2)}]; puts stderr "ENASLT [format %02X [reg A]]"}
  poke16 0x0006 0xDE00
  debug write_block memory 0x38 [binary format c* {0xF5 0xDB 0x99 0xF1 0xFB 0xC9}]
  poke 0x0000 0x76
  debug set_bp 0x0005 {} bdos
  debug set_bp 0x0000 {} {puts stderr "END [machine_info time]"; exit}
  reg SP 0xDE00
  reg PC 0x0100
  puts stderr "started at [machine_info time]"
}
after time 4 start_com
after time 3000 {puts stderr "TIMEOUT"; exit}
