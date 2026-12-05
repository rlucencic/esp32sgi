#pragma once

/*
 * The SCSI drives SGI fitted to the IRIS Indigo, as esp32emu's SCSI targets
 * see them (scsi_drive_t: INQUIRY's strings, the block size, the geometry
 * the mode pages give), and the blank disks the hosts make. Sources
 * (docs/hardware.md "Drives"): SGI's Indigo technical report (disks of 236
 * MB, 432 MB, 1.2 GB; a 1.44 MB floppy; a CD-ROM), the Indigo's FRU list
 * (Seagate ST1480N, ST3610N, ST11200N, IBM 0663E15; Toshiba XM-3301 and
 * XM-3401 CD-ROMs; a TEAC FD-235HS floppy), Seagate's spec sheets (the
 * ST1480N: 1476 cylinders, 9 heads, 62 sectors, 823,608 blocks, 4412 rpm;
 * the ST11200N: 1872 cylinders, 15 heads, 2,059,139 blocks, 5411 rpm).
 * Platform independent.
 */
#include <stdint.h>
#include "scsi.h"

typedef enum {
    SGI_DRIVE_NONE,
    SGI_DRIVE_DISK,
    SGI_DRIVE_CDROM,
    SGI_DRIVE_FLOPPY,
} sgi_drive_kind_t;

/* SGI's conventions (the Indy owner's guide: ID 0 the controller, 1 the
 * system disk, 2 the second internal disk or floptical, 3-7 external
 * devices; the CD-ROM usually at 4): the IDs the hosts give their drives
 */
#define SGI_ID_DISK1    1
#define SGI_ID_DISK2    2
#define SGI_ID_FLOPPY   3           /* (ours: 2 is the second disk here) */
#define SGI_ID_CDROM    4

/* A disk SGI shipped: its size, for blank images */
typedef struct {
    const char *label;              /* "426 MB (Seagate ST1480N)" */
    uint64_t bytes;
    scsi_drive_t drive;
} sgi_disk_model_t;

extern const sgi_disk_model_t sgi_disk_models[];
extern const int sgi_disk_model_count;

/* The drive for an image of `bytes`: a disk the size of one SGI shipped is
 * that one; another size gets the largest one's strings and a geometry
 * worked out from its size; the CD-ROM a Toshiba XM-3301 with 512-byte
 * blocks (the Indigo's PROM can't change a drive's block size); the floppy
 * a removable direct-access drive
 */
void sgi_drive_for(sgi_drive_kind_t kind, uint64_t bytes, scsi_drive_t *d);
