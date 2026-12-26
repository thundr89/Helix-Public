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

typedef struct Cod4LoadedWav {
    char name[128];
    unsigned char* data;
    unsigned int size;
} Cod4LoadedWav;

int cod4_ff_to_string_tables(const unsigned char* data,unsigned int size,unsigned char** out_buf,unsigned int* out_size);
int cod4_ff_to_sound_aliases(const unsigned char* data,unsigned int size,unsigned char** out_buf,unsigned int* out_size,
                             Cod4LoadedWav** out_wavs, unsigned int* out_wav_count);
void cod4_ff_free_loaded_wavs(Cod4LoadedWav* wavs, unsigned int count);

typedef struct Cod4WeaponRecord {
    char name[64];
    char display[64];
    char gun_xmodel[64];
    char hand_xmodel[64];
    char anims[9][64]; /* idle, ads_up, ads_down, fire, adsfire, reload, melee, drop, raise */
    char fire_sound[64];
    char reload_sound[64];
    char reload_empty_sound[64];
    char explosion_sound[64];
    char melee_sound[64];
    char scope_material[64];
    int weap_type;
    int weap_class;
    int inventory_type;
    int fire_type;
    int damage;
    int melee_damage;
    int fire_time_ms;
    int reload_ms;
    int reload_empty_ms;
    int raise_ms;
    int drop_ms;
    int ads_in_ms;
    int ads_out_ms;
    int mag_size;
    int start_ammo;
    int max_ammo;
    int shot_count;
    int fuse_ms;
    int proj_speed;
    int expl_rad;
    int expl_dmg;
    float ads_fov;
    float spread_deg;
} Cod4WeaponRecord;

int cod4_ff_to_weapons(const unsigned char* data, unsigned int size,
                       Cod4WeaponRecord** out_weapons, unsigned int* out_count);
void cod4_ff_free_weapons(Cod4WeaponRecord* weapons);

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
