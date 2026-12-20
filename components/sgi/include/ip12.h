#pragma once

/*
 * The IRIS Indigo R3000's board (IP12), platform independent (no SDL, no
 * host calls): the R3000A and R3010A (components/mips), the PIC (memory
 * banks, the CPU control, mode and system ID registers, the parity and bus
 * error registers), the board revision register, INT2 and its 8254
 * (pit8254.h), HPC1.5's registers as far as the PROM uses them, its PBUS's
 * Z85130 ESCCs (escc.h: the serial ports, the keyboard and mouse lines), the DP8573A clock (dp8573.h) and the 93CS56 NVRAM (eeprom93cs56.h)
 * on HPC1.5's serial EEPROM lines, the boot PROM at 0x1FC00000, From
 * docs/hardware.md's IP12 part (NetBSD's sgimips as documentation, the
 * chips' data sheets); every decision the sources leave open is written
 * there and in ip12.c.
 *
 * the WD33C93A SCSI chip (wd33c93.h) on a bus of esp32emu's SCSI targets
 * (scsi.h: the machine's disks, CD-ROM, floppy drive), with HPC1.5's SCSI
 * DMA channel (descriptor chains in memory).
 *
 * the DSP56001 (esp32emu's dsp56k, when the host gives the machine one: else
 * its SRAM is memory and its interface's registers latches, and the PROM
 * finds no audio processor) behind HPC1.5's DSP interface: the 32K-word SRAM
 * both share, the registers both see (Y:$FFE0-$FFEF to the DSP), its DMA
 * between the SRAM and main memory, the interrupts each way (INT2 local 1
 * bit 4, the DSP's IRQA), the audio chip on its port B, the converters on
 * its SSI (the sound: ip12_audio_render()), the headphone MDACs.
 *
 * The Seeq 8003 Ethernet chip (seeq8003.h) with HPC1.5's Ethernet channels:
 * the frames IRIX sends go to the host (net_send), the host's come in
 * through ip12_net_receive() (a network of the host's: esp32emu's usernet).
 *
 * The Z85130 ESCCs (escc.h: esp32emu's Z8530 and what the ESCC adds); the
 * keyboard and the mouse (sgikbd.h) on the first one's channels A and B.
 *
 * LG1 graphics (lg1.h) at 0x1F3F0000 when the host gives the machine one,
 * its vertical retrace on INT2's local 1 bit 7.
 *
 * Not emulated yet (each answers as absent hardware: a read is a bus error,
 * a write the PIC's bus error interrupt; the first access logged): GR2
 * graphics, LG1's second head, GIO cards, VME. HPC1.5's parallel DMA channel
 * keeps its registers but moves no data.
 *
 * Time: the CPU's clocks (mips_t.clk) since power-on, 33 MHz.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mips.h"
#include "pit8254.h"
#include "dp8573.h"
#include "eeprom93cs56.h"
#include "escc.h"
#include "wd33c93.h"
#include "seeq8003.h"
#include "sgikbd.h"
#include "lg1.h"
#include "dsp56k.h"
#include "sgi.h"

#define IP12_BANKS          4       /* the PIC decodes four; an Indigo has sockets for three */
#define IP12_PROM_BYTES     (256 * 1024)
#define IP12_NVRAM_WORDS    128
#define IP12_SRAM_WORDS     32768   /* the DSP's: 32K x 24 bits */
#define IP12_DSP_HZ         20000000    /* the DSP56001's clock (MAME's ip12.cpp: a 20 MHz crystal) */
#define IP12_AUDIO_FRAMES   4096        /* the DSP's sound waiting for the host: stereo frames */

/* The memory a size in MB is made of on an Indigo: banks of four SIMMs, 8,
 * 16 or 32 MB a bank, at most one of 4 MB SIMMs (docs/hardware.md), the
 * larger first; false: none makes it
 */
bool ip12_memory_banks(unsigned mb, uint8_t bank_mb[IP12_BANKS]);

typedef struct {
    uint8_t bank_mb[IP12_BANKS];    /* each bank's SIMMs: 0 (empty), 8, 16 or 32 MB */
    uint8_t *bank_ram[IP12_BANKS];  /* their memory (bank_mb MB each, 4-aligned; host-order words since
                                       2026-12-16, the byte at pa the host's pa ^ 3: ip12.c's ram_get()) */
#ifdef MIPS_III
    sgi_model_t model;
#endif
    const uint8_t *prom;            /* the boot PROM, 256 KB, big-endian (sgi_prom_normalize()) */
    void *cache_mem;                /* the CPU's caches: ip12_cache_bytes() of them, 4-aligned */
    void *dcache_mem;               /* or apart: cache_mem the I-cache's ip12_icache_bytes(), this the
                                       D-cache's ip12_dcache_bytes() (NULL: both in cache_mem) */
    uint32_t *sram;                 /* the DSP's SRAM: IP12_SRAM_WORDS words (24 bits used) */
    uint16_t *nvram;                /* the NVRAM's 128 words (the host keeps them: ip12_nvram_new()) */
    /* The SCSI bus's targets by ID (the host attaches drives and media to
       them: scsi.h); NULL: none at that ID. ID 0 is the WD33C93A's own */
    scsi_target_t *scsi[8];
    /* LG1 graphics (lg1_init()'d by the host, its memory the host's too): NULL none */
    lg1_t *gfx;
    /* Messages (an absent device's first access, resets): NULL none */
    void (*log)(void *ctx, const char *text);
    /* A character out of a serial line (IP12_PORT1 ...), as its last bit leaves: NULL none */
    void (*serial_tx)(void *ctx, int line, uint8_t byte);
    /* The clock's time at power-on, Unix seconds (as local time); NULL: a new
       clock, stopped */
    int64_t (*time_now)(void *ctx);
    /* A frame the Indigo sent onto the Ethernet (destination, source, type,
       data; no CRC), as its transmit DMA finishes: NULL none (the frames go
       nowhere). net_buf: IP12_ENET_MAX bytes of the host's where a frame is
       put together (PSRAM on the Tab5: the machine's own state stays small;
       a longer frame is dropped) */
    void (*net_send)(void *ctx, const uint8_t *frame, int len);
    uint8_t *net_buf;
    /* The DSP56001 (the host's memory, dsp56k_init()'d by the machine): NULL
       none. audio_buf: IP12_AUDIO_FRAMES x 2 samples for its sound (NULL:
       its sound goes nowhere). dsp_ops: DSP56K_OPS_FULL words for its decoded
       instructions (dsp56k_set_ops(): 256 KB, PSRAM will do; NULL: the
       core's own 512, which IRIX's hdsp.lod outgrows playing sound).
       dsp_wake (NULL: the DSP runs in step with the CPU, on its thread): the
       DSP runs on another core, the machine's task calling ip12_dsp_work()
       when woken by this (called on the CPU's thread when a run is posted).
       dsp_jit, dsp_jit_code: the DSP's translator (esp32emu's
       dsp56k_jit_init(): its state and code space; NULL: none) */
    dsp56k_t *dsp;
    int16_t *audio_buf;
    uint32_t *dsp_ops;
    void (*dsp_wake)(void *ctx);
    void *dsp_jit, *dsp_jit_code;
    uint32_t dsp_jit_bytes;
    void *ctx;
} ip12_config_t;

/* The serial lines: the serial ports' SCC (1): port 1 (channel B, the
 * PROM's console) and port 2 (A); the keyboard and mouse SCC (0): A and B
 */
enum { IP12_PORT1, IP12_PORT2, IP12_KEYBOARD, IP12_MOUSE };

typedef enum {
    IP12_RESET_POWER,
    IP12_RESET_SYSRESET,            /* the PIC's CPU control bit 9 (VME SYSRESET) */
} ip12_reset_t;

#define IP12_ENET_MAX   1514        /* an Ethernet frame's bytes at most (no CRC) */

/* Where the physical address space's 4 MB units of local memory go */
enum { IP12_UNIT_NONE, IP12_UNIT_RAM, IP12_UNIT_EMPTY };

typedef struct ip12 {
    mips_t cpu;
    ip12_config_t cfg;
    const sgi_model_info_t *info;
    uint32_t clk_us;                /* CPU clocks a microsecond */
    /* the PIC */
    uint32_t cpuctrl, sysid, memcfg[2];
#ifdef MIPS_III
    uint32_t mc[64];                /* IP20 MC register latches, 8-byte stride */
#endif
    uint32_t refresh, parity, cpu_paraddr, dma_paraddr;
    uint32_t gio_slot[2], gio_burst, gio_delay;
    uint32_t tw[4];                 /* the three-way transfer registers (0x80000-0x8000C) */
    uint32_t gdma[6];               /* the graphics DMA registers (0xA0000-0xA0014) */
    bool bus_error;                 /* a write that timed out: the CPU's Int5 until cleared */
    uint32_t bus_error_addr;        /* (the first one's address, for the trace) */
    uint8_t *unit[64];              /* local memory: each 4 MB unit's host bytes (NULL: none) */
    uint8_t unit_kind[64];
    uint32_t floating;              /* the memory data bus's last word: what an empty bank reads */
    /* INT2 */
    uint8_t local0_mask, local1_mask, map_mask0, map_mask1, int2_config;
    uint8_t local0, local1;         /* the devices' requests (the status registers) */
    bool timer[2];                  /* the 8254's counters 0 and 1 latched (Int3, Int4) */
    uint64_t timer_seen[2];         /* their OUT's rising edges counted so far */
    pit8254_t pit;
    /* HPC1.5 */
    uint8_t aux;                    /* 0x1BF: 3 DI, 2 SK, 1 CS, 0 the console LED and PRE */
    uint32_t hpc_endian;
    uint32_t hpc_regs[64];          /* its DMA channels' registers (0x00-0xFF; the SCSI channel's 0x88-0x97 move data) */
    struct {                        /* HPC1.5's DSP interface (ip12.c, "The DSP56001") */
        uint32_t reg[16];           /* 0x180 + 4i, Y:$FFE0 + i: what both sides share (i 0-4, 6, 7, 12, 13),
                                       the CPU's own 10, 11, 14 (latches) */
        uint8_t cintstat, cintmask; /* the CPU's interrupt (0x1A0, 0x1A4) */
        uint16_t intstat, intmask, intconf, intpol;     /* the DSP's (Y:$FFE8-$FFEB) */
        uint64_t cpu_seen;          /* the CPU's clock the DSP was run up to */
        uint64_t target;            /* ... in DSP clocks */
        uint32_t ratio, frac;       /* DSP clocks a CPU clock (0.32), the fraction carried */
        uint64_t next_sync;         /* the CPU's clock at which the DSP is run up to it again */
        bool dma_busy;
        uint64_t dma_due;           /* (DSP clocks) */
        uint64_t slot_step;         /* DSP clocks a word (32.32) */
        unsigned rate;              /* the converters' frames a second (the audio chip's register 10) */
        unsigned words;             /* words sent since TE: even left, odd right */
        int16_t left;
        uint32_t audio_in, audio_out;   /* frames put into audio_buf, taken from it */
        uint16_t counter_pc;        /* the last COUNTER read's instruction (its poll seen) */
        uint32_t io_seq, counter_seq;
        uint16_t pb;                /* port B's pins as the DSP drives them */
        uint8_t chip[32];           /* the audio chip's registers as written */
        uint32_t handtx;            /* HANDTX writes (statistics) */
        uint32_t dmas;              /* DMAs (statistics) */
        /* cfg.dsp_wake's runs (ip12.c, "The DSP on another core"): the
           DSP's owner (one side at a time), the run posted, what the DSP's
           side left for the CPU's to do */
        uint32_t w_state;           /* W_CPU, W_POSTED (the other core's), W_DONE (atomic) */
        uint64_t w_target;          /* the posted run's end (DSP clocks) */
        bool w_running;             /* the DSP runs on the other core (its side's code asks) */
        bool w_irq;                 /* cintstat changed: the CPU's interrupt to work out */
        uint32_t w_inval_lo, w_inval_hi;   /* DMA to memory: translated code there to drop (hi 0: none) */
        uint64_t posts;             /* runs posted (statistics) */
        uint64_t joins[2], spins[2];    /* waits for a posted run (the periodic sync's, the others'), their spins */
#ifdef DSP56K_PATHSTAT
        uint64_t wait_clk[2];           /* (a measurement build: the host CPU's clocks in those waits) */
        uint64_t c1_insns, c1_cycles;   /* (... the CPU's core's instructions retired and clocks, at its DSP
                                           syncs: the Tab5's core 1) */
        uint32_t c1_last[2];
        uint64_t w_calls, w_clk, w_insns;   /* (... the DSP's core's runs posted to it, their clocks and
                                               instructions retired: the Tab5's core 0) */
#endif
    } hd;
    uint8_t mdac[4];                /* the headphone gain MDACs (0xD30-0xD3F; the DSP's Y:$FFFC-$FFFF) */
    uint8_t lpt[16];                /* the parallel port's external registers (0x130-0x13F: latches) */
    eeprom93cs56_t eeprom;
    dp8573_t rtc;
    escc_t scc[2];                  /* 0: the keyboard and mouse (0x1FB80D00), 1: the serial ports */
    sgikbd_t kbd;
    sgims_t mouse;
    wd33c93_t scsi;                 /* the WD33C93A (0x1FB80120: A0 is address bit 2) */
    seeq8003_t seeq;                /* the Ethernet chip (0x1FB80100: register n at +4n) */
    bool enet_pending;              /* HPC1.5's Ethernet interrupt (0x3C bit 1) */
    uint8_t enet_tx_status, enet_rx_status;     /* the Seeq's last statuses as the HPC latched them */
    uint32_t enet_frame;            /* the frame going out: its bytes so far */
    uint32_t enet_frames;           /* frames sent */
    uint32_t enet_rx_frames;        /* frames received into memory */
    uint64_t next_event;
    uint64_t next_vblank;           /* the graphics' next vertical retrace (60 Hz) */
    bool vr_pending;                /* the retrace's interrupt latched (local 1 bit 7) */
    bool reset_pending;
    bool stop;                      /* set with mips_end_run(): ip12_run() returns (a breakpoint) */
    uint32_t logged;                /* absent devices already logged */
    uint32_t io_trace_lo, io_trace_hi;      /* physical accesses logged between these (0: none) */
    bool scsi_trace;                /* each CDB and the WD33C93A's interrupts logged */
    uint32_t dsp_trace;             /* the DSP's next n instructions logged (disassembled, with SP, LA, LC) */
    uint32_t *dsp_prof;             /* NULL, or 65536 counts: the DSP's instructions by P address (run one at a time) */
    uint64_t resets;
} ip12_t;

/* The bytes the CPU's caches take */
uint32_t ip12_cache_bytes(void);
uint32_t ip12_icache_bytes(void);
uint32_t ip12_dcache_bytes(void);
/* A new NVRAM: the PROM's own defaults (what it writes when it finds the
 * checksum wrong), but the console on serial port 1 (no graphics yet), an
 * Ethernet address (SGI's are 08:00:69:xx:xx:xx), the checksum; the words
 * the PROM doesn't use erased (all ones)
 */
void ip12_nvram_new(uint16_t nvram[IP12_NVRAM_WORDS], const uint8_t ether[6]);
/* The NVRAM's checksum as the PROM works it out (byte 49 holds it): from
 * 0xA5, each of the first 64 words' two bytes XORed in (word 24's high byte
 * alone: its low byte is the checksum), then a rotate left
 */
uint8_t ip12_nvram_checksum(const uint16_t nvram[IP12_NVRAM_WORDS]);

/* The machine from its configuration, powered on */
void ip12_init(ip12_t *m, const ip12_config_t *cfg);
void ip12_reset(ip12_t *m, ip12_reset_t kind);
/* Runs until the CPU's clock reaches `until` */
void ip12_run(ip12_t *m, uint64_t until);
/* A frame from the Ethernet (destination first, no CRC; under 60 bytes
 * padded): IP12_NET_TAKEN (in IRIX's next receive buffer), IP12_NET_DROPPED
 * (not for this station by the Seeq's address match, its receiver or the
 * interface reset, or no Ethernet frame: gone, as on a real segment),
 * IP12_NET_BUSY (the receive channel stopped or out of buffers: offer it
 * again later). Between ip12_run()s, on the machine's thread */
enum { IP12_NET_TAKEN, IP12_NET_DROPPED, IP12_NET_BUSY };
int ip12_net_receive(ip12_t *m, const uint8_t *frame, int len);

/* The DSP's sound (its SSI's words to the converters, scaled by the
 * headphone MDACs as the speaker hears them) since the last call:
 * ip12_audio_read() the stereo frames as made, at ip12_audio_rate() frames
 * a second, up to max; ip12_audio_render() all of them stretched to n
 * frames (a host's share of an emulated frame; nothing made: silence).
 * Between ip12_run()s, on the machine's thread */
int ip12_audio_read(ip12_t *m, int16_t *dst, int max);

/* With cfg.dsp_wake: the DSP's posted run, on the other core (false: none
 * was posted). ip12_dsp_quiesce(): on the CPU's thread, the posted run
 * waited for and its effects taken (before the machine is set up or reset
 * from outside, or its state read) */
bool ip12_dsp_work(ip12_t *m);
void ip12_dsp_quiesce(ip12_t *m);

/* A run posted and not yet taken (the other core's look, without taking it) */
static inline bool ip12_dsp_pending(ip12_t *m)
{
    return __atomic_load_n(&m->hd.w_state, __ATOMIC_SEQ_CST) == 1;     /* (ip12.c's W_POSTED) */
}
unsigned ip12_audio_rate(const ip12_t *m);
void ip12_audio_render(ip12_t *m, int16_t *dst, int n);

/* A character into a serial line's receiver (it lands at the line's rate);
 * false if its queue is full
 */
bool ip12_serial_input(ip12_t *m, int line, uint8_t byte);
/* A break on a serial line (on: held at space) */
void ip12_serial_break(ip12_t *m, int line, bool on);
/* A key on the Indigo's keyboard (its code: sgikbd_from_hid()) pressed or
 * released
 */
void ip12_key(ip12_t *m, int code, bool down);
/* The mouse moved (dx right, dy down) and its buttons (1 left, 2 right, 4
 * middle)
 */
void ip12_mouse(ip12_t *m, int dx, int dy, uint8_t buttons);
/* Whether the NVRAM was written since the last call (the host saves it) */
bool ip12_nvram_changed(ip12_t *m);
/* The console LED (HPC1.5's aux bit 0) */
static inline bool ip12_led(const ip12_t *m)
{
    return (m->aux & 1) != 0;
}

/* Physical memory as the CPU sees it (no side effects): a byte of RAM or
 * the PROM, or -1 where neither is
 */
int ip12_peek_phys(const ip12_t *m, uint32_t pa);
/* A virtual address's byte (kseg0 and kseg1 only; -1 elsewhere) */
int ip12_peek(const ip12_t *m, uint32_t va);
void ip12_poke(ip12_t *m, uint32_t va, uint8_t v);
