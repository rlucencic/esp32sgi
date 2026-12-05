/*
 * The 93CS56 serial EEPROM (eeprom93cs56.h), from ST's ST93CS56 data sheet:
 * Table 6's instructions, the READ/WRITE/PAWRITE/WRALL sequences (figures
 * 6-8), the ready/busy status on Q, the protect register.
 */
#include "eeprom93cs56.h"

enum { IDLE, COMMAND, READING, WRITING, DONE };

void eeprom93cs56_init(eeprom93cs56_t *e, uint16_t words[128], uint64_t write_time)
{
    *e = (eeprom93cs56_t){ .words = words, .write_time = write_time, .q = true, .protect = 0xFF,
                           .protect_flag = true, .w = true };
}

static inline bool protected_word(const eeprom93cs56_t *e, unsigned a)
{
    return !e->protect_flag && a >= (e->protect & 0x7Fu);
}

static void program(eeprom93cs56_t *e, unsigned a, uint16_t v)
{
    e->words[a & 0x7F] = v;
    e->changed = true;
}

/* S falls: a write instruction whose bits are all in starts its cycle */
static void finish(eeprom93cs56_t *e, uint64_t now)
{
    bool started = false;
    bool allowed = e->wen && e->w;
    if (e->state == WRITING && e->pre_at_start) {
        /* (protect register writes: executed in the command state) */
    } else if (e->state == WRITING && allowed) {
        switch (e->op) {
        case 1:                                         /* WRITE */
            if (e->page_n >= 1 && !protected_word(e, e->addr)) {
                program(e, e->addr, e->page[0]);
                started = true;
            }
            break;
        case 3: {                                       /* PAWRITE: A1-A0 count, A6-A2 kept */
            bool ok = e->page_n >= 1;
            for (int i = 0; i < e->page_n; i++) {
                ok &= !protected_word(e, (e->addr & 0x7Cu) | ((e->addr + (unsigned)i) & 3u));
            }
            if (ok) {
                for (int i = 0; i < e->page_n; i++) {
                    program(e, (e->addr & 0x7Cu) | ((e->addr + (unsigned)i) & 3u), e->page[i]);
                }
                started = true;
            }
            break;
        }
        case 0:                                         /* WRALL: only with the protect register cleared */
            if (e->page_n >= 1 && e->protect_flag) {
                for (unsigned a = 0; a < 128; a++) {
                    program(e, a, e->page[0]);
                }
                started = true;
            }
            break;
        }
    } else if (e->state == DONE && e->op == 0xFF) {
        started = true;                                 /* (a protect register write: its cycle) */
    }
    if (started) {
        e->busy_until = now + e->write_time;
    }
    e->state = IDLE;
    e->q_driven = false;
}

/* The ten bits after the start bit are in */
static void command(eeprom93cs56_t *e)
{
    e->op = (uint8_t)(e->shift >> 8 & 3);
    e->addr = (uint8_t)e->shift;
    bool was_pren = e->pren;
    e->pren = false;
    e->page_n = 0;
    e->nbits = 0;
    e->shift = 0;
    if (!e->pre_at_start) {
        switch (e->op) {
        case 2:                                         /* READ: a dummy 0, then the words */
            e->state = READING;
            e->out = e->words[e->addr & 0x7F];
            e->out_bits = 16;
            e->q_driven = true;
            e->q = false;
            return;
        case 0:
            switch (e->addr >> 6) {
            case 3: e->wen = true; e->state = DONE; return;     /* WEN */
            case 0: e->wen = false; e->state = DONE; return;    /* WDS */
            case 1: e->state = WRITING; return;                 /* WRALL */
            default: e->state = DONE; return;                   /* (not an instruction of this part) */
            }
        default:                                        /* WRITE, PAWRITE: the data follows */
            e->state = WRITING;
            return;
        }
    }
    bool allowed = e->wen && e->w && !e->otp;
    e->state = DONE;
    switch (e->op) {
    case 2:                                             /* PRREAD: the register's 8 bits, then the flag */
        e->state = READING;
        e->out = (uint16_t)(e->protect << 8 | (e->protect_flag ? 0x80 : 0));
        e->out_bits = 9;
        e->q_driven = true;
        e->q = false;
        return;
    case 0:
        if ((e->addr >> 6) == 3) {                      /* PREN */
            e->pren = e->wen && e->w;
        } else if (e->addr == 0 && was_pren && allowed) {   /* PRDS: the register fixed for good */
            e->otp = true;
            e->op = 0xFF;
        }
        return;
    case 1:                                             /* PRWRITE */
        if (was_pren && allowed) {
            e->protect = e->addr;
            e->protect_flag = false;
            e->op = 0xFF;
        }
        return;
    default:                                            /* PRCLEAR (address all ones) */
        if (was_pren && allowed && e->addr == 0xFF) {
            e->protect = 0xFF;
            e->protect_flag = true;
            e->op = 0xFF;
        }
        return;
    }
}

static void clock(eeprom93cs56_t *e, uint64_t now)
{
    if (now < e->busy_until) {
        return;                                         /* busy: the bus ignored */
    }
    switch (e->state) {
    case IDLE:
        if (e->d) {                                     /* the start bit */
            e->state = COMMAND;
            e->pre_at_start = e->pre;
            e->shift = 0;
            e->nbits = 0;
            e->q_driven = false;
        }
        break;
    case COMMAND:
        e->shift = e->shift << 1 | e->d;
        if (++e->nbits == 10) {
            command(e);
        }
        break;
    case READING:                                       /* the next bit out (words go on while S is high) */
        if (e->out_bits == 0) {
            if (e->pre_at_start) {
                e->q_driven = false;
                e->state = DONE;
                break;
            }
            e->addr = (uint8_t)((e->addr + 1) & 0x7F);
            e->out = e->words[e->addr];
            e->out_bits = 16;
        }
        e->q = (e->out >> 15) & 1;
        e->out = (uint16_t)(e->out << 1);
        e->out_bits--;
        break;
    case WRITING:
        if (e->page_n < 4) {
            e->shift = e->shift << 1 | e->d;
            if (++e->nbits == 16) {
                e->page[e->page_n++] = (uint16_t)e->shift;
                e->nbits = 0;
                e->shift = 0;
            }
        }
        break;
    default:
        break;
    }
}

void eeprom93cs56_pins(eeprom93cs56_t *e, bool s, bool c, bool d, bool pre, bool w, uint64_t now)
{
    bool s_rise = s && !e->s, s_fall = !s && e->s, c_rise = c && !e->c;
    e->d = d;
    e->pre = pre;
    e->w = w;
    if (s_fall) {
        finish(e, now);
    }
    if (s_rise) {
        e->state = IDLE;
        e->q_driven = false;
    }
    e->s = s;
    e->c = c;
    if (s && c_rise) {
        clock(e, now);
    }
}

bool eeprom93cs56_q(eeprom93cs56_t *e, uint64_t now)
{
    if (!e->s) {
        return true;                                    /* not driven (a pull-up assumed) */
    }
    if (now < e->busy_until) {
        return false;                                   /* busy */
    }
    if (e->q_driven) {
        return e->q;
    }
    return true;                                        /* ready, or not driven */
}
