#pragma once

/*
 * The IRIS Indigo's keyboard and mouse as the host's serial lines see them
 * (no machine here): SGI's keyboard(7) and mouse(7) manual pages (IRIX
 * 5.3's, on its disk) are the specification, NetBSD's sgimips zs_kbd.c and
 * zs_ms.c agree.
 *
 * The keyboard (a Key Tronic design, an 8031 with its own ROM; MAME's
 * notes): 600 baud, 8 data bits, odd parity; one byte a key transition, the
 * key's code (0-109) with bit 7 set for a release. Control bytes from the
 * host: bit 0 clear, control A (1 short beep, 2 long beep, 3 click disable,
 * 4 return the configuration, 5 NUM LOCK's light (ds1), 6 CAPS LOCK's (ds2),
 * 7 enable auto-repeat); bit 0 set, control B (1 complement ds1 and ds2, 2
 * ds3 SCROLL LOCK, 3-6 ds4-ds7, the lights L1-L4). The configuration
 * request answers 110 and the DIP switch's byte. Auto-repeat: after 0.65 s,
 * 28 a second, for the keys keyboard(7) doesn't mark "!!"; the host does the
 * rest (shift, caps, num lock).
 *
 * The mouse: 4800 baud, 8N1, a five-byte block on any change: a sync byte
 * 10000LMR (0 pressed), then X1, Y1, X2, Y2, signed, positive right and up;
 * the motion is X1 + X2, Y1 + Y2.
 *
 * Time: microseconds, the machine's.
 */
#include <stdbool.h>
#include <stdint.h>

#define SGIKBD_CONFIG       110     /* the first byte of the configuration answer */
#define SGIKBD_UP           0x80    /* a release */
#define SGIKBD_KEYS         128
#define SGIKBD_QUEUE        64

typedef struct {
    uint8_t dip;                    /* the DIP switch's byte (the layout: 0, US) */
    bool click;                     /* key click (on at power-up) */
    bool autorepeat;
    uint8_t lights;                 /* ds1-ds7 in bits 0-6: NUM, CAPS, SCROLL, L1-L4 */
    uint32_t beeps;                 /* short and long beeps asked for (the host may sound them) */
    uint64_t beep_until;            /* the last beep's end */
    uint32_t clicks;                /* keys pressed while clicks were on (the host sounds them) */
    uint8_t down[SGIKBD_KEYS / 8];  /* keys held */
    int repeat_key;                 /* the key repeating (-1: none) and its next repeat */
    uint64_t repeat_at;
    uint8_t q[SGIKBD_QUEUE];        /* bytes for the host, in order */
    unsigned head, tail;
} sgikbd_t;

/* The keyboard's beeper for a host with sound: sgikbd_sound() adds into n
 * samples at `rate`, the first at `t0` (microseconds, the machine's time
 * sgikbd_control() was given), a square wave while a beep lasts and a 2 ms
 * burst of it for each click since the last call. Its pitch isn't
 * documented (keyboard(7) gives only the beeps' lengths): ~2 kHz, ours. A
 * voice per host, zeroed at start */
typedef struct {
    uint32_t phase;                 /* the square wave's, 1/65536 of a period */
    uint32_t clicks;                /* the keyboard's clicks sounded */
    int click_left;                 /* samples of the click under way */
} sgikbd_voice_t;
#define SGIKBD_BEEP_HZ      2000
#define SGIKBD_BEEP_LEVEL   6000    /* the square wave's amplitude (of 32767) */
void sgikbd_sound(const sgikbd_t *k, sgikbd_voice_t *v, int16_t *buf, int n, int rate, uint64_t t0);
/* The same in two steps, for a host that sounds the beeper apart from the
 * machine's time (the Tab5's speaker, its sound 300 ms behind):
 * sgikbd_beep_left() how many of n samples from t0 the beep still sounds,
 * sgikbd_voice() adds them, and a click when `clicks` (the keyboard's count)
 * moved, into n frames of `channels` interleaved samples */
int sgikbd_beep_left(const sgikbd_t *k, uint64_t t0, int n, int rate);
void sgikbd_voice(sgikbd_voice_t *v, uint32_t clicks, int beep, int16_t *buf, int n, int channels, int rate);

void sgikbd_init(sgikbd_t *k, uint8_t dip);
/* A byte from the host */
void sgikbd_control(sgikbd_t *k, uint8_t byte, uint64_t now);
/* A key pressed or released (its code, 0-127) */
void sgikbd_key(sgikbd_t *k, int code, bool down, uint64_t now);
/* Time moves on: auto-repeat */
void sgikbd_sync(sgikbd_t *k, uint64_t now);
/* When auto-repeat sends next (UINT64_MAX: never) */
uint64_t sgikbd_next_event(const sgikbd_t *k);
/* The next byte for the host; false if none */
bool sgikbd_pop(sgikbd_t *k, uint8_t *byte);
bool sgikbd_held(const sgikbd_t *k, int code);
/* A HID keyboard usage (page 7; modifiers 0xE0-0xE7) as the key code on
 * SGI's keyboard at the same place (US layout); -1 if it has none
 */
int sgikbd_from_hid(uint8_t usage);
/* A character as the key that types it on the US layout (its code), with
 * shift or not (\r Return, \b Backspace, \t Tab, \x1b Escape); -1 if
 * none does
 */
int sgikbd_from_ascii(int ch, bool *shift);

typedef struct {
    int dx, dy;                     /* motion not sent yet (right and up positive) */
    uint8_t buttons;                /* held: 1 left, 2 right, 4 middle (the runtimes') */
    uint8_t sent;                   /* the buttons the last block told */
    bool changed;
} sgims_t;

void sgims_init(sgims_t *m);
/* The host's mouse: dx right, dy down, as the runtimes give it */
void sgims_move(sgims_t *m, int dx, int dy, uint8_t buttons);
/* The next five-byte block, if anything changed; false if nothing did */
bool sgims_block(sgims_t *m, uint8_t out[5]);
