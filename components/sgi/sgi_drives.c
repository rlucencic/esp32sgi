/*
 * SGI's drives for the Indigo (sgi_drives.h). The firmware revisions are
 * ours (the sources give the models, not their firmware).
 */
#include <string.h>
#include "sgi_drives.h"

const sgi_disk_model_t sgi_disk_models[] = {
    { "426 MB (Seagate ST1480N)", 823608ull * 512,
      { .type = SCSI_DISK, .vendor = "SEAGATE", .product = "ST1480N", .revision = "9365", .block = 512,
        .cylinders = 1476, .heads = 9, .sectors = 62, .rpm = 4412 } },
    { "1.05 GB (Seagate ST11200N)", 2059139ull * 512,
      { .type = SCSI_DISK, .vendor = "SEAGATE", .product = "ST11200N", .revision = "8334", .block = 512,
        .cylinders = 1872, .heads = 15, .sectors = 73, .rpm = 5411 } },
};

const int sgi_disk_model_count = sizeof(sgi_disk_models) / sizeof(sgi_disk_models[0]);

void sgi_drive_for(sgi_drive_kind_t kind, uint64_t bytes, scsi_drive_t *d)
{
    memset(d, 0, sizeof(*d));
    switch (kind) {
    case SGI_DRIVE_DISK:
        for (int i = 0; i < sgi_disk_model_count; i++) {
            if (sgi_disk_models[i].bytes == bytes) {
                *d = sgi_disk_models[i].drive;
                return;
            }
        }
        *d = sgi_disk_models[sgi_disk_model_count - 1].drive;
        d->cylinders = 0;                               /* (worked out from the image's size) */
        d->heads = d->sectors = 0;
        return;
    case SGI_DRIVE_CDROM:
        d->type = SCSI_CDROM;
        d->vendor = "TOSHIBA";
        d->product = "CD-ROM XM-3301TA";
        d->revision = "0272";
        d->block = 512;
        return;
    case SGI_DRIVE_FLOPPY:                              /* (IRIX's smfd goes by the vendor; the product is ours) */
        d->type = SCSI_REMOVABLE;
        d->vendor = "TEAC";
        d->product = "FC-1     HF   07";
        d->revision = "RV B";
        d->block = 512;
        return;
    default:
        return;
    }
}
