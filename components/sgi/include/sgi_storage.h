#pragma once

/*
 * The Indigo's drives on image files, for the hosts (esp32sgi's main.c,
 * sdlsgi's src/main.c): the SCSI targets (scsi.h) the machine's WD33C93A
 * sees, each drive's image opened by path and read and written in place
 * through POSIX file calls (the ESP-IDF's VFS on the board's SD card, the
 * desktop's files), blank images made at the sizes SGI shipped.
 *
 * The drives (sgi_drives.h's IDs, SGI's conventions): 0 "Disk 1" (ID 1,
 * the system disk), 1 "Disk 2" (ID 2), 2 "CD-ROM" (ID 4, present with or
 * without a disc), 3 "Floppy" (ID 3, present with or without a diskette;
 * 720 KB or 1.44 MB images). A disk drive is on the bus only while it has
 * an image.
 *
 * Insert and eject only while the machine doesn't run (the runtimes' disks
 * pages do that). Writes from the emulation task: one image a drive.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "scsi.h"
#include "sgi_drives.h"
#include "ip12.h"

#define SGI_STORAGE_DRIVES  4

enum { SGI_DRIVE_DISK1, SGI_DRIVE_DISK2, SGI_DRIVE_CD, SGI_DRIVE_FLOPPY_0 };

/* bounce: a buffer the image I/O goes through (NULL: straight from the
 * machine's buffers); on the board one aligned to the cache line in DMA
 * capable memory, so the SD card takes whole runs of sectors from it
 */
/* Where the drives' state lives (sgi_storage_state_bytes() of memory),
 * before sgi_storage_init(): the board's PSRAM; without it, a static copy
 * (host builds) or the heap's
 */
size_t sgi_storage_state_bytes(void);
void sgi_storage_place(void *state);
void sgi_storage_init(uint8_t *bounce, size_t bounce_bytes);
/* The targets by SCSI ID for ip12_config_t.scsi (NULL where no drive) */
void sgi_storage_bus(scsi_target_t *bus[8]);

int sgi_storage_id(int drive);
const char *sgi_storage_drive_name(int drive);
sgi_drive_kind_t sgi_storage_kind(int drive);

/* An image into a drive (false: can't open it, or the wrong size for a
 * floppy); write protected if it can't be opened for writing (a CD-ROM
 * always is)
 */
bool sgi_storage_insert(int drive, const char *path);
void sgi_storage_eject(int drive);
const char *sgi_storage_path(int drive);       /* NULL: empty */
bool sgi_storage_write_protected(int drive);
/* A blank image of `bytes`: zeros at its start and end, the rest left to
 * the filesystem (a hole on the desktop)
 */
bool sgi_storage_create(const char *path, uint64_t bytes);
/* One line for a status page: the drive, its image, the counters */
void sgi_storage_status(int drive, char *text, size_t len);
/* The drive's SCSI target (its counters) */
const scsi_target_t *sgi_storage_target(int drive);

/* Free space as the image's own filesystems count it (esp32emu's
 * diskspace: a disk's or CD's EFS partitions added up, a floppy's FAT),
 * counted at insert and by sgi_storage_poll() a second after the drive's
 * writes stop; returns the size (0: not known)
 */
uint64_t sgi_storage_space(int drive, uint64_t *free_bytes);
/* From the emulation task, which owns the images' file positions, every
 * frame (now: microseconds): the free space counted again after writes,
 * Disk 1's kernel symbols looked up again when IRIX runs another kernel
 */
void sgi_storage_poll(uint64_t now_us);
/* IRIX's memory as its kernel counts it (freemem, physmem, maxmem from
 * Disk 1's /unix, read from the running kernel once its first instructions
 * match): false while that kernel isn't running. KB.
 */
bool sgi_storage_irix_memory(const ip12_t *m, uint32_t *free_kb, uint32_t *total_kb, uint32_t *user_kb);
/* The blank sizes offered: SGI's disks (sgi_drives.h), then the floppies */
typedef struct {
    uint64_t bytes;
    const char *label;
} sgi_blank_size_t;
extern const sgi_blank_size_t sgi_blank_sizes[];
extern const int sgi_blank_size_count;
