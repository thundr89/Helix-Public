#pragma once

#ifdef __cplusplus
extern "C" {
#endif

/* Shared GoldSrc virtual texture lookup over a single WAD.
 * Consumers control WAD ordering and BSP embedded texture fallback. */
typedef struct GoldSrcWad GoldSrcWad;

GoldSrcWad* goldsrc_wad_open(const char* path);
void goldsrc_wad_close(GoldSrcWad* wad);
unsigned goldsrc_wad_texture_count(const GoldSrcWad* wad);
const char* goldsrc_wad_texture_name(const GoldSrcWad* wad, unsigned index);
int goldsrc_wad_has_texture(const GoldSrcWad* wad, const char* name);
int goldsrc_wad_read_texture(const GoldSrcWad* wad, const char* name,
                            unsigned char** output, unsigned int* size);

#ifdef __cplusplus
}
#endif
