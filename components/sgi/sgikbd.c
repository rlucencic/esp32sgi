/*
 * The IRIS Indigo's keyboard and mouse (sgikbd.h), from IRIX 5.3's
 * keyboard(7) and mouse(7).
 */
#include <string.h>
#include "sgikbd.h"

#define REPEAT_DELAY_US     650000u     /* keyboard(7): "after 0.65 seconds" */
#define REPEAT_EVERY_US     35714u      /* "28 times per second" */
#define SHORT_BEEP_US       200000u     /* "0.2 second" */
#define LONG_BEEP_US        1000000u    /* "1 second" */

/* Keys keyboard(7) marks "!!": no auto-repeat (BREAK, SETUP, the shifts and
 * controls, CAPS LOCK, ESC, TAB, NO SCROLL, PAD ENTER, the Alts, PRINT
 * SCREEN to NUM LOCK)
 */
static bool repeats(int code)
{
    switch (code) {
    case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 8: case 12: case 81: case 83: case 84: case 85:
        return false;
    default:
        return !(code >= 98 && code <= 106);
    }
}

static void put(sgikbd_t *k, uint8_t b)
{
    if (k->head - k->tail < SGIKBD_QUEUE) {
        k->q[k->head++ % SGIKBD_QUEUE] = b;
    }
}

void sgikbd_init(sgikbd_t *k, uint8_t dip)
{
    memset(k, 0, sizeof(*k));
    k->dip = dip;
    k->click = true;
    k->repeat_key = -1;
    k->repeat_at = UINT64_MAX;
}

static void beep(sgikbd_t *k, uint64_t now, uint32_t us)
{
    k->beeps++;
    if (now + us > k->beep_until) {
        k->beep_until = now + us;
    }
}

void sgikbd_control(sgikbd_t *k, uint8_t b, uint64_t now)
{
    if (!(b & 1)) {                                     /* control A */
        if (b & 0x02) {
            beep(k, now, SHORT_BEEP_US);
        }
        if (b & 0x04) {
            beep(k, now, LONG_BEEP_US);
        }
        k->click = !(b & 0x08);
        if (b & 0x10) {                                 /* the configuration: 110, the DIP switch */
            put(k, SGIKBD_CONFIG);
            put(k, k->dip);
        }
        k->lights = (uint8_t)((k->lights & ~0x03) | ((b >> 5) & 0x03));
        k->autorepeat = (b & 0x80) != 0;
        if (!k->autorepeat) {
            k->repeat_key = -1;
            k->repeat_at = UINT64_MAX;
        }
    } else {                                            /* control B */
        uint8_t l = (uint8_t)((k->lights & 0x03) | (b & 0x7C));   /* bits 2-6: ds3-ds7 */
        if (b & 0x02) {
            l ^= 0x03;                                  /* "complement ds1 and ds2" */
        }
        k->lights = l;
    }
}

bool sgikbd_held(const sgikbd_t *k, int code)
{
    return code >= 0 && code < SGIKBD_KEYS && (k->down[code >> 3] & (1u << (code & 7)));
}

void sgikbd_key(sgikbd_t *k, int code, bool down, uint64_t now)
{
    if (code < 0 || code >= SGIKBD_KEYS || sgikbd_held(k, code) == down) {
        return;                                         /* (no transition: nothing to send) */
    }
    if (down) {
        k->down[code >> 3] |= (uint8_t)(1u << (code & 7));
    } else {
        k->down[code >> 3] &= (uint8_t)~(1u << (code & 7));
    }
    put(k, (uint8_t)(code | (down ? 0 : SGIKBD_UP)));
    if (down && k->click) {
        k->clicks++;
    }
    if (down && k->autorepeat && repeats(code)) {       /* the last key pressed repeats */
        k->repeat_key = code;
        k->repeat_at = now + REPEAT_DELAY_US;
    } else if (!down && code == k->repeat_key) {
        k->repeat_key = -1;
        k->repeat_at = UINT64_MAX;
    }
}

void sgikbd_sync(sgikbd_t *k, uint64_t now)
{
    while (k->repeat_key >= 0 && k->repeat_at <= now) {
        if (k->head - k->tail < SGIKBD_QUEUE / 2) {     /* (a host that doesn't read: no pile-up) */
            put(k, (uint8_t)k->repeat_key);
        }
        k->repeat_at += REPEAT_EVERY_US;
    }
}

uint64_t sgikbd_next_event(const sgikbd_t *k)
{
    return k->repeat_key >= 0 ? k->repeat_at : UINT64_MAX;
}

bool sgikbd_pop(sgikbd_t *k, uint8_t *b)
{
    if (k->head == k->tail) {
        return false;
    }
    *b = k->q[k->tail++ % SGIKBD_QUEUE];
    return true;
}

/* HID usages 0x04-0x67 and 0xE0-0xE7 to keyboard(7)'s codes */
static const int8_t s_hid[0x68] = {
    [0x04] = 10, [0x05] = 35, [0x06] = 27, [0x07] = 17, [0x08] = 16, [0x09] = 18, [0x0A] = 25, [0x0B] = 26,
    [0x0C] = 39, [0x0D] = 33, [0x0E] = 34, [0x0F] = 41, [0x10] = 43, [0x11] = 36, [0x12] = 40, [0x13] = 47,
    [0x14] = 9, [0x15] = 23, [0x16] = 11, [0x17] = 24, [0x18] = 32, [0x19] = 28, [0x1A] = 15, [0x1B] = 20,
    [0x1C] = 31, [0x1D] = 19,                                           /* a-z */
    [0x1E] = 7, [0x1F] = 13, [0x20] = 14, [0x21] = 21, [0x22] = 22, [0x23] = 29, [0x24] = 30, [0x25] = 37,
    [0x26] = 38, [0x27] = 45,                                           /* 1-9, 0 */
    [0x28] = 50, [0x29] = 6, [0x2A] = 60, [0x2B] = 8, [0x2C] = 82,      /* Return, Esc, Backspace, Tab, Space */
    [0x2D] = 46, [0x2E] = 53, [0x2F] = 48, [0x30] = 55, [0x31] = 56,    /* - = [ ] \ */
    [0x32] = 56,                                                        /* (non-US #: the same place) */
    [0x33] = 42, [0x34] = 49, [0x35] = 54, [0x36] = 44, [0x37] = 51, [0x38] = 52,   /* ; ' ` , . / */
    [0x39] = 3,                                                         /* Caps Lock */
    [0x3A] = 86, [0x3B] = 87, [0x3C] = 88, [0x3D] = 89, [0x3E] = 90, [0x3F] = 91, [0x40] = 92, [0x41] = 93,
    [0x42] = 94, [0x43] = 95, [0x44] = 96, [0x45] = 97,                 /* F1-F12 */
    [0x46] = 98, [0x47] = 99, [0x48] = 100,                             /* Print Screen, Scroll Lock, Pause */
    [0x49] = 101, [0x4A] = 102, [0x4B] = 103, [0x4C] = 61, [0x4D] = 104, [0x4E] = 105,  /* Insert ... Page Down */
    [0x4F] = 79, [0x50] = 72, [0x51] = 73, [0x52] = 80,                 /* the arrows */
    [0x53] = 106, [0x54] = 107, [0x55] = 108, [0x56] = 75, [0x57] = 109, [0x58] = 81,   /* Num Lock, pad / * - + Enter */
    [0x59] = 57, [0x5A] = 63, [0x5B] = 64, [0x5C] = 62, [0x5D] = 68, [0x5E] = 69, [0x5F] = 66, [0x60] = 67,
    [0x61] = 74, [0x62] = 58, [0x63] = 65,                              /* pad 1-9, 0, . */
    [0x64] = 111,                                                       /* the 102nd key: "GERlessThan" */
};

int sgikbd_from_hid(uint8_t usage)
{
    static const int8_t mods[8] = { 2, 5, 83, -1, 85, 4, 84, -1 };     /* Ctrl, Shift, Alt; no GUI keys */
    if (usage >= 0xE0 && usage <= 0xE7) {
        return mods[usage - 0xE0];
    }
    if (usage < 0x04 || usage >= sizeof(s_hid)) {
        return -1;
    }
    return s_hid[usage] ? s_hid[usage] : -1;
}

int sgikbd_from_ascii(int ch, bool *shift)
{
    /* the US layout's legends, unshifted and shifted, by HID usage from 0x04 */
    static const char plain[] = "abcdefghijklmnopqrstuvwxyz1234567890\r\x1b\b\t -=[]\\\001;'`,./";
    static const char shifted[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\r\x1b\b\t _+{}|\001:\"~<>?";
    const char *p = ch > 1 ? strchr(plain, ch) : NULL;
    *shift = false;
    if (!p && ch > 1 && (p = strchr(shifted, ch)) != NULL) {
        *shift = true;
        return sgikbd_from_hid((uint8_t)(0x04 + (p - shifted)));
    }
    return p ? sgikbd_from_hid((uint8_t)(0x04 + (p - plain))) : -1;
}

/* ---- The mouse ---- */

void sgims_init(sgims_t *m)
{
    memset(m, 0, sizeof(*m));
}

void sgims_move(sgims_t *m, int dx, int dy, uint8_t buttons)
{
    m->dx += dx;
    m->dy -= dy;                                        /* (positive up) */
    m->buttons = buttons & 7;
    m->changed = m->changed || dx || dy || m->buttons != m->sent;
}

/* A move's byte, at most 120 left or down: -121 to -128 are 0x80-0x87, the
 * block's first byte, on which IRIX's X server finds a block's start again:
 * a move of -127 (0x81) lost the block and the moves after it (ours, seen
 * 2026-12-07 under sgi_host's SGI_MOUSE) */
static int8_t take(int *v)
{
    int d = *v < -120 ? -120 : *v > 127 ? 127 : *v;
    *v -= d;
    return (int8_t)d;
}

bool sgims_block(sgims_t *m, uint8_t out[5])
{
    if (!m->changed) {
        return false;
    }
    uint8_t b = m->buttons;                             /* 10000LMR, 0 pressed */
    out[0] = (uint8_t)(0x80 | ((b & 1) ? 0 : 4) | ((b & 4) ? 0 : 2) | ((b & 2) ? 0 : 1));
    out[1] = (uint8_t)take(&m->dx);
    out[2] = (uint8_t)take(&m->dy);
    out[3] = (uint8_t)take(&m->dx);
    out[4] = (uint8_t)take(&m->dy);
    m->sent = b;
    m->changed = m->dx || m->dy;
    return true;
}

void sgikbd_voice(sgikbd_voice_t *v, uint32_t clicks, int beep, int16_t *buf, int n, int channels, int rate)
{
    if (clicks != v->clicks) {
        v->click_left = rate / 500;                     /* (2 ms; clicks closer together run as one) */
        v->clicks = clicks;
    }
    uint32_t step = (uint32_t)(((uint64_t)SGIKBD_BEEP_HZ << 16) / (uint32_t)rate);
    for (int i = 0; i < n; i++) {
        if (i >= beep && v->click_left <= 0) {
            break;                                      /* (the beep over, no click left: nothing more) */
        }
        int d = (v->phase & 0x8000) ? -SGIKBD_BEEP_LEVEL : SGIKBD_BEEP_LEVEL;
        for (int c = 0; c < channels; c++) {
            int s = buf[i * channels + c] + d;
            buf[i * channels + c] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        v->phase += step;
        v->click_left--;
    }
}

int sgikbd_beep_left(const sgikbd_t *k, uint64_t t0, int n, int rate)
{
    if (k->beep_until <= t0) {
        return 0;
    }
    uint64_t d = k->beep_until - t0;                    /* (samples i with t0 + i * 10^6 / rate < beep_until) */
    if (d > (uint64_t)(n + 1) * 1000000u / (uint32_t)rate + 1) {
        return n;
    }
    uint64_t left = (d * (uint32_t)rate + 999999u) / 1000000u;
    return left < (uint64_t)n ? (int)left : n;
}

void sgikbd_sound(const sgikbd_t *k, sgikbd_voice_t *v, int16_t *buf, int n, int rate, uint64_t t0)
{
    sgikbd_voice(v, k->clicks, sgikbd_beep_left(k, t0, n, rate), buf, n, 1, rate);
}
