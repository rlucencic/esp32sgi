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
- [ ] 64-bit register architecture.
- [x] HI and LO registers.
- [x] Program counter and branch delay slots.
- [x] Integer arithmetic and logical instructions.
- [x] Load/store instructions.
- [x] Signed and unsigned operations.
- [ ] 32-bit and 64-bit execution modes.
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

- [ ] Implement physical memory management.
- [ ] Implement virtual address translation.
- [ ] Implement MIPS TLB.
- [ ] Implement exception handling.
- [ ] Implement memory protection.
- [ ] Implement memory-mapped hardware devices.
- [ ] Implement interrupt controller.
- [ ] Implement system timers.
- [ ] Implement PROM memory mapping.
- [ ] Implement system configuration registers.

Research the SGI Indy system architecture rather than assuming generic MIPS hardware.

## 5. PROM and boot process

- [ ] Implement the necessary hardware for PROM execution.
- [ ] Support original SGI PROM firmware.
- [ ] Implement firmware console output.
- [ ] Implement PROM environment variables.
- [ ] Implement boot-device selection.
- [ ] Implement booting from SCSI disk images.
- [ ] Support firmware diagnostics where practical.

Document how to obtain legally usable firmware. Do not distribute copyrighted ROM images.

## 6. Storage

Implement SCSI storage support sufficient for IRIX installation and operation.

- [ ] SCSI controller emulation.
- [ ] SCSI disk identification.
- [ ] Basic SCSI command implementation.
- [ ] Raw disk-image support.
- [ ] Disk geometry and capacity handling.
- [ ] Bootable disk support.
- [ ] CD-ROM image support.
- [ ] Removable media support where practical.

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

- [ ] Research SGI Indy audio hardware.
- [ ] Implement audio device registers.
- [ ] Implement basic audio playback.
- [ ] Integrate audio output with the existing `sdlemu` audio system.
- [ ] Test audio with original IRIX software.

## 9. Networking

- [ ] Implement Ethernet controller emulation.
- [ ] Implement MAC addressing.
- [ ] Implement packet transmission and reception.
- [ ] Investigate host networking integration.
- [ ] Support TAP networking where practical.
- [ ] Test TCP/IP networking under IRIX.

Networking should not be required for the initial firmware boot milestone.

## 10. Operating system support

Prioritize original SGI operating systems.

- [ ] Boot SGI PROM.
- [ ] Boot IRIX from a disk image.
- [ ] Support IRIX installation.
- [ ] Test IRIX 5.x.
- [ ] Test IRIX 6.x.
- [ ] Test X Window System.
- [ ] Test desktop environment and standard utilities.
- [ ] Test networking.
- [ ] Test audio and multimedia applications.

Investigate compatibility between specific IRIX releases and Indy hardware.

## 11. Development and debugging infrastructure

- [ ] CPU instruction tracing.
- [ ] Register inspection.
- [ ] Memory inspection.
- [ ] TLB inspection.
- [ ] Exception tracing.
- [ ] Interrupt tracing.
- [ ] Device logging.
- [ ] PROM debugging.
- [ ] Disk activity logging.
- [ ] Automated CPU tests.
- [ ] Machine-level integration tests.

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
call). In sdlemu's build matrix since 2026-12-05.
Left: a Mac build.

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
- [ ] RAM.
- [ ] System controller.
- [ ] Interrupts.
- [ ] Timers.
- [ ] Memory map.
- [ ] PROM mapping.

### Phase 4 — Firmware
- [ ] PROM execution.
- [ ] Serial console.
- [ ] Firmware diagnostics.
- [ ] Boot selection.

### Phase 5 — Storage and IRIX
- [ ] SCSI controller.
- [ ] Disk images.
- [ ] CD-ROM images.
- [ ] IRIX boot.
- [ ] IRIX installation.

### Phase 6 — Graphics and peripherals
- [ ] Framebuffer.
- [ ] Keyboard and mouse.
- [ ] Audio.
- [ ] Graphics acceleration research.

### Phase 7 — Networking and optimization
- [ ] Ethernet.
- [ ] Host networking.
- [ ] Performance profiling.
- [ ] Optimization.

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

- Windows: sdlemu builds on Linux and macOS only (WSL 2 meanwhile).
- The PROM and IRIX are SGI's (now HPE's), never released for free use:
  not in git.
