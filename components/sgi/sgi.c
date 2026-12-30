/*
 * Silicon Graphics' MIPS workstations: the models and their boot PROMs
 */
#include <string.h>
#include "sgi.h"

static const sgi_model_info_t s_models[SGI_MODELS] = {
#ifdef MIPS_III
    [SGI_INDIGO_R4000] = {
        .name = "IRIS Indigo R4000",
        .board = "IP20",
        .cpu = "MIPS R4000 at 100 MHz",
        .cpu_hz = 100000000,
        .prom_bytes = 512 * 1024,
    },
    [SGI_INDY] = {
        .name = "SGI Indy",
        .board = "IP24",
        .cpu = "MIPS R4600 at 100 MHz",
        .cpu_hz = 100000000,
        .prom_bytes = 512 * 1024,
    },
#endif
    [SGI_INDIGO_R3000] = {
        .name = "IRIS Indigo R3000",
        .board = "IP12",
        .cpu = "MIPS R3000A and R3010A at 33 MHz",
        .cpu_hz = 33000000,
        .prom_bytes = 256 * 1024,       /* an Am27C2048, 128K x 16 */
    },
};

const sgi_model_info_t *sgi_model_info(sgi_model_t model)
{
    return model < SGI_MODELS ? &s_models[model] : NULL;
}

/* MAME's IP12 dumps (docs/hardware.md): the Indigo's three; the CRC-32 of
 * each file as stored (its 16-bit words byte-swapped). Then the Jul 9 dump
 * as nekochan's PROM archive keeps it (ip12prom.070-8088-xxx.bin, the
 * CPU's byte order: the same bytes as MAME's once normalised)
 */
static const sgi_prom_t s_proms[] = {
#ifdef MIPS_III
    { SGI_INDIGO_R4000, "SGI Version 4.0.5D Rev A IP20, Aug 19, 1992", 0xBFE2AA8Bu },
    { SGI_INDIGO_R4000, "SGI Version 4.0.5G Rev B IP20, Nov 10, 1992", 0x695355EFu },
    { SGI_INDY,         "SGI Version 5.3 Rev B10 R4X00/R5000 IP24, Feb 12, 1996", 0x5E7F7E3Au },
    { SGI_INDY,         "SGI Version 5.1.2 Rev B3 IP24, Dec 14, 1993", 0x454A6B19u },
    { SGI_INDY,         "SGI Version 5.3 Rev B7 IP24, Feb 16, 1995", 0x9C9A5581u },
    { SGI_INDY,         "SGI Version 5.3 Rev B10 IP24, Mar 19, 1996", 0x64F8B150u },
    { SGI_INDY,         "SGI Version 5.3 Rev B10 IP22, Mar 19, 1996", 0x203E0016u },
#endif
    { SGI_INDIGO_R3000, "SGI Version 4.0.1 Rev C LG1/GR2, Jul 9, 1992", 0x25CA912Fu },
    { SGI_INDIGO_R3000, "SGI Version 4.0.1 Rev D LG1/GR2, Mar 24, 1992", 0xEA4329EFu },
    { SGI_INDIGO_R3000, "SGI Version 4.0.1 Rev C LG1/GR2, Feb 14, 1992", 0x40EAE7A0u },
    { SGI_INDIGO_R3000, "SGI Version 4.0.1 Rev C LG1/GR2, Jul 9, 1992", 0xBB2F32ABu },
};

uint32_t sgi_crc32(const uint8_t *data, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; i++) {
        crc ^= data[i];
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & -(crc & 1));
        }
    }
    return ~crc;
}

const sgi_prom_t *sgi_prom_identify(const uint8_t *image, size_t size)
{
    if (image == NULL || size == 0) {
        return NULL;
    }
    uint32_t crc = sgi_crc32(image, size);
    for (size_t i = 0; i < sizeof(s_proms) / sizeof(s_proms[0]); i++) {
        if (s_proms[i].crc32 == crc) {
            return &s_proms[i];
        }
    }
    return NULL;
}

/* Whether the image holds the text, as is (swap 0) or with the bytes of
 * each 16-bit word swapped (swap 1: byte i read from i ^ 1)
 */
static bool contains(const uint8_t *image, size_t size, const char *text, size_t swap)
{
    size_t n = strlen(text);
    for (size_t i = 0; i + n + 1 < size; i++) {
        size_t k = 0;
        while (k < n && image[(i + k) ^ swap] == (uint8_t)text[k]) {
            k++;
        }
        if (k == n) {
            return true;
        }
    }
    return false;
}

bool sgi_prom_normalize(sgi_model_t model, uint8_t *image, size_t size)
{
    const sgi_model_info_t *m = sgi_model_info(model);
    if (m == NULL || image == NULL || size != m->prom_bytes) {
        return false;
    }
#ifdef MIPS_III
    if (model == SGI_INDIGO_R4000 && !contains(image, size, "SGI-IP20", 0) &&
        !contains(image, size, "SGI-IP20", 1)) {
        return false;
    }
    if (model == SGI_INDY && !contains(image, size, "SGI-IP24", 0) &&
        !contains(image, size, "SGI-IP24", 1) && !contains(image, size, "SGI-IP22", 0) &&
        !contains(image, size, "SGI-IP22", 1)) {
        return false;
    }
#endif
    if (contains(image, size, "SGI Version", 0)) {
        return true;
    }
    if (!contains(image, size, "SGI Version", 1)) {
        return false;
    }
    for (size_t i = 0; i + 1 < size; i += 2) {
        uint8_t t = image[i];
        image[i] = image[i + 1];
        image[i + 1] = t;
    }
    return true;
}
