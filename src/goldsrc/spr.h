#ifndef GOLDSRC_SPR_H
#define GOLDSRC_SPR_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Convert one frame of a GoldSrc IDSP v2 sprite (.spr) to an uncompressed
 * 32-bit BGRA DDS image. If frame_index < 0, picks the middle frame (useful
 * for explosion animations); if out of range, clamps to the last frame.
 * Caller owns *out_buf and frees it with free(). */
int goldsrc_spr_to_dds(const unsigned char* data, size_t size,
                       int frame_index,
                       unsigned char** out_buf, unsigned int* out_size);

#ifdef __cplusplus
}
#endif

#endif
