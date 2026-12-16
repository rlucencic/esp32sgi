/*
 * Silicon Graphics IRIS Indigo R3000 (IP12) on the M5Stack Tab5.
 *
 * The board side (tasks, LCD, touch, WiFi, Bluetooth, setup screen, web
 * page, console) is the shared runtime in ../esp32emu; the machine is
 * components/sgi with its CPU components/mips (platform independent, also
 * built by ../sdlsgi). This file plugs it in: memory, settings, the boot
 * PROM from its flash partition, the NVRAM in NVS, serial port 1 to the log
 * and the console, the SCSI drives on images in the SD card's sgi/ folder,
 * status.
 *
 * Where it stands (TODO.md): with LG1 graphics (the setup's Graphics row)
 * the screen shows its 1024 x 768 picture, the keyboard and the mouse (the
 * touch screen as a touchpad) are the Indigo's own and the PROM's console
 * is graphics; without, the screen is a terminal on serial port 1
 * (esp32emu's components/term: what an Indigo without graphics talks to)
 * and the keyboard types into it. The console's V shows the other one; the
 * keys go to what's shown.
 */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "soc/cache_reg.h"
#include "soc/soc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "emu/console.h"
#include "emu/emu.h"
#include "emu/speaker.h"
#include "dsp56k_bench.h"
#include "ip12.h"
#include "settings.h"
#include "sgi.h"
#include "sgi_storage.h"
#include "term.h"

static const char *TAG = "main";

/* ---- Memory: 16 MB at power-on, before the screen, WiFi and Bluetooth
 * fragment PSRAM (two banks of 8 MB: four 2 MB SIMMs each); the machine and
 * the CPU's caches in internal RAM if they fit (hot), the DSP's SRAM in
 * PSRAM ---- */

static uint8_t *s_bank[2];
static ip12_t *s_mach;
static lg1_t *s_gfx;                   /* LG1 and its memory, in PSRAM (1 MB of video RAM, the VC1's 32 KB) */
static uint8_t *s_gfx_mem;
static uint8_t *s_gfx_frames;          /* the copies of its picture the presenter shows (lg1_frames()) */
static bool s_show_gfx;                /* the screen shows LG1's picture (else the terminal); keys follow */
static void *s_icache, *s_dcache;      /* apart: two 64 KB blocks fit where one of 128 doesn't */
static void *s_jit_state;              /* the translating core's bookkeeping and code (PSRAM) */
static uint8_t *s_jit_arena;
static uint32_t s_jit_arena_bytes;
static uint32_t *s_sram;
static dsp56k_t *s_dsp;                 /* the DSP56001 (internal RAM if it fits) and its sound */
static int16_t *s_dsp_audio;
static uint32_t *s_dsp_ops;                     /* its decoded instructions (256 KB, PSRAM) */
static void *s_dsp_jit, *s_dsp_jit_code;        /* its translator's state and code (PSRAM) */
#define DSP_JIT_CODE    (320u * 1024)          /* (hdsp.lod playing: ~210 KB of blocks; 512 KB until 2026-12-10) */
static bool s_running;
static volatile bool s_hold;            /* the console's H: the emulation held between frames */
static uint32_t s_frame_rem;

/* Internal RAM the runtime takes after power-on on the Tab5 (WiFi,
 * Bluetooth, the display, its tasks, the presenter's strips): ~166 KB
 * measured (249 KB free at power-on, 83 KB at Start). With both caches
 * (128 KB) internal it ran out: the machine at 3% (2026-12-05). So a block
 * goes into internal RAM only if this much stays free: the I-cache does,
 * the D-cache then doesn't
 */
#define RUNTIME_INTERNAL    (180 * 1024)

/* (aligned to the P4's cache line: the caches' words, a tag and its data,
 * each in one) */
static void *internal_first(size_t bytes, bool *internal)
{
    void *p = NULL;
    if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= bytes + RUNTIME_INTERNAL) {
        p = heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    *internal = p != NULL;
    return p ? p : heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM);
}

/* The DSP56001 on core 0 (ip12.h's dsp_wake): its runs posted by the CPU,
 * which goes on on core 1 meanwhile. Above the presenter, below the
 * speaker. After a run it spins up to DSP_SPIN_US for the next before
 * blocking, and the CPU's dsp_wake() notifies only a blocked task
 * (s_dsp_sleeping; both sides sequentially consistent, so no post goes
 * unseen): a notification and the wake took ~10 us on each side, ~1,000
 * times a second while IRIX plays sound (2026-12-08: most frames then took
 * 12-16.7 ms of the 16.7, after it under 12). A tick's sleep at least every
 * half second all the same: core 0's idle task has a watchdog */
#define DSP_SPIN_US     150                     /* (the next post came ~80 us after a run) */

static TaskHandle_t s_dsp_task;
static volatile uint32_t s_dsp_sleeping;
#ifdef DSP56K_PATHSTAT
static volatile uint32_t s_dsp_wakes;                   /* (a measurement build: the task's wakes from a block) */
#endif

static void dsp_task(void *arg)
{
    (void)arg;
    int64_t slept = esp_timer_get_time();
    for (;;) {
        int64_t until = esp_timer_get_time() + DSP_SPIN_US;
        if (until - slept > 500000) {
            vTaskDelay(1);
            slept = until = esp_timer_get_time();
        }
        while (!(s_mach && ip12_dsp_pending(s_mach)) && esp_timer_get_time() < until) {
        }
        if (!(s_mach && ip12_dsp_pending(s_mach))) {
            __atomic_store_n(&s_dsp_sleeping, 1, __ATOMIC_SEQ_CST);
            if (!(s_mach && ip12_dsp_pending(s_mach))) {
                ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#ifdef DSP56K_PATHSTAT
                s_dsp_wakes++;
#endif
            }
            __atomic_store_n(&s_dsp_sleeping, 0, __ATOMIC_SEQ_CST);
            slept = esp_timer_get_time();
        }
        while (s_mach && ip12_dsp_work(s_mach)) {
        }
    }
}

static void dsp_wake(void *ctx)
{
    (void)ctx;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);            /* (the post's store before the look) */
    if (__atomic_load_n(&s_dsp_sleeping, __ATOMIC_SEQ_CST)) {
        xTaskNotifyGive(s_dsp_task);
    }
}

static void reserve_memory(void)
{
    settings_load();
    for (int i = 0; i < 2; i++) {
        s_bank[i] = heap_caps_malloc(8u << 20, MALLOC_CAP_SPIRAM);
    }
    bool mach_int, ic_int, dc_int;
    s_mach = internal_first(sizeof(*s_mach), &mach_int);
    if (s_mach) {
        /* (cleared now, not at Start's ip12_init(): the DSP task below looks
           for posted work in it from the start, and a reset keeps the RAM:
           a run posted when the board was reset read as posted again, the
           task ran a stale DSP forever and starved core 0, the screen black) */
        memset(s_mach, 0, sizeof(*s_mach));
    }
    s_icache = internal_first(ip12_icache_bytes(), &ic_int);
    s_dcache = internal_first(ip12_dcache_bytes(), &dc_int);
    s_sram = heap_caps_malloc(IP12_SRAM_WORDS * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    bool dsp_int;
    s_dsp = internal_first(sizeof(*s_dsp), &dsp_int);  /* (its RAMs and page tables: every instruction's) */
    s_dsp_audio = heap_caps_malloc(IP12_AUDIO_FRAMES * 2 * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_dsp_ops = heap_caps_malloc(DSP56K_OPS_FULL * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
    s_gfx = heap_caps_malloc(sizeof(*s_gfx), MALLOC_CAP_SPIRAM);
    s_gfx_mem = heap_caps_malloc(LG1_MEM_BYTES, MALLOC_CAP_SPIRAM);
    s_gfx_frames = heap_caps_malloc(LG1_FRAME_BYTES, MALLOC_CAP_SPIRAM);
    /* the translating core: its code in 3.5 MB of PSRAM (2.56, 2 or 1 MB
       if that's all there is), aligned to the cache line. Since 2026-12-10
       2.56 MB instead of 2: IRIX's working set at the desktop didn't fit,
       and the whole arena was dropped and translated again at every
       `sfplay` (the host's desktop: 3 MB stops that, 2.5 MB halves it);
       what the PSRAM left after Start (650 KB), the DSP translator's
       room (512 -> 320 KB) and the blocks' smaller records allow. 3.5 MB
       since the same day, LG1's copies 1.15 MB smaller (their pop-up planes
       packed): 2.56 MB flushed every ~7 plays, the working set translated
       again after a flush (~16,000 blocks) nearly filling it */
    s_jit_state = heap_caps_malloc(mips_jit_state_bytes(), MALLOC_CAP_SPIRAM);
    static const uint32_t arena_kb[] = { 3584, 2624, 2048, 1024 };
    for (int k = 0; k < (int)(sizeof(arena_kb) / sizeof(arena_kb[0])) && !s_jit_arena; k++) {
        s_jit_arena = heap_caps_aligned_alloc(128, arena_kb[k] << 10, MALLOC_CAP_SPIRAM);
        s_jit_arena_bytes = s_jit_arena ? arena_kb[k] << 10 : 0;
    }
    /* the DSP's translator (esp32emu's dsp56k_jit.c): after the MIPS's code */
    s_dsp_jit = heap_caps_malloc(dsp56k_jit_state_bytes(), MALLOC_CAP_SPIRAM);
    s_dsp_jit_code = heap_caps_aligned_alloc(128, DSP_JIT_CODE, MALLOC_CAP_SPIRAM);
    if (!s_dsp_jit || !s_dsp_jit_code) {
        ESP_LOGW(TAG, "no room for the DSP's translator (its interpreter alone)");
    }
    if (xTaskCreatePinnedToCore(dsp_task, "dsp56k", 6144, NULL, 7, &s_dsp_task, 0) != pdPASS) {
        s_dsp_task = NULL;
        ESP_LOGW(TAG, "no DSP task: the DSP56001 runs with the CPU on core 1");
    }
    ESP_LOGI(TAG, "the translating core: %u KB of code, %s", (unsigned)(s_jit_arena_bytes >> 10),
             s_jit_state ? "its state ok" : "no state (the interpreter alone)");
    ESP_LOGI(TAG, "RAM banks %s %s, the machine (%u KB) in %s, the I- and D-cache (%u + %u KB) in %s and %s, "
             "DSP SRAM %s, the DSP56001 (%u KB) %s, LG1 %s, its picture's copies %s; internal RAM left %u KB",
             s_bank[0] ? "ok" : "MISSING", s_bank[1] ? "ok" : "MISSING", (unsigned)(sizeof(*s_mach) >> 10),
             mach_int ? "internal RAM" : "PSRAM", (unsigned)(ip12_icache_bytes() >> 10),
             (unsigned)(ip12_dcache_bytes() >> 10), ic_int ? "internal RAM" : "PSRAM",
             dc_int ? "internal RAM" : "PSRAM", s_sram ? "ok" : "MISSING", (unsigned)(sizeof(*s_dsp) >> 10),
             !s_dsp || !s_dsp_audio ? "MISSING" : dsp_int ? "in internal RAM" : "in PSRAM", s_gfx && s_gfx_mem ? "ok" : "MISSING",
             s_gfx_frames ? "ok" : "MISSING (the picture tears)", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >> 10));
}

/* ---- The SCSI drives (sgi_storage.h): images in the SD card's sgi/
 * folder, read and written in place through a bounce buffer in PSRAM
 * aligned to the L2 cache line, as esp32emu's own SD transfers (the SD card
 * then takes whole runs of sectors: esp32ami's lesson; internal RAM is the
 * runtime's, above) ---- */

#define BOUNCE_BYTES    (16 * 1024)

static void storage(bool sd_card)
{
    (void)sd_card;
    sgi_storage_place(heap_caps_malloc(sgi_storage_state_bytes(), MALLOC_CAP_SPIRAM));
    uint8_t *bounce = heap_caps_aligned_alloc(128, BOUNCE_BYTES, MALLOC_CAP_SPIRAM);
    sgi_storage_init(bounce, bounce ? BOUNCE_BYTES : 0);
    ESP_LOGI(TAG, "SCSI image buffer %s", bounce ? "ok" : "MISSING (unaligned I/O)");
}

/* ---- The boot PROM: its partition (idf.py flash writes roms/ip12prom.bin),
 * copied out of the flash mapping, in the CPU's byte order ---- */

static uint8_t *s_prom;
static bool s_prom_ok;
static const sgi_prom_t *s_prom_known;

static bool load_prom(sgi_model_t model)
{
    const sgi_model_info_t *m = sgi_model_info(model);
    if (!s_prom) {
        s_prom = heap_caps_malloc(m->prom_bytes, MALLOC_CAP_SPIRAM);
    }
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, 0x40, "prom_ip12");
    const void *map;
    esp_partition_mmap_handle_t handle;
    if (!s_prom || !part || part->size < m->prom_bytes ||
        esp_partition_mmap(part, 0, m->prom_bytes, ESP_PARTITION_MMAP_DATA, &map, &handle) != ESP_OK) {
        return false;
    }
    memcpy(s_prom, map, m->prom_bytes);
    esp_partition_munmap(handle);
    s_prom_known = sgi_prom_identify(s_prom, m->prom_bytes);     /* (the file as stored) */
    if (!sgi_prom_normalize(model, s_prom, m->prom_bytes)) {
        return false;
    }
    ESP_LOGI(TAG, "boot PROM: %s", s_prom_known ? s_prom_known->banner : "a dump not known");
    return true;
}

/* ---- The NVRAM (the 93CS56's 128 words): NVS (namespace "sgi", "nvram"),
 * a new one when there's none (the PROM's defaults, the console on serial
 * port 1, a random Ethernet address with SGI's 08:00:69) ---- */

static uint16_t s_nvram[IP12_NVRAM_WORDS];

static void nvram_load(void)
{
    nvs_handle_t h;
    size_t n = sizeof(s_nvram);
    if (nvs_open("sgi", NVS_READONLY, &h) == ESP_OK) {
        esp_err_t e = nvs_get_blob(h, "nvram", s_nvram, &n);
        nvs_close(h);
        if (e == ESP_OK && n == sizeof(s_nvram)) {
            return;
        }
    }
    uint32_t r = esp_random();
    const uint8_t ether[6] = { 0x08, 0x00, 0x69, (uint8_t)(r >> 16), (uint8_t)(r >> 8), (uint8_t)r };
    ip12_nvram_new(s_nvram, ether);
    ESP_LOGI(TAG, "a new NVRAM: Ethernet 08:00:69:%02x:%02x:%02x", ether[3], ether[4], ether[5]);
}

static void nvram_save(void)
{
    if (!s_running || !ip12_nvram_changed(s_mach)) {
        return;
    }
    nvs_handle_t h;
    if (nvs_open("sgi", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "nvram", s_nvram, sizeof(s_nvram));
        nvs_commit(h);
        nvs_close(h);
    }
}

/* The console in the NVRAM follows the Graphics choice, as `setenv console`
 * would: LG1 makes a serial console ('d', 's') graphics ('g'), no graphics
 * makes a graphics console serial; an NVRAM whose checksum is wrong is left
 * to the PROM (it writes its own defaults)
 */
static void nvram_console(bool gfx)
{
    uint8_t c = (uint8_t)(s_nvram[14] >> 8), want = c;
    if ((uint8_t)s_nvram[24] != ip12_nvram_checksum(s_nvram)) {
        return;
    }
    if (gfx && (c == 'd' || c == 's')) {
        want = 'g';
    } else if (!gfx && (c == 'g' || c == 'G')) {
        want = 'd';
    }
    if (want != c) {
        s_nvram[14] = (uint16_t)(want << 8 | (s_nvram[14] & 0xFF));
        s_nvram[24] = (uint16_t)((s_nvram[24] & 0xFF00) | ip12_nvram_checksum(s_nvram));
        ESP_LOGI(TAG, "the NVRAM's console: %c (the Graphics choice)", want);
    }
}

static int64_t host_time(void *ctx)
{
    (void)ctx;
    return (int64_t)time(NULL);
}

/* ---- Serial port 1: its lines to the log and kept for the console's Y; the
 * console's T and the keyboard typed into it ---- */

static char s_tty_line[256];
static int s_tty_len;
static char s_tty_ring[4096];
static unsigned s_tty_pos;
static pthread_mutex_t s_type_mutex = PTHREAD_MUTEX_INITIALIZER;
static char s_type_buf[1024];
static unsigned s_type_head, s_type_tail;

/* The terminal on serial port 1, drawn on the screen: grey on black */
static term_t s_term;

static void serial_tx(void *ctx, int line, uint8_t byte)
{
    (void)ctx;
    if (line != IP12_PORT1) {
        return;
    }
    term_put(&s_term, byte);
    s_tty_ring[s_tty_pos++ % sizeof(s_tty_ring)] = (char)byte;
    if (byte == '\n' || s_tty_len == (int)sizeof(s_tty_line) - 1) {
        s_tty_line[s_tty_len] = 0;
        ESP_LOGI("port1", "%s", s_tty_line);
        s_tty_len = 0;
    } else if (byte >= 0x20 && byte < 0x7F) {
        s_tty_line[s_tty_len++] = (char)byte;
    }
}

static void type_bytes(const uint8_t *bytes, int n)
{
    pthread_mutex_lock(&s_type_mutex);
    for (int i = 0; i < n && s_type_head - s_type_tail < sizeof(s_type_buf); i++) {
        s_type_buf[s_type_head++ % sizeof(s_type_buf)] = (char)bytes[i];
    }
    pthread_mutex_unlock(&s_type_mutex);
}

static void type_text(const char *text)
{
    for (; *text; text++) {
        uint8_t c = *text == '\n' ? '\r' : (uint8_t)*text;
        type_bytes(&c, 1);
    }
}

/* ---- The Indigo's keyboard and mouse (with LG1 shown): events from the
 * runtime's tasks queued here, given to the machine between frames; text
 * for the console's T as key strokes, one a frame (the keyboard's line
 * carries one byte in 16.7 ms at 600 baud) ---- */

static pthread_mutex_t s_in_mutex = PTHREAD_MUTEX_INITIALIZER;
static int16_t s_keys[256];            /* key codes, 0x100 set: released */
static unsigned s_keys_head, s_keys_tail;
static int s_mouse_dx, s_mouse_dy;
static uint8_t s_mouse_buttons;
static bool s_mouse_moved;

static void key_push(int code, bool down)
{
    pthread_mutex_lock(&s_in_mutex);
    if (s_keys_head - s_keys_tail < sizeof(s_keys) / sizeof(s_keys[0])) {
        s_keys[s_keys_head++ % (sizeof(s_keys) / sizeof(s_keys[0]))] = (int16_t)(code | (down ? 0 : 0x100));
    }
    pthread_mutex_unlock(&s_in_mutex);
}

/* Typed text as the keys a US keyboard types it with */
static void key_text(const char *text)
{
    for (; *text; text++) {
        bool shift;
        int code = sgikbd_from_ascii(*text == '\n' ? '\r' : (unsigned char)*text, &shift);
        if (code < 0) {
            continue;
        }
        if (shift) {
            key_push(5, true);
        }
        key_push(code, true);
        key_push(code, false);
        if (shift) {
            key_push(5, false);
        }
    }
}

static void input_drain(void)
{
    pthread_mutex_lock(&s_in_mutex);
    if (s_keys_tail != s_keys_head) {                  /* one key stroke a frame */
        int k = s_keys[s_keys_tail++ % (sizeof(s_keys) / sizeof(s_keys[0]))];
        ip12_key(s_mach, k & 0xFF, !(k & 0x100));
    }
    if (s_mouse_moved) {
        ip12_mouse(s_mach, s_mouse_dx, s_mouse_dy, s_mouse_buttons);
        s_mouse_dx = s_mouse_dy = 0;
        s_mouse_moved = false;
    }
    pthread_mutex_unlock(&s_in_mutex);
}

/* The keys held on the Indigo's keyboard let go (the view changed) */
static void keys_release(void)
{
    if (!s_running) {
        return;
    }
    for (int c = 0; c < SGIKBD_KEYS; c++) {
        if (sgikbd_held(&s_mach->kbd, c)) {
            key_push(c, false);
        }
    }
}

/* The keyboard (Bluetooth, USB, the Tab5's): with LG1 shown, the Indigo's
 * own (HID usages at SGI's places); else keys as the terminal on port 1
 * sends them (term_key(): a US layout)
 */
static uint8_t s_mods;

static void hid_key(uint8_t usage, bool pressed)
{
    if (s_show_gfx) {
        int code = sgikbd_from_hid(usage);
        if (code >= 0) {
            key_push(code, pressed);
        }
        return;
    }
    if (usage >= 0xE0 && usage <= 0xE7) {
        s_mods = (uint8_t)(pressed ? s_mods | (1u << (usage - 0xE0)) : s_mods & ~(1u << (usage - 0xE0)));
        return;
    }
    uint8_t out[4];
    int n = pressed ? term_key(usage, (s_mods & 0x22) != 0, (s_mods & 0x11) != 0, out) : 0;
    if (n) {
        type_bytes(out, n);
    }
}

/* The mouse (Bluetooth, USB) and the touch screen as a touchpad: the
 * Indigo's mouse, a picture pixel a count
 */
static void hid_mouse(int dx, int dy, uint8_t buttons)
{
    pthread_mutex_lock(&s_in_mutex);
    s_mouse_dx += dx;
    s_mouse_dy += dy;
    s_mouse_buttons = buttons;
    s_mouse_moved = true;
    pthread_mutex_unlock(&s_in_mutex);
}

/* The view: LG1's picture or the terminal (no LG1: the terminal) */
static void show(bool gfx)
{
    gfx = gfx && settings.gfx && s_running;
    if (gfx != s_show_gfx) {
        keys_release();
        s_mods = 0;
        s_show_gfx = gfx;
    }
}

static void type_drain(void)
{
    pthread_mutex_lock(&s_type_mutex);
    while (s_type_tail != s_type_head &&
           ip12_serial_input(s_mach, IP12_PORT1, (uint8_t)s_type_buf[s_type_tail % sizeof(s_type_buf)])) {
        s_type_tail++;
    }
    pthread_mutex_unlock(&s_type_mutex);
}

static bool typing(void)
{
    pthread_mutex_lock(&s_type_mutex);
    bool busy = s_type_head != s_type_tail;
    pthread_mutex_unlock(&s_type_mutex);
    pthread_mutex_lock(&s_in_mutex);
    busy = busy || s_keys_head != s_keys_tail;
    pthread_mutex_unlock(&s_in_mutex);
    if (!busy && s_running) {
        const z8530_channel_t *c = &s_mach->scc[1].z.ch[Z8530_B];
        busy = c->rx_head != c->rx_tail || c->rx_n > 0;
    }
    return busy;
}

/* ---- The machine ---- */

static void machine_log(void *ctx, const char *text)
{
    (void)ctx;
    ESP_LOGI("ip12", "%s", text);
}

static bool start(void)
{
    if (s_running) {
        ip12_dsp_quiesce(s_mach);                       /* (a run of the DSP on core 0 ended first) */
        s_running = false;
    }
    const sgi_model_info_t *m = sgi_model_info(settings.model);
    if (!s_mach || !s_icache || !s_dcache || !s_sram || !s_bank[0] || !s_bank[1] || !s_gfx || !s_gfx_mem) {
        emu_set_message("Not enough memory for the workstation: see the log.");
        return false;
    }
    s_prom_ok = load_prom(settings.model);
    if (!s_prom_ok) {
        emu_set_message("No IRIS Indigo boot PROM in the prom_ip12 partition: roms/README.md.");
        return false;
    }
    ip12_config_t cfg = { .prom = s_prom, .cache_mem = s_icache, .dcache_mem = s_dcache, .sram = s_sram, .nvram = s_nvram,
                          .log = machine_log, .serial_tx = serial_tx, .time_now = host_time,
                          .dsp = s_dsp, .audio_buf = s_dsp_audio, .dsp_ops = s_dsp_ops,
                          .dsp_jit = s_dsp_jit_code ? s_dsp_jit : NULL, .dsp_jit_code = s_dsp_jit_code,
                          .dsp_jit_bytes = DSP_JIT_CODE,
                          .dsp_wake = s_dsp_task ? dsp_wake : NULL };
    sgi_storage_bus(cfg.scsi);
    if (!ip12_memory_banks(settings.ram_mb, cfg.bank_mb) || cfg.bank_mb[2] || cfg.bank_mb[0] > 8 ||
        cfg.bank_mb[1] > 8) {
        emu_set_message("The Tab5 holds two 8 MB banks: 16 MB.");
        return false;
    }
    for (int i = 0; i < 2; i++) {
        cfg.bank_ram[i] = cfg.bank_mb[i] ? s_bank[i] : NULL;
        if (cfg.bank_ram[i]) {
            memset(cfg.bank_ram[i], 0, 8u << 20);
        }
    }
    nvram_load();
    nvram_console(settings.gfx != 0);
    if (settings.gfx) {
        lg1_init(s_gfx, s_gfx_mem, machine_log, NULL);
        if (s_gfx_frames) {
            lg1_frames(s_gfx, s_gfx_frames);            /* (the presenter on core 0 shows each retrace's copy) */
        }
        cfg.gfx = s_gfx;
    }
    term_init(&s_term, 1024, 768, 0xC618, 0x0000);
    ip12_init(s_mach, &cfg);
    if (s_jit_state && s_jit_arena && !mips_jit_init(&s_mach->cpu, s_jit_state, s_jit_arena, s_jit_arena_bytes)) {
        ESP_LOGW(TAG, "the translating core didn't start (the interpreter alone)");
    }
    s_frame_rem = 0;
    s_running = true;
    s_show_gfx = false;
    show(true);
    ESP_LOGI(TAG, "%s, %u MB", m->name, (unsigned)settings.ram_mb);
    return true;
}

static void reset(void)
{
    if (s_running) {
        ip12_reset(s_mach, IP12_RESET_SYSRESET);
    }
}

/* ---- Sound: the DSP56001's (ip12_audio_render(): IRIX's audio, the PROM's
 * chime), 48000 stereo frames a second, a frame's share at a time into the
 * ring the speaker's task reads (one producer, one consumer), with the
 * keyboard's beeper (its beeps and clicks) added as the speaker's task
 * takes them: a chip of its own in the keyboard, it doesn't wait the
 * DSP's lead (below). The ring and the frame's buffer in PSRAM ---- */

#define SGI_AUDIO_HZ    48000
#define AUDIO_RING      32768           /* stereo frames (a power of two: 683 ms) */
/* The emulation runs up to this much further ahead of the speaker than the
 * runtime's 40 ms (sgi_audio_pending()): IRIX playing sound has bursts of
 * 50-300 ms frames (sfplay's start, paging in 16 MB, translating code),
 * which the time banked between them takes up (2026-12-08, sfplay of 16
 * files on the Tab5, 48 s: the speaker made up 4.3 s with none, 0.2 s with
 * 200 ms, 22-44 ms with 300). The cost: sounds come ~1/3 s later (the
 * keyboard's beeper doesn't: sgi_audio_render() adds it). More doesn't
 * help a play's start (2026-12-09: 300-600 ms the same within the plays'
 * spread): what it makes up comes before the sound begins */
#define AUDIO_LEAD      (300 * (SGI_AUDIO_HZ / 1000))
#define FRAME_MAX       1024

static int16_t *s_ring;
static int16_t *s_frame_buf;            /* FRAME_MAX stereo frames */
static volatile uint32_t s_ring_head, s_ring_tail;
static unsigned s_audio_rem;
/* The beeper: the speaker's frames asked for (its clock), the one a beep
 * ends at and the keyboard's clicks, as the last emulated frame left them */
static volatile uint32_t s_spk_pos, s_beep_end, s_beep_clicks;
static sgikbd_voice_t s_kbd_voice;      /* (the speaker's task's) */

static void audio_frame(uint64_t t0_us)
{
    if (!s_ring) {
        s_ring = heap_caps_calloc(AUDIO_RING * 2, sizeof(int16_t), MALLOC_CAP_SPIRAM);
        s_frame_buf = heap_caps_calloc(FRAME_MAX * 2, sizeof(int16_t), MALLOC_CAP_SPIRAM);
        if (!s_ring || !s_frame_buf) {
            return;
        }
    }
    s_audio_rem += SGI_AUDIO_HZ;
    int n = (int)(s_audio_rem / 60);
    s_audio_rem %= 60;
    int16_t *buf = s_frame_buf;
    ip12_audio_render(s_mach, buf, n);
    uint32_t head = s_ring_head;
    for (int i = 0; i < n && head - s_ring_tail < AUDIO_RING; i++) {
        int16_t *p = s_ring + 2 * (head++ % AUDIO_RING);
        p[0] = buf[2 * i];
        p[1] = buf[2 * i + 1];
    }
    s_ring_head = head;
    /* The beeper from the frame's start on, at the speaker's present (a
     * beep's rest up to a second ahead; one that ended stays in the past) */
    int left = sgikbd_beep_left(&s_mach->kbd, t0_us, SGI_AUDIO_HZ, SGI_AUDIO_HZ);
    if (left) {
        s_beep_end = s_spk_pos + (uint32_t)left;
    }
    s_beep_clicks = s_mach->kbd.clicks;
}

static void sgi_audio_enable(bool on)
{
    (void)on;
    s_ring_tail = s_ring_head;
}

static int sgi_audio_render(int16_t *dst, int frames)
{
    uint32_t pos = s_spk_pos;
    s_spk_pos = pos + (uint32_t)frames;
    if (!s_ring) {
        return 0;
    }
    uint32_t tail = s_ring_tail, n = s_ring_head - tail;
    n = n < (uint32_t)frames ? n : (uint32_t)frames;
    for (uint32_t i = 0; i < n; i++) {
        const int16_t *p = s_ring + 2 * ((tail + i) % AUDIO_RING);
        dst[2 * i] = p[0];
        dst[2 * i + 1] = p[1];
    }
    s_ring_tail = tail + n;
    int32_t beep = (int32_t)(s_beep_end - pos);
    sgikbd_voice(&s_kbd_voice, s_beep_clicks, beep < 0 ? 0 : beep, dst, (int)n, 2, SGI_AUDIO_HZ);
    return (int)n;
}

static int sgi_audio_pending(void)
{
    int p = (int)(s_ring_head - s_ring_tail) - AUDIO_LEAD;
    return p > 0 ? p : 0;
}


/* A frame of the 60 Hz screen: the CPU's clocks in it */
static void run_frame(void)
{
    if (!s_running || s_hold) {
        return;
    }
    uint32_t hz = s_mach->info->cpu_hz;
    uint64_t clocks = (hz + s_frame_rem) / 60;
    s_frame_rem = (hz + s_frame_rem) % 60;
    type_drain();
    input_drain();
    sgi_storage_poll((uint64_t)esp_timer_get_time());
    uint64_t t0_us = s_mach->cpu.clk / s_mach->clk_us;
    ip12_run(s_mach, s_mach->cpu.clk + clocks);
    audio_frame(t0_us);
}

/* 1024 x 768 at 60 Hz: LG1's picture, or the terminal on serial port 1 in
 * as many pixels (its 80 x 34 cells)
 */
static void screen_mode(emu_screen_t *mode)
{
    mode->width = 1024;
    mode->height = 768;
    mode->hz = 60;
}

static uint32_t screen_signature(void)
{
    return s_show_gfx ? lg1_signature(s_gfx) : term_signature(&s_term) ^ 0x9E3779B9u;
}

static void render_line(int y, uint16_t *dst)
{
    if (s_show_gfx) {
        lg1_render_line(s_gfx, y, dst);
    } else {
        term_render_line(&s_term, y, dst);
    }
}

/* LG1's rows by their changes (the presenter draws only those); the
 * terminal's all at once
 */
static uint32_t line_key(int y)
{
    return s_show_gfx ? lg1_line_key(s_gfx, y) : term_signature(&s_term) ^ 0x9E3779B9u;
}

/* ---- The SD card's sgi/ folder: images for the four drives (Disk 1 at
 * SCSI ID 1, Disk 2 at 2, the CD-ROM at 4, the floppy at 3); blank disks
 * the size of SGI's, blank floppies ---- */

static const char *const extensions[] = { ".img", ".iso", ".raw", ".hd", ".flp", NULL };
static const char *const drive_names[] = { "Disk 1", "Disk 2", "CD-ROM", "Floppy" };
static disks_size_t s_sizes[8];

static bool drive_insert(int drive, const char *path)
{
    return sgi_storage_insert(drive, path);
}

static bool drive_accepts(int drive, const char *name)
{
    if (sgi_storage_kind(drive) != SGI_DRIVE_FLOPPY) {
        return true;
    }
    char path[300];
    struct stat st;
    disks_path(path, sizeof(path), name);
    return stat(path, &st) == 0 && (st.st_size == 737280 || st.st_size == 1474560);
}

static bool drive_takes_blank(int drive)
{
    return sgi_storage_kind(drive) != SGI_DRIVE_CDROM;
}

static uint32_t drive_default_size(int drive)
{
    return sgi_storage_kind(drive) == SGI_DRIVE_FLOPPY ? 1474560u : (uint32_t)sgi_blank_sizes[0].bytes;
}

static bool drive_create(const char *path, uint32_t bytes)
{
    return sgi_storage_create(path, bytes);
}

static disks_config_t disks = {
    .folder = "sgi",
    .extensions = extensions,
    .description = "Disk, CD-ROM and floppy images (.IMG, .ISO, .RAW, .HD, .FLP)",
    .title = "SCSI drives",
    .button = "Drives",
    .nvs_namespace = "sgidisks",
    .drives = SGI_STORAGE_DRIVES,
    .drive_names = drive_names,
    .new_prefix = "BLANK",
    .new_extension = ".img",
    .sizes = s_sizes,
    .max_upload = 2047ull * 1024 * 1024,
    .insert = drive_insert,
    .eject = sgi_storage_eject,
    .path = sgi_storage_path,
    .write_protected = sgi_storage_write_protected,
    .create = drive_create,
    .accepts = drive_accepts,
    .takes_blank = drive_takes_blank,
    .default_size = drive_default_size,
};

static void disks_sizes(void)
{
    for (int i = 0; i < sgi_blank_size_count && i < 8; i++) {
        s_sizes[i].bytes = (uint32_t)sgi_blank_sizes[i].bytes;
        s_sizes[i].label = sgi_blank_sizes[i].label;
    }
    disks.size_count = sgi_blank_size_count < 8 ? sgi_blank_size_count : 8;
}

/* ---- Setup screen choices: Model (the Indigo R3000), Memory ---- */

enum { CHOICE_MODEL, CHOICE_MEMORY, CHOICE_GRAPHICS, CHOICES };

static const char *const model_names[] = { "Indigo R3000", "" };
static const char *const default_names[] = { "-", "" };
static const char *const graphics_names[] = { "None\nserial terminal", "LG1\n1024 x 768, 8 bits", "" };

static int graphics_get(void)
{
    return settings.gfx;
}

static void graphics_set(int i)
{
    if (i >= 0 && i <= 1 && i != settings.gfx) {
        settings.gfx = (uint8_t)i;
        settings_save();
    }
}

static int model_get(void)
{
    return settings.model;
}

static void model_set(int i)
{
    if (i >= 0 && i < SGI_MODELS && i != settings.model) {
        settings_defaults(i);
        settings_save();
    }
}

static int memory_get(void)
{
    int n;
    const memory_t *m = settings_memories(settings.model, &n);
    for (int i = 0; i < n; i++) {
        if (m[i].mb == settings.ram_mb) {
            return i;
        }
    }
    return n - 1;
}

static void memory_set(int i)
{
    int n;
    const memory_t *m = settings_memories(settings.model, &n);
    if (i >= 0 && i < n) {
        settings.ram_mb = m[i].mb;
        settings_save();
    }
}

static const char *s_memory_names[8];

static const char *const *choice_names(int i)
{
    if (i == CHOICE_MEMORY) {
        int n;
        const memory_t *m = settings_memories(settings.model, &n);
        for (int k = 0; k < n && k < 7; k++) {
            s_memory_names[k] = m[k].name;
        }
        s_memory_names[n < 7 ? n : 7] = "";
        return s_memory_names;
    }
    return NULL;
}

static const emu_choice_t choices[CHOICES] = {
    { "Model", model_names, model_get, model_set, false },
    { "Memory", default_names, memory_get, memory_set, false },
    { "Graphics", graphics_names, graphics_get, graphics_set, false },
};

/* ---- Status ---- */

static uint64_t s_insns_before;
static uint32_t s_mips_x100;

static void every_second(void)
{
    if (s_running) {
        uint64_t n = s_mach->cpu.insns;
        s_mips_x100 = (uint32_t)((n - s_insns_before) / 10000);
        s_insns_before = n;
    }
    nvram_save();
}

/* The drives for the web page: the image, the counters, the free space as
 * its filesystems count it (sgi_storage_space())
 */
static void drives_status(emu_json_t *j)
{
    for (int d = 0; d < SGI_STORAGE_DRIVES; d++) {
        const scsi_target_t *t = sgi_storage_target(d);
        char detail[96];
        snprintf(detail, sizeof(detail), "SCSI ID %d: %s %s", sgi_storage_id(d),
                 t->drive.vendor ? t->drive.vendor : "", t->drive.product ? t->drive.product : "");
        uint64_t free_bytes, size = sgi_storage_space(d, &free_bytes);
        bool light = s_running && s_mach->scsi.connected && s_mach->scsi.t == t;
        const char *name = disks_name(d);
        emu_json_drive_space(j, sgi_storage_drive_name(d), name, sgi_storage_write_protected(d), light, t->reads,
                             t->writes, scsi_present(t) ? detail : NULL, free_bytes, size);
    }
}

static void status(emu_json_t *j, int section)
{
    if (section == EMU_STATUS_DRIVES) {
        drives_status(j);
        return;
    }
    const sgi_model_info_t *m = sgi_model_info(settings.model);
    char text[400];
    snprintf(text, sizeof(text), "%s (%s): %s, %u MB, %s, audio: the DSP56001 %s at %u Hz; boot PROM %s "
             "<span class=\"dim\">(no network yet: TODO.md)</span>", m->name, m->board, m->cpu,
             (unsigned)settings.ram_mb, settings.gfx ? "LG1 graphics" : "no graphics",
             !s_running || !s_dsp ? "stopped" : s_dsp->in_reset ? "held in reset" : "running",
             s_running ? ip12_audio_rate(s_mach) : 0,
             !s_prom_ok ? "none" : s_prom_known ? s_prom_known->banner : "not known");
    emu_json_row(j, "System", text);
    if (s_running && settings.gfx) {
        snprintf(text, sizeof(text), "LG1: video %s, %u REX commands, %u pixels drawn; showing %s",
                 lg1_video_on(s_gfx) ? "on" : "off", (unsigned)s_gfx->draws, (unsigned)s_gfx->pixels,
                 s_show_gfx ? "its picture" : "the serial terminal (V)");
        emu_json_row(j, "Graphics", text);
    }
    if (s_running) {
        const sgikbd_t *k = &s_mach->kbd;
        snprintf(text, sizeof(text), "lights %s%s%s, auto-repeat %s, click %s, %u beeps; keys go to %s",
                 (k->lights & 1) ? "NUM " : "", (k->lights & 2) ? "CAPS " : "", (k->lights & 4) ? "SCROLL " : "",
                 k->autorepeat ? "on" : "off", k->click ? "on" : "off", (unsigned)k->beeps,
                 s_show_gfx ? "the Indigo's keyboard" : "serial port 1");
        emu_json_row(j, "Keyboard", text);
    }
    uint32_t free_kb, total_kb, user_kb;
    if (s_running && sgi_storage_irix_memory(s_mach, &free_kb, &total_kb, &user_kb)) {
        snprintf(text, sizeof(text), "IRIX: %u KB of %u KB free <span class=\"dim\">(its kernel's freemem; "
                 "%u KB for programs, the rest the kernel's)</span>", (unsigned)free_kb, (unsigned)total_kb,
                 (unsigned)user_kb);
        emu_json_row_bar(j, "Free RAM", text, 100 - (int)((uint64_t)free_kb * 100 / total_kb));
    }
    if (s_running) {
        const mips_t *c = &s_mach->cpu;
        snprintf(text, sizeof(text), "PC %08X, Status %08X; %u.%02u million instructions a second, %llu resets, "
                 "console LED %s", (unsigned)c->pc, (unsigned)c->status, (unsigned)(s_mips_x100 / 100),
                 (unsigned)(s_mips_x100 % 100), (unsigned long long)s_mach->resets,
                 ip12_led(s_mach) ? "on" : "off");
        emu_json_row(j, "CPU", text);
        if (c->jit) {
            mips_jit_report(c, text, sizeof(text));
            emu_json_row(j, "Translator", text);
        }
    }
}

static void console_info(char *buf, size_t len)
{
    snprintf(buf, len, "PC %08X insns %llu MIPS %u.%02u resets %llu sound gaps %u ms",
             s_running ? (unsigned)s_mach->cpu.pc : 0, s_running ? (unsigned long long)s_mach->cpu.insns : 0ull,
             (unsigned)(s_mips_x100 / 100), (unsigned)(s_mips_x100 % 100),
             s_running ? (unsigned long long)s_mach->resets : 0ull,
             (unsigned)(speaker_missing_frames() / (SGI_AUDIO_HZ / 1000)));
}

/* The DSP's benchmark (esp32emu's dsp56k_bench.h) on core 1, before Start: the
 * machine's own DSP state and SRAM (where reserve_memory() put them; start()
 * sets them up again). In the background (the console's p can profile it):
 * "DSPBENCH ..." lines when done */
static struct {
    uint32_t ms;
    int which;                                          /* 0 idle, 1 synth, 2 both */
    bool jit;                                           /* with the DSP's translator */
    volatile bool busy;
} s_bench;

static void bench_task(void *arg)
{
    static const char *const names[] = { "idle (hdsp.lod's SSI handlers)", "synth (like the chime)" };
    for (int which = 0; which < 2; which++) {
        if (s_bench.which != 2 && s_bench.which != which) {
            continue;
        }
        uint32_t insns, words, r0, r1;
        dsp56k_bench_jit(s_bench.jit ? s_dsp_jit : NULL, s_dsp_jit_code, DSP_JIT_CODE);
        int64_t t0 = esp_timer_get_time();
        __asm__ volatile("csrr %0, minstret" : "=r"(r0));   /* (the core's instructions retired) */
        dsp56k_bench(s_dsp, s_sram, which, s_bench.ms, &insns, &words);
        __asm__ volatile("csrr %0, minstret" : "=r"(r1));
        uint64_t us = (uint64_t)(esp_timer_get_time() - t0), c = us * esp_rom_get_cpu_ticks_per_us();
        insns = insns ? insns : 1;
        emu_console_printf("DSPBENCH %s%s: %u ms: %u instructions, %u words; %u P4 clocks (%u RISC-V instructions) an "
                           "instruction, %u clocks a word, %u.%u%% of real time\n", names[which],
                           s_bench.jit && s_dsp_jit ? ", translated" : "", (unsigned)s_bench.ms,
                           (unsigned)insns, (unsigned)words, (unsigned)(c / insns), (unsigned)((r1 - r0) / insns),
                           (unsigned)(c / (words ? words : 1)), (unsigned)(us / (s_bench.ms * 10)),
                           (unsigned)(us / s_bench.ms % 10));
    }
    emu_console_printf("DSPBENCH END\n");
    s_bench.busy = false;
    vTaskDelete(NULL);
}

static void dsp_bench(const char *args)
{
    unsigned ms = 1000, which = 2, jit = 0;
    sscanf(args, "%u %u %u", &ms, &which, &jit);
    if (s_running || !s_dsp || !s_sram || s_bench.busy) {
        emu_console_printf("D: before Start only (the machine's DSP and SRAM), one at a time\n");
        return;
    }
    s_bench.ms = ms ? ms : 1000;
    s_bench.which = which > 2 ? 2 : (int)which;
    s_bench.jit = jit != 0;
    s_bench.busy = true;
    if (xTaskCreatePinnedToCore(bench_task, "dspbench", 4096, NULL, 5, NULL, 1) != pdPASS) {
        s_bench.busy = false;
        emu_console_printf("D: no task\n");
    }
}

#ifdef DSP56K_PATHSTAT
/* A measurement build (esp32emu's dsp56k.h DSP56K_PATHSTAT): the DSP's paths every 100 ms */
#define PS_RING 256                                     /* (25.6 s: dump within that; ~140 KB of PSRAM) */
/* ... and the P4's cache counters (soc/cache_reg.h): L1's ICache0 and ICache1 (the cores' fetches) hits,
 * misses, conflicts, reads from the L2; the L1 DCache's bus 0 and bus 1 hits, misses, conflicts, reads and
 * write-backs; the L2's the same for those four buses */
static const uint32_t s_ps_cc_reg[] = {
    CACHE_L1_IBUS0_ACS_HIT_CNT_REG, CACHE_L1_IBUS0_ACS_MISS_CNT_REG, CACHE_L1_IBUS0_ACS_CONFLICT_CNT_REG,
    CACHE_L1_IBUS0_ACS_NXTLVL_RD_CNT_REG,
    CACHE_L1_IBUS1_ACS_HIT_CNT_REG, CACHE_L1_IBUS1_ACS_MISS_CNT_REG, CACHE_L1_IBUS1_ACS_CONFLICT_CNT_REG,
    CACHE_L1_IBUS1_ACS_NXTLVL_RD_CNT_REG,
    CACHE_L1_DBUS0_ACS_HIT_CNT_REG, CACHE_L1_DBUS0_ACS_MISS_CNT_REG, CACHE_L1_DBUS0_ACS_CONFLICT_CNT_REG,
    CACHE_L1_DBUS0_ACS_NXTLVL_RD_CNT_REG, CACHE_L1_DBUS0_ACS_NXTLVL_WR_CNT_REG,
    CACHE_L1_DBUS1_ACS_HIT_CNT_REG, CACHE_L1_DBUS1_ACS_MISS_CNT_REG, CACHE_L1_DBUS1_ACS_CONFLICT_CNT_REG,
    CACHE_L1_DBUS1_ACS_NXTLVL_RD_CNT_REG, CACHE_L1_DBUS1_ACS_NXTLVL_WR_CNT_REG,
    CACHE_L2_IBUS0_ACS_HIT_CNT_REG, CACHE_L2_IBUS0_ACS_MISS_CNT_REG, CACHE_L2_IBUS0_ACS_CONFLICT_CNT_REG,
    CACHE_L2_IBUS0_ACS_NXTLVL_RD_CNT_REG,
    CACHE_L2_IBUS1_ACS_HIT_CNT_REG, CACHE_L2_IBUS1_ACS_MISS_CNT_REG, CACHE_L2_IBUS1_ACS_CONFLICT_CNT_REG,
    CACHE_L2_IBUS1_ACS_NXTLVL_RD_CNT_REG,
    CACHE_L2_DBUS0_ACS_HIT_CNT_REG, CACHE_L2_DBUS0_ACS_MISS_CNT_REG, CACHE_L2_DBUS0_ACS_CONFLICT_CNT_REG,
    CACHE_L2_DBUS0_ACS_NXTLVL_RD_CNT_REG, CACHE_L2_DBUS0_ACS_NXTLVL_WR_CNT_REG,
    CACHE_L2_DBUS1_ACS_HIT_CNT_REG, CACHE_L2_DBUS1_ACS_MISS_CNT_REG, CACHE_L2_DBUS1_ACS_CONFLICT_CNT_REG,
    CACHE_L2_DBUS1_ACS_NXTLVL_RD_CNT_REG, CACHE_L2_DBUS1_ACS_NXTLVL_WR_CNT_REG,
};
#define PS_CC_N (sizeof(s_ps_cc_reg) / sizeof(s_ps_cc_reg[0]))
static uint64_t s_ps_cc_sum[PS_CC_N];                   /* (the counters added up, each cleared when read: they
                                                           stop at 0xFFFFFFFF; the "miss" ones count the clocks
                                                           a miss waits, the "rd" ones the lines it reads) */

static void ps_cache_on(void)
{
    REG_SET_BIT(CACHE_L1_CACHE_ACS_CNT_CTRL_REG, CACHE_L1_IBUS0_CNT_ENA | CACHE_L1_IBUS1_CNT_ENA |
                CACHE_L1_DBUS0_CNT_ENA | CACHE_L1_DBUS1_CNT_ENA);
    REG_SET_BIT(CACHE_L2_CACHE_ACS_CNT_CTRL_REG, CACHE_L2_IBUS0_CNT_ENA | CACHE_L2_IBUS1_CNT_ENA |
                CACHE_L2_DBUS0_CNT_ENA | CACHE_L2_DBUS1_CNT_ENA);
}

static void ps_cache_read(uint64_t *out)
{
    for (unsigned i = 0; i < PS_CC_N; i++) {
        s_ps_cc_sum[i] += REG_READ(s_ps_cc_reg[i]);
        if (out) {
            out[i] = s_ps_cc_sum[i];
        }
    }
    REG_SET_BIT(CACHE_L1_CACHE_ACS_CNT_CTRL_REG, CACHE_L1_IBUS0_CNT_CLR | CACHE_L1_IBUS1_CNT_CLR |
                CACHE_L1_DBUS0_CNT_CLR | CACHE_L1_DBUS1_CNT_CLR);
    REG_SET_BIT(CACHE_L2_CACHE_ACS_CNT_CTRL_REG, CACHE_L2_IBUS0_CNT_CLR | CACHE_L2_IBUS1_CNT_CLR |
                CACHE_L2_DBUS0_CNT_CLR | CACHE_L2_DBUS1_CNT_CLR);
}

typedef struct {
    int64_t us;
    uint32_t gaps;                                      /* the speaker's made-up frames so far */
    uint32_t pad;
    dsp56k_pathstat_t ps;                               /* (cumulative: never cleared, no torn clears) */
    uint64_t spins[2], wait_clk[2];                     /* core 1's waits for the DSP (periodic, other) */
    uint64_t insns, cpu_clk;                            /* the MIPS's instructions and clock */
    uint64_t c1_insns, c1_cycles;                       /* core 1's instructions retired and clocks */
    uint64_t cc[PS_CC_N];                               /* the cache counters */
    uint64_t posts, joins[2], w_calls, w_clk, w_insns;  /* the handover: runs posted, joined (periodic, other),
                                                           run on core 0 with its clocks and instructions */
    uint32_t wakes;                                     /* the DSP task's wakes from a block */
} ps_snap_t;
static ps_snap_t *s_ps_ring;
static volatile uint32_t s_ps_n;
static uint32_t s_ps_read;

/* Every 100 ms (esp_timer's task): a snapshot of the DSP's paths */
static void ps_tick(void *arg)
{
    ps_snap_t *e = &s_ps_ring[s_ps_n % PS_RING];
    e->us = esp_timer_get_time();
    e->gaps = speaker_missing_frames();
    dsp56k_pathstat(&e->ps, false);
    if (s_running) {
        for (int i = 0; i < 2; i++) {
            e->spins[i] = s_mach->hd.spins[i];
            e->wait_clk[i] = s_mach->hd.wait_clk[i];
        }
        e->insns = s_mach->cpu.insns;
        e->cpu_clk = s_mach->cpu.clk;
        e->c1_insns = s_mach->hd.c1_insns;
        e->c1_cycles = s_mach->hd.c1_cycles;
        e->posts = s_mach->hd.posts;
        e->joins[0] = s_mach->hd.joins[0];
        e->joins[1] = s_mach->hd.joins[1];
        e->w_calls = s_mach->hd.w_calls;
        e->w_clk = s_mach->hd.w_clk;
        e->w_insns = s_mach->hd.w_insns;
    }
    e->wakes = s_dsp_wakes;
    ps_cache_read(e->cc);
    s_ps_n++;
}

/* The first call starts the snapshots; then those since the last look, one DSPPT line each: microseconds,
 * made-up frames, frames by path (block idle wait edge out step), runs, interrupts() calls and taken
 * (idle, other), clocks (run frames int-idle int step fast blocks words), core 1's spins and clocks
 * waiting for the DSP (periodic, other), the MIPS's instructions and clock */
static void ps_dump(void)
{
    if (!s_ps_ring) {
        s_ps_ring = heap_caps_calloc(PS_RING, sizeof(ps_snap_t), MALLOC_CAP_SPIRAM);
        static esp_timer_handle_t t;
        const esp_timer_create_args_t a = { .callback = ps_tick, .name = "dsppath" };
        ps_cache_on();
        ps_cache_read(NULL);
        if (s_ps_ring && esp_timer_create(&a, &t) == ESP_OK) {
            esp_timer_start_periodic(t, 100000);
        }
        emu_console_printf(s_ps_ring ? "DSPPT started\n" : "DSPPT no memory for the snapshots (%u KB)\n",
                           (unsigned)(PS_RING * sizeof(ps_snap_t) >> 10));
        return;
    }
    uint32_t n = s_ps_n;
    if (n - s_ps_read > PS_RING) {
        s_ps_read = n - PS_RING;
    }
    for (; s_ps_read != n; s_ps_read++) {
        const ps_snap_t *e = &s_ps_ring[s_ps_read % PS_RING];
        const dsp56k_pathstat_t *p = &e->ps;
        emu_console_printf("DSPPT %lld %u %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu\n", (long long)e->us,
                           (unsigned)e->gaps, (unsigned long long)p->frames[0], (unsigned long long)p->frames[1],
                           (unsigned long long)p->frames[2], (unsigned long long)p->frames[3],
                           (unsigned long long)p->frames[4], (unsigned long long)p->frames[5],
                           (unsigned long long)p->runs, (unsigned long long)p->int_calls[0],
                           (unsigned long long)p->taken[0], (unsigned long long)p->int_calls[1],
                           (unsigned long long)p->taken[1]);
        emu_console_printf("DSPPC %lld %llu %llu %llu %llu %llu %llu %llu %llu\n", (long long)e->us,
                           (unsigned long long)p->clocks[0], (unsigned long long)p->clocks[1],
                           (unsigned long long)p->clocks[2], (unsigned long long)p->clocks[3],
                           (unsigned long long)p->clocks[4], (unsigned long long)p->clocks[5],
                           (unsigned long long)p->clocks[6], (unsigned long long)p->clocks[7]);
        emu_console_printf("DSPPW %lld %llu %llu %llu %llu %llu %llu %llu %llu\n", (long long)e->us,
                           (unsigned long long)e->spins[0], (unsigned long long)e->spins[1],
                           (unsigned long long)e->wait_clk[0], (unsigned long long)e->wait_clk[1],
                           (unsigned long long)e->insns, (unsigned long long)e->cpu_clk,
                           (unsigned long long)p->fast, (unsigned long long)p->masked);
        /* DSPPH: the handover (runs posted, joined periodic and other, run on core 0 with its clocks and
           instructions retired, the task's wakes from a block) */
        emu_console_printf("DSPPH %lld %llu %llu %llu %llu %llu %llu %u\n", (long long)e->us,
                           (unsigned long long)e->posts, (unsigned long long)e->joins[0],
                           (unsigned long long)e->joins[1], (unsigned long long)e->w_calls,
                           (unsigned long long)e->w_clk, (unsigned long long)e->w_insns, (unsigned)e->wakes);
        /* DSPPM: core 1's instructions and clocks, then the cache counters (s_ps_cc_reg's order), a few to a
           line (the console keeps 256 bytes of one) */
        emu_console_printf("DSPPM %lld c %llu %llu\n", (long long)e->us, (unsigned long long)e->c1_insns,
                           (unsigned long long)e->c1_cycles);
        for (unsigned i = 0; i < PS_CC_N; i += 9) {
            char line[240];
            int k = snprintf(line, sizeof(line), "DSPPM %lld %u", (long long)e->us, i);
            for (unsigned q = i; q < i + 9 && q < PS_CC_N; q++) {
                k += snprintf(line + k, sizeof(line) - (size_t)k, " %llu", (unsigned long long)e->cc[q]);
            }
            emu_console_printf("%s\n", line);
        }
    }
    emu_console_printf("DSPPT end\n");
}

/* Q (before Start): the memory's latencies on core 1, a load at a time down a chain of 64-byte lines in random
 * order (PSRAM and internal RAM, from the L1's size up), and a store to a word of each line in turn; the cache
 * counters' changes for the largest (which bus counts core 1) */
static void lat_task(void *arg)
{
    static const uint32_t sizes[] = { 8u << 10, 48u << 10, 128u << 10, 256u << 10, 512u << 10, 1u << 20 };
    static const uint32_t caps[] = { MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL };
    ps_cache_on();
    for (int c = 0; c < 2; c++) {
        for (unsigned z = 0; z < sizeof(sizes) / sizeof(sizes[0]); z++) {
            uint32_t size = sizes[z], lines = size / 64;
            if (c == 1 && size > (128u << 10)) {
                continue;
            }
            uint8_t *b = heap_caps_aligned_alloc(64, size, caps[c]);
            uint32_t *order = heap_caps_malloc(lines * sizeof(uint32_t), MALLOC_CAP_SPIRAM);
            if (!b || !order) {
                emu_console_printf("LAT %s %u KB: no memory\n", c ? "internal" : "PSRAM", (unsigned)(size >> 10));
                heap_caps_free(b);
                heap_caps_free(order);
                continue;
            }
            for (uint32_t i = 0; i < lines; i++) {
                order[i] = i;
            }
            for (uint32_t i = lines - 1; i > 0; i--) {
                uint32_t j = esp_random() % (i + 1), t = order[i];
                order[i] = order[j];
                order[j] = t;
            }
            for (uint32_t i = 0; i < lines; i++) {
                *(uint8_t **)(b + 64 * order[i]) = b + 64 * order[(i + 1) % lines];
            }
            uint32_t n = lines < 65536 ? 65536 : lines;
            uint8_t **p = (uint8_t **)(b + 64 * order[0]);
            for (uint32_t i = 0; i < lines; i++) {          /* (once round: warm) */
                p = (uint8_t **)*p;
            }
            uint64_t before[PS_CC_N], after[PS_CC_N];
            ps_cache_read(before);
            uint32_t c0, c1, i0, i1;
            __asm__ volatile("csrr %0, cycle" : "=r"(c0));
            __asm__ volatile("csrr %0, minstret" : "=r"(i0));
            for (uint32_t i = 0; i < n; i++) {
                p = (uint8_t **)*p;
            }
            __asm__ volatile("csrr %0, cycle" : "=r"(c1));
            __asm__ volatile("csrr %0, minstret" : "=r"(i1));
            ps_cache_read(after);
            uint32_t s0, s1;
            __asm__ volatile("csrr %0, cycle" : "=r"(s0));
            for (uint32_t r = 0; r < 4; r++) {
                for (uint32_t i = 0; i < lines; i++) {
                    ((volatile uint32_t *)(b + 64 * i))[1 + (r & 7)] = i;
                }
            }
            __asm__ volatile("csrr %0, cycle" : "=r"(s1));
            emu_console_printf("LAT %s %u KB: %u.%02u clocks a load (%u instructions), %u.%02u a store%s\n",
                               c ? "internal" : "PSRAM", (unsigned)(size >> 10), (unsigned)((c1 - c0) / n),
                               (unsigned)((c1 - c0) % n * 100 / n), (unsigned)((i1 - i0) / n),
                               (unsigned)((s1 - s0) / (4 * lines)), (unsigned)((s1 - s0) % (4 * lines) * 100 / (4 * lines)),
                               p ? "" : "!");
            {                                           /* (which buses count core 1's loads and stores) */
                char line[240];
                int k = snprintf(line, sizeof(line), "LATCC %s %u KB:", c ? "internal" : "PSRAM",
                                 (unsigned)(size >> 10));
                for (unsigned q = 0; q < PS_CC_N; q++) {
                    if (after[q] != before[q] && k < (int)sizeof(line) - 16) {
                        k += snprintf(line + k, sizeof(line) - (size_t)k, " %u:%llu", q,
                                      (unsigned long long)(after[q] - before[q]));
                    }
                }
                emu_console_printf("%s\n", line);
            }
            heap_caps_free(b);
            heap_caps_free(order);
        }
    }
    emu_console_printf("LAT END\n");
    vTaskDelete(NULL);
}
#endif

/*   T <text>   typed into what's shown (\n Return): serial port 1, or the
 *              Indigo's keyboard with LG1's picture shown
 *   Y          what serial port 1 printed last (up to 4 KB)
 *   V [g|t]    show LG1's picture or the terminal (no argument: the other)
 *   K <code> 0|1   a key on the Indigo's keyboard (its code) up or down
 *   M <dx> <dy> <buttons>   the mouse (1 left, 2 right, 4 middle)
 *   J [0|1]    the translating core off or on; its counts
 *   D [ms [0|1|2 [0|1]]]  before Start: the DSP's benchmark (dsp56k_bench.h:
 *              idle, synth, both; 1: with its translator) on core 1, in the
 *              background: "DSPBENCH" lines
 */
static bool console_command(const char *line)
{
    if (line[0] == 'T') {
        static char text[256];
        const char *p = line + 1;
        while (*p == ' ') {
            p++;
        }
        int n = 0;
        for (; *p && n < (int)sizeof(text) - 1; p++) {
            if (p[0] == '\\' && p[1] == 'n') {
                text[n++] = '\n';
                p++;
            } else {
                text[n++] = *p;
            }
        }
        text[n] = 0;
        if (s_show_gfx) {
            key_text(text);
        } else {
            type_text(text);
        }
        return true;
    }
    if (!strcmp(line, "H")) {                           /* the emulation held between frames, or on again: what
                                                           the presenter last drew stays for a picture (L) */
        s_hold = !s_hold;
        emu_console_printf("%s\n", s_hold ? "held" : "running");
        return true;
    }
    if (line[0] == 'C' && (line[1] == ' ') && s_gfx_frames && s_running) {
        s_gfx->framed = atoi(line + 2) != 0;            /* the presenter shows LG1's copies (1), or the board as
                                                           it is (0: tearing as before, for comparison) */
        emu_console_printf("LG1's copies %s\n", s_gfx->framed ? "on" : "off");
        return true;
    }
    if (line[0] == 'V' && (line[1] == 0 || line[1] == ' ')) {
        const char *a = line + 1;
        while (*a == ' ') {
            a++;
        }
        show(*a ? *a == 'g' : !s_show_gfx);
        emu_console_printf("showing %s\n", s_show_gfx ? "LG1's picture" : "the terminal on serial port 1");
        return true;
    }
    if (line[0] == 'K' && line[1] == ' ') {
        int code, down;
        if (sscanf(line + 2, "%i %d", &code, &down) == 2) {
            key_push(code & 0x7F, down != 0);
            return true;
        }
    }
    if (line[0] == 'M' && line[1] == ' ') {
        int dx, dy, b;
        if (sscanf(line + 2, "%d %d %d", &dx, &dy, &b) == 3) {
            hid_mouse(dx, dy, (uint8_t)b);
            return true;
        }
    }
    if (line[0] == 'J' && (line[1] == 0 || line[1] == ' ') && s_running && s_mach->cpu.jit) {
        if (line[1] == ' ') {
            s_mach->cpu.jit_on = atoi(line + 2) != 0;
        }
        char text[400];
        mips_jit_report(&s_mach->cpu, text, sizeof(text));
        emu_console_printf("translator: %s\n", text);
        mips_jit_why(&s_mach->cpu, text, sizeof(text));
        emu_console_printf("translator %s\n", text);
        mips_jit_groups(&s_mach->cpu, text, sizeof(text));
        emu_console_printf("translator: %s\n", text);
        dsp56k_jit_stats_t st;
        dsp56k_jit_stats(s_dsp, &st);
        emu_console_printf("the DSP's translator: %u blocks made, %u flushes, %llu runs of them, %llu instructions (%llu "
                           "by the core's code), %llu blocks gone on to from blocks, %llu SSI frames inside them\n",
                           (unsigned)st.translations, (unsigned)st.flushes, (unsigned long long)st.runs,
                           (unsigned long long)st.insns, (unsigned long long)st.helped, (unsigned long long)st.chained,
                           (unsigned long long)st.frames);
        const mips_wait_t *w = &s_mach->cpu.wait;
        emu_console_printf("wait loops: %llu skips, %llu countdowns passed (%llu turns); checks without a skip: moved "
                           "%llu, state %llu, no loop %llu, pass %llu, counts %llu, quiet %llu\n",
                           (unsigned long long)w->skips, (unsigned long long)w->countdowns,
                           (unsigned long long)w->turns, (unsigned long long)w->no[MIPS_WAIT_NO_MOVED],
                           (unsigned long long)w->no[MIPS_WAIT_NO_STATE], (unsigned long long)w->no[MIPS_WAIT_NO_FIND],
                           (unsigned long long)w->no[MIPS_WAIT_NO_PASS], (unsigned long long)w->no[MIPS_WAIT_NO_COUNTS],
                           (unsigned long long)w->no[MIPS_WAIT_NO_QUIET]);
        emu_console_printf("the DSP's handover: %llu runs posted to core 0; the CPU waited for one at the periodic "
                           "sync %llu times (%llu spins), at its accesses to the DSP %llu times (%llu spins)\n",
                           (unsigned long long)s_mach->hd.posts, (unsigned long long)s_mach->hd.joins[0],
                           (unsigned long long)s_mach->hd.spins[0], (unsigned long long)s_mach->hd.joins[1],
                           (unsigned long long)s_mach->hd.spins[1]);
#ifdef DSP56K_PATHSTAT
        {
            ps_dump();
        }
#endif
        return true;
    }
    if (line[0] == 'D' && (line[1] == 0 || line[1] == ' ')) {
        dsp_bench(line + 1);
        return true;
    }
#ifdef DSP56K_PATHSTAT
    if (!strcmp(line, "Q")) {
        if (s_running || xTaskCreatePinnedToCore(lat_task, "latency", 4096, NULL, 5, NULL, 1) != pdPASS) {
            emu_console_printf("Q: before Start only\n");
        }
        return true;
    }
#endif
    if (!strcmp(line, "Y")) {
        unsigned n = s_tty_pos < sizeof(s_tty_ring) ? s_tty_pos : (unsigned)sizeof(s_tty_ring);
        for (unsigned i = s_tty_pos - n; i != s_tty_pos; i++) {
            emu_console_printf("%c", s_tty_ring[i % sizeof(s_tty_ring)]);
        }
        emu_console_printf("\n");
        return true;
    }
    return false;
}

static const emu_machine_t machine = {
    .name = "SGI IRIS Indigo",
    .short_name = "SGI",
    .view_width = 800,                  /* 1024 x 768: 4:3 */
    .scale = EMU_SCALE_SMOOTH,
    .reserve_memory = reserve_memory,
    .storage = storage,
    .start = start,
    .reset = reset,
    .run_frame = run_frame,
    .screen_mode = screen_mode,
    .screen_signature = screen_signature,
    .render_line = render_line,
    .line_key = line_key,
    .hid_key = hid_key,
    .hid_mouse = hid_mouse,
    .touchpad = hid_mouse,
    .choices = choices,
    .choice_count = CHOICES,
    .choice_names = choice_names,
    .disks = &disks,
    .status = status,
    .console_info = console_info,
    .console_command = console_command,
    .typing = typing,
    .every_second = every_second,
    .audio_hz = SGI_AUDIO_HZ,
    .audio_enable = sgi_audio_enable,
    .audio_render = sgi_audio_render,
    .audio_pending = sgi_audio_pending,
};

void app_main(void)
{
    disks_sizes();
    emu_run(&machine);
}
