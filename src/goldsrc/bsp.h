#ifndef GOLDSRC_BSP_H
#define GOLDSRC_BSP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Extra class names supplied by the game. GoldSrc itself hides trigger_*
 * brushes, func_ladder and func_monsterclip. hidden entries are additional
 * brush class names whose model is not drawn. anchors receive spawn_anchor.
 * breakable_trigger_health replaces a zero health on func_breakable when
 * spawnflag 1 is set. Zero leaves the authored health. A NULL rules pointer
 * adds none of these.
 */
typedef struct GoldSrcBspRules {
    const char* const* hidden;
    int hidden_count;
    const char* const* anchors;
    int anchor_count;
    int breakable_trigger_health;
} GoldSrcBspRules;

/*
 * Convert a GoldSrc BSP v30 buffer into a Helix .hxmap text buffer.
 * Returns 1 on success. The caller frees *out_buf with free().
 */
int goldsrc_bsp_to_hxmap(const unsigned char* bsp_data, size_t bsp_size,
                         const char* map_name, const GoldSrcBspRules* rules,
                         unsigned char** out_buf, unsigned int* out_size);

int goldsrc_bsp_lightmap_page(const unsigned char* bsp_data, size_t bsp_size,
                             int page, unsigned char** out_buf, unsigned int* out_size);

typedef void (*GoldSrcBspTexFn)(void* user, const char* clean_name, int is_masked);

/*
 * Enumerate textures embedded in a GoldSrc BSP v30 buffer (offsets[0] != 0).
 * Returns 1 when the header is valid (even if 0 embedded textures), 0 on invalid buffer.
 */
int goldsrc_bsp_visit_embedded_textures(const unsigned char* bsp_data, size_t bsp_size,
                                        GoldSrcBspTexFn fn, void* user);

/*
 * Look up an embedded texture in a GoldSrc BSP v30 buffer by sanitized name.
 * When offsets[0] is set, decodes it to a BGRA DDS.
 * Returns 1 on success. The caller frees *out_buf with free().
 */
int goldsrc_bsp_extract_embedded_texture(const unsigned char* bsp_data, size_t bsp_size,
                                         const char* sanitized_name,
                                         unsigned char** out_buf, unsigned int* out_size);

#ifdef __cplusplus
}
#endif

#endif
