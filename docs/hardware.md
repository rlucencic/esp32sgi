# The SGI IRIS Indigo R3000 (IP12) and Indy (IP24)'s hardware

Collected 2026-12-04 for the emulators, each fact with its source. Two
machines: the **IP12** (IRIS Indigo R3000, also the Personal IRIS 4D/30 and
4D/35) comes first, the first target (the slowest machine, for the ESP32-P4
Tab5); the **Indy** (IP24, with what it shares with the Indigo2, IP22)
follows. For the IP12 no SGI chip specification is public: its facts come
from NetBSD's sgimips sources (BSD licence, as documentation), the IDT R3000
manuals, the chips' data sheets, and MAME (BSD-3-Clause; compared, never
copied). For the Indy the backbone is SGI's own chip specifications (MC,
HPC3, IOC2, REX3, VC2, XMAP9 ...), internal documents marked "SGI
Confidential" that were scanned for the Linux/MIPS project in 2004 and are
mirrored on archive.org. Linux (GPL) is used for facts only. Text extracts
of every document: `~/Development/sgi-dl/2026-12-04/docs/` (`pdftotext
-layout`, beside each PDF; the 1992 R4000 preliminary manual and the
Bt445 sheet are scans without a text layer, not OCRed).

Sources:
- **[R30xx]** IDT R30xx Family Software Reference Manual 1.0 (1994; MIPS I ISA, CP0, caches, R3010 FPA): https://faculty.kfupm.edu.sa/coe/abouh/R3000.pdf
- **[R3051]** IDT79R3051 Family Hardware User's Manual (1991; the R3000A's CP0, TLB, exceptions): https://www.bitsavers.org/components/idt/risc/1991_IDT79R3051_Hardware_Users_Manual.pdf
- **[R3000A]** IDT RISC R3000A/R3001/R3051 Product Information (1991; R3000A and R3010A data sheets): https://www.bitsavers.org/components/idt/risc/1991_IDT_RISC_R3000A_R3001_R3051_Product_Information.pdf
- **[R4K]** MIPS R4000 Microprocessor User's Manual, 2nd ed. (Heinrich, 1994): https://groups.csail.mit.edu/cag/raw/documents/R4400_Uman_book_Ed2.pdf (the 1992 preliminary edition, a scan without text: http://bitsavers.trailing-edge.com/pdf/mips/R4000_Preliminary_Users_Manual_1992.pdf)
- **[R4600]** IDT 79R4600/4700 Hardware User's Manual Rev 2 (1995): http://bitsavers.trailing-edge.com/components/idt/risc/1995_IDT_79R4600_4700_Hardware_Users_Manual_Rev_2.pdf
- **[R5000]** IDT R5000 Instruction Set Reference Manual 1.0 (1996): https://erikarn.github.io/sgi/cpus/r5000.pdf (errata: https://erikarn.github.io/sgi/cpus/r5000-errata.pdf)
- **[ARC]** ARC Specification 1.2 (1992): http://bitsavers.trailing-edge.com/pdf/mips/ARC_1.2_Specification_1992.pdf
- **[MC] [HPC3] [IOC] [DMUX1] [GIO64] [REX3] [VC2] [XMAP9] [RB2] [RO1] [VDMA]** SGI's chip specifications ("SGI Confidential, Do Not Copy"): https://archive.org/details/IndyDocs (`mc.pdf`, `hpc3.pdf`, `ioc.pdf`, ...; also https://bukosek.si/hardware/collection/sgi-indy.html)
- **[ITR]** Indy Technical Report (SGI): https://erikarn.github.io/sgi/indy/IndyReport/
- **[OG]** Indy Workstation Owner's Guide 007-9804-060: https://bukosek.si/hardware/collection/sgi-indy/indy-owners-guide.pdf
- **[SCC]** Zilog Z85230/Z80230 ESCC Technical Manual (1991; the Z85C30's superset): https://www.bitsavers.org/components/zilog/_dataSheets/1991_Z85230_Z80230_ESCC_Enhanced_Serial_Communication_Controller_Technical_Manual.pdf
- **[WD]** WD33C93A Data Sheet and Application Notes (Nov 1990; lists the changes from the non-A part): https://www.bitsavers.org/components/westernDigital/WD33C93A_Data_Sheet_and_Application_Notes_Nov1990.pdf
- **[SEEQ]** SEEQ 1990 Data Book (8003 EDLC; the 80C03 sheet NetBSD cites is gone): https://www.bitsavers.org/components/seeq/_dataBooks/1990_SEEQ_Data_Book.pdf
- **[PIT]** Intel 8254 data sheet: https://www.scs.stanford.edu/10wi-cs140/pintos/specs/8254.pdf
- **[DP]** National DP8573A RTC data sheet: https://www.ti.com/lit/ds/symlink/dp8573a.pdf
- **[DS1386]** Dallas DS1386 data sheet: https://web.archive.org/web/2016id_/http://datasheets.maximintegrated.com/en/ds/DS1386-DS1386P.pdf
- **[93C56]** ST93CS56 serial EEPROM data sheet: https://erikarn.github.io/sgi/prom/ST93CS56.PDF
- **[BT445]** Brooktree Bt445 RAMDAC data sheet (a scan): https://erikarn.github.io/sgi/indy/datasheets/bt445_ramdac.pdf
- **[NB]** NetBSD, `https://github.com/NetBSD/src/blob/trunk/sys/<path>` (mostly `arch/sgimips/`)
- **[LX]** Linux, `https://github.com/torvalds/linux/blob/master/<path>` (GPL: facts only)
- **[MAME]** MAME, `https://github.com/mamedev/mame/blob/master/src/mame/sgi/<file>` and `src/devices/bus/gio64/`, `hash/sgi_mips*.xml` (compare only)
- **[SGS]** sgistuff's IRIX history: https://archive.irixnet.org/sgistuff/software/irixhistory/index.html
- **[SGI12]** sgistuff's Indigo page: https://archive.irixnet.org/sgistuff/hardware/systems/indigo.html
- **[IVF]** sgistuff's Indigo versions FAQ: https://archive.irixnet.org/sgistuff/hardware/systems/documents/indigo-versions-faq.txt
- **[SGH]** sgistuff's Indy page: https://archive.irixnet.org/sgistuff/hardware/systems/indy.html
- **[EA]** erikarn's SGI CPU/PROM notes: https://erikarn.github.io/sgi/prom/notes
- **[IAC]** IRIX Admin: System Configuration and Operation, ch. 9 (the Command Monitor): https://www.tech-pubs.net/SGI_Admin/books/IA_ConfigOps/sgi_html/ch09.html
- **[NBFAQ]** NetBSD/sgimips FAQ: https://www.netbsd.org/~sborrill/htdocs/sgimips/faq.html
- **[WP]** https://en.wikipedia.org/wiki/SGI_Indy
- **[WW]** https://winworldpc.com/product/irix
- **[IA]** archive.org items, by identifier: `https://archive.org/details/<id>`
- **[PSX]** nocash's PlayStation specifications (psx-spx; the PlayStation's CPU is an LSI R3000A licensee): https://psx-spx.consoledev.net/cpuspecifications/
- **[PROM]** the IP12 boot PROM itself (4.0.1 Rev C, Jul 9 1992, MAME's `ip12prom.070-8088-xxx.u56`), run on the emulator (`components/sgi/host`'s SGI_IO, SGI_TRACE) and read (addresses as kseg1 PCs); 2026-12-05

Not found freely: Kane and Heinrich's *MIPS RISC Architecture* (Prentice
Hall, out of print, still copyrighted); [R30xx] covers the same ISA and
CP0. No IP12 chip specification (PIC, HPC1.5, INT2, LG1/REX) is public.

# Part 1: the IP12 (IRIS Indigo R3000)

## Models

| Machine | Board | CPU clock | I/D cache | Code name |
|---|---|---|---|---|
| Personal IRIS 4D/30 | IP14 | 30 MHz | 64K/64K | Magnum |
| Personal IRIS 4D/35 | IP12 | 36 MHz | 64K/64K | Magnum |
| IRIS Indigo (R3000) | IP12 | 33 MHz | 32K/32K | Hollywood, 4DRPC, HP1 |

[MAME ip12.cpp]. All three run the IP12 kernel. The board revision register
(32 bits at 0x1FBD0000): bit 15 0 = 4D/3x family (bits 14:12 < 7: 4D/3x, 7:
VME IP12), 1 = Indigo (< 6: HP1, Indigo R3000; else HPLC, "Hollywood
Light") [NB sgimips/machdep.c, include/machtype.h]; MAME returns 0x8000 for
the Indigo [MAME]. The Indigo: one board (CPU and memory), no secondary
cache, R3010 FPU on board; sgistuff's page says an R3000A at 30 MHz,
`hinv` and MAME 33 MHz [SGI12; IVF; MAME 66 MHz / 2].

## CPU: R3000A and R3010A (MIPS I)

- `hinv` on an Indigo: "CPU: MIPS R2000A/R3000 Processor Chip Revision:
  3.0", "FPU: MIPS R2010A/R3010 VLSI Floating Point Chip Revision: 4.0"
  [IVF]: PRId 0x0230 (Imp 2, Rev 0x30, "the same as the R3000A" [R3051
  §5]; Linux: Imp 0x02 R3000 = R2000A, revision 0x20 R3000, 0x30 R3000A
  [LX arch/mips/include/asm/cpu.h]); FPU FCR0 Imp 3 = R3010 (0 = no FPU)
  [R30xx ch. 8; NB mips/include/cpuregs.h], so 0x0340 is likely.
- MIPS I: 32 32-bit registers, HI/LO, a branch delay slot, a load delay
  slot (the next instruction does not see the loaded value; `mfc0`, `mfc1`
  and `cfc1` have the same one-instruction delay, while `lwl`/`lwr` bypass
  an immediately preceding load to the same `rt` [R30xx ch. 13, App. A]; a
  completed load or `mfc0` still writes back if the instruction in its
  delay slot faults, as in [R30xx §6]'s fast UTLB refill handler), no
  LL/SC/64-bit [R30xx ch. 1-2]. `bltzal`/`bgezal` write `$31 = PC + 8`
  whether taken or not [R30xx App. A]; `jr`/`jalr` to an unaligned target
  run the delay slot and fault `AdEL` on the target fetch [R30xx App. A JR;
  R4K App. A JALR]; `RI` is raised only on undefined major opcodes and
  `SPECIAL` minor opcodes [R3051 table 2.10, §5].
- CP0 registers [R3051 table 5.2]: 0 Index, 1 Random (read-only, resets to
  63, decrements each clock through 63..8), 2 EntryLo (7:0 read 0, ignored
  on write [R30xx §6]), 4 Context (31:21 PTEBase R/W, 20:2 BadVPN R, 1:0
  0), 8 BadVAddr (R), 10 EntryHi (5:0 0), 12 Status, 13 Cause, 14 EPC, 15
  PRId; the rest reserved.
- TLB [R3051 ch. 4, §5]: 64 fully associative entries, 4 KB pages; EntryHi
  31:12 VPN, 11:6 PID; EntryLo 31:12 PFN, 11 N (uncached), 10 D (writable),
  9 V, 8 G; Random (13:8) picks among entries 8-63, never 0-7 (for wired
  entries); Index bit 31 P (probe failed), 13:8 index; Context 31:21 PTEBase,
  20:2 BadVPN. kuseg 0-2 GB and kseg2 mapped, kseg0 0x80000000 cached and
  kseg1 0xA0000000 uncached both onto physical 0-512 MB. `AdEL`/`AdES`
  outranks TLB faults and sets only `BadVAddr` (`EntryHi` and `Context`
  untouched) [R3051 table 5.6, §5]; a kuseg miss with no matching entry
  uses the UTLB miss vector, whereas a matching entry with `V = 0` uses the
  general vector [R3051 §5]. Multiple TLB matches set `Status.TS` (cleared
  only by reset) [R3051 §4].
- Status [R3051 fig. 5.4]: 31:28 CU3-0, 25 RE, 22 BEV, 21 TS (R), 20 PE
  (write 1 clears [R30xx ch. 5, 7]), 19 CM (R: 1 = miss while isolated, 0 =
  hit [R3051 §5; R30xx ch. 5]), 18 PZ, 17 SwC, 16 IsC, 15:8 IM, 5:0 KUo
  IEo KUp IEp KUc IEc (KU = 0 kernel, 1 user [R3051 §5]; an exception
  pushes the KU/IE pair stack and clears KUc/IEc, RFE pops it). Reset: KUc,
  IEc, SwC 0, BEV 1; TS 0 on TLB parts; the rest undefined (IsC too: boot
  code must clear it) [R3051 §5; R30xx ch. 3, 7].
- Cause: 31 BD (set whenever the faulting or interrupted instruction is in
  a branch/jump delay slot, taken or not, with `EPC` at the branch [R3051
  §5]), 29:28 CE, 15:10 IP (the six hardware lines), 9:8 software
  (writable), 6:2 ExcCode: 0 Int, 1 Mod, 2 TLBL, 3 TLBS, 4 AdEL, 5 AdES, 6
  IBE, 7 DBE, 8 Sys, 9 Bp, 10 RI, 11 CpU, 12 Ov [R3051 table 5.3].
- Vectors [R3051 tables 5.4-5.5]: reset 0xBFC00000; BEV 0: UTLB miss
  0x80000000, general 0x80000080; BEV 1: 0xBFC00100 and 0xBFC00180.
- Caches: direct mapped, write-through (writes go through a write buffer:
  `wbflush` reads an uncached location, or `bc0f` polls `CpCond0` [R30xx
  ch. 5, 9]); discrete R3000A external SRAM caches have a 1-word tag/valid
  per word (up to 64K entries = 256 KB [R3000A p. 8], unlike the R3051's
  4-word I-cache lines); IsC 1: loads and stores touch only the D-cache, a
  partial-word store invalidates the entry; SwC 1 swaps I- and D-cache so
  software can write and invalidate I-cache entries; sizes and tags are
  found by probing (`Status.CM` = 1 on a tag/valid miss while isolated, 0
  on a hit) [R30xx ch. 5; R3051 ch. 3, 5]. Indigo 32 KB each [SGI12; MAME].
- Reset-time mode bits (sampled from the interrupt pins: block refill sizes,
  instruction streaming, store partial, bus drive, ...) [R3000A table 3]:
  on the IP12 the PIC's MODE register shows them (below).
- Six hardware interrupt lines on the IP12 [MAME int2.cpp; NB
  sgimips/machdep.c, dev/int.c, dev/pic.c]: Int0 (IP2) FPU, Int1 (IP3) INT2
  local 0, Int2 (IP4) local 1, Int3 (IP5) 8254 timer 0, Int4 (IP6) timer 1,
  Int5 (IP7) bus error (PIC). The R3000 has no Count/Compare timer.
- Left undefined by the IDT manuals, decided for the emulator (2026-12-05,
  `components/mips`): `DIV`/`DIVU` by zero give HI = the dividend, LO =
  0xFFFFFFFF (`DIVU`, and `DIV` of a dividend >= 0) or 1 (`DIV` of a
  negative one), `DIV` 0x80000000 / -1 gives HI 0, LO 0x80000000, no
  exception: the LSI R3000A's results [PSX "Multiply/divide"; R30xx ch. 2:
  "undefined"]. `REGIMM` with rt other than 0, 1, 0x10, 0x11 takes no RI
  [R3051 §5]; what it does isn't documented anywhere found ([PSX] lists
  only the four): ours, rt bit 0 picks BGEZ over BLTZ and (rt & 0x1E) ==
  0x10 links. Whether `MTC0` writes Index's P, EPC or BadVAddr isn't stated
  ([R3051] calls Index read-write and P "set when the last tlbp was
  unsuccessful"): ours, P is tlbp's alone, EPC and BadVAddr read only. COP0
  functions other than the TLB's and RFE, `CFC0`/`CTC0`, `LWC0`/`SWC0`
  and COP2/3 with CUz set take no RI [R3051 §5]: ours, no effect (moves
  from them give 0). A TLB shut down by two matches maps nothing (its
  translations "undefined" [R3051 ch. 4]): ours, every mapped access a
  miss. Two entries alike in every bit match as one (ours,
  2026-12-05): IRIX 5.3 makes such pairs in normal running (its kseg2
  double-fault path drops a page-table page into a random entry while
  wired entry 1 holds the kernel stack; the return to user mode writes the
  same page into entry 1), thousands a minute under X; IDT's manuals put
  the danger in "contention", which identical entries can't make. Stores with the R3000A's Store Partial reset option off: not
  documented, not modelled (partial stores merge into a hit [R30xx ch. 5]).

## Physical address map (IP12)

| Address | What |
|---|---|
| 0x00000000-0x0FFFFFFF | local memory (banks placed by the PIC; vectors at 0) |
| 0x10000000-0x1EFFFFFF | VME (4D/3x; the Indigo: bus error) |
| 0x1F000000 | GR2 (Express) graphics |
| 0x1F3F0000, 0x1F3F8000 | LG1/LG2 (Entry) graphics, head 0 and head 1 |
| 0x1F400000, 0x1F600000 | GIO32 expansion slots 0 and 1 (Indigo) |
| 0x1F900000, 0x1F980000, 0x1FB00000 | HPC 3, 2, 1 (GIO cards; the first never existed) |
| 0x1FA00000-0x1FAFFFFF | PIC |
| 0x1FB80000-0x1FBFFFFF | HPC1.5 #0 and its PBUS devices |
| 0x1FBD0000 | board revision |
| 0x1FBE0000-0x1FBFFFFF | DSP SRAM (32K x 24 bits as words) |
| 0x1FC00000-0x1FC3FFFF | boot PROM (256 KB on the Indigo) |
| 0x20000000-0x3FFFFFFF | VME (normally inaccessible) |
| 0x40000000- | unused: bus error on reads, interrupt on writes |

[MAME ip12.cpp map and comments; NB gio/gio.c, hpc/hpcreg.h, gio/lightreg.h,
dev/picreg.h]. NetBSD finds IP12's `badaddr` unreliable (~1.8% false
"present") and probes 100 times [NB sgimips/machdep.c].

## PIC (Processor Interface Controller, IP12's memory controller)

The MC's ancestor for MIPS I machines [NB dev/pic.c]. 32-bit registers at
0x1FA00000 [NB dev/picreg.h; MAME pic1.cpp]:

| Offset | Register |
|---|---|
| 0x00000 | CPUCTRL |
| 0x00004 | MODE (system mode, read only) |
| 0x00008 | SYSID |
| 0x10000, 0x10004 | MEMCFG0 (banks 0, 1), MEMCFG1 (banks 2, 3) |
| 0x10100 | refresh timer (write only) |
| 0x10200 | parity error |
| 0x10204, 0x10208 | CPU, DMA-slave parity error address |
| 0x10210 | clear parity error (write) |
| 0x20000, 0x20004 | GIO slot 0, slot 1 config: 0 slave only, 1 long burst |
| 0x20008, 0x2000C | GIO arbiter burst (default 1), delay (default 0xF2) |
| 0x70000 | three-way transfer trigger |
| 0x80000-0x8000C | 3-way status, start address, mask, substitute |
| 0xA0000-0xA0014 | graphics DMA: descriptor, buffer address, length, GIO address, stride/lines, next descriptor |
| 0xA0100 | start graphics DMA |

[NB picreg.h for 0x0-0x2000C; MAME pic1.cpp comments for the rest]

- Graphics DMA as IRIX 5.3's Lg1PixelDma() uses it (lg1.a's light_dma.o,
  2026-12-06; the only user seen) [IRIX]: a chain of five-word descriptors
  in memory (the buffer's physical address; a line's byte count with
  0x2000 to memory and 0x8000 the chain's last, a whole 4096-byte page
  written as 0x40000000 with no count by lg1mkudmada(); the GIO address,
  REX's base plus a register with GO, RWAUX1 for pixels; the bytes skipped
  after each line in 31:16 and the lines less one in 15:0
  (lg1multistride()); the next descriptor's address). The kernel writes the
  first descriptor's address to 0xA0000, writes 0xA0100 to start, then
  polls SYSID bit 3 up to 50000 times a microsecond apart. Around it REX's
  CONFIGMODE is written 0x807FE000 and put back. The emulator moves the
  words at once and sets bit 3 (bit 3 cleared at the start). Without it
  the desktop's backdrop was missing in bands and, after the DMA's
  timeout, the X server stopped taking the mouse (the demos login).

- CPUCTRL: 0 refresh enable, 1 big endian, 2 D-block refill, 3 I-block
  refill, 4 graphics DMA interrupt, 5 graphics DMA sync, 6 fast refresh
  (GIO >= 33 MHz; bit 7 on PIC revisions A/B), 7 disable VME bus errors, 8
  GR2 GIO mode, 9 VME SYSRESET (resets the CPU), 10 memory read parity, 11
  slave accesses, 12 VME arbiter, 13 write bad parity, 14 watchdog enable,
  15 graphics reset [NB picreg.h; MAME]. MAME resets it to big endian only;
  NetBSD sets refresh, big endian, parity and slave [MAME; NB pic.c].
  NetBSD pats the watchdog by clearing and setting bit 14 [NB pic.c]; its
  period isn't documented.
- MODE: 1:0 D-block size, 3:2 I-block size, 4 instruction streaming, 5
  cache disabled, 6 store partial, 7 bus drive [NB picreg.h]: the R3000's
  reset mode bits [R3000A table 3].
- SYSID: 0 FPU (NetBSD "exists", MAME "1 = absent"), 2 graphics DMA error,
  3 graphics DMA done, VME read-modify-write (NetBSD bit 4, MAME bit 5),
  8:6 revision (0 A, 1 B, 2 C) [NB picreg.h; MAME pic1.cpp].
- MEMCFG: each half word one bank: 5:0 base address in 4 MB units (0x3F =
  no memory), 11:8 size, bytes = (n + 1) x 4 MB: 1 = 8 MB, 3 = 16, 7 = 32,
  15 = 64 [NB picreg.h, sgimips/arcemu.c]. MEMCFG0 31:16 bank 0, 15:0 bank
  1. MAME resets both to 0x003F003F; a smaller installed bank is visible
  only for its own size [MAME pic1.cpp].
- Parity error register: 0 graphics DMA, 1 DMA, 2 CPU, 3 VME, 7:4 bytes 0-3
  (bit 7 byte 0) [NB picreg.h].
- Memory, Indigo: 12 sockets, three banks of four SIMMs (SGI's own, as the
  4D/3x), 2, 4 or 8 MB SIMMs (8/16/32 MB a bank), 16 to 96 MB; a bug allows
  only one bank of 4 MB SIMMs [SGI12; MAME pic1.cpp]. The 4D/3x has four
  banks [MAME].
- The PROM keeps its bss and stack in physical 3.5-4 MB (pages 896-1023)
  and pages 0-1 for exceptions [NB sgimips/arcemu.c]; its reset code clears
  0xA0380000-0xA0400000 from a loop it copies to RAM [PROM].
- What the PROM does with the PIC (4.0.1 Rev C, traced on the host
  2026-12-05) [PROM]:
  - SYSID bit 0: hinv prints "with FPU" only while it is 0 (0xBFC15F44):
    set means no FPU, MAME's reading (NetBSD's name "FPU exists" is the
    other way). The emulator: 0x80 (revision C: ours, the revision isn't
    documented for the Indigo; the PROM enables refresh only on a nonzero
    revision, 0xBFC002C0).
  - MODE: hinv reads the block sizes inverted: refill words = 4 << (~MODE &
    3) for data, (~MODE >> 2) & 3 for instructions; bit 4 streaming, bit 6
    partial stores. No Indigo's value is documented: the emulator's 0x57
    (16-word I, 4-word D, streaming, partial stores; ours, the CPU model the
    same).
  - Sizing: MEMCFG0 0x0F000F10, MEMCFG1 0x0F200F30 (four 64 MB windows), at
    each bank's base 0x3366CC99 written, then 0 at +4 and +8 (so a floating
    bus can't echo the pattern), read back; then 0xCC993366 at +4, +8, +16
    MB: the first that shows up at +0 (a mirror) or doesn't read back gives
    the bank's size (32 MB at most); the banks are then placed largest first
    and empty ones set to 0x3F (0xBFC00730-0xBFC00BD4). So a bank's SIMMs
    must show again through a larger window (their missing address lines)
    and an empty bank must answer without a bus error; ours reads the
    memory bus's last word. Then an address test over all memory.
  - The parity/bus error state: the PROM writes the clear register
    (0x10210) after its probes; NetBSD's bus reset writes 0x10200. The
    emulator clears the write-timeout interrupt (Int5) on either (ours).
  - CPU control written 0x0C00 then | 0x000E, | 0x0100 when INT2 local 1
    bit 1 is clear (0xBFC002A4), | 0x0001 on a nonzero PIC revision; bit 9
    (SYSRESET) set (and a loop) when a byte read of 0xBFAA0000 after
    writing 15 there isn't 0, which a register that keeps the word never
    gives.

## INT2 and the 8254 (IP12)

Byte registers on word addresses from 0x1FB801C0, the byte at +3 [NB
dev/int2reg.h; MAME ip12.cpp umask]:

| Address | Register |
|---|---|
| 0x1FB801C3, C7 | local 0 status (R), mask |
| 0x1FB801CB, CF | local 1 status (R), mask |
| 0x1FB801D3, D7, DB | map ("VME" on IP12) status, mask 0, mask 1 |
| 0x1FB801DF | IP12: config/LEDs (NetBSD: map polarity) |
| 0x1FB801E3 | timer clear (W: bit 0 timer 0, bit 1 timer 1) |
| 0x1FB801E7 | error status [NB] |
| 0x1FB801F3, F7, FB, FF | 8254 counters 0, 1, 2, control word |

- Local 0 [MAME int2.h]: 0 GIO0/FIFO full, 1 parallel, 2 SCSI, 3 Ethernet,
  4 graphics DMA done, 5 DUARTs (both SCCs), 6 GIO1/GE/second HPC1, 7 VME
  0. Local 1: 1 GR1 mode, 3 VME 1, 4 DSP (HPC), 5 AC fail, 6 video option,
  7 GIO2/vertical retrace (LG1's vblank). A level reaches the CPU while
  status & mask is non-zero; masks reset 0 [MAME int2.cpp].
- Config register (IP12): 0 SCC clock select (external clock for port 0),
  1 port 0 RTS/TX+ select, 2 port 1 select, 3 clear (disable) vertical
  retrace interrupt, 4 power off [MAME ip12.cpp comment]. Bit 3's clear is
  active low: IRIX 5.3's LG1 code sets it (0x16 to 0x1E) just before
  unmasking local 1 bit 7, and its interrupt routine (lightRetrace())
  acknowledges by clearing bit 3 and setting it again [IRIX lg1.a]. Taken
  the other way round, the retrace latch stayed cleared from then on: no
  retrace interrupts, so a GL program's buffer swap (done by the retrace
  handler) never came and the program slept for good (buttonfly under the
  demos login, 2026-12-06).
- The PROM at reset: masks 0, 0x1FB801DF written 0x16, three bytes (2,
  0x42, 0x42) to 0x1FB801F0 (byte 0 of counter 0's word: what they do on
  the hardware isn't known; the emulator decodes INT2 by A5:2 in any lane,
  so they reach counter 0, harmlessly), the timer clear written 3 [PROM].
  It measures the CPU's clock with counter 2 in mode 2 from 10000 and a
  cached loop of 1024 instructions (0xBFC2C558, copied to RAM): hinv's "33
  MHz" and the `cpufreq` variable [PROM].
- 8254: a 1 MHz clock on counter 2 (MAME: the 10 MHz INT2 clock / 10);
  counter 2's output clocks counters 0 and 1; their outputs are the timer 0
  and timer 1 interrupts, latched until the timer clear write [NB dev/int.c
  comment; MAME int2.cpp]. NetBSD on the IP12: counter 2 divisor 8 (125
  kHz), counter 0 rate generator at HZ (its clock tick), counter 1 free
  running from 0xFFFF (the timecounter); "int2 doesn't like counting down
  from one" [NB dev/int.c]. 8254 modes and the control word: [PIT].

## HPC1.5 (IP12)

At 0x1FB80000, 32-bit registers [MAME hpc1.cpp; NB hpc/hpcreg.h]:

| Offset | Register |
|---|---|
| 0x0C, 0x10, 0x14 | Ethernet TX: current buffer, next descriptor, byte count |
| 0x20, 0x24, 0x28 | TX current descriptor, current/previous first-buffer descriptor |
| 0x2C | Ethernet interrupt delay (0x01000000 disables) |
| 0x34 | TX status/control (22 start TX DMA, 23:16 Seeq TX status) |
| 0x38 | RX status/control (14 start RX DMA, 15:8 Seeq RX status) |
| 0x3C | Ethernet control: 0 reset, 1 interrupt pending/clear, 2 normal (0 loopback), 3 RX buffer overflow |
| 0x48, 0x4C, 0x50, 0x54 | RX byte count, current buffer, next descriptor, current descriptor |
| 0x88, 0x8C, 0x90, 0x94 | SCSI byte count, current buffer, next descriptor, control |
| 0xA8-0xB7 | parallel DMA: byte count, buffer, next descriptor, control |
| 0xC0 | 7:6 revision (1 = HPC1.5), endian (NetBSD writes 0: big) |
| 0x100-0x11F | Seeq 8003 registers, byte at +3 of each word |
| 0x122, 0x126 | WD33C93A address/ASR, data (byte lane 2) |
| 0x180-0x1B7 | DSP interface (transfer count, GIO address, PBUS address, DMA control, counter, handshakes, interrupt status/mask, misc, burst) |
| 0x1BF | aux: 0 console LED / EEPROM PRE, 1 EEPROM CS, 2 SK, 3 DI, 4 DO (R) |
| 0x1C0-0x1FF | INT2 |
| 0xD00-0xD0F, 0xD10-0xD1F | SCC 0 (keyboard, mouse), SCC 1 (serial ports) |
| 0xD20-0xD2F | SCC 2 (4D/3x RS-422 ports only) |
| 0xD30-0xD3F | headphone gain MDACs |
| 0xE00-0xE7F | DP8573A clock, register n at 0xE03 + 4n |

[MAME hpc1.cpp, ip12.cpp; NB hpc/hpcreg.h, hpc/hpc.c, hpc/wdsc.c,
dev/dpclock.c, sgimips/arcemu.h; NetBSD calls 0x20 "TX current buffer
pointer" and 0x54 "RX current buffer pointer", MAME descriptor pointers]

- Descriptors: three words read by the HPC (NetBSD pads to four): word 0
  byte count (13 bits; Ethernet TX bit 31 end of packet, bit 15 interrupt;
  RX bit 31 CPU-owned buffer), word 1 buffer address (28 bits; bit 31 end of
  chain), word 2 next descriptor [MAME hpc1.cpp; NB hpcreg.h HPC1_HDD_*].
  The HPC3's order (buffer first) is the other way round [NB hpcreg.h].
- SCSI control: 0 reset, 1 flush, 4 direction (1 = device to memory), 7
  start DMA/active; writing the next-descriptor register loads the first
  descriptor; the channel stops at a buffer with end of chain [MAME
  hpc1.cpp; NB hpcreg.h]. The reset bit resets the channel "and ext.
  controller" (the WD33C93A: NetBSD's wdsc_match then reads INT in the
  ASR) [NB hpcreg.h, wdsc.c]; a flush drains the FIFO and ACTIVE drops
  (NetBSD's hpcdma_flush waits for it) [NB hpcdma.c]. NetBSD's HPC1 SCSI
  registers: 0x88 byte count, 0x8C current buffer, 0x90 next descriptor,
  0x94 control, 0x98 "DMA configuration" (MAME: "scsi pointer register"),
  0x9C the device FIFO pointer [NB hpcreg.h]. IRIX 5.3's sash reads 0x98's
  low 7 bits (as a halfword) after each transfer and does more when they
  aren't 0 [PROM: sash at 0x8070A910]; the emulator reads it 0 (its FIFO
  is always empty). Emulated (2026-12-05): DMA moves at once, the
  WD33C93A's FIFO holding what the channel can't take yet; to or from an
  address with no memory: writes dropped, reads all ones (ours).
- Ethernet (NetBSD's if_sq.c for HPC1): transmit descriptors are the byte
  count (31 end of packet, 15 interrupt when done), the buffer (31 end of
  chain), the next; writing 0x34 with bit 22 starts the channel, which
  leaves the next descriptor register at the first descriptor not done
  (the driver reclaims up to it); the Seeq's transmit status shows in 0x34
  bits 23:16, the receive status in 0x38 bits 15:8; receive descriptors
  carry an OWN bit (30); 0x3C bit 1 reads the interrupt pending and a 1
  written clears it; NetBSD's reset writes 3 then 0, the PROM and sash 5
  then 4 (bit 2: NetBSD "external loopback", MAME "normal": a
  contradiction, not modelled) [NB if_sq.c, hpcreg.h; PROM].
- Ethernet as IRIX 5.3's own driver uses it (`/usr/cpu/sysgen/IP12boot/
  if_ec2.o`, disassembled 2026-12-07; its master.d says "SGI
  Hollywood/Magnum ethernet driver"). Descriptors are 16 bytes (the
  fourth word the driver's mbuf). Receive: the driver gives a buffer to
  the HPC by setting bit 31 of the descriptor's first word, the byte count
  1586 (`ec_reset`, the refill in `if_ecintr`), and takes bit 31 clear as
  filled; the end of the chain is bit 31 of the buffer word, moved to the
  newest buffer at each refill. The buffer the HPC fills starts 24 bytes
  into the mbuf's data and the frame at 26: two bytes skipped; the frame's
  length is 1583 less the byte count left (so size - 3 - left: the two
  bytes and the status byte), the Seeq's status byte right after the frame
  (bit 5 good, else 3 short, 2 dribble, 1 CRC, 0 overflow). A frame under
  14 bytes is padded with zeros and counted an error. When the channel has
  stopped (0x38 bit 14 clear) the driver reads 0x54, the current
  descriptor, and restarts from its next one (0x50, then 0x38 = 0x4000);
  if 0x54 isn't the last one it refilled it marks that one empty (byte
  count 1583, bit 31 clear) first, a frame cut short. 0x3C bit 3 (the
  receive buffer overflow) gets a message and is written back as 0xC. The
  receive command it writes with each restart: 0x3E (every receive
  interrupt but overflow's) and the match mode. 0x2C gets
  `ec_rcvint_delay` (13333, "delay * 30ns to recv intrpt == .4ms").
  Transmit: the driver sets bit 30 of each descriptor it queues (and
  clears it as it reclaims them), bits 31 (end of packet) and 15
  (interrupt) and the buffer word's bit 31 (end of chain) on a frame's
  last descriptor, clearing the end of chain and the interrupt of the one
  before; it starts the channel (0x10, 0x20, 0x24, then 0x34 = 0x400000)
  only while it's stopped. Reclaiming: from 0x20 (the current descriptor),
  the frame it's part of to its end of packet, every queued descriptor
  before that is done; a descriptor without bit 30 there stops the walk
  (0x34 = 0, 0x10 at it). Collisions: `enet_collision` on the IP12
  (registers 0 and 1 read as a count only for an 80C03).
- Emulated (2026-12-07): a frame goes out whole when the descriptor with
  the end of packet is done (`net_send`; the Seeq's status 0x08, sent,
  read at once by the HPC into 0x34: IRIX's 8003 setting turns on all four
  transmit interrupts (TX command 0x0F, `seeq_init`) and it never reads
  the Seeq's status registers but in `idbg_ec2_dump`, so a status left
  unread held the interrupt for ever: an interrupt storm once IRIX's
  network came up, 2026-12-07);
  one comes in through `ip12_net_receive()` into the buffer at 0x50 as
  above (two zero bytes, the frame padded to 60, the status 0x30: good,
  end of frame), bit 31 cleared, the count left written back, 0x54 at it,
  0x50 at the next, the channel stopped after the end of the chain, 0x38's
  bits 15:8 the status, the interrupt at once (0x2C is its delay, bit 24
  set: none, IRIX's normal setting; taken for "off" at first, pings came
  back after ~1 s, 2026-12-07); the Seeq's status register read at
  once (the HPC writes it after the frame, so it can't stay unread and
  discard the next one: ours). A frame with no buffer waits for the host
  to offer it again; no overflow modelled, no delay (0x2C's count).
- 0x2C, the receive interrupt's delay: IRIX's `seeq_init` writes
  0x01000000 (no delay); `if_ecintr` writes `ec_rcvint_delay` (13333, x 30
  ns ~0.4 ms) only in the promiscuous mode it takes after too many
  overflows [if_ec2.o; master.d/if_ec2's comment].
- 0x130-0x13F: the parallel port's external registers (NetBSD's
  HPC1_LPT_DEVREGS at 0x132, one byte) [NB hpcreg.h]; IRIX 5.3's kernel
  writes 0x1FB80135 (0, then 3) at boot. Emulated as byte latches (ours: no
  printer).
- The PBUS: 20-bit address, 16-bit data; PROM, DUARTs, clock, the DSP (a
  PBUS master) and its SRAM [MAME hpc1.cpp].
- Audio: a Motorola DSP56001 at 20 MHz with 32K x 24 SRAM [MAME]; HPC1's
  DSP DMA and handshake registers [MAME hpc1.cpp comment; NB
  HPC1_DSP_DEVREGS]. Five stereo jacks [SGI12].
- The PROM at reset writes 9 to the DSP interface's 0x1B0, zeros to the
  MDACs at 0xD33 and 0xD37 [PROM]. Later it boots the DSP: 1 to 0x1B0, -1
  to SRAM word 0, a program copied into the SRAM (from 0x8000 and split
  across 0x8000 + n and 0x18000 + n), 8 to 0x1B0, 50 ms, then SRAM word 0
  (24 bits) must read 1 or 2 and word 1's bit 7 clear (its low byte the
  revision) for hinv's "Audio processor" (0xBFC02440) [PROM]. Without a DSP
  (an ip12_config_t with none) word 0 keeps the PROM's 0xFFFFFF: no audio
  processor. With one: "The DSP56001" below.
- **The DSP56001** (2026-12-07; esp32emu's dsp56k core, ip12.c's "The
  DSP56001" with every decision; how IRIX 5.3 and the PROM drive it, read
  from their code: docs/dsp-irix-2026-12-07.md):
  - The SRAM: one 32-bit word a 24-bit word to the CPU (0x1FBE0000); in all
    the DSP's external space (A15 not decoded: ours), Y: straight (Y:$8000
    = word 0) and X:/P: with A14 inverted (P:$E000 = word $2000), as
    dsploader's getsgiaddress() maps .LOD addresses; Y:$FFC0-$FFFF I/O.
  - The registers at 0x1FB80180 + 4i are Y:$FFE0 + i to the DSP; most are
    one register both sides use, but 0x1A0/0x1A4 (the CPU's interrupt
    status and mask) and Y:$FFE8/$FFE9 (the DSP's) can't be the same: the
    CPU sets its mask to 6 and the DSP its own to $E1, each after the
    other. Status bits clear when 0 is written to them (both drivers write
    ~bit). The CPU's interrupt: INT2 local 1 bit 4 [IP12.h VECTOR_DSP 12].
  - The DSP's interrupt sources as hdsp.lod's IRQA dispatcher needs them: a
    DMA's end, the CPU's read of HANDTX, INTPOL bit 7 rising (the program
    writes 0 then $80 to give way to its scheduler: inferred, nothing else
    writes INTPOL). Not modelled: bit 6 (no source anyone uses).
  - COUNTER: the DSP's clocks / 512 (39 kHz, ours: the real rate isn't
    known, and hdsp.lod measures it against its own clock for its 1 ms
    rounds, so any rate works). A poll (the same instruction reading it
    again with no other I/O between) waits for the next tick: the main
    loop's wait comes to ~40 turns a round instead of ~1000 (and, since
    2026-12-08, none: below).
  - The DMA: DMAWDCNT words between the physical byte address GIOADDM:L
    (big-endian 32-bit words) and SRAM word PBUSADD; to memory sign-extended
    when MISCSR bit 6 is set (hdsp.lod's $48 for the audio rings: their
    samples come back as the AL's int32s), else zero-extended; 16 + 3 DSP
    clocks a word (ours).
  - The audio chip on port B (PB12-8 register, PB7-0 data, PB13 /RD, PB14
    /WR; written as /WR falls: SGI's code holds the data through the
    strobe, so either edge works): register 5 the revision, 10 here (ours:
    any value with bit 7 clear passes the PROM; hinv shows it), register 8
    $F3 (the two events hdsp.lod's init waits for pending; /IRQB never
    asserted: no AES input), register 10 the output rate (hdsp.h's
    HDSP_RATE_* codes: bits 3-2 48 kHz, 44.1 kHz or the AES input's clock,
    bit 1 x 2/3, bits 6-4 / 1-8). The PROM sets $8D, the AES clock with
    nothing on the input: taken as 48 kHz. Its start-up chime then plays a
    C major arpeggio at 258, 328, 387 and 527 Hz (FFT, 12 Hz bins:
    C4-E4-G4-C5 are 262, 330, 392, 523); at 44.1 kHz it would be 8% flat.
  - The converters: one 24-bit word an SSI frame, two frames a stereo
    sample (the first after TE left, IRIX's interleaving), the sample bits
    23-8, at 2 x the rate; scaled for the speaker by the MDACs (0-255
    linear, Y:$FFFD left as IRIX's left gain goes there, $FFFC right).
    Receive: silence at the output's rate (register 9 not followed).
  - Time: the DSP at 20 MHz [MAME], run up to the CPU at least every
    millisecond of machine time (its own round) and before every CPU access
    to its registers or SRAM. Every 100 us cut IRIX's idle loop skips into
    ten times as many and cost the CPU 15% more instructions.
  - Cost (sgi_host on the Linux PC, IRIX 5.3 booted and idle, 150 s of
    machine time): 51.7 s on the host against 42.1 s without the DSP. With
    hdsp.lod loaded the DSP ran ~1.4 M instructions a second of machine
    time: two SSI interrupts for each of 96,000 words a second, the SCI
    timer's at 19.5 kHz, and above all (62%) the main loop's COUNTER poll,
    a turn of 6 instructions after every word's interrupts; gprof: 27% of
    the host's time in the DSP. On the Tab5 (2026-12-08) that was the
    whole of core 1 and IRIX's idle at 48-50% of real time instead of
    100%.
  - The main loop's wait (2026-12-08): ip12.c matches the loop's 8 words
    around the COUNTER read (CLR B / MOVE Y:$FFE5,B1 / SUB A,B / MOVE B1,B
    / TST B / JLT back: it leaves once COUNTER - A1 - (A0 != 0), 24 bits,
    is positive), works out the tick that ends it and has the core wait at
    the loop's start until then (esp32emu's `dsp56k_idle_until()`):
    interrupts taken as usual come back to the waiting, a change to A or a
    reset ends it. Other code runs as it is. The DSP's instructions at
    IRIX's idle: 0.47 M a second (the SSI's interrupts and the rounds'
    work); during sfplay 0.75 M; the PROM's chime 3.2 M (its oscillators:
    real work). sfplay's samples and the chime the same bit for bit; the
    host's 200 s boot and idle 48 s instead of 53.
  - On the Tab5 (2026-12-08, with the wait, the arbitration kept per IPR
    and a fast interrupt's two words in one step): IRIX idle with hdsp.lod
    at 73-82% of real time (100% without it), core 1 ~85% in the DSP: ~830
    P4 clocks a DSP instruction, mostly per step and per SSI word (96,000
    a second), not in any one place. The DSP's hot functions in internal
    RAM (~19 KB) made no difference (73-80% either way) and cost the
    presenter 20 KB of DMA RAM: left in flash.
  - Its faster interpreter (2026-12-08, the same day, esp32emu's dsp56k:
    the run's short way, decoded forms, a short path for interrupts and the
    idle wait; its CLAUDE.md row): the console's `D` (dsp56k_bench.h, the
    loads of IRIX's idle and of a chime-like synthesizer) 2,260 -> 1,654 P4
    clocks an SSI word and 484 -> 245 clocks a DSP instruction; sgi_host's
    DSP time 40% less (the PROM's first 12 s 686 -> 414 M host clocks, IRIX
    to 200 s 11,988 -> 7,043 M); sfplay's samples and the chime the same bit
    for bit. On the board IRIX's idle with hdsp.lod 93-102% of real time,
    a 5.5 s 22.05 kHz sound playing 73-80%. Sound made in machine time plays as slowly as the machine
    runs: the chime needs ~5 M DSP instructions a second (its oscillators),
    still several times what the P4 manages, so it plays slow on the board.
  - Playing sound in real time (2026-12-08, the user's request; measured
    by sfplay of newaudio.aifc 16 times over in one process, ~80 s, `set
    f=...; sfplay $f $f ...`: the console's T keeps 256 characters):
    - The core (esp32emu's dsp56k, its CLAUDE.md row): hdsp.lod's commonest
      words by their own code (X:/Y: moves by register indirect, absolute
      and short absolute, MOVEP with the SSI's registers, JSET/JCLR,
      JMP/JSR/Jcc, MOVEC with M0-M7), a decoded word a P: address
      (`dsp_ops`), the run's fields where one load reaches them, and its
      modulo addressing without the ROM's `__clzsi2`: `D` 1,654 -> 1,284
      clocks an SSI word, 191 -> 166 RISC-V instructions a DSP
      instruction. With the 8254's 64-bit divisions done in 32 bits
      (pit8254.c's `div_small()`: libgcc's took ~2% of core 1), playback
      ~82% -> ~90%, core 1 still full: ~65% DSP, ~20% MIPS.
    - The DSP on core 0 (`ip12.h`'s `dsp_wake`, main.c's `dsp56k` task,
      ip12.c's "The DSP on another core"): core 0 was 96% idle while IRIX
      played. The CPU's periodic sync (every emulated ms) posts the DSP's
      run up to the CPU's clock and goes on; a CPU access to the DSP's
      registers or SRAM (~100 a second while playing: the hdsp driver's
      interrupt) waits for that run and has the rest run there too (the DSP
      ran at 0.68 instructions a clock on core 0, 0.51 on core 1). What the
      DSP's side does to the CPU's (its interrupt, translated code a DMA to
      memory overwrote) waits for the CPU's next look: up to a quantum
      later than in step. sgi_host's `SGI_DSPTHREAD=1` runs it the same way
      on a thread: sfplay's samples bit for bit as in step; with three
      plays the same samples but for the files' joins (the first file
      played 5 ms more of its tail before the next started). The task spins
      150 us for the next post before it blocks: notifying it each time
      cost ~10 us on each side and the cores took turns (frames 12-16.7 ms
      instead of under 12; esp32emu's lessons).
    - The emulation 300 ms further ahead of the speaker (main.c's
      `AUDIO_LEAD`, the ring 683 ms): the time between IRIX's bursts (frames
      of 50-300 ms: sfplay's start, paging in the Tab5's 16 MB, translating
      code, disk reads) banked for them. The speaker's gaps (the console's
      status line, `sound gaps`, ms since power-on) in 48 s of steady
      playback: none ahead 4.3 s, 200 ms 0.2 s, 300 ms 22-44 ms; the final
      build: a 16-file sfplay's last 90 s no gap, the first after a boot
      0.6 s of short ones in 85 s. sfplay's start runs at 40-45% for ~10 s
      (the MIPS: translated code, the interpreter, TLB refills), silence
      meanwhile. Sounds come ~1/3 s after the machine makes them; the
      keyboard's beeps and clicks (a chip of the keyboard's own) are
      added as the speaker's task takes the sound, at its present, not
      the ring's (sgikbd.h's `sgikbd_beep_left()`, `sgikbd_voice()`).
    - Where the time goes in steady playback (2026-12-08, the profiler
      with the Tab5's ROM named right): core 0 ~75% in the DSP, ~12%
      idle; core 1 ~65% waiting for it (`dsp_join()`), the MIPS's
      translated code and interpreter, the 8254 ~3%. The ROM's
      `ets_delay_us` (3% at times) is ESP-IDF's SD driver polling the
      card after a write. Three 64-bit divisions (libgcc's, ~1% of core
      1) gone: `ip12_audio_render()`'s per output frame, the TLB's Random
      register at each TLBWR, the keyboard's time at each event.
  - The DSP's translator (2026-12-08, the user's request; esp32emu's
    dsp56k_jit.c and its CLAUDE.md row): the internal P: RAM's straight
    code into RISC-V on core 0 (main.c: 512 KB of PSRAM for its code; ip12.h's
    `dsp_jit`), and the MIPS's countdown loops passed whole (mips_wait.c).
    The console's `D` with the translator: the synthesizer 231 -> 61 P4
    clocks a DSP instruction. The chime: its 8.7 M instructions run in
    blocks (the voices, the SSISR polls, the TX writes), its main part at
    ~90% of real time instead of 62% (the console's `i` polled every
    0.45 s after a reset: the speaker filling 7-10%); its first ~0.9 s
    the machine nearly stops with the DSP idle: the PROM draws its screen
    then and LG1's per-pixel path (`rex_go`, `pixel_put`, `colour_at`)
    takes core 1. IRIX's hdsp.lod runs mostly from external P: (not
    translated then: ~15 M of its instructions in blocks over a 100 s
    sfplay; since 2026-12-09 it is, below), the speaker's gaps as before
    (~1 s, the first play after a boot).
    sgi_host's `SGI_DSPJIT=1`: the chime's samples and the DSP's clock the
    same as without; IRIX's sfplay the same samples with and without, in
    step and threaded.
  - The chime's start, and the DSP's plumbing (2026-12-09): measured on the
    board by a reset (the console's `r`), then `i` every 0.1 s until the
    PROM's loop after the chime (PC 8038xxxx): the real time to it and the
    speaker's gaps meanwhile (four resets each):
    - before: over at 2.7-3.0 s, gaps 690-920 ms;
    - the SSI's words inside the DSP core's runs (esp32emu's
      `dsp56k_ssi_frames()`: `hd_ssi_slot()` its frame callback, at the
      first instruction boundary at or past each word's clock as before;
      `dsp_run_to()` runs to the DMA's end and the target only), blocks
      taking the frames themselves and going on into each other (the next
      block, a JMP's target, the DO loop's start): `D`'s synthesizer 61 ->
      42 P4 clocks a DSP instruction, the chime's runs through the
      dispatcher a sixth: gaps 700-773 ms, unchanged. Every gap came in the
      first ~1.5 s (the chime's main part already without any), the PC on
      the PROM's REX GO of a full-screen fill (BFC1E758);
    - LG1's fills (lg1.c, below): over at 2.4 s, gaps 240-390 ms. Core 1
      over the first 1.2 s: `rex_go` 25.5% -> 1.7%, the frames' copies
      (`memcpy`) 13.5% -> 7.1%.
    What's left: from ~0.6 to 1.2 s after the reset the PROM's own work
    (its diagnostics, graphics) and the chime's DSP share the time: core 1
    waits for the DSP ~37% (`dsp_join()`), core 0 ~70% in it, the
    presenter the rest. The chime's samples and the DSP's 49,270,650
    instructions over sgi_host's first 14 s the same throughout; IRIX's
    sfplay the same samples (threaded, translated); a 16-file sfplay on the
    board steady at ~100% as before.
  - hdsp.lod's own code translated (2026-12-09, the user's go-ahead for
    "blocks from external memory"): ip12.c names the SRAM as the DSP's code
    memory (esp32emu's `dsp56k_code_memory()`) and reports every write into
    it that doesn't come from the DSP: the CPU's through 0x1FBE0000, HPC1.5's
    DMA (a chunk at a time), the DSP's bus page Y:$FF00-$FFBF, the power-on
    clear (`dsp56k_wrote()`). The translator then makes blocks from P:$D000-
    $EFFF as from the internal P: RAM (its pages taken by the fetch map;
    the DSP's own data writes into a page it took go the slow way and drop
    the blocks made from the word). hdsp.lod patches its own code: the
    DMA-done handler ends in `JMP >$0` at P:$E56C, its target written by
    `MOVEM A1,P:>$E56D` before each DMA step (four continuations, ~30,000
    writes a play); each dropped and remade the block (44,128 blocks made,
    43,068 dropped over three plays) until the translator learnt to leave a
    word the program keeps writing out of its blocks (after 4 drops; the
    machine's writes don't count). sgi_host, three plays of newaudio.aifc
    typed at fixed machine times: 69.7% of the DSP's instructions in blocks
    while it plays (the previous build 15.3%), 38.8% at idle; 219 blocks;
    the samples and both processors' instruction counts the same with and
    without the translator. Two bugs on the way, both found by comparing a
    real run: the translator compared a block's last address with LA as an
    `addi` immediate, fine below $0800, and at the PROM's $E033 the DO
    loop never ended (the chime silent, IRIX waiting for the DSP); and a
    DMA's start lowered the DSP's run end (`until`) without `attn`, so the
    run ended at its next look, which the interpreter and the blocks take
    in different places (6 clocks apart here): `dsp56k_end_run_at()` now,
    the DMA's end exactly at the first instruction boundary past it in
    both. The Tab5, a 16-file sfplay after a boot (status lines; core 0
    profiled five times while it plays, 2 s, averaged), the previous build
    against this one: core 0 idle 9.0% -> 16.0%, the DSP's interpreter
    (`jit_words`) 33.7% -> 8.7%, but the dispatcher (`jit_run`) 1.0% ->
    6.7%, words handed from blocks to the core (`jit_one`) 7.3%, the
    translated code ~2% -> ~7%: the DSP's whole share down a few points
    only. hdsp.lod's blocks are short (the dispatcher's entries ~6
    instructions each; $E59F one, before the patched JMP) and its DMA
    interrupt handler's register save and restore ($E545-$E568: MOVEC of
    M0/M1 to and from memory, L:$B000 with X:'s 4 wait states) goes to the
    core word by word (~55% of the words handed over). The playback at
    ~100% of real time with no gaps after its start either way, its start
    (~10 s at 40-45%: the MIPS) ~5 s of gaps either way. (A single 0.4 s
    profile had shown 8% -> 33% idle: too short to go by.)
  - The DMA interrupt handler's save and restore translated (2026-12-09,
    the user's request): $E545-$E558 saves R0, M0 (`MOVEC M0,Y:>$C149`),
    N0, R1, M1, N1, A2, B2 to Y:$C148-$C14F (`MOVEC #>$FFFF,M0` first, so
    its (R0)+ is linear), A10 and B10 to L:$B000/$B001 (X:'s half with the
    BCR's 4 wait states), then `MOVEC M0,M1`; $E55A-$E569 restores them.
    The translator now takes MOVEC to and from M0-M7 itself (immediates,
    memory, another register), an address a word holds with its page's
    wait states counted as it translates, and the M values the block's own
    MOVECs set (whatever the interrupted code left in M0). sgi_host, three
    plays (68 s): words handed from blocks to the core 1,436,742 ->
    601,013, every one left an access to HPC1.5's registers through the bus
    (Y:$FFE0-$FFEC: COUNTER at $FFE5, the DMA's at $FFE0-$FFE4 and $FFE8,
    $FFEC); 75 s against the interpreter: the WAVs and both processors'
    instruction counts the same. The Tab5, the same 16-file sfplay and
    five profiles of core 0: `jit_one` 7.3% -> 3.4%, idle 16.0% -> 19.1%
    (LG1's drawing, 3.1% before, didn't show this time: not all of that is
    the DSP); the playback as before (~4.6 s of gaps in its first ~10 s at
    ~40%, the MIPS; then ~100% with none).
  - A play's start on the Tab5 (2026-12-09): core 0 idle 47% while core 1
    waits for the DSP 17% (profiles from 0.4 s after the command): the
    cores take turns at the periodic sync (every DSP_QUANTUM_US of the
    CPU's time it waits for the last posted run, then posts the next).
    The console's `J` counts the waits and their spins, at the periodic
    sync and at the CPU's accesses (HANDTX, CINTSTAT, the SRAM). Leaving
    a posted run going for up to 3 ms instead was tried and not kept; its
    plays were typed without their Return (TODO.md), so its numbers are
    of IRIX echoing a command, and the timeline below shows the handover
    isn't what a play's start waits on. sgi_host with SGI_DSPTHREAD=1
    (as the Tab5) plays the same sound as in step but shifted by a few
    frames here and there in each play (three plays of newaudio.aifc:
    120,726-120,903 frames each, against the in-step run's
    120,726-120,880), with or without that lag;
    the chime the same frame for frame. A timeline of the handover (each
    post, run and wait with its microsecond; three play starts): a run
    starts 2 us after its post, 1 ms of the DSP takes core 0 ~570 us;
    the play's start is ~0.5 s at 0.2-0.65 of real time, then ~0.6 s at
    0.05-0.1 with core 1 running the MIPS flat out (IRIX's burst, ~45 ms
    of machine time, core 1 not waiting), then a catch-up at 1.0-1.5 of
    real time that the DSP limits. The made-up sound comes mostly from
    the MIPS's burst outrunning AUDIO_LEAD; the catch-up starts below real
    time and adds ~20% (2026-12-10: core 0 4-16% idle there, the DSP
    taking ~0.75-0.8 ms of core 0 an emulated ms in steady playback:
    docs/jit-design-2026-12-06.md, "A play's start by phase").
    A longer lead doesn't help (300, 400, 500, 600 ms: 651, 692, 572, 539
    ms a play on average, six real plays each, every one 277-1135 ms),
    and the made-up sound is nearly all before the sound begins: a later
    start, not a dropout (ten plays, a measurement build sorting the
    speaker's made-up frames by whether the frames before them were
    silent, the DSP's silence being zeros: 5.9 s before the sound, 109 ms
    inside it, in four of the ten plays, 4-58 ms each).
  - Checked: the PROM's probe (hinv "System option: Audio processor,
    revision 10"), its chime (above), IRIX 5.3: /etc/init.d/chkdev makes
    /dev/hdsp once hinv shows the audio processor (MAKEDEV hdsp), and
    /etc/init.d/audio's dsploader loads and starts hdsp.lod at the next boot (HDSP_ACTIVATE's wait for
    HANDTX $FFFF ends), and `sfplay /usr/lib/tour/sounds/action.aiff` (16
    kHz stereo) comes out of the converters as the file's samples x 128 /
    256 (the MDACs at IRIX's default 128), bit for bit, but for its last
    83-211 frames (5-13 ms; three plays): silence, as much as the DSP's own
    512-word ring may still hold when sfplay closes and IRIX frees the
    ring. Whether a real Indigo loses them too isn't known.
- Up to two more HPC1.5s on GIO cards (E++ Ethernet, GIO32 SCSI) at
  0x1FB00000 and 0x1F980000, interrupting through INT2 local 0 bit 6 [NB
  hpc/hpc.c].

## Serial ports, keyboard and mouse (IP12)

- Two Z85C30s (three on the 4D/3x) at 0x1FB80D00, 0x1FB80D10 (0x1FB80D20);
  in each: +3 channel B control, +7 B data, +0xB A control, +0xF A data [NB
  dev/zs.c (struct zsdevice, B first)]. Clocks: PCLK 10 MHz, RTxC 3.6864 MHz
  [MAME ip12.cpp]; NetBSD's baud generator assumes 3.672 MHz [NB dev/zs.c].
  Baud: time constant = clock / (2 x baud x clock mode) - 2 [SCC]. The
  PROM sets port 1 (SCC 1's channel B: confirmed, it writes there) to WR4
  0x44 (x16, one stop bit), WR11 0x50 (both clocks from the baud rate
  generator), WR12/13 10, WR14 0x01 (the generator from RTxC): 9600 baud
  exactly with 3.6864 MHz (9562.5 with NetBSD's 3.672): the emulator takes
  3.6864 [PROM]. It resets all three SCCs with WR9 0xC0, the 4D/3x's third
  too, which an Indigo hasn't; on an Indigo (board revision bit 15) it also
  writes WR5 0x6A to SCC 0's channel A (the keyboard's: Tx, RTS) [PROM].
- SCC 0: channel A the keyboard, channel B the mouse [MAME; NB
  dev/zs_kbd.c, zs_ms.c]. SCC 1: the two Mac-style 8-pin DIN serial ports,
  NetBSD's tty0 on channel B, tty1 on A ("the first serial port is actually
  attached to the second channel") [NB dev/zs.c]; the PROM's `serial(0)`
  console is port 1. Both SCCs share INT2 local 0 bit 5 [MAME].
- The DUARTs are Zilog Z85130 ESCCs, not Z8530s (2026-12-05) [PROM;
  IRIX]: the PROM's DUART test (0xBFC05020, run at power-on as `duart -i1`:
  its "Keyboard/Mouse diagnostic") writes WR15 0x01, WR7 0x40 (WR7' with
  its extended read bit) and reads RR14 on SCC 0 A and SCC 1 B; anything but
  0x40 fails the test ("Z8530 IS BEING USED INSTEAD OF Z85130", printed in
  verbose mode only). Then, on channel 1 (SCC 0 B, the mouse's), it sends
  nine bytes (FF 55 33 0F F0 CC AA 00 01) at each of nine rates (38400 down
  to 300; time constants from 3.672 MHz) in local loopback (WR14 bit 4) and
  reads each back by interrupt (WR1 0x10, WR9 0x08, INT2 local 0 bit 5)
  [PROM]. IRIX 5.3's sduart driver does the same WR7' check (WR7' 0x60),
  then fills the ESCC's four-byte transmit FIFO on each interrupt (WR7' bit
  5: the interrupt when the FIFO is empty): a Z8530 with one buffer lost
  three characters in four [IRIX, traced 2026-12-05]. What the ESCC adds
  [ESCC]: WR7' through WR15 bit 0, its extended read (WR7' bit 6: RR4, RR5
  read WR4, WR5; RR9 WR3; RR11 WR10; RR14 WR7'), WR7' 0x20 after a reset,
  the 4-byte transmit FIFO (RR0's TBE while its entry is free; the
  interrupt when the FIFO is empty, WR7' bit 5, or as its top entry frees),
  local loopback ("the internal transmit data is tied to the internal
  receive data and RxD is ignored"), an 8-byte receive FIFO. Emulated in
  `escc.c` over esp32emu's Z8530 (not the receive FIFO's depth).
- Keyboard: IRIX 5.3's keyboard(7) is SGI's specification [IRIX:
  /usr/share/catman/a_man/cat7/keyboard.z, read with tools/efs.py]: 600
  baud, 8 data bits, odd parity, one stop bit; one byte per key transition,
  bit 7 set for an upstroke; codes 0-109 (its tables; NetBSD's
  wskbdmap_sgi.c agrees, with 0x3C BACKSPACE where it says Delete), 110
  then the DIP switch's byte answering a configuration request; 111
  "GERlessThan". Control bytes: bit 0 clear, control A (bits 1 short beep
  0.2 s, 2 long beep 1 s, 3 click disable, 4 return the configuration, 5
  ds1 NUM LOCK, 6 ds2 CAPS LOCK, 7 enable auto-repeat: after 0.65 s, 28 a
  second, not for keys marked "!!"); bit 0 set, control B (1 complement ds1
  and ds2, 2 ds3 SCROLL LOCK, 3-6 ds4-ds7, the lights L1-L4). A Key Tronic
  design: an 8031, its 8 KB ROM (MAME's "17159 key_tronic"), the DIP switch
  read and returned, not used by the keyboard [MAME kbd.cpp]. The PROM's
  probe (0xBFC10214, for the graphics console): sends 0x10, wants 110 and a
  byte below 16 (the layout; 0xAA instead marks an older keyboard), then
  sends 0x11, 0x21, 0x41, 0x01 (the lights) and 0x82 (auto-repeat, a short
  beep); a break on the keyboard's line prints "Warning: keyboard cable
  problem" [PROM]. The emulator's DIP switch: 0 (ours: the US layout).
- The keyboard's beeper (2026-12-07, `sgikbd_sound()`): a square wave
  while a beep lasts (0.2 or 1 s), a 2 ms burst of it for each key pressed
  while clicks are on (they are at power-up: control A bit 3 turns them
  off). Its pitch isn't documented: ~2 kHz, ours. The PROM's probe beeps
  once (its 0x82) and leaves clicks on: each key at its menu clicks
  (checked in sdlsgi with SDL's disk audio driver: 209 ms and 2.1 ms at
  2005 Hz).
- Mouse: IRIX 5.3's mouse(7) [IRIX]: 4800 baud, 8N1; a five-byte block on
  any change of position or buttons: sync 10000LMR (0 pressed), X1, Y1, X2,
  Y2, signed, positive right and up [NB dev/zs_ms.c agrees]. A move byte of
  -121 to -128 (0x80-0x87) reads as a block's start to IRIX's X server: a
  move of 127 down sent as -127 (0x81) lost that block and the pointer
  stayed put (2026-12-07, sgi_host's SGI_MOUSE). The emulator sends at most
  120 left or down a byte, the rest in the next block (ours).

## Clock and NVRAM (IP12)

- DP8573A real-time clock (MAME models it as a DP8572A), 32.768 kHz; byte
  registers at 0x1FB80E03 + 4n [NB dev/dpclock.c; MAME]. 32 registers: main
  status (bit 6 register select between the control bank and the
  counters), the counters 0x05 1/100 s ... 0x0B year, 0x0E day of week,
  compare RAM 0x13-0x18, time save 0x19-; BCD [DP; NB dev/dp8573areg.h].
- Year: NetBSD's base is 1940, years before 1985 stored as year - 1970
  [NB sgimips/clockvar.h]. IRIX 5.3 reads the counter as years since
  1970: with 86 (2026 by NetBSD's rule) its miniroot showed "Fri Oct 29
  10:32:49 PDT 1920", 2056 wrapped in 32 bits; with 56 the right date
  (2026-12-05). The emulator stores year - 1970.
- NVRAM: a 93C56 serial EEPROM (128 x 16) on HPC1's aux register [MAME
  ip12.cpp; NB sgimips/arcemu.h; 93C56]. Read: 11-bit command 0xC000 | (n
  << 5) (start, READ, 8-bit address), then 17 clocks for a dummy 0 and 16
  data bits; word n's high byte is NVRAM byte 2n [NB sgimips/arcemu.c].
  Layout (bytes) [NB sgimips/arcemu.c, struct arcemu_nvramdata]:

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | bootmode (`c` normal, `d` diagnostics [MAME]) |
| 1 | 1 | state |
| 2 | 16 | netaddr |
| 18 | 5 | lbaud (console baud) |
| 23 | 5 | rbaud (remote baud) |
| 28 | 1 | console (`d`/`s` serial, `g` graphics, `G` graphics with logo) |
| 29, 35, 41 | 6 each | sccolor, pgcolor, lgcolor |
| 47 | 1 | keydb |
| 48 | 1 | pad |
| 49 | 1 | checksum |
| 50 | 1 | diskless |
| 51 | 1 | nokbd |
| 52 | 50 | bootfile (e.g. `dksc(0,1,8)sash`) |
| 102 | 17 | passwd |
| 119 | 3 | volume |
| 122 | 6 | Ethernet address (08:00:69:...) |

  The checksum (the PROM's, 0xBFC0B860; checked against what it writes):
  from 0xA5, for each of the first 64 words its two bytes XORed in (word
  24's high byte alone: its low byte is the checksum), then the byte
  rotated left one bit. Valid also needs `state` (byte 1) & 0x56 nonzero:
  the PROM writes 'V' (0xBFC01238) [PROM]. Its defaults over a bad NVRAM:
  bootmode `c`, state `V`, netaddr `192.0.2.1`, lbaud `9600`, rbaud `1200`,
  console `g`, keydb `d`, pad 0xFF, diskless `0`, bootfile
  `dksc(0,1,8)sash`, volume `128`; the Ethernet address and words 64-127
  left as they were [PROM]. The emulator's new NVRAM: these with console
  `d` and an 08:00:69 address.

## Graphics (IP12)

- Options: Entry (LG1, LG2: an 8-bit framebuffer, VGA HD15 port) and
  Express (GR2: XS, XS24, XS24Z, XZ, Elan); servers without graphics
  [SGI12; IVF]. Express added in IRIX 4.0.2 [SGI12].
- LG1/LG2 ("Light", Entry, Starter): 1024 x 768, 8 bits per pixel, 60 Hz
  [NB gio/light.c]; REX (the REX3's precursor), VC1 (timing, cursor), LUT1
  palette (MAME uses a Bt479), 1 MB VRAM (8 x TC524256 256K x 4) [MAME
  light.cpp]. Board revision < 2: LG1, else LG2 [NB light.c].
- REX registers at 0x1F3F0000; +0x0800 on a register issues GO (starts the
  command) [NB gio/lightreg.h; MAME light.cpp]: 0x00 command, 0x04 aux1,
  0x08 xstate, 0x0C XSTARTI, 0x10 xstartf, 0x14 xstart, 0x18 xendf, 0x1C
  YSTARTI, 0x20 ystartf, 0x24 ystart, 0x28 yendf, 0x2C xsave, 0x30
  minorslope, 0x34 XYMOVE (x << 16 | y), 0x38/0x40/0x48 COLORREDI/GREENI/
  BLUEI (0x3C/44/4C fractions), 0x50-0x58 colour slopes, 0x5C COLORBACK,
  0x60 ZPATTERN, 0x64 lspattern, 0x68 lsmode, 0x6C aweight, 0x70/74
  rwaux1/2, 0x78 rwmask, 0x7C/80 smask0/1, 0x84 XENDI, 0x88 YENDI.
  Configuration page from 0x4790: smask2-7, 0x47A8 aux2, 0x47D8 diagvram,
  0x47DC diagcid, 0x47E4 wclock/revision, 0x47E8 DAC (LUT1), 0x47EC
  configsel (4 VC1 low address, 5 high address, 6 VC1 system control),
  0x47F0 VC1 data, 0x47F4 togglectxt, 0x47F8 configmode (bit 0 busy),
  0x47FC xywin (screen x, y offset) [MAME light.cpp; NB lightreg.h]. The
  DAC and VC1 ports go through an 8-bit latch: write the byte without GO,
  then a GO access moves it to the device (reads the other way) [MAME].
- Command word: 0 DRAW (else NOP), 3 BLOCK, 4 LENGTH32, 5 QUADMODE, 7
  XYCONTINUE, 8 STOPONX, 9 STOPONY, 10 ENZPATTERN, 19 LOGICSRC (copy from
  XYMOVE's offset), 23 ZOPAQUE, 24 ZCONTINUE, 31:28 logic op (3 = source)
  [NB lightreg.h; MAME].
- How the PROM draws (the commands MAME implements so that the PROM's
  output works): 0x30000329 fills a rectangle (XSTARTI..XENDI x
  YSTARTI..YENDI) with COLORREDI; 0x30080329 copies one (scrolling);
  0x300005A1/A9/B9 draw up to 32 pixels from XSTARTI where ZPATTERN's bits
  (MSB first) are set: one glyph row, the next row with BLOCK [MAME
  light.cpp]. NetBSD's console does the same (fill, copy, ZPATTERN rows)
  [NB light.c]. MAME: the PROM's output and diagnostics work, IRIX's X
  server does not [MAME light.cpp].
- Vertical retrace: INT2 local 1 bit 7 [MAME ip12.cpp].
- The PROM probes LG1's heads (head 1 first) by writing XSTARTI 0x12345678
  and the command 0, reading the GO alias (0x800) and XSTART (0x14), which
  must read 0x033C0000 (0xBFC1DADC), with no guard: its exception handler
  panics ("Unexpected exception") [PROM]. So an empty graphics slot can't
  time out on the hardware the PROM runs on (Indigo servers have no
  graphics): the emulator answers 0x1F000000-0x1F3FFFFF with all ones and
  drops writes while there's no graphics (ours, from that). NetBSD probes
  with badaddr [NB gio/light.c].
- What the PROM does with LG1, traced on the emulator (2026-12-05) [PROM]:
  - The probe (above), then CONFIGMODE read, CFGSEL 4 and a GO read of
    WCLOCKREV (the revision, as NetBSD's rex_revision()), XYWIN 0x08000800,
    CONFIGMODE written 0x807FE000, AUX2 0x20000000, AUX1 0; then CFGSEL 2
    and 15 bytes through WCLOCKREV's latch (C4 00 10 24 30 40 59 60 72 80 90
    A5 B6 D1 E0 F0 C4: a clock synthesizer's programming, ours: kept, not
    interpreted).
  - The VC1: its address (CFGSEL 5 high, 4 low) 0x0800, then CFGSEL 2 and
    a timing table byte after byte (03 2D 00 00 01 00 15 02 ...): the RAM's
    address counts on. Its registers by byte, a wider one high byte first;
    the register test's widths (0xBFC08B00): 0x00, 0x20, 0x40, 0x42 16
    bits, 0x22, 0x28 11, 0x24 12, 0x26, 0x27, 0x44, 0x60-0x62 8, 0x45 3;
    the XMAP mode table (select 1) 16-bit entries. System control (select
    6) ends 0x1D (bit 2 video on, NetBSD; bits 0, 3, 4 ours to learn).
  - The Bt479 through the latch with CFGSEL = RS (the data book's table 1):
    zeros to every window register and command register (RS 6 after an
    address, RS 0), then the palette.
  - The register test (0xBFC063F0: a write, three GO NOPs, a read compared
    with (value & mask) << shift; 0x55555555, 0xAAAAAAAA, 0xFFFFFFFF):
    VC1 and DAC latches 8 bits, CFGSEL 3 bits, WCLOCKREV 8 bits, XYWIN
    0x0FFF0FFF, RWAUX2 32, AUX1 10, XSTATE 32 (with GO writes of XSTART),
    XSTARTI and YSTARTI to XSTART, YSTART (12 bits << 15), XENDI, YENDI to
    XENDF, YENDF (12 << 11), COLORREDI to COLORREDF (8 << 11), ZPATTERN 32.
  - The console: block fills 0x30000329 (XSTARTI..XENDI x YSTARTI..YENDI
    inclusive), glyphs 0x300005B9 (DRAW, BLOCK, LENGTH32, QUADMODE,
    STOPONX, ENZPATTERN, ZOPAQUE, logic op 3) a ZPATTERN GO per row, from
    YSTART *down* to YEND (YENDI 0: the font's rows bottom first, y 0 at
    the top of the screen), 0x00000329 once. A light blue background, a
    grey panel with white text, a green block cursor (the colours its).
  - hinv lists "Graphics: LG1" only with the graphics console; with console
    `d` the graphics diagnostic still runs. With the keyboard answering
    and a disk, the diagnostics pass and the PROM starts the system.
- What IRIX 5.3's LG1 software does with the board (2026-12-05) [IRIX: the
  kernel module /usr/cpu/sysgen/IP12boot/lg1.a (ECOFF objects light.o,
  light_init.o, light_tp.o, light_dma.o, light_retrace.o) and the X
  server's /usr/lib/X11/dyDDX/lg1.so, read with llvm-objdump; their REX
  traffic traced on the emulator]:
  - REX's revision (lightInitInfo()): CONFIGMODE bits 7:4 nonzero give it
    (plus one); zero makes the driver tell revisions 0 and 1 apart by a test
    (command 0x30210021 with AUX1 0x100, then reads) whose bit 16 isn't
    understood here. The emulator: CONFIGMODE bits 7:4 = 1 (ours).
  - XSTATE in the X server's fills (rexDrawSolidRects(), command 0x329, no
    logic op): colour index (7:0), plane mask (23:16), GC's alu (27:24);
    0x03FF00nn for copy fills, 0x13FF0000 with a host-data fill. With a
    nonzero logic op in the command (0x30000121: its lines) that one. The
    PROM writes XSTATE 0x03FF0000 too, and its colour through COLORREDI.
    XSTATE's top four bits are command bits for X: 28 COLORAUX, 29
    LOGICSRC, 30 LSOPAQUE, 31 ZOPAQUE [IRIX sys/lg1hw.h] (its tile copies
    0x23FF0000, host fills 0x13FF0000). RWMASK ("readmask#writemask") is
    0 in the X server's contexts and 0xFF in GL's (gl_rex_init(); the
    kernel's context switch restores it): GL's write mask (the emulator:
    XSTATE's 23:16 or RWMASK's 7:0).
  - AUX2's top three bits choose the destination planes
    (lightSetDestinationPlanes()): 1 the colour planes, 2 the pop-up planes
    (rexClearOverlays(): command 0x329 with XSTATE 0x03FF0000), 3 the clip
    ID planes (cleared once at start).
  - The kernel's context switch (lightPcxSwap()) reads REX's current
    registers (XSTART, YSTART, the colours, patterns, XSAVE, RWAUX1), writes
    TOGGLECTXT and reads the next ones; it restores the current ones,
    toggles and writes the next ones. The emulator keeps one set, with the
    drawing position apart: reading XSTART/YSTART gives the position,
    writing them sets both, and a command without XYCONTINUE starts at XSAVE
    (a block's row start) and YSTART as written.
  - Rows run from XSTART towards XEND, as from YSTART towards YEND: the
    X server's tile fills (rexTileRects(), command 0x00080329 with XSTATE
    0x23FF0000) put a 16 x 16 tile through RWAUX1, then double it with
    copies from XSTARTI 229 to XENDI 214 with XYMOVE's dx -16, 261 to 230
    with -32, ..., and downwards from YSTARTI 101 to YENDI 86 with dy -16,
    ...: a copy to the right runs right to left (the icon views' beige
    dither and their labels' background; ours, from that: REX3's blocks
    go the same way).
  - Host pixels through RWAUX1: command bit 21 (0x00200121, 0x302000A9)
    with a GO write per word, four pixels MSB first; with STOPONX and no
    LENGTH32 one GO fills to XEND repeating the word (the root window:
    0x10101010 a row). Reads: opcode 3 (0x30200023), GO reads of RWAUX1,
    the second giving the pixels (lightInitInfo()).
  - Command bits 11 and 22 (0x300009A9, 0x304009A9) with GO writes of
    LSPATTERN a row at a time and LSMODE 0x00070000/0x000F0101: a line
    stipple pattern and its opaque mode (REX3 has ENLSPATTERN, LSOPAQUE
    beside ENZPATTERN, ZOPAQUE).
  - After every register write the X server writes 0 to offset 0x7FC (no
    register there; ignored here). The kernel's retrace handler waits for
    CONFIGMODE bits 28:24 to clear.
  - The DAC's and VC1's latch: a GO write carries its own byte (the
    kernel's lightSetDisplayMode() writes the XMAP with GO writes alone;
    the PROM and the X server write the byte both ways). VC1 address 0x80
    (select 0) reads the byte last written through the mode table or the
    RAM: lightPositionCursor(), interrupting the X server between an
    entry's two bytes, reads it and writes it again before putting the
    address back (ours, from that).
- REX's command bits, AUX1's and AUX2's, by name [IRIX sys/lg1hw.h, in
  IRIX 5.3's development headers]: opcode in 2:0 (0 NOP, 1 DRAW, 2
  LSPATSAVE, 3 LDPIXEL, 4/5 ANTITOP/ANTIBOT, 6 ANTIAUX, 7 NOP); 3 BLOCK, 4
  LENGTH32, 5 QUADMODE, 6 XMAJOR, 7 XYCONTINUE, 8 STOPONX, 9 STOPONY, 10
  ENZPATTERN, 11 ENLSPATTERN, 12 LSADVLAST, 13 LSCONTINUE, 14 RGBMODECMD, 15
  DITHER, 16 COLORCOMP, 17 SHADE, 18 INITFRAC, 19 LOGICSRC, 20
  SHADECONTINUE, 21 COLORAUX, 22 LSOPAQUE, 23 ZOPAQUE, 24 ZCONTINUE, 25
  LRQPOLY; 31:28 the logic op. AUX1: 0/1 FRACTION0/1, 2 DBLDST0, 3
  DBLDST1, 4 DBLSRC, 5 DOUBLEBUF, 6-8 COLORCOMPLT/EQ/GT, 9 DITHERRANGE.
  AUX2: 3:0 SMASK0-3 enables (the registers smask1-4), 7:4 each one's
  "inside", 11:8 to 23:20 CIDMATCH1-4, 31:29 the planes (0 none). The
  header's register struct calls the fixed-point formats fixed12 (XSTARTI),
  fixed12_11 (XSTARTF), fixed12_15 (XSTART), fixed9_11 (the colours) and
  DDAslope (MINORSLOPE, the colour slopes), unions with a float: the
  software adds a magic float and the board takes the low bits.
- How IRIX's GL draws (2026-12-06) [IRIX: /usr/gfx/arch/IP12LG1/libgl.so,
  not stripped; its REX traffic traced under buttonfly]:
  - Base commands (gl_init_wstate()): points 0x30040001, lines 0x30040801,
    polygon spans 0x32040121 (LRQPOLY), characters 0x300405A1, clears
    0x30040129, pixel writes 0x30240089, reads 0x0004008B; buttonfly's
    drawing then runs without INITFRAC (0x30000001, 0x30000941, 0x30000A01,
    0x32000121): its subpixel(TRUE) (see "What was left of REX" below).
  - Lines (__line()): |dx| > |dy| (x-major) adds XMAJOR | STOPONX and
    writes XSTARTF, YSTARTF, XENDF; else STOPONY and YENDF. MINORSLOPE is
    dy / |dx| (dx / |dy|) plus 256.0 with the slope's sign: sign and
    magnitude, 15 fraction bits; its GO write starts the line. Wide lines
    draw passes by GO writes of YSTARTF (XSTARTF) a pixel apart, each from
    the same other coordinate, LSPATSAVE first with LSCONTINUE (the
    emulator: both ends drawn, each pixel at the coordinates' integer
    parts, the drawing position apart from XSTART/YSTART as written).
  - Shaded lines and polygons (__line_shade(), __subtri_sh()): COLORREDF
    the start, SLOPERED (and green, blue with RGBMODECMD) the step a pixel,
    plus 4096.0 with its sign (11 fraction bits); polygon spans as
    XSTARTI, YSTARTI, COLORREDF, then a GO write of XENDF (the right
    edge), the polygon stipple a rotated ZPATTERN with GO.
  - Coordinates: GL draws at its window's position plus 2048, the kernel
    sets XYWIN to the window's origin on the screen (lightValidateClip():
    buttonfly's 0x01C9009E at (457, 158)); the X server and the PROM draw
    at screen positions with XYWIN 0x08000800. So a pixel lands at the
    coordinates plus XYWIN less 2048 (in 12 bits). The screen masks
    compare in 11 bits: the X server's carry the 2048 (0x0A2B094B for
    331-555), the kernel's for GL windows don't (lightComputeSmask1():
    0x038A01C9 for 457-906).
  - Clipping: the kernel gives a GL window AUX2 planes | 0xF1 | (1 << cid)
    << 8 with a clip ID, or the X server's bits; buttonfly got 0x20000FF1
    (mask 1 its window, every clip ID) and, with the Notifier raised over
    it, 0x2000FFF3 (mask 2 its visible rectangle). The X server clips its
    own lines with mask 1 and AUX2 0x20000F11. The emulator: a pixel passes
    mask 1 if enabled and one of masks 2-4 if any is, each inside or out as
    its polarity says, the pixel's clip ID in that mask's CIDMATCH (ours).
  - Double buffering: the kernel's lightAux1Register() sets AUX1 (DBLSRC
    for reading the front, DBLDST0 drawing the front, DBLDST1 the back);
    buttonfly alternates 0x2E6 and 0x2FA, drawing a nibble each frame. The
    XMAP mode's low byte: bit 0 4-bit pixels, bit 1 the nibble shown (the
    retrace handler's swap toggles it), bits 3:2 the segment, bits 7:4
    the 16 colours' place in it (buttonfly's DID 0x033F: its map at
    segment 3's 0x30-0x3F; a 1-2-1 RGB map at 0x40 for 0x034D). The
    emulator: 4-bit writes into the selected nibbles, the high one for
    DBLDST1 and bit 1 (ours).
  - RGB mode (ours, from the maps X loads for its RGB visuals): 8-bit
    pixels 3-3-2 as red 7:5, blue 4:3, green 2:0 (segment 0); 4-bit ones
    1-2-1 as red 3, green 2:1, blue 0. Dithering: a 4 x 4 ordered dither
    (ours). Electropaint draws flat RGB spans and lines dithered
    (0x3200C121, 0x3000E941, 0x3000EA01, its clears 0x3000C329); bongo
    Gouraud-shaded ones (0x3206C121: SHADE, INITFRAC, RGBMODECMD, DITHER)
    in a borderless double-buffered window (DID mode 0x034F).
  - The VC1 (X's tables, read back from its RAM): DID entry pointer
    (registers 0x40-0x41) 0x0900, a 16-bit pointer per row (768, to
    0x0F00); a row's table a 16-bit count and that many (x << 5 | DID)
    records (VC2's format [VC2 3.4.3] but counted, byte-addressed): the
    login window's icon area DID 5 from x 198 to 812, DID 4 elsewhere. The
    XMAP mode table (select 1, 16-bit entries, a second bank at 0x40) maps
    a DID to the Bt479's palette segment in its low byte's bits 3:2 (DID 4
    0x0304: segment 1, where X loads its default colormap; DID 5 0x0308:
    segment 2, a 3-3-2 map for the file manager's icon views; the PROM's
    0x0300: segment 0). System control: bit 2 video (NetBSD), 3 DIDs (ours),
    4/5 cursor function/display (NetBSD; X writes 0xCC then 0xFC). The
    cursor: 32 x 32, entry pointer 0x0700 (registers 0x20-0x21), plane 0
    the arrow, plane 1 its outline (128 bytes each), x at 0x22-0x23 (11
    bits), y at 0x24-0x25 (12 bits): the screen's top left at (140, 39)
    (found from the pointer centred and pushed to the corner: ours).
  - The Bt479: X writes all four palette segments (command register 0 bits
    7:4) and never the overlay colours (nor does the PROM or the kernel);
    segment 3 holds 0x10 | p for the pop-up planes (4Dwm's menus: 0x11
    grey, 0x13 white; black 0x12) and 0x20 | c for the cursor (red 0x21,
    white 0x22; rewritten as the cursor changes). The emulator shows the
    pop-up planes and the cursor through those entries (ours, from that).
- What was left of REX, the XMAPs and the VC1 (2026-12-07) [IRIX: libgl.so,
  lg1.so, lg1.a; their traffic traced under the desktop, buttonfly,
  bongo, clock and gr_osview; REX3]:
  - INITFRAC is GL's subpixel() off: GL's base commands carry it
    (gl_init_wstate()), subpixel(TRUE) clears it from all seven
    (gl_clearcmdbit(0x40000)) and subpixel(FALSE) sets it again
    (gl_setcmdbit()); buttonfly, electropaint and clock call subpixel(TRUE),
    bongo and gr_osview don't. GL's contexts keep AUX1's FRACTION1:0 at 2
    (0x2C2, 0x2E6). The emulator: with INITFRAC a line starts at that
    fraction (2: 0.5) in place of the one written, so vertices sit at their
    pixels' centres and the steps fall as Bresenham's (ours, from the names
    and that use). It moves only sloped lines' pixels: spans start at
    XSTARTI's whole pixels (bongo's, 0x3206C121) and gr_osview's ticks are
    straight, so none of the pictures changed.
  - The colour compare: REX3's specification keeps it "for aiding in
    antialiased color index line drawing" with COMPARE bits src < dest,
    src = dest, src > dest, ORed [REX3 3.3, DRAWMODE1]. The emulator: with
    COLORCOMP and without RGBMODECMD a colour-plane pixel is written only if
    the source compares with what's there as AUX1's COLORCOMPLT, EQ, GT
    allow (a double-buffered window's nibble against its nibble), before
    the logic op and the write mask (ours). GL's contexts have LT and EQ
    set in AUX1 but no command seen carries COLORCOMP.
  - The antialiased opcodes (4, 5, 6) and AWEIGHT: GL writes AWEIGHT once
    (gl_rex_init(): 0xDB987642, eight 4-bit weights falling from 13 to 2)
    and the kernel's context switch keeps it, but no command with those
    opcodes was seen, and the only programs on the image that ask for
    smoothing (clock's polysmooth; libInventor's and libshowcase3d's
    linesmooth) draw on LG1 with DRAW: clock's hands are dithered shaded
    spans (0x32028121) and lines (0x3002A941). REX3's A_Edge_Top/Bottom
    describe the scheme (one pixel a step outside the edge, its coverage
    from the weight table by the minor axis's fraction) [REX3 3.6.2]. The
    emulator draws them as DRAW and logs it.
  - The odd XMAP (mode table entries 0x40-0x7F, sys/lg1hw.h's MODE_REG_n_O:
    the XMAP of the odd pixels): only the X server writes it, once, the
    same values as the even entries (DIDs 4-8); the kernel's mode changes
    and buffer swaps write only the even ones (lightSetDisplayMode()). Were
    that the even pixels' alone, every swap would leave the odd pixels on
    the old buffer, and GL's double buffering is LG1's ordinary use; so a
    write of the even entries presumably reaches the odd XMAP too (an
    inference, not a document's). The emulator keeps one
    table for every pixel and logs an odd entry written apart from its even
    one (ours, from that).
  - The VC1's video timing: the PROM writes the timing table into the
    VC1's RAM at 0x0800 once; then it and the kernel write only the timing
    generator's entry pointer (registers 0x00-0x01: 0x8800) and 0x14-0x15
    (0x1D00), the same values every time. IRIX 5.3 runs LG1 at one mode,
    1024 x 768 at 60 Hz [NB light.c], and the rate also depends on the
    clock synthesizer's programming (CFGSEL 2's 15 bytes, the chip not
    identified). The emulator keeps 60 Hz.
- IRIX's graphics software is machine-dependent in the distribution: files
  tagged mach(GFXBOARD=LIGHT ...) in eoe1.sw.unix (lg1.a, /usr/gfx/
  gfxinit), eoe1.sw.gfx_lib, x_eoe.sw.Server (Xsgi, lg1.so), x_eoe.sw.eoe
  (windowsystem on) [IRIX 5.3 CD's idb files]. An install on a machine
  without graphics leaves them out; the miniroot's hinv finds "Graphics
  board: LG1" and reinstalling those subsystems adds them
  (docs/irix-install.md).
- GR2 (Express): 1280 x 1024, a GE7 geometry engine and command FIFO
  (GR2_FIFO_*), at 0x1F000000 [NB gio/grtwo.c, grtworeg.h, gio.c]; not
  covered further here.

## PROM and firmware (IP12)

- 256 KB (Am27C2048, 128K x 16) at 0x1FC00000 on the Indigo; the 4D/35's
  part is a 512 KB TC574096 [MAME]. MAME's images [MAME ip12.cpp]:

| Set | File | Banner | CRC32 | SHA1 |
|---|---|---|---|---|
| indigo | ip12prom.070-8088-xxx.u56 | SGI Version 4.0.1 Rev C LG1/GR2, Jul 9, 1992 | 25ca912f | 94b3753d659bfe50b914445cef41290122f43880 |
| indigo | ip12prom.070-8088-002.u56 | SGI Version 4.0.1 Rev D LG1/GR2, Mar 24, 1992 | ea4329ef | b7d67d0e30ae8836892f7170dd4757732a0a3fd6 |
| indigo | 070-8088-001__a.u56 | SGI Version 4.0.1 Rev C LG1/GR2, Feb 14, 1992 (SNI) | 40eae7a0 | d60ef74cf04a16d9dad6b9594a66724d944b1208 |
| pi4d35 | ip12prom.002be.u61 | SGI Version 4.0.1 Rev D LG1/GR2, Mar 24, 1992 | d35f105c | 3d08dfb961d7512bd8ed41cb6e01e89d14134f09 |
| pi4d35 | ip12prom.070-8086-002.u61 (512 KB) | SGI Version 4.0.1 Rev C GR1/GR2/LG1, Feb 14, 1992 | 543cfc3f | a7331876f11bff40c960f822923503eca17191c5 |
| pi4d35 | ip12prom.070-8045-002.u61 | SGI Version 4.0 Rev A IP12, Aug 22, 1991 | fe999bae | eb054c365a6e018be3b9ae44169c0ffc6447c6f0 |
| pi4d30 | ip14prom.bin | SGI Version 4.0.1 Rev C GR1/GR2/LG1 | no dump | |

  The Indigo files are 16-bit words byte-swapped as loaded (MAME's
  ROM_GROUPWORD | ROM_REVERSE) [MAME]. The image contains the string
  "IP12/GR2 PROM" [NB sgimips/arcemu.c].
- Not ARCS: the IP12 PROM is SGI's older, MIPSco-derived monitor; NetBSD
  emulates ARCS for it [NB sgimips/arcemu.c, prom_vectors.S]. (sgistuff
  calls the Indigo's PROM ARCS [SGI12]; that holds for the R4000 Indigo,
  IP20.) Entry vectors in kseg1 [NB prom_vectors.S]: 0xBFC00000 reset,
  0xBFC00008 exec, 0xBFC00010 restart, 0xBFC00018 reinit ("Okay to power
  off"), 0xBFC00028 autoboot, 0xBFC00080 printf, 0xBFC001A8 eaddr,
  0xBFC001B8 dexec, 0xBFC001D0 NVRAM table. No disk I/O vectors.
- Its exception vectors (BEV) jump through `$fp`: 0xBFC00180 to 0xBFC006C0,
  `jr $fp` (cleared in the delay slot) or a loop when it's 0; `$fp` holds
  the panic handler (0xBFC025E0: "Exception: <vector=Normal> ... PANIC:
  Unexpected exception") or a probe's recovery address [PROM].
- With no graphics and no keyboard it reports "gfx(0) keyboard not
  responding" and "cannot open console gfx(0)", sets `gfx=dead (No
  keyboard)` and talks on serial port 1 [PROM].
- The WD33C93A at reset: the SCSI status register read (clearing the
  hardware reset's interrupt), then the address having counted on to the
  command register, a 0 written there: a Reset command (0xBFC00610). Its
  driver writes Own ID 0x88 (EAF, and FS1:FS0 10: a 16-20 MHz CLK, which
  settles the clock for NetBSD's 20 MHz), the timeout register 8 (32 ms),
  INQUIRY by Select-With-ATN-And-Transfer (0x08) with HPC1.5's SCSI DMA
  (control 0x90), three tries an ID, then Disconnect (0x04, refused while
  disconnected: 0x40). Finding no device at all fails the "SCSI
  device/cable diagnostic" after ten tries 0.5 s apart unless `diskless`
  isn't `0` (0xBFC04C64) [PROM].
- The kernel gets argc/argv and an environment of `name=value` strings:
  dbaud, rbaud, bootmode, console, diskless, volume, cpufreq (30/33/36),
  gfx (`dead` when there is no usable graphics), netaddr, dlserver; when it
  boots a kernel straight from a volume header the PROM passes `-a`
  (autoboot) [NB sgimips/arcemu.c, machdep.c].
- Console: NVRAM `console` `d` (or `s`) serial port 1, `g` graphics, `G`
  graphics with the logo [NB arcemu.c]; graphics needs a keyboard [NB
  arcemu.c comment].
- Boot from SCSI (MAME's IRIX install recipe, CD-ROM at ID 4): `boot -f
  dksc(0,4,8)sashIP12`, then from sash `boot -f dksc(0,4,7)stand/fx.IP12
  --x` to label the disk, then the menu's "Install System Software";
  `setenv bootmode d` for diagnostic output [MAME ip12.cpp]. Names are
  `dksc(ctlr,id,partition)`; partition 8 is the volume header, which holds
  sash; the disk label is the SGI volume header (below, shared with the
  Indy) [NB sys/bootblock.h]. The PROM itself reads only the volume
  directory (`dksc(0,4,7)stand/fx.IP12` from the PROM: "no volume header
  on device"); sash reads EFS [PROM, 2026-12-05]. The steps that work
  here: docs/irix-install.md.
- The PROM's SCSI as traced (2026-12-05) [PROM]: per device INQUIRY
  (allocation 0, then 36), TEST UNIT READY, MODE SENSE all pages (0xFE
  bytes: a shorter reply ends the data phase early, 0x4B, resumed at 0x46),
  READ(10) of block 0 (the volume header), READ CAPACITY, then
  Select-With-ATN and one Transfer Info of six bytes: IDENTIFY (0x80) and
  SDTR (01 03 01 period offset) with ATN held. A target that answers
  MESSAGE REJECT stays asynchronous; the PROM then sends INQUIRY by
  Transfer Info and reads status and Command Complete the same way.

## IRIX on the IP12

- 4.0 (09/91) first: Personal IRIS (IP6, IP12) and Indigo R3000 (IP12);
  4.0.1 (11/91), 4.0.2 (03/92, adds Crimson), 4.0.3, 4.0.4, 4.0.4B; 4.0.5,
  4.0.5F (Indigo R3000 IP12 and IP20, Crimson), 4.0.5MM (Indigo R3000);
  5.1 (non-Indy, 09/93, lists Indigo); 5.2 (03/94); 5.3 (11/94) and 5.3 XFS
  (12/94, Personal IRIS IP12, Indigo); 6.2 (03/96) dropped R3000 machines
  [SGS]. IRIX 5.3 is the last for R3000 Indigos; sgistuff recommends it
  with under 128 MB [SGI12]. MAME installs IRIX 4.0.5 and 5.3 on the
  `indigo` set (with the window system turned off, LG1 being incomplete)
  [MAME ip12.cpp].

## Drives (IP12)

- SGI's Indigo technical report: internal 3.5" disks of 236 MB, 432 MB or
  1.2 GB, a 1.44 MB floppy, a 600 MB CD-ROM (150 KB/s), DAT and QIC tapes;
  three internal bays, one narrow SCSI channel, up to 7 devices [IFTR:
  https://archive.irixnet.org/sgistuff/hardware/systems/documents/IndigoFamilyTR-2.html;
  SGI12]. The Indigo's FRU list: disks Seagate ST1480N (400 MB,
  013-8454-001), ST3610N (535 MB), ST11200N (1 GB, 013-8714-001), IBM
  0663E15 (1 GB); CD-ROMs Toshiba TXM-3301E1 and TXM-3401E1; floppy TEAC
  FD-235HS (013-8450-001) [https://forums.irixnet.org/post-21487.html].
  Seagate's spec sheets: the ST1480N 1476 cylinders, 9 heads, 62 sectors,
  823,608 blocks, 4412 rpm; the ST11200N 1872 cylinders, 15 heads, 73
  sectors average, 2,059,139 blocks, 5411 rpm (Seagate's allscsi text
  files, files.retropc.se/unpacked/drivers_1/hd/sekalais/allscsi.zip).
- SCSI IDs (SGI's Indy owner's guide [OG]): 0 the controller, 1 the system
  disk, 2 the second internal disk or the floptical, 3-7 external devices.
  The CD-ROM usually at 4 (MAME's recipe; an IRIX install guide: "your
  CD-ROM is connected to controller 0 with ID 4"
  https://www.zx.net.nz/mirror/software.majix.org/irix/install-bootcd.html).
  The Indigo can't switch a CD-ROM's block size: its drives were jumpered
  for 512-byte blocks (classiccmp, 2008: "Indy and Indigo^2 know how to
  issue the SCSI command ... Indigo, Crimson, etc don't do that, so you
  have to jumper the drive"). The emulator: Disk 1 at 1, Disk 2 at 2, the
  floppy at 3 (ours: 2 is the second disk), the CD-ROM at 4.
- sash's, fx's and the kernels' device table names the types "disk",
  "TEAC", "tape", "CDROM" (strings on IRIX 5.3's and 4.0.4B's CDs, the
  latter beside Cipher's tape names): SGI's floppies were TEAC drives
  behind a SCSI bridge, told apart by the vendor. IRIX 5.3 with a
  removable direct-access drive whose vendor is "TEAC" (product ours):
  hinv "Disk drive / removable media: unit 3 on SCSI controller 0:
  720K/1.44M floppy", /dev/rdsk/fds0d3.3.5hi reads a 1.44 MB image
  (2026-12-05). The IP12 PROM's hinv calls it "SCSI Disk: Controller 0,
  ID 3, removable media".

## IRIX's kernel and filesystems, as the web page reads them

- IRIX 5.3's /unix (on the root EFS) is MIPS ECOFF (file magic 0x0160,
  symbolic header 0x7009), not ELF; its external symbols give physmem
  (0x801416D0), maxmem (0x801416D8) and freemem (0x801416DC) for the
  installed kernel, all in 4 KB pages: 4096, 3662 and 2080 in a 16 MB
  machine at its shell, while `sar -r` showed freemem 1980-1996 a moment
  before (2026-12-05). Autoconfig relinks /unix, so the addresses are
  looked up again when the running kernel's first instructions stop
  matching the file's.
- EFS's free count (esp32emu's diskspace_efs: the cylinder groups' free
  data blocks) equals IRIX's `df -k` "avail" and its size df's "kbytes":
  708584 of 960914 KB on the installed disk, counted on a copy made right
  after `sync; df` (2026-12-05); the CD's 10201 of 478080 KB likewise.

## Where the IP12 PROM and IRIX are

(Downloaded 2026-12-05, outside git: MAME's `indigo` set; the Jul 9 Rev C
dump in the CPU's byte order from nekochan's PROM archive
(vdheijden-messerli.net/sgistuff/nekochan/prom/, which also keeps IP20 and
IP24 PROMs); IRIX 5.3 and 4.0.5H CD images from bitsavers
`bits/SGI/mips/cd/irix_set2`. 5.3's volume directory: sgilabel, io4prom,
mr, sash.IP4/5/6/7/9, sashARCS, sashIP12, sashIP17. 4.0.5H's: sgilabel,
ide.IP22, mr, sash.IP5/7/9, sashARCS, sashIP17; its label: "Indigo²
RealityEngine with MCO, Crimson Extreme & Challenge M only".)

- PROM: MAME's `indigo` and `pi4d35` sets above (MAME publishes only names
  and checksums; the images are Silicon Graphics' copyright and circulate
  in MAME ROM collections, including on archive.org, unlicensed). Own
  hardware: the Am27C2048 can be read in an EPROM programmer, or dumped
  over the serial console from the PROM monitor (MAME's first image was)
  [MAME].
- IRIX (SGI's, now HPE's copyright; no free licence): MAME's `sgi_mips`
  software list names CHDs (SHA1 given there): irix_4_0_1, irix_4_0_2,
  irix_4_0_4, irix_4_0_4_b ("for IP4, IP5, IP6, IP12 and IP17"),
  irix_4_0_5, irix_4_0_5f (812-0064-012, Sep 1992), irix_4_0_5h, irix_5_2,
  irix_5_3 (98e9439c...) [MAME hash/sgi_mips.xml]. archive.org [IA]:
  `sgi_irix_5.3` (CD image, 603 MB .bin/.toc, booklet scans),
  `irix53xfs` (5.3 XFS, 812-0323-001, CloneCD image), `irix-maintenance-4.0.5-f`
  (ISO), `irix-4.0.5-f-indigo-reality-engine-only` (ISO),
  `indigo-irix-4-0-5-datapartition.-7z` (an installed Indigo 4.0.5 disk,
  1.5 GB dd image, EFS) (archive.org search, 2026-12-04).

## Shared chips (IP12 and IP22/IP24)

- **Z85C30 SCC** (IP12; Indy: VTI 85CX30, Indigo2: 85C230 [IOC]): two
  channels, each a control port (write WR0 with a register number, then the
  register; RR0 and WR0 directly) and a data port; WR4 clock mode x1/16/32/
  64, WR11 clock sources, WR12/13 the baud time constant, WR14 baud
  generator enable and source [SCC]. The Z85230 adds deeper FIFOs and WR7'
  [SCC].
- **WD33C93A** (IP12, MAME; sgistuff says 33C93B for the Indigo [SGI12]) and
  **WD33C93B** (IP22/IP24): an address port (write: register number; read:
  the auxiliary status register: 7 INT, 6 LCI, 5 BSY, 4 CIP, 1 PE, 0 DBR)
  and a data port; registers 0 own ID/CDB size, 1 control, 2 timeout, 3-14
  CDB (or the Translate Address fields), 15 target LUN, 16 command phase,
  17 synchronous transfer, 18-20 transfer count, 21 destination ID, 22
  source ID, 23 SCSI status, 24 command, 25 data, 26 queue tag (B); after
  each data-port access the address increments, except at the auxiliary
  status, data and command registers [NB dev/ic/wd33c93reg.h; WD §7]. Input clock: MAME 10 MHz, NetBSD 20 MHz
  (contradiction).
  Select-And-Transfer (0x08 with ATN, 0x09 without) [WD 7.6.1]: the
  command phase register counts the steps (0x10 selected, 0x20 Identify
  sent, 0x30 + the CDB bytes sent, 0x46 the data done, 0x47 status phase,
  0x50 status received into the target LUN register, 0x60 Command
  Complete); the Identify is 1r000ttt (r the source ID's ER bit, ttt the
  target LUN register); the CDB comes from registers 3-14, 6, 10 or 12
  bytes by its group (0, 1, 5), else in advanced mode the own ID
  register's low 4 bits; a data phase is expected only with a nonzero
  transfer count, its direction checked against the destination ID's DPD
  in advanced mode; issued while connected it resumes from the command
  phase register; success is 0x16 (with EDI clear a second interrupt
  comes as the bus goes free); a phase the command doesn't expect ends it
  "terminated" 0x48 | the phase (MCI: 0 data out, 1 data in, 2 command, 3
  status, 6 message out, 7 message in), an unexpected bus free 0x41, a
  selection timeout 0x42 with the command phase register 0. Transfer Info
  (0x20; SBT bit 7 or a zero count: one byte) [WD 7.5.6]: successful
  completion 0x18 | the next phase (only on the target's next REQ), a
  Message In paused 0x20 with ACK held until Negate ACK (0x03), then the
  bus free (0x85) or the next REQ (0x88 | phase); a phase change before the
  count's end 0x48 | phase. After Select-With(out)-ATN (0x11) the target's
  first REQ is a "service required" interrupt 0x8X [WD 6.2.19, 7.5]. Not
  in the data sheet, decided (ours): a non-Command-Complete message where
  Select-And-Transfer expects one ends it with 0x4F, the byte in the data
  register and ACK held.
- **Seeq 8003 EDLC** (IP12) and **80C03** (IP22/IP24): eight byte registers:
  0-5 station address (write), 6 RX command (write: interrupt enables, 7:6
  match mode 0 the receiver off, 1 every frame, 2 the station's address or
  broadcast, 3 also multicast: the first bit of the destination) / RX status
  (read: 0 overflow, 1 CRC, 2 dribble, 3 short, 4 end of frame, 5 good, 7
  old/new), 7 TX command (0 underflow, 1 collision, 2 16 collisions, 3
  success interrupt enables) / TX status (the same bits, 7 old/new) [SEEQ;
  NB dev/ic/seeq8003reg.h]. The receive status register holds a "frame
  of interest"'s status (one whose bits the RX command enables) until it's
  read; a frame ending meanwhile is discarded (RxDC, the FIFO cleared)
  [SEEQ p. 4-6]. The 80C03 adds register banks selected by TX
  command bits 6:5 (bank 1 multicast hash bytes 0-5; bank 2 hash 6-7, TX
  control, configuration) [NB seeq8003reg.h].
- **8254**: three 16-bit counters and a control word (7:6 counter or 3
  read-back, 5:4 0 latch / 1 LSB / 2 MSB / 3 LSB then MSB, 3:1 mode 0-5,
  0 BCD) [PIT]; both families clock counter 2 at 1 MHz and counters 0/1
  from counter 2's output (above; [IOC §2.4] for the Indy).
- **SGI volume header** (block 0 of an IRIX disk; both): magic 0x0BE5A941,
  root and swap partition numbers, bootfile[16], device parameters, 15
  directory entries (name[8], block, bytes) for files such as sash, 16
  partitions (blocks, first, type: 0 volume header, 3 raw, 4 BSD, 5 SysV,
  6 volume, 7 EFS, 10 XFS, ...), checksum (32-bit words sum to 0);
  conventions: 0 root, 1 swap, 6 usr, 7 volume body, 8 volume header, 10
  whole disk [NB sys/bootblock.h].

# Part 2: the Indy (IP24) and Indigo2 (IP22)

The two share the MC memory controller, DMUX1 data path, HPC3 I/O
controller and GIO64 bus; they differ in the interrupt/misc chip and what
hangs off it. **Guinness** = Indy (and Challenge S): IOC2 ASIC with INT3,
8254, 85CX30, 8042 and PI1 inside, VINO video, ISDN, two memory banks,
non-pipelined GIO32-bis slots, one SCSI channel, no EISA. **Full House** =
Indigo2: discrete INT2, Z85230, Intel 8242, PI1, EISA, two SCSI channels,
three memory banks, pipelined slots [IOC §6]. Below "IP22+24" = both,
"Indy" = Guinness only, "I2" = Full House only.

- The Indy's board is IP24 and its PROM files are `ip24prom` [MAME], but
  the ARCS system identifier and IRIX/NetBSD see an IP22; software tells
  the two apart by IOC SYSID bit 0 (0 Guinness, 1 Full House) at
  0x1fbd9858 [NB sgimips/machdep.c; IOC §4.6].

## CPU (Indy)

| Module | Clock | L1 I/D | L2 | PRId Imp |
|---|---|---|---|---|
| R4000PC | 100 | 8K/8K | - | 0x04 |
| R4000SC | 100 | 8K/8K | 1 MB | 0x04 |
| R4400SC | 100, 150, 175, 200 | 16K/16K | 1 MB | 0x04 |
| R4600PC | 100, 133 | 16K/16K | - | 0x20 |
| R4600SC | 133 | 16K/16K | 512 KB | 0x20 |
| R5000PC | 150 | 32K/32K | - | 0x23 |
| R5000SC | 150, 180 | 32K/32K | 512 KB | 0x23 |

Clocks and caches [SGH; ITR §3 for R4600PC 100, R4600SC 133, R4400SC 150
with 512 KB/1 MB L2]; Imp values [R4K §4 (R4000 and R4400 both 0x04; FCR0
Imp 0x05); R4600 tables 1.24/1.25 (PRId and FCR0 0x20, R4700 0x21); R5000
§4 (0x23)]. The revision byte (y.x in bits 7:4, 3:0) is not specified by
the manuals [R4K]. MAME's sets: R4600 at 100 MHz (50 MHz bus), R4600 at
133 MHz (66.67 MHz bus), R5000 at 150 MHz (50 MHz bus, 32 KB caches)
[MAME indy_indigo2.cpp].

- Caches: R4000/R4400 direct-mapped, line 16 or 32 bytes by Config IB/DB;
  R4600 two-way, fixed 32-byte lines [R4600 table 1.x, §1]; R5000 32 KB
  each with 32-byte lines [R5000 Config]. TLB 48 entries, each an odd/even
  page pair, on all four [R4K; R4600; R5000 §4].
- Count increments at half the instruction issue rate (PClock/2);
  Compare match is IP7 unless boot-mode bit 19 TimIntDis [R4K §4, ch. 9].
- Config (CP0 16) [R4K table 4-12]: 31 CM, 30:28 EC (PClock/SClock: 0 /2,
  1 /3, 2 /4, 3 /6, 4 /8, the last two R4400 only), 27:24 EP, 23:22 SB, 21
  SS, 20 SW, 19:18 EW, 17 SC (0 = L2 present), 16 SM, 15 BE, 14 EM, 13 EB,
  11:9 IC, 8:6 DC (size 2^(12+n)), 5 IB, 4 DB, 3 CU, 2:0 K0. Bits 31:6 are
  read-only copies of the boot-mode bits; 5:0 are undefined at reset and
  set by software. R5000: EC 0-6 = /2../8, 21:20 SS = L2 size (0 512 KB, 1
  1 MB, 2 2 MB, 3 none), 12 SE = L2 enable, IC/DC fixed 32 KB, IB/DB fixed
  32 bytes [R5000 table 4.12]. R4600: "subset" of the R4000's, no watch
  registers, no VCE exceptions, WAIT instruction [R4600 table 1.24].
- Boot-mode bits: the R4000's 256-bit serial mode stream (bit 7 L2 width,
  8 split L2, 9:10 L2 line, 11:14 transmit pattern, 15:17 SysCkRatio, 19
  TimIntDis, ...) [R4K table 9-1]. On IP22+24 they live in a serial
  EEPROM on the CPU module (ST93CS56, 128 x 16) [ITR §3.2; EA; 93C56];
  the MC reads the first three bits itself (MC endian, HPC GIO width,
  reserved), raises VCCOK, the CPU reads all 256, then the MC sequences
  ColdReset/Reset (100 ms PLL lock, 20 ms, 20 ms) [MC §2.9]. Software can
  rewrite the EEPROM through MC EEROM (below) and force a cold reset, e.g.
  to change endianness; the endian bit is in the stream twice (MC's and the
  CPU's) [MC §2.9, §5.6]. erikarn has dumps of an R4600PC-133 and an
  R5000PC-150 module's EEPROM [EA] (not downloaded).
- CPU bus: 64-bit multiplexed SysAD at 50 MHz [ITR §3.3; MC §1.1]. MC
  interrupts reach the CPU as external interrupt writes over SysAD, not
  pins, for both PC and SC packages [MC §2.8].
- IRIX by CPU [SGS]: 5.1 for Indy (R4000PC/SC 100, R4400SC 150); 5.1.1
  (09/93) R4000PC, R4000SC, R4400 only; 5.2 for Indy R4600PC & Challenge S;
  5.2 for Indy R4600SC, XZ and Presenter; 5.3 (11/94) R4000PC/SC, R4400SC
  150, R4600SC; 5.3 for Indy R4400 175 MHz (02/95, adds R4400 175/200);
  5.3 for Indy including R5000 (02/96); 5.3 XFS including R5000 (05/96);
  6.2 works on Indy with any CPU; 6.5-6.5.22 all legacy R4000-or-better
  systems; 6.5.22 (11/2003) the last for Indy and Indigo2. PROM dates needed:
  R4400SC/200 15 Jul 1994, R4600PC/133 28 Sep 1994, R5000 12 Feb 1996, XZ
  20 Jun 1994 [SGH].

## Physical address map (IP22+24 unless marked)

[MC §4] (and [IOC §6], [MAME] for Indy specifics):

| Range | What |
|---|---|
| 0x00000000-0x0007FFFF | alias of 0x08000000-0x0807FFFF (exception vectors) |
| 0x00080000-0x0008FFFF | I2: EISA I/O; Indy: VINO video [IOC §6; MAME; LX ip22.h] |
| 0x00090000-0x0009FFFF | EISA I/O alias (Indy: reads pull-ups [MAME]) |
| 0x000A0000-0x07FFFFFF | EISA memory (I2) |
| 0x08000000-0x17FFFFFF | low system memory, 256 MB |
| 0x18000000-0x1EFFFFFF | reserved (future GIO) |
| 0x1F000000-0x1F3FFFFF | GIO64 graphics (Newport REX3 at 0x1F0F0000) |
| 0x1F400000-0x1F5FFFFF | GIO64 expansion slot 0 |
| 0x1F600000-0x1F9FFFFF | GIO64 expansion slot 1 |
| 0x1FA00000-0x1FAFFFFF | MC registers |
| 0x1FB00000-0x1FB7FFFF | second HPC3 (I/O only) |
| 0x1FB80000-0x1FBFFFFF | HPC3 #0 |
| 0x1FC00000-0x1FDFFFFF | boot PROM 0 (HPC3 PROM chip select 0) |
| 0x1FE00000-0x1FFFFFFF | PROM 1; Indy: Flash [IOC §6; HPC3 §3.0] |
| 0x20000000-0x2FFFFFFF | high system memory, 256 MB |
| 0x30000000-0x7FFFFFFF | reserved |
| 0x80000000-0xFFFFFFFF | EISA memory |

- Unused/reserved space: bus error on reads, bus error interrupt on writes
  [MC §4]. MAME records the address in MC CPU_ERROR_ADDR/STAT but does not
  raise the CPU bus error yet [MAME].
- High memory is reachable only through mapped (kuseg/TLB) addresses,
  kseg0/1 reach 512 MB [MC §4]. Indy: 16 (later 32) to 256 MB in two banks
  of four 72-pin 36-bit SIMMs (4, 16 or 32 MB each, same size per bank)
  [ITR §3.4; SGH]; I2 three banks [IOC §6].
- NetBSD's GIO slots: Indy EXP0 0x1F400000, EXP1 0x1F600000 (on the
  graphics board, GIO32-bis; Challenge S: on the IOPLUS); I2 GFX
  0x1F000000 and EXP0 [NB gio/gio.c]. HPC1.5 GIO cards (E++ Ethernet,
  GIO32 SCSI) answer at 0x1FB00000 (slot 0) or 0x1F980000 (slot 1) on Indy
  [NB hpc/hpc.c].
- GIO product ID word at a slot's base: 7:0 product code, 15:8 revision,
  16 GIO64 width, 17 ROM present, 31:18 manufacturer [GIO64 §2.10]; NetBSD
  decodes 64-bit at bit 15 and ROM at bit 16 [NB gio/gioreg.h] (see open
  questions). Graphics boards have no ID word [NB gio.c].

## MC (memory controller) (IP22+24)

32-bit registers on doubleword slots; the MC sits on SysAD(31:0), so a
big-endian CPU uses the odd word (0x...4/0x...C), a little-endian one the
even word [MC §5]. Base 0x1FA00000 [MC §5]:

| Addr (BE) | Reg | |
|---|---|---|
| 0x04 | CPUCTRL0 | R/W |
| 0x0C | CPUCTRL1 | R/W |
| 0x14 | DOGC (R) / DOGR (W: clears) | watchdog |
| 0x1C | SYSID | R |
| 0x2C | RPSS_DIVIDER | R/W |
| 0x34 | EEROM | R/W |
| 0x44 | CTRLD refresh preload (reset 0x0C30) | R/W |
| 0x4C | REF_CTR | R |
| 0x84 | GIO64_ARB | R/W |
| 0x8C, 0x9C | CPU_TIME, LB_TIME | R/W |
| 0xC4, 0xCC | MEMCFG0 (banks 0,1), MEMCFG1 (2,3) | R/W |
| 0xD4, 0xDC | CPU_MEMACC, GIO_MEMACC | R/W |
| 0xE4, 0xEC | CPU_ERROR_ADDR, CPU_ERROR_STAT (write clears) | |
| 0xF4, 0xFC | GIO_ERROR_ADDR, GIO_ERROR_STAT (write clears) | |
| 0x104 | SYS_SEMAPHORE | |
| 0x10C | LOCK_MEMORY (reset 1 = unlocked) | |
| 0x114 | EISA_LOCK (reset 1) | |
| 0x154, 0x15C | DMA_GIO_MASK, DMA_GIO_SUB | |
| 0x164, 0x16C | DMA_CAUSE, DMA_CTL | |
| 0x184-0x1BC | DMA_TLB_HI/LO 0-3 | |
| 0x1004 | RPSS_CTR | R |
| 0x2004-0x204C | DMA_MEMADR, _MEMADRD, _SIZE, _STRIDE, _GIO_ADR, _GIO_ADRS (starts), _MODE, _COUNT, _STDMA, _RUN | |
| 0x2074 | DMA_MEMADRDS (address, defaults, start) | |
| 0x10004 + n*0x1000 | SEMAPHORE_0..15 (one per 4 KB page) | |

- CPUCTRL0 [MC §5.1]: 3:0 REFS (lines per refresh burst / 2, reset 2), 4
  RFE (reset 1), 5 GPR, 6 MPR, 7 CPR (parity reporting GIO/memory/CPU), 8
  DOG (watchdog enable), 9 SIN (system reset, as power cycling), 10 GRR_
  (0 holds graphics in reset), 11 EN_LOCK, 12 CMD_PAR, 13 INT_EN (enable
  MC interrupt writes to the CPU: required), 14 SNOOP_EN, 15 PROM_WR_EN (1
  = no bus error interrupt on PROM writes), 16 WR_ST (warm restart), 17
  reserved, 18 LITTLE, 19 WRST (warm reset, no EEROM reread), 24:20
  MUX_HWM (reset 1), 25 BAD_PAR, 26 R4K_CHK_PAR_N, 27 BACK^2, 31:28
  BUS_RATE. Others reset 0. Linux restarts with SIN [LX ip22-reset.c].
- CPUCTRL1 [MC §5.2]: 3:0 MC_HWM (reset 0xC), 4 ABORT_EN (GIO timeouts;
  without it a bad GIO address hangs), 12 HPC_FX, 13 HPC_LITTLE, 14/15
  EXP0, 16/17 EXP1 fixed-endian and little bits.
- Watchdog: 20-bit count of refresh bursts (64 µs: rolls over in ~67 s),
  resets the machine if DOG is set; any write to DOGR clears it [MC §5.3,
  §3.4].
- SYSID: 3:0 MC revision (0 A, 1 B), 4 EISA present (pin) [MC §5.4]; MAME
  returns rev 3 and EISA present on both machines [MAME mc.cpp].
- RPSS: 32-bit counter, no interrupt, wraps; divider 7:0 DIV (divide the
  50 MHz CPU-bus clock by DIV+1), 15:8 INC (added per tick); 0x0104 gives
  +1 every 100 ns [MC §2.6.2, §5.5, §5.21]. MAME resets the divider to
  0x0104 [MAME]; Linux writes 0x0101 [LX ip22-mc.c].
- EEROM (R4000 boot-mode EEPROM): 1 CS, 2 SCK, 3 SO (to EEPROM), 4 SI
  (from, read only); software bit-bangs it [MC §5.6].
- GIO64_ARB [MC §5.9; NB imcreg.h]: 0 HPC 64-bit (reset from the EEROM's
  second bit), 1 GRX 64, 2 EXP0 64, 3 EXP1 64, 4 EISA 64, 5 HPC2 64, 6-8
  GRX/EXP0/EXP1 real-time, 9 EISA master, 10 ONE_GIO (reset 1), 11-13
  GRX/EXP0/EXP1 master, 14/15 EXP0/EXP1 pipelined. Linux sets HPC64 |
  ONEBUS (keeping GFX64), plus EISA64 | MASTEREISA on Guinness [LX
  ip22-mc.c].
- MEMCFG [MC §5.12]: per bank 7:0 base (compared with PA 29:22: 4 MB
  units), 12:8 size, 13 valid, 14 two subbanks; MEMCFG0 = bank 0 in 31:16,
  bank 1 in 15:0, MEMCFG1 banks 2/3. Size codes: 0x00 256Kx36 (4 MB bank),
  0x01 512Kx36 (2 subbanks), 0x03 1Mx36, 0x07 2Mx36 (2), 0x0F 4Mx36, 0x1F
  8Mx36 (2): bank bytes = (code + 1) x 4 MB. Banks must be base-aligned to
  their size, largest first; overlapping banks give a bus error interrupt.
  Valid bits reset 0: the PROM sizes memory itself. Linux uses 16 MB units
  for MC rev >= 5 [LX ip22-mc.c]. MAME mirrors a smaller installed bank
  over its configured range [MAME mc.cpp].
- CPU_ERROR_STAT [MC §5.15]: 7:0 byte lanes, 8 RD, 9 PAR, 10 ADDR (no
  bank, or MC register addressed in the wrong endian word), 11 SYSAD_PAR,
  12 SYSCMD_PAR, 13 BAD_DATA. GIO_ERROR_STAT [§5.17]: 7:0 lanes, 8 RD_PAR,
  9 WR_PAR, 10 TIME (GIO timeout), 11 PROM write without PROM_WR_EN, 12
  ADDR, 13 BC, 14 PIO_RD_PAR, 15 PIO_WR_PAR. Status latches only after
  being cleared [LX ip22-mc.c].
- Semaphores: a read returns bit 0 and sets it to 1; a write stores bit 0
  [MC §2.6.1, §5.18].
- Graphics DMA master: virtual DMA through a 4-entry TLB and the UNIX page
  tables, rectangular (line count/width, zoom, stride), fill mode;
  completion sets DMA_RUN bit 3 and, with DMA_CTL bit 4, DMA_CAUSE bit 3
  and the MC DMA interrupt (LOCAL0 bit 4) [MC §2.3, §3.5; MAME mc.cpp].

## HPC3 (IP22+24)

Base 0x1FB80000 (second chip 0x1FB00000) [HPC3 §3.0]:

| Range | What |
|---|---|
| 0x1FB80000 + n*0x2000 | PBUS DMA ch n (0-7): +0 BP (R), +4 DP, +0x1000 CTRL |
| 0x1FB90000 / 0x1FB92000 | SCSI 0 / 1: +0 CBP, +4 NBDP, +0x1000 BC, +0x1004 CTL, +0x1008 GIO fifo ptr, +0x100C dev ptr, +0x1010 DMACFG, +0x1014 PIOCFG |
| 0x1FB94000 | Ethernet RX: +0 CBP, +4 NBDP, +0x1000 BC, +0x1004 CTL, +0x1008/C ptrs, +0x1014 reset/misc, +0x1018 DMACFG, +0x101C PIOCFG |
| 0x1FB96000 | Ethernet TX: +0 CBP, +4 NBDP, +0x1000 BC, +0x1004 CTL, +0x1008/C ptrs |
| 0x1FBA0000-0x1FBAFFFF | FIFO RAMs (PBUS, SCSI0, SCSI1, ENET RX/TX) by doubleword |
| 0x1FBB0000 | INTSTAT bits 4:0 (0x1FBB000C: bits 9:5, a chip bug) |
| 0x1FBB0004 | GIO misc: 0 en_real_time, 1 descriptor endian (1 little) |
| 0x1FBB0008 | serial EEPROM: 0 PRE, 1 CS, 2 CLK, 3 DATO, 4 DATI (R) |
| 0x1FBB0010 | GIO bus error status (read clears) |
| 0x1FBC4000 | SCSI 0 chip (WD33C93B) |
| 0x1FBCC000 | SCSI 1 chip (I2) |
| 0x1FBD4000 | Ethernet chip (Seeq 80C03) |
| 0x1FBD8000 + n*0x400 | PBUS PIO ch n (0-9; 8/9 repeat above 0x1FBDA800) |
| 0x1FBDC000 + n*0x200 | PBUS DMA ch n config |
| 0x1FBDD000 + n*0x100 | PBUS PIO ch n config |
| 0x1FBDE000 | PROM write enable (bit 0) |
| 0x1FBDE800 | PROM swap (bit 0 inverts GIO A21: PROM0/PROM1) |
| 0x1FBDF000 | general purpose output (bit 0) |
| 0x1FBE0000-0x1FBFFFFF | battery-backed RAM / RTC chip select (32K words) |

[HPC3 §3.0-3.5; NB hpcreg.h agrees]

- Registers are 32-bit words, the low 2 address bits ignored; 8-bit PBUS
  devices' bytes are replicated across the word on reads; unused bits read
  0; no block PIO [HPC3 §2.1]. So a byte device register sits at +3 for a
  big-endian byte access (NetBSD and Linux address offset+3) [NB; LX].
- Descriptors: 3 words, quad-aligned, not crossing a page: BP, then BC
  (31 EOX end of chain, 30 EOXP Ethernet end of packet, 29 XIE interrupt
  when done, 23:16 IPG for Seeq TX, 15 TXD set by HPC3 when sent, 13:0
  byte count; RX count written back), then DP. Buffers ≤ one page,
  physical addresses. Read (device-to-memory) buffers must be byte-
  contiguous with the previous one's end [HPC3 §2.2].
- DMA: write the channel's NBDP then its active bit; HPC3 fetches
  descriptors, clears active at the end of the chain; XIE raises the
  shared DMA interrupt (all channels but Ethernet), read in INTSTAT
  (7:0 PBUS, 8 SCSI0, 9 SCSI1) [HPC3 §2.2, §3.1].
- SCSI CTL [HPC3 §3.3]: 0 interrupt (read clears), 1 little endian, 2 DIR
  (1 memory to device, 0 device to memory), 3 flush, 4 active, 5
  active-mask (write: don't touch bit 4), 6 channel reset (1 at power-on),
  7 parity error. Each SCSI port takes a WD33C93 or Fujitsu 86603 [HPC3
  §2.0].
- PBUS CTRL [HPC3 §3.4]: write 1 little, 2 receive, 3 flush, 4 act, 5
  act load-enable, 6 real time, 15:8 high water (bytes/2), 21:16 FIFO
  begin, 29:24 FIFO end (doubleword rows of the shared 384-byte RAM); read
  0 interrupt (read clears), 1 active. DMA config: D3/D4/D5 read and write
  cycle counts, 18 16-bit device, 19 even byte high, 21 real time, 26:22
  burst count, 27 live DREQ. PIO config: P2/P3/P4 read/write counts, 18
  16-bit, 19 even high [HPC3 §3.4]. Ten PIO and eight DMA channels, 20-bit
  PBUS address, 16-bit data; lowest DMA channel wins ties [HPC3 §2.6].
- GIO bus master device IDs: 0x0F-0x08 PBUS ch 0-7, 0x07 SCSI0, 0x06
  SCSI1, 0x05 ENET RX, 0x04 ENET TX [HPC3 §2.3.4].
- PROM on the PBUS: two 16-bit PROMs of up to 2 MB each; even PROM
  halfword addresses are bits 31:16 of a word, so the same code runs in
  either endianness; byte reads act as halfword reads; writes only with
  PROM_WE (for Flash) [HPC3 §2.6.3.1].
- Serial EEPROM: a 93CS56 on HPC3 holds the boot monitor environment and
  the chassis serial number [HPC3 §2.0, §2.7]; Linux reads the I2's NVRAM
  environment from it (11-bit commands, 16-bit words) and the Indy's from
  the DS1386 instead [LX ip22-nvram.c]; MAME wires a 93C56 to both
  machines' HPC3 EEPROM lines [MAME].
- Indy PBUS PIO devices: ch0 HAL2 control (ISR 0x10, REV 0x20, IAR 0x30,
  IDR0-3 0x40-0x70), ch1 HAL2 AES, ch2 volume (right, left), ch3 HAL2
  synth [LX sound/mips/hal2.c, hal2.h; MAME pio maps]; ch4-5 ISDN at
  0x1FBD9000-0x1FBD97BB [IOC §6]; ch6 IOC2 [IOC §4.0]. I2: ch4 INT2 at
  0x1FBD9000 [NB int2reg.h; IOC §6], Aux register 0x1FBD9900 [IOC §6].
  PBUS DMA: HAL2 DAC on ch0, ADC on ch1 [LX hal2.c]; ISDN uses three DMA
  channels [ITR §3.6.6].
- Ethernet (Seeq 8003-compatible 80C03, AUI and 10BASE-T through an
  LXT901 [IOC §4.6 WRITE reg]): chip registers word-spaced at 0x1FBD4000:
  0-5 station address / multicast / gap / control by bank, 6 RX
  command/status, 7 TX command/status [LX sgiseeq.h]. RX CTL: 5:0 copy of
  the Seeq RX status, 6 late-rxdc/timeout, 7 old/new, 8 little, 9 active,
  10 active mask, 11 RBO; reset/misc: 0 channel reset (1 at power-on), 1
  clear interrupt, 2 loopback [HPC3 §3.2]. One descriptor per received
  packet, EOXP set [HPC3 §2.2]. The MAC address comes from the NVRAM
  (`eaddr`) [MAME; SGH].
- SCSI (Indy: one narrow Fast SCSI-2 channel, two internal and five
  external devices [ITR §3.6.2; SGH]): WD33C93B address register at
  0x1FBC4003, data at 0x1FBC4007; 20 MHz clock [NB hpc/wdsc.c; LX
  sgiwd93.c].

## IOC2 and INT3 (Indy) / INT2 (I2)

IOC2 at PBUS ch6, 0x1FBD9800, 64 byte registers on word addresses [IOC
§4.0]:

| Addr | Reg |
|---|---|
| 0x1FBD9800-0x1FBD9824 | PI1 parallel: data, control, status, DMA control, int status, int mask, timers 1-4 |
| 0x1FBD9830, 34 | serial "port 1" command, data |
| 0x1FBD9838, 3C | serial "port 2" command, data |
| 0x1FBD9840, 44 | 8042 data, command/status |
| 0x1FBD9848, 4C | GC select, general control (init both 0xFF) |
| 0x1FBD9850 | front panel |
| 0x1FBD9858 | system ID |
| 0x1FBD9860 | read register |
| 0x1FBD9868 | DMA select |
| 0x1FBD9870 | reset register |
| 0x1FBD9878 | write register |
| 0x1FBD9880, 84 | INT3 local0 status, mask |
| 0x1FBD9888, 8C | local1 status, mask |
| 0x1FBD9890, 94, 98, 9C | map status, map mask0, map mask1, map polarity |
| 0x1FBD98A0 | timer clear (W: bit 0 timer0, bit 1 timer1) |
| 0x1FBD98A4 | error status: 0 EISA, 1 MC, 2 HPC bus error |
| 0x1FBD98B0-BC | 8254 counter 0, 1, 2, control word |

[IOC §4.0-4.6]. I2's INT2 has the same layout from 0x1FBD9000 (local0
0x00 ... timers 0x30-0x3C; 0x1C is INT2's LED register, 0x24 reserved)
[NB int2reg.h; LX ioc.h; IOC §2.5, §6].

- Local0 [IOC §4.5]: 0 FIFO full (GIO int0), 1 SCSI0, 2 SCSI1, 3 Ethernet,
  4 MC DMA done, 5 parallel, 6 graphics (GIO int1), 7 mappable 0. Local1:
  0 general purpose LOCAL1_N<0>, 1 front panel, 2 LOCAL1_N<2>, 3 mappable
  1, 4 HPC DMA done, 5 AC fail, 6 video vsync (VINO on Indy), 7 vertical
  retrace (GIO int2). A mask bit 1 enables; masks reset 0; status reads
  are unmasked. Map status: 4 keyboard/mouse, 5 serial DUART, the others
  general [IOC §4.5]; Linux: 0 Newport vertical status, 3 EISA (I2), 6/7
  Indy GIO EXP0/EXP1 [LX ip22.h]. Map polarity: 1 = active high; bits 4/5
  must stay 0 [IOC §4.5]. The GIO int0/1/2 wiring is MAME's [MAME ioc2.cpp].
- INT3 outputs, latched level inputs except the timers [IOC §2.5]: level 0
  local0, 1 local1, 2 timer0 (latched until timer clear bit 0), 3 timer1
  (bit 1), 4 bus error (not maskable). The MC turns them into the CPU's
  IP2-IP6; IP7 is the CPU's Count/Compare [MC §2.8; LX ip22-int.c, ip22.h;
  NB sgimips/machdep.c].
- 8254 (VTI 82C54 macrocell): counter 2 is fed 1 MHz (a divide-by-20),
  counter 2's output clocks counters 0 and 1, whose terminal counts are
  the timer0/timer1 interrupts; the same as INT2's [IOC §2.4; LX ioc.h
  "exactly 1MHz"; MAME ioc2.cpp]. Clock use: Linux calibrates Count against
  counter 2 and ticks on Count/Compare (it calls the 8254 interrupt path
  buggy) [LX ip22-time.c]; NetBSD ticks on Count/Compare on IP22+24 and on
  8254 counter 0 on the IP12 [NB dev/int.c, sgimips/machdep.c]; IRIX's
  choice is not documented in these sources (see open questions).
- System ID [IOC §4.6]: 7:5 chip revision (0 = discrete IOC), 4:1 board
  revision, 0 system type (0 Guinness/"Sapphire", 1 Full House); Guinness
  reads chip rev 1 [IOC §6]. MAME: 0x26 Indy, 0x11 Indigo2 [MAME ioc2.h].
- Front panel (Indy): 7 volume-up held (0 = pressed), 6 volume-up
  interrupt, 5 volume-down held, 4 volume-down interrupt, 1 power-button
  interrupt, 0 power state (write 0: power off); interrupt bits clear by
  writing 1; panel interrupt is local1 bit 1 [IOC §2.6, §4.6; LX
  ip22-reset.c]. I2's "power control" register has only bits 1:0 [IOC §6].
- Read register: 7 Ethernet link (0 = TP link), 6 Ethernet power, 5 SCSI1
  power (I2), 4 SCSI0 power. DMA select: 5:4 serial clock (00 10 MHz
  default, 01 6.67 MHz, 1x external), 2 parallel DMA, 1:0 ISDN DMA. Reset
  register (0 = in reset, cleared at reset): 0 parallel, 1 keyboard/mouse,
  2 EISA (I2), 3 ISDN (Indy), 5:4 LEDs. Write register: 7/6 +5 V margin
  high/low, 5 UART1 PC (RS-232) mode, 4 UART2 PC mode (0 = RS-422 Mac
  mode), 3 Ethernet auto select, 2 AUI (manual), 1 UTP 100 ohm, 0 squelch
  -4.5 dB [IOC §4.6].
- Serial: a VTI 85CX30 (Z85C30 plus the 85C230's FIFOs and WR7')
  in Indy, a Zilog 85C230 in I2 [IOC §2.1, §6]. Address bit 1 selects the
  channel (high = "channel 2"), bit 0 data/command [IOC §4.1]; NetBSD maps
  0x1FBD9830 as SCC channel B and 0x1FBD9838 as channel A, and ARCS
  `serial(0)` to channel A [NB dev/zs.c]. Baud generator: the PROM sets
  WR11 0x50 (BRG clocks), WR14 0x01 (BRG from RTxC), time constant 10 for
  9600 baud from 3.6864 MHz [MAME comment, indy_indigo2.cpp]; NetBSD and
  Linux assume 3.672 MHz [NB zs.c]. Ports are Mac-style 8-pin DIN, RS-232
  or RS-422 by software, up to 38.4 kbit/s [ITR §3.6.4].
- Keyboard/mouse: PS/2 through an 8042 macrocell with a standard PC BIOS
  (I2: Intel 8242 with Award BIOS) [IOC §2.3, §6].

## DS1386 clock and NVRAM (Indy) / DS1286 (I2)

- HPC3's battery-backed RAM chip select: DS1286, or DS1386 with up to 32
  KB RAM using all 16 PBUS address bits [HPC3 §2.6.3.4]. Indy: DS1386-8K;
  I2: DS1286 [LX ip22-nvram.c; MAME]. Byte register n at 0x1FBE0000 +
  4n (+3 for byte access) [NB dev/dsclock.c; LX hpc3.h].
- Registers [DS1386]: 0 hundredths, 1 seconds, 2 minutes, 3 minute alarm,
  4 hours (bit 6 12-hour, bit 5 PM or 20s), 5 hour alarm, 6 day, 7 day
  alarm, 8 date, 9 month (7 EOSC: 0 runs, 6 ESQW), A year, all BCD; B
  command (7 TE transfer enable: 0 freezes the user copy, ...), C/D
  watchdog hundredths/seconds; RAM from 0x0E to 0x1FFF (8K) or 0x7FFF.
- Year: IRIX stores year-1970 for years before 1985, else year-1940 [NB
  sgimips/clockvar.h].
- Indy NVRAM environment: 16-bit words, word n at DS1386 bytes 0x40+2n
  (high byte first) [LX ip22-nvram.c, hpc3.h bbram]. Its variable layout
  is not in these sources (open question).
- The DS1386 watchdog can power the Indy back on (RTC_TMR_N) [IOC §2.6.1];
  Linux disables it before power-off [LX ip22-reset.c].

## Newport (XL) graphics (Indy and I2)

- Chips [REX3 §1.4]: REX3 raster engine (GIO64 slave, Display Control Bus
  master), RB2 (byte deserialisers, logic ops), VRAM framebuffer (2 Mbit
  parts, 8-way interleave), RO1 (serial-port readout), XMAP9, CMAP, VC2
  (video timing, cursor, DIDs), RAMDAC (Bt445 [LX newport_con.c]) with the
  gamma tables. No geometry engine: the host CPU does geometry and Z.
- Framebuffer [REX3 §1.3, §3.2]: 1280 x 1024 visible plus 64 columns off
  screen; up to 76 Hz; XL8: 8 pixel + 2 pop-up + 2 CID planes; XL24: 24
  pixel + 8 overlay (or 4+4) + 2 PUP + 2 CID. Physical coordinates start
  at (4096, 4096); X11 loads XYWIN with 4K,4K [REX3 §3.2]. Linux: an
  8-plane board has CMAP0 revision bit 7 set on board rev > 1 [LX].
- REX3 at 0x1FnF0000, n = 0/4/8/C from the slot strap (graphics:
  0x1F0F0000); offset +0x0800 on any register issues GO; 0x1nnn registers
  are a protected page [REX3 §3.1]. Main registers: 0x0000 DRAWMODE1,
  0x0004 DRAWMODE0, 0x0008 LSMODE, 0x000C LSPATTERN, 0x0014 ZPATTERN,
  0x0018 COLORBACK, 0x001C COLORVRAM, 0x0028/2C SMASK0, 0x0100-0x010C
  X/YSTART, X/YEND, 0x0114 XYMOVE, 0x0118-0x0134 Bresenham, 0x0148
  XSTARTI, 0x0150 XYSTARTI, 0x0154 XYENDI, 0x0158 XSTARTENDI, 0x0200-0x021C
  colours and slopes, 0x0220 WRMASK, 0x0224 COLORI, 0x0230/34 HOSTRW0/1,
  0x0238 DCBMODE, 0x0240/44 DCBDATA0/1, 0x1300-0x131C SMASK1-4, 0x1320
  TOPSCAN, 0x1324 XYWIN, 0x1328 CLIPMODE, 0x1330 CONFIG, 0x1338 STATUS
  (read clears interrupts), 0x133C USER_STATUS, 0x1340 DCBRESET [REX3
  table 7].
- DRAWMODE0: 1:0 opcode (0 NOOP, 1 READ, 2 DRAW, 3 SCR2SCR), 4:2 address
  mode (0 SPAN, 1 BLOCK, 2 I_LINE, 3 F_LINE, 4 A_LINE), 5 DOSETUP, 6
  COLORHOST, 7 ALPHAHOST, 8 STOPONX, 9 STOPONY, 10/11 SKIPFIRST/LAST, 12
  ENZPATTERN, 13 ENLSPATTERN, 14 LSADVLAST, 15 LENGTH32, 16 ZPOPAQUE, 17
  LSOPAQUE, 18 SHADE, 19 LRONLY, 20 XYOFFSET, 21 CICLAMP, 22 ENDPTFILTER,
  23 YSTRIDE [REX3 table 8-10]. DRAWMODE1: 2:0 planes (reset 1: 1 RGB/CI,
  2 RGBA, 4 overlay, 5 PUP, 6 CID), 4:3 draw depth (4/8/12/24), 5 DBLSRC,
  6 YFLIP, 7 RWPACKED, 9:8 host depth (4/8/12/32), 10 RWDOUBLE, 11
  SWAPENDIAN, 14:12 COMPARE (reset 7), 15 RGBMODE (reset 1), 16 DITHER, 17
  FASTCLEAR (reset 1), 18 BLEND, 21:19 SFACTOR, 24:22 DFACTOR, 25
  BACKBLEND, 26 PREFETCH, 27 BLENDALPHA, 31:28 LOGICOP (reset 3 = SRC; 0
  zero ... 15 one, the usual 16) [REX3 §3.1.1.2].
- DCBMODE: 1:0 data width (0 4 bytes, 1 1, 2 2, 3 3), 2 ENDATAPACK, 3
  ENCRSINC, 6:4 CRS (slave register select), 10:7 slave address (reset
  0xF), 11/12 sync/async acknowledge, 17:13 CS width, 22:18 CS hold, 27:23
  CS setup, 28 SWAPENDIAN [REX3 table 19]. Slaves: 0 VC2, 1 both CMAPs, 2
  CMAP0, 3 CMAP1, 4 both XMAPs, 5 XMAP0, 6 XMAP1, 7 RAMDAC, 8 video CC1,
  9 AB1, 10 LG3 video, 11 SAA7191 [LX newport.h; NB newportreg.h].
- VC2 [VC2 §3.1]: CRS 0 index (5 bits), CRS 1/2 the indexed register's
  high/low byte, CRS 3 external RAM data. Indexed: 0x00 video entry ptr,
  0x01 cursor entry ptr, 0x02/03 cursor X/Y, 0x04 current cursor X, 0x05
  DID entry ptr, 0x06 scanline length, 0x07 RAM address, 0x08-0x0F
  running pointers (diagnostic), 0x10 display control (0 vertical
  interrupt enable, 1 blackout (0 = black), 2 video timing enable, 3 DID
  enable, 4 cursor function, 5 gensync, 6 interlace, 7 cursor enable,
  ...), 0x1F configuration (0 soft reset (0 resets), 1 slow clock, 2-4
  error flags, revision). 32K x 16 external SRAM (expandable to 64K) holds
  the video timing tables, the 64 x 64 x 1 cursor and DID run-length
  tables [VC2 §1.3].
- XMAP9 [XMAP9 §3.1]: CRS 0 config (2: 1 = 8-bit system, ...), 1 revision,
  2 mode FIFO entries free, 3 cursor CMAP MSB, 4 pop-up CMAP MSB, 5 mode
  register table (write: 8-bit index + 24-bit entry; updated in blanking),
  7 mode table address. 32 mode entries indexed by the 5-bit DID from the
  VC2: 23:19 aux CMAP MSBs, 18:16 overlay/underlay mode, 15 alpha, 13:12
  video mode, 11:10 pixel size (4/8/12/24), 9:8 CI or RGB map 0-2, 7:3
  CMAP MSBs (the CMAP takes a 13-bit address, 8192 entries), 2 gamma
  bypass, 1 overlay buffer, 0 pixel buffer [XMAP9 table 3c].
- Monitor: a 4-bit ID in CMAP1's revision register bits 7:4; on an
  unknown monitor the Indy runs 1024x768 60 Hz unless PROM `monitor` is h
  (1280x1024 60 Hz) or S (1280x1024 76 Hz) [NB gio/newport.c]; MAME's
  IRIX images want `setenv monitor h` [MAME hash/sgi_mips_hdd.xml].
- Text drawing: Linux and NetBSD draw each glyph as a BLOCK DRAW with
  ENZPATTERN (one ZPATTERN write per glyph row, GO), STOPONX, LENGTH32,
  colour index in COLORI [LX newport_con.c; NB gio/newport.c]. How the
  PROM draws its console is not documented here (open question).
- Interrupts: vertical retrace via GIO int2 (local1 bit 7), REX3 STATUS
  bit 5 VRINT [REX3 §3.1.1.5; MAME].
- Indy PROM framebuffers: Newport XL8/XL24 and Express XZ (XZ needs a
  PROM of 20 Jun 1994 or later) [SGH]; dual-head XL needs a second XL
  board and IRIX "5.3 for all Dual Head Indy" [SGH; SGS].

## PROM and firmware (Indy)

- 512 KB at 0x1FC00000 (reset vector 0xBFC00000) [MAME region 0x80000].
  MAME's images (one file per version, all sizes 0x80000) [MAME
  indy_indigo2.cpp]:

| File | PROM banner | CRC32 | SHA1 |
|---|---|---|---|
| ip24prom.070-9101-005.bin | Version 5.1.2 Rev B4 R4X00 Dec 9, 1993 | f5e41008 | 28b769b28218a1fcd0400dceef9a284dcfbdda5b |
| ip24prom.070-9101-007.bin | Version 5.0 Rev B6 Sep 28, 1994 | 70d8d1b1 | ade54cd2ecb7064957f8602894f05685e2f4e8fb |
| ip24prom.070-9101-008.bin | Version 5.3 Rev B7 R4X00 IP24 Feb 16, 1995 | ee0b55c4 | a752a4aef7e2c6086b8b0244e9f064861a11870f |
| ip24prom.070-9101-011.bin | Version 5.3 Rev B10 R4X00/R5000 Feb 12, 1996 | 5e7f7e3a | ac663a4db68528e400487e98cbf901f620fb30ce |
| ip22prom.070-1367-002.bin (I2) | Version 5.1.2 Rev B4 R4X00 Dec 9, 1993 | ae5ecd08 | 422568ae95282ee23b2fe123267f9b915a1dc3dc |
| ip22prom.070-1367-012.bin (I2) | Version 5.3 Rev E R4X00 Jan 29, 1996 | 54460c16 | 330d87b3a02a05fb49c85a569f6f84904587cb35 |

  MAME sets: indy_4610 and indy_4613 (all four Indy PROMs, default B10),
  indy_5015 (B10 only), indigo2_4415 [MAME]. Only B10 runs an R5000 [MAME;
  SGH].
- ARCS: SGI's ARCS, close to the ARC standard but with class/type numbers
  moved [NB dev/arcbios/arcbios.h]. The System Parameter Block at physical
  0x1000: signature 0x53435241 "ARCS", length, version, firmware vector
  pointer at 0x1020 [ARC §4.2.2; NB arcbios.h]. NetBSD finds the machine by
  the digits of the root component's identifier ("SGI-IP22") [NB
  sgimips/machdep.c, arcbios.c].
- System Maintenance Menu: 1 Start System, 2 Install System Software, 3
  Run Diagnostics, 4 Recover System, 5 Enter Command Monitor (6 keyboard
  layout on later PROMs) [IAC; OG ch. 7]. Command Monitor: auto, boot [-f
  file] [-n], hinv, printenv, setenv [-p], unsetenv, resetenv, init, ls,
  single, passwd, resetpw, eaddr, date, version, off, ... [IAC].
- Variables kept in NVRAM [IAC]: netaddr, dbaud/rbaud, console (`g`
  graphics, `G` graphics with logo, `d` serial port 1; `d2` port 2
  [NBFAQ]), keybd, monitor (Indy), diskless, nogfxkbd, volume, pagecolor,
  ProbeAllScsi, prompoweroff (Indy), rebound, sgilogo, diagmode, root,
  dbgtty, ...; ARCS-only: ConsoleIn/ConsoleOut (set at startup),
  OSLoadPartition, OSLoader (default sash), SystemPartition,
  OSLoadFilename (default /unix), OSLoadOptions, AutoLoad (Yes/No). `eaddr`
  must hold the MAC address: `setenv -f eaddr 08:00:69:xx:yy:zz` [MAME].
- Names: old `dksc(ctl,unit,part)`, ARCS `scsi(0)disk(1)partition(8)`,
  `network(0)bootp()host:file`, `serial(0)`, `keyboard()`, `video()`
  [IAC].
- Boot: the PROM reads files only from bootp and disk volume headers; it
  loads sash from the volume header (partition 8, e.g. `dksc(0,1,8)sash`),
  which loads the kernel from OSLoadPartition [IAC]. Volume header in
  block 0: magic 0x0BE5A941, root and swap partition numbers, bootfile[16],
  device parameters, 15 directory entries (name[8], block, bytes), 16
  partitions (blocks, first, type: 0 volhdr, 6 volume, 7 EFS, 10 XFS, ...),
  checksum making the 32-bit sum of the structure zero; partition 8 volume
  header, 10 whole disk, 0 root, 1 swap, 6 usr [NB sys/bootblock.h,
  sgimips/disksubr.c].
- Diagnostics banner: "SGI Version 5.3 IP24 IDE field October 22, 1994"
  [OG ch. 7].

## Where the firmware and IRIX are (listed, not downloaded)

- PROM images: MAME's ROM set files above (Silicon Graphics copyright;
  MAME distributes only the checksums); complete MAME ROM collections
  circulate, including on archive.org, without a licence from SGI/HPE.
  CPU-module boot-mode EEPROM dumps (R4600PC-133, R5000PC-150): [EA]. Own
  hardware: the PROM can be dumped with an EPROM reader.
- IRIX (proprietary, SGI/now HPE; no free licence; the hosting sites rely
  on abandonware tolerance): MAME software list `sgi_mips` names CHDs of
  irix_5_1_1_a "Indy IRIX 5.1.1", irix_5_2_a "for Indy R4600PC and
  Challenge SX", irix_5_2_b "for Indy R4600SC/XZ and Presenter", irix_5_3,
  irix_5_3_a "for Indy R4400 175MHz", irix_5_3_c "for Indy including R5000",
  irix_6_2, irix_6_5 ... irix_6_5_30; `sgi_mips_hdd` installed disks
  (irix_5_2_hdd, irix_5_3_hdd, irix_6_2_hdd, ... with SHA1s) [MAME
  hash/sgi_mips.xml, sgi_mips_hdd.xml]. archive.org items:
  `sgi_IRIX_5.3_for_Indy_R4400_175MHz` (an .img), `sgi_irix_5.3`,
  `irix53xfs`, `sgi-irix-5.1-prerelease-june1993`, `IRIX62`,
  `sgiirix62cdset`, `sgi-irix-6.5-foundation-1`/`-2`, `irix-6-5-16`,
  `silicon-graphics-sgi-irix-6.5.22-and-6.5.30-full-cd-set-collection`,
  `irix65` (6.5.22 MAME CHD) (archive.org search, 2026-12-04). WinWorld:
  IRIX 6.5, 6.5.9, 6.5.21, 6.5.22 and patches [WW].

# Other emulators (compare, not copy)

- MAME (BSD-3-Clause): `ip12.cpp` (sets `indigo`, `pi4d35`, `pi4d30`
  without a PROM dump; the PROM runs and IRIX 4.0.5 and 5.3 install from a
  CD at SCSI ID 4, no sound, LG1 drawing only what the PROM uses; INT2's
  bus error and the FPU interrupt routing are TODO), `pic1`, `hpc1` (no
  HPC1.5 little-endian mode, parallel and DSP stubs), `int2`, `light`,
  `kbd` [MAME]. `indy_indigo2.cpp`, `mc`, `hpc3`, `ioc2`, `hal2`, `vino`,
  `newport`: the Indy sets work with imperfect graphics and sound, the
  Indigo2 doesn't; IRIX installers need `eaddr` set [MAME].
- NetBSD runs on both (on the IP12 through its ARCS emulation) [NB].
  GXemul was not consulted.

# Open questions

IP12 (the PROM's run, 2026-12-05, settled the SYSID FPU bit, the WD33C93A's
clock, the NVRAM checksum, what the PROM does without graphics or a
keyboard; [PROM] above):
- The PIC watchdog's period; SYSID's VME RMW bit (4 or 5) and the Indigo's
  PIC revision; what the MODE register holds on an Indigo (the emulator's
  0x57 is a choice); what the PIC does on a bus timeout besides the
  exception or interrupt (which registers record it).
- What the hardware does with the PROM's three bytes to 0x1FB801F0; how
  INT2 decodes byte lanes.
- Where the DP8573A's INTR and MFO go on the IP12.
- INT2: local 1 bits 0 and 2; register 7 (config/LEDs on the IP12 per
  MAME, map polarity per NetBSD's IP20/IP22 view); the error status
  register at 0x1FB801E7; which INT2 line a bus error on a write raises
  (MAME: the PIC's Int5, not implemented).
- The timer IRIX uses for its clock on the IP12 (NetBSD: 8254 counter 0
  through counter 2's /8; IRIX unknown).
- What `state`'s bits other than 0x56 mean (the PROM writes 'V').
- The Seeq/SCSI/HPC1 register names (MAME and NetBSD name the Ethernet
  pointers differently); the HPC1's DMA timing.
- LG1/LG2: REX's full command set, VC1's registers and the video timing
  (MAME implements only the PROM's commands); LUT1 vs Bt479.
- GR2/Express graphics (XS, XZ, Elan) is not covered.
- Whether empty GIO slots (0x1F400000, 0x1F600000) time out (NetBSD's
  badaddr says mostly; the emulator: a bus error) while the graphics
  space doesn't (the PROM's unguarded LG1 probe).

IP22/IP24:
- IRIX's clock source on the Indy (8254 counter 0/1 or Count/Compare); the
  NVRAM variable layout and checksum in the DS1386 (IRIX's IP22nvram.h is
  not public); how the PROM draws console text; the CPU-bus clock of each
  module (50 MHz per [ITR], 66.67 MHz for the R4600-133 in MAME; a 175 MHz
  R4400 can't make 50 MHz with the EC ratios); whether the 512 KB PROM
  mirrors through its 2 MB window; what the Indy's Flash at 0x1FE00000
  holds; the MC revision on shipped Indys and its SYSID EISA bit (MAME says
  present; Guinness has no EISA, but VINO sits in EISA space); which SCC
  channel is the rear "serial port 1"; the PBUS DMA channel numbers for
  ISDN and the parallel port; PBUS PIO channels 7-9 on the Indy; the
  meaning of map status bits 1-2; what the CPU sees on an MC bus error (bus
  error exception vs interrupt only).

# Contradictions between sources

IP12:
- R3000A PRId: [R3051] 0x0230 (Imp 2) and Linux Imp 0x02, Indigo `hinv`
  "Revision 3.0"; [R30xx] gives the R3000A Imp 3 (Linux: Imp 3 = R6000).
  Taken: 0x0230.
- [R30xx] errata (checked 2026-12-05 against [R3051] and [R4K]): ch. 3 p.
  3-6 inverts `Status.KUc` ("1 for kernel, 0 for user"; ch. 7 p. 7-1 and
  [R3051 §5] have the real 0 = kernel, 1 = user) and `Status.CM` ("set if
  the cache contained data"; ch. 5 `_size_cache`/probing and [R3051 §5]
  have 1 = miss, 0 = hit); App. A `JALR` p. A-30 prose says an unaligned
  target faults before the delay slot, contradicting its own pseudocode,
  `JR` p. A-31 and [R4K App. A p. A-79] (it faults on target fetch after
  the delay slot); App. A's summary table (pp. A-80-82) mislabels `SLTI`/
  `SLTIU` (ops 10, 11) as `subi`/`subiu`, prints `COP0`/`COP1` in octal
  (24, 25 for 16, 17) and swaps `LWC1` (49) with `SWC1` (57) — use [R3051
  table 2.10] and the individual instruction pages instead.
- PIC SYSID: FPU bit "exists" (NetBSD) vs "1 = absent" (MAME): settled by
  the PROM (bit 0 clear: "with FPU"), MAME's reading. VME RMW bit 4
  (NetBSD) vs 5 (MAME): open.
- SCSI chip on the Indigo: WD33C93A (MAME) vs 33C93B (sgistuff); its clock
  10 MHz (MAME) vs 20 MHz (NetBSD, all HPCs): the PROM's Own ID (FS1:FS0
  10, a 16-20 MHz clock) settles it for 20.
- SCC baud clock 3.6864 MHz (MAME) vs 3.672 MHz (NetBSD): the PROM's time
  constant 10 at x16 from RTxC is exactly 9600 baud with 3.6864 MHz
  (9562.5 with 3.672): the emulator takes 3.6864.
- Clock chip: DP8573A (NetBSD) vs DP8572A (MAME's model).
- Indigo clock: 30 MHz (sgistuff's Indigo page) vs 33 MHz
  (`hinv`, MAME).
- The Indigo's PROM: "ARCS" (sgistuff) vs pre-ARCS (NetBSD, which emulates
  ARCS for the IP12 and identifies it by the "IP12/GR2 PROM" string).

IP22/IP24:
- Linux's `struct sgimc_regs` puts RPSS_CTR at 0x100C and the DMA block
  at 0x1FF4-0x2044; the MC spec (and MAME) has 0x1FA01000/4 and
  0x1FA02000-0x1FA02048/C, 0x1FA02070/4 [MC §5; LX mc.h; MAME].
- CPUCTRL0 bits 16-19: spec and NetBSD 16 warm restart, 17 reserved, 18
  LITTLE, 19 warm reset; Linux names 17 LENDIAN and 18 "warm reset,
  destroys memory" [MC §5.1; NB imcreg.h; LX mc.h].
- RPSS divider: spec/MAME 0x0104 (100 ns at 50 MHz); Linux writes 0x0101.
- SCSI CTL DIR: spec, NetBSD and Linux's code: 1 = memory to device;
  Linux's hpc3.h comment says the reverse.
- IOC reset-register LEDs: spec "5:4 LED bits"; Linux bit 4 red-else-green
  off, bit 5 green-else-amber off; NetBSD 0x10 green, 0x20 red, 0x40
  orange [IOC §4.6; LX ioc.h; NB iocreg.h].
- VC2 configuration index: spec and MAME 0x1F; Linux VC2_IREG_CONFIG 0x20
  [VC2 §3.1; LX newport.h; MAME newport.cpp].
- WD33C93B clock: NetBSD and Linux 20 MHz; MAME 10 MHz.
- SCC baud clock: 3.6864 MHz (MAME, the PROM's 9600-baud constant) vs
  3.672 MHz (NetBSD, Linux); IOC PCLK 10 MHz [IOC §4.6].
- MC SYSID: spec lists revisions A (0) and B (1); MAME reports 3; Linux
  changes the MEMCFG units at revision 5.
- GIO ID word: spec bit 16 width, 17 ROM; NetBSD bit 15 width, 16 ROM
  [GIO64 §2.10; NB gioreg.h].
- R4600SC clock: [ITR] 133 MHz; [SGS]'s 5.3 entry says 100 MHz R4600SC.
- Linux ioc.h calls local0 bit 4 GFXDMA, ip22.h and the spec MC DMA: the
  same source (the MC's graphics DMA), not a conflict.
