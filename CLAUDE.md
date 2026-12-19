# esp32sgi: Silicon Graphics' MIPS workstations on the M5Stack Tab5

An SGI workstation emulator on the Tab5 (ESP32-P4) only, the IRIS Indigo
R3000 (IP12: a 33 MHz R3000A, MIPS I, IRIX 4.0.5-5.3) first, the Indy
(IP24, MIPS III) later; `../sdlsgi` builds the same machine for SDL 3. The
user's brief is `TODO.md` (written for the Indy); their direction
(2026-12-04): the Tab5 first, then SDL; faster and later CPUs later; the
Indigo R3000 first (their choice), named esp32sgi and sdlsgi. Where it
stands (2026-12-09): the IP12's boot PROM runs its diagnostics and chime to
its command monitor on serial port 1 or, with LG1 graphics, on the screen
with the Indigo's keyboard; SCSI disks, the CD-ROM and the floppy work;
IRIX 5.3 installs from its CD and runs its X desktop (xdm, 4Dwm, GL's
demos) and its sound (the DSP56001: `sfplay` in real time) in sgi_host
and on the Tab5 (Start to xdm's login in ~146-160 s since 2026-12-16; sdlsgi builds the same
machine and plays its sound), its network on the host (phases 1-5 done, 6 and 7 under way: `TODO.md`). Open: the CPU's
speed while busy (the translating core: `docs/jit-design-2026-12-06.md`
"Where it stands", what's done and what's next), the DSP translator's
next steps and the audio's loose ends (`TODO.md` phase 6, Audio), the
network on the Tab5, the Indy. The plan:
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
- Needs esp32emu's `z8530`, `term`, `scsi`, `wd33c93`, `diskspace` and
  `dsp56k` components (the first three shared with esp32sun; `wd33c93`
  moved there from here on 2026-12-19, shared with esp32arc's Acorn SCSI
  card); sgi_host and sdlsgi also `usernet`.
- The keyboard goes to what the screen shows (2026-12-05, decided here):
  with LG1 (the setup's Graphics row, the default) the screen is LG1's
  picture and the keys the Indigo's keyboard's; without, a terminal on
  serial port 1 and the keys typed into it. The console's `V` switches the
  view (an IRIX without its graphics subsystems talks on the serial port).
  Choosing LG1 makes the NVRAM's console `g` (no graphics: `d`), as
  `setenv console` would.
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
  trace hook, ~2x), SGI_GFX (LG1), SGI_CONSOLE=g|d (the NVRAM's console),
  SGI_SHOT=<prefix>, SGI_SHOT_EVERY=<ms> (LG1's picture as PPM),
  SGI_KTYPE=<ms>:<text>;... (typed on the Indigo's keyboard),
  SGI_MOUSE=<ms>:<dx>:<dy>:<buttons>;..., SGI_NET=1|<port>:<IRIX's port>,...
  (the Ethernet on esp32emu's usernet, machine time kept to real time;
  docs/irix-install.md), SGI_OPSTAT=<from>[:<to>] ms (each
  opcode's share, the segments, exceptions, the hottest PCs: what the CPU
  spends its instructions on), SGI_NOWAIT (no wait-loop skip), SGI_NOJIT (the
  translating core off; it runs with SGI_FAST only), SGI_JITARENA=<KB>,
  SGI_JITNOINLINE (loads and stores through the C helpers, to compare),
  SGI_JITNOXLINK (exits to another kuseg page or leaving a load in flight
  out to the dispatcher, as before their stubs), SGI_JITNOMEMO (every
  load and store translating its own address, as before a block's pages
  by base register), SGI_JITLOG=<ms> (the
  translator's counts that often, with the instructions run and rvsim's
  RISC-V instructions and calls into C: a window's cost),
  SGI_JITCHAIN=<clocks>[:<far>] (a chain's clocks, and where the wait
  check would find no loop),
  SGI_JITNOISO (the caches isolated or swapped: interpreted, as before
  their blocks);
  SGI_DSP=0 (no DSP56001), SGI_DSPTHREAD=1 (the DSP on a thread of its
  own, as the Tab5 runs it on core 0), SGI_DSPJIT=1 (the DSP's translator,
  esp32emu's dsp56k_jit.c, as on the Tab5; both translators' RISC-V through
  esp32emu's rvjit/host/rvsim.c), SGI_WAV=<file> (its sound as a WAV file, at
  the converters' rate), SGI_DSPLOG=<ms> (its state that often),
  SGI_DSPTRACE=<n> (its first n instructions), SGI_DSPPROF=<ms> (from then
  on its instructions counted by address: the 40 commonest at the end); to
  debug it SGI_FETCHHIT (cached fetches all hits, its rule), SGI_JITMAX=<n>,
  SGI_JITNOBRANCH, SGI_JITHOT=<n>, SGI_JITEXACT (blocks leave where the
  interpreter would stop: with SGI_FETCHHIT and SGI_NOWAIT the interpreter's
  run exactly): host_main.c).
  A `;` can't be
  typed through SGI_TYPE (its separator). Typed input at fixed machine times
  (SGI_TYPE) makes a run repeat exactly; SGI_STDIN from a script doesn't.
  With a disk the diagnostics pass and the PROM starts the system (Esc
  stops it); without one, the menu after its diagnostics at ~31 s machine time:
  `SGI_TYPE='31000:\r;33000:5\r;35000:hinv\r'` reaches the command
  monitor in ~3 s on the PC.
- A measurement build of the DSP's paths (2026-12-14): `SGI_DSPPATH=1`
  in idf.py's environment, in a build folder of its own (`build-ps`,
  `build-tab5/sdkconfig` copied: the define changes every file's flags);
  the console's first `J` starts a snapshot every 100 ms (esp_timer's
  task: the console answers late while core 0 is busy), the next ones
  dump them as `DSPPT`/`DSPPC`/`DSPPW` lines (esp32emu's
  `dsp56k_pathstat_t`, core 1's waits at its DSP syncs, the MIPS's
  instructions and clock, the speaker's made-up frames; since 2026-12-16
  `DSPPM` lines: core 1's instructions retired and clocks, the P4's L1
  and L2 cache counters, read and cleared each 100 ms: "miss" counts the
  clocks a miss waits, "rd" the lines read; and `DSPPH` lines: the runs
  posted, core 1's joins at the periodic sync and at its accesses,
  `ip12_dsp_work()`'s runs on core 0 with their P4 clocks and
  instructions retired, the DSP task's wakes); sgi_host built with
  `-DDSP56K_PATHSTAT` prints `DSPPATH` with SGI_DSPLOG. Its console's `Q`
  (before Start) times loads through the L1, the L2 and PSRAM on core 1
  (3, ~11, ~210 clocks) and shows which cache counters count them.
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
  R3010 operations against Unicorn's MIPS32, an oracle only), jit_test (the
  translating core against the interpreter: random programs, everything
  compared; RISC-V through rvsim.c, non-PIE), rv_enc_check.py (rv.h against
  the GNU assembler). Test
  programs: `llvm-mc -triple=mips -mcpu=mips1` with `.set noreorder`,
  `noat`, `nomacro` (no linker: branches, `.org`, numbers); LLVM 18 lacks
  `rfe` (`.word 0x42000010`), `bc0f/t`, `cop2`.

## Layout

| Path | What |
|---|---|
| `main/main.c` | The Indigo as an `emu_machine_t`: memory (two 8 MB banks in PSRAM), the PROM from its partition, the NVRAM in NVS (its console following the Graphics row), the screen LG1's picture (its rows by their keys) or a terminal on serial port 1 (esp32emu's `term`), the keyboard to what's shown (the Indigo's keyboard through `sgikbd_from_hid()`, or the terminal), the mouse and the touchpad the Indigo's mouse, the console's `T` (typed into what's shown), `Y` (port 1's output), `V` (the other view), `K`, `M`, `H` (the emulation held: a still picture for `L`), `C 0|1` (LG1's copies for the presenter off, as before, or on), `J [0|1]` (the translating core off or on, its counts), `D [ms [0|1|2 [0|1]]]` (before Start: esp32emu's DSP benchmark, dsp56k_bench.h, on core 1 with the machine's own DSP state and SRAM, 1: with its translator: P4 clocks and RISC-V instructions a DSP instruction), the DSP56001 on core 0 while the machine runs, its translator (esp32emu's dsp56k_jit.c: 320 KB of code in PSRAM, ~210 KB used playing; 512 KB until 2026-12-10; `J` prints its counts, the MIPS's wait loops' (skips, countdowns, the checks without a skip by why) and the DSP's handover (runs posted, the CPU's waits for one at the periodic sync and at its accesses, with their spins); since 2026-12-09 hdsp.lod's code in the SRAM too: ip12.c names the SRAM as its code memory and reports every write into it that isn't the DSP's, `dsp56k_wrote()`: a new writer of the SRAM must too) (the `dsp56k` task, ip12.h's `dsp_wake`: it spins 150 us for the next run before blocking), sound 300 ms ahead of the speaker (`AUDIO_LEAD`: IRIX's bursts banked for; the status line's `sound gaps`, the speaker's made-up ms since power-on), the keyboard's beeper added by the speaker's task (not delayed by the lead), the SCSI drives (the disks page, `sgi_storage.c`), status |
| `main/settings.c` | NVS `sgi`: the model, the memory (16 MB on the Tab5), the graphics (`gfx`: 0 none, 1 LG1) |
| `components/sgi/` | The workstations: `sgi.c` (models, PROMs: the byte order, MAME's dumps and nekochan's copy by CRC-32); `ip12.c` the IP12 (the bus and memory map (its RAM host-order words since 2026-12-16: `ram_get()`, `ram_put()`, DMA through `ram_copy_in()`/`_out()`; the byte at pa is the host's pa ^ 3), the PIC and its banks, INT2, HPC1.5, interrupts, time, resets; every decision there and in docs/hardware.md); its chips, no machine in them: `pit8254.c`, `dp8573.c`, `eeprom93cs56.c` (the NVRAM), the SCSI chip esp32emu's `wd33c93` (an initiator on its targets; since 2026-12-19 it takes Reset over a pending interrupt and a single-byte Transfer Info through the data register in any DMA mode, for Acorn's SCSI card's driver: chips_test's case changed with it), `seeq8003.c` (the Ethernet chip: its address match; HPC1.5's channels in ip12.c, frames to the host's `net_send` and in through `ip12_net_receive()`: esp32emu's usernet in sgi_host and sdlsgi), the DSP56001 (esp32emu's dsp56k, the host's memory through `ip12_config_t.dsp`) behind HPC1.5's DSP interface in ip12.c (its SRAM, registers, DMA, interrupts, the audio chip on port B, the SSI's words as sound (the DSP core's frames, `hd_ssi_slot()`): `ip12_audio_render()`; docs/hardware.md "The DSP56001", IRIX's side docs/dsp-irix-2026-12-07.md), `escc.c` (the Z85130 ESCC: esp32emu's Z8530 with WR7', the transmit FIFO, local loopback), `sgikbd.c` (the keyboard and mouse: keyboard(7), mouse(7); the keyboard's beeper for the hosts' sound: `sgikbd_sound()`), `lg1.c` (LG1: REX, the VC1, the Bt479; its memory the host's, PSRAM on the Tab5; plain spans straight into their rows: `fast_span()`, the pop-up and clip ID planes a word at a time; the presenter's copies at each retrace take the planes a row's drawing changed: `line_ver`, `aux_ver`; since 2026-12-10 their pop-up planes packed four pixels a byte, rows without any flagged (`pup_any`): the two copies are a double buffer, 1.9 MB instead of 3.1); `sgi_drives.c` (the drives SGI fitted: INQUIRY strings, geometry), `sgi_storage.c` (the drives on image files, both hosts: their free space through esp32emu's diskspace, IRIX's memory for the Free RAM row), `irix_kernel.c` (/unix's ECOFF symbols physmem, freemem, maxmem from the boot disk's EFS); `host/` sgi_host; `test/` |
| `components/mips/` | The CPU: `mips.c` (MIPS I, both delay slots, the R3000A's CP0, TLB, exceptions, the caches as tag/valid/data per word with IsC/SwC (a word's tag and data side by side since 2026-12-16: one host cache line an access, `mips_cword_t`); the TLB's entries also by VPN, 64 buckets of a bit an entry (`tlb_vpn`, since 2026-12-10: a search looks at its VPN's entries only, the scans ~6% -> 2.4% of the Tab5's core 1 at a play's start)), `mips_wait.c` (the wait-loop skip: a loop that only reads memory and comes back to its start unchanged passes the rest of `mips_run()`'s slice without the CPU; on when the bus has `peek`: IRIX's idle loop; a countdown of two instructions, `bgtz/bne rX,.` with `addiu rX,rX,-1` in the delay slot, passes whole turns at once, each the clocks one took: the PROM's delays, a third of its instructions while the chime plays, and IRIX's; a check reads the code a page's translation at a time, RAM through the bus's `ram`, and remembers 256 stretches of 128 bytes where it found none, for a while (since 2026-12-09: ~9% -> 4.5% of the Tab5's core 1 while IRIX boots; the words `mips_peek_insn()` reads, so the same decisions, the table only fewer checks)), `mips_jit.c`/`mips_jit_rv.c`/`rv.h` (the translating core, MIPS_JIT builds: the Tab5 and the host's tests; blocks into RISC-V in a PSRAM arena, linked to each other; loads and stores (SB/SH/SW; SW one store of the word: since 2026-12-16 the emulated RAM is host-order words, no byte swap, a byte or halfword at pa ^ 3 or ^ 2; one store of the swapped word 2026-12-10 to then) through routines with the TLB's recent lookups and the D-cache inline (since 2026-12-16 a block's later loads or stores through the same base register use the page its first found, from a slot in mips_t, `jit_memo`: the blocks and routines 9% less at a play's start, its made-up sound a quarter less; `SGI_JITNOMEMO` to compare), stores into the bus's RAM (`mips_bus_t.ram`: the IP12's units, no wait states, its memory bus's last word) directly, cached or not (kseg1 and the TLB's uncached pages since 2026-12-09: the PROM clears 16 MB that way after its chime); a load's D-cache miss refilled from that RAM and uncached loads of it there too (since 2026-12-10, `ram_read_wait` the bus's wait a read: ~5% of the Tab5's core 1 out of C); in kernel code (kseg0/kseg1) also COP0's MFC0, MTC0, the TLB's operations and RFE (since 2026-12-09: IRIX's UTLB refill, its interrupt levels and exception checks had been interpreted; since 2026-12-13 the chain goes on after them: the ASID into s6 again after MTC0 to EntryHi and TLBR, KUc into s7 after RFE, MTC0 to Status or Cause and RFE out to the dispatcher only when their call (`mips_jit_c0_sr()`, `mips_jit_c0_op()`) says a mode or the caches' state changed or an interrupt is due, a side exit; `jr k0; rfe` on through the JR table: the host's turns 19.8 -> 14.0 M, a play's on the Tab5 199,000 -> 116,000; RFE outside a JR's slot ends the block); LWL/LWR/SWL/SWR, devices and pages with code through the interpreter's own code; a PC translated after 16 runs, counted in 16,384 heat counters by its hash and cleared at its translation (until 2026-12-10 never: every PC sharing a counter was translated at its first run, 4x the translations); up to 24,576 blocks (20-byte records, 16-bit links) in the arena (3.5 MB on the Tab5 since 2026-12-10, main.c's: the 2 MB one flushed once every `sfplay` at the desktop; none in 20 plays now; past 2 MB the ends' calls take the far forms) with the shared routines in its middle (a call from most blocks one jal), each block's end through one shared routine (the clock, the chain's check): ~150 bytes a block instead of ~200 (half the flushes by the desktop; on the Tab5 its login 261 -> 215 s after Start, 96.9% of the instructions in blocks instead of 89.6%); new code synced through the L1 caches only (since 2026-12-10: the L2 holds code and data alike; `esp_cache_msync()` had written it out to PSRAM and dropped it: the login 199 -> 187 s); an exit linked only if no flush came since it was seen; the wait check only after a chain that ran out of time, and not again at a block where it found no loop (`JIT_NO_WAIT`, since 2026-12-10: 5.7% -> 1.1% of the Tab5's core 1 at a play's start); JR and JALR on to the target's block from a table (`jit_jr_t`, 4,096 entries among the routines since 2026-12-16, 1,024 before: the host's JR misses 42% fewer; since 2026-12-09: the target's page checked by the code, kseg0/1 in kernel mode, kuseg through the TLB's recent lookups; not with a load in flight; RFE in the slot through it in the mode RFE leaves; `SGI_JITNOJR` to compare): a third fewer dispatches, the Tab5's boot as before; exits to another kuseg page and those leaving a load in flight (a delay slot's) linked through stubs made as they're linked (since 2026-12-13, `jit_rv_stub()`: the target page's mapping checked in the TLB's recent lookups, the load committed while the target block's first word is still its own, else left in flight for the dispatcher; the host's turns 37.2 -> 28.9 M, the Tab5's login ~6 s sooner; `SGI_JITNOXLINK` to compare); the dispatcher's turns counted by what ended the one before (`JIT_T_*`, `JIT_W_*` in an exit's record: `J`'s second line); code run with the caches isolated or swapped (IRIX's cache clears) in blocks of their own (since 2026-12-13: their loads and stores through the interpreter's, recorded with bit 0 of their physical address set, found and linked only in that mode; not in exact mode; `SGI_JITNOISO` to compare: the host's steps 1.90 -> 0.42 M, a play's on the Tab5 26,300 -> 13,700); a chain runs 64 clocks, 1,024 from a block or 128-byte stretch where the wait check would find no loop (`JIT_CHAIN_FAR`, `mips_wait_quiet()`, since 2026-12-13: the short chains are for IRIX's idle loop; the host's turns 28.9 -> 19.8 M with the instructions the same, the Tab5's dispatcher 9.6% -> 6.9% of the boot); docs/jit-design-2026-12-06.md), `mips_fpu.c` (the R3010 through the host's IEEE arithmetic and `<fenv.h>`; UnImp for what it leaves to the kernel), `mips_dis.c` (LLVM's syntax); the machine through callbacks with physical addresses; `test/`. Its decisions: docs/plan.md "The CPU"; undefined cases decided: docs/hardware.md |
| `tools/` | `irix_install.py` (IRIX onto a blank disk: fx, inst, the first boot; `--stage gfx` the graphics subsystems on an installed disk), `sgi_expect.py` (sgi_host as a terminal), `efs.py` (files on an IRIX disk's or CD's EFS: ls, cat, find) |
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

- **SGI's own software is the LG1 documentation** (2026-12-05): no REX
  specification is public, and what NetBSD and MAME knew covered the PROM
  only; IRIX's X server came up once the kernel's lg1.a and the X server's
  lg1.so were read (llvm-objdump; a small ECOFF reader for the kernel's
  objects) and their REX traffic traced (sgi_host's SGI_IO): XSTATE's
  colour, plane mask and logic op, AUX2's planes, the position registers,
  the VC1's DIDs and cursor, palette segment 3. Read the code that drives a
  chip before guessing its registers.
- **A CPU rule the OS breaks in normal running is the emulator's mistake**
  (2026-12-05): IRIX writes identical duplicate TLB entries thousands of
  times a minute; taking them for a TLB shutdown killed X within seconds
  (and once an install). SGI_TLBLOG's trace showed the path.
- **IRIX's own headers document LG1** (2026-12-06): /usr/include/sys/
  lg1hw.h on the installed image names every REX command bit, AUX1's and
  AUX2's (lines, shading, double buffers, the screen masks); GL's libgl.so
  (not stripped) shows how they're driven. Look in the OS's development
  headers before reverse-engineering a register.
- **The presenter reads the machine from another core: a pass must show
  one moment** (2026-12-06): GL's buffer swap runs in the retrace handler
  at the start of an emulated frame, right after the presenter was woken
  for the last one, so read live its pass mixed two frames (buttonfly's
  flight). LG1 now copies its picture at each retrace and the presenter
  pins the latest (lg1_frames(); the Archimedes and the Amiga do the same).
- **A console picture of the panel isn't a still** (2026-12-06): `lcd`
  (and `s`) stream the live picture 12 rows at a time over ~3 s while the
  presenter redraws, so a moving picture comes out torn whatever the
  panel showed. Hold the machine first (the console's `H`, then `L`/`lcd`,
  then `H`).

- **Count what the CPU runs before making it faster** (2026-12-06): the
  Tab5's 3-7% looked like a slow interpreter (~200 P4 clocks an
  instruction, true), but `SGI_OPSTAT` showed ~94% of the boot's
  instructions were IRIX's idle loop (two loads, two branches, two nops)
  waiting for the next clock tick. A skip of such loops (`mips_wait.c`) cut
  the boot and login to 260 s of machine time from 7765 M instructions to
  864 M, before any translation (docs/jit-design-2026-12-06.md).
- **A check at a fixed interval meets a loop at the same place each time**
  (2026-12-06): every 64 instructions in an 8-instruction loop, and half
  the places were a delay slot or a load's slot where the check couldn't
  start: 18% of the time skipped instead of 80%, until such a check asked
  again at the next instruction.
- **A tool reading the CPU's code must translate as the CPU does**
  (2026-12-06): `sgi_host`'s instruction reader knew kseg0/kseg1 only, so
  every user-mode instruction counted as word 0 (`sll zero,zero,0`) and
  the boot's profile showed 47% nops after the idle loop was gone. It reads
  through `mips_peek_insn()` (the TLB, no side effects) now. A disassembly
  at a run's end shows memory then, not the code that ran earlier.

- **Chained translated code hides a wait loop from a check made between
  blocks** (2026-12-07): with blocks linked, IRIX's idle loop (two blocks
  jumping to each other) ran a whole chain's time before the dispatcher
  could look for it, and the host's run took 994 M instructions instead of
  860 M. A chain that runs out of time now gets the check at once, and
  chains run 64 clocks: 868 M. Count the instructions of a run (not only
  its time) after a change to the dispatcher.
- **A translated run that differs may only be timing** (2026-12-06): the
  translator's IRIX run ended with another palette in segment 0 than the
  interpreter's, which looked like a bug; other block lengths gave other
  colours, and the interpreter with the translator's fetch timing gave the
  translator's. Interrupts taken between blocks move such races. Compare
  with the stops made exact first (SGI_JITEXACT with SGI_FETCHHIT and
  SGI_NOWAIT: the interpreter's run instruction for instruction), then
  look for a bug.
- **Generated code keeps the ABI's callee-saved registers too**
  (2026-12-07): the loads' routines took s8 in the translator's prologue
  without saving it. The host runs translated code through rvsim, whose
  registers C never shares, so every test passed; only the board's C
  could be hurt. In 2e0840d's build mips_jit_run() happened to reload s8
  before its next use (objdump), so nothing broke yet. The prologue now
  keeps s0-s11; a new register in generated code goes into its saves.
- **A chip's interrupt that only its status read ends needs a reader**
  (2026-12-07): the Seeq's transmit interrupt ends when its status
  register is read; IRIX enables it (0x0F) but reads only the HPC's copy
  in 0x34, never the Seeq. Modelled without the HPC's read, the interrupt
  stayed up once IRIX's network started: 301 s of machine time in 8 min,
  INT2 local 0 bit 3 pending and enabled. Check who reads a status
  register in the OS's driver before deciding when an interrupt ends;
  test it with the OS's own settings (t_enet now sets 0x0F).
- **Plant the bug a check guards against: the test may never reach it**
  (2026-12-07): jit_test's read-only TLB page was never written (base
  0x00400F00, offsets of +-256 stop at 0x00400FFF), so translated stores
  that ignored the D bit passed 3000 of 3000 until the base moved to
  0x00400F80. Nine other planted store bugs were caught at once.

- **A protocol's data byte can look like its sync byte** (2026-12-07):
  mouse(7)'s blocks start with 0x80-0x87, and the moves are signed bytes,
  so a move of -127 (0x81) read as a new block's start to IRIX's X server:
  the pointer stopped answering, which first looked like the X server
  ignoring the mouse while a window opened. Found only because a script
  moved the pointer in big steps. The moves now stop at -120 (esp32sun's
  Mouse Systems mouse the same). Check a framed protocol's data bytes
  against its framing.

- **The OS's boot scripts may finish the job once the hardware answers**
  (2026-12-07): the installed IRIX 5.3 had no /dev/hdsp (its install ran
  with no audio processor in hinv), and the first boot with the DSP made
  them itself: /etc/init.d/chkdev (S90, after S83audio's dsploader had
  failed) runs MAKEDEV's hdsp target when `hinv -c audio` shows one and
  /dev/hdsp/hdsp0control is missing; the next boot's dsploader then loaded
  the DSP. Read the init scripts before planning to patch a disk image.

- **A wait that interrupts come back to must be skipped across them**
  (2026-12-08): hdsp.lod's main loop polls HPC1.5's COUNTER until its
  next 1 ms round; ip12.c already let a poll stall to the next tick, but
  every SSI word (96,000 a second) ends the DSP's run and its interrupts
  return to the loop, which ran a whole turn each time: 62% of the DSP's
  instructions, half the Tab5's speed at IRIX's idle. Matching the loop's
  words and letting the core wait at its start until the tick that ends
  it, interrupts and all (`dsp56k_idle_until()`), took that away
  (48-50% -> 70-77%). A DSP profile by address (sgi_host's SGI_DSPPROF)
  found it in one run.
- **A fast path is only as fast as the loop around it** (2026-12-09):
  `fast_span()` filled a row with `memset`, but `span()` first counted the
  span's length pixel by pixel (`past_xend()` a pixel), and the pop-up
  planes' fill read and wrote each byte: the PROM's four full-screen fills
  at power-on took ~0.3 s of the Tab5's core 1 (25% of the chime's first
  1.2 s, its sound stuttering). The length worked out and the planes a
  word at a time: 1.7%. And a frame copy took both planes of a row a
  fill of one had changed: now by plane (`aux_ver`).
- **Ask what a slow stretch does before taking it for a wait**
  (2026-12-09): the PROM's "loop after the chime" (PC 0x8038xxxx, ~3 s of
  every boot on the Tab5 at ~10% of real time) was noted as a loop and
  left; `SGI_STOP` at its first instruction showed `sw zero` four to a
  turn from 0xA0000000: the PROM clearing memory through kseg1, and the
  translator sent every uncached store to C. rvsim's `RVSIM_CALLS=1`
  (calls into C by function) and SGI_OPSTAT over the window found it in
  three runs; inline, the board's clear took 0.3-0.6 s instead of 2.4.
- **A machine that changes a core's run from a callback must say so**
  (2026-12-09): a DMA's start lowered the DSP's `until` to the DMA's end
  without `attn`, so the run ended at its next look: the interpreter's
  and the translator's blocks look in different places, and the runs
  parted by 6 clocks, then the interrupts, then IRIX's sound. The DMA's
  end had always been late by up to a look. `dsp56k_end_run_at()` now.
  Compare a translator against the interpreter on a real run with input
  at fixed machine times (sgi_host's SGI_TYPE, not stdin): the instruction
  counts of both processors and the samples must come out the same.
- **A translator's share in blocks can look fine while it translates the
  same code forever** (2026-12-09): the MIPS translator ran 89% of IRIX's
  instructions in blocks on the Tab5, and its counts (`J`) said 1.57 M
  translations and 198 flushes of everything in 50 minutes of a mostly idle
  desktop: IRIX's working set (~18,000 blocks after a boot, ~6,000 at the
  desktop) never fit the table's 8,192, so each flush threw out the hot
  code and every program's start paid to translate it again (~6,000 at a
  `sfplay`'s, its sound late). Watch translations and flushes a minute at
  rest, not only the share in blocks; and count a block's bytes before
  buying memory: half were the same exit code in every block. And a
  profile that runs past the slow window shows what comes after it: 1.6 s
  from the command took in the catch-up, whose waits for the DSP read as
  the cause.
- **A task started at power-on must not read memory nothing has
  cleared** (2026-12-09): the DSP task looks for posted work in the
  machine from the moment `reserve_memory()` makes it, but the machine
  was only cleared at Start (`ip12_init()`). A reset keeps the internal
  RAM and the allocation lands where it did, so a board flashed while
  IRIX still ran (a scripted shutdown that hadn't reached the PROM) found
  the old run's "posted" flag, ran the stale DSP forever on core 0: no
  setup screen, no console (the panel black, the console's input
  blocked), the watchdog naming `dsp56k`. Cleared at allocation now. A
  scripted shutdown needs a shell in focus (typed at xdm it went into the
  login box): check the PC reaches the PROM (BFC...) before flashing.
- **A function whose samples lie evenly over its instructions is called
  too often, not slow** (2026-12-09): the wait check's instruction reads,
  moved into one function to translate a page once instead of every
  word, took 7.5% of the Tab5's core 1 alone, ~1% on each of its ~70
  instructions: no less than the three calls it replaced, since the cost
  was the reads' count (32 for every check that found no loop) and each
  call's prologue. Inline, the page's bytes kept, and a third fewer scans
  (256 quiet stretches instead of 32): ~9% -> 4.5% of core 1 while IRIX
  boots, the login ~10 s sooner. A hot spot on one instruction is a wait;
  an even spread is a count to cut.
- **Measure a code placement before paying internal RAM for it**
  (2026-12-08): the DSP's hot functions in internal RAM (19 KB, room made
  by sending ip12's cold functions to flash) changed nothing on the Tab5
  (IRIX idle 73-80% either way) and took 20 KB from the presenter's DMA
  RAM. esp32sun's 2% -> 18% was a working set the emulated RAM's traffic
  kept evicting; the DSP's idle round is small and its cost per step.
  Likewise the PROM's uncached code: interpreting it (the translator's
  "slow" case) won before the wait check backed off, lost after (57%
  translated against 46-53%). Profile again after each change.
- **Dropping the oldest code loses to dropping all of it when the
  working set doesn't fit** (2026-12-10): the 2 MB arena flushed once a
  play on the Tab5, so the arena was cut into four segments, the oldest
  dropped alone (its links undone, exact in every test). On the host's
  plays it translated more, ~12,000 blocks every play against 2,600-12,400:
  a play's code is a cycle longer than the room, so the oldest is what
  the next play needs first; a full flush at least keeps the cycle's
  start. Keeping blocks by use meets the same cycle. Measure the cycle
  (translations and flushes a play at several sizes: the host's desktop
  plays said 3 MB stops the flushes, 2.5 MB halves them) before building
  an eviction; room was the fix (2.56 MB: one flush in 16 plays, the
  made-up sound halved). And read the count meant: a first parse took
  the DSP translator's "5 flushes" from the same console line.
- **A window's profile can hold two bottlenecks in turn** (2026-12-10):
  a play's start profiled whole read as the MIPS's; cut into 0.2 s slices
  on both cores, its first ~0.85 s were the MIPS (7-10% of real time)
  and its next ~0.8 s the DSP on core 0 (4-16% idle, core 1 waiting
  55-69%), ~20% of the made-up sound. Slice the window, and profile the
  other core where one waits.
- **A shared counter that decides once must start again when it has**
  (2026-12-10): the translator counts a PC's runs in byte counters by its
  address's hash, and a translation left its counter at the threshold,
  so every other PC on it (~5 of IRIX's a counter) was translated at its
  first run: after the boot the threshold held for almost nothing, 4x the
  translations, and an experiment with thresholds of 2-16 had measured
  little. Found by counting what fills the arena (a block's runs since its
  translation: 44% of its bytes ran 16 times or fewer over nine plays),
  after buying it room twice; cleared at translation, no flush in 20
  plays on the Tab5. Before buying a cache room, count what it holds.
- **A stall moved isn't a stall removed** (2026-12-10): SW's four byte
  stores into the emulated RAM made one word store: SW's share of a
  play's start 17.1% -> 11.7%, the blocks' own code 21.2% -> 25.3%, the
  made-up sound the same: the PSRAM write's wait went to the next
  instruction that met the full write buffer. Judge a change by the
  window's time, not by the function it came out of.
- **Count the reasons before linking a kind of exit** (2026-12-13): the
  dispatcher's turns were thought to be user programs' calls across pages
  (`objectserver`'s ~7 instructions a chain); counted by what ended each
  turn, those were a tenth of the host's turns and the loads left in
  flight by delay slots twice that. Both linked through stubs: 22% fewer
  turns. And a link that commits state on its way must stay right when
  its target is dropped: the stub commits only while the target block's
  first word is its own (a drop rewrites it), else the rewritten code
  would read the new value; jit_test caught that plant only once a test
  program rewrote a jump's target on the next page.
- **Ask what a limit is for before raising it** (2026-12-13): the
  translator's chains stopped every 64 clocks, and 256 everywhere took
  three quarters of those stops away but ran 10% more instructions: the
  64 clocks were there so IRIX's idle loop is found soon. The wait check
  already knows where it would find none (blocks with no branch back,
  stretches it keeps quiet), and chains starting there run 1,024 clocks:
  the stops nearly as few, the instructions the same. A limit serving
  one check can follow what that check knows.
- **A test of when something happens must record when** (2026-12-13):
  jit_test compared the whole machine at the end, and an interrupt taken
  a few instructions late (a planted bug) left everything the same: the
  handler returns to EPC, and later exceptions overwrite it. Its handler
  now adds each interrupt's EPC into memory. Two other plants passed
  because the program's own earlier pass had changed the state the
  case needed (interrupts left on took the interrupt before the JR's
  slot), and one plant first changed nothing (a call swapped, its
  check still taken). Check that each plant changes the behaviour, then
  that the tests see it.
- **Count over the window that matters** (2026-12-13): a play's turns
  taken from `J` before and after its 10 s said 43,000 out of time, the
  largest reason; logged every 20 ms of machine time (`SGI_JITLOG`), a
  play's start had ~3,000 of them, and the rest were the idle loop's
  checks once the play was under way. And once the MIPS phase of a
  play's start was ~0.1 s shorter, its made-up sound stayed where it
  was: core 0's profile showed the DSP saturated from the moment the
  gaps come. Profile the other core before crediting one core's speed.
- **A fast path pays where its events arrive, not where the work is**
  (2026-12-14): the DSP's blocks ran ~70% of its instructions at a
  play's start, so taking the SSI's fast interrupts inside them looked
  like most of the interrupt path's cost; built and exact, it changed
  nothing on the Tab5: 55,000 of a play's ~440,000 frames arrived while
  a block ran, the rest while hdsp.lod waited idle or ran outside
  blocks. Count where the events land (a counter per path, on the
  board) before building their fast path.
- **A saturated core after the symptom isn't its cause** (2026-12-14):
  a play's made-up sound came as core 0 (the DSP) went 1-15% idle, so
  the DSP was taken for its cause and a round went into its frames.
  Counted every 100 ms on both cores, with the machine's speed and the
  speaker's made-up frames beside them, the sound was made earlier: the
  machine at 15-60% of real time while the DSP used a third of core 0;
  the saturated stretch after it ran at ~128% of real time and only
  refilled the lead. Line the symptom up with each core's load and the
  machine's speed slice by slice; a core's profile alone can't say
  which one sets the pace.
- **Count a translated instruction's clocks before cutting instructions**
  (2026-12-15): two thirds of a play's start's loads and stores came
  after another through the same register in the same block, so a
  block's pages kept by base register (exact, twelve plants, IRIX in
  lockstep) took a sixth of the host's RISC-V instructions away; on the
  Tab5 the burst ran the same ~2.5 M MIPS instructions a second and the
  boot moved within the measurement's grain: ~144 P4 clocks a MIPS
  instruction for 20-25 RISC-V instructions, 6-7 clocks each, is the
  memory's time (PSRAM: the emulated RAM, the D-cache model, the arena's
  code through one L2), and the shorter routines only moved its waits
  into the blocks. Divide the board's clocks by the host's instruction
  count first; a count cut pays only where the clocks are instructions.
  Reverted then; taken back on 2026-12-16, once the caches' words side
  by side had taken most of the data waits away, and measured with 16
  plays a boot: the blocks and routines 9% less, a play's made-up sound 141 ->
  103-109 ms (docs/jit-design-2026-12-06.md, "A block's pages by base
  register, again"). The first trial's eight plays couldn't have shown
  it: a cut that waits on another cost needs measuring again after that
  cost goes.
- **A profile shows where a core waits, not what for: count the lines**
  (2026-12-16): sampled, the D-cache model's arrays cost ~0.7% of core
  1 (the samples after its tag's load), so they were left alone; the
  P4's own cache counters (the measurement build's `DSPPM` lines) showed
  a data line read into the L1 for every MIPS instruction in a play's
  burst, two for each load and store: the model's tags and data 32 KB
  apart. Side by side, CPU-bound loads ran 15-20% faster on the Tab5,
  the boot ~15 s shorter and a play's made-up sound ~30% less.
- **Compare enough plays: one is ~100 ms either way** (2026-12-16):
  eight plays a build on two boots said the caches' change left a
  play's burst as it was (one slow play, 815 ms lost, in the new
  build's eight), and the docs said so; three boots (old, new, old) of
  16 plays each gave medians of 201, 144 and 218 ms made up, the burst
  2.7 -> 3.16 M instructions a second, the plays barely overlapping. A
  CPU-bound load (a csh loop typed into the Console, within 3% across
  boots) had shown the gain at once: measure a CPU change there first,
  and a play's start with 16 plays a boot, old-new-old, by medians.
- **A profile's slices lined up by console times can blame the wrong
  phase** (2026-12-16): sampled, the play's burst had core 1 in
  `dsp_join_from()` 12% after the caches' change (6% before), read as
  its time moving into the DSP's waits and written up so; the machine's
  own counts of those waits (`DSPPW`, at the syncs themselves) said 1-6%
  in both builds: the samples, placed by when the console's lines came
  (up to 0.2 s late), took in the catch-up after the burst, where core 1
  waits ~50%. Check a profile's story against counts kept in the
  machine before writing it down.
- **An exactness test can't see a lookup that never hits** (2026-12-16):
  the JR table's index hashed with the target's higher bits passed
  jit_test (3,000 programs, 0 different) and made the host's JR misses
  five times worse: the generated shifts carried two bits the C macro's
  `>> 2` dropped into the entry's offset, so the routine read another
  entry than the dispatcher filled, and a miss only costs a turn. A
  ten-line test of the emitted instructions against the macro over
  random addresses showed it. When generated code and C share a table,
  test their index arithmetic against each other, and count the hits.
- **Prove a change the machine shouldn't see with the interpreter's run,
  old build against new** (2026-12-16): with the emulated RAM in
  host-order words, sgi_host's translated login and plays to 175 s ran
  2,730 M instructions instead of 3,841 M (IRIX idling more), which
  looked like a broken play. The translator's course follows the arena's
  layout (where chains end, when interrupts come), and the shorter
  routines had moved it; the interpreter alone (`SGI_NOJIT`), which no
  layout touches, ran the old and the new build identically (1,733,792,144
  instructions, the same output), and the translator in exact mode
  matched the interpreter through all three plays (5,134,182,727). Run
  those two before chasing a translated run's count.
- **A repeated measurement can change what it measures** (2026-12-13): 30
  plays in a row typed into IRIX's Console; from the 17th the window was
  full and each new prompt scrolled it, ~130 ms more made-up sound a play,
  read at first as the new build's. `clear` brought it back (158-230 ms).
  Start a series from a cleared Console with fewer plays than the window
  has lines, and look at the screen when a series drifts.
- **Check that scripted input did what it was for** (2026-12-09): a day
  of the Tab5's single-play measurements typed `sfplay $f` without its
  Return (the console's `T` types only what it's given; the Return is a
  `\n`), so every "play" was IRIX echoing nine characters into its
  Console (~1 s busy, sound gaps of its own) and the lines piled up until
  the next Return ran them as one ("Undefined variable"). The numbers
  looked like a play's start (a busy second, gaps, translations) and went
  into three measurements' tables; a real one keeps the machine busy 3-4
  s. Found only when a shutdown typed after them failed. After scripted
  input look at what it changed (the Console's prompt number) before
  reading the numbers; and the keyboard follows the pointer (4Dwm's
  focus): a pointer off the Console takes the typing elsewhere.

## Working with the user

- Expects changes built, flashed and checked on the board, then a short
  report of what was verified and what wasn't.
- Commits in logical increments on `main`, pushed to
  `github.com/rlucencic/esp32sgi` (public since 2026-12-05) when the user asks.
- Keep their private data (WiFi name, IP, SD card contents) out of anything
  meant for publishing.
