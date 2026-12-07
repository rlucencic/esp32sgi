/*
 * The IP12 machine's tests: test PROMs (t_*.S, assembled by the Makefile)
 * run as the boot PROM, each counting its checks in $s6 and the failures in
 * $s7 (prom.h); what C sees better after them (the host's memory behind the
 * banks, a disk's image written by DMA); then, if the real boot PROM is in
 * the repo's roms/ (not in git), its run to the command monitor with a disk
 * at SCSI ID 1 (its menu, hinv's answers).
 *
 *   build/machine_test [build folder] [boot PROM]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ip12.h"
#include "sgi_drives.h"

static ip12_t s_m;
static uint8_t s_prom[IP12_PROM_BYTES];
static uint16_t s_nvram[IP12_NVRAM_WORDS];
static uint8_t *s_bank[3];
static void *s_cache;
static uint32_t s_sram[IP12_SRAM_WORDS];
static int s_failed, s_checks;
static bool s_done;
static char s_out[16384];
static size_t s_out_n;
static scsi_target_t s_scsi[8];
static uint8_t s_disk[64 * 512];                        /* byte n of block b: (b + n) & 0xFF */
static bool s_with_disk;

static bool disk_read(void *ctx, uint64_t off, void *buf, uint32_t n)
{
    memcpy(buf, s_disk + off, n);
    return true;
}

static bool disk_write(void *ctx, uint64_t off, const void *buf, uint32_t n)
{
    memcpy(s_disk + off, buf, n);
    return true;
}

static void check(bool ok, const char *what)
{
    s_checks++;
    if (!ok) {
        s_failed++;
        printf("  FAILED: %s\n", what);
    }
}

static void quiet(void *ctx, const char *text)
{
    (void)ctx;
    if (getenv("SGI_TEST_LOG")) {
        printf("  log: %s\n", text);
    }
}

static lg1_t *s_gfx;                    /* LG1 for the machine (NULL: none) */
static dsp56k_t s_dsp;                  /* the DSP56001, in every machine (as in every Indigo) */
static int16_t s_audio[IP12_AUDIO_FRAMES * 2];
static int s_kbd_config;                /* configuration requests sent to the keyboard */
static uint8_t s_console = 'd';

static void tx(void *ctx, int line, uint8_t byte)
{
    (void)ctx;
    if (line == IP12_KEYBOARD && byte == 0x10) {
        s_kbd_config++;
    }
    if (line == IP12_PORT1 && s_out_n + 1 < sizeof(s_out)) {
        s_out[s_out_n++] = (char)byte;
        s_out[s_out_n] = 0;
    }
}

/* The Ethernet (t_enet): the frames the machine sends; between slices of
 * the run, the answers to its first */
static uint8_t s_net_buf[IP12_ENET_MAX], s_sent[IP12_ENET_MAX];
static int s_sent_len, s_sent_n, s_net_rc[5], s_net_offered;
static void (*s_between)(void);

static void net_send(void *ctx, const uint8_t *frame, int len)
{
    (void)ctx;
    memcpy(s_sent, frame, (size_t)len);
    s_sent_len = len;
    s_sent_n++;
}

static void enet_answer(void)
{
    if (s_sent_n == 2 && s_net_offered == 1) {        /* (the receiver off now) */
        s_net_offered = 2;
        uint8_t f[60];
        memset(f, 0xFF, sizeof(f));
        s_net_rc[4] = ip12_net_receive(&s_m, f, 60);
        return;
    }
    if (s_sent_n != 1 || s_net_offered) {
        return;
    }
    s_net_offered = 1;
    static const uint8_t station[6] = { 0x08, 0x00, 0x69, 0x12, 0x34, 0x56 };
    static const uint8_t other[6] = { 0x08, 0x00, 0x69, 0x00, 0x00, 0x01 };
    static const uint8_t peer[6] = { 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 };
    uint8_t f[100];
    for (int i = 0; i < 100; i++) {
        f[i] = (uint8_t)i;
    }
    memcpy(f, other, 6);                                /* another station's */
    memcpy(f + 6, peer, 6);
    f[12] = 0x08;
    f[13] = 0x06;
    s_net_rc[0] = ip12_net_receive(&s_m, f, 42);
    memset(f, 0xFF, 6);                                 /* a short broadcast */
    s_net_rc[1] = ip12_net_receive(&s_m, f, 42);
    memcpy(f, station, 6);                              /* the station's */
    f[12] = 0x08;
    f[13] = 0x00;
    for (int i = 14; i < 100; i++) {
        f[i] = (uint8_t)(i * 3);
    }
    s_net_rc[2] = ip12_net_receive(&s_m, f, 100);
    s_net_rc[3] = ip12_net_receive(&s_m, f, 100);      /* no buffer left */
}

/* BREAK ends a test PROM */
static void hook(mips_t *cpu)
{
    uint32_t w = 0;
    for (int i = 0; i < 4; i++) {
        int b = ip12_peek(&s_m, cpu->pc + (uint32_t)i);
        w = w << 8 | (uint32_t)(b < 0 ? 0 : b);
    }
    if ((w & 0xFC00003Fu) == 0x0000000Du) {
        s_done = true;
        s_m.stop = true;
        mips_end_run(cpu);
    }
}

static void machine(bool with_hook)
{
    ip12_config_t cfg = { .prom = s_prom, .nvram = s_nvram, .log = quiet, .serial_tx = tx, .cache_mem = s_cache,
                          .sram = s_sram, .net_send = net_send, .net_buf = s_net_buf, .dsp = &s_dsp,
                          .audio_buf = s_audio };
    s_sent_n = s_net_offered = 0;
    ip12_memory_banks(16, cfg.bank_mb);
    for (int i = 0; i < 3; i++) {
        if (cfg.bank_mb[i]) {
            memset(s_bank[i], 0, (size_t)cfg.bank_mb[i] << 20);
            cfg.bank_ram[i] = s_bank[i];
        }
    }
    ip12_nvram_new(s_nvram, (const uint8_t[]){ 0x08, 0x00, 0x69, 0xC0, 0xFF, 0xEE });
    s_nvram[14] = (uint16_t)(s_console << 8 | (s_nvram[14] & 0xFF));
    s_nvram[24] = (uint16_t)((s_nvram[24] & 0xFF00) | ip12_nvram_checksum(s_nvram));
    cfg.gfx = s_gfx;
    s_kbd_config = 0;
    for (int i = 0; i < 8; i++) {
        scsi_init(&s_scsi[i]);
        cfg.scsi[i] = &s_scsi[i];
    }
    if (s_with_disk) {
        for (size_t i = 0; i < sizeof(s_disk); i++) {
            s_disk[i] = (uint8_t)(i / 512 + i % 512);
        }
        scsi_drive_t d;
        sgi_drive_for(SGI_DRIVE_DISK, sizeof(s_disk), &d);
        scsi_attach(&s_scsi[1], &d);
        const scsi_io_t io = { .read = disk_read, .write = disk_write };
        scsi_medium(&s_scsi[1], &io, sizeof(s_disk), false);
        s_scsi[1].unit_attention = false;               /* (the test PROM doesn't clear its power-on attention) */
    }
    ip12_init(&s_m, &cfg);
    s_m.cpu.hook = with_hook ? hook : NULL;
    if (getenv("SGI_TEST_LOG")) {                       /* the HPC's and its devices' accesses, the SCSI commands */
        s_m.io_trace_lo = 0x1FB80000;
        s_m.io_trace_hi = 0x1FB801FF;
        s_m.scsi_trace = true;
    }
    s_out_n = 0;
    s_out[0] = 0;
}

/* Runs a test PROM to its DONE (or 2 s) */
static bool run(const char *dir, const char *name)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/t_%s.bin", dir, name);
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("%-6s no %s\n", name, path);
        s_failed++;
        return false;
    }
    memset(s_prom, 0, sizeof(s_prom));
    size_t n = fread(s_prom, 1, sizeof(s_prom), f);
    fclose(f);
    (void)n;
    machine(true);
    s_done = false;
    uint64_t end = 2000ull * 1000 * s_m.clk_us;
    while (!s_done && s_m.cpu.clk < end) {
        if (s_between) {                                /* (in slices of a millisecond) */
            uint64_t t = s_m.cpu.clk + 1000ull * s_m.clk_us;
            ip12_run(&s_m, t < end ? t : end);
            s_between();
        } else {
            ip12_run(&s_m, end);
        }
    }
    uint32_t checks = mips_reg(&s_m.cpu, 22), failed = mips_reg(&s_m.cpu, 23);
    printf("%-6s %2u checks, %u failed", name, (unsigned)checks, (unsigned)failed);
    if (failed) {
        printf(" (the last: %u)", (unsigned)mips_reg(&s_m.cpu, 21));
    }
    if (!s_done) {
        printf(", never got to its end (PC %08X)", (unsigned)s_m.cpu.pc);
    }
    printf("\n");
    if (getenv("SGI_TEST_LOG")) {
        for (int r = 8; r < 16; r++) {
            printf("  $%d %08X", r, (unsigned)mips_reg(&s_m.cpu, r));
        }
        printf("\n");
    }
    s_checks += (int)checks;
    s_failed += (int)failed + !s_done;
    return s_done && !failed;
}

static uint32_t bank_word(int bank, uint32_t off)
{
    const uint8_t *p = s_bank[bank] + off;
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* The real boot PROM, if it's there: the menu after its diagnostics, the
 * command monitor, hinv
 */
static void real_prom(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        printf("prom   (no %s: skipped)\n", path);
        return;
    }
    size_t n = fread(s_prom, 1, sizeof(s_prom), f);
    fclose(f);
    if (!sgi_prom_normalize(SGI_INDIGO_R3000, s_prom, n)) {
        printf("prom   %s isn't an Indigo PROM\n", path);
        s_failed++;
        return;
    }
    s_with_disk = true;
    machine(false);
    static const struct { double ms; const char *text; } typed[] = {
        { 31000, "\r" }, { 33000, "5\r" }, { 35000, "hinv\r" },
    };
    for (size_t i = 0; i <= sizeof(typed) / sizeof(typed[0]); i++) {
        double ms = i < sizeof(typed) / sizeof(typed[0]) ? typed[i].ms : 37000;
        ip12_run(&s_m, (uint64_t)(ms * 1000.0 * s_m.clk_us));
        if (i < sizeof(typed) / sizeof(typed[0])) {
            for (const char *t = typed[i].text; *t; t++) {
                ip12_serial_input(&s_m, IP12_PORT1, (uint8_t)*t);
            }
        }
    }
    int before = s_failed;
    check(strstr(s_out, "System Maintenance Menu") != NULL, "the PROM's menu");
    check(strstr(s_out, "Command Monitor.") != NULL, "the command monitor");
    check(strstr(s_out, "Memory size: 16 Mbytes") != NULL, "hinv: 16 MB");
    check(strstr(s_out, "Instruction cache size: 32 Kbytes") != NULL, "hinv: the I-cache");
    check(strstr(s_out, "IP12 33 MHz, with FPU") != NULL, "hinv: the CPU board (the 8254's clock, the FPU)");
    check(strstr(s_out, "SCSI device/cable diagnostic") == NULL, "the SCSI diagnostic passes with a disk");
    check(strstr(s_out, "SCSI Disk: dksc(0,1)") != NULL, "hinv: the disk at ID 1");
    check(strstr(s_out, "Keyboard/Mouse diagnostic") == NULL, "the DUART test passes (the ESCCs, the mouse channel's loopback)");
    check(strstr(s_out, "System option: Audio processor, revision 10") != NULL,
          "hinv: the audio processor (the PROM's DSP program answered in SRAM word 0)");
    check(s_sram[0] == 2 && s_m.mdac[0] == 128 && s_m.mdac[1] == 128,
          "the DSP: the start-up chime played to its end (word 0 = 2), the MDACs ramped to the volume");
    printf("prom   %d checks, %d failed\n", 10, s_failed - before);
    if (s_failed != before) {
        printf("--- its output:\n%s\n---\n", s_out);
    }

    /* with LG1, the console still on serial port 1: the graphics diagnostic,
       hinv's graphics */
    static lg1_t gfx;
    static uint8_t *gmem;
    gmem = gmem ? gmem : malloc(LG1_MEM_BYTES);
    lg1_init(&gfx, gmem, NULL, NULL);
    s_gfx = &gfx;
    machine(false);
    for (size_t i = 0; i <= sizeof(typed) / sizeof(typed[0]); i++) {
        double ms = i < sizeof(typed) / sizeof(typed[0]) ? typed[i].ms : 37000;
        ip12_run(&s_m, (uint64_t)(ms * 1000.0 * s_m.clk_us));
        if (i < sizeof(typed) / sizeof(typed[0])) {
            for (const char *t = typed[i].text; *t; t++) {
                ip12_serial_input(&s_m, IP12_PORT1, (uint8_t)*t);
            }
        }
    }
    before = s_failed;
    check(strstr(s_out, "Graphics diagnostic") == NULL, "LG1: the PROM's graphics diagnostic passes");
    check(gfx.vc1_ram[0x800] == 0x03, "LG1: the PROM loaded the VC1's timing table (its RAM at 0x800)");
    printf("prom   LG1, serial console: 2 checks, %d failed\n", s_failed - before);
    if (s_failed != before) {
        printf("--- its output:\n%s\n---\n", s_out);
    }

    /* the graphics console: the PROM draws its text, asks the keyboard for
       its configuration, takes its keys (Return at "Press any key", 5, the
       command monitor) */
    s_console = 'g';
    lg1_init(&gfx, gmem, NULL, NULL);
    machine(false);
    ip12_run(&s_m, (uint64_t)(31000.0 * 1000.0 * s_m.clk_us));
    uint32_t draws = gfx.draws;
    static const int keys[] = { 50, 50 | 0x100, 29, 29 | 0x100 };   /* Return, then 5 ... */
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        ip12_key(&s_m, keys[i] & 0xFF, !(keys[i] & 0x100));
        ip12_run(&s_m, s_m.cpu.clk + (uint64_t)(i == 1 ? 3000 : 50) * 1000 * s_m.clk_us);
    }
    ip12_run(&s_m, s_m.cpu.clk + 2000ull * 1000 * s_m.clk_us);
    before = s_failed;
    check(lg1_video_on(&gfx), "LG1 console: the video on");
    check(draws > 100, "LG1 console: the diagnostics' text drawn");
    check(s_kbd_config >= 1, "LG1 console: the keyboard asked for its configuration");
    check(gfx.draws > draws + 100, "LG1 console: the menu and the command monitor drawn after the keys");
    check(s_out_n == 0, "LG1 console: nothing on serial port 1");
    printf("prom   LG1, graphics console: 5 checks, %d failed\n", s_failed - before);
    s_gfx = NULL;
    s_console = 'd';
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build";
    const char *prom = argc > 2 ? argv[2] : "../../../roms/ip12prom.bin";
    for (int i = 0; i < 3; i++) {
        s_bank[i] = malloc(32u << 20);
    }
    s_cache = calloc(1, ip12_cache_bytes());

    run(dir, "mem");
    /* the host's memory: bank 0's 4 MB word, bank 1's first (written at 64 MB and at 8 MB) */
    check(bank_word(0, 0x400000) == 0x11111111, "bank 0: the word at 4 MB in its host memory");
    check(bank_word(1, 0) == 0x9ABCDEF0, "bank 1: its first word, from both windows");
    check(bank_word(1, 0x7FFFFC) == 0x9ABCDEF0, "bank 1: its last word");
    /* the NVRAM's checksum: the PROM's defaults (its console 'g', no Ethernet
       address) carry 0x46 as the PROM wrote them */
    uint16_t nv[IP12_NVRAM_WORDS];
    ip12_nvram_new(nv, (const uint8_t[]){ 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF });
    nv[14] = (uint16_t)('g' << 8 | (nv[14] & 0xFF));
    check(ip12_nvram_checksum(nv) == 0x46, "the NVRAM checksum of the PROM's defaults");
    run(dir, "pic");
    check(s_m.resets == 2, "SYSRESET: one reset after power-on");
    run(dir, "int2");
    run(dir, "timer");
    s_with_disk = true;
    run(dir, "scsi");
    s_with_disk = false;
    bool written = true;
    for (int i = 0; i < 512; i++) {
        written = written && s_disk[3 * 512 + i] == (uint8_t)(0x5A ^ i);
    }
    check(written, "SCSI: block 3 written by DMA from memory");
    check(s_disk[4 * 512] == 4, "SCSI: block 4 untouched");
    s_between = enet_answer;
    run(dir, "enet");
    s_between = NULL;
    {
        bool frame = s_sent_n == 2 && s_sent_len == 60 && s_sent[0] == 0xFF && s_sent[5] == 0xFF && s_sent[6] == 0x08 &&
                     s_sent[11] == 0x56 && s_sent[12] == 0x08 && s_sent[13] == 0x06;
        for (int i = 14; i < 60 && frame; i++) {
            frame = s_sent[i] == i;
        }
        check(frame, "Ethernet: the frame sent, its bytes from the descriptor's buffer");
        check(s_net_rc[0] == IP12_NET_DROPPED, "Ethernet: a frame for another station dropped");
        check(s_net_rc[1] == IP12_NET_TAKEN && s_net_rc[2] == IP12_NET_TAKEN, "Ethernet: broadcast and station frames taken");
        check(s_net_rc[3] == IP12_NET_BUSY, "Ethernet: no buffer left: offered again later");
        check(s_m.enet_rx_frames == 2, "Ethernet: two frames received");
        check(s_net_rc[4] == IP12_NET_DROPPED, "Ethernet: the receiver off: a broadcast dropped");
    }
    run(dir, "dsp");
    check(ip12_audio_rate(&s_m) == 44100, "DSP: the audio chip's register 10 ($04): 44.1 kHz");
    check(s_m.cfg.dsp->in_reset, "DSP: held by MISCSR 9");
    {
        static lg1_t gfx;                               /* the graphics DMA's: an LG1 */
        uint8_t *gmem = malloc(LG1_MEM_BYTES);
        lg1_init(&gfx, gmem, NULL, NULL);
        s_gfx = &gfx;
        run(dir, "gdma");
        s_gfx = NULL;
        bool drawn = true;
        for (int i = 0; i < 8; i++) {
            drawn = drawn && gfx.vram[10 * LG1_WIDTH + 100 + i] == 1 + i && gfx.vram[11 * LG1_WIDTH + 100 + i] == 0x11 + i;
        }
        check(drawn, "graphics DMA: two lines of pixels drawn, the bytes between them skipped");
        check(gfx.vram[10 * LG1_WIDTH + 108] == 0 && gfx.vram[12 * LG1_WIDTH + 100] == 0, "graphics DMA: no more");
        free(gmem);
    }
    real_prom(prom);

    printf("%d checks, %d failed\n", s_checks, s_failed);
    return s_failed ? 1 : 0;
}
