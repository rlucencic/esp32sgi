#pragma once

/*
 * Where IRIX's kernel keeps its memory counters, from the boot disk's /unix:
 * the volume header's root partition (EFS), /unix in its root directory,
 * its ECOFF external symbols (physmem, freemem, maxmem: pages of 4 KB).
 * The machine then reads them from the running kernel, once it has checked
 * that the kernel in memory is that /unix (its first instructions at
 * `start`). Platform independent: the disk read through a callback, as
 * esp32emu's diskspace does.
 *
 * Formats: SGI's volume header (NetBSD's sys/bootblock.h), EFS (NetBSD's
 * fs/efs: the superblock, cylinder groups of inodes, 128-byte inodes with
 * twelve direct or indirect extents, 0xBEEF directory blocks), MIPS ECOFF
 * (the file header, the a.out header, section headers, the symbolic
 * header 0x7009 and its external symbols: binutils' include/coff/mips.h,
 * sym.h as documentation).
 */
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool (*read)(void *ctx, uint64_t offset, void *buf, uint32_t len);
    void *ctx;
} irix_disk_t;

typedef struct {
    bool ok;
    uint32_t physmem, freemem, maxmem;  /* the variables' addresses (kseg0) */
    uint32_t start;                     /* the kernel's entry ... */
    uint8_t text[16];                   /* ... and its first bytes in /unix */
} irix_kernel_t;

/* /unix on the disk's root partition and its symbols; false if it isn't
 * there or isn't what's expected
 */
bool irix_kernel_find(const irix_disk_t *d, irix_kernel_t *k);
