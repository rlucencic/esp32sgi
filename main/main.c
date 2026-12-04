/*
 * Silicon Graphics IRIS Indigo R3000 (IP12) on the M5Stack Tab5.
 *
 * The board side (tasks, LCD, touch, WiFi, Bluetooth, setup screen, web
 * page, console) is the shared runtime in ../esp32emu; the machine is
 * components/sgi (platform independent, also built by ../sdlsgi). This
 * file plugs it in: memory, settings, the boot PROM from its flash
 * partition, status.
 *
 * Phase 1 of TODO.md: the project, its settings and the boot PROM. The
 * MIPS CPU is phase 2: until then start() says so.
 */
#include <stdio.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_partition.h"
#include "emu/emu.h"
#include "settings.h"
#include "sgi.h"

static const char *TAG = "main";

/* ---- Memory: 16 MB at power-on, before the screen, WiFi and Bluetooth
 * fragment PSRAM (two banks of 8 MB) ---- */

static uint8_t *s_bank[2];

static void reserve_memory(void)
{
    settings_load();
    for (int i = 0; i < 2; i++) {
        s_bank[i] = heap_caps_malloc(8u << 20, MALLOC_CAP_SPIRAM);
    }
    ESP_LOGI(TAG, "RAM banks %s %s", s_bank[0] ? "ok" : "MISSING", s_bank[1] ? "ok" : "MISSING");
}

static void storage(bool sd_card)
{
    (void)sd_card;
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

/* ---- The machine ---- */

static bool start(void)
{
    const sgi_model_info_t *m = sgi_model_info(settings.model);
    static char msg[256];
    if (!s_bank[0] || !s_bank[1]) {
        emu_set_message("Not enough memory for the workstation: see the log.");
        return false;
    }
    s_prom_ok = load_prom(settings.model);
    if (!s_prom_ok) {
        emu_set_message("No IRIS Indigo boot PROM in the prom_ip12 partition: roms/README.md.");
        return false;
    }
    snprintf(msg, sizeof(msg), "%s, boot PROM %s. The MIPS CPU isn't emulated yet: phase 2 of TODO.md.", m->name,
             s_prom_known ? s_prom_known->banner : "(a dump not known)");
    emu_set_message(msg);
    return false;
}

static void reset(void)
{
}

static void run_frame(void)
{
}

/* LG1 (Entry) graphics: 1024 x 768 (its refresh not known yet: 60 Hz) */
static void screen_mode(emu_screen_t *mode)
{
    mode->width = 1024;
    mode->height = 768;
    mode->hz = 60;
}

static uint32_t screen_signature(void)
{
    return 0;
}

static void render_line(int y, uint16_t *dst)
{
    (void)y;
    memset(dst, 0, 1024 * sizeof(uint16_t));
}

/* ---- Setup screen choices: Model (the Indigo R3000), Memory ---- */

enum { CHOICE_MODEL, CHOICE_MEMORY, CHOICES };

static const char *const model_names[] = { "Indigo R3000", "" };
static const char *const default_names[] = { "-", "" };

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
};

/* ---- Status ---- */

static void status(emu_json_t *j, int section)
{
    if (section != EMU_STATUS_ROWS) {
        return;
    }
    const sgi_model_info_t *m = sgi_model_info(settings.model);
    char text[256];
    snprintf(text, sizeof(text), "%s (%s): %s, %u MB <span class=\"dim\">(not running yet: the MIPS CPU is "
             "phase 2)</span>", m->name, m->board, m->cpu, (unsigned)settings.ram_mb);
    emu_json_row(j, "System", text);
    snprintf(text, sizeof(text), "%s", !s_prom_ok ? "None in the prom_ip12 partition" :
             s_prom_known ? s_prom_known->banner : "A dump not in the table");
    emu_json_row(j, "Boot PROM", text);
}

static void console_info(char *buf, size_t len)
{
    snprintf(buf, len, "%s, %u MB, boot PROM %s", sgi_model_info(settings.model)->name, (unsigned)settings.ram_mb,
             !s_prom_ok ? "none" : s_prom_known ? "known" : "unknown");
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
    .choices = choices,
    .choice_count = CHOICES,
    .choice_names = choice_names,
    .status = status,
    .console_info = console_info,
};

void app_main(void)
{
    emu_run(&machine);
}
