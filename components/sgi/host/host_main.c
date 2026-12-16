/*
 * The IRIS Indigo R3000 (IP12) on the host, without a window: for traces
 * and tests.
 *
 *   build/sgi_host <boot PROM> [milliseconds]
 *
 * The PROM in either byte order (MAME's dumps as they are). Environment:
 *   SGI_RAM_MB=<n>     memory (8-96 in banks of 8, 16, 32 MB; default 16)
 *   SGI_TRACE=<n>      the first n instructions, disassembled
 *   SGI_TRACE_AT=<k>   ... from the k-th instruction on
 *   SGI_RING=<n>       the last n instructions at the end (default 32)
 *   SGI_STOP=<pc>      stop when the CPU gets there (the ring and the state)
 *   SGI_IO=<lo>-<hi>   physical accesses outside memory and the PROM between
 *                      those addresses logged (hex)
 *   SGI_IO_FROM=<ms>   ... only from then on (a long run's moment)
 *   SGI_EXC=1          every exception logged (code, EPC, BadVAddr)
 *   SGI_EXCSTOP=<code>[:<pc>]   stop at the first exception with that code
 *                      (4 AdEL, 5 AdES, 6 IBE, 7 DBE, 10 RI ...), at that EPC
 *                      if given (the ring and the state); code 99: any
 *   SGI_NVRAM=<file>   the NVRAM's 256 bytes, read at the start (if there)
 *                      and written at the end (default: a new one each run)
 *   SGI_NVRAM_ERASED=1 a new NVRAM erased (all ones), as a new 93CS56: the
 *                      PROM finds its checksum wrong and writes its defaults
 *   SGI_TYPE=<ms>:<text>[;...]   typed into serial port 1 at those times
 *                      (\r or \n Return, \e Escape)
 *   SGI_SCSI<id>=<kind>:<image>  a drive at SCSI ID 1-7: disk, cdrom (512-byte
 *                      blocks, read only) or floppy (removable); the image
 *                      read and written in place (cdrom: read only)
 *   SGI_TIME=<seconds|now>   the clock at power-on, Unix seconds or the host's
 *                      time (default 2026-12-05 00:00 UTC: runs that match;
 *                      IRIX reconfigures its kernel when files are newer)
 *   SGI_SCSI_TRACE=1   each CDB and the WD33C93A's interrupts logged
 *   SGI_DIS=<va>:<n>   n instructions from va (kseg0/kseg1) disassembled at the
 *                      end (code IRIX loaded)
 *   SGI_STDIN=1        stdin typed into serial port 1 as it comes (a script
 *                      can answer the prompts); the run ends at EOF + 1 s
 *                      of machine time, or at [milliseconds] if given
 * SIGUSR1 prints the machine's state to stderr (the run goes on).
 *   SGI_OPSTAT=<from>[:<to>]  ms of machine time: each opcode's share, the PC's
 *                      segments, loads and stores, exceptions, runs between
 *                      branches (what a translating core meets)
 *   SGI_NOJIT=1        no translating core (it runs with SGI_FAST only: the
 *                      hook needs the interpreter); SGI_JITARENA=<KB> its
 *                      code's room (default 2048); SGI_JITNOINLINE loads
 *                      and stores through the C helpers, SGI_JITNOJR JR
 *                      and JALR out to the dispatcher (to compare)
 *   SGI_FETCHHIT=1     cached fetches cost a hit's clock even when they miss
 *                      (the translator's rule; with SGI_JITMAX=1 a translated
 *                      run then matches the interpreter's clock for clock)
 *   SGI_NOWAIT=1       no wait-loop skip (mips.h: IRIX's idle loop run
 *                      instruction by instruction, as before 2026-12-06)
 *   SGI_FAST=1         no per-instruction hook: no trace, ring or SGI_STOP
 *                      (about twice as fast)
 *   SGI_TLBLOG=<ms>    from then on each TLBWI, TLBWR and TLBP logged (the
 *                      entry, EntryHi, EntryLo, the PC) and each exception
 *   SGI_GFX=1          an LG1 graphics board (its picture: SGI_SHOT)
 *   SGI_CONSOLE=<c>    the NVRAM's console set to c (g: graphics, d: serial)
 *   SGI_SHOT=<prefix>  the graphics' picture at the end: <prefix>.ppm (and
 *                      <prefix>.lg1: its memory and lg1_t, raw);
 *                      SGI_SHOT_EVERY=<ms> also <prefix>-<ms>.ppm that often
 *   SGI_KTYPE=<ms>:<text>[;...]  typed on the Indigo's keyboard (US layout,
 *                      \r Return, \e Escape), a key every 40 ms
 *   SGI_MOUSE=<ms>:<dx>:<dy>:<buttons>[;...]  the mouse (dy down; buttons
 *                      1 left, 2 right, 4 middle). Under X (IRIX 5.3,
 *                      a move every 100 ms) a move of c counts, |c| > 4,
 *                      takes the pointer 2c - 4 pixels; it starts at
 *                      (511, 383)
 *   SGI_NET=1          the Ethernet on esp32emu's usernet (192.0.2.0/24: the
 *                      gateway 192.0.2.2 is this PC's 127.0.0.1 and the way
 *                      out, DNS at .3; IRIX's own 192.0.2.1 fits);
 *                      SGI_NET=<host port>:<guest port>[,...] also forwards
 *                      this PC's ports (127.0.0.1 only) to IRIX's. The
 *                      machine then never runs ahead of real time (IRIX's
 *                      timers, TCP's and routed's, against the PC's)
 *
 *   SGI_DSP=0          no DSP56001 (its registers latches, no audio processor
 *                      for the PROM to find)
 *   SGI_DSPTRACE=<n>   the DSP's first n instructions, disassembled
 *   SGI_DSPLOG=<ms>    the DSP's state that often (its registers, SRAM words 0-3)
 *   SGI_JITLOG=<ms>    the MIPS translator's counts that often (the console's J)
 *                      and the instructions, rvsim's RISC-V instructions and calls into C so far
 *   SGI_JITNOISO=1     the caches isolated or swapped: interpreted (to compare)
 *   SGI_JITCHAIN=<clocks>[:<far>]  a chain of linked blocks' clocks (64), and
 *                      from where the wait check would find no loop (1024)
 *   SGI_DSPPROF=<ms>   from then on the DSP's instructions counted by address:
 *                      the 40 commonest at the end, disassembled
 *   SGI_WAV=<file>     the DSP's sound (ip12_audio_read()) as a 16-bit stereo
 *                      WAV file, at the converters' rate when it starts
 *   SGI_DSPTHREAD=1    the DSP on a thread of its own (ip12.h's dsp_wake, as
 *                      the Tab5 runs it on its other core)
 *   SGI_DSPJIT=1       the DSP's translator (esp32emu's dsp56k_jit.c, as on the
 *                      Tab5; its RISC-V through rvjit's simulator)
 *
 * Serial port 1's output (the PROM's console) goes to stdout as it's sent;
 * the other lines' to stderr, marked. The traces go to stdout too.
 */
#define _FILE_OFFSET_BITS 64
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <semaphore.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "ip12.h"
#include "sgi_drives.h"
#include "usernet.h"
#ifdef MIPS_JIT
#include "mips_jit.h"
#endif

static ip12_t s_m;

/* ---- The Ethernet on usernet (SGI_NET) ---- */

static usernet_t *s_net;
static uint8_t s_net_buf[IP12_ENET_MAX];

static void net_send(void *ctx, const uint8_t *frame, int len)
{
    (void)ctx;
    usernet_from_guest(s_net, frame, len);
}

static void net_log(void *ctx, const char *text)
{
    (void)ctx;
    fprintf(stderr, "%s\n", text);
}

/* Between slices: the sockets, then the frames the Indigo has buffers for */
static void net_run(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    usernet_poll(s_net, (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000));
    const uint8_t *f;
    int n;
    while ((n = usernet_peek(s_net, &f)) > 0 && ip12_net_receive(&s_m, f, n) != IP12_NET_BUSY) {
        usernet_pop(s_net);
    }
}

static bool net_start(const char *spec)
{
    usernet_config_t nc = { .loopback_only = true, .log = net_log };
    for (const char *p = spec; *p && strchr(p, ':') && nc.nfwd < USERNET_FORWARDS;) {
        unsigned h, g;
        if (sscanf(p, "%u:%u", &h, &g) != 2 || !h || h > 65535 || !g || g > 65535) {
            fprintf(stderr, "SGI_NET: %s: not <host port>:<guest port>[,...]\n", spec);
            return false;
        }
        nc.fwd[nc.nfwd].host_port = (uint16_t)h;
        nc.fwd[nc.nfwd++].guest_port = (uint16_t)g;
        p = strchr(p, ',');
        if (!p) {
            break;
        }
        p++;
    }
    s_net = usernet_new(&nc);
    if (!s_net) {
        fprintf(stderr, "SGI_NET: no network\n");
        return false;
    }
    for (int i = 0; i < nc.nfwd; i++) {
        fprintf(stderr, "network: 127.0.0.1:%u -> IRIX's port %u\n", nc.fwd[i].host_port, nc.fwd[i].guest_port);
    }
    return true;
}
static uint8_t s_prom[IP12_PROM_BYTES];
static uint16_t s_nvram[IP12_NVRAM_WORDS];
static uint8_t *s_bank[IP12_BANKS];
static void *s_cache;
static uint32_t s_sram[IP12_SRAM_WORDS];
static dsp56k_t s_dsp;
static int16_t s_audio[IP12_AUDIO_FRAMES * 2];
static FILE *s_wav;
static uint32_t s_wav_frames, s_wav_rate;

static void wav_put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* The WAV file's header (again at the end, with the sizes) */
static void wav_header(void)
{
    uint8_t h[44] = { 'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 2, 0,
                      0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0 };
    wav_put32(h + 4, 36 + s_wav_frames * 4);
    wav_put32(h + 24, s_wav_rate);
    wav_put32(h + 28, s_wav_rate * 4);
    wav_put32(h + 40, s_wav_frames * 4);
    fseek(s_wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), s_wav);
    fseek(s_wav, 0, SEEK_END);
}

static void wav_drain(void)
{
    int16_t buf[512 * 2];
    int n;
    while ((n = ip12_audio_read(&s_m, buf, 512)) > 0) {
        if (!s_wav_rate) {
            s_wav_rate = ip12_audio_rate(&s_m);
        }
        for (int i = 0; i < 2 * n; i++) {              /* (little-endian samples) */
            uint8_t b[2] = { (uint8_t)buf[i], (uint8_t)((uint16_t)buf[i] >> 8) };
            fwrite(b, 1, 2, s_wav);
        }
        s_wav_frames += (uint32_t)n;
    }
}
static scsi_target_t s_scsi[8];
static int s_scsi_fd[8] = { -1, -1, -1, -1, -1, -1, -1, -1 };

static long s_trace_from, s_trace_n;
static uint32_t s_stop_pc;
static bool s_stop_set, s_stopped, s_exc;
static int s_excstop = -1;
static uint32_t s_excstop_pc;
static uint64_t s_count, s_exc_seen;

#define RING_MAX 4096
static struct { uint32_t pc, insn; } s_ring[RING_MAX];
static int s_ring_n = 32;

static volatile sig_atomic_t s_usr1;
static void ts_report(void);

static void on_usr1(int sig)
{
    (void)sig;
    s_usr1 = 1;
}

/* SIGUSR1: where the machine is, without stopping it */
static void usr1_state(void)
{
    const mips_t *c = &s_m.cpu;
    fprintf(stderr, "[state] %.3f s machine time, %llu instructions, PC %08X Status %08X Cause %08X EPC %08X; "
            "INT2 local0 %02X/%02X local1 %02X/%02X timers %d%d; WD33C93A ASR %s%s%s wait %d status %02X phase "
            "%02X; HPC SCSI ctl %08X bc %u; Ethernet pending %d\n",
            (double)c->clk / s_m.clk_us / 1e6, (unsigned long long)c->insns, (unsigned)c->pc, (unsigned)c->status,
            (unsigned)c->cause, (unsigned)c->epc, s_m.local0, s_m.local0_mask, s_m.local1, s_m.local1_mask,
            s_m.timer[0], s_m.timer[1], s_m.scsi.intr ? "INT " : "", s_m.scsi.busy ? "BSY " : "",
            s_m.scsi.connected ? "connected" : "", s_m.scsi.wait, s_m.scsi.status, s_m.scsi.reg[0x10],
            (unsigned)s_m.hpc_regs[0x94 >> 2], (unsigned)s_m.hpc_regs[0x88 >> 2], s_m.enet_pending);
    ts_report();
}

/* The first TLB shutdown, if any: the two entries that matched */
static void ts_report(void)
{
    const mips_t *c = &s_m.cpu;
    if (c->ts_e[0] < 0) {
        return;
    }
    fprintf(stderr, "[TLB shutdown] address %08X (VPN|ASID) at PC %08X: entries %d (hi %08X lo %08X) and %d "
            "(hi %08X lo %08X)\n", (unsigned)c->ts_va, (unsigned)c->ts_pc, c->ts_e[0], (unsigned)c->ts_hi[0],
            (unsigned)c->ts_lo[0], c->ts_e[1], (unsigned)c->ts_hi[1], (unsigned)c->ts_lo[1]);
}

static void serial_tx(void *ctx, int line, uint8_t byte)
{
    (void)ctx;
    if (line == IP12_PORT1) {
        putchar(byte);
        fflush(stdout);
    } else {
        static const char *const names[] = { "port1", "port2", "keyboard", "mouse" };
        fprintf(stderr, "[%s %02X]", names[line & 3], byte);
    }
}

static struct { double ms; char text[256]; } s_type[32];
static int s_type_n, s_type_next;

static void parse_type(const char *spec)
{
    while (spec && *spec && s_type_n < 32) {
        char *colon;
        double ms = strtod(spec, &colon);
        if (*colon != ':') {
            break;
        }
        const char *p = colon + 1;
        int n = 0;
        while (*p && *p != ';' && n < 255) {
            if (p[0] == '\\' && (p[1] == 'r' || p[1] == 'n')) {
                s_type[s_type_n].text[n++] = '\r';
                p += 2;
            } else if (p[0] == '\\' && p[1] == 'e') {
                s_type[s_type_n].text[n++] = 0x1B;
                p += 2;
            } else {
                s_type[s_type_n].text[n++] = *p++;
            }
        }
        s_type[s_type_n].text[n] = 0;
        s_type[s_type_n++].ms = ms;
        spec = *p == ';' ? p + 1 : NULL;
    }
}

/* The clock: 2026-12-05 00:00 UTC at power-on (runs that match), or SGI_TIME */
static int64_t host_time(void *ctx)
{
    (void)ctx;
    const char *e = getenv("SGI_TIME");
    if (e && !strcmp(e, "now")) {
        return (int64_t)time(NULL);
    }
    return e ? (int64_t)strtoll(e, NULL, 10) : 1796428800;
}

static bool image_read(void *ctx, uint64_t offset, void *buf, uint32_t bytes)
{
    int fd = *(int *)ctx;
    return pread(fd, buf, bytes, (off_t)offset) == (ssize_t)bytes;
}

static bool image_write(void *ctx, uint64_t offset, const void *buf, uint32_t bytes)
{
    int fd = *(int *)ctx;
    return pwrite(fd, buf, bytes, (off_t)offset) == (ssize_t)bytes;
}

/* SGI_SCSI<id>=<kind>:<image> */
static bool attach_drive(int id, const char *spec)
{
    const char *colon = strchr(spec, ':');
    if (!colon) {
        return false;
    }
    size_t kl = (size_t)(colon - spec);
    const char *path = colon + 1;
    sgi_drive_kind_t kind = !strncmp(spec, "disk", kl) ? SGI_DRIVE_DISK : !strncmp(spec, "cdrom", kl) ? SGI_DRIVE_CDROM
                          : !strncmp(spec, "floppy", kl) ? SGI_DRIVE_FLOPPY : SGI_DRIVE_NONE;
    if (kind == SGI_DRIVE_NONE) {
        return false;
    }
    bool ro = kind == SGI_DRIVE_CDROM;
    int fd = open(path, ro ? O_RDONLY : O_RDWR);
    if (fd < 0) {
        perror(path);
        return false;
    }
    struct stat st;
    fstat(fd, &st);
    s_scsi_fd[id] = fd;
    scsi_drive_t d;
    sgi_drive_for(kind, (uint64_t)st.st_size, &d);
    scsi_attach(&s_scsi[id], &d);
    const scsi_io_t io = { .read = image_read, .write = image_write, .ctx = &s_scsi_fd[id] };
    scsi_medium(&s_scsi[id], &io, (uint64_t)st.st_size, ro);
    fprintf(stderr, "SCSI %d: %s %s %s, %s (%llu bytes)\n", id, d.vendor, d.product, d.revision, path,
            (unsigned long long)st.st_size);
    return true;
}

/* ---- The graphics' picture, the keyboard and the mouse ---- */

static lg1_t *s_gfx;

static void shot(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f || !s_gfx) {
        if (f) {
            fclose(f);
        }
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", LG1_WIDTH, LG1_HEIGHT);
    static uint16_t line[LG1_WIDTH];
    static uint8_t rgb[LG1_WIDTH * 3];
    for (int y = 0; y < LG1_HEIGHT; y++) {
        lg1_render_line(s_gfx, y, line);
        for (int x = 0; x < LG1_WIDTH; x++) {
            uint16_t c = line[x];
            rgb[3 * x] = (uint8_t)((c >> 11) << 3 | (c >> 13));
            rgb[3 * x + 1] = (uint8_t)(((c >> 5) & 63) << 2 | ((c >> 9) & 3));
            rgb[3 * x + 2] = (uint8_t)((c & 31) << 3 | ((c >> 2) & 7));
        }
        fwrite(rgb, 1, sizeof(rgb), f);
    }
    fclose(f);
}

static struct { double ms; char text[256]; } s_ktype[32];
static int s_ktype_n, s_ktype_next;
static struct { double ms; int dx, dy, b; } s_mouse[2048];
static int s_mouse_n, s_mouse_next;

static void parse_ktype(const char *spec)
{
    while (spec && *spec && s_ktype_n < 32) {
        char *colon;
        double ms = strtod(spec, &colon);
        if (*colon != ':') {
            break;
        }
        const char *p = colon + 1;
        int n = 0;
        while (*p && *p != ';' && n < 255) {
            if (p[0] == '\\' && (p[1] == 'r' || p[1] == 'n')) {
                s_ktype[s_ktype_n].text[n++] = '\r';
                p += 2;
            } else if (p[0] == '\\' && p[1] == 'e') {
                s_ktype[s_ktype_n].text[n++] = 0x1B;
                p += 2;
            } else {
                s_ktype[s_ktype_n].text[n++] = *p++;
            }
        }
        s_ktype[s_ktype_n].text[n] = 0;
        s_ktype[s_ktype_n++].ms = ms;
        spec = *p == ';' ? p + 1 : NULL;
    }
}

static void parse_mouse(const char *spec)
{
    while (spec && *spec && s_mouse_n < 2048) {
        double ms;
        int dx, dy, b, used = 0;
        if (sscanf(spec, "%lf:%d:%d:%d%n", &ms, &dx, &dy, &b, &used) != 4) {
            break;
        }
        s_mouse[s_mouse_n].ms = ms;
        s_mouse[s_mouse_n].dx = dx;
        s_mouse[s_mouse_n].dy = dy;
        s_mouse[s_mouse_n++].b = b;
        spec = spec[used] == ';' ? spec + used + 1 : NULL;
    }
}

/* The keyboard's next event at or before t: one key down or up every 20 ms */
static const char *s_kq;
static int s_kq_step;
static uint64_t s_kq_at;

static void keyboard_run(uint64_t now, uint64_t *next)
{
    if (!s_kq && s_ktype_next < s_ktype_n) {
        uint64_t at = (uint64_t)(s_ktype[s_ktype_next].ms * 1000.0 * s_m.clk_us);
        if (at <= now) {
            s_kq = s_ktype[s_ktype_next++].text;
            s_kq_step = 0;
            s_kq_at = now;
        } else if (at < *next) {
            *next = at;
        }
    }
    while (s_kq && s_kq_at <= now) {
        if (!*s_kq) {
            s_kq = NULL;
            break;
        }
        bool shift;
        int code = sgikbd_from_ascii((unsigned char)*s_kq, &shift);
        /* steps: shift down, key down, key up, shift up */
        switch (s_kq_step) {
        case 0: if (shift) ip12_key(&s_m, 5, true); break;
        case 1: if (code >= 0) ip12_key(&s_m, code, true); break;
        case 2: if (code >= 0) ip12_key(&s_m, code, false); break;
        default: if (shift) ip12_key(&s_m, 5, false); break;
        }
        if (++s_kq_step == 4) {
            s_kq_step = 0;
            s_kq++;
        }
        s_kq_at += 20000ull * s_m.clk_us;
    }
    if (s_kq && s_kq_at < *next) {
        *next = s_kq_at;
    }
    while (s_mouse_next < s_mouse_n) {
        uint64_t at = (uint64_t)(s_mouse[s_mouse_next].ms * 1000.0 * s_m.clk_us);
        if (at > now) {
            if (at < *next) {
                *next = at;
            }
            break;
        }
        ip12_mouse(&s_m, s_mouse[s_mouse_next].dx, s_mouse[s_mouse_next].dy, (uint8_t)s_mouse[s_mouse_next].b);
        s_mouse_next++;
    }
}

static void logger(void *ctx, const char *text)
{
    (void)ctx;
    fprintf(stderr, "[%10.3f ms] %s\n", (double)s_m.cpu.clk / s_m.clk_us / 1000.0, text);
}

static uint32_t insn_at(uint32_t pc)
{
    uint32_t w = 0;
    if (mips_peek_insn(&s_m.cpu, pc, &w, NULL)) {
        return w;                                       /* (user mode's through the TLB too) */
    }
    for (int i = 0; i < 4; i++) {
        int b = ip12_peek(&s_m, pc + (uint32_t)i);
        w = w << 8 | (uint32_t)(b < 0 ? 0 : b);
    }
    return w;
}

static void show(uint64_t n, uint32_t pc, uint32_t insn)
{
    char text[96];
    mips_disasm(insn, pc, text, sizeof(text));
    printf("%10llu %08X  %08X  %s\n", (unsigned long long)n, (unsigned)pc, (unsigned)insn, text);
}

static uint64_t s_tlblog_from = UINT64_MAX;

/* SGI_OPSTAT=<from ms>[:<to ms>]: what the instructions are (the
 * translating core's priorities): each opcode's count, the PC's segment and
 * the data addresses', time with the caches isolated or swapped, exceptions
 * by code, loads whose next instruction reads their register, loads in a
 * branch's delay slot, the runs of instructions between branches
 */
static uint64_t s_op_from = UINT64_MAX, s_op_to = UINT64_MAX;
static struct {
    uint64_t n, op[64], special[64], regimm[32], cop[4][32], seg[4], dseg[4], isc, swc, exc[16], user;
    uint64_t load_use, load_slot, run[33], loads, stores;
    uint64_t exc_seen;
    uint32_t prev, prev_pc;
    int run_len;
    bool prev_branch;
} s_op;

static bool is_branch(uint32_t w)
{
    uint32_t op = w >> 26, fn = w & 63;
    return (op == 0 && (fn == 8 || fn == 9)) || (op >= 1 && op <= 7) ||
           ((op >= 0x10 && op <= 0x13) && ((w >> 21) & 31) == 8);
}

static bool is_load(uint32_t w)
{
    uint32_t op = w >> 26;
    return (op >= 0x20 && op <= 0x26);
}

/* the registers an instruction reads (a mask) */
static uint32_t reads(uint32_t w)
{
    uint32_t op = w >> 26, rs = 1u << ((w >> 21) & 31), rt = 1u << ((w >> 16) & 31), fn = w & 63;
    switch (op) {
    case 0x00:
        if (fn <= 3) {
            return rt;
        }
        if (fn == 8 || fn == 9 || fn == 0x11 || fn == 0x13) {
            return rs;
        }
        return rs | rt;
    case 0x01: case 0x06: case 0x07: case 0x08: case 0x09: case 0x0A: case 0x0B: case 0x0C: case 0x0D:
    case 0x0E: case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x30: case 0x31: case 0x32:
    case 0x33: case 0x38: case 0x39: case 0x3A: case 0x3B:
        return rs;
    case 0x04: case 0x05: case 0x22: case 0x26: case 0x28: case 0x29: case 0x2A: case 0x2B: case 0x2E:
        return rs | rt;
    case 0x10: case 0x11: case 0x12: case 0x13:
        return (((w >> 21) & 31) == 4 || ((w >> 21) & 31) == 6) ? rt : 0;   /* MTCz, CTCz */
    default:
        return 0;
    }
}

/* each PC's count (open addressing: the hottest PCs at the end) */
#define PCTAB (1u << 20)
static struct { uint32_t pc; uint32_t user; uint64_t n; } *s_pctab;

static void opstat(mips_t *cpu)
{
    uint32_t w = insn_at(cpu->pc), op = w >> 26;
    if (!s_pctab) {
        s_pctab = calloc(PCTAB, sizeof(*s_pctab));
    }
    for (uint32_t h = (cpu->pc >> 2) * 2654435761u >> 12, k = 0; k < 64; k++, h++) {
        h &= PCTAB - 1;
        if (s_pctab[h].n == 0 || s_pctab[h].pc == cpu->pc) {
            s_pctab[h].pc = cpu->pc;
            s_pctab[h].user = (cpu->status & MIPS_SR_KUC) ? (cpu->entryhi >> 6 & 63) | 0x100 : 0;
            s_pctab[h].n++;
            break;
        }
    }
    s_op.n++;
    s_op.op[op]++;
    if (op == 0) {
        s_op.special[w & 63]++;
    } else if (op == 1) {
        s_op.regimm[(w >> 16) & 31]++;
    } else if (op >= 0x10 && op <= 0x13) {
        s_op.cop[op & 3][(w >> 21) & 31]++;
    }
    s_op.seg[cpu->pc < 0x80000000u ? 0 : cpu->pc < 0xA0000000u ? 1 : cpu->pc < 0xC0000000u ? 2 : 3]++;
    if (cpu->status & MIPS_SR_ISC) {
        s_op.isc++;
    }
    if (cpu->status & MIPS_SR_SWC) {
        s_op.swc++;
    }
    if (cpu->status & MIPS_SR_KUC) {
        s_op.user++;
    }
    if (op >= 0x20 && op <= 0x2E) {
        uint32_t va = cpu->r[(w >> 21) & 31] + (uint32_t)(int32_t)(int16_t)w;
        s_op.dseg[va < 0x80000000u ? 0 : va < 0xA0000000u ? 1 : va < 0xC0000000u ? 2 : 3]++;
        if (op <= 0x26) {
            s_op.loads++;
        } else {
            s_op.stores++;
        }
    }
    if (cpu->exceptions != s_op.exc_seen) {
        s_op.exc_seen = cpu->exceptions;
        s_op.exc[cpu->last_exc & 15]++;
    }
    if (s_op.prev && is_load(s_op.prev) && cpu->pc == s_op.prev_pc + 4) {
        uint32_t rt = (s_op.prev >> 16) & 31;
        if (rt && (reads(w) & (1u << rt))) {
            s_op.load_use++;
        }
    }
    if (is_load(w) && s_op.prev_branch) {
        s_op.load_slot++;
    }
    s_op.run_len++;
    if (s_op.prev_branch || cpu->pc != s_op.prev_pc + 4) {
        s_op.run[s_op.run_len > 32 ? 32 : s_op.run_len]++;
        s_op.run_len = 0;
    }
    s_op.prev_branch = is_branch(w);
    s_op.prev = w;
    s_op.prev_pc = cpu->pc;
}

static void opstat_report(void)
{
    if (!s_op.n) {
        return;
    }
    double n = (double)s_op.n;
    printf("opstat: %llu instructions; PC kuseg %.1f%% kseg0 %.1f%% kseg1 %.1f%% kseg2 %.1f%%, user mode %.1f%%; "
           "IsC %.2f%% SwC %.2f%%\n", (unsigned long long)s_op.n, 100 * s_op.seg[0] / n, 100 * s_op.seg[1] / n,
           100 * s_op.seg[2] / n, 100 * s_op.seg[3] / n, 100 * s_op.user / n, 100 * s_op.isc / n, 100 * s_op.swc / n);
    printf("opstat: loads %.1f%% stores %.1f%%; data kuseg %.1f%% kseg0 %.1f%% kseg1 %.1f%% kseg2 %.1f%%; "
           "load then a read of its register %llu, loads in a delay slot %.2f%%\n", 100 * s_op.loads / n,
           100 * s_op.stores / n, 100 * s_op.dseg[0] / n, 100 * s_op.dseg[1] / n, 100 * s_op.dseg[2] / n,
           100 * s_op.dseg[3] / n, (unsigned long long)s_op.load_use, 100 * s_op.load_slot / n);
    printf("opstat: exceptions");
    for (int i = 0; i < 16; i++) {
        if (s_op.exc[i]) {
            printf(" %d:%llu", i, (unsigned long long)s_op.exc[i]);
        }
    }
    uint64_t runs = 0, sum = 0;
    for (int i = 1; i <= 32; i++) {
        runs += s_op.run[i];
        sum += s_op.run[i] * (uint64_t)i;
    }
    printf("; runs between branches %.2f instructions on average\n", runs ? (double)sum / runs : 0.0);
    printf("opstat: runs");
    for (int i = 1; i <= 32; i++) {
        printf(" %d:%.1f", i, runs ? 100.0 * s_op.run[i] / runs : 0.0);
    }
    printf("\n");
    static const char *const ops[64] = {
        "SPECIAL", "REGIMM", "J", "JAL", "BEQ", "BNE", "BLEZ", "BGTZ", "ADDI", "ADDIU", "SLTI", "SLTIU", "ANDI", "ORI",
        "XORI", "LUI", "COP0", "COP1", "COP2", "COP3", [0x20] = "LB", "LH", "LWL", "LW", "LBU", "LHU", "LWR",
        [0x28] = "SB", "SH", "SWL", "SW", [0x2E] = "SWR", [0x30] = "LWC0", "LWC1", "LWC2", "LWC3", [0x38] = "SWC0",
        "SWC1", "SWC2", "SWC3",
    };
    static const char *const fns[64] = {
        "SLL", NULL, "SRL", "SRA", "SLLV", NULL, "SRLV", "SRAV", "JR", "JALR", [12] = "SYSCALL", "BREAK",
        [16] = "MFHI", "MTHI", "MFLO", "MTLO", [24] = "MULT", "MULTU", "DIV", "DIVU", [32] = "ADD", "ADDU", "SUB",
        "SUBU", "AND", "OR", "XOR", "NOR", [42] = "SLT", "SLTU",
    };
    struct { const char *name; int sub; uint64_t n; } rows[256];
    int nr = 0;
    for (int i = 0; i < 64; i++) {
        if (i != 0 && i != 1 && !(i >= 0x10 && i <= 0x13) && s_op.op[i]) {
            rows[nr++] = (typeof(rows[0])){ ops[i] ? ops[i] : "?", i, s_op.op[i] };
        }
        if (s_op.special[i]) {
            rows[nr++] = (typeof(rows[0])){ fns[i] ? fns[i] : "SPECIAL?", i, s_op.special[i] };
        }
    }
    for (int i = 0; i < 32; i++) {
        if (s_op.regimm[i]) {
            rows[nr++] = (typeof(rows[0])){ "REGIMM", i, s_op.regimm[i] };
        }
        for (int c = 0; c < 4; c++) {
            if (s_op.cop[c][i]) {
                static const char *const cn[4] = { "COP0", "COP1", "COP2", "COP3" };
                rows[nr++] = (typeof(rows[0])){ cn[c], i, s_op.cop[c][i] };
            }
        }
    }
    for (int i = 0; i < nr; i++) {
        for (int j = i + 1; j < nr; j++) {
            if (rows[j].n > rows[i].n) {
                typeof(rows[0]) t = rows[i];
                rows[i] = rows[j];
                rows[j] = t;
            }
        }
    }
    for (int i = 0; i < nr; i++) {
        printf("opstat %-8s %2d %6.2f%%\n", rows[i].name, rows[i].sub, 100.0 * rows[i].n / n);
    }
    /* the hottest 40 PCs (user mode's with their ASID) */
    for (int t = 0; t < 40 && s_pctab; t++) {
        uint32_t best = 0;
        for (uint32_t h = 0; h < PCTAB; h++) {
            if (s_pctab[h].n > s_pctab[best].n) {
                best = h;
            }
        }
        if (!s_pctab[best].n) {
            break;
        }
        char text[96];
        uint32_t pc = s_pctab[best].pc;
        mips_disasm(insn_at(pc), pc, text, sizeof(text));
        printf("opstat pc %08X %s %6.2f%%  %s\n", (unsigned)pc, s_pctab[best].user ? "user" : "kern",
               100.0 * s_pctab[best].n / n, text);
        s_pctab[best].n = 0;
    }
}

static void hook(mips_t *cpu)
{
    if (cpu->clk >= s_op_from && cpu->clk < s_op_to) {
        opstat(cpu);
    }
    if (cpu->clk >= s_tlblog_from) {
        static uint64_t seen;
        if (cpu->exceptions != seen) {
            seen = cpu->exceptions;
            printf("exc %u EPC %08X Cause %08X Status %08X BadVAddr %08X EntryHi %08X\n", cpu->last_exc,
                   (unsigned)cpu->epc, (unsigned)cpu->cause, (unsigned)cpu->status, (unsigned)cpu->badvaddr,
                   (unsigned)cpu->entryhi);
        }
        uint32_t w = insn_at(cpu->pc);
        if (w == 0x42000002u || w == 0x42000006u || w == 0x42000008u) {
            printf("tlb %s PC %08X index %2u random %2u hi %08X lo %08X\n", w == 0x42000002u ? "WI" : w == 0x42000006u ?
                   "WR" : "P ", (unsigned)cpu->pc, (unsigned)((cpu->index >> 8) & 63), (unsigned)mips_random(cpu),
                   (unsigned)cpu->entryhi, (unsigned)cpu->entrylo);
        }
    }
    if ((s_exc || s_excstop >= 0) && cpu->exceptions != s_exc_seen) {
        s_exc_seen = cpu->exceptions;
        if (s_exc) {
            printf("exception %u: EPC %08X Cause %08X Status %08X BadVAddr %08X\n", cpu->last_exc, (unsigned)cpu->epc,
                   (unsigned)cpu->cause, (unsigned)cpu->status, (unsigned)cpu->badvaddr);
        }
        if (((int)cpu->last_exc == s_excstop || s_excstop == 99) && (!s_excstop_pc || cpu->epc == s_excstop_pc)) {
            printf("exception %u: EPC %08X Cause %08X Status %08X BadVAddr %08X\n", cpu->last_exc, (unsigned)cpu->epc,
                   (unsigned)cpu->cause, (unsigned)cpu->status, (unsigned)cpu->badvaddr);
            s_stopped = true;
            s_m.stop = true;
            mips_end_run(cpu);
            return;
        }
    }
    uint32_t insn = insn_at(cpu->pc);
    s_ring[s_count % RING_MAX].pc = cpu->pc;
    s_ring[s_count % RING_MAX].insn = insn;
    if (s_trace_n && (long)s_count >= s_trace_from && (long)s_count < s_trace_from + s_trace_n) {
        show(s_count, cpu->pc, insn);
    }
    s_count++;
    if (s_stop_set && cpu->pc == s_stop_pc) {
        s_stopped = true;
        s_m.stop = true;
        mips_end_run(cpu);
    }
}

static void state(double secs)
{
    const mips_t *c = &s_m.cpu;
    static const char *const names[32] = {
        "zero", "at", "v0", "v1", "a0", "a1", "a2", "a3", "t0", "t1", "t2", "t3", "t4", "t5", "t6", "t7",
        "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7", "t8", "t9", "k0", "k1", "gp", "sp", "fp", "ra",
    };
    printf("PC %08X Status %08X Cause %08X EPC %08X BadVAddr %08X\n", (unsigned)c->pc, (unsigned)c->status,
           (unsigned)c->cause, (unsigned)c->epc, (unsigned)c->badvaddr);
    for (int r = 0; r < 32; r += 8) {
        for (int k = 0; k < 8; k++) {
            printf("%s%4s %08X", k ? " " : "", names[r + k], (unsigned)c->r[r + k]);
        }
        printf("\n");
    }
    printf("CPUCTRL %08X MEMCFG %08X %08X, INT2 local0 %02X/%02X local1 %02X/%02X timers %d%d, bus error %d, "
           "LED %d, resets %llu\n", (unsigned)s_m.cpuctrl, (unsigned)s_m.memcfg[0], (unsigned)s_m.memcfg[1],
           s_m.local0, s_m.local0_mask, s_m.local1, s_m.local1_mask, s_m.timer[0], s_m.timer[1], s_m.bus_error,
           ip12_led(&s_m), (unsigned long long)s_m.resets);
    for (int n = 0; n < 2; n++) {
        for (int ch = 0; ch < 2; ch++) {
            const z8530_channel_t *z = &s_m.scc[n].z.ch[ch];
            printf("SCC %d%c: WR1 %02X WR3 %02X WR5 %02X WR14 %02X WR7' %02X; rx queue %u, FIFO %d, next %lld; tx %s%s, "
                   "FIFO %d, IP %d armed %d\n", n, ch == Z8530_A ? 'A' : 'B', z->wr[1], z->wr[3], z->wr[5], z->wr[14],
                   s_m.scc[n].wr7p[ch], z->rx_head - z->rx_tail, z->rx_n,
                   z->rx_next == UINT64_MAX ? -1ll : (long long)z->rx_next, z->tx_full ? "full " : "",
                   z->tx_shifting ? "shifting" : "", s_m.scc[n].txn[ch], z->tx_ip, z->tx_armed);
        }
    }
    printf("%llu instructions, %llu exceptions, %.3f ms machine time, %.2f s on the host (%.1f M instructions/s)\n",
           (unsigned long long)c->insns, (unsigned long long)c->exceptions,
           (double)c->clk / s_m.clk_us / 1000.0, secs, secs > 0 ? (double)c->insns / secs / 1e6 : 0.0);
#ifdef MIPS_JIT
    if (c->jit) {
        char rep[400];
        mips_jit_report(c, rep, sizeof(rep));
        printf("translator: %s\n", rep);
        mips_jit_why(c, rep, sizeof(rep));
        printf("translator: %s\n", rep);
        mips_jit_groups(c, rep, sizeof(rep));
        printf("translator: %s\n", rep);
        extern uint64_t rvsim_steps, rvsim_calls;
        printf("translator: %llu RISC-V instructions run (%.2f a MIPS instruction), %llu calls into C (%.3f a MIPS "
               "instruction)\n", (unsigned long long)rvsim_steps, c->insns ? (double)rvsim_steps / (double)c->insns : 0.0,
               (unsigned long long)rvsim_calls, c->insns ? (double)rvsim_calls / (double)c->insns : 0.0);
    }
#endif
    printf("wait loops: %llu skips, %.3f ms passed so (%.1f%% of the machine time); %llu countdowns passed, %llu "
           "turns\n", (unsigned long long)c->wait.skips, (double)c->wait.clocks / s_m.clk_us / 1000.0,
           c->clk ? 100.0 * (double)c->wait.clocks / (double)c->clk : 0.0, (unsigned long long)c->wait.countdowns,
           (unsigned long long)c->wait.turns);
    printf("wait loops: checks without a skip: moved %llu, state %llu, no loop %llu, pass %llu, counts %llu, quiet %llu; "
           "the loop %08X-%08X\n", (unsigned long long)c->wait.no[0], (unsigned long long)c->wait.no[1],
           (unsigned long long)c->wait.no[2], (unsigned long long)c->wait.no[3], (unsigned long long)c->wait.no[4],
           (unsigned long long)c->wait.no[5], (unsigned)c->wait.start, (unsigned)c->wait.end);
}

static void ring(void)
{
    int n = s_ring_n < (int)s_count ? s_ring_n : (int)s_count;
    for (int i = n; i > 0; i--) {
        uint64_t k = s_count - (uint64_t)i;
        show(k, s_ring[k % RING_MAX].pc, s_ring[k % RING_MAX].insn);
    }
}

/* SGI_DSPTHREAD: the DSP's runs on a thread (ip12_dsp_work()) */
static sem_t s_dsp_sem;

static void dsp_wake(void *ctx)
{
    (void)ctx;
    sem_post(&s_dsp_sem);
}

static void *dsp_worker(void *arg)
{
    (void)arg;
    for (;;) {
        sem_wait(&s_dsp_sem);
        ip12_dsp_work(&s_m);
    }
    return NULL;
}

#ifdef DSP56K_PATHSTAT
/* The DSP's paths since the last look (a measurement build: esp32emu's dsp56k.h) */
static void dsp_paths_text(char *text, size_t len)
{
    dsp56k_pathstat_t ps;
    dsp56k_pathstat(&ps, true);
    snprintf(text, len,
             "runs %llu; frames: block %llu idle %llu wait %llu edge %llu out %llu step %llu; interrupts() idle %llu "
             "(%llu taken) other %llu (%llu taken); clocks M: run %.1f frames %.1f int-idle %.1f int %.1f step %.1f "
             "fast %.1f (blocks %.1f words %.1f)",
             (unsigned long long)ps.runs, (unsigned long long)ps.frames[DSP56K_PS_F_BLOCK],
             (unsigned long long)ps.frames[DSP56K_PS_F_IDLE], (unsigned long long)ps.frames[DSP56K_PS_F_WAIT],
             (unsigned long long)ps.frames[DSP56K_PS_F_EDGE], (unsigned long long)ps.frames[DSP56K_PS_F_OUT],
             (unsigned long long)ps.frames[DSP56K_PS_F_STEP], (unsigned long long)ps.int_calls[0],
             (unsigned long long)ps.taken[0], (unsigned long long)ps.int_calls[1], (unsigned long long)ps.taken[1],
             ps.clocks[DSP56K_PS_C_RUN] / 1e6, ps.clocks[DSP56K_PS_C_FRAMES] / 1e6,
             ps.clocks[DSP56K_PS_C_INT_IDLE] / 1e6, ps.clocks[DSP56K_PS_C_INT] / 1e6, ps.clocks[DSP56K_PS_C_STEP] / 1e6,
             ps.clocks[DSP56K_PS_C_FAST] / 1e6, ps.clocks[DSP56K_PS_C_BLOCKS] / 1e6,
             ps.clocks[DSP56K_PS_C_WORDS] / 1e6);
}
#endif

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: sgi_host <boot PROM> [milliseconds]\n");
        return 2;
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) {
        perror(argv[1]);
        return 1;
    }
    size_t n = fread(s_prom, 1, sizeof(s_prom), f);
    fclose(f);
    const sgi_prom_t *known = sgi_prom_identify(s_prom, n);
    if (!sgi_prom_normalize(SGI_INDIGO_R3000, s_prom, n)) {
        fprintf(stderr, "%s: not an IRIS Indigo boot PROM (%zu bytes)\n", argv[1], n);
        return 1;
    }
    double ms = argc > 2 ? atof(argv[2]) : 1000;
    const char *e;
    unsigned mb = (e = getenv("SGI_RAM_MB")) ? (unsigned)atoi(e) : 16;
    s_trace_n = (e = getenv("SGI_TRACE")) ? atol(e) : 0;
    s_trace_from = (e = getenv("SGI_TRACE_AT")) ? atol(e) : 0;
    s_ring_n = (e = getenv("SGI_RING")) ? atoi(e) : 32;
    s_ring_n = s_ring_n < 0 ? 0 : s_ring_n > RING_MAX ? RING_MAX : s_ring_n;
    if ((e = getenv("SGI_STOP"))) {
        s_stop_pc = (uint32_t)strtoul(e, NULL, 16);
        s_stop_set = true;
    }
    s_exc = getenv("SGI_EXC") != NULL;
    if ((e = getenv("SGI_TLBLOG"))) {
        s_tlblog_from = (uint64_t)(atof(e) * 1000.0 * 33);      /* (33 clocks a microsecond) */
    }
    if ((e = getenv("SGI_OPSTAT"))) {
        char *colon;
        s_op_from = (uint64_t)(strtod(e, &colon) * 1000.0 * 33);
        if (*colon == ':') {
            s_op_to = (uint64_t)(atof(colon + 1) * 1000.0 * 33);
        }
    }
    if ((e = getenv("SGI_EXCSTOP"))) {
        char *colon;
        s_excstop = (int)strtol(e, &colon, 10);
        s_excstop_pc = *colon == ':' ? (uint32_t)strtoul(colon + 1, NULL, 16) : 0;
    }
    parse_type(getenv("SGI_TYPE"));
    const char *nvram_file = getenv("SGI_NVRAM");
    /* a new NVRAM each run unless SGI_NVRAM has one (Ethernet 08:00:69:C0:FF:EE for tests) */
    ip12_nvram_new(s_nvram, (const uint8_t[]){ 0x08, 0x00, 0x69, 0xC0, 0xFF, 0xEE });
    if (getenv("SGI_NVRAM_ERASED")) {
        memset(s_nvram, 0xFF, sizeof(s_nvram));
    }
    if (nvram_file && (f = fopen(nvram_file, "rb"))) {
        uint8_t b[2 * IP12_NVRAM_WORDS];
        if (fread(b, 1, sizeof(b), f) == sizeof(b)) {
            for (int i = 0; i < IP12_NVRAM_WORDS; i++) {
                s_nvram[i] = (uint16_t)(b[2 * i] << 8 | b[2 * i + 1]);
            }
        }
        fclose(f);
    }

    if ((e = getenv("SGI_CONSOLE")) && *e) {
        s_nvram[14] = (uint16_t)((uint8_t)*e << 8 | (s_nvram[14] & 0xFF));    /* byte 28 */
        s_nvram[24] = (uint16_t)((s_nvram[24] & 0xFF00) | ip12_nvram_checksum(s_nvram));
    }
    ip12_config_t cfg = { .prom = s_prom, .nvram = s_nvram, .sram = s_sram, .log = logger, .serial_tx = serial_tx,
                          .time_now = host_time };
    if ((e = getenv("SGI_NET")) && *e && strcmp(e, "0")) {
        if (!net_start(e)) {
            return 1;
        }
        cfg.net_send = net_send;
        cfg.net_buf = s_net_buf;
    }
    if (!((e = getenv("SGI_DSP")) && !strcmp(e, "0"))) {
        cfg.dsp = &s_dsp;
        cfg.audio_buf = s_audio;
        cfg.dsp_ops = malloc(DSP56K_OPS_FULL * sizeof(uint32_t));
        if ((e = getenv("SGI_DSPJIT")) && atoi(e)) {    /* the DSP's translator (its code through rvsim) */
            cfg.dsp_jit = malloc(dsp56k_jit_state_bytes());
            cfg.dsp_jit_code = aligned_alloc(128, 1u << 20);
            cfg.dsp_jit_bytes = 1u << 20;
        }
        if ((e = getenv("SGI_DSPTHREAD")) && *e && strcmp(e, "0")) {
            static pthread_t worker;
            sem_init(&s_dsp_sem, 0, 0);
            pthread_create(&worker, NULL, dsp_worker, NULL);
            cfg.dsp_wake = dsp_wake;
        }
    }
    double dsplog_ms = (e = getenv("SGI_DSPLOG")) ? atof(e) : 0, next_dsplog = dsplog_ms;
    double jitlog_ms = (e = getenv("SGI_JITLOG")) ? atof(e) : 0, next_jitlog = jitlog_ms;
    double dspprof_ms = (e = getenv("SGI_DSPPROF")) ? atof(e) : -1;
    static uint32_t s_dspprof[65536];
    if ((e = getenv("SGI_WAV")) && *e) {
        if (!(s_wav = fopen(e, "wb"))) {
            perror(e);
            return 1;
        }
        wav_header();
    }
    if (getenv("SGI_GFX")) {
        s_gfx = calloc(1, sizeof(*s_gfx));
        lg1_init(s_gfx, malloc(LG1_MEM_BYTES), logger, NULL);
        cfg.gfx = s_gfx;
    }
    parse_ktype(getenv("SGI_KTYPE"));
    parse_mouse(getenv("SGI_MOUSE"));
    const char *shot_prefix = getenv("SGI_SHOT");
    double shot_every = (e = getenv("SGI_SHOT_EVERY")) ? atof(e) : 0;
    double next_shot = shot_every;
    for (int id = 1; id < 8; id++) {
        char name[16];
        snprintf(name, sizeof(name), "SGI_SCSI%d", id);
        scsi_init(&s_scsi[id]);
        if ((e = getenv(name)) && !attach_drive(id, e)) {
            fprintf(stderr, "%s=%s: want disk:, cdrom: or floppy:<image>\n", name, e);
            return 2;
        }
        cfg.scsi[id] = &s_scsi[id];
    }
    if (!ip12_memory_banks(mb, cfg.bank_mb)) {
        fprintf(stderr, "no Indigo has %u MB\n", mb);
        return 2;
    }
    for (int i = 0; i < IP12_BANKS; i++) {
        if (cfg.bank_mb[i]) {
            s_bank[i] = calloc(1, (size_t)cfg.bank_mb[i] << 20);
            cfg.bank_ram[i] = s_bank[i];
        }
    }
    s_cache = calloc(1, ip12_cache_bytes());
    cfg.cache_mem = s_cache;
    ip12_init(&s_m, &cfg);
    s_m.cpu.hook = getenv("SGI_FAST") ? NULL : hook;
    s_m.dsp_trace = (e = getenv("SGI_DSPTRACE")) ? (uint32_t)atol(e) : 0;
    if (getenv("SGI_NOWAIT")) {
        s_m.cpu.wait_skip = false;
    }
    s_m.cpu.fetch_hit = getenv("SGI_FETCHHIT") != NULL;     /* (mips.h: to compare with the translator) */
#ifdef MIPS_JIT
    /* the translating core (with SGI_FAST: a hook runs the interpreter) */
    if (!getenv("SGI_NOJIT")) {
        uint32_t arena_kb = (e = getenv("SGI_JITARENA")) ? (uint32_t)atoi(e) : 2048;
        void *state = malloc(mips_jit_state_bytes()), *arena = malloc((size_t)arena_kb << 10);
        if (!state || !arena || !mips_jit_init(&s_m.cpu, state, arena, arena_kb << 10)) {
            fprintf(stderr, "no translating core\n");
        } else {
            /* (to debug: SGI_JITMAX=<n> instructions a block at most, SGI_JITNOBRANCH=1 branches left to
               the interpreter, SGI_JITHOT=<n> runs before translating) */
            if ((e = getenv("SGI_JITMAX"))) {
                s_m.cpu.jit->max_insns = (uint8_t)atoi(e);
            }
            s_m.cpu.jit->no_branch = getenv("SGI_JITNOBRANCH") != NULL;
            s_m.cpu.jit->no_inline = getenv("SGI_JITNOINLINE") != NULL;
            s_m.cpu.jit->no_jr = getenv("SGI_JITNOJR") != NULL;
            s_m.cpu.jit->no_xlink = getenv("SGI_JITNOXLINK") != NULL;
            s_m.cpu.jit->no_memo = getenv("SGI_JITNOMEMO") != NULL;
            s_m.cpu.jit->no_iso = getenv("SGI_JITNOISO") != NULL;
            s_m.cpu.jit->exact = getenv("SGI_JITEXACT") != NULL;     /* (with SGI_FETCHHIT and SGI_NOWAIT:
                                                                        the interpreter's run exactly) */
            if ((e = getenv("SGI_JITHOT"))) {
                s_m.cpu.jit->hot = (uint8_t)atoi(e);
            }
            if ((e = getenv("SGI_JITCHAIN"))) {                     /* <clocks>[:<clocks from a block with no
                                                                        wait loop>] a chain (to compare) */
                char *far;
                s_m.cpu.jit->chain = s_m.cpu.jit->chain_far = (uint32_t)strtoul(e, &far, 10);
                if (*far == ':') {
                    s_m.cpu.jit->chain_far = (uint32_t)strtoul(far + 1, NULL, 10);
                }
            }
        }
    }
#endif
    bool from_stdin = getenv("SGI_STDIN") != NULL;
    static uint8_t inq[65536];
    size_t inq_head = 0, inq_tail = 0;
    bool in_eof = false;
    uint64_t eof_at = 0;
    s_m.scsi_trace = getenv("SGI_SCSI_TRACE") != NULL;
    uint32_t io_lo = 0, io_hi = 0;
    if ((e = getenv("SGI_IO"))) {
        char *dash;
        io_lo = (uint32_t)strtoul(e, &dash, 16);
        io_hi = *dash == '-' ? (uint32_t)strtoul(dash + 1, NULL, 16) : io_lo;
    }
    /* SGI_IO_FROM=<ms>: the trace only from then on */
    uint64_t io_from = (e = getenv("SGI_IO_FROM")) ? (uint64_t)(atof(e) * 1000.0 * s_m.clk_us) : 0;
    if (!io_from) {
        s_m.io_trace_lo = io_lo;
        s_m.io_trace_hi = io_hi;
    }
    fprintf(stderr, "boot PROM %s, %u MB (banks %u %u %u)\n", known ? known->banner : "not known", mb,
            cfg.bank_mb[0], cfg.bank_mb[1], cfg.bank_mb[2]);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uint64_t end = (uint64_t)(ms * 1000.0 * s_m.clk_us);
    if (from_stdin && argc <= 2) {
        end = UINT64_MAX;
    }
    signal(SIGUSR1, on_usr1);
    bool ts_seen = false;
    while (s_m.cpu.clk < end && !s_stopped) {
        if (!ts_seen && s_m.cpu.ts_e[0] >= 0) {         /* (said once, as it happens) */
            ts_seen = true;
            ts_report();
        }
        if (s_usr1) {
            s_usr1 = 0;
            usr1_state();
        }
        uint64_t to = end;
        uint64_t cap = s_m.cpu.clk + 100ull * 1000 * s_m.clk_us;  /* (100 ms slices: SIGUSR1 seen) */
        to = cap < to ? cap : to;
        if (from_stdin) {                               /* stdin into port 1, as its receiver takes it */
            struct pollfd pfd = { .fd = 0, .events = POLLIN };
            while (!in_eof && inq_tail - inq_head < sizeof(inq) / 2 && poll(&pfd, 1, 0) > 0) {
                uint8_t b[4096];
                ssize_t n = read(0, b, sizeof(b));
                if (n <= 0) {
                    in_eof = true;
                    eof_at = s_m.cpu.clk + 1000ull * 1000 * s_m.clk_us;
                    break;
                }
                for (ssize_t i = 0; i < n; i++) {
                    inq[inq_tail++ % sizeof(inq)] = b[i] == '\n' ? '\r' : b[i];
                }
            }
            while (inq_head != inq_tail && ip12_serial_input(&s_m, IP12_PORT1, inq[inq_head % sizeof(inq)])) {
                inq_head++;
            }
            if (in_eof && inq_head == inq_tail && s_m.cpu.clk >= eof_at) {
                break;
            }
            uint64_t slice = s_m.cpu.clk + 10ull * 1000 * s_m.clk_us;     /* 10 ms of machine time */
            to = slice < to ? slice : to;
        }
        if (io_from) {
            if (s_m.cpu.clk >= io_from) {
                s_m.io_trace_lo = io_lo;
                s_m.io_trace_hi = io_hi;
                io_from = 0;
            } else if (io_from < to) {
                to = io_from;
            }
        }
        keyboard_run(s_m.cpu.clk, &to);
        if (s_net) {                                    /* (frames between slices of 10 ms of machine time) */
            net_run();
            struct timespec tn;
            clock_gettime(CLOCK_MONOTONIC, &tn);
            double real_ms = (double)(tn.tv_sec - t0.tv_sec) * 1000.0 + (double)(tn.tv_nsec - t0.tv_nsec) / 1e6;
            double ahead = (double)s_m.cpu.clk / (1000.0 * s_m.clk_us) - real_ms;
            if (ahead > 1.0) {                          /* (not ahead of real time: a moment's wait) */
                usleep((useconds_t)((ahead < 10.0 ? ahead : 10.0) * 1000.0));
                continue;
            }
            uint64_t slice = s_m.cpu.clk + 10ull * 1000 * s_m.clk_us;
            to = slice < to ? slice : to;
        }
        if (shot_prefix && shot_every > 0) {
            uint64_t at = (uint64_t)(next_shot * 1000.0 * s_m.clk_us);
            if (at <= s_m.cpu.clk) {
                char path[512];
                snprintf(path, sizeof(path), "%s-%06.0f.ppm", shot_prefix, next_shot);
                shot(path);
                next_shot += shot_every;
            } else if (at < to) {
                to = at;
            }
        }
        if (s_type_next < s_type_n) {
            uint64_t at = (uint64_t)(s_type[s_type_next].ms * 1000.0 * s_m.clk_us);
            if (at <= s_m.cpu.clk) {
                for (const char *t = s_type[s_type_next].text; *t; t++) {
                    ip12_serial_input(&s_m, IP12_PORT1, (uint8_t)*t);
                }
                s_type_next++;
                continue;
            }
            to = at < to ? at : to;
        }
        if (s_wav) {                                    /* (drained well before the 4096 frames fill) */
            uint64_t slice = s_m.cpu.clk + 40ull * 1000 * s_m.clk_us;
            to = slice < to ? slice : to;
        }
        if (dspprof_ms >= 0 && !s_m.dsp_prof) {
            uint64_t at = (uint64_t)(dspprof_ms * 1000.0 * s_m.clk_us);
            if (s_m.cpu.clk >= at) {
                s_m.dsp_prof = s_dspprof;
            } else if (at < to) {
                to = at;
            }
        }
        ip12_run(&s_m, to);
        if (s_wav) {
            wav_drain();
        }
        if (dsplog_ms > 0 && s_m.cfg.dsp && (double)s_m.cpu.clk >= next_dsplog * 1000.0 * s_m.clk_us) {
            const dsp56k_t *d = &s_dsp;
            printf("[%9.3f ms] DSP %s PC %04X SR %04X OMR %02X SP %02X LA %04X LC %04X A %014llX B %014llX R0 %04X "
                   "insns %u words 0-3 %06X %06X %06X %06X\n", next_dsplog, d->in_reset ? "reset" : "run", d->pc, d->sr,
                   d->omr, d->sp, d->la, d->lc, (unsigned long long)(dsp56k_acc(d, 0) & 0xFFFFFFFFFFFFFFull),
                   (unsigned long long)(dsp56k_acc(d, 1) & 0xFFFFFFFFFFFFFFull), d->r[0], d->insns, s_sram[0],
                   s_sram[1], s_sram[2], s_sram[3]);
            if (d->jit) {                               /* (the translator's: diff two lines for a window's share) */
                dsp56k_jit_stats_t st;
                dsp56k_jit_stats(d, &st);
                printf("[%9.3f ms] DSP translator: %llu instructions in blocks, %llu by the core's code, %u blocks made\n",
                       next_dsplog, (unsigned long long)st.insns, (unsigned long long)st.helped, st.translations);
            }
#ifdef DSP56K_PATHSTAT
            {
                char paths[512];
                dsp_paths_text(paths, sizeof(paths));
                printf("[%9.3f ms] DSPPATH %s\n", next_dsplog, paths);
            }
#endif
            next_dsplog += dsplog_ms;
        }
#ifdef MIPS_JIT
        if (jitlog_ms > 0 && s_m.cpu.jit && (double)s_m.cpu.clk >= next_jitlog * 1000.0 * s_m.clk_us) {
            char rep[400];
            double now = (double)s_m.cpu.clk / s_m.clk_us / 1000.0;     /* (the machine's time: a turn of this
                                                                           loop may pass several intervals) */
            mips_jit_report(&s_m.cpu, rep, sizeof(rep));
            printf("[%9.3f ms] translator: %s\n", now, rep);
            mips_jit_why(&s_m.cpu, rep, sizeof(rep));
            printf("[%9.3f ms] translator %s\n", now, rep);
            mips_jit_groups(&s_m.cpu, rep, sizeof(rep));
            printf("[%9.3f ms] translator: %s\n", now, rep);
            extern uint64_t rvsim_steps, rvsim_calls;
            printf("[%9.3f ms] translator: %llu instructions, %llu RISC-V instructions run, %llu calls into C\n", now,
                   (unsigned long long)s_m.cpu.insns, (unsigned long long)rvsim_steps, (unsigned long long)rvsim_calls);
            while (next_jitlog <= now) {
                next_jitlog += jitlog_ms;
            }
        }
#endif
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (s_wav) {
        wav_header();
        fclose(s_wav);
        printf("WAV: %u frames at %u Hz\n", (unsigned)s_wav_frames, (unsigned)s_wav_rate);
    }
    if (s_m.cfg.dsp) {
        printf("DSP: %s, PC %04X, %u instructions, %llu clocks, HANDTX %u, DMAs %u, MISCSR %X, chip regs 9/10 %02X/%02X,"
               " MDACs %u/%u\n", s_dsp.in_reset ? "held in reset" : "running", (unsigned)s_dsp.pc, (unsigned)s_dsp.insns,
               (unsigned long long)s_dsp.clk, (unsigned)s_m.hd.handtx, (unsigned)s_m.hd.dmas, (unsigned)s_m.hd.reg[12],
               s_m.hd.chip[9], s_m.hd.chip[10], s_m.mdac[1], s_m.mdac[0]);
        if (s_m.cfg.dsp_wake) {                         /* (SGI_DSPTHREAD) */
            printf("DSP handover: %llu runs posted; the CPU waited for one at the periodic sync %llu times, at its "
                   "accesses to the DSP %llu times\n", (unsigned long long)s_m.hd.posts,
                   (unsigned long long)s_m.hd.joins[0], (unsigned long long)s_m.hd.joins[1]);
        }
        if (s_dsp.jit) {                                /* (SGI_DSPJIT) */
            dsp56k_jit_stats_t st;
            dsp56k_jit_stats(&s_dsp, &st);
            printf("DSP translator: %u blocks made (%u dropped, %u flushes), entered %llu times and %llu by chains: "
                   "%llu instructions in blocks (%.1f%%; %llu of them by the core's code), %llu SSI frames inside\n",
                   st.translations, st.drops, st.flushes, (unsigned long long)st.runs, (unsigned long long)st.chained,
                   (unsigned long long)st.insns, s_dsp.insns ? 100.0 * (double)st.insns / (double)s_dsp.insns : 0.0,
                   (unsigned long long)st.helped, (unsigned long long)st.frames);
        }
    }
    if (s_m.dsp_prof) {                                 /* SGI_DSPPROF: the commonest addresses */
        uint64_t total = 0;
        for (int i = 0; i < 65536; i++) {
            total += s_dspprof[i];
        }
        printf("DSP profile: %llu instructions from %.0f ms\n", (unsigned long long)total, dspprof_ms);
        for (int n = 0; n < 40 && total; n++) {
            int best = 0;
            for (int i = 1; i < 65536; i++) {
                best = s_dspprof[i] > s_dspprof[best] ? i : best;
            }
            if (!s_dspprof[best]) {
                break;
            }
            char dis[64];
            dsp56k_disassemble(&s_dsp, (uint16_t)best, dis, sizeof(dis));
            printf("  %5.2f%%  P:%04X  %s\n", 100.0 * s_dspprof[best] / (double)total, best, dis);
            s_dspprof[best] = 0;
        }
    }
    printf("\n");
    ring();
    opstat_report();
    if ((e = getenv("SGI_DIS"))) {
        char *colon;
        uint32_t va = (uint32_t)strtoul(e, &colon, 16) & ~3u;
        int n = *colon == ':' ? atoi(colon + 1) : 32;
        for (int i = 0; i < n; i++, va += 4) {
            show(0, va, insn_at(va));
        }
    }
    state((double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
    if (s_gfx) {
        printf("LG1: %u commands, %u pixels, %u retraces, video %s, VC1 system control %02X\n", s_gfx->draws,
               s_gfx->pixels, s_gfx->frames, lg1_video_on(s_gfx) ? "on" : "off", s_gfx->vc1_sysctl);
        if (shot_prefix) {
            char path[512];
            snprintf(path, sizeof(path), "%s.ppm", shot_prefix);
            shot(path);
            snprintf(path, sizeof(path), "%s.lg1", shot_prefix);       /* the board's memory and state, raw */
            FILE *f = fopen(path, "wb");
            if (f) {
                fwrite(s_gfx->vram, 1, LG1_MEM_BYTES, f);
                fwrite(s_gfx, 1, sizeof(*s_gfx), f);
                fclose(f);
            }
        }
        printf("LG1: DAC mask %02X CR0 %02X CR1 %02X, XYWIN %08X, AUX1 %03X, RWMASK %04X, VC1 registers:",
               s_gfx->dac_mask, s_gfx->dac_cr0, s_gfx->dac_cr1, s_gfx->xywin, s_gfx->aux1, s_gfx->rwmask);
        for (int i = 0; i < 0x64; i++) {
            printf("%s%02X", i % 16 ? " " : "\n  ", s_gfx->vc1_reg[i]);
        }
        printf("\n");
    }
    if (nvram_file && (f = fopen(nvram_file, "wb"))) {
        for (int i = 0; i < IP12_NVRAM_WORDS; i++) {
            fputc(s_nvram[i] >> 8, f);
            fputc(s_nvram[i] & 0xFF, f);
        }
        fclose(f);
    }
    return 0;
}
