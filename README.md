<h1 align="center">esp32sgi</h1>

<p align="center">
  <b>Silicon Graphics' IRIS Indigo on the M5Stack Tab5</b> (under way).<br>
  An SGI workstation from 1991: a 33 MHz MIPS R3000, IRIX 4 and 5, on the esp32emu family's board
  runtime; the Indy later. <a href="../sdlsgi">sdlsgi</a> runs the same machine in an SDL 3 window.
</p>

## Status

Phases 1-3 of [TODO.md](TODO.md) and part of 4: the MIPS CPU (MIPS I with the R3000's TLB and
caches, the R3010 FPU) in `components/mips`; the IP12 board around it in `components/sgi` (the PIC
and its memory banks, INT2 and the 8254, HPC1.5, the serial ports, the clock, the NVRAM, the SCSI
chip with no disks yet). The real boot PROM runs its diagnostics, its menu and its command monitor
on serial port 1, which the screen shows as a terminal; checked on the PC and in sdlsgi, not on the
Tab5 yet. No graphics, disks, network or keyboard yet. [docs/plan.md](docs/plan.md) has the plan,
[docs/hardware.md](docs/hardware.md) the hardware.

## Firmware and software

Neither is included: both are Silicon Graphics' (now HPE's) and have never been released for free
use. The boot PROM is a 256 KB dump of the Indigo's EPROM ([roms/README.md](roms/README.md)); IRIX
4.0.5 and 5.3 ran on the R3000 Indigo (for when SCSI is in).

## Licence

MIT (the code here). The firmware and operating systems it runs have their own owners.
