#ifndef GOLDSRC_MDL_H
#define GOLDSRC_MDL_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Callback invoked for each texture stored inside a GoldSrc StudioMDL v10 buffer.
 * clean_name is lowercased with non-alphanumeric characters folded to '_' and
 * trailing _bmp / _tga stripped.
 */
typedef void (*GoldSrcMdlTexFn)(void* user, const char* clean_name, int tex_index, int is_masked);

/**
 * Enumerates textures embedded in a GoldSrc StudioMDL v10 (.mdl) buffer.
 * Returns 1 when the header is valid (even if 0 textures), 0 on invalid buffer.
 */
int goldsrc_mdl_visit_textures(const unsigned char* mdl_data, size_t mdl_size,
                               GoldSrcMdlTexFn fn, void* user);

/**
 * Converts a Valve GoldSrc StudioModel v10 (.mdl) buffer into Wavefront OBJ text.
 * Caller frees *out_obj with free(). Returns 1 on success, 0 on failure.
 */
int goldsrc_mdl_to_obj(const unsigned char* mdl_data, size_t mdl_size,
                       unsigned char** out_obj, unsigned int* out_obj_size);
int goldsrc_mdl_to_obj_ex(const unsigned char* mdl_data, size_t mdl_size,
                          unsigned char** out_obj, unsigned int* out_obj_size,
                          int include_backpack);

/**
 * Extracts a texture from a GoldSrc StudioModel v10 (.mdl) buffer as an
 * uncompressed 32-bit BGRA TGA image. Caller frees *out_tga with free().
 */
int goldsrc_mdl_extract_texture(const unsigned char* mdl_data, size_t mdl_size,
                                int tex_index,
                                unsigned char** out_tga, unsigned int* out_tga_size,
                                char* out_name, size_t max_name);

/**
 * Converts a named animation sequence from a StudioModel v10 (.mdl) buffer
 * into Helix HXAC1 binary clip format.
 * bone_filter: 0 = all bones, 1 = lower body, 2 = upper body.
 * Caller frees *out_hxac with free(). Returns 1 on success, 0 on failure.
 */
int goldsrc_mdl_seq_to_hxac(const unsigned char* mdl_data, size_t mdl_size,
                            const char* seq_label, int looped, int bone_filter,
                            unsigned char** out_hxac, unsigned int* out_size);

/**
 * Finds the StudioMDL sequence index for a viewmodel action:
 * "idle", "reload", "shoot", "draw", "slash", "stab", "altraise".
 * When silenced == 0, prefers *_unsil / detach_silencer variants if present.
 * Returns sequence index >= 0, or -1 if no matching sequence exists.
 */
int goldsrc_mdl_find_vm_seq(const unsigned char* mdl_data, size_t mdl_size,
                            const char* action, int silenced);

/**
 * Exports a viewmodel action sequence from a v_*.mdl buffer into Helix HXAC1 format
 * using the same viewmodel axis transform and scale as goldsrc_mdl_to_obj.
 */
int goldsrc_mdl_vm_seq_to_hxac(const unsigned char* mdl_data, size_t mdl_size,
                               const char* action, int silenced,
                               unsigned char** out_hxac, unsigned int* out_size);

#ifdef __cplusplus
}
#endif

#endif /* GOLDSRC_MDL_H */
