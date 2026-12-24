#ifndef COD4_FFMAP_H
#define COD4_FFMAP_H
#include <stdint.h>

/* PC fastfile (IWffu100) clipmap brushes -> Helix map text.
 * Draw triangles are the fallback when the brush array is absent.
 * The caller frees *out_buf. */
int cod4_ff_verify(const unsigned char* data, unsigned size, uint64_t* bytes);
int cod4_ff_to_hxmap(const unsigned char* data, unsigned int size, const char* map_name,
                     unsigned char** out_buf, unsigned int* out_size);

/* Diagnostic compiled-menu layout export; not a runnable IW3 UI.
 * Reused strings, constant textExp and native action equivalents are translated.
 * Dynamic expressions and IW3 UIScript still require runtime support.
 * Caller frees output. */
int cod4_ff_to_menu_layout(const unsigned char* data, unsigned int size,
                          unsigned char** out_buf, unsigned int* out_size);

/* Typed LocalizeEntry export as quoted key/value pairs, one per line.
 * The complete zone must be walkable; caller frees output. */
int cod4_ff_to_localization(const unsigned char* data, unsigned int size,
                           unsigned char** out_buf, unsigned int* out_size);

/* Layout export with original text from a typed localized FF zone.
 * Unresolved keys are preserved. This does not implement dynamic expressions. */
int cod4_ff_to_localized_menu_layout(const unsigned char* data, unsigned int size,
    const unsigned char* localized_data, unsigned int localized_size,
    unsigned char** out_buf, unsigned int* out_size);

/* Shared-zone material library and menu import bundle. No inputs are retained. */
typedef struct Cod4UiZone { const unsigned char* data;unsigned int size; } Cod4UiZone;
int cod4_ff_to_ui_materials(const unsigned char* data,unsigned int size,
    unsigned char** out_buf,unsigned int* out_size);
int cod4_ff_to_menu_bundle(const unsigned char* data,unsigned int size,
    const unsigned char* localized_data,unsigned int localized_size,
    const Cod4UiZone* shared_zones,unsigned int shared_count,
    unsigned char** out_buf,unsigned int* out_size);
int cod4_ff_to_ingame_menu_bundle(const unsigned char* data,unsigned int size,
    const unsigned char* localized_data,unsigned int localized_size,
    const Cod4UiZone* shared_zones,unsigned int shared_count,
    unsigned char** out_buf,unsigned int* out_size);

int cod4_ff_to_string_tables(const unsigned char* data,unsigned int size,unsigned char** out_buf,unsigned int* out_size);

/* Export one XModel (plus an optional companion XModel such as viewhands) from
 * a fastfile zone as Wavefront OBJ. Caller frees *out_buf. */
int cod4_ff_xmodel_to_obj(const unsigned char* data, unsigned int size,
                          const char* model_name, const char* companion_name,
                          unsigned char** out_buf, unsigned int* out_size);

/* Export a skeletally posed viewmodel (hands + gun grafted at tag_weapon,
 * posed by frame 0 of idle_anim) from a fastfile zone as Wavefront OBJ. */
int cod4_ff_viewmodel_to_obj(const unsigned char* data, unsigned int size,
                             const char* gun_model, const char* hands_model,
                             const char* idle_anim,
                             unsigned char** out_buf, unsigned int* out_size);

/* Export one CoD4 viewhand bank file from common_mp.ff:
 * file_kind: 0=hands.obj, 1=gun.obj, 2=profile.txt, 3=motion.bin (HXVM2).
 * anim_names[9]: [0]=idle, [1]=ads_up, [2]=ads_down, [3]=fire, [4]=adsfire,
 *                [5]=reload, [6]=melee, [7]=drop, [8]=raise. */
int cod4_ff_viewhand_file(const unsigned char* data, unsigned int size,
                          const char* weapon_id,
                          const char* gun_model, const char* hands_model,
                          const char* const anim_names[9],
                          float ads_fov, int file_kind,
                          unsigned char** out_buf, unsigned int* out_size);
#endif
