# TODO: SGI MIPS Workstation Emulator

esp32sgi (the Tab5) and sdlsgi (SDL 3), the user's names (2026-12-04).

The project's brief as given (2026-12-04), kept as its to-do list: an item
is ticked once it's built and tested, with a note of how; known
limitations under each phase. The plan, its reasons, dependencies and
risks: [docs/plan.md](docs/plan.md); the hardware:
[docs/hardware.md](docs/hardware.md).

**The user's direction (2026-12-04), after the brief: the MIPS (and SPARC)
emulators are tried on the Tab5 first, then as SDL emulators; faster and
later CPUs come later.** The Indy's R4000 (100-200 MHz, 64-bit) is far
beyond the Tab5 (its 386 reached 43% of a 20 MHz DX-20), so this decides
which SGI machine comes first. **The user's choice: the Indigo R3000
(IP12: a 33 MHz R3000, MIPS I, IRIX 4.0.5-5.3) first**, on the Tab5 and
then here; the Indy (R4000/R4400, MIPS III) after it, on the same MIPS
core grown to MIPS III. The sections below are the brief as written for
the Indy; they apply to the Indigo first.

## Project objective

Develop a cross-platform emulator of classic Silicon Graphics (SGI) workstations, capable of running original SGI firmware and IRIX UNIX.

The emulator should integrate with the existing `sdlemu` SDL3 runtime and run on:

- Raspberry Pi 5 (ARM64)
- Apple Silicon Macs (M-series)
- AMD Ryzen 7 PCs (Windows and Linux)

The initial target should be the **SGI Indy**, followed by the SGI Indigo and Indigo².

The long-term objective is to emulate multiple generations of SGI MIPS workstations.

---

## 1. Repository analysis and integration

- [x] Inspect the existing `sdlemu` repository.
- [x] Read `CLAUDE.md` and relevant architecture documentation.
- [x] Examine existing emulator projects and their integration patterns.
- [x] Identify reusable CPU, memory, storage, graphics and peripheral components. (docs/plan.md: no MIPS core exists; esp32sun's Z8530, esp32pc's 8254 and 8042 bound to their machines)
- [x] Follow the existing portable C and CMake conventions.
- [x] Create a new emulator project, provisionally named `sdlsilicon`.
  (Named by the user, 2026-12-04: **esp32sgi** for the Tab5, first, and **sdlsgi** for SDL.)
- [x] Integrate with the existing SDL3 runtime. (sdlsgi; the Tab5's esp32emu runtime first: esp32sgi)
- [x] Reuse existing setup screen, configuration, logging, console, input and window management.
- [x] Reuse shared disk-image and data-directory management. (the data folder ~/sdlemu/sgi and its roms/; no drives until SCSI)
- [x] Avoid duplicating functionality already implemented in `sdlemu`.

## 2. Initial target: SGI Indy

Research and document the exact hardware configuration of the selected SGI Indy model.

Target hardware:

- MIPS R4000 or R4400 processor, depending on model.
- MIPS III instruction set.
- Configurable RAM.
- SGI-specific system controller.
- Memory management and address translation.
- System interrupts and timers.
- PROM firmware.
- SCSI storage.
- Ethernet controller.
- Graphics subsystem.
- Keyboard and mouse.
- Audio hardware.
- Serial ports.

Distinguish between hardware shared by the Indy family and model-specific variations.

## 3. MIPS CPU emulation

Implement a modular MIPS CPU core.

Initial architecture:
- MIPS III (R4000/R4400).

CPU features (ticked for MIPS I, the R3000A and R3010, 2026-12-05: phase 2 below says how they were
checked; the 64-bit ones wait for the R4000 model):

- [x] 32 general-purpose registers.
- [x] 64-bit register architecture. (2026-12-20, `-DMIPS_III` / `model.mips3`: `r64[32]`, `hi64`, `lo64`, 64-bit `DADD`/`DADDU`/`DSUB`/`DSUBU`/`DADDI`/`DADDIU`, `DSLL`/`DSRL`/`DSRA`/`DSLL32`/`DSRL32`/`DSRA32`/`DSLLV`/`DSRLV`/`DSRAV`, `DMULT`/`DMULTU`/`DDIV`/`DDIVU`, `LD`/`SD`/`LWU`/`LDL`/`LDR`/`SDL`/`SDR`, `LDC1`/`SDC1`, branch-likely, `Tcc` traps, `CACHE`/`SYNC`/`ERET`, R4000 CP0 regs; verified in `mips3_test.c` 15/15)
- [x] HI and LO registers.
- [x] Program counter and branch delay slots.
- [x] Integer arithmetic and logical instructions.
- [x] Load/store instructions.
- [x] Signed and unsigned operations.
- [x] 32-bit and 64-bit execution modes. (2026-12-20, `is_user()` supports R4000 `KSU`/`EXL`/`ERL` alongside R3000A `KUc`)
- [x] Multiply and divide instructions.
- [x] Exception and interrupt handling.
- [x] Privileged instructions.
- [x] CP0 system control registers.
- [x] TLB implementation.
- [x] Address translation.
- [x] FPU and floating-point registers.
- [x] Floating-point exceptions.
- [x] Cache-control instructions and relevant architectural behavior. (the R3000's: isolation and swapping; MIPS III's CACHE instruction later)

Implement instruction-level tests and validate against known MIPS III behavior.

Keep the CPU independent of the SGI machine implementation.

## 4. Memory and system architecture

Ticked for the IP12 (2026-12-05; phase 3 below says how they were checked):

- [x] Implement physical memory management. (the PIC's banks, as MEMCFG places them)
- [x] Implement virtual address translation. (the R3000A's segments and TLB: phase 2)
- [x] Implement MIPS TLB. (phase 2)
- [x] Implement exception handling. (phase 2; the bus errors the machine raises: DBE/IBE on reads, the PIC's Int5 on writes)
- [x] Implement memory protection. (the TLB's V/D bits and kernel/user mode: phase 2)
- [x] Implement memory-mapped hardware devices. (the PIC, INT2, HPC1.5, its PBUS devices)
- [x] Implement interrupt controller. (INT2's local 0 and 1, the timers, the PIC's bus error: the CPU's six lines)
- [x] Implement system timers. (the 8254: counter 2 at 1 MHz clocking 0 and 1)
- [x] Implement PROM memory mapping. (0x1FC00000, the reset vector's kseg1 alias)
- [x] Implement system configuration registers. (the PIC's CPU control, mode, system ID; the board revision)

Research the SGI Indy system architecture rather than assuming generic MIPS hardware.

## 5. PROM and boot process

- [x] Implement the necessary hardware for PROM execution. (the IP12: phase 3 and 4 below)
- [x] Support original SGI PROM firmware. (4.0.1 Rev C, Jul 9 1992: to its command monitor)
- [x] Implement firmware console output. (serial port 1: SCC 1's channel B)
- [x] Implement PROM environment variables. (the 93CS56 NVRAM: setenv kept across runs, the PROM's checksum)
- [x] Implement boot-device selection. (the PROM's `boot -f dksc(c,id,part)file`, its menu's Install System Software: phase 5)
- [x] Implement booting from SCSI disk images. (sash from a CD's and a disk's volume header; IRIX's miniroot: phase 5)
- [x] Support firmware diagnostics where practical. (the PROM's power-on diagnostics run; what they report: phase 4 below)

Document how to obtain legally usable firmware. Do not distribute copyrighted ROM images.

## 6. Storage

Implement SCSI storage support sufficient for IRIX installation and operation.

Ticked for the IP12 (2026-12-05; phase 5 below says how they were checked):

- [x] SCSI controller emulation. (the WD33C93A as an initiator, HPC1.5's SCSI DMA)
- [x] SCSI disk identification. (esp32emu's SCSI targets: INQUIRY as SGI's drives, sgi_drives.c)
- [x] Basic SCSI command implementation. (esp32emu's components/scsi)
- [x] Raw disk-image support. (read and written in place: sgi_storage.c)
- [x] Disk geometry and capacity handling. (the ST1480N's and ST11200N's in the mode pages; fx labels them)
- [x] Bootable disk support. (fx's label, sash in the volume header)
- [x] CD-ROM image support. (512-byte blocks, as the Indigo's drives were jumpered)
- [x] Removable media support where practical. (the floppy: a TEAC removable drive, IRIX 5.3's smfd reads a 1.44 MB image; the CD-ROM's disc changes with UNIT ATTENTION)

## 7. Graphics subsystem

SGI graphics hardware is one of the most important parts of this project.

Initially target the SGI Indy graphics architecture.

- [ ] Research Indy framebuffer and graphics hardware.
- [ ] Implement framebuffer memory mapping.
- [ ] Implement display modes and pixel formats.
- [ ] Implement framebuffer refresh.
- [ ] Integrate with SDL3.
- [ ] Implement keyboard input.
- [ ] Implement mouse input.
- [ ] Support basic 2D graphics operations.
- [ ] Investigate accelerated graphics and geometry processing.
- [ ] Research SGI graphics hardware and its relationship with OpenGL.

Keep the graphics implementation independent of SDL3.

Do not claim full SGI graphics hardware compatibility until verified.

## 8. Audio

- [ ] Research SGI Indy audio hardware. (the Indigo's done: docs/dsp-irix-2026-12-07.md)
- [x] Implement audio device registers. (the Indigo's DSP56001 and HPC1.5's DSP interface, 2026-12-07)
- [x] Implement basic audio playback. (its SSI's words as stereo samples)
- [x] Integrate audio output with the existing `sdlemu` audio system. (sdlsgi; the Tab5's built, not run)
- [x] Test audio with original IRIX software. (IRIX 5.3's sfplay, the PROM's chime: docs/hardware.md)

## 9. Networking

- [x] Implement Ethernet controller emulation. (the IP12's Seeq 8003, 2026-12-07)
- [ ] Implement MAC addressing.
- [ ] Implement packet transmission and reception.
- [x] Investigate host networking integration. (usernet, a NAT in user mode)
- [ ] Support TAP networking where practical.
- [x] Test TCP/IP networking under IRIX. (IRIX 5.3, 2026-12-07)

Networking should not be required for the initial firmware boot milestone.

## 10. Operating system support

Prioritize original SGI operating systems.

- [x] Boot SGI PROM. (the Indigo's 4.0.1 PROMs to their command monitor, diagnostics and chime: phase 4; the Indy's comes with its machine)
- [x] Boot IRIX from a disk image. (IRIX 5.3 on the IP12, 16 MB, to its login prompt: phase 5; to xdm's login on the Tab5 in ~176 s from Start, 2026-12-10)
- [x] Support IRIX installation. (IRIX 5.3 from its CD onto a blank disk: docs/irix-install.md)
- [ ] Test IRIX 5.x. (5.3 boots, logs in, runs its X desktop and the demos, reads a floppy, plays sound with sfplay, and on the host talks TCP/IP; not yet: apanel, recording, the network on the Tab5, a wider run of its tools)
- [ ] Test IRIX 6.x.
- [x] Test X Window System. (IRIX 5.3's X server on LG1: xdm's login, 4Dwm, GL's demos (buttonfly, electropaint): docs/hardware.md; the host and the Tab5)
- [ ] Test desktop environment and standard utilities. (the Toolchest, the Icon Catalog and the Console used on the Tab5; the standard tools not tried one by one)
- [x] Test networking. (IRIX 5.3 on the host's usernet, 2026-12-07: ping, DNS, HTTP, telnet both ways; not on the Tab5 yet: usernet over lwIP)
- [ ] Test audio and multimedia applications. (sfplay in real time on the Tab5 and the host, the PROM's chime; apanel, recording, the movie players not tried)

Investigate compatibility between specific IRIX releases and Indy hardware.

## 11. Development and debugging infrastructure

- [x] CPU instruction tracing. (sgi_host's SGI_TRACE, SGI_TRACE_AT, SGI_RING)
- [x] Register inspection. (sgi_host's state at the end or at SGI_STOP)
- [ ] Memory inspection.
- [ ] TLB inspection.
- [x] Exception tracing. (SGI_EXC)
- [ ] Interrupt tracing.
- [x] Device logging. (SGI_IO's accesses; every absent device's first access logged)
- [x] PROM debugging. (SGI_STOP, the ring)
- [ ] Disk activity logging.
- [x] Automated CPU tests. (components/mips/test)
- [x] Machine-level integration tests. (components/sgi/test: test PROMs, the real PROM's run)

## 12. Performance and portability

Optimize for:

- Raspberry Pi 5 ARM64.
- Apple Silicon M-series.
- AMD Ryzen 7 x86-64.

Start with an instruction interpreter.

Consider dynamic recompilation or JIT compilation only after functional correctness is established.

Keep all machine emulation code portable C.

## 13. Development phases

### Phase 1 — Foundation
- [x] Repository analysis.
- [x] Project structure.
- [x] SDL3 runtime integration.
- [x] Machine lifecycle.
- [x] Configuration and logging.

Done 2026-12-04 for the IRIS Indigo R3000 (IP12): esp32sgi (the Tab5,
ESP-IDF, the PROM from its `prom_ip12` partition) and sdlsgi (sdlemu,
the PROM from `~/sdlemu/sgi/roms` by name or by size and text), both
building `components/sgi`: the model, the PROM put in the CPU's byte order
(either byte order recognised by its "SGI Version" text) and named by
MAME's dumps' CRC-32s; settings (Model: Indigo R3000; Memory: 16 MB on the
Tab5, 16-96 MB in sdlsgi), status rows, the message that the CPU comes
next. Checked: `components/sgi/test` (the byte order both ways and both
alignments, refusals); esp32sgi built for the Tab5 (not flashed: it only
shows that message, and the board runs esp32sun); sdlsgi headless on the
Linux PC (the setup screen, no PROM, a synthetic byte-swapped one) and
built on the Pi 5. No real PROM dump here yet (not downloaded: the user's
call). In sdlemu's build matrix since 2026-12-05, its macOS job too; sdlsgi's
smoke test passed on the Mac (2026-12-19).

### Phase 2 — MIPS CPU
For the IP12 first (2026-12-05): MIPS I, the R3000A's CP0, the R3010
(`components/mips`, docs/plan.md "The CPU"); the Indy's MIPS III later.
Checked by `make -C components/mips/test test`: programs.py (1569 checks
of LLVM-assembled programs, results worked out from the IDT manuals),
roundtrip.py (20000 words through the disassembler and LLVM's assembler),
diff.py (20000 random integer instructions and 5000 R3010 operations
against Unicorn's MIPS32, an oracle only), all passing; twelve planted
bugs each caught (docs/plan.md). Built for the Tab5 (not flashed: the CPU
isn't wired into the machine yet).
- [ ] MIPS III interpreter. (MIPS I's done: the R3000's; MIPS III for the Indy)
- [x] Register architecture. (32 32-bit registers, HI/LO; 64-bit is the R4000 model's)
- [x] Instruction decoder. (MIPS I complete; RI only where [R3051] §5 says)
- [x] Branch delay slots. (and the load delay: the slot, its own write, LWL/LWR, MFC0/MFC1/CFC1, faults and interrupts in it)
- [x] Exceptions. (all thirteen codes, EPC/BD/BadVAddr/Context/EntryHi, the KU/IE stack, RFE, UTLB vs general vectors, BEV, reset)
- [x] TLB. (64 entries, TLBR/TLBWI/TLBWR/TLBP, Random 63-8, G/ASID/N/D/V, shutdown; a UTLB refill handler run)
- [x] FPU. (the R3010: single/double, FCR0/FCR31, rounding modes, UnImp for what it leaves to the kernel, its interrupt)
- [x] CPU tests.
- [x] Caches. (not in the brief: tag/valid/data per word, write-through, block refill, isolation and swapping; the IDT manual's size_cache and flush_cache give the hardware's answers)

Left in phase 2:
- Speed on the Tab5: the interpreter measured there (phase 3 runs it);
  the translating core is phase 7's.
- The R3010 on the P4 itself: libgcc's soft-float doubles under the F
  extension's rounding mode, not run on the board yet.
- Not modelled: RE (reverse endianness in user mode), little-endian
  configurations, the Store Partial reset option off, an FP load's delay
  (the next instruction using it is invalid [R30xx] ch. 8; written at
  once), exception entry's clocks, a MULT/DIV started while one runs.
- The IP12's choices for the model (phase 3): the refill block sizes
  (the PIC's MODE register), FCR0's revision, which input the FPU drives
  (Int0), what drives CpCond0.

### Phase 3 — Indy machine
For the IP12 first (2026-12-05): `components/sgi/ip12.c` and its chips
(docs/plan.md "The IP12", docs/hardware.md for every fact and decision).
Checked by `make -C components/sgi/test test`: machine_test's test PROMs
(LLVM-assembled, run as the boot PROM: t_mem 23 checks, t_pic 18, t_int2
15, t_timer 10), chips_test (91 checks of the 8254, DP8573A, 93CS56 and
WD33C93A against their data sheets), and the real PROM's run when
roms/ip12prom.bin is there; six planted bugs each caught (docs/plan.md).
- [x] RAM. (the PIC's four banks by MEMCFG, a bank's SIMMs mirrored through a larger window, an empty bank reading the bus's last word: what the PROM's sizing needs; it finds 16 MB, hinv says so)
- [x] System controller. (the PIC: CPU control, mode, system ID, MEMCFG, the parity/bus error registers, SYSRESET; the board revision)
- [x] Interrupts. (INT2: local 0 and 1 with their masks, the map registers; the CPU's Int1-Int5; a write nothing answers raising the PIC's Int5)
- [x] Timers. (the 8254, all six modes: counter 2 at 1 MHz clocking 0 and 1, their OUT latched as Int3/Int4 until the timer clear; the PROM measures the CPU's 33 MHz with it)
- [x] Memory map. (absent hardware a bus error and logged once; an empty graphics slot and the absent third SCC answer without one, as the PROM needs: docs/hardware.md)
- [x] PROM mapping.

Left in phase 3: the PIC's watchdog (its period isn't known: logged, never
fires); parity errors (memory never fails); the bus timing (wait states are
estimates); VME, GIO cards, graphics answer as absent.

### Phase 4 — Firmware
Under way (2026-12-05). The PROM on the host (`components/sgi/host`'s
sgi_host) and in sdlsgi (headless): its power-on diagnostics, the System
Maintenance Menu and the command monitor on serial port 1 (hinv: "IP12 33
MHz, with FPU", 16 MB, the caches and their refill sizes; printenv,
setenv kept in the NVRAM, eaddr, version). **On the Tab5** (2026-12-05,
flashed and checked): the same diagnostics, menu and monitor on the
screen's terminal (`hinv` through the console's `T`), "Diagnostics failed"
23.6 s after Start. 67-80% of real time in the PROM's uncached code, 1.6-2.0
million instructions a second (the uncached fetches' wait states, our
estimate, set the real machine's rate there: ~2.4 M a second); the machine
(3 KB) and the CPU's caches (128 KB) in internal RAM, `mips.c`, `ip12.c` and
`pit8254.c` too (`linker.lf`: esp32sun's lesson, code from PSRAM losing its
cache lines to the emulated RAM's). Cached code (IRIX) will need ~25 M a
second: the interpreter's real test comes with it.
- [x] PROM execution. (all three of MAME's Indigo dumps to their command monitor: 4.0.1 Rev C Jul 9 1992, Rev D Mar 24 1992, Rev C Feb 14 1992)
- [x] Serial console. (the Z85C30s: esp32emu's z8530; serial port 1 is SCC 1's channel B, 9600 baud from RTxC's 3.6864 MHz; on the Tab5 and in sdlsgi the screen is a terminal on it)
- [x] Firmware diagnostics. (all pass since 2026-12-05 with a disk: the DUARTs as ESCCs, the keyboard answering, LG1's graphics diagnostic; the PROM then starts the system by itself)
- [x] Boot selection. (phase 5)

What the PROM printed before the keyboard and the ESCCs (2026-12-05, the
console on serial port 1):

    Running power-on diagnostics...
    SCSI device/cable diagnostic               *FAILED*     (no drives;
            Check or replace:  Disk, Floppy, CDROM, or SCSI Cable  passes
    Keyboard/Mouse diagnostic                  *FAILED*      with a disk)
            Check or replace:  CPU board
    Diagnostics failed.
    [Press any key to continue.]
    System Maintenance Menu ... Option?

Left in phase 4:
- The DSP56001 (its SRAM is memory; the PROM finds no audio processor).
  Done 2026-12-07: phase 6's Audio.
- The DP8573A's interrupt output (where INTR goes on the IP12 isn't known).

### Phase 5 — Storage and IRIX
Under way (2026-12-05, the user's request: "floppy disk and SCSI support
next, creation of blank hard disk images, and then installation of the
appropriate OS"). The WD33C93A as an initiator on esp32emu's SCSI targets
(`components/scsi`, shared with esp32sun), HPC1.5's SCSI DMA chains, the
drives SGI fitted (sgi_drives.c), the drives on images in both hosts
(sgi_storage.c: the Tab5's SD card `sgi/`, sdlsgi's `~/sdlemu/sgi`, blank
disks the size of SGI's ST11200N and ST1480N), the Seeq 8003 (a segment
with no other station) and the parallel port's latches IRIX touches.
Checked: chips_test (the WD33C93A on a real target: Select-And-Transfer
with DMA, a channel stopping and resuming, a short data phase resumed at
0x46, polled I/O, Transfer Info in every phase, the PROM's SDTR), t_scsi
(HPC1.5's chain of two descriptors, INT2, a write), six planted bugs each
caught; the PROM's SCSI diagnostic passes with a disk, hinv lists the
disk, the floppy drive and the CD-ROM (host, sdlsgi headless); sash and fx
from IRIX 5.3's CD, fx labels a blank disk, Install System Software boots
the miniroot, inst installs the default selections, and IRIX 5.3 boots
from the disk to its login prompt in 16 MB: uname, hinv, df, a floppy
image read through smfd, a clean shutdown (docs/irix-install.md,
tools/irix_install.py; the image in ~/Development/sgi-dl/2026-12-05/
installed/, not in git). **On the Tab5** (2026-12-05): the image uploaded
to the SD card's `sgi/` (1.05 GB in 13 min over WiFi), in Disk 1; the
PROM's SCSI diagnostic passes, Start System, IRIX 5.3 to `IRIS login:`
~10 min later, root's login, `uname -a` (IRIX IRIS 5.3 11091810 IP12
mips), `df -k` (960914 KB, 708631 available), the web page's free space
(as df) and "IRIX: 8644 KB of 16384 KB free", `halt`: "Okay to power off".
At 5-7% of real time with the CPU's caches in PSRAM; the I- and D-cache
apart since (two 64 KB blocks find internal RAM where one of 128 KB
doesn't): its speed under IRIX being measured. Three board faults found
on the way (CLAUDE.md's lessons): the insert's /unix lookup overflowing
the console's stack, the emulation task never made (internal RAM gone),
the presenter drawing through PSRAM (the machine at 3%).
- [x] SCSI controller.
- [x] Disk images.
- [x] CD-ROM images.
- [x] IRIX boot. (5.3)
- [x] IRIX installation. (5.3, 16 MB: inst's skip_rqs)

Left in phase 5:
- The floppy: SGI's were TEAC drives behind a SCSI bridge (the FRU list's
  FD-235HS; the standalone's and kernels' device table says "TEAC"); with
  vendor "TEAC" IRIX 5.3's smfd takes ours as a 720K/1.44M floppy and
  reads it. Its product string ("FC-1 HF 07") is ours; writing and
  formatting (mkfp) not tried; 720 KB images not tried.
- (Done 2026-12-05: the PROM's diagnostics pass with the keyboard and the
  ESCCs, and it starts the system by itself.)
- IRIX's first boots on the host reconfigure the kernel while sgi_host's
  clock starts at the same time each run (SGI_TIME=now avoids it).
- One install in six ended in a TLB shutdown (two entries for one
  address); not reproduced, the cause not found: docs/irix-install.md
  "Open". sgi_host reports the entries when it happens.
- inst's rqs (requickstart) at quit stalled at 24% (libInventor) with 16
  and 32 MB; skip_rqs avoids it. Slow or stuck: not settled.
- ATN: the WD33C93A drives esp32emu's targets' ATN line
  (scsi_attention(), since 2026-12-05); a target never asserts REQ for a
  message out on its own (Assert ATN mid-transfer isn't seen until the
  next phase change).
- Disconnection and reselection (esp32emu's targets never disconnect),
  synchronous transfers (the register kept, transfers asynchronous),
  target mode.
- The SCSI timing: the bus at 4 MB/s, the drives' seek and rotation not
  counted (the targets' busy_us is there).

The web page (2026-12-05, the user's request): each drive's free space
(esp32emu's diskspace: a disk's or CD's EFS partitions, a floppy's FAT;
counted at insert and a second after a drive's writes stop: the installed
disk's 708584 KB free of 960914 KB equals IRIX's df at the same moment,
the CD's 10201 of 478080 KB too) and a Free RAM row (IRIX's freemem of
physmem, from Disk 1's /unix symbols, once the running kernel's first
instructions match that /unix; sdlsgi headless: "24076 KB of 32768 KB").

### Phase 6 — Graphics and peripherals
Under way (2026-12-05, the user's request: "the sun framebuffer, keyboard
and mouse, then sgi"). The IP12's DUARTs as Z85130 ESCCs (`escc.c`: WR7',
the transmit FIFO, local loopback over esp32emu's Z8530), the keyboard and
mouse from IRIX's keyboard(7) and mouse(7) (`sgikbd.c`), LG1 (`lg1.c`:
REX's registers and drawing engine, the VC1, the Bt479), the glues'
Graphics row, the keys to what's shown, the mouse and touchpad.
Checked: chips_test (the ESCC, keyboard, mouse and LG1: 120 checks,
nineteen planted bugs each caught), machine_test (the PROM's DUART test,
its graphics diagnostic, its graphics console taking keys), the PROM on
the host and in sdlsgi: its diagnostics, menu and command monitor drawn
on LG1 (hinv: Graphics: LG1) and typed on the Indigo's keyboard; IRIX
5.3's miniroot finds "Graphics board: LG1"; IRIX boots with the keyboard
attached (the ESCC FIFO's first version lost characters: fixed). The Tab5
build compiles (not flashed).
Then IRIX's own graphics (2026-12-05): its graphics subsystems installed
on a copy of the disk (docs/irix-install.md), IRIX's textport on LG1, xdm's
login screen, root logged in on the Indigo's keyboard, the Indigo Magic
desktop (Toolchest, Icon Catalog, desktop icons, a Console window running
hinv), the mouse moving the red pointer (the VC1's cursor), 4Dwm's menus
in the pop-up planes: on the host and in sdlsgi (screenshots in the
session's scratch folder). REX as IRIX's kernel driver and X server use it,
read from their code (docs/hardware.md). And the TLB shutdown of the
install's "Open" found: IRIX makes identical duplicate entries.
Fixed 2026-12-06: the icon views' background and the boxes behind their
labels (REX's copies right to left, XSTART past XEND: the X server's tile
fills double their tile that way; they drew nothing), and the pointer
moving on the screen only when something else was drawn (the cursor wasn't
in the picture's signature, by which the runtimes redraw).
- [x] Framebuffer. (LG1: the PROM's console, IRIX's textport, the X server and 4Dwm: docs/hardware.md)
- [x] Keyboard and mouse. (the keyboard checked by the PROM and IRIX, X's login; the mouse by X's pointer and menus)

Left in phase 6 (graphics):
- The icon views' colours (their 3-3-2 palette segment, the beige dither
  of their background) not checked against a real Indigo.
- Not emulated: LSADVLAST, the antialiased opcodes' weights (drawn
  plainly), REX revision 0/1's bit 16, the Bt479's window mode, the VC1's
  video timing (60 Hz assumed), the odd XMAP bank's own entries (one table
  for every pixel). Each logs once when software uses it. Looked at
  2026-12-07 (docs/hardware.md, "What was left of REX, the XMAPs and the
  VC1"): INITFRAC is GL's subpixel() off, now emulated (a line's start at
  AUX1's fraction: only sloped lines move; bongo's, buttonfly's, clock's
  and gr_osview's pictures unchanged to the pixel); COLORCOMP emulated
  from REX3's specification (chips_test only: no command seen with it);
  nothing on the image issues the antialiased opcodes (clock's polysmooth
  draws plain shaded spans on LG1); the odd XMAP gets the even one's values
  from the X server and nothing from the kernel; the PROM and the kernel
  write the VC1's timing once, the same each time. clock runs (its hands
  in thin dithered spans: not compared with a real Indigo).
- Fast spans (2026-12-07): electropaint's full-screen frames went through
  pixel_put() 1.4 billion times in a run (gprof: LG1's drawing ~37% of
  the PC's time, the interpreter the rest); spans in the colour planes
  (double-buffered nibbles too) with no masks but a GL window's
  rectangle, no compare, SOURCE, every plane, no patterns now go straight
  into their rows (`fast_span()`): the same pixels to the byte (bongo,
  buttonfly, clock, gr_osview and electropaint against the old code's
  pictures and LG1 memory), sgi_host's electropaint run 81 s -> 55 s,
  sdlsgi on the Pi 5 from 78-80% of real time to 100%.
- GL (2026-12-06, the user's request: "lines, shading and GL clipping"):
  buttonfly draws as it should (its bevelled buttons, stroke lettering,
  the flight to a submenu, double-buffered and swapped) and stays clipped
  when the Notifier is raised over it (only its visible strip animates).
  Lines, the stipple, shading, RGB mode, XYWIN, the screen masks and clip
  IDs, double buffers and their display, from IRIX's sys/lg1hw.h, libgl,
  lg1.so and lg1.a (docs/hardware.md). Electropaint (/usr/demos/bin/ep,
  from buttonfly's Unix Command Shell) runs full screen in dithered RGB
  (its tiles flat, their outlines the olive GL asks for); bongo shades its
  tumbling solids in RGB (SHADE, RGBMODECMD, DITHER: smooth gradients in
  its borderless 4-bit window, DID mode 0x034F). Not seen in use yet, so
  checked by chips_test only: the clip ID planes (the X server chose
  rectangles when buttonfly was overlapped), masks 3 and 4. INITFRAC:
  emulated since 2026-12-07 (below). The demos installed are few
  (buttonfly, electropaint, bongo, the colour tools, gr_osview); the rest
  of the demos subsystems aren't on the image.
- Fixed 2026-12-06: the PIC's graphics DMA (IRIX's Lg1PixelDma(): the
  desktop's backdrop, then the mouse: the X server stuck after the kernel's
  DMA timed out), the retrace latch's polarity (INT2 config bit 3).
- On the Tab5 (2026-12-06, flashed, the LG1 image uploaded to the card's
  `sgi/` in 13 min): the PROM's graphics console, IRIX's textport (10 min
  after Start), xdm's login (20 min), demos logged in through the
  console's `T`: the desktop and buttonfly within 5 min, its flight to the
  submenu after a click (`M`), the same pictures as the host's. 3-7% of
  real time (core 1 at 100%, 1.8 million instructions a second); IRIX's
  freemem 1.3 MB of 16 MB at the desktop. Pictures taken mid-animation came
  out torn: partly the console's `lcd`, which streams the live panel over
  ~3 s (the console's `H` now holds the machine for a still), partly the
  presenter's passes, which read LG1 live while GL's swap (in the retrace
  handler, right after the presenter is woken) landed inside them. Since
  2026-12-06 the presenter shows a copy taken at each retrace
  (lg1_frames(): 3 MB of PSRAM, 5 MB left; the speed the same, 5-7%):
  buttonfly's flight, held and photographed, clean either way, as the
  hold settles the board; that a pass shows one retrace is the tests'
  (chips_test), not seen on the panel by a camera.
- [ ] Audio. The keyboard's beeps and clicks sound (2026-12-07:
  `sgikbd_sound()` in sdlsgi and on the Tab5, built, not tried on the
  board). The DSP56001 runs (2026-12-07: esp32emu's dsp56k behind HPC1.5's
  DSP interface, docs/hardware.md "The DSP56001"): the PROM finds it and
  plays its chime, IRIX 5.3 loads hdsp.lod at boot and sfplay's samples
  come out bit for bit (sgi_host's SGI_WAV), sdlsgi plays them (48 kHz
  stereo, the beeper added). Open:
  - the Tab5 (2026-12-08, flashed and profiled; docs/hardware.md "The
    DSP56001"): the PROM finds it (hinv), IRIX's chkdev made /dev/hdsp
    there too and hdsp.lod loads at boot (dsploader by hand: status 0).
    It cost half the machine at IRIX's idle (48-50% of real time instead
    of 100%), hdsp.lod's COUNTER wait turning after every SSI word; with
    that wait skipped (`dsp56k_idle_until()`), the arbitration kept per
    IPR and a fast interrupt in one step: 73-82%. Its code stays in flash
    (internal RAM: no difference, 20 KB less DMA RAM). Its faster
    interpreter (the same day, the user's choice over a setup row; esp32emu's
    dsp56k: decoded forms, the run's short way, a short path for
    interrupts; the console's `D` measures it): IRIX's idle with hdsp.lod
    93-102% of real time, `sfplay /usr/lib/tour/movies/newaudio.aifc`
    (5.5 s, 22.05 kHz stereo) with the machine at 73-80% while it plays.
    Playback in real time (the user's request, 2026-12-08; docs/hardware.md
    "The DSP56001", "Playing sound in real time"): the DSP on core 0
    (`ip12.h`'s `dsp_wake`), more of hdsp.lod's words by their own code,
    the 8254's divisions in 32 bits, and the emulation 300 ms further ahead
    of the speaker: a 16-file sfplay on the board played its last 90 s
    without a gap (the console's status line: `sound gaps`), the first
    after a boot ~0.6 s of short gaps in 85 s. Open:
    - sfplay's start: ~10 s at 40-45% of real time (the MIPS's: translated
      code, the interpreter, the TLB; ~60% of core 1), silence meanwhile.
      2026-12-09: a single play's start keeps the machine busy for
      3.2-4.4 s, the speaker's made-up sound 507-744 ms a play (six real
      plays with the 300 ms lead; the "~1 s, 1.5-1.9 M instructions"
      first written here was IRIX echoing a typed command whose Return
      never came: docs/jit-design-2026-12-06.md's correction); its
      translator had flushed everything about
      once a play (IRIX's working set over its 8,192 blocks) and left the
      interrupt levels and the UTLB refill to the interpreter (COP0): room
      for 16,384 blocks of ~150 bytes, COP0 translated in kernel code
      (docs/jit-design-2026-12-06.md "Room for IRIX's working set"): the
      four plays' gaps 289/156/111/121 ms -> 156/22/22/32 ms, the login
      261 -> 215 s after Start. Left: the dispatcher's turns (JR and
      exceptions 51%, fixed exits not linkable 25%, the chain's 64 clocks
      11%);
    - sound comes ~1/3 s after the machine makes it (the lead); the
      keyboard's beeps and clicks no longer (2026-12-08: sounded as the
      speaker's task takes the sound, main.c's `sgi_audio_render()`; not
      heard, the speaker muted);
    - during playback core 0 is mostly the DSP: ~12% idle on 2026-12-08,
      19% since its translator takes hdsp.lod's code and its DMA handler
      (2026-12-09, a 16-file sfplay, five profiles of core 0); core 1
      waits for it in `dsp_join()` a good part of the time (~65% then):
      the DSP's speed is the margin (the lead covers the bursts; the DSP
      translator's next steps: the hdsp.lod item below);
    - the PROM's chime: ~5.1 M DSP instructions a second of machine time
      for its 1.8 s (sgi_host's SGI_DSPLOG), ~3.4 times what core 0 ran,
      the MIPS meanwhile in the PROM's uncached code at ~60%, a third of
      its instructions a countdown loop (`bgtz a0,self; addiu a0,a0,-1`):
      62% of 60 Hz on the board. Since the DSP's translator (esp32emu's
      dsp56k_jit.c, 2026-12-08, the user's request) and the countdown
      skip (mips_wait.c) its main part runs at ~90% (the speaker filling
      7-10%, the console's `i` polled every 0.45 s); its first ~0.9 s
      still stutters: the PROM draws its screen meanwhile and LG1's
      per-pixel path (`rex_go`, `pixel_put`, `colour_at`, the frames'
      copies) takes core 1 whole while the DSP waits. 2026-12-09
      (docs/hardware.md "The chime's start"): the pop-up planes' fills
      fast, the SSI's words inside the DSP's runs, its blocks chained, the
      DO loop's end in blocks, spans' lengths worked out, the pop-up planes
      a word at a time, the frames' copies by plane: its main part plays
      without a gap, the start's gaps 690-920 -> 240-390 ms, over at 2.4 s
      instead of 2.7-3.0. Left: ~0.6 s after the reset where the PROM's
      work and the chime's DSP share the time (core 1 waiting ~37%). Next:
      more of the DSP (flags only where read, registers kept in RISC-V's);
      not heard yet (muted);
    - IRIX's own DSP code (hdsp.lod) runs mostly from external P: ($D000-
      $EFFF). Since 2026-12-09 the translator takes it too (esp32emu's
      `dsp56k_code_memory()`: ip12.c names the SRAM and reports the CPU's
      and the DMA's writes; a word hdsp.lod keeps patching, the target of
      its DMA handler's JMP, is left out of blocks; docs/hardware.md "The
      DSP56001", "hdsp.lod's own code translated"): sgi_host 15% -> 70% of
      its instructions in blocks while playing, the samples and both
      processors the same with and without the translator; on the Tab5
      during a 16-file sfplay core 0 idle only 9% -> 16% (the interpreter
      33.7% -> 8.7% of it, but short blocks: the dispatcher 6.7%, words
      handed to the core 7.3%), the playback ~100% with no gaps after its
      start either way. Also: a DMA's start ends the DSP's run exactly at
      the DMA's end now (`dsp56k_end_run_at()`). The DMA interrupt
      handler's register save and restore translated too (MOVEC of M0-M7,
      L:/X: at addresses with the BCR's wait states: words handed to the
      core 1.44 M -> 0.60 M in sgi_host's three plays; the Tab5's `jit_one`
      7.3% -> 3.4% of core 0). Next: HPC1.5's registers (Y:$FFE0-$FFEC,
      every word still handed over: a call to the bus from the block
      instead of the core's whole word), blocks across hdsp.lod's
      JSR/RTS/JSET (its blocks ~6 instructions: the dispatcher 6.6% of
      core 0), the SSI's fast interrupts (two words, 96,000 a second, not
      in blocks);
    - a play's start, both cores (2026-12-09, the Tab5, `sfplay` starts
      profiled from 0.4 s after the command; of core 0's three, two were
      plays: the correction below): core 0 idle 47%, the DSP's interrupt
      path (`interrupts`, `arbitrate`: the SSI's fast interrupts word by
      word) ~12%, its interpreter and dispatcher ~7%, its blocks ~7%; core
      1 waiting for the DSP 17% (`dsp_join`). The console's `J` now counts
      the CPU's waits for a posted run (at the periodic sync and at its
      accesses to the DSP, with their spins). Tried: letting the periodic
      sync leave a run going for up to 3 ms; not kept (its polled plays
      were typing, below; the timeline shows the handover isn't what a
      play's start waits on). Core 0 over three more play starts: idle
      58%, the DSP's functions ~10%. In steady playback (a 16-file
      sfplay, three samples): core 0 idle 22%, the SSI's frame path ~18-20%
      (each frame two fast interrupts, SSI receive P:$000C `MOVEP
      X:<<$FFEF,X:(R7)+`, transmit P:$0010 `MOVEP Y:(R3),X:<<$FFEF`, run word
      by word by the core with three arbitrations: sgi_host from audio's
      start 956 k of each in ~16 s, `interrupts()` 1.40 M calls of which
      865 k only passed the idle wait to the next frame), translated code
      ~15%, the dispatcher and interpreter ~11%. So the fast interrupts in
      blocks would buy core 0 headroom in playback (no gaps there now),
      not shorter play starts; the chime (the DSP's busiest, SSISR polled,
      no interrupts) needs the blocks' own code faster. A timeline of the
      handover (a measurement build: each post, run and wait with its
      microsecond, three play starts from 0.3 s after the command, 3.5 s
      each): a posted run starts 2 us after its post (no wake-up cost), 1
      ms of the DSP takes core 0 ~570 us; by 100 ms the play's start is
      ~0.5 s at 0.2-0.65 of real time, then ~0.6 s at 0.05-0.1 (IRIX busy,
      the MIPS flat out at ~2.5 M instructions a second, core 1 not
      waiting for the DSP: ~45 ms of machine time), then a catch-up at
      1.0-1.5 that the DSP limits (core 0 90-95% in it, core 1 waiting
      60-80%). The made-up sound is mostly the MIPS's burst outrunning the
      300 ms lead; the catch-up the DSP limits starts below real time and
      adds ~20% of it (2026-12-10, profiled by phase on both cores: core 0
      4-16% idle there; docs/jit-design-2026-12-06.md, "A play's start by
      phase"). A longer lead doesn't help: 300, 400, 500 and 600 ms in one
      boot (a console knob in a measurement build, six real plays each,
      interleaved) made up 651, 692, 572 and 539 ms a play on average, each
      play 277-1135 ms, so the lead stays 300. And it's nearly all
      before the sound begins, a later start rather than a dropout (ten
      plays, the speaker's made-up frames sorted by whether the frames
      before them were silent, the DSP's silence being zeros: 5.9 s
      before the sound, 109 ms inside it, in four of the ten plays, 4-58
      ms each). A play's start sounds right once IRIX gets there: what's
      left is its latency (the MIPS's speed), and the rare short cut.
      A correction: every single play polled on the board on 2026-12-09
      before this (the scripts behind the translator's room, COP0 and JR
      table measurements, the DSP's play starts and the lag experiment)
      was typed without its Return (the console's `T` needs the `\n`): IRIX
      echoed nine characters (~1 s busy, gaps of its own) and the lines
      piled up until the next Return ran them as one ("Undefined
      variable"). The numbers taken that way are marked in
      docs/jit-design-2026-12-06.md and here; the timeline, the steady
      playback and the boot's measurements typed theirs right;
    - the PROM after the chime runs a loop in RAM (0x80380020-30) for ~3 s
      of the boot at ~10% of real time (silent; before today too).
      2026-12-09: it clears memory, 0-3.5 MB and 4-16 MB through kseg1
      (~7 M instructions, ~0.2 s of machine time from 2.1 s), and every
      uncached store went to C (0.57 calls a MIPS instruction there); the
      translator's stores take kseg1 and the TLB's uncached pages inline
      now (docs/jit-design-2026-12-06.md, "Uncached stores inline"): the
      clear's calls into C 4.26 M -> 0.16 M on the host, IRIX's boot the
      same run. The Tab5 (three resets each, `i` every 0.1 s): the clear
      2.4 s -> 0.3-0.6 s, over 2.7-2.9 s after the reset instead of 4.6 s,
      the speaker's gaps meanwhile ~1,850 -> 74-241 ms; the chime's start
      as before (413-425 ms of gaps by the clear);
    - the ROM's ~3% of core 1 (2026-12-08): `ets_delay_us`, ESP-IDF's SD
      driver polling the card after a write (the emulation waiting for
      its disk, IRIX paging), misnamed `ets_ds_enable` by the profiler
      (esp32emu's tools/rom_map.py: the Tab5's ROM isn't the one ESP-IDF
      ships); 64-bit divisions left on core 1 gone (the TLB's Random
      register, the keyboard's sync, `ip12_audio_render()`'s per frame:
      ~1%);
  - recording (the SSI receives silence; register 9's rate not followed),
    the AES input and output, the chip's events (register 8, /IRQB);
  - the last 5-13 ms of a sound (sfplay's tail: see hardware.md);
  - the PROM's power-off tune and failure tune (tunes 1 and 2) not heard
    yet; apanel and the AL's other programs not tried.
- [ ] Graphics acceleration research.

### Phase 7 — Networking and optimization
- [x] Ethernet. (2026-12-07: the Seeq 8003 and HPC1.5's channels as
  IRIX 5.3's if_ec2.o drives them: frames out to the host, the host's into
  IRIX's receive ring; t_enet, ten planted bugs caught; docs/hardware.md)
- [x] Host networking. (2026-12-07, the user's choice of a NAT over a TAP:
  esp32emu's usernet in sgi_host (`SGI_NET`) and sdlsgi (the Network row);
  IRIX 5.3 at 192.0.2.15 pings the gateway (11 ms), takes the default route
  from RIP, resolves names through the PC and reaches the internet (HTTP
  200 from example.com), telnet both ways through a forward:
  docs/irix-install.md. Not on the Tab5 yet: usernet over lwIP and WiFi;
  no TAP)
- [x] Performance profiling. (2026-12-06, docs/jit-design-2026-12-06.md:
  the Tab5's interpreter ~200 P4 clocks an instruction, spread over the
  whole path; `SGI_OPSTAT`: ~94% of IRIX's boot was its idle loop)
- [ ] Optimization.
  - [x] The wait-loop skip (2026-12-06, `mips_wait.c`): IRIX's idle loop
    passes the rest of a slice without the CPU. Host: the boot, login and
    desktop to 260 s of machine time in 864 M instructions instead of
    7765 M (19 s instead of 79 s on the PC), the same pictures.
  - [x] The translating core's first stage (2026-12-06, `mips_jit*.c`):
    exact against the interpreter (jit_test; IRIX in lockstep with
    SGI_JITEXACT), on the Tab5 (`J 0|1`), but no faster there yet.
  - [x] The TLB through a table of recent lookups (2026-12-07; 23% of the
    board's core 1 while busy before; host 14% faster, the same runs; the
    Tab5 not measured yet).
  - [x] Blocks linked (2026-12-07): exits to a fixed PC jump to their
    target's block; exact in lockstep; 4.5 -> 17.9 instructions a dispatch on
    the host; the Tab5 not measured yet.
  - [x] Loads inline (2026-12-07): LB/LBU/LH/LHU/LW through routines (the
    TLB's recent lookups and the D-cache's tag inline); exact in lockstep;
    calls into C 0.30 -> 0.14 a MIPS instruction; the Tab5 not measured yet.
  - [x] Stores inline (2026-12-07): SB/SH/SW through routines into the
    bus's RAM (`mips_bus_t.ram`), the D-cache written through inline; exact
    in lockstep; calls into C 0.139 -> 0.028 a MIPS instruction; the
    translator's prologue keeps s8 now (the loads' version didn't); the Tab5
    not measured yet.
  - [x] The wait-loop check backs off (2026-12-08): a check that finds no
    wait (no loop, a pass that isn't one, a counting loop) leaves that
    128-byte stretch of code alone for 256 clocks, doubling to ~1 ms while
    the checks there keep finding none (32 stretches remembered). The
    PROM's uncached code ran ~5 instructions a chain, a check after nearly
    every chain: its halt loop on the Tab5 36-37% of real time -> 57%
    (the interpreter alone 53-54%); the host's PROM 7.2 M checks -> 1.1 M,
    IRIX's 200 s boot and idle the same skips (86.8% of the time),
    instructions +0.3%.
  - [x] Uncached stores inline (2026-12-09): kseg1 and the TLB's uncached
    pages through the stores' routines; the PROM's 16 MB clear after its
    chime 2.4 s -> 0.3-0.6 s on the Tab5.
  - [x] Room for IRIX's working set (2026-12-09): ~150 bytes a block
    instead of ~200 (one shared routine for a block's end, shorter exits
    and pre-headers, the shared routines in the arena's middle), 16,384
    blocks: the host's boot to 72 s 732 k -> 459 k translations, 96 -> 40
    flushes.
  - [x] COP0 in kernel code (2026-12-09): MFC0, MTC0, the TLB's operations
    and RFE in blocks (IRIX's UTLB refill, interrupt levels, exception
    checks). With the step above, on the Tab5: xdm's login 261 -> 215 s
    after Start, 89.6% -> 96.9% of the instructions in blocks, a
    `sfplay`'s start's gaps 111-289 -> 22-156 ms. The Tab5 (2026-12-08):
    IRIX 5.3 from Start to xdm's login in ~5 min (the 2026-12-06 build:
    20 min).
  - [x] JR/JALR through a table (2026-12-09): the target's block from a
    1,024-entry table, kernel (kseg0/1) and user (kuseg, through the TLB's
    recent lookups) targets checked by the generated code; a third fewer
    dispatches on the host and the Tab5 (17.6 -> 27.0 instructions a
    chain), but the Tab5's boot (215 s) and plays didn't change
    measurably: the dispatcher was ~7% of core 1.
  - [x] The boot profiled, the wait check's reads (2026-12-09): core 1
    over the Tab5's boot, every 5 s to xdm's login: the routines the
    blocks call 21%, the blocks' own code 13%, the dispatcher 9%, the
    wait check ~9%. The check reads a page's translation once and RAM
    inline, and remembers 256 quiet stretches instead of 32: ~9% -> 4.5%
    of core 1, Start to the login ~215 -> ~205 s; sgi_host's IRIX runs
    the same to the instruction (the interpreter's one skip later). `J`
    prints the wait check's counts.
  - [x] The D-cache's refills and uncached loads inline (2026-12-10): a
    load's miss in the bus's RAM refilled by its routine, kseg1's and the
    TLB's uncached pages' RAM read there (`mips_bus_t.ram_read_wait`, the
    IP12's WAIT_RAM); IRIX in lockstep to 40 s as before, 14 planted bugs
    caught. Calls into C 21.4 -> 13.4 M by the host's 150 s; on the Tab5
    ~5% of core 1 out of C, the login ~200 s after Start (~205), the
    machine 7% further by 120 s; a play's start within its spread (busy
    3.6 s, made-up sound ~550 ms against 3.7 s and ~650).
  - [x] A play's start profiled by phase (2026-12-10, both cores, 0.45-2.05
    s after the Return): to ~1.3 s the MIPS (7-10% of real time; ~80% of the
    made-up sound), then the DSP on core 0 (~0.85 of real time, core 1
    waiting 55-69%; ~20%). The code syncs through the L1 caches only (the L2
    holds code and data alike): critical sections 7.1% -> 3.9% of core 1
    there, xdm's login 199 -> 187 s. The interpreter's refills from the
    bus's RAM (little on the board). The heat threshold stays 16 (lower
    translates more for no gain). An exit seen before a flush no longer
    linked after it.
  - [x] The arena 2.56 MB (2026-12-10): the 2 MB arena flushed once a play
    on the Tab5 (10 of 10; 10,000-13,000 translations and 640-940 ms of
    made-up sound a play). Dropping the oldest of four segments instead was
    tried (exact, undoing the links into it) and translated more: a play's
    code is a cycle larger than the room left. Room instead: the DSP
    translator's code 512 -> 320 KB, the blocks' records 28 -> 20 bytes
    (18,432 blocks, 16,384 buckets), 2,624 KB of code, 432 KB of PSRAM left
    after Start. On the Tab5 one flush in 16 plays, 150-1,000 translations
    and 264-343 ms of made-up sound a play without one
    (docs/jit-design-2026-12-06.md, "The arena's room").
  - [x] A play's start with room (2026-12-10, docs/jit-design-2026-12-06.md,
    "A play's start with room; the heat counters"): the TLB's entries by VPN
    (its scans ~6% -> 2.4% of core 1 there), no wait check where one found
    no loop (5.7% -> 1.1%; the made-up sound ~0.2-0.24 s a play), SW in one
    store (the same time: the wait moved into the blocks), LG1's copies'
    pop-up planes packed (3.1 -> 1.9 MB) for a 3.5 MB arena, and the heat
    counters cleared at a translation (never before: 4x the translations).
    On the Tab5 no flush in 20 plays, 180-279 ms of made-up sound a play,
    xdm's login ~176 s after Start.
  - [x] What runs flat out ~2-3 minutes after the login (2026-12-10): IRIX's
    `objectserver` (Cadmin's, started by /etc/init.d/cadmin), about every 6
    minutes: ~3,900 locked updates of its database (7,800 `sigprocmask`,
    55 `msync`: `par` on the board), then a look at the filesystems. ~20 M
    instructions, 0.6-4 s on the Tab5 with the machine at ~15% of real time
    (a play meeting it made up 4.1 s). The board's disk has more to do (its
    database 80 KB, the host's copy 53 KB, quiet for 11 minutes with or
    without the drives and today's date). Its code ran ~7 instructions a
    chain (31.8 on average): user code's calls across pages go through the
    dispatcher (docs/jit-design-2026-12-06.md, "Where it stands", item 2).
  - [x] Links through stubs (2026-12-13, docs/jit-design-2026-12-06.md, "Why
    chains end; links through stubs"): the dispatcher's turns counted by
    what ended them (the host's desktop: exits to another kuseg page 10%,
    loads left in flight by delay slots 20%, chains out of time 24%); both
    kinds linked through stubs made as they're linked (the mapping checked
    in the TLB's recent lookups; the load committed while the target block
    is still there). The host's turns 37.2 -> 28.9 M; on the Tab5 the
    login ~170 s (~176), plays 158-253 ms of made-up sound (a mean of 207,
    220 before), `objectserver`'s burst 42 instructions a chain (~7) at
    about the same speed.
  - [x] Longer chains where the wait check would find nothing (2026-12-13,
    docs/jit-design-2026-12-06.md, "Longer chains"): the 64-clock chains
    are there for IRIX's idle loop only; a chain starting at a block or
    in a stretch where the check would find no loop runs 1,024 clocks.
    The host's turns 28.9 -> 19.8 M with the instructions the same (256
    clocks everywhere: +10%); on the Tab5 the dispatcher 9.6% -> 6.9% of
    the boot, xdm's login ~165 s, plays 154-220 ms of made-up sound (a
    mean of 194, 207 before).
  - [x] COP0 without leaving the chain (2026-12-13, docs/jit-design-
    2026-12-06.md, "COP0 without leaving the chain"): of the host's 6.5 M
    turns after a block-ending COP0 only ~5,000 needed the dispatcher (a
    mode or the caches changed, an interrupt due). MTC0 to Status, Cause
    and EntryHi, TLBR and `jr k0; rfe` now go on in the chain (the ASID
    and KUc taken again; a side exit when the call says so; the returns
    through the JR table). The host's turns 19.8 -> 14.0 M; on the Tab5 a
    play's 199,000 -> 116,000, its made-up sound 133-208 ms (a mean of
    171, 194 before), xdm's login ~162 s. jit_test takes interrupts now.
  - [x] Blocks for the caches isolated (2026-12-13, docs/jit-design-
    2026-12-06.md, same name): IRIX's cache clears (IsC, SwC: two kernel
    loops, a whole cache at the start of every other play) had run one
    instruction a dispatcher turn; now in blocks of their own whose loads
    and stores go through the interpreter's. The host's steps 1.90 ->
    0.42 M; on the Tab5 a play's 26,300 -> 13,700, its made-up sound a
    mean of 165 ms (171), its MIPS phase ~0.1 s shorter. The made-up
    sound seemed to come where the DSP's work starts (core 0 saturated
    from ~0.9 s after the command, core 1 waiting for it); counted, it
    doesn't (the next item).
  - [x] The SSI's fast interrupts inside the DSP's blocks (2026-12-14,
    esp32emu): exact, but most of hdsp.lod's frames come while it waits
    idle or runs outside blocks (55,000 of a play's ~440,000 inside):
    core 0 and the made-up sound the same, reverted. esp32emu's runcheck
    keeps hdsp.lod's vectors and a check of an interrupt writing code.
  - [x] A play's made-up sound counted on both cores (2026-12-14, a
    measurement build: idf.py with SGI_DSPPATH=1; docs/jit-design-
    2026-12-06.md, "A play's made-up sound, counted on both cores"): it
    is the machine time lost in the first 1.2 s after the command (58%
    of real time) less the 300 ms lead, ~2/3 the MIPS's own (0.8-1.0 s
    at 15% of real time, core 1 not waiting) and ~1/3 core 1 waiting at
    its DSP syncs; the DSP-bound stretch after it runs at ~128% and
    makes up nothing. 81-90% of the SSI's frames come to hdsp.lod's idle
    wait; esp32emu's `idle_frames()` takes them there (~1,430 -> ~1,110
    P4 clocks a frame, `D`'s idle load 1,268 -> 862 a word, core 0's DSP
    share at rest 49 -> 46%, core 1's waits in the first 1.2 s 19.5 ->
    15.5%): the made-up sound the same (24 plays: medians 203 and 152 ms
    in two series, last round's 165.5).
  - [x] A block's pages by base register (2026-12-15, tried, not kept:
    docs/jit-design-2026-12-06.md, "A block's pages by base register"):
    the burst at 0.7-1.0 s is IRIX busy starting `sfplay` (~2.5 M MIPS
    instructions a second, as before it: it stops idling), two thirds of
    its loads and stores after another through the same register in the
    same run (bcopy, bzero, stack frames). A block's first access through
    a register kept the page in a slot, the later ones used it: exact
    (jit_test, twelve plants, IRIX in lockstep to 40 s), the host's
    RISC-V instructions 24.1 -> 20.2 a MIPS instruction, but on the Tab5
    the burst the same (~144 P4 clocks a MIPS instruction: 6-7 a RISC-V
    instruction, the memory's) and the boot within the measurement's
    grain (163.6-171.8 -> 160.0-167.8 s to xdm's login). Reverted;
    jit_test keeps its ASID sequence, sgi_host its counts in SGI_JITLOG.
    Taken back on 2026-12-16 over the caches' words side by side (below;
    docs/jit-design-2026-12-06.md, "A block's pages by base register,
    again") and measured with 16 plays a boot (with, without, with): a
    play's made-up sound a median of 141 -> 103-109 ms, its burst 3.10 ->
    3.24-3.31 M instructions a second, the blocks and routines 9% less: kept
    (`SGI_JITNOMEMO` in sgi_host to compare).
  - [x] The emulated RAM in host-order words (2026-12-16;
    docs/jit-design-2026-12-06.md, "What the RISC-V instructions are"
    and "The emulated RAM in host-order words"): registers kept in a
    block, counted first on the host, would have saved ~3% of the RISC-V
    instructions; the byte swaps of the RAM's big-endian words (every SW,
    every refill's eight words) were ~12%. The RAM now holds host-order
    words (the byte at pa is the host's pa ^ 3): exact (six plants
    caught, IRIX's interpreter run the same old and new to 175 s with
    plays, the translator in lockstep with it there); on the Tab5 a csh
    loop ~5% faster, a play's made-up sound a median of 98 -> 80-85 ms.
  - [x] The JR table 4,096 entries (2026-12-16; docs/jit-design-2026-12-06.md,
    "The dispatcher's turns"): half the dispatcher's turns in a csh loop
    were JR targets the 1,024-entry table missed; 4,096 entries took the
    host's misses 4.5 -> 2.6 per 1,000 MIPS instructions (a hashed index
    and longer chains nothing), the Tab5's turns in the loop 13.0 ->
    10.4, the loop ~3% faster.
  - [x] The caches' words side by side (2026-12-16; docs/jit-design-2026-12-06.md,
    "Where the burst's clocks go" and "The caches' words side by side"):
    the P4's cache counters (the measurement build's `DSPPM` lines, its
    console's `Q`) showed core 1 reading a data line into its L1 for
    every MIPS instruction in a play's burst, two for each load and store:
    the emulated caches' tags and data in two arrays 32 KB apart. Now a
    word's tag and data share a line (`mips_cword_t`): exact (jit_test,
    seven plants caught, IRIX in lockstep to 40 s); on the Tab5 the data
    lines 0.94 -> 0.18 a MIPS instruction in the burst, a csh loop 3.5 ->
    4.1 M instructions a second (15-20% less time lost on it and on
    `repeat 20 /bin/true`, two boots against one), xdm's login 146-160
    s after Start (164-172 the day before); a play's burst 2.7 -> 3.16
    M instructions a second and its made-up sound a median of 201-218
    -> 144 ms (three boots, old-new-old, 16 plays each: eight plays a
    build had hidden it in their spread).
  - [x] The DSP on core 0 by path; the idle frames' vectors worked out
    once (2026-12-16, esp32emu; docs/jit-design-2026-12-06.md, "The DSP
    on core 0 by path"): the measurement build's `DSPPH` lines count the
    handover on core 0 too. It is cheap (2% of the DSP's time, ~140
    wakes a second); the DSP takes 522 us of core 0 an emulated ms at
    rest (51%: the idle wait's frames 42%) and 425 at a play's start
    (frames 31%, blocks 27%, words outside blocks 18%, other interrupts
    11%, the dispatcher 9%), core 1 waiting at its syncs 17% of real time
    there: a DSP twice as fast would save ~50 ms a play. `idle_frames()`
    now works each vector's words out once a call: exact (runcheck with
    new cases, eight plants caught, sgi_host's IRIX playback the same WAV
    to the byte), `D` 182 -> 170 RISC-V instructions a DSP instruction,
    an idle frame 1,085 -> 1,018 P4 clocks at rest, core 0 51 -> 48% at
    rest, ~2% of the DSP at a play's start: the made-up sound within its
    spread.
  - [ ] The DSP, next (docs/jit-design-2026-12-06.md, "The DSP on core 0
    by path", in that order): the idle frame rewritten whole (its state
    in locals, the requests' look and the callback trimmed: ~680 -> ~300
    RISC-V instructions a frame, an estimated 15-20 ms a play, core 0 at
    rest ~51 -> ~40%); bus accesses from the DSP's blocks (the words
    outside blocks: HPC1.5's registers at Y:$FFE0-$FFEC, 18% at a play's
    start); blocks across JSR, RTS and Jcc (the dispatcher, 9%). Each
    measured with the `SGI_DSPPATH=1` build (`J`'s lines at rest and
    over plays, by path) and 16 plays a boot.
  - [ ] Next (docs/jit-design-2026-12-06.md, "Where it stands", in that
    order; for a play's made-up sound the MIPS's burst at ~0.7-1.0 s
    after the command, IRIX starting `sfplay` at ~2.5 M instructions a
    second, then core 1's waits at its DSP syncs before it (2026-12-16:
    those are IRIX's idle moments passing at the DSP's pace, ~2x real
    time, core 0 half idle: only a faster DSP emulation shortens them;
    since the caches' and base-register changes the stretch before the
    burst, 0-0.6 s, loses ~155 ms a play and the burst ~213: a DSP twice
    as fast at rest would take ~40 ms off the first, docs/jit-design-
    2026-12-06.md "Where a play's lost time is now");
    a change's effect on it by 16 plays a boot, old-new-old (a play's
    made-up sound varies by ~100 ms); where
    the burst's P4 clocks go: docs/jit-design-2026-12-06.md, "Where the
    burst's clocks go": core 1 22% waiting on fetches, ~1 data line read
    a MIPS instruction before the caches' change, 0.18 after, the L2's hits
    twice PSRAM's cost, ~53 RISC-V instructions a MIPS instruction of
    which ~30 in C): the C side's instructions, the code's
    fetches (hot paths dense), the call into a routine, the loads' and
    stores' routines (SW waits on the emulated RAM's own PSRAM writes),
    the dispatcher (a play's
    turns on the Tab5: out of time 43,000, interpreted 26,000, JR misses
    24,000: 4,096 entries took the host's 3.6 -> 2.2 M; `objectserver`'s
    burst profiled again), MIPS registers kept in
    RISC-V's within a block, the arena over a longer session (2.9 of 3.5 MB
    after 36 plays, then a flush at rest), a load's or store's record in one word, the FPU through
    C, what the JR table leaves (its misses: the exception returns' too), the DSP's
    headroom for a play's second phase (esp32emu's translator taking the
    SSI's fast interrupts in blocks).

---

## 14. Future SGI machine support

Design the emulator so that additional SGI systems can be introduced without rewriting the CPU core.

Potential future targets:

### SGI Indigo
- MIPS R3000 or R4000.
- Earlier SGI workstation architecture.
- IRIX 4.x and 5.x.

### SGI Indigo²
- MIPS R4400 and R10000 configurations.
- High-performance graphics.
- Professional 3D workstation.

### SGI O2
- MIPS R5000/R10000.
- Unified memory architecture.
- Integrated multimedia hardware.
- Unique graphics subsystem.

### SGI Octane
- MIPS R10000/R12000.
- Advanced graphics.
- Multiprocessor configurations.

Do not attempt to implement all machines simultaneously. Start with one accurately emulated machine.

## 15. Working rules

- Analyze the existing repository before implementation.
- Research real SGI hardware documentation.
- Do not assume that all MIPS machines use the same chipset or memory map.
- Separate CPU emulation from machine-specific hardware.
- Follow the existing `sdlemu` architecture.
- Implement incrementally.
- Build and test after every major change.
- Keep this TODO updated.
- Record known limitations and incomplete hardware behavior.
- Do not use placeholders that falsely indicate hardware compatibility.
- Commit changes in logical increments when repository write access is available.

**First major milestone: Successfully execute the original SGI Indy PROM and boot an IRIX disk image.**

## Known limitations

- Windows: built with Visual Studio's compiler (x64 and ARM64) and started without ROMs by
  sdlemu's build check since 2026-12-18; not yet run there by hand.
- The PROM and IRIX are SGI's (now HPE's), never released for free use:
  not in git.
