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
 *   SGI_EXC=1          every exception logged (code, EPC, BadVAddr)
 *   SGI_NVRAM=<file>   the NVRAM's 256 bytes, read at the start (if there)
 *                      and written at the end (default: a new one each run)
 *   SGI_NVRAM_ERASED=1 a new NVRAM erased (all ones), as a new 93CS56: the
 *                      PROM finds its checksum wrong and writes its defaults
 *   SGI_TYPE=<ms>:<text>[;...]   typed into serial port 1 at those times
 *                      (\r or \n Return, \e Escape)
 *
 * Serial port 1's output (the PROM's console) goes to stdout as it's sent;
 * the other lines' to stderr, marked. The traces go to stdout too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "ip12.h"

static ip12_t s_m;
static uint8_t s_prom[IP12_PROM_BYTES];
static uint16_t s_nvram[IP12_NVRAM_WORDS];
static uint8_t *s_bank[IP12_BANKS];
static void *s_cache;
static uint32_t s_sram[IP12_SRAM_WORDS];

static long s_trace_from, s_trace_n;
static uint32_t s_stop_pc;
static bool s_stop_set, s_stopped, s_exc;
static uint64_t s_count, s_exc_seen;

#define RING_MAX 4096
static struct { uint32_t pc, insn; } s_ring[RING_MAX];
static int s_ring_n = 32;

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

/* The clock: 2026-12-05 00:00 UTC at power-on (runs that match) */
static int64_t host_time(void *ctx)
{
    (void)ctx;
    return 1796428800;
}

static void logger(void *ctx, const char *text)
{
    (void)ctx;
    fprintf(stderr, "[%10.3f ms] %s\n", (double)s_m.cpu.clk / s_m.clk_us / 1000.0, text);
}

static uint32_t insn_at(uint32_t pc)
{
    uint32_t w = 0;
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

static void hook(mips_t *cpu)
{
    if (s_exc && cpu->exceptions != s_exc_seen) {
        s_exc_seen = cpu->exceptions;
        printf("exception %u: EPC %08X Cause %08X Status %08X BadVAddr %08X\n", cpu->last_exc, (unsigned)cpu->epc,
               (unsigned)cpu->cause, (unsigned)cpu->status, (unsigned)cpu->badvaddr);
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
    printf("%llu instructions, %llu exceptions, %.3f ms machine time, %.2f s on the host (%.1f M instructions/s)\n",
           (unsigned long long)c->insns, (unsigned long long)c->exceptions,
           (double)c->clk / s_m.clk_us / 1000.0, secs, secs > 0 ? (double)c->insns / secs / 1e6 : 0.0);
}

static void ring(void)
{
    int n = s_ring_n < (int)s_count ? s_ring_n : (int)s_count;
    for (int i = n; i > 0; i--) {
        uint64_t k = s_count - (uint64_t)i;
        show(k, s_ring[k % RING_MAX].pc, s_ring[k % RING_MAX].insn);
    }
}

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

    ip12_config_t cfg = { .prom = s_prom, .nvram = s_nvram, .sram = s_sram, .log = logger, .serial_tx = serial_tx,
                          .time_now = host_time };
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
    s_m.cpu.hook = hook;
    if ((e = getenv("SGI_IO"))) {
        char *dash;
        s_m.io_trace_lo = (uint32_t)strtoul(e, &dash, 16);
        s_m.io_trace_hi = *dash == '-' ? (uint32_t)strtoul(dash + 1, NULL, 16) : s_m.io_trace_lo;
    }
    fprintf(stderr, "boot PROM %s, %u MB (banks %u %u %u)\n", known ? known->banner : "not known", mb,
            cfg.bank_mb[0], cfg.bank_mb[1], cfg.bank_mb[2]);

    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    uint64_t end = (uint64_t)(ms * 1000.0 * s_m.clk_us);
    while (s_m.cpu.clk < end && !s_stopped) {
        uint64_t to = end;
        if (s_type_next < s_type_n) {
            uint64_t at = (uint64_t)(s_type[s_type_next].ms * 1000.0 * s_m.clk_us);
            if (at <= s_m.cpu.clk) {
                for (const char *t = s_type[s_type_next].text; *t; t++) {
                    ip12_serial_input(&s_m, IP12_PORT1, (uint8_t)*t);
                }
                s_type_next++;
                continue;
            }
            to = at < end ? at : end;
        }
        ip12_run(&s_m, to);
    }
    clock_gettime(CLOCK_MONOTONIC, &t1);
    printf("\n");
    ring();
    state((double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9);
    if (nvram_file && (f = fopen(nvram_file, "wb"))) {
        for (int i = 0; i < IP12_NVRAM_WORDS; i++) {
            fputc(s_nvram[i] >> 8, f);
            fputc(s_nvram[i] & 0xFF, f);
        }
        fclose(f);
    }
    return 0;
}
