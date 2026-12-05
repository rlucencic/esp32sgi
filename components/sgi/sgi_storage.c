/*
 * The Indigo's drives on image files (sgi_storage.h).
 */
#define _FILE_OFFSET_BITS 64
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "sgi_storage.h"

typedef struct {
    scsi_target_t t;
    int fd;
    bool wp;
    uint64_t bytes;
    char path[256];
} slot_t;

static slot_t s_slot[SGI_STORAGE_DRIVES];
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
