/* The boot PROM's byte order: an image as is and with its 16-bit words swapped, the text at an even and an odd offset; refused without the text or at another size.  build/prom_test */
#include <stdio.h>
#include <string.h>
#include "sgi.h"
static uint8_t img[256*1024];
int main(void) {
    int bad = 0;
    for (int off = 1000; off <= 1001; off++) {
        memset(img, 0xEE, sizeof(img));
        img[0] = 0x3C; img[1] = 0x08;                  /* lui t0 (big-endian) */
        memcpy(img + off, "SGI Version 4.0.1 Rev D", 23);
        uint8_t ref[256*1024]; memcpy(ref, img, sizeof(img));
        bad += !sgi_prom_normalize(SGI_INDIGO_R3000, img, sizeof(img)) || memcmp(img, ref, sizeof(img));
        for (size_t i = 0; i < sizeof(img); i += 2) { uint8_t t = img[i]; img[i] = img[i+1]; img[i+1] = t; }
        bad += !sgi_prom_normalize(SGI_INDIGO_R3000, img, sizeof(img)) || memcmp(img, ref, sizeof(img));
    }
    memset(img, 0, sizeof(img));
    bad += sgi_prom_normalize(SGI_INDIGO_R3000, img, sizeof(img));
    bad += sgi_prom_normalize(SGI_INDIGO_R3000, img, 1000);
    printf("%s\n", bad ? "FAILED" : "normalize ok (both orders, both alignments; refuses others)");
    return bad;
}
