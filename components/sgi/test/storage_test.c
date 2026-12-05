/*
 * sgi_storage.c on the host: blank images (their size, zeros at the ends),
 * the drives' insert rules (a floppy only at a floppy's size, a CD-ROM read
 * only), the bus (IDs 1, 2, 3, 4; a disk drive only with an image),
 * reading and writing through a target in place, through the bounce
 * buffer in pieces smaller than a transfer.
 *
 *   build/storage_test [scratch folder]
 */
#define _FILE_OFFSET_BITS 64
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "sgi_storage.h"
#include "irix_kernel.h"

static bool file_read(void *ctx, uint64_t off, void *buf, uint32_t len)
{
    FILE *f = ctx;
    return fseeko(f, (off_t)off, SEEK_SET) == 0 && fread(buf, 1, len, f) == len;
}

bool storage_test_kernel(const char *path, irix_kernel_t *k);
bool storage_test_kernel(const char *path, irix_kernel_t *k)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        return false;
    }
    const irix_disk_t d = { .read = file_read, .ctx = f };
    bool ok = irix_kernel_find(&d, k);
    fclose(f);
    return ok;
}

static int s_failed, s_checks;

#define CHECK(what, got, want) do { long long g_ = (long long)(got), w_ = (long long)(want); s_checks++; \
    if (g_ != w_) { s_failed++; printf("  FAILED: %s: got %lld, want %lld\n", what, g_, w_); } } while (0)

/* One command through a target: its data in into buf (or out of buf), the status */
static int run(scsi_target_t *t, const uint8_t *cdb, int len, uint8_t *buf, uint32_t n)
{
    if (!scsi_select(t, false)) {
        return -1;
    }
    scsi_command(t, cdb, len);
    if (t->phase == SCSI_PHASE_DATA_IN) {
        scsi_data_in(t, buf, n);
    } else if (t->phase == SCSI_PHASE_DATA_OUT) {
        scsi_data_out(t, buf, n);
    }
    int st = scsi_status(t);
    scsi_message_in(t);
    return st;
}

int main(int argc, char **argv)
{
    const char *dir = argc > 1 ? argv[1] : "build";
    char disk[512], floppy[512];
    snprintf(disk, sizeof(disk), "%s/storage-disk.img", dir);
    snprintf(floppy, sizeof(floppy), "%s/storage-floppy.img", dir);
    static uint8_t bounce[1000];                        /* (smaller than a transfer: pieces) */
    sgi_storage_init(bounce, sizeof(bounce));
    scsi_target_t *bus[8];
    sgi_storage_bus(bus);
    CHECK("bus: ID 1 Disk 1", bus[1] != NULL, 1);
    CHECK("bus: no drive at 5", bus[5] == NULL, 1);
    CHECK("bus: Disk 1 off the bus while empty", scsi_present(bus[1]), 0);
    CHECK("bus: the CD-ROM present while empty", scsi_present(bus[4]), 1);
    CHECK("bus: the floppy drive present while empty", scsi_present(bus[3]), 1);

    uint64_t bytes = 823608ull * 512;
    CHECK("blank disk made", sgi_storage_create(disk, bytes), 1);
    struct stat st;
    stat(disk, &st);
    CHECK("blank disk: its size", st.st_size, (long long)bytes);
    CHECK("blank floppy made", sgi_storage_create(floppy, 1474560), 1);
    CHECK("a size not a whole block refused", sgi_storage_create(floppy, 1000), 0);
    CHECK("blank floppy made again", sgi_storage_create(floppy, 1474560), 1);

    CHECK("disk into Disk 1", sgi_storage_insert(SGI_DRIVE_DISK1, disk), 1);
    CHECK("Disk 1 on the bus", scsi_present(bus[1]), 1);
    CHECK("Disk 1 as SGI's ST1480N", strcmp(bus[1]->drive.product, "ST1480N"), 0);
    CHECK("Disk 1 writable", sgi_storage_write_protected(SGI_DRIVE_DISK1), 0);
    CHECK("the disk refused by the floppy drive", sgi_storage_insert(SGI_DRIVE_FLOPPY_0, disk), 0);
    CHECK("the floppy into the floppy drive", sgi_storage_insert(SGI_DRIVE_FLOPPY_0, floppy), 1);
    CHECK("the floppy into the CD-ROM: read only", (sgi_storage_insert(SGI_DRIVE_CD, floppy),
          sgi_storage_write_protected(SGI_DRIVE_CD)), 1);

    scsi_target_t *t = bus[1];
    t->unit_attention = false;
    static uint8_t out[3000], in[3000];
    for (int i = 0; i < 3000; i++) {
        out[i] = (uint8_t)(i * 7 + 3);
    }
    const uint8_t wr[10] = { 0x2A, 0, 0, 0x0C, 0x80, 0x00, 0, 0, 5, 0 };     /* WRITE(10) 5 blocks at 0xC8000 */
    CHECK("WRITE(10) of 5 blocks: GOOD", run(t, wr, 10, out, 2560), 0);
    const uint8_t rd[10] = { 0x28, 0, 0, 0x0C, 0x80, 0x00, 0, 0, 5, 0 };
    memset(in, 0, sizeof(in));
    CHECK("READ(10) back: GOOD", run(t, rd, 10, in, 2560), 0);
    CHECK("READ(10) back: the same bytes", memcmp(in, out, 2560), 0);
    FILE *f = fopen(disk, "rb");
    fseek(f, 0xC8000L * 512 + 1999, SEEK_SET);
    CHECK("written in place in the image", fgetc(f), out[1999]);
    fclose(f);
    char text[200];
    sgi_storage_status(SGI_DRIVE_DISK1, text, sizeof(text));
    CHECK("status: the counters", strstr(text, "1 reads, 1 writes") != NULL, 1);
    sgi_storage_eject(SGI_DRIVE_DISK1);
    CHECK("ejected: Disk 1 off the bus", scsi_present(bus[1]), 0);
    remove(disk);
    remove(floppy);

    /* An installed IRIX disk, if one is given (SGI_TEST_IRIX_DISK, not in
       git): its free space as IRIX's df counts it, /unix's memory counters */
    const char *irix = getenv("SGI_TEST_IRIX_DISK");
    if (irix && sgi_storage_insert(SGI_DRIVE_DISK1, irix)) {
        uint64_t free_bytes, size = sgi_storage_space(SGI_DRIVE_DISK1, &free_bytes);
        printf("  IRIX disk: %llu KB free of %llu KB (EFS's own count)\n", (unsigned long long)(free_bytes >> 10),
               (unsigned long long)(size >> 10));
        CHECK("IRIX disk: its free space counted", size > 0 && free_bytes < size, 1);
        irix_kernel_t k;
        extern bool storage_test_kernel(const char *path, irix_kernel_t *k);
        CHECK("IRIX disk: /unix's symbols", storage_test_kernel(irix, &k), 1);
        printf("  /unix: physmem %08X freemem %08X maxmem %08X start %08X\n", (unsigned)k.physmem,
               (unsigned)k.freemem, (unsigned)k.maxmem, (unsigned)k.start);
        sgi_storage_eject(SGI_DRIVE_DISK1);
    }
    printf("storage: %d checks, %d failed\n", s_checks, s_failed);
    return s_failed ? 1 : 0;
}
