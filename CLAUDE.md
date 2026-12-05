# esp32sgi: Silicon Graphics' MIPS workstations on the M5Stack Tab5

An SGI workstation emulator on the Tab5 (ESP32-P4) only, the IRIS Indigo
R3000 (IP12: a 33 MHz R3000A, MIPS I, IRIX 4.0.5-5.3) first, the Indy
(IP24, MIPS III) later; `../sdlsgi` builds the same machine for SDL 3. The
user's brief is `TODO.md` (written for the Indy); their direction
(2026-12-04): the Tab5 first, then SDL; faster and later CPUs later; the
Indigo R3000 first (their choice), named esp32sgi and sdlsgi. Where it
stands: the IP12's boot PROM runs to its command monitor on serial port 1,
SCSI disks, the CD-ROM and the floppy work, IRIX 5.3 installs from its CD
and boots to its login prompt in 16 MB on the host (phases 1-3 done, 4 and
5 under way: `TODO.md`). The plan:
`docs/plan.md` (`docs/next-prompt.md` briefed phase 2, the CPU: done 2026-12-05); the hardware with sources: `docs/hardware.md` (the IP12's
part first, the Indy's after; the documents' text in
`~/Development/sgi-dl/2026-12-04/docs/`).

The board side is the shared library in `../esp32emu` (its CLAUDE.md); the
machine is this repo's `components/` (platform independent), the layout
and conventions esp32sun's (`../esp32sun`, the SPARCstation, started the
same day).

Written from documentation: SGI's chip specifications (the Indy's), the
IDT R3000 manuals, the chips' data sheets, NetBSD's sgimips (BSD) as
documentation. MAME (BSD-3-Clause), GXemul and Linux (GPL) only to compare
behaviour or for facts, never copied.

## Build, flash

The Tab5 only, on the Linux PC with the IDF from EIM:

```sh
bash -c '. ~/.espressif/tools/activate_idf_v5.5.6.sh >/dev/null 2>&1; \
  idf.py -B build-tab5 -DIDF_TARGET=esp32p4 -DSDKCONFIG=$PWD/build-tab5/sdkconfig build'
```

- `flash` also writes `roms/ip12prom.bin` (not in git: `roms/README.md`;
  either byte order) to the `prom_ip12` partition. The Tab5 is shared with
  the other projects: flashing ends the user's session, say so first.
- NVS namespace `sgi`: `model`, `ram_mb`, `nvram` (the 93CS56's 256 bytes);
  `sgidisks` the drives' images (esp32emu's disks.c).
- Needs esp32emu's `z8530`, `term`, `scsi` and `diskspace` components
  (shared with esp32sun).
- Drives: images in the SD card's `sgi/` folder (sdlsgi: `~/sdlemu/sgi`):
  Disk 1 at SCSI ID 1, Disk 2 at 2, the CD-ROM at 4 (512-byte blocks), the
  floppy at 3; blank disks the size of SGI's ST11200N (1.05 GB) and ST1480N
  (426 MB) from the disks page. IRIX's install: `docs/irix-install.md`,
  `tools/irix_install.py`.
- The PROM on the host: `make -C components/sgi/host`, then
  `components/sgi/host/build/sgi_host roms/ip12prom.bin [ms]` (serial port 1
  on stdout; SGI_TRACE, SGI_TRACE_AT, SGI_RING, SGI_STOP, SGI_IO=<lo>-<hi>,
  SGI_EXC, SGI_EXCSTOP=<code>[:<pc>], SGI_DIS=<va>:<n>, SGI_NVRAM=<file>,
  SGI_NVRAM_ERASED, SGI_TYPE=<ms>:<text>;..., SGI_SCSI<id>=disk|cdrom|floppy:
  <image>, SGI_SCSI_TRACE, SGI_STDIN (stdin typed into port 1), SGI_FAST (no
  trace hook, ~2x): host_main.c). Typed input at fixed machine times
  (SGI_TYPE) makes a run repeat exactly; SGI_STDIN from a script doesn't. The menu after its diagnostics at ~31 s machine time:
  `SGI_TYPE='31000:\r;33000:5\r;35000:hinv\r'` reaches the command
  monitor in ~3 s on the PC.
- Tests: `make -C components/sgi/test test` (prom_test; chips_test: the
  8254, DP8573A, 93CS56, WD33C93A (alone and as an initiator on esp32emu's
  SCSI targets); machine_test: test PROMs `t_*.S` (t_scsi: HPC1.5's SCSI
  DMA chain), MIPS I
  assembled by LLVM, conventions in `prom.h`, and the real PROM to hinv
  when `roms/ip12prom.bin` is there); the CPU's
  `make -C components/mips/test test` (LLVM 18 at /usr/lib/llvm-18/bin;
  `PYTHON` with Unicorn, default `~/.venvs/unicorn/bin/python`):
  programs.py (assembled programs, exact results), roundtrip.py (the
  disassembler through LLVM's assembler), diff.py (random instructions and
  R3010 operations against Unicorn's MIPS32, an oracle only). Test
  programs: `llvm-mc -triple=mips -mcpu=mips1` with `.set noreorder`,
  `noat`, `nomacro` (no linker: branches, `.org`, numbers); LLVM 18 lacks
  `rfe` (`.word 0x42000010`), `bc0f/t`, `cop2`.

## Layout

| Path | What |
|---|---|
| `main/main.c` | The Indigo as an `emu_machine_t`: memory (two 8 MB banks in PSRAM), the PROM from its partition, the NVRAM in NVS, the screen a terminal on serial port 1 (esp32emu's `term`, the keyboard typing into it), the console's `T` (type) and `Y` (port 1's output), the SCSI drives (the disks page, `sgi_storage.c`), status |
| `main/settings.c` | NVS `sgi`: the model, the memory (16 MB on the Tab5) |
| `components/sgi/` | The workstations: `sgi.c` (models, PROMs: the byte order, MAME's dumps and nekochan's copy by CRC-32); `ip12.c` the IP12 (the bus and memory map, the PIC and its banks, INT2, HPC1.5, interrupts, time, resets; every decision there and in docs/hardware.md); its chips, no machine in them: `pit8254.c`, `dp8573.c`, `eeprom93cs56.c` (the NVRAM), `wd33c93.c` (the SCSI chip as an initiator on esp32emu's targets), `seeq8003.c` (Ethernet: a segment with no other station); `sgi_drives.c` (the drives SGI fitted: INQUIRY strings, geometry), `sgi_storage.c` (the drives on image files, both hosts: their free space through esp32emu's diskspace, IRIX's memory for the Free RAM row), `irix_kernel.c` (/unix's ECOFF symbols physmem, freemem, maxmem from the boot disk's EFS); `host/` sgi_host; `test/` |
| `components/mips/` | The CPU: `mips.c` (MIPS I, both delay slots, the R3000A's CP0, TLB, exceptions, the caches as tag/valid/data per word with IsC/SwC), `mips_fpu.c` (the R3010 through the host's IEEE arithmetic and `<fenv.h>`; UnImp for what it leaves to the kernel), `mips_dis.c` (LLVM's syntax); the machine through callbacks with physical addresses; `test/`. Its decisions: docs/plan.md "The CPU"; undefined cases decided: docs/hardware.md |
| `tools/` | `irix_install.py` (IRIX onto a blank disk: fx, inst, the first boot), `sgi_expect.py` (sgi_host as a terminal) |
| `docs/` | The plan, the hardware reference, `irix-install.md` |

## Lessons

- **Internal RAM is the runtime's too, and its DMA-capable part above
  all** (2026-12-05, the Tab5): with the CPU's 128 KB of caches, the SCSI
  code and a 16 KB disk buffer there, the emulation task couldn't be made
  at Start (3 KB left: "running", no frames, the setup corner dead), and
  then the presenter found no 20 KB strip of DMA-capable RAM and drew
  through PSRAM, its traffic slowing the machine from 70% to 3%. Now: the
  runtime takes its strip at power-on, the drives' state and buffer live
  in PSRAM, the SCSI chip and esp32emu's scsi aren't `noflash`, the I- and
  D-cache are two blocks. Watch the boot log's "internal RAM left" and
  "presenter: N strips" (a warning if none).
- **Work on the console's or the web server's task needs small stacks**:
  a disk's insert runs there (4 and 6 KB), and /unix's lookup with ~3 KB
  of block buffers under the SD card's FAT code overflowed the console's
  ("Stack protection fault") and hung the web server: buffers on the heap.

- **On the Tab5 the hot code must not run from PSRAM**: the app runs from
  PSRAM through the caches (`CONFIG_SPIRAM_XIP_FROM_PSRAM`), and the
  emulated RAM in PSRAM streams through the same L2: esp32sun's SPARC ran
  at 2% instead of 18-20% until its CPU and machine went to internal RAM.
  `linker.lf` in `components/mips` and `components/sgi` (`noflash`: `mips`,
  `ip12`, `pit8254`; esp32emu's `z8530` has its own); a new hot file goes
  there too. Check with `riscv32-esp-elf-nm` that `mips_step` is at
  0x4FFxxxxx, not 0x48xxxxxx.

- **Read how the OS's handler uses what the CPU leaves it**: the R3000
  takes an interrupt only at an instruction whose fetch was translated
  (its ALU stage comes after its IF), and IRIX 5.3's interrupt handler
  reads the interrupted instruction through k0 on that assumption. Taking
  the interrupt before the fetch let a TLB refill overwrite k0 in the
  handler: the miniroot panicked (2026-12-05). Exception priority tables
  rank exceptions of different instructions in the pipe; for one
  instruction its fetch comes first.

## Working with the user

- Expects changes built, flashed and checked on the board, then a short
  report of what was verified and what wasn't.
- Commits in logical increments on `main`, pushed to
  `github.com/rlucencic/esp32sgi` (public since 2026-12-05) when the user asks.
- Keep their private data (WiFi name, IP, SD card contents) out of anything
  meant for publishing.
