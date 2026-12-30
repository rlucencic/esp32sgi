#pragma once

/*
 * Silicon Graphics' MIPS workstations, platform independent (no SDL, no
 * host calls): the IRIS Indigo R3000 (IP12) first, the Indy (IP24) later.
 * This file: the models and their boot PROMs. The IP12 itself is ip12.h
 * (its CPU components/mips, its chips this component's and esp32emu's).
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SGI_INDIGO_R3000,               /* IRIS Indigo R3000, IP12 */
#ifdef MIPS_III
    SGI_INDIGO_R4000,               /* IRIS Indigo R4000, IP20 */
    SGI_INDY,                       /* SGI Indy R4400/R4600, IP24/IP22 */
#endif
    SGI_MODELS
} sgi_model_t;

/* What a model is, as its documentation has it (docs/hardware.md) */
typedef struct {
    const char *name;               /* "IRIS Indigo R3000" */
    const char *board;              /* "IP12" */
    const char *cpu;                /* "MIPS R3000A and R3010A at 33 MHz" */
    uint32_t cpu_hz;
    uint32_t prom_bytes;            /* the boot PROM's size */
} sgi_model_info_t;

const sgi_model_info_t *sgi_model_info(sgi_model_t model);

/* A boot PROM recognised: a dump in the table of known ones (by CRC-32 of
 * the file as MAME names it: its 16-bit words byte-swapped)
 */
typedef struct {
    sgi_model_t model;
    const char *banner;             /* "SGI Version 4.0.1 Rev C LG1/GR2, Jul 9, 1992" */
    uint32_t crc32;
} sgi_prom_t;

uint32_t sgi_crc32(const uint8_t *data, size_t size);

/* The known dump this image is, as given (NULL: none) */
const sgi_prom_t *sgi_prom_identify(const uint8_t *image, size_t size);

/* Puts an image in the CPU's byte order (big-endian): a dump with its
 * 16-bit words swapped (as an EPROM programmer reads a 16-bit part, and as
 * MAME's files are) is swapped back. Decided by the PROM's own text ("SGI
 * Version"); false if the image is neither, or not the model's size.
 */
bool sgi_prom_normalize(sgi_model_t model, uint8_t *image, size_t size);
