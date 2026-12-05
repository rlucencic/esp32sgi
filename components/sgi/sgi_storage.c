/*
 * The Indigo's drives on image files (sgi_storage.h).
 */
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "diskspace.h"
#include "irix_kernel.h"
#include "sgi_storage.h"

typedef struct {
    scsi_target_t t;
    int fd;
    bool wp;
    uint64_t bytes;
    char path[256];
    /* free space: counted at insert and a second after the writes stop */
    volatile bool space_known;
    volatile uint64_t space_free, space_size;
    uint32_t space_writes;
    bool space_waiting;
} slot_t;

/* The drives' state (~10 KB, touched only by SCSI transfers): on the board
 * in PSRAM the glue gives (sgi_storage_place()): as static data it took
 * internal RAM, and with that short the presenter drew through PSRAM and
 * the machine ran at 3% (2026-12-05); host builds keep a static copy
 */
#ifdef ESP_PLATFORM
static slot_t *s_slot;
#else
static slot_t s_slot_mem[SGI_STORAGE_DRIVES];
static slot_t *s_slot = s_slot_mem;
#endif

size_t sgi_storage_state_bytes(void)
{
    return sizeof(slot_t) * SGI_STORAGE_DRIVES;
}

void sgi_storage_place(void *state)
{
    if (state) {
        memset(state, 0, sgi_storage_state_bytes());
        s_slot = state;
    }
}
static irix_kernel_t s_kernel;                          /* Disk 1's /unix */
static volatile bool s_kernel_stale;                    /* the running kernel isn't it: look again */
static uint8_t *s_bounce;
static size_t s_bounce_bytes;

static const int s_ids[SGI_STORAGE_DRIVES] = { SGI_ID_DISK1, SGI_ID_DISK2, SGI_ID_CDROM, SGI_ID_FLOPPY };
static const sgi_drive_kind_t s_kinds[SGI_STORAGE_DRIVES] = {
    SGI_DRIVE_DISK, SGI_DRIVE_DISK, SGI_DRIVE_CDROM, SGI_DRIVE_FLOPPY,
};
static const char *const s_names[SGI_STORAGE_DRIVES] = { "Disk 1", "Disk 2", "CD-ROM", "Floppy" };

const sgi_blank_size_t sgi_blank_sizes[] = {
    { 2059139ull * 512, "1.05 GB disk (Seagate ST11200N)" },
    { 823608ull * 512, "426 MB disk (Seagate ST1480N)" },
    { 1474560, "1.44 MB floppy" },
    { 737280, "720 KB floppy" },
};
const int sgi_blank_size_count = sizeof(sgi_blank_sizes) / sizeof(sgi_blank_sizes[0]);

/* Offsets past what the platform's off_t holds (the ESP-IDF's: 32 bits) */
static bool offset_ok(uint64_t end)
{
    return sizeof(off_t) >= 8 || end <= 0x7FFFFFFFull;
}

static bool image_read(void *ctx, uint64_t offset, void *buf, uint32_t bytes)
{
    slot_t *s = ctx;
    if (!offset_ok(offset + bytes) || lseek(s->fd, (off_t)offset, SEEK_SET) < 0) {
        return false;
    }
    uint8_t *dst = buf;
    while (bytes) {
        uint32_t n = s_bounce && bytes > s_bounce_bytes ? (uint32_t)s_bounce_bytes : bytes;
        uint8_t *to = s_bounce ? s_bounce : dst;
        if (read(s->fd, to, n) != (ssize_t)n) {
            return false;
        }
        if (s_bounce) {
            memcpy(dst, s_bounce, n);
        }
        dst += n;
        bytes -= n;
    }
    return true;
}

static bool image_write(void *ctx, uint64_t offset, const void *buf, uint32_t bytes)
{
    slot_t *s = ctx;
    if (s->wp || !offset_ok(offset + bytes) || lseek(s->fd, (off_t)offset, SEEK_SET) < 0) {
        return false;
    }
    const uint8_t *src = buf;
    while (bytes) {
        uint32_t n = s_bounce && bytes > s_bounce_bytes ? (uint32_t)s_bounce_bytes : bytes;
        const uint8_t *from = src;
        if (s_bounce) {
            memcpy(s_bounce, src, n);
            from = s_bounce;
        }
        if (write(s->fd, from, n) != (ssize_t)n) {
            return false;
        }
        src += n;
        bytes -= n;
    }
    return true;
}

static bool space_read(void *ctx, uint64_t offset, void *buf, uint32_t len)
{
    return image_read(ctx, offset, buf, len);
}

/* The free space as the image's filesystems count it */
static void space_count(int drive)
{
    slot_t *s = &s_slot[drive];
    s->space_writes = s->t.writes;
    s->space_waiting = false;
    s->space_known = false;
    if (s->fd < 0) {
        return;
    }
    const diskspace_disk_t d = { .read = space_read, .ctx = s, .size = s->bytes };
    diskspace_t out;
    bool ok = s_kinds[drive] == SGI_DRIVE_FLOPPY ? diskspace_fat_disk(&d, &out) : diskspace_sgi_disk(&d, &out);
    if (ok) {
        s->space_free = out.free;
        s->space_size = out.size;
        s->space_known = true;
    }
}

/* Disk 1's /unix and its memory counters */
static void kernel_find(void)
{
    irix_kernel_t k;
    slot_t *s = &s_slot[SGI_DRIVE_DISK1];
    const irix_disk_t d = { .read = space_read, .ctx = s };
    s_kernel.ok = false;
    if (s->fd >= 0 && irix_kernel_find(&d, &k)) {
        k.ok = false;
        s_kernel = k;
        s_kernel.ok = true;
    }
    s_kernel_stale = false;
}

/* A removable drive is on the bus with or without a medium */
static void attach_empty(int drive)
{
    slot_t *s = &s_slot[drive];
    scsi_init(&s->t);
    if (s_kinds[drive] != SGI_DRIVE_DISK) {
        scsi_drive_t d;
        sgi_drive_for(s_kinds[drive], 0, &d);
        scsi_attach(&s->t, &d);
    }
}

void sgi_storage_init(uint8_t *bounce, size_t bounce_bytes)
{
    if (!s_slot) {                                      /* (not placed: the heap's) */
        s_slot = calloc(SGI_STORAGE_DRIVES, sizeof(slot_t));
        if (!s_slot) {
            return;
        }
    }
    s_bounce = bounce;
    s_bounce_bytes = bounce ? bounce_bytes : 0;
    for (int i = 0; i < SGI_STORAGE_DRIVES; i++) {
        s_slot[i].fd = -1;
        s_slot[i].path[0] = 0;
        attach_empty(i);
    }
}

void sgi_storage_bus(scsi_target_t *bus[8])
{
    for (int id = 0; id < 8; id++) {
        bus[id] = NULL;
    }
    for (int i = 0; i < SGI_STORAGE_DRIVES; i++) {
        bus[s_ids[i]] = &s_slot[i].t;
    }
}

int sgi_storage_id(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES ? s_ids[drive] : -1;
}

const char *sgi_storage_drive_name(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES ? s_names[drive] : "";
}

sgi_drive_kind_t sgi_storage_kind(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES ? s_kinds[drive] : SGI_DRIVE_NONE;
}

void sgi_storage_eject(int drive)
{
    if (drive < 0 || drive >= SGI_STORAGE_DRIVES) {
        return;
    }
    slot_t *s = &s_slot[drive];
    if (s->fd >= 0) {
        close(s->fd);
    }
    s->fd = -1;
    s->path[0] = 0;
    s->bytes = 0;
    s->space_known = false;
    if (drive == SGI_DRIVE_DISK1) {
        s_kernel.ok = false;
    }
    if (s_kinds[drive] == SGI_DRIVE_DISK) {
        scsi_init(&s->t);                               /* (off the bus) */
    } else {
        scsi_medium(&s->t, NULL, 0, false);             /* (UNIT ATTENTION: the medium went) */
    }
}

bool sgi_storage_insert(int drive, const char *path)
{
    if (drive < 0 || drive >= SGI_STORAGE_DRIVES || !path) {
        return false;
    }
    sgi_storage_eject(drive);
    slot_t *s = &s_slot[drive];
    bool wp = s_kinds[drive] == SGI_DRIVE_CDROM;
    int fd = wp ? -1 : open(path, O_RDWR);
    if (fd < 0) {
        fd = open(path, O_RDONLY);
        wp = true;
    }
    if (fd < 0) {
        return false;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0 || !offset_ok((uint64_t)st.st_size) ||
        (s_kinds[drive] == SGI_DRIVE_FLOPPY && st.st_size != 737280 && st.st_size != 1474560)) {
        close(fd);
        return false;
    }
    s->fd = fd;
    s->wp = wp;
    s->bytes = (uint64_t)st.st_size;
    snprintf(s->path, sizeof(s->path), "%s", path);
    if (s_kinds[drive] == SGI_DRIVE_DISK) {
        scsi_drive_t d;
        sgi_drive_for(SGI_DRIVE_DISK, s->bytes, &d);
        scsi_attach(&s->t, &d);
    }
    const scsi_io_t io = { .read = image_read, .write = image_write, .ctx = s };
    scsi_medium(&s->t, &io, s->bytes, wp);
    space_count(drive);                                 /* (the emulation is paused while drives change) */
    if (drive == SGI_DRIVE_DISK1) {
        kernel_find();
    }
    return true;
}

const scsi_target_t *sgi_storage_target(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES ? &s_slot[drive].t : NULL;
}

uint64_t sgi_storage_space(int drive, uint64_t *free_bytes)
{
    if (drive < 0 || drive >= SGI_STORAGE_DRIVES || !s_slot[drive].space_known) {
        *free_bytes = 0;
        return 0;
    }
    *free_bytes = s_slot[drive].space_free;
    uint64_t size = s_slot[drive].space_size;
    return s_slot[drive].space_known ? size : 0;
}

void sgi_storage_poll(uint64_t now_us)
{
    static uint64_t last, last_kernel;
    if (now_us - last < 1000000) {
        return;
    }
    last = now_us;
    for (int d = 0; d < SGI_STORAGE_DRIVES; d++) {
        slot_t *s = &s_slot[d];
        if (s->fd < 0) {
            continue;
        }
        if (s->t.writes != s->space_writes) {
            s->space_writes = s->t.writes;
            s->space_waiting = true;                    /* (counted the second after the writes stop) */
        } else if (s->space_waiting) {
            space_count(d);
        }
    }
    if (s_kernel_stale && now_us - last_kernel >= 10000000) {   /* (at most every 10 s: /unix is read) */
        last_kernel = now_us;
        kernel_find();
    }
}

static uint32_t peek32(const ip12_t *m, uint32_t va)
{
    uint32_t w = 0;
    for (int i = 0; i < 4; i++) {
        int b = ip12_peek(m, va + (uint32_t)i);
        if (b < 0) {
            return 0;
        }
        w = w << 8 | (uint32_t)b;
    }
    return w;
}

bool sgi_storage_irix_memory(const ip12_t *m, uint32_t *free_kb, uint32_t *total_kb, uint32_t *user_kb)
{
    if (!s_kernel.ok) {
        return false;
    }
    irix_kernel_t k = s_kernel;
    for (int i = 0; i < 16; i++) {                      /* the kernel in memory is that /unix */
        if (ip12_peek(m, k.start + (uint32_t)i) != k.text[i]) {
            s_kernel_stale = true;
            return false;
        }
    }
    uint32_t phys = peek32(m, k.physmem), free_pages = peek32(m, k.freemem);
    uint32_t user = k.maxmem ? peek32(m, k.maxmem) : 0;
    if (phys == 0 || phys > (256u << 20) / 4096 || free_pages > phys || user > phys) {
        return false;                                   /* (not running yet, or not these figures) */
    }
    *total_kb = phys * 4;
    *free_kb = free_pages * 4;
    *user_kb = user * 4;
    return true;
}

const char *sgi_storage_path(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES && s_slot[drive].path[0] ? s_slot[drive].path : NULL;
}

bool sgi_storage_write_protected(int drive)
{
    return drive >= 0 && drive < SGI_STORAGE_DRIVES && s_slot[drive].fd >= 0 && s_slot[drive].wp;
}

bool sgi_storage_create(const char *path, uint64_t bytes)
{
    if (bytes == 0 || (bytes & 511) || !offset_ok(bytes)) {
        return false;
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        return false;
    }
    static uint8_t zeros[4096];
    const uint64_t ends = 64 * 1024;
    bool ok = true;
    for (uint64_t done = 0; done < bytes && ok;) {
        if (done == ends && bytes > 2 * ends) {
            done = bytes - ends;                        /* (the middle: the file grows when written past its end) */
            ok = lseek(fd, (off_t)done, SEEK_SET) >= 0;
            continue;
        }
        size_t n = bytes - done < sizeof(zeros) ? (size_t)(bytes - done) : sizeof(zeros);
        ok = write(fd, zeros, n) == (ssize_t)n;
        done += n;
    }
    ok = close(fd) == 0 && ok;
    if (!ok) {
        remove(path);
    }
    return ok;
}

static void size_text(char *buf, size_t len, uint64_t bytes)
{
    if (bytes >= 1000000000ull) {
        snprintf(buf, len, "%.2f GB", bytes / 1e9);
    } else if (bytes >= 1000000) {
        snprintf(buf, len, "%u MB", (unsigned)(bytes / 1000000));
    } else {
        snprintf(buf, len, "%u KB", (unsigned)(bytes / 1024));
    }
}

void sgi_storage_status(int drive, char *text, size_t len)
{
    if (drive < 0 || drive >= SGI_STORAGE_DRIVES) {
        text[0] = 0;
        return;
    }
    const slot_t *s = &s_slot[drive];
    const char *name = s->path[0] ? strrchr(s->path, '/') : NULL;
    name = name ? name + 1 : s->path;
    char size[24];
    size_text(size, sizeof(size), s->bytes);
    if (!scsi_present(&s->t)) {
        snprintf(text, len, "ID %d: no drive", s_ids[drive]);
    } else if (!s->path[0]) {
        snprintf(text, len, "ID %d: %s %s, empty", s_ids[drive], s->t.drive.vendor, s->t.drive.product);
    } else {
        snprintf(text, len, "ID %d: %s %s, %s (%s%s); %u reads, %u writes", s_ids[drive], s->t.drive.vendor,
                 s->t.drive.product, name, size, s->wp ? ", read only" : "", (unsigned)s->t.reads,
                 (unsigned)s->t.writes);
    }
}
