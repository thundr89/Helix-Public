#ifndef GOLDSRC_SKY_H
#define GOLDSRC_SKY_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Six sky faces, in order: rt, lf, bk, ft, up, dn.
 * face[i] is "gfx/env/<name><suffix><extension>".
 * A missing skyname becomes "des". extension NULL means ".tga".
 */
typedef struct GoldSrcSky {
    char name[64];
    char face[6][96];
} GoldSrcSky;

int goldsrc_sky_from_entities(const char* text, size_t length, const char* extension, GoldSrcSky* out);

#ifdef __cplusplus
}
#endif

#endif
