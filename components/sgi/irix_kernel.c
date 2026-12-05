/*
 * /unix's memory counters (irix_kernel.h).
 */
#include <stdlib.h>
#include <string.h>
#include "irix_kernel.h"

#define BB          512                 /* EFS's basic block */
#define MAX_EXTENTS 2048                /* (a kernel of a few MB has tens) */

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint16_t be16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

/* The buffers, on the heap: the insert that looks for /unix runs on the
 * console's or the web server's task, whose stacks (4 and 6 KB) these
 * overflowed on the Tab5 with the SD card's FAT code under them
 * (2026-12-05: "Stack protection fault" in the console, a hung web server)
 */
typedef struct {
    uint8_t di[128];                    /* open_inode's */
    uint8_t iblk[BB];
    uint8_t dblk[BB];                   /* dir_lookup's */
    uint8_t vh[BB], sb[BB];             /* irix_kernel_find's */
    uint8_t hdr[20 + 56], h[96], e[32 * 16], sec[40];
} work_t;

typedef struct {
    const irix_disk_t *d;
    uint64_t base;                      /* the partition's first byte */
    uint32_t firstcg, cgfsize, cgisize;
    work_t *w;
} efs_t;

typedef struct {
    uint32_t bn, len, off;              /* in basic blocks */
} extent_t;

typedef struct {
    uint32_t size;
    int n;
    extent_t *ext;                      /* (malloc'd) */
} file_t;

static bool rd(const efs_t *fs, uint64_t bb, uint32_t at, void *buf, uint32_t len)
{
    return fs->d->read(fs->d->ctx, fs->base + bb * BB + at, buf, len);
}

static void extent_of(const uint8_t *p, extent_t *e)
{
    uint32_t w0 = be32(p), w1 = be32(p + 4);
    e->bn = w0 & 0xFFFFFF;
    e->len = w1 >> 24;
    e->off = w1 & 0xFFFFFF;
}

/* Inode n: its size and extents (direct, or indirect through extent blocks) */
static bool open_inode(const efs_t *fs, uint32_t n, file_t *f)
{
    uint32_t per = fs->cgisize * 4, cg = n / per, w = n % per;
    uint8_t *di = fs->w->di;
    if (!rd(fs, fs->firstcg + cg * fs->cgfsize + w / 4, (w % 4) * 128, di, 128)) {
        return false;
    }
    f->size = be32(di + 8);
    int count = (int16_t)be16(di + 28);
    if (count < 0 || count > MAX_EXTENTS || f->size > 64u << 20) {
        return false;
    }
    f->n = count;
    f->ext = malloc(sizeof(extent_t) * (size_t)(count ? count : 1));
    if (!f->ext) {
        return false;
    }
    extent_t direct[12];
    for (int i = 0; i < 12; i++) {
        extent_of(di + 32 + 8 * i, &direct[i]);
    }
    if (count <= 12) {
        memcpy(f->ext, direct, sizeof(extent_t) * (size_t)count);
        return true;
    }
    int got = 0, indirect = (int)direct[0].off;
    for (int i = 0; i < indirect && i < 12 && got < count; i++) {
        for (uint32_t b = 0; b < direct[i].len && got < count; b++) {
            uint8_t *blk = fs->w->iblk;
            if (!rd(fs, direct[i].bn + b, 0, blk, BB)) {
                free(f->ext);
                return false;
            }
            for (int k = 0; k < BB / 8 && got < count; k++) {
                extent_of(blk + 8 * k, &f->ext[got++]);
            }
        }
    }
    f->n = got;
    return got == count;
}

/* len bytes of the file at offset (holes read 0) */
static bool read_file(const efs_t *fs, const file_t *f, uint32_t offset, void *buf, uint32_t len)
{
    uint8_t *dst = buf;
    if ((uint64_t)offset + len > f->size) {
        return false;
    }
    memset(dst, 0, len);
    for (int i = 0; i < f->n; i++) {
        uint64_t s = (uint64_t)f->ext[i].off * BB, e = s + (uint64_t)f->ext[i].len * BB;
        uint64_t a = s > offset ? s : offset, b = e < (uint64_t)offset + len ? e : (uint64_t)offset + len;
        if (a < b && !rd(fs, f->ext[i].bn, (uint32_t)(a - s), dst + (a - offset), (uint32_t)(b - a))) {
            return false;
        }
    }
    return true;
}

/* A name in a directory: its inode, 0 if not there */
static uint32_t dir_lookup(const efs_t *fs, uint32_t dir, const char *name)
{
    file_t f;
    uint32_t found = 0;
    size_t nl = strlen(name);
    if (!open_inode(fs, dir, &f)) {
        return 0;
    }
    for (uint32_t at = 0; at + BB <= f.size && !found; at += BB) {
        uint8_t *blk = fs->w->dblk;
        if (!read_file(fs, &f, at, blk, BB) || be16(blk) != 0xBEEF) {
            continue;
        }
        for (int s = 0; s < blk[3] && 4 + s < BB; s++) {
            uint32_t o = (uint32_t)blk[4 + s] << 1;
            if (o && o + 5 < BB && blk[o + 4] == nl && o + 5 + nl <= BB && !memcmp(blk + o + 5, name, nl)) {
                found = be32(blk + o);
                break;
            }
        }
    }
    free(f.ext);
    return found;
}

static bool find(const irix_disk_t *d, irix_kernel_t *k, work_t *w)
{
    uint8_t *vh = w->vh;
    if (!d->read(d->ctx, 0, vh, BB) || be32(vh) != 0x0BE5A941u) {
        return false;
    }
    unsigned root = be16(vh + 4);
    if (root > 15 || be32(vh + 312 + 12 * root + 8) != 7) {     /* (the root partition: EFS) */
        return false;
    }
    efs_t fs = { .d = d, .base = (uint64_t)be32(vh + 312 + 12 * root + 4) * BB, .w = w };
    uint8_t *sb = w->sb;
    if (!rd(&fs, 1, 0, sb, BB) || (be32(sb + 28) != 0x072959u && be32(sb + 28) != 0x07295Au)) {
        return false;
    }
    fs.firstcg = be32(sb + 4);
    fs.cgfsize = be32(sb + 8);
    fs.cgisize = be16(sb + 12);
    if (!fs.cgfsize || !fs.cgisize) {
        return false;
    }
    uint32_t ino = dir_lookup(&fs, 2, "unix");
    file_t f;
    if (!ino || !open_inode(&fs, ino, &f)) {
        return false;
    }
    bool ok = false;
    uint8_t *ss = NULL;
    uint8_t *hdr = w->hdr, *h = w->h;
    /* the file header (0x0160: big-endian MIPS ECOFF), the a.out header (its
       entry at +16), the symbolic header */
    if (!read_file(&fs, &f, 0, hdr, sizeof(w->hdr)) || be16(hdr) != 0x0160 || be16(hdr + 16) < 56) {
        goto out;
    }
    uint32_t nscns = be16(hdr + 2), symptr = be32(hdr + 8), opthdr = be16(hdr + 16);
    k->start = be32(hdr + 20 + 16);
    if (!read_file(&fs, &f, symptr, h, sizeof(w->h)) || be16(h) != 0x7009) {
        goto out;
    }
    uint32_t iss_max = be32(h + 4 + 4 * 15), ss_off = be32(h + 4 + 4 * 16);
    uint32_t ext_max = be32(h + 4 + 4 * 21), ext_off = be32(h + 4 + 4 * 22);
    if (iss_max == 0 || iss_max > 1u << 20 || ext_max > 1u << 18 || !(ss = malloc(iss_max + 1)) ||
        !read_file(&fs, &f, ss_off, ss, iss_max)) {
        goto out;
    }
    ss[iss_max] = 0;
    for (uint32_t i = 0; i < ext_max; i += 32) {        /* EXTRs: flags, ifd, then the SYMR: iss, value, bits */
        uint8_t *e = w->e;
        uint32_t n = ext_max - i < 32 ? ext_max - i : 32;
        if (!read_file(&fs, &f, ext_off + i * 16, e, n * 16)) {
            goto out;
        }
        for (uint32_t j = 0; j < n; j++) {
            uint32_t iss = be32(e + 16 * j + 4), value = be32(e + 16 * j + 8);
            if (iss >= iss_max) {
                continue;
            }
            const char *name = (const char *)ss + iss;
            if (!strcmp(name, "physmem")) {
                k->physmem = value;
            } else if (!strcmp(name, "freemem")) {
                k->freemem = value;
            } else if (!strcmp(name, "maxmem")) {
                k->maxmem = value;
            }
        }
    }
    /* the first instructions at the entry, from the section that holds them */
    for (uint32_t i = 0; i < nscns && i < 32; i++) {
        uint8_t *s = w->sec;
        if (!read_file(&fs, &f, 20 + opthdr + 40 * i, s, sizeof(w->sec))) {
            goto out;
        }
        uint32_t vaddr = be32(s + 12), size = be32(s + 16), ptr = be32(s + 20);
        if (k->start >= vaddr && k->start + 16 <= vaddr + size && ptr) {
            ok = read_file(&fs, &f, ptr + (k->start - vaddr), k->text, 16);
            break;
        }
    }
    ok = ok && k->physmem && k->freemem && (k->physmem >> 29) == 4 && (k->freemem >> 29) == 4;
out:
    free(ss);
    free(f.ext);
    k->ok = ok;
    return ok;
}

bool irix_kernel_find(const irix_disk_t *d, irix_kernel_t *k)
{
    memset(k, 0, sizeof(*k));
    work_t *w = malloc(sizeof(*w));
    if (!w) {
        return false;
    }
    bool ok = find(d, k, w);
    free(w);
    k->ok = ok;
    return ok;
}
