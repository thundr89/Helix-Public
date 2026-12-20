#ifndef GOLDSRC_MIPTEX_H
#define GOLDSRC_MIPTEX_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Canonical key shared by BSP and WAD texture paths. */
void goldsrc_miptex_key(const char* name, char* output, size_t capacity);

/* GoldSrc brush textures mark index-255 masking with an opening brace. */
static inline int goldsrc_miptex_is_masked(const char* name) {
    return name && name[0] == '{';
}

/*
 * Convert a WAD3 miptex lump into an uncompressed BGRA DDS.
 * The four stored levels are separate pictures. They stay separate so a
 * runtime picmip change shows the authored level instead of a resample of
 * the full image. Levels that would repeat a 1x1 image are omitted.
 * Explicitly masked textures treat index 255 as transparent. Unmarked
 * textures retain the legacy blue-key fallback when palette entry 255 is blue.
 * Returns 1 on success. The caller frees *out_buf with free().
 */
int goldsrc_miptex_to_dds(const unsigned char* lump, size_t lump_size,
                          const char* tex_name,
                          unsigned char** out_buf, unsigned int* out_size);

#ifdef __cplusplus
}
#endif

#endif
