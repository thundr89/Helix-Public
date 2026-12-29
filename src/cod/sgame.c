/*
 * CoD1 server game module. Runs map and gametype GSC through the small VM.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#include "helix/game/iserver_game.h"
#include "gsc/vm.h"
#include "gsc/linked.h"
#include "turret.h"
#include "anim/runtime.h"
#include "bot/zbot.h"
#include "footsteps.h"
#include "savegame.h"


#include <stdio.h>
#include <ctype.h>
#include <limits.h>
#include <float.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define SG_EXPORT __declspec(dllexport)
#else
#define SG_EXPORT __attribute__((visibility("default")))
#endif

typedef struct CodHud {
    int active, handle, timer, timer_end, timer_last, retired_owner;
    int clock_start, clock_end; float clock_total;
    hxSGHud value;int fade_start,fade_end,move_start,move_end,scale_start,scale_end;float fade_from[4],move_from[2],scale_from[2];
    char text[1024],shader[256];
} CodHud;
typedef struct CodObjective {int active,player,sp_state;hxSGObjective value;char icon[256];char desc[160];} CodObjective;
typedef struct CodFx {int active,count;char name[256];hxSGParticle parts[16];char shaders[16][192];} CodFx;

typedef struct CodMotion {int active,id,start,end,rotation,gravity;float from[3],to[3],velocity[3],accel,decel;} CodMotion;
enum { SP_ANIM_NORMAL, SP_ANIM_NO_GRAVITY, SP_ANIM_NO_PHYSICS, SP_ANIM_ANGLES };
typedef struct CodEntAttachment {
    char model[256], tag[96];
    int ignore;
    int ent_id;
    float z_offset, pitch_offset, yaw_offset;
} CodEntAttachment;

typedef struct CodEntState {
    int active, entity;
    int fake_ai;
    char anim_tree[64];
    char body_clip[192], face_clip[192];
    float body_rate, face_rate;
    int body_once, body_start_ms, face_end_ms;
    int attach_count;
    CodEntAttachment attachments[8];
} CodEntState;

typedef struct CodActor {
    int anim_mode; /* Cached VM field, restored after deserialization. */
    int cant_attack_from_cover, suppressed_until_ms;
    int has_grenade_throw;
    float grenade_origin[3], grenade_vel[3];
    int active, entity;
    int has_goal, has_goal_yaw, stance;
    int team, health, dead, next_fire_ms, has_weapon, scripted_anim, scripted_anim_end_ms, goal_entity;
    int goal_node, traverse_mode, next_traverse, has_final_goal;
    float goal_start[3];
    float goal_pos[3];
    float final_goal_pos[3];
    float goal_yaw;
    float speed;
    int last_tick_ms;
    float diag_last_pos[3];
    int diag_pos_valid, diag_last_move_ms;
    float diag_goal_init_dist, diag_goal_last_dist;
    int diag_goal_set_ms, diag_goal_progress_ms, diag_nav_blocked;
    unsigned diag_goal_id;
    /* Transient AI navigation/combat state, reconstructed when gameplay resumes. */
    int next_route_ms, shot_end_ms, hold_yaw, investigating, route_waypoint;
    unsigned shots;
    char classname[96];
} CodActor;
typedef struct CodSpTurretFire {
    int active, entity, gunner, target_ent, manual_mode, firing, next_fire_ms, next_snd_ms;
} CodSpTurretFire;
typedef struct CodSpGrenade {
    int active, entity, owner, explode_ms, last_ms;
    float origin[3], vel[3];
} CodSpGrenade;
typedef struct CodSpPair {
    char* k;
    char* v;
} CodSpPair;
typedef struct CodVehiclePath {
    int active, running, entity, node, next, wait_node, start, end;
    int switch_from, switch_to, wait_speed_armed;
    float speed_mph, wait_speed_mph;
    float from[3], to[3], angles[3], angle_delta[3];
} CodVehiclePath;
typedef struct CodEntLink {
    int active, child, parent;
    char tag[64];
    float offset[3], ang_offset[3];
} CodEntLink;

typedef struct CodSceneRootClip {
    char name[96];
    char* samples;
    unsigned count;
} CodSceneRootClip;

typedef struct CodSceneRoot {
    const CodSceneRootClip* clip;
    int entity, parent, start, duration;
    float origin[3], angles[3];
} CodSceneRoot;

typedef struct CodDiagNoop {
    char name[48];
    char reason[32];
    int count;
    int last_entity;
    int last_ms;
} CodDiagNoop;
typedef struct CodPendingNotify {
    int active, entity, fire_ms;
    char event[64], note[64];
} CodPendingNotify;
enum { COD_PATH_BLOCKERS=256, COD_HISTORY=128 };
enum { COD_CORPSE_LIFETIME_MS = 5000, COD_MAX_ACTORS = 128, COD_PENDING_NOTIFIES_INIT = 256, COD_PENDING_NOTIFIES_MAX = 4096, COD_ENT_STATES_INIT = 256, COD_ENT_STATES_MAX = 2048 };
typedef struct CodDiagActorSnap {
    int entity, has_goal, goal_node, goal_entity, has_waypoint;
    unsigned goal_id;
    float pos[3], final_dist, wp_pos[3];
    const char* state;
} CodDiagActorSnap;
typedef struct CodDiagTrigSnap {
    int entity, fires, rejects;
} CodDiagTrigSnap;
typedef struct CodDiagSnapshot {
    int valid, time_ms, frame, thread_count, noop_total;
    CodDiagActorSnap actors[COD_MAX_ACTORS];
    int actor_count;
    CodDiagTrigSnap triggers[512];
    int trigger_count;
    unsigned wait_ids[512];
    int wait_id_count;
} CodDiagSnapshot;
typedef struct CodCorpse {
    int entity;
    int64_t expires_ms;
} CodCorpse;

typedef struct CodGame {
    hxServerGame api;
    GscRuntime* runtime;
    CodTurrets turrets;
    CodNativeAnimation* animations;
    int hint_available,last_hint,radius_ignore_players;
    int clock_origin;
    int clock_started;
    int preserving,reconnecting[COD_CLIENTS];
    int connecting[COD_CLIENTS],begin_pending[COD_CLIENTS],response_count[COD_CLIENTS];
    struct {int kind,deadline;char menu[128],response[128];} responses[COD_CLIENTS][8];
    int last_threads, last_errors, last_start;
    char origin_text[96];
    hxSGEngine* eng;
    hxSGImports* imp;
    char map[64];
    char gametype[32];
    char weapons[16][64];
    int nweapons;
    char status_icons[16][256],head_icons[15][256];int status_icon_count,head_icon_count;
    char allies[64];
    char axis[64];
    char ambient[96];
    struct {int active,team,linked,link_entity,state,maxhealth;char weapon[64],sessionteam[16],body[256],viewmodel[256],current_menu[128],headicon[256],statusicon[256],headiconteam[16];int attach_count;struct{char model[256],tag[96];int ignore;} attachments[16];} players[COD_CLIENTS];
    struct {int id,visible,picked;char allow[96],weapon[64];float origin[3];} placed[256];
    int placed_count,placed_poll;
    struct {int id,model,is_use,fired,next_fire_ms;char hint[256];int diag_fires,diag_last_act,diag_last_fire_ms,diag_rejects;const char* diag_last_rej;} triggers[512];
    int trigger_count,trig_use_buttons[COD_CLIENTS],trig_damage_next[COD_CLIENTS],trig_use_available;
    int friendly_chain_node;
    int friendly_chain_starts[8];
    int friendly_chain_start_count;
    int blockers[COD_PATH_BLOCKERS], block_count;
    struct { int entity, time; char state[96], reason[96]; } history[COD_HISTORY];
    unsigned history_next, history_size;
    int path_count;
    float path_points[4096][3];
    char trig_use_text[256];
    float fog_from[5],fog_target[5];int fog_start,fog_end;
    CodVehiclePath vehicle_paths[64];
    CodMotion motions[256];GscNativeField trace_fields[8];GscNativeField keybind_fields[3];
    CodHud hud[128];int hud_next;unsigned char hud_used[128];CodObjective objectives[32];CodFx effects[64];int scene_now;int announcement_id,announcement_end;
    int client_announcement_id[COD_CLIENTS], client_announcement_end[COD_CLIENTS];
    ZBotManager zbot;
    CodFootsteps footsteps;
    CodCorpse corpses[COD_CLIENTS];
    unsigned next_corpse;
    int retired_players[COD_CLIENTS*2];
    int linked_mode,linked_prepared,linked_callback,script_failed;
    int singleplayer, sp_actors_grounded;
    char sp_last_weapon_trace[64];
    CodActor actors[COD_MAX_ACTORS];
    CodEntState* ent_states;
    int ent_state_cap;
    CodSceneRootClip root_clips[2048];
    CodSceneRoot scene_roots[128];
    unsigned root_clip_count;
    CodPendingNotify* pending_notifies;
    int pending_notify_cap;
    CodSpTurretFire sp_turrets[16];
    CodSpGrenade sp_grenades[32];
    CodEntLink ent_links[128];
    CodSpPair* sp_loc;
    int sp_loc_count;
    CodSpPair* sp_subs;
    int sp_sub_count;
    CodSpPair* sp_vo_files;
    int sp_vo_count;
    int sp_subtitle_end;
    char sp_pending_music[256];
    struct CodPlayerTagLink {
        char tag[96];
        float offset[3], angle_offset[3];
        int sampled, prepared, last_trace;
    } player_tag_links[COD_CLIENTS];
    int sp_mission_fail_ms;
    int sp_next_map_ms;
    char sp_next_map[64];
    char sp_pending_load[64];
    int diag_frames, diag_dumped;
    int diag_times_parsed, diag_times_count, diag_times_next;
    int diag_times_ms[16];
    CodDiagNoop diag_noops[64];
    int diag_noop_count, diag_noop_total;
    CodDiagSnapshot diag_prev;
} CodGame;

static int sp_save_game(CodGame* g, const char* raw_slot, int kind, const char* desc_override);
static void sp_diag_dump(CodGame* g, const char* mode, int filter_ent);
static void sp_diag_record_noop(CodGame* g, const char* name, int entity, const char* reason);
static void sp_notify_ai_shot_triggers(CodGame* g, int shooter_ent, const float start[3], const float end[3]);

static void sp_pairs_free(CodSpPair** arr, int* count) {
    int i;
    if (!arr || !*arr) { if (count) *count = 0; return; }
    for (i = 0; i < *count; ++i) { free((*arr)[i].k); free((*arr)[i].v); }
    free(*arr);
    *arr = NULL;
    *count = 0;
}

static char* sp_dup_slice(const char* s, size_t n) {
    char* p = (char*)malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

static void sp_loc_load(CodGame* g) {
    unsigned char* raw = NULL;
    unsigned int sz = 0;
    if (!g || !g->singleplayer || !g->imp || !g->imp->fs_read) return;
    sp_pairs_free(&g->sp_loc, &g->sp_loc_count);
    sp_pairs_free(&g->sp_subs, &g->sp_sub_count);
    sp_pairs_free(&g->sp_vo_files, &g->sp_vo_count);
    g->sp_subtitle_end = 0;
    if (g->imp->cvar_set) g->imp->cvar_set(g->eng, "ui_sp_subtitle", "");

    /* Parse ui/strings.hxloc: "KEY" "VALUE"\n */
    if (g->imp->fs_read(g->eng, "ui/strings.hxloc", &raw, &sz) && raw && sz) {
        const char* p = (const char*)raw;
        const char* end = p + sz;
        int cap = 1024;
        g->sp_loc = (CodSpPair*)malloc((size_t)cap * sizeof(CodSpPair));
        while (g->sp_loc && p < end) {
            const char *ks, *ke, *vs, *ve;
            while (p < end && *p != '"') ++p;
            if (p >= end) break;
            ks = ++p;
            while (p < end && *p != '"') { if (*p == '\\' && p + 1 < end) ++p; ++p; }
            ke = p; if (p < end) ++p;
            while (p < end && *p != '"' && *p != '\n') ++p;
            if (p >= end || *p != '"') { while (p < end && *p != '\n') ++p; continue; }
            vs = ++p;
            while (p < end && *p != '"') { if (*p == '\\' && p + 1 < end) ++p; ++p; }
            ve = p; if (p < end) ++p;
            if (ke > ks) {
                if (g->sp_loc_count >= cap) {
                    int ncap = cap * 2;
                    CodSpPair* grown = (CodSpPair*)realloc(g->sp_loc, (size_t)ncap * sizeof(CodSpPair));
                    if (!grown) break;
                    g->sp_loc = grown;
                    cap = ncap;
                }
                g->sp_loc[g->sp_loc_count].k = sp_dup_slice(ks, (size_t)(ke - ks));
                g->sp_loc[g->sp_loc_count].v = sp_dup_slice(vs, (size_t)(ve - vs));
                if (g->sp_loc[g->sp_loc_count].k && g->sp_loc[g->sp_loc_count].v)
                    g->sp_loc_count++;
            }
        }
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    }

    /* Parse ui/subtitles.hxsub: alias subtitle_key\n */
    raw = NULL; sz = 0;
    if (g->imp->fs_read(g->eng, "ui/subtitles.hxsub", &raw, &sz) && raw && sz) {
        const char* p = (const char*)raw;
        const char* end = p + sz;
        int cap = 512;
        g->sp_subs = (CodSpPair*)malloc((size_t)cap * sizeof(CodSpPair));
        while (g->sp_subs && p < end) {
            const char *ks, *ke, *vs, *ve;
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) ++p;
            if (p >= end) break;
            ks = p;
            while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
            ke = p;
            while (p < end && (*p == ' ' || *p == '\t')) ++p;
            vs = p;
            while (p < end && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') ++p;
            ve = p;
            while (p < end && *p != '\n') ++p;
            if (ke > ks && ve > vs) {
                if (g->sp_sub_count >= cap) {
                    int ncap = cap * 2;
                    CodSpPair* grown = (CodSpPair*)realloc(g->sp_subs, (size_t)ncap * sizeof(CodSpPair));
                    if (!grown) break;
                    g->sp_subs = grown;
                    cap = ncap;
                }
                g->sp_subs[g->sp_sub_count].k = sp_dup_slice(ks, (size_t)(ke - ks));
                g->sp_subs[g->sp_sub_count].v = sp_dup_slice(vs, (size_t)(ve - vs));
                if (g->sp_subs[g->sp_sub_count].k && g->sp_subs[g->sp_sub_count].v)
                    g->sp_sub_count++;
            }
        }
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    }

    /* The pack exposes compiled sound definitions at the retail CSV path. */
    raw = NULL;
    sz = 0;
    if (g->imp->fs_read(g->eng, "soundaliases/iw_voiceovers.csv", &raw, &sz) && raw) {
        const char* cursor = (const char*)raw;
        const char* end = cursor + sz;
        char alias[128] = {0};
        int capacity = 0;
        while (cursor < end) {
            char line[512], file[256];
            const char* newline = memchr(cursor, '\n', (size_t)(end - cursor));
            const char* line_end = newline ? newline : end;
            size_t length = (size_t)(line_end - cursor);
            if (length >= sizeof(line)) {
                alias[0] = 0;
                cursor = newline ? newline + 1 : end;
                continue;
            }
            memcpy(line, cursor, length);
            line[length] = 0;
            cursor = newline ? newline + 1 : end;
            if (sscanf(line, "sound \"%127[^\"]\"", alias) == 1) continue;
            if (!alias[0] || sscanf(line, " file \"%255[^\"]\"", file) != 1) {
                alias[0] = 0;
                continue;
            }
            if (g->sp_vo_count == capacity) {
                int next_capacity = capacity ? capacity * 2 : 128;
                CodSpPair* files = realloc(g->sp_vo_files, (size_t)next_capacity * sizeof(*files));
                if (!files) break;
                g->sp_vo_files = files;
                capacity = next_capacity;
            }
            {
                char* key = sp_dup_slice(alias, strlen(alias));
                char* value = sp_dup_slice(file, strlen(file));
                if (!key || !value) {
                    free(key);
                    free(value);
                    break;
                }
                g->sp_vo_files[g->sp_vo_count++] = (CodSpPair){key, value};
            }
            alias[0] = 0;
        }
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    }
}

static int native_name(const char*, const char*);

static const char* sp_loc_lookup(const CodGame* g, const char* key) {
    int i;
    if (!g || !key || !key[0] || !g->sp_loc) return NULL;
    if (key[0] == '@') ++key;
    for (i = 0; i < g->sp_loc_count; ++i) {
        if (native_name(g->sp_loc[i].k, key)) return g->sp_loc[i].v;
    }
    return NULL;
}

static const char* sp_sub_lookup(const CodGame* g, const char* alias) {
    int i;
    if (!g || !alias || !alias[0] || !g->sp_subs) return NULL;
    for (i = 0; i < g->sp_sub_count; ++i) {
        if (native_name(g->sp_subs[i].k, alias)) return g->sp_subs[i].v;
    }
    return NULL;
}

static void sp_arg_to_str(const CodGame* g, const GscNativeValue* a, char* out, size_t cap) {
    out[0] = '\0';
    if (!a || cap < 2) return;
    if (a->kind == GSC_NATIVE_INT) snprintf(out, cap, "%d", a->integer);
    else if (a->kind == GSC_NATIVE_FLOAT) snprintf(out, cap, "%g", a->number);
    else if (a->kind == GSC_NATIVE_STRING && a->text) {
        const char* loc = sp_loc_lookup(g, a->text);
        snprintf(out, cap, "%s", loc ? loc : a->text);
    }
}

static void sp_loc_format(const CodGame* g, const char* key_or_text,
                          const GscNativeValue* args, int argc, char* out, size_t cap) {
    const char* src;
    size_t di = 0;
    int next_arg = 0;
    if (!out || cap < 2) return;
    out[0] = '\0';
    if (!key_or_text || !key_or_text[0]) return;
    src = sp_loc_lookup(g, key_or_text);
    if (!src) src = key_or_text;
    while (*src && di + 1 < cap) {
        if (src[0] == '&' && src[1] == '&' && src[2] >= '1' && src[2] <= '9') {
            int idx = src[2] - '1';
            char piece[128];
            piece[0] = '\0';
            if (idx >= 0 && idx < argc) sp_arg_to_str(g, args + idx, piece, sizeof(piece));
            {
                size_t k = 0;
                while (piece[k] && di + 1 < cap) out[di++] = piece[k++];
            }
            src += 3;
            continue;
        }
        if (src[0] == '%' && (src[1] == 'd' || src[1] == 'i' || src[1] == 's' || src[1] == 'f')) {
            char piece[128];
            piece[0] = '\0';
            if (next_arg < argc) sp_arg_to_str(g, args + next_arg++, piece, sizeof(piece));
            {
                size_t k = 0;
                while (piece[k] && di + 1 < cap) out[di++] = piece[k++];
            }
            src += 2;
            continue;
        }
        if (src[0] == '\\' && src[1] == 'n') {
            out[di++] = ' ';
            src += 2;
            continue;
        }
        out[di++] = *src++;
    }
    out[di] = '\0';
}

static int sp_wav_duration_ms(CodGame* g, const char* alias) {
    int i;
    const char* rel = NULL;
    char path[256];
    unsigned char* raw = NULL;
    unsigned int sz = 0;
    unsigned int byte_rate = 0, data_sz = 0, off = 12;
    if (!g || !alias || !alias[0] || !g->sp_vo_files || !g->imp || !g->imp->fs_read) return 0;
    for (i = 0; i < g->sp_vo_count; ++i) {
        if (native_name(g->sp_vo_files[i].k, alias)) { rel = g->sp_vo_files[i].v; break; }
    }
    if (!rel || !rel[0]) return 0;
    snprintf(path, sizeof(path), "%s%s", strncmp(rel, "sound/", 6) ? "sound/" : "", rel);
    if (!g->imp->fs_read(g->eng, path, &raw, &sz) || !raw || sz < 44) {
        if (raw && g->imp->fs_free) g->imp->fs_free(g->eng, raw);
        return 0;
    }
    if (memcmp(raw, "RIFF", 4) == 0 && memcmp(raw + 8, "WAVE", 4) == 0) {
        while (off <= sz - 8) {
            unsigned int csz = (unsigned int)raw[off+4] | ((unsigned int)raw[off+5] << 8) |
                               ((unsigned int)raw[off+6] << 16) | ((unsigned int)raw[off+7] << 24);
            if (csz > sz - off - 8) break;
            if (memcmp(raw + off, "fmt ", 4) == 0 && csz >= 16) {
                byte_rate = (unsigned int)raw[off+16] | ((unsigned int)raw[off+17] << 8) |
                            ((unsigned int)raw[off+18] << 16) | ((unsigned int)raw[off+19] << 24);
            } else if (memcmp(raw + off, "data", 4) == 0) {
                data_sz = csz;
                break;
            }
            off += 8 + csz;
            if ((csz & 1u) && off < sz) ++off;
        }
    }
    if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    if (byte_rate > 0 && data_sz > 0) {
        unsigned long long ms = ((unsigned long long)data_sz * 1000ULL + byte_rate - 1) / byte_rate;
        if (ms <= INT_MAX) return (int)ms;
    }
    return 0;
}

static int sp_show_subtitle(CodGame* g, const char* alias) {
    const char* sub_key;
    const char* text;
    int wav_ms;
    int dur;
    if (!g || !g->singleplayer || !alias || !alias[0]) return 1500;
    wav_ms = sp_wav_duration_ms(g, alias);
    sub_key = sp_sub_lookup(g, alias);
    text = sub_key ? sp_loc_lookup(g, sub_key) : NULL;
    if (wav_ms > 0) {
        dur = wav_ms;
    } else if (text && text[0]) {
        dur = 1200 + (int)strlen(text) * 40;
        if (dur < 1600) dur = 1600;
        if (dur > 10000) dur = 10000;
    } else {
        dur = 2000;
    }
    if (text && text[0] && g->imp && g->imp->cvar_set) {
        g->imp->cvar_set(g->eng, "ui_sp_subtitle", text);
        g->sp_subtitle_end = g->scene_now + dur + 500;
    }
    return dur;
}

static int ent_state_ensure_cap(CodGame* g, int min_cap) {
    int new_cap;
    CodEntState* grown;
    if (!g || min_cap <= 0) return 1;
    if (min_cap > COD_ENT_STATES_MAX) return 0;
    if (g->ent_state_cap >= min_cap) return 1;
    new_cap = g->ent_state_cap ? g->ent_state_cap : COD_ENT_STATES_INIT;
    while (new_cap < min_cap) {
        new_cap *= 2;
        if (new_cap > COD_ENT_STATES_MAX) new_cap = COD_ENT_STATES_MAX;
    }
    grown = (CodEntState*)realloc(g->ent_states, (size_t)new_cap * sizeof(CodEntState));
    if (!grown) return 0;
    memset(grown + g->ent_state_cap, 0, (size_t)(new_cap - g->ent_state_cap) * sizeof(CodEntState));
    g->ent_states = grown;
    g->ent_state_cap = new_cap;
    return 1;
}

static CodEntState* ent_state_find(CodGame* g, int entity) {
    int i;
    if (!g || entity < 0 || !g->ent_states) return NULL;
    for (i = 0; i < g->ent_state_cap; ++i) {
        if (g->ent_states[i].active && g->ent_states[i].entity == entity)
            return &g->ent_states[i];
    }
    return NULL;
}

static CodEntState* ent_state_find_or_add(CodGame* g, int entity) {
    int i, free_slot = -1;
    if (!g || entity < 0) return NULL;
    for (i = 0; i < g->ent_state_cap; ++i) {
        if (g->ent_states[i].active && g->ent_states[i].entity == entity)
            return &g->ent_states[i];
        if (!g->ent_states[i].active && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) {
        int old_cap = g->ent_state_cap;
        if (!ent_state_ensure_cap(g, old_cap + 1)) return NULL;
        free_slot = old_cap;
    }
    memset(&g->ent_states[free_slot], 0, sizeof(g->ent_states[free_slot]));
    g->ent_states[free_slot].active = 1;
    g->ent_states[free_slot].entity = entity;
    return &g->ent_states[free_slot];
}

static void ent_state_clear(CodGame* g, int entity) {
    CodEntState* es = ent_state_find(g, entity);
    if (es) memset(es, 0, sizeof(*es));
}

static int sp_entity_is_non_ai_class(CodGame* g, int entity) {
    const char* hcls = NULL;
    const char* scls = NULL;
    if (!g || entity < 0 || !g->imp || g->imp->api_version < 4 || !g->imp->entity_key) return 0;
    hcls = g->imp->entity_key(g->eng, entity, "classname");
    scls = g->imp->entity_key(g->eng, entity, "source_classname");
    if (hcls && !strncmp(hcls, "actor_", 6)) return 0;
    if (scls && !strncmp(scls, "actor_", 6)) return 0;
    if ((hcls && hcls[0]) || (scls && scls[0])) return 1;
    return 0;
}

static CodActor* actor_find(CodGame* g, int entity) {
    int i;
    if (!g || entity < 0) return NULL;
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        if (g->actors[i].active && g->actors[i].entity == entity) return &g->actors[i];
    }
    return NULL;
}

static CodActor* actor_find_or_add(CodGame* g, int entity) {
    int i, free_slot = -1;
    if (!g || entity < 0) return NULL;
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        if (g->actors[i].active && g->actors[i].entity == entity) return &g->actors[i];
        if (!g->actors[i].active && free_slot < 0) free_slot = i;
    }
    if (sp_entity_is_non_ai_class(g, entity)) return NULL;
    if (free_slot < 0) return NULL;
    memset(&g->actors[free_slot], 0, sizeof(g->actors[free_slot]));
    g->actors[free_slot].active = 1;
    g->actors[free_slot].entity = entity;
    g->actors[free_slot].goal_node = -1;
    g->actors[free_slot].goal_entity = -1;
    g->actors[free_slot].health = 100;
    g->actors[free_slot].speed = 135.f;
    g->actors[free_slot].last_tick_ms = g->scene_now;
    return &g->actors[free_slot];
}

static void scene_trace(CodGame* g, const char* event, const char* detail, int value) {
    const char* enabled;
    char line[256];
    if (!g->imp->cvar_string || !g->imp->print) return;
    enabled = g->imp->cvar_string(g->eng, "g_gsc_scene_trace");
    if (!enabled || !atoi(enabled)) return;
    snprintf(line, sizeof(line), "GSC scene %d ms: %s %s (%d)", g->scene_now, event, detail, value);
    g->imp->print(g->eng, line);
}

static void host_error(void* user, const char* message);

static int pending_notify_ensure_cap(CodGame* g, int min_cap) {
    int new_cap;
    CodPendingNotify* grown;
    if (!g || min_cap <= 0) return 1;
    if (min_cap > COD_PENDING_NOTIFIES_MAX) return 0;
    if (g->pending_notify_cap >= min_cap) return 1;
    new_cap = g->pending_notify_cap ? g->pending_notify_cap : COD_PENDING_NOTIFIES_INIT;
    while (new_cap < min_cap) {
        new_cap *= 2;
        if (new_cap > COD_PENDING_NOTIFIES_MAX) new_cap = COD_PENDING_NOTIFIES_MAX;
    }
    grown = (CodPendingNotify*)realloc(g->pending_notifies, (size_t)new_cap * sizeof(CodPendingNotify));
    if (!grown) return 0;
    memset(grown + g->pending_notify_cap, 0, (size_t)(new_cap - g->pending_notify_cap) * sizeof(CodPendingNotify));
    g->pending_notifies = grown;
    g->pending_notify_cap = new_cap;
    return 1;
}

static int pending_notify_reserve_free(CodGame* g, int needed_free) {
    int i, free_slots = 0;
    if (!g || needed_free <= 0) return 1;
    for (i = 0; i < g->pending_notify_cap; ++i)
        if (!g->pending_notifies[i].active) ++free_slots;
    if (free_slots >= needed_free) return 1;
    return pending_notify_ensure_cap(g, g->pending_notify_cap + (needed_free - free_slots));
}

static int schedule_notify_ex(CodGame* g, int entity, int delay_ms, const char* event, const char* note) {
    int i;
    if (!g || !event || !event[0]) return 0;
    if (!note && delay_ms < 50) delay_ms = 50;
    if (!pending_notify_reserve_free(g, 1)) {
        host_error(g, "GSC pending notify capacity exceeded");
        return 0;
    }
    for (i = 0; i < g->pending_notify_cap; ++i) {
        if (!g->pending_notifies[i].active) {
            g->pending_notifies[i].active = 1;
            g->pending_notifies[i].entity = entity;
            g->pending_notifies[i].fire_ms = g->scene_now + delay_ms;
            snprintf(g->pending_notifies[i].note, sizeof(g->pending_notifies[i].note), "%s", note ? note : "");
            snprintf(g->pending_notifies[i].event, sizeof(g->pending_notifies[i].event), "%s", event);
            return 1;
        }
    }
    host_error(g, "GSC pending notify capacity exceeded");
    return 0;
}
static int schedule_notify(CodGame* g, int entity, int delay_ms, const char* event) {
    return schedule_notify_ex(g, entity, delay_ms, event, NULL);
}

static int sp_face_event(const char* event) {
    return native_name(event, "animscript faceanim");
}

static void cancel_anim_channel(CodGame* g, int entity, int face) {
    int i;
    for (i = 0; i < g->pending_notify_cap; ++i) {
        CodPendingNotify* pending = &g->pending_notifies[i];
        if (pending->active && pending->entity == entity && pending->note[0] &&
            sp_face_event(pending->event) == face)
            pending->active = 0;
    }
}

static void actor_sync_attachments(CodGame* g, CodActor* a, const float pos[3], const float ang[3]) {
    (void)g; (void)a; (void)pos; (void)ang;
}

static void sp_sync_objectives_ui(CodGame* g) {
    int i, slot = 0;
    if (!g || !g->singleplayer || !g->imp || !g->imp->cvar_set) return;
    for (i = 0; i < 16 && slot < 8; ++i) {
        if (!g->objectives[i].active || g->objectives[i].sp_state == 0) continue;
        {
            char key[32], line[224];
            const char* tag = g->objectives[i].sp_state == 2 ? "[DONE] "
                            : g->objectives[i].sp_state == 1 ? "[CURRENT] "
                                                             : "[ACTIVE] ";
            const char* text = g->objectives[i].desc[0] ? g->objectives[i].desc : "Objective";
            snprintf(key, sizeof(key), "ui_sp_obj_%d", slot++);
            snprintf(line, sizeof(line), "%s%s", tag, text);
            g->imp->cvar_set(g->eng, key, line);
        }
    }
    while (slot < 8) {
        char key[32];
        snprintf(key, sizeof(key), "ui_sp_obj_%d", slot++);
        g->imp->cvar_set(g->eng, key, "");
    }
}

static const char* sp_actor_anim_for_state(int stance, int moving) {
    if (stance == 2) return moving ? "cod/animations/prone_crawl.hxa" : "cod/animations/prone_aim_idle.hxa";
    if (stance == 1) return moving ? "cod/animations/crouchrun_loop_forward_1.hxa" : "cod/animations/crouch_alert_A_idle.hxa";
    return moving ? "cod/animations/unarmed_run_officer.hxa" : "cod/animations/unarmed_standidle_officer.hxa";
}

static float sp_actor_speed_for_stance(int stance) {
    if (stance == 2) return 52.f;
    if (stance == 1) return 95.f;
    return 135.f;
}

/* SDK commands replace the layer set. Preserve the other channel without
 * restarting it, including when a facial notetrack overlaps a body action. */
static int sp_play_layer(CodGame* g, int entity, const hxSGAnimation* input, int face, int end_ms) {
    CodEntState* es = g->singleplayer ? ent_state_find_or_add(g, entity) : NULL;
    CodActor* a = g->singleplayer ? actor_find(g, entity) : NULL;
    hxSGAnimation cmd = *input;
    if (!es) return g->imp->entity_animation(g->eng, entity, input);
    if (face) {
        cmd.clips[2] = input->clips[0];
        cmd.rates[2] = input->rates[0];
        if (es->body_clip[0]) {
            cmd.clips[0] = es->body_clip;
            cmd.rates[0] = es->body_rate;
        } else if (a) {
            cmd.clips[0] = sp_actor_anim_for_state(a->stance, a->has_goal);
            cmd.rates[0] = 1.f;
        } else {
            cmd.clips[0] = NULL;
            cmd.rates[0] = 0.f;
        }
        cmd.once_mask = 4u | es->body_once;
        cmd.restart_mask = 4u;
    } else if ((!a || !a->dead) && es->face_end_ms > g->scene_now && es->face_clip[0]) {
        cmd.clips[2] = es->face_clip;
        cmd.rates[2] = es->face_rate;
        cmd.once_mask |= 4u;
    }
    if (!g->imp->entity_animation(g->eng, entity, &cmd)) return 0;
    if (face) {
        snprintf(es->face_clip, sizeof(es->face_clip), "%s", input->clips[0]);
        es->face_rate = input->rates[0];
        es->face_end_ms = end_ms;
        scene_trace(g, "face over body", cmd.clips[0] ? cmd.clips[0] : "", entity);
    } else {
        snprintf(es->body_clip, sizeof(es->body_clip), "%s", input->clips[0]);
        es->body_rate = input->rates[0];
        es->body_once = input->once_mask & 1;
        es->body_start_ms = g->scene_now;
    }
    return 1;
}

static void sp_set_actor_anim(CodGame* g, int entity, const char* clip) {
    if (!g || entity < 0 || !clip || !g->imp || g->imp->api_version < 17 || !g->imp->entity_animation) return;
    {
        hxSGAnimation anim;
        memset(&anim, 0, sizeof(anim));
        CodActor* actor=actor_find(g,entity);
        if(actor && actor->team==2 && actor->has_weapon) {
            if(!strcmp(clip,sp_actor_anim_for_state(0,0)))
                clip="cod/animations/stand_aim_straight.hxa";
            else if(!strcmp(clip,sp_actor_anim_for_state(1,0)))
                clip="cod/animations/crouch_aim_straight.hxa";
        }
        anim.clips[0] = clip;
        anim.rates[0] = 1.0f;
        anim.fade_seconds = 0.08f;
        sp_play_layer(g, entity, &anim, 0, 0);
    }
}

static void ent_state_clear_attachments(CodGame* g, int entity) {
    CodEntState* es;
    CodActor* a;
    if (!g || entity < 0) return;
    if (g->imp && g->imp->api_version >= 22 && g->imp->entity_attach) {
        g->imp->entity_attach(g->eng, entity, 2, "", "");
    }
    es = ent_state_find(g, entity);
    if (es) es->attach_count = 0;
    a = actor_find(g, entity);
    if (a) a->has_weapon = 0;
}

static const char* host_key(void* user, int id, const char* key);
static int host_find(void* user, const char* key, const char* value, int* ids, int cap);

static void actor_drop_to_floor(CodGame* g, int entity) {
    float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
    float f = 1.f, nx = 0.f, ny = 0.f, nz = 0.f;
    const char* raw_origin;
    const char* raw_angles;
    if (!g || entity < 0 || !g->imp || !g->imp->trace || g->imp->api_version < 8 || !g->imp->entity_transform) return;
    CodActor *moving = actor_find(g,entity);
    if (moving && moving->anim_mode != SP_ANIM_NORMAL) return;
    if (!g->imp->entity_transform(g->eng, entity, NULL, NULL, pos, ang)) {
        raw_origin = host_key(g, entity, "origin");
        if (!raw_origin || sscanf(raw_origin, "%f %f %f", &pos[0], &pos[1], &pos[2]) != 3) return;
        raw_angles = host_key(g, entity, "angles");
        if (raw_angles) sscanf(raw_angles, "%f %f %f", &ang[0], &ang[1], &ang[2]);
    }
    g->imp->trace(g->eng, pos[0], pos[1], pos[2] + 40.f, pos[0], pos[1], pos[2] - 256.f,
                  -12.f, -12.f, 0.f, 12.f, 12.f, 68.f, 17, &f, &nx, &ny, &nz);
    if (isfinite(f) && f >= 0.f && f < 1.f && nz >= 0.55f) {
        pos[2] = (pos[2] + 40.f) + (-296.f) * f;
        g->imp->entity_transform(g->eng, entity, pos, ang, NULL, NULL);
        {
            CodActor* a = actor_find(g, entity);
            if (a) actor_sync_attachments(g, a, pos, ang);
        }
    }
}

static int host_read(void* user, const char* path, char** text, size_t* size);
static void host_error(void* user, const char* message);

static int sp_flag(CodGame *g, int entity, const char *name) {
    GscArgument v;
    return g->runtime && gsc_runtime_get_entity_value(g->runtime,entity,name,NULL,&v)
           && v.kind == GSC_NATIVE_INT ? v.integer : 0;
}
static CodSpTurretFire* sp_turret_find_or_add(CodGame* g, int turret_ent) {
    int ti, free_ti = -1;
    if (!g || turret_ent < 0) return NULL;
    for (ti = 0; ti < 16; ++ti) {
        if (g->sp_turrets[ti].active && g->sp_turrets[ti].entity == turret_ent) return &g->sp_turrets[ti];
        if (!g->sp_turrets[ti].active && free_ti < 0) free_ti = ti;
    }
    if (free_ti < 0) return NULL;
    memset(&g->sp_turrets[free_ti], 0, sizeof(g->sp_turrets[free_ti]));
    g->sp_turrets[free_ti].active = 1;
    g->sp_turrets[free_ti].entity = turret_ent;
    g->sp_turrets[free_ti].gunner = -1;
    g->sp_turrets[free_ti].target_ent = -1;
    return &g->sp_turrets[free_ti];
}

static const char* sp_weapon_model_for_class(const char* cls) {
    if (!cls || !cls[0]) return NULL;
    if (strstr(cls, "kar98k") || strstr(cls, "kar98")) return "xmodel/weapon_kAr98";
    if (strstr(cls, "mp40")) return "xmodel/weapon_MP40";
    if (strstr(cls, "mp44")) return "xmodel/weapon_mp44";
    if (strstr(cls, "fg42")) return "xmodel/weapon_fg42";
    if (strstr(cls, "garand")) return "xmodel/weapon_M1Garand";
    if (strstr(cls, "carbine")) return "xmodel/weapon_M1Carbine";
    if (strstr(cls, "thompson")) return "xmodel/weapon_M1Carbine";
    if (strstr(cls, "bar")) return "xmodel/weapon_bar";
    if (strstr(cls, "springfield")) return "xmodel/weapon_springfield";
    if (strstr(cls, "enfield")) return "xmodel/weapon_enfield";
    if (strstr(cls, "bren")) return "xmodel/weapon_bren";
    if (strstr(cls, "sten")) return "xmodel/weapon_sten";
    if (strstr(cls, "ppsh")) return "xmodel/weapon_ppsh";
    if (strstr(cls, "mosin")) return "xmodel/weapon_mosinnagant";
    if (strstr(cls, "luger")) return "xmodel/weapon_luger";
    if (strstr(cls, "colt")) return "xmodel/weapon_colt45";
    return NULL;
}

static void sp_actor_attach_weapon(CodGame* g, CodActor* a, const char* cls) {
    const char* wmodel;
    CodEntState* es;
    if (!g || !a || a->has_weapon || !g->imp || g->imp->api_version < 22 || !g->imp->entity_attach) return;
    wmodel = sp_weapon_model_for_class(cls);
    if (!wmodel) return;
    if (g->imp->entity_attach(g->eng, a->entity, 1, wmodel, "tag_weapon_right")) {
        es = ent_state_find_or_add(g, a->entity);
        if (es && es->attach_count < 8) {
            int idx = es->attach_count++;
            snprintf(es->attachments[idx].model, sizeof(es->attachments[idx].model), "%s", wmodel);
            snprintf(es->attachments[idx].tag, sizeof(es->attachments[idx].tag), "tag_weapon_right");
            es->attachments[idx].ignore = 0;
            es->attachments[idx].ent_id = -1;
        }
        a->has_weapon = 1;
        if (g->runtime) {
            GscArgument hand = {.kind = GSC_NATIVE_STRING, .text = "right"};
            GscArgument gun = {.kind = GSC_NATIVE_STRING, .text = wmodel};
            gsc_runtime_set_entity_value(g->runtime, a->entity, "anim_gunHand", NULL, &hand);
            gsc_runtime_set_entity_value(g->runtime, a->entity, "anim_gunInHand", NULL, &gun);
        }
    }
}

static void sp_actor_detach_weapon(CodGame* g, CodActor* a) {
    int ai, removed = 0;
    CodEntState* es;
    if (!g || !a || !a->has_weapon) return;
    es = ent_state_find(g, a->entity);
    if (es) {
        for (ai = 0; ai < es->attach_count; ++ai) {
            if (native_name(es->attachments[ai].tag, "tag_weapon_right") ||
                native_name(es->attachments[ai].tag, "tag_weapon_left") ||
                !strncmp(es->attachments[ai].model, "xmodel/weapon_", 14)) {
                int k;
                for (k = ai; k + 1 < es->attach_count; ++k) es->attachments[k] = es->attachments[k + 1];
                es->attach_count--;
                removed = 1;
                ai--;
            }
        }
    }
    a->has_weapon = 0;
    if (removed && es && g->imp && g->imp->api_version >= 22 && g->imp->entity_attach) {
        g->imp->entity_attach(g->eng, a->entity, 2, "", "");
        for (ai = 0; ai < es->attach_count; ++ai) {
            char mpath[256], lpath[256], *p;
            snprintf(mpath, sizeof(mpath), "%s%s",
                     strncmp(es->attachments[ai].model, "xmodel/", 7) ? "xmodel/" : "", es->attachments[ai].model);
            if (!g->imp->entity_attach(g->eng, a->entity, 1, mpath, es->attachments[ai].tag)) {
                snprintf(lpath, sizeof(lpath), "%s", mpath);
                for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
                (void)g->imp->entity_attach(g->eng, a->entity, 1, lpath, es->attachments[ai].tag);
            }
        }
    }
    if (g->runtime) {
        GscArgument hand = {.kind = GSC_NATIVE_STRING, .text = "none"};
        gsc_runtime_set_entity_value(g->runtime, a->entity, "anim_gunHand", NULL, &hand);
    }
}

static const char* sp_weapon_name_for_class(const char* cls) {
    if (!cls || !cls[0]) return NULL;
    if (strstr(cls, "kar98k") || strstr(cls, "kar98")) return "kar98k";
    if (strstr(cls, "mp40")) return "mp40";
    if (strstr(cls, "mp44")) return "mp44";
    if (strstr(cls, "fg42")) return "fg42";
    if (strstr(cls, "garand")) return "m1garand";
    if (strstr(cls, "carbine")) return "m1carbine";
    if (strstr(cls, "thompson")) return "thompson";
    if (strstr(cls, "bar")) return "bar";
    if (strstr(cls, "springfield")) return "springfield";
    if (strstr(cls, "enfield")) return "enfield";
    if (strstr(cls, "bren")) return "bren";
    if (strstr(cls, "sten")) return "sten";
    if (strstr(cls, "ppsh")) return "ppsh";
    if (strstr(cls, "mosin")) return "mosin_nagant";
    if (strstr(cls, "luger")) return "luger";
    if (strstr(cls, "colt")) return "colt";
    return NULL;
}

static void sp_actor_damage(CodGame* g, CodActor* a, int dmg) {
    if (!g || !a || !a->active || a->dead || dmg <= 0) return;
    a->suppressed_until_ms = g->scene_now + 2000;
    a->health -= dmg;
    if (a->health <= 0) {
        float apos[3] = {0, 0, 0};
        unsigned ri;
        a->health = 0;
        a->dead = 1;
        a->has_goal = 0;
        a->scripted_anim = 0;
        a->scripted_anim_end_ms = 0;
        for (ri = 0; ri < sizeof(g->scene_roots) / sizeof(*g->scene_roots); ++ri)
            if (g->scene_roots[ri].clip && g->scene_roots[ri].entity == a->entity)
                g->scene_roots[ri].clip = NULL;
        for (ri = 0; ri < (unsigned)g->pending_notify_cap; ++ri)
            if (g->pending_notifies[ri].active && g->pending_notifies[ri].entity == a->entity)
                g->pending_notifies[ri].active = 0;
        {
            int ti;
            for (ti = 0; ti < 16; ++ti) {
                if (g->sp_turrets[ti].active && g->sp_turrets[ti].gunner == a->entity) {
                    int tid = g->sp_turrets[ti].entity;
                    g->sp_turrets[ti].firing = 0;
                    g->sp_turrets[ti].gunner = -1;
                    if (g->imp && g->imp->api_version >= 7 && g->imp->model_joint_angles && tid >= 0) {
                        float rest = -25.f;
                        int tj;
                        for (tj = 0; tj < g->turrets.count; ++tj)
                            if (g->turrets.guns[tj].id == tid) { rest = g->turrets.guns[tj].rest; break; }
                        g->imp->model_joint_angles(g->eng, tid, "mg01", rest, 0.f);
                    }
                    if (g->runtime && tid >= 0)
                        gsc_runtime_notify(g->runtime, tid, "turretownerchange", NULL, 0);
                }
            }
        }
        sp_set_actor_anim(g, a->entity, "cod/animations/death_stand_dropinplace.hxa");
        if (g->imp && g->imp->api_version >= 4 && g->imp->entity_state)
            g->imp->entity_state(g->eng, a->entity, -1, 0);
        /* CoD1 SP: dead soldiers detach their held weapon and drop it as a pickup (unless dropweapon == false). */
        sp_actor_detach_weapon(g, a);
        if (g->imp && g->imp->api_version >= 8 && g->imp->entity_transform && g->imp->entity_spawn &&
            g->imp->entity_transform(g->eng, a->entity, NULL, NULL, apos, NULL)) {
            int allow_drop = 1;
            if (g->runtime) {
                GscArgument dv;
                memset(&dv, 0, sizeof(dv));
                if (gsc_runtime_get_entity_value(g->runtime, a->entity, "dropweapon", NULL, &dv) &&
                    dv.kind == GSC_NATIVE_INT && dv.integer == 0)
                    allow_drop = 0;
            }
            if (allow_drop) {
                float wpos[3] = { apos[0] - 10.f, apos[1] - 6.f, apos[2] + 24.f };
                const char* cls = a->classname[0] ? a->classname : host_key(g, a->entity, "classname");
                const char* wname = sp_weapon_name_for_class(cls);
                if (wname && wname[0]) {
                    char wcls[96];
                    snprintf(wcls, sizeof(wcls), "weapon_%s", wname);
                    (void)g->imp->entity_spawn(g->eng, wcls, wpos);
                }
            }
        }
        if (g->runtime) gsc_runtime_notify(g->runtime, a->entity, "death", NULL, 0);
    }
}

static void sp_actor_run_aitype(CodGame* g, int ent, const char* cls, char precached[][96], int* precached_n, int max_precache, int run_precache) {
    char aipath[160];
    char* src = NULL;
    size_t sz = 0;
    int already = 0, k;
    if (!g || !g->runtime || !cls || strncmp(cls, "actor_", 6) != 0) return;
    snprintf(aipath, sizeof(aipath), "aitype/%s.gsc", cls + 6);
    if (!run_precache) {
        if (!gsc_runtime_start_loaded(g->runtime, aipath, "main", ent))
            host_error(g, "GSC could not start precached actor type");
        return;
    }
    if (precached && precached_n) {
        for (k = 0; k < *precached_n; ++k) {
            if (native_name(precached[k], aipath)) { already = 1; break; }
        }
    }
    if (g->linked_prepared) {
        if (!already) {
            if (precached && precached_n && *precached_n < max_precache)
                snprintf(precached[(*precached_n)++], 96, "%s", aipath);
            (void)gsc_runtime_start_loaded(g->runtime, aipath, "precache", -1);
        }
        if (ent >= 0)
            (void)gsc_runtime_start_loaded(g->runtime, aipath, "main", ent);
        return;
    }
    if (host_read(g, aipath, &src, &sz) && src && sz) {
        if (!already) {
            if (precached && precached_n && *precached_n < max_precache)
                snprintf(precached[(*precached_n)++], 96, "%s", aipath);
            gsc_runtime_start(g->runtime, aipath, src, sz, "precache", -1);
        }
        if (ent >= 0)
            gsc_runtime_start(g->runtime, aipath, src, sz, "main", ent);
        free(src);
    }
}

static int sp_actor_is_on_turret(const CodGame* g, int entity) {
    int ti;
    if (!g || entity < 0) return 0;
    for (ti = 0; ti < 16; ++ti)
        if (g->sp_turrets[ti].active && g->sp_turrets[ti].gunner == entity)
            return 1;
    return 0;
}

static void sp_actor_mount_turret(CodGame* g, int actor_ent, int turret_ent, int auto_fire, int notify_change) {
    const char* to;
    const char* ta;
    float tpos[3] = {0, 0, 0}, tang[3] = {0, 0, 0}, gpos[3] = {0, 0, 0};
    CodActor* ga;
    CodSpTurretFire* tf;
    if (!g || actor_ent < 0 || turret_ent < 0) return;
    ga = actor_find_or_add(g, actor_ent);
    if (ga) {
        ga->has_goal = 0;
        ga->has_final_goal = 0;
        ga->route_waypoint = 0;
        ga->investigating = 0;
        sp_actor_detach_weapon(g, ga);
    }
    to = host_key(g, turret_ent, "origin");
    ta = host_key(g, turret_ent, "angles");
    if (to && sscanf(to, "%f %f %f", &tpos[0], &tpos[1], &tpos[2]) == 3 &&
        g->imp && g->imp->api_version >= 8 && g->imp->entity_transform) {
        float yr, cur[3] = {0, 0, 0}, tag_pos[3] = {0, 0, 0};
        int have_tag = 0;
        if (ta) sscanf(ta, "%f %f %f", &tang[0], &tang[1], &tang[2]);
        if (g->imp->api_version >= 23 && g->imp->entity_tag_transform &&
            g->imp->entity_tag_transform(g->eng, turret_ent, "tag_player", tag_pos, NULL)) {
            memcpy(gpos, tag_pos, sizeof(gpos));
            /* The mount tag can be at stock height. Only accept nearby
             * walkable support, never a floor a whole storey below. */
            if (g->imp->trace) {
                float f = 1.f, nx = 0.f, ny = 0.f, nz = 0.f;
                float top = tag_pos[2] + 8.f, bottom = tag_pos[2] - 64.f;
                int solid = g->imp->trace(g->eng, tag_pos[0], tag_pos[1], top,
                    tag_pos[0], tag_pos[1], bottom,
                    -10.f, -10.f, 0.f, 10.f, 10.f, 8.f, 17, &f, &nx, &ny, &nz);
                if (!solid && f >= 0.f && f < 1.f && nz >= .55f)
                    gpos[2] = top + (bottom - top) * f;
            }
            have_tag = 1;
        }
        if (!have_tag) {
            yr = tang[1] * 0.0174532925f;
            gpos[0] = tpos[0] - cosf(yr) * 32.f;
            gpos[1] = tpos[1] - sinf(yr) * 32.f;
            /* Align gunner feet so standMG42gunner hands (~44u above feet) grip the stock. */
            gpos[2] = tpos[2] - 44.f;
            if (g->imp->entity_transform(g->eng, actor_ent, NULL, NULL, cur, NULL)) {
                float dx = cur[0] - tpos[0], dy = cur[1] - tpos[1];
                if (dx*dx + dy*dy < 80.f*80.f && cur[2] < tpos[2] - 10.f && cur[2] > tpos[2] - 64.f)
                    gpos[2] = cur[2];
            }
        }
        g->imp->entity_transform(g->eng, actor_ent, gpos, tang, NULL, NULL);
        if (g->imp->api_version >= 7 && g->imp->model_joint_angles)
            g->imp->model_joint_angles(g->eng, turret_ent, "mg01", 0.f, 0.f);
    }
    tf = sp_turret_find_or_add(g, turret_ent);
    if (tf) {
        tf->gunner = actor_ent;
        if (g->runtime) gsc_runtime_notify(g->runtime, turret_ent, "turretownerchange", NULL, 0);
        if (auto_fire) {
            tf->firing = 1;
            tf->manual_mode = 0;
            tf->next_snd_ms = g->scene_now + 400;
            sp_set_actor_anim(g, actor_ent, "cod/animations/standMG42gunner_fire_forward_15down.hxa");
            if (notify_change) schedule_notify(g, turret_ent, 100, "turretstatechange");
        } else {
            sp_set_actor_anim(g, actor_ent, "cod/animations/standMG42gunner_aim_forward_15down.hxa");
        }
    }
}

static void sp_actor_check_auto_turret(CodGame* g, int actor_ent, const char* tgt, int notify_change) {
    int nids[4], nn;
    if (!g || actor_ent < 0 || !tgt || !tgt[0]) return;
    nn = host_find(g, "targetname", tgt, nids, 4);
    if (nn <= 0) return;
    {
        const char* ntgt = host_key(g, nids[0], "target");
        if (ntgt && ntgt[0]) {
            int tids[4], tn = host_find(g, "targetname", ntgt, tids, 4);
            if (tn > 0) {
                const char* tcls = host_key(g, tids[0], "classname");
                if (tcls && (native_name(tcls, "misc_mg42") || native_name(tcls, "misc_turret")))
                    sp_actor_mount_turret(g, actor_ent, tids[0], notify_change, notify_change);
            }
        }
    }
}

static void sp_actors_init(CodGame* g) {
    int ids[8192], n, i;
    char precached[64][96];
    int precached_n = 0;
    if (!g || !g->singleplayer) return;
    /* CoD1 SP runs animscripts/init.gsc::main() once per level to set anim.PutGunInHand etc. */
    if (g->runtime) {
        if (g->linked_prepared) {
            (void)gsc_runtime_start_loaded(g->runtime, "animscripts/init.gsc", "main", -1);
        } else {
            char* init_src = NULL;
            size_t init_sz = 0;
            if (host_read(g, "animscripts/init.gsc", &init_src, &init_sz) && init_src && init_sz) {
                gsc_runtime_start(g->runtime, "animscripts/init.gsc", init_src, init_sz, "main", -1);
                free(init_src);
            }
        }
    }
    g->path_count = 0;
    n = host_find(g, "", "", ids, 8192);
    for (i = 0; i < n; ++i) {
        const char* cls = host_key(g, ids[i], "classname");
        const char* sf;
        if (cls && strncmp(cls, "node_", 5) == 0) {
            /* Global CoD1/idTech3 convention: drop all node_* origins onto the
             * floor (+0.125u DIST_EPSILON) so runtime node.origin matches retail. */
            float npos[3] = {0, 0, 0};
            int have_pos = 0;
            if (g->imp && g->imp->entity_transform &&
                g->imp->entity_transform(g->eng, ids[i], NULL, NULL, npos, NULL)) {
                have_pos = 1;
            } else if (sscanf(host_key(g, ids[i], "origin"), "%f %f %f", npos, npos + 1, npos + 2) == 3 &&
                       isfinite(npos[0]) && isfinite(npos[1]) && isfinite(npos[2])) {
                have_pos = 1;
            }
            if (have_pos && g->imp && g->imp->trace && g->imp->entity_transform) {
                float gf = 1.f, gnx = 0.f, gny = 0.f, gnz = 0.f;
                int gsolid = g->imp->trace(g->eng, npos[0], npos[1], npos[2] + 8.f,
                                           npos[0], npos[1], npos[2] - 96.f,
                                           0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
                                           1, &gf, &gnx, &gny, &gnz);
                if (!gsolid && isfinite(gf) && gf < 1.f && gnz >= 0.55f) {
                    npos[2] = (npos[2] + 8.f) - 104.f * gf + 0.125f;
                    g->imp->entity_transform(g->eng, ids[i], npos, NULL, NULL, NULL);
                }
            }
            /* CoD1 cod.def (#36-52): DONT_LINK (spawnflags bit 0) excludes a node from navigation,
             * except negotiation_begin/end which are always part of navigation. */
            if (g->path_count < 4096) {
                int is_neg = (native_name(cls, "node_negotiation_begin") || native_name(cls, "node_negotiation_end"));
                int dont_link = (!is_neg && (atoi(host_key(g, ids[i], "spawnflags")) & 1));
                if (!dont_link && have_pos) {
                    memcpy(g->path_points[g->path_count], npos, sizeof(npos));
                    ++g->path_count;
                }
            }
            continue;
        }
        CodActor* a;
        if (!cls) continue;
        if (strncmp(cls, "actor_", 6) != 0) continue;
        sf = host_key(g, ids[i], "spawnflags");
        if (sf && (atoi(sf) & 1)) {
            /* Spawner templates are invisible blueprints in CoD1; hide them so they never
             * appear as headless/duplicate static soldiers alongside spawned actors. */
            if (g->imp && g->imp->api_version >= 4 && g->imp->entity_state)
                g->imp->entity_state(g->eng, ids[i], 0, 0);
            /* Precache spawner template aitype (heads/helmets/bodies) during map precache phase
             * so later stalingradSpawn()/doSpawn() actors have valid attached head/helmet models. */
            sp_actor_run_aitype(g, -1, cls, precached, &precached_n, 64, 1);
            continue; /* spawner template */
        }
        a = actor_find_or_add(g, ids[i]);
        if (a) {
            a->team = (strncmp(cls, "actor_axis_", 11) == 0) ? 2 : 1;
            snprintf(a->classname, sizeof(a->classname), "%s", cls);
        }
        actor_drop_to_floor(g, ids[i]);
        /* CoD1 engine auto-assigns actors whose target pathnode targets a misc_mg42 to man that turret. */
        sp_actor_check_auto_turret(g, ids[i], host_key(g, ids[i], "target"), 0);
        {
            CodEntState* es = ent_state_find(g, ids[i]);
            if (a && (!es || es->attach_count == 0) && g->runtime)
                sp_actor_run_aitype(g, ids[i], cls, precached, &precached_n, 64, 1);
        }
        if (a && g->runtime)
            (void)gsc_runtime_start_loaded(g->runtime, "animscripts/init.gsc", "main", ids[i]);
    }
    if (g->runtime) {
        int pass;
        for (pass = 0; pass < 64; ++pass) {
            int used = gsc_runtime_tick(g->runtime, 0, 200000);
            if (!gsc_runtime_loading_pending(g->runtime) || !used) break;
        }
    }
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        if (g->actors[i].active && !g->actors[i].has_weapon && !sp_actor_is_on_turret(g, g->actors[i].entity))
            sp_actor_attach_weapon(g, &g->actors[i], g->actors[i].classname);
    }
}

static CodEntLink* sp_ent_link_find(CodGame* g, int child);

static float sp_dist_sq(const float* a, const float* b) {
    float x=a[0]-b[0], y=a[1]-b[1];
    return x*x+y*y;
}

#include "sp_paths.inc"
#include "sp_grenades.inc"

#define SP_AI_CLIP_MASK 49 /* CONTENTS_SOLID(1) | CONTENTS_PLAYERCLIP(16) | CONTENTS_MONSTERCLIP(32) */

/* Authored path nodes sit above the floor. Resolve feet before testing a
 * corridor, and size the swept hull to the actor's stance so crouched/prone
 * soldiers clear pipes/barbed wire while standing soldiers clear doorways. */
static int sp_walk_clear(CodGame* g, const float* a, const float* b, int stance) {
    float f=1, x,y,z;
    float z_base = (stance == 2) ? 8.f : (stance == 1) ? 12.f : 20.f;
    float box_h  = (stance == 2) ? 16.f : (stance == 1) ? 28.f : 40.f;
    float max_dz = fminf(240.f, fmaxf(48.f, sqrtf(sp_dist_sq(a, b)) * 0.65f));
    return fabsf(a[2]-b[2]) <= max_dz && !sp_path_blocked(g,a,b,stance) &&
        !g->imp->trace(g->eng,a[0],a[1],a[2]+z_base,b[0],b[1],b[2]+z_base,
                       -10,-10,0,10,10,box_h,SP_AI_CLIP_MASK,&f,&x,&y,&z) && f>=1.f;
}

/* Search the local room/courtyard/house path graph. Recheck edges against live doors
 * each time a waypoint is selected. Never move an actor through a brush. */
static int sp_route_step(CodGame* g,const float* cur,const float* goal,int stance,float* step) {
    float target[3]={goal[0],goal[1],goal[2]};
    float floor=1,nx,ny,nz;
    if(!g->imp->trace(g->eng,goal[0],goal[1],goal[2]+8,goal[0],goal[1],goal[2]-96,
                      0,0,0,0,0,0,17,&floor,&nx,&ny,&nz) && floor<1 && nz>=.55f)
        target[2]=goal[2]+8-104*floor;
    float nodes[256][3], best=FLT_MAX;
    int first[256], queue[256], n=0, head=0, tail=0, chosen=-1;
    if (sp_walk_clear(g,cur,target,stance)) { memcpy(step,target,3*sizeof(float)); return 1; }
    for(int i=0;i<g->path_count && n<256;i++) {
        const float* p=g->path_points[i];
        float f=1,x,y,z;
        if(sp_dist_sq(cur,p)>1600*1600 || fabsf(cur[2]-p[2])>260) continue;
        if(g->imp->trace(g->eng,p[0],p[1],p[2]+8,p[0],p[1],p[2]-96,
                         0,0,0,0,0,0,17,&f,&x,&y,&z) || f>=1 || z<.55f) continue;
        nodes[n][0]=p[0]; nodes[n][1]=p[1]; nodes[n][2]=p[2]+8-104*f;
        first[n]=-1;
        float d=sp_dist_sq(cur,p);
        if(d>12*12 && d<360*360 && sp_walk_clear(g,cur,nodes[n],stance)) {
            first[n]=n;
            queue[tail++]=n;
        }
        ++n;
    }
    int nearest=-1;
    float remaining=sp_dist_sq(cur,target);
    while(head<tail) {
        int i=queue[head++];
        float d=sp_dist_sq(nodes[i],target);
        if(d+16*16<remaining) { nearest=first[i]; remaining=d; }
        if(d<best && d<360*360 && sp_walk_clear(g,nodes[i],target,stance)){
            chosen=first[i]; best=d;
        }
        for(int j=0;j<n;j++) {
            if(first[j]>=0 || sp_dist_sq(nodes[i],nodes[j])>360*360 ||
                !sp_walk_clear(g,nodes[i],nodes[j],stance)) continue;
            first[j]=first[i];
            queue[tail++]=j;
        }
    }
    if(chosen<0) chosen=nearest;
    if(chosen<0)return 0;
    memcpy(step,nodes[chosen],sizeof(nodes[0]));
    return 1;
}

static int sp_chain_destination(CodGame* g,CodActor* a,const float* player,float* target) {
    float points[128][3], nearest=FLT_MAX;
    int ids[128], head=0, count=0, front=0, si, offset=(int)(a-g->actors)%4;
    GscArgument v;
    if (g->friendly_chain_start_count > 0) {
        for (si = 0; si < g->friendly_chain_start_count && count < 128; ++si) {
            int sid = g->friendly_chain_starts[si];
            if (sid < 0) continue;
            if (!g->imp->entity_transform(g->eng, sid, NULL, NULL, points[count], NULL)) continue;
            float d = sp_dist_sq(player, points[count]);
            if (d < nearest) { nearest = d; front = count; }
            ids[count++] = sid;
        }
    } else if (g->friendly_chain_node >= 0) {
        if (g->imp->entity_transform(g->eng, g->friendly_chain_node, NULL, NULL, points[0], NULL)) {
            nearest = sp_dist_sq(player, points[0]);
            ids[0] = g->friendly_chain_node;
            count = 1;
        }
    }
    if (!count) return 0;
    /* Traverse all matching targets from every chain start in BFS order so neither
     * multi-start triggers (burnville:auto681) nor internal cover branches (pathfinder:auto1445)
     * can truncate the chain regardless of entity lookup order. */
    while (head < count && count < 128) {
        int cur_id = ids[head++];
        const char* name = host_key(g, cur_id, "target");
        int next_ids[16], nn, ni, k;
        if (!name || !*name) continue;
        nn = host_find(g, "targetname", name, next_ids, 16);
        for (ni = 0; ni < nn && count < 128; ++ni) {
            int nid = next_ids[ni], seen = 0;
            for (k = 0; k < count; ++k) if (ids[k] == nid) { seen = 1; break; }
            if (seen) continue;
            if (!g->imp->entity_transform(g->eng, nid, NULL, NULL, points[count], NULL)) continue;
            float d = sp_dist_sq(player, points[count]);
            if (d < nearest) { nearest = d; front = count; }
            ids[count++] = nid;
        }
    }
    if(gsc_runtime_get_entity_value(g->runtime,a->entity,"followmin",NULL,&v) &&
       (v.kind==GSC_NATIVE_INT || v.kind==GSC_NATIVE_FLOAT)) {
        double low=v.kind==GSC_NATIVE_INT?v.integer:v.number;
        if(low>=-64 && low<=64) {
            offset=(int)low;
            if(gsc_runtime_get_entity_value(g->runtime,a->entity,"followmax",NULL,&v) &&
               (v.kind==GSC_NATIVE_INT || v.kind==GSC_NATIVE_FLOAT)) {
                double high=v.kind==GSC_NATIVE_INT?v.integer:v.number;
                if(high>=low && high<=64) offset+=(int)(a-g->actors)%((int)high-offset+1);
            }
        }
    }
    if (count <= 8 && offset < -2) offset = -2;
    int index=front+offset;
    if(index<0)index=0;
    if(index>=count)index=count-1;
    memcpy(target,points[index],sizeof(points[0]));
    return 1;
}

static void sp_resume_actor(CodGame* g, CodActor* a) {
    GscArgument pose;
    a->scripted_anim=0;
    a->shot_end_ms=0;
    if(a->dead || sp_ent_link_find(g,a->entity))return;
    if(gsc_runtime_get_entity_value(g->runtime,a->entity,"anim_pose",NULL,&pose) &&
       pose.kind==GSC_NATIVE_STRING && pose.text) {
        if(native_name(pose.text,"prone"))a->stance=2;
        else if(native_name(pose.text,"crouch"))a->stance=1;
        else if(native_name(pose.text,"stand"))a->stance=0;
    }
    sp_set_actor_anim(g,a->entity,sp_actor_anim_for_state(a->stance,a->has_goal));
}

static void actors_and_notifies_tick(CodGame* g, int now) {
    int i;
    if (!g || !g->runtime) return;
    for (i = 0; i < g->pending_notify_cap; ++i) {
        if (g->pending_notifies[i].active && now >= g->pending_notifies[i].fire_ms) {
            int ent = g->pending_notifies[i].entity;
            char ev[64], note_buf[64];
            snprintf(ev, sizeof(ev), "%s", g->pending_notifies[i].event);
            snprintf(note_buf, sizeof(note_buf), "%s", g->pending_notifies[i].note);
            g->pending_notifies[i].active = 0;
            if (note_buf[0]) {
                GscArgument note = {.kind = GSC_NATIVE_STRING, .text = note_buf};
                scene_trace(g, ev, note.text, ent);
                gsc_runtime_notify(g->runtime, ent, ev, &note, 1);
            }
            else gsc_runtime_notify(g->runtime, ent, ev, NULL, 0);
        }
    }
    if (!g->singleplayer || !g->imp || g->imp->api_version < 8 || !g->imp->entity_transform) return;
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        CodActor* a = &g->actors[i];
        float cur[3], ang[3] = {0, 0, 0}, dx, dy, dz, dist, step, dt;
        int is_ladder = (a->traverse_mode == 2 || a->traverse_mode == 3);
        if (!a->active || a->dead) continue;
        if (g->imp->entity_transform(g->eng, a->entity, NULL, NULL, cur, ang)) {
            if (!a->diag_pos_valid) {
                memcpy(a->diag_last_pos, cur, sizeof(cur));
                a->diag_pos_valid = 1;
                a->diag_last_move_ms = now;
            } else {
                float mdx = cur[0] - a->diag_last_pos[0];
                float mdy = cur[1] - a->diag_last_pos[1];
                float mdz = cur[2] - a->diag_last_pos[2];
                if (mdx*mdx + mdy*mdy + mdz*mdz > 0.25f) {
                    memcpy(a->diag_last_pos, cur, sizeof(cur));
                    a->diag_last_move_ms = now;
                }
            }
        }
        {
            const CodEntState* es = ent_state_find(g, a->entity);
            if ((es && es->fake_ai) || !a->has_goal || a->anim_mode >= SP_ANIM_NO_PHYSICS || sp_ent_link_find(g, a->entity) ||
                (a->scripted_anim && now < a->scripted_anim_end_ms)) continue;
        }
        dt = (float)(now - a->last_tick_ms) * 0.001f;
        a->last_tick_ms = now;
        if (dt <= 0.f || dt > 0.25f) continue;
        if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, cur, ang)) {
            a->has_goal = 0;
            continue;
        }
        dx = a->goal_pos[0] - cur[0];
        dy = a->goal_pos[1] - cur[1];
        dz = a->goal_pos[2] - cur[2];
        dist = is_ladder ? sqrtf(dx * dx + dy * dy + dz * dz) : sqrtf(dx * dx + dy * dy);
        if (dist + 1.0f < a->diag_goal_last_dist) {
            a->diag_goal_last_dist = dist;
            a->diag_goal_progress_ms = now;
            a->diag_nav_blocked = 0;
        }
        step = (is_ladder ? 95.f : a->speed) * dt;
        float arrive_rad = 12.f;
        if (!is_ladder && a->traverse_mode == 0 && !a->route_waypoint && g->runtime &&
            !(a->goal_node >= 0 && native_name(host_key(g, a->goal_node, "classname"), "node_negotiation_begin"))) {
            GscArgument rv;
            memset(&rv, 0, sizeof(rv));
            if (gsc_runtime_get_entity_value(g->runtime, a->entity, "goalradius", NULL, &rv) &&
                (rv.kind == GSC_NATIVE_INT || rv.kind == GSC_NATIVE_FLOAT)) {
                float gr = (rv.kind == GSC_NATIVE_INT) ? (float)rv.integer : (float)rv.number;
                if (isfinite(gr) && gr > 12.f) arrive_rad = fminf(gr, 96.f);
            }
        }
        if ((dist <= step || dist < arrive_rad) &&
            (is_ladder || a->traverse_mode || !g->imp->trace || dist < 0.01f ||
             sp_walk_clear(g, cur, (float[3]){a->goal_pos[0], a->goal_pos[1], cur[2]}, a->stance))) {
            if (dist < 12.f || is_ladder || a->traverse_mode) {
                cur[0] = a->goal_pos[0];
                cur[1] = a->goal_pos[1];
                if (is_ladder || a->traverse_mode == 1) cur[2] = a->goal_pos[2];
            }
            if (a->has_goal_yaw && !a->route_waypoint) ang[1] = a->goal_yaw;
            g->imp->entity_transform(g->eng, a->entity, cur, ang, NULL, NULL);
            if (!is_ladder) actor_drop_to_floor(g, a->entity);
            if (a->route_waypoint && a->has_final_goal) {
                float wp[3];
                float fdx = a->final_goal_pos[0] - cur[0], fdy = a->final_goal_pos[1] - cur[1];
                if (fdx * fdx + fdy * fdy < arrive_rad * arrive_rad &&
                    sp_walk_clear(g, cur, (float[3]){a->final_goal_pos[0], a->final_goal_pos[1], cur[2]}, a->stance)) {
                    a->has_final_goal = 0;
                    a->route_waypoint = 0;
                    a->has_goal = 0;
                    sp_set_actor_anim(g, a->entity, sp_actor_anim_for_state(a->stance, 0));
                    if (!a->investigating) gsc_runtime_notify(g->runtime, a->entity, "goal", NULL, 0);
                    a->investigating = 0;
                } else if (g->imp->trace && sp_route_step(g, cur, a->final_goal_pos, a->stance, wp)) {
                    float wdx = wp[0] - a->final_goal_pos[0], wdy = wp[1] - a->final_goal_pos[1];
                    memcpy(a->goal_pos, wp, sizeof(wp));
                    a->route_waypoint = (wdx * wdx + wdy * wdy > 16.f);
                    if (!a->route_waypoint) a->has_final_goal = 0;
                    a->scripted_anim = 0;
                a->scripted_anim_end_ms = 0;
                a->has_goal = 1;
                } else {
                    memcpy(a->goal_pos, a->final_goal_pos, sizeof(a->goal_pos));
                    a->has_final_goal = 0;
                    a->route_waypoint = 0;
                    a->scripted_anim = 0;
                a->scripted_anim_end_ms = 0;
                a->has_goal = 1;
                }
                continue;
            }
            if (a->goal_node >= 0 && native_name(host_key(g, a->goal_node, "classname"), "node_negotiation_begin")) {
                const char* ascr = host_key(g, a->goal_node, "animscript");
                if (ascr && native_name(ascr, "wall_dive")) a->next_traverse = 1;
                else if (ascr && native_name(ascr, "ladder_up")) a->next_traverse = 2;
                else if (ascr && native_name(ascr, "ladder_down")) a->next_traverse = 3;
                else a->next_traverse = 0;
            }
            a->traverse_mode = 0;
            sp_set_actor_anim(g, a->entity, sp_actor_anim_for_state(a->stance, 0));
            a->has_goal = 0;
            a->has_final_goal = 0;
            if(!a->investigating && !a->route_waypoint)
                gsc_runtime_notify(g->runtime, a->entity, "goal", NULL, 0);
            a->investigating=a->route_waypoint=0;
        } else {
            step=fminf(step,dist);
            float next_x = cur[0] + (dx / dist) * step;
            float next_y = cur[1] + (dy / dist) * step;
            if (!is_ladder && a->traverse_mode != 1 && g->imp->trace) {
                /* A gate can close after this route was selected. Wait for
                 * reconnection or take a detour, without a false goal event. */
                float candidate[3] = {next_x,next_y,cur[2]};
                if (sp_path_blocked(g,cur,candidate,a->stance)) {
                    if (now >= a->next_route_ms && !a->route_waypoint) {
                        float wp[3];
                        a->next_route_ms = now + 250;
                        if (sp_route_step(g,cur,a->goal_pos,a->stance,wp) &&
                            sp_dist_sq(wp,a->goal_pos)>16.f) {
                            memcpy(a->final_goal_pos,a->goal_pos,sizeof(a->final_goal_pos));
                            memcpy(a->goal_pos,wp,sizeof(wp));
                            a->has_final_goal = a->route_waypoint = 1;
                        }
                    }
                    continue;
                }
                float hf = 1.f, hnx = 0.f, hny = 0.f, hnz = 0.f;
                float z_base = (a->stance == 2) ? 8.f : (a->stance == 1) ? 12.f : 24.f;
                float box_h  = (a->stance == 2) ? 16.f : (a->stance == 1) ? 28.f : 40.f;
                int start_solid = g->imp->trace(
                    g->eng, cur[0], cur[1], cur[2] + z_base, next_x, next_y, cur[2] + z_base,
                    -10.f, -10.f, 0.f, 10.f, 10.f, box_h, SP_AI_CLIP_MASK, &hf, &hnx, &hny, &hnz);
                if (start_solid || (isfinite(hf) && hf < 1.f)) {
                    {
                        /* Blocked by a wall/solid/monsterclip brush: attempt wall slide, otherwise reroute.
                         * Never auto-vault outdoor walls without an explicit node_negotiation_begin. */
                        float mvx = next_x - cur[0], mvy = next_y - cur[1];
                        float dot = mvx * hnx + mvy * hny;
                        float slx = cur[0] + (mvx - dot * hnx);
                        float sly = cur[1] + (mvy - dot * hny);
                        float sf = 1.f, snx = 0.f, sny = 0.f, snz = 0.f;
                        int slide_solid = 1;
                        if (!start_solid && (slx - cur[0]) * (slx - cur[0]) + (sly - cur[1]) * (sly - cur[1]) > 0.04f) {
                            slide_solid = g->imp->trace(
                                g->eng, cur[0], cur[1], cur[2] + z_base, slx, sly, cur[2] + z_base,
                                -10.f, -10.f, 0.f, 10.f, 10.f, box_h, SP_AI_CLIP_MASK, &sf, &snx, &sny, &snz);
                        }
                        if (!slide_solid && isfinite(sf) && sf >= 0.5f) {
                            next_x = cur[0] + (slx - cur[0]) * sf;
                            next_y = cur[1] + (sly - cur[1]) * sf;
                        } else if (!start_solid && isfinite(hf) && hf > 0.05f) {
                            next_x = cur[0] + mvx * (hf * 0.85f);
                            next_y = cur[1] + mvy * (hf * 0.85f);
                        } else {
                            float wp[3];
                            const float* dest = a->has_final_goal ? a->final_goal_pos : a->goal_pos;
                            if (!a->route_waypoint && g->imp->trace && sp_route_step(g, cur, dest, a->stance, wp)) {
                                float wdx = wp[0] - a->goal_pos[0], wdy = wp[1] - a->goal_pos[1];
                                if (wdx * wdx + wdy * wdy > 16.f) {
                                    if (!a->has_final_goal) {
                                        memcpy(a->final_goal_pos, a->goal_pos, sizeof(a->final_goal_pos));
                                        a->has_final_goal = 1;
                                    }
                                    memcpy(a->goal_pos, wp, sizeof(wp));
                                    a->route_waypoint = 1;
                                    continue;
                                }
                            }
                            sp_set_actor_anim(g, a->entity, sp_actor_anim_for_state(a->stance, 0));
                            a->has_goal = 0;
                            /* Only the unobstructed arrival branch may signal goal. */
                            a->has_final_goal = 0;
                            a->route_waypoint = 0;
                            a->investigating = 0;
                            scene_trace(g,"blocked goal",a->classname,a->entity);
                            continue;
                        }
                    }
                }
            }
            cur[0] = next_x;
            cur[1] = next_y;
            if (is_ladder) {
                cur[2] += (dz / dist) * step;
            } else if (a->traverse_mode == 1) {
                /* Low-wall vault arc: smooth horizontal travel with a small vault lift, no floor snap. */
                float tdx = a->goal_pos[0] - a->goal_start[0], tdy = a->goal_pos[1] - a->goal_start[1];
                float total = sqrtf(tdx * tdx + tdy * tdy);
                float frac = (total > 1.f) ? (1.f - dist / total) : 0.5f;
                if (frac < 0.f) frac = 0.f;
                if (frac > 1.f) frac = 1.f;
                cur[2] = a->goal_start[2] + (a->goal_pos[2] - a->goal_start[2]) * frac + sinf(frac * 3.14159265f) * 20.f;
            } else if (g->imp->trace && a->anim_mode == SP_ANIM_NORMAL) {
                float f = 1.f, nx = 0.f, ny = 0.f, nz = 0.f;
                g->imp->trace(g->eng, cur[0], cur[1], cur[2] + 28.f, cur[0], cur[1], cur[2] - 96.f,
                              -10.f, -10.f, 0.f, 10.f, 10.f, 48.f, 17, &f, &nx, &ny, &nz);
                if (isfinite(f) && f >= 0.f && f < 1.f && nz >= 0.55f)
                    cur[2] = (cur[2] + 28.f) - 124.f * f;
            }
            if (!a->hold_yaw && dx * dx + dy * dy > 1.f) ang[1] = atan2f(dy, dx) * 57.2957795f;
            g->imp->entity_transform(g->eng, a->entity, cur, ang, NULL, NULL);
            actor_sync_attachments(g, a, cur, ang);
        }
    }
    /* SP enemy (axis) combat AI: acquire player in line-of-sight, face, fire, and deal damage. */
    if (g->imp->api_version >= 6 && g->imp->player_view && g->imp->trace) {
        hxSGPlayerView pv;
        if (g->imp->player_view(g->eng, 0, &pv) && pv.health > 0) {
            for (i = 0; i < COD_MAX_ACTORS; ++i) {
                CodActor* a = &g->actors[i];
                float cur[3], ang[3] = {0, 0, 0}, dx, dy, dz, dist2, f = 1.f, nx = 0, ny = 0, nz = 0;
                if (!a->active || a->dead || a->anim_mode >= SP_ANIM_NO_PHYSICS) continue;
                if (a->scripted_anim) {
                    if (now >= a->scripted_anim_end_ms) {
                        sp_resume_actor(g,a);
                    } else continue;
                }
                if (sp_ent_link_find(g, a->entity) != NULL) continue;
                /* General CoD1 setGoalEntity(ent) + SetFriendlyChain / trigger_friendlychain + goalradius. */
                if (a->shot_end_ms && now >= a->shot_end_ms) {
                    a->shot_end_ms=0;
                    if(!a->has_goal) {
                        const char* aim = a->stance==2 ? "cod/animations/prone_aim_idle.hxa"
                                        : a->stance==1 ? "cod/animations/crouch_aim_straight.hxa"
                                                       : "cod/animations/stand_aim_straight.hxa";
                        sp_set_actor_anim(g, a->entity, aim);
                    }
                }
                if (a->goal_entity != -1 && !a->has_goal && now>=a->next_route_ms) {
                    a->next_route_ms=now+350;
                    float target[3] = {0, 0, 0};
                    int have_target = 0;
                    float goal_rad = 256.f;
                    if (g->runtime) {
                        GscArgument rv;
                        memset(&rv, 0, sizeof(rv));
                        if (gsc_runtime_get_entity_value(g->runtime, a->entity, "goalradius", NULL, &rv) &&
                            (rv.kind == GSC_NATIVE_INT || rv.kind == GSC_NATIVE_FLOAT)) {
                            float gr = (rv.kind == GSC_NATIVE_INT) ? (float)rv.integer : (float)rv.number;
                            if (isfinite(gr) && gr >= 16.f && gr <= 4096.f) goal_rad = gr;
                        }
                    }
                    if (a->goal_entity <= -3 && -3 - a->goal_entity < COD_CLIENTS &&
                        a->team == 1 && g->friendly_chain_node >= 0) {
                        have_target=sp_chain_destination(g,a,pv.origin,target);
                        if (have_target) goal_rad=fminf(goal_rad,64.f);
                    }
                    if (!have_target && a->goal_entity <= -3 && -3 - a->goal_entity < COD_CLIENTS) {
                        hxSGPlayerView gpv;
                        if (g->imp->player_view(g->eng, -3 - a->goal_entity, &gpv)) {
                            memcpy(target, gpv.origin, sizeof(target));
                            have_target = 1;
                        }
                    } else if (a->goal_entity >= 0 && !atoi(host_key(g, a->goal_entity, "_hx_deleted"))) {
                        if (g->imp->entity_transform(g->eng, a->goal_entity, NULL, NULL, target, NULL))
                            have_target = 1;
                    }
                    if (have_target && g->imp->entity_transform(g->eng, a->entity, NULL, NULL, cur, ang)) {
                        float tdx = target[0] - cur[0], tdy = target[1] - cur[1];
                        if (tdx * tdx + tdy * tdy > goal_rad * goal_rad) {
                            const unsigned index = (unsigned)(a - g->actors);
                            const float angle = (float)(index % 8u) * 0.78539816f;
                            const float spread = fminf(goal_rad * 0.45f, 72.f);
                            a->goal_pos[0] = target[0] + cosf(angle) * spread;
                            a->goal_pos[1] = target[1] + sinf(angle) * spread;
                            a->goal_pos[2] = target[2];
                            a->route_waypoint=0;
                            a->has_final_goal=0;
                            if (a->team==1 && tdx*tdx+tdy*tdy<2400*2400) {
                                float next[3];
                                int found=sp_route_step(g,cur,a->goal_pos,a->stance,next);
                                if(!found)found=sp_route_step(g,cur,target,a->stance,next);
                                if(found){
                                    a->route_waypoint=sp_dist_sq(next,target)>goal_rad*goal_rad;
                                    if (a->route_waypoint) {
                                        memcpy(a->final_goal_pos, target, sizeof(a->final_goal_pos));
                                        a->has_final_goal = 1;
                                    }
                                    memcpy(a->goal_pos,next,sizeof(next));
                                }
                                if (a->route_waypoint) scene_trace(g,"follow waypoint",a->classname,a->entity);
                            }
                            a->goal_start[0] = cur[0]; a->goal_start[1] = cur[1]; a->goal_start[2] = cur[2];
                            a->scripted_anim = 0;
                a->scripted_anim_end_ms = 0;
                a->has_goal = 1;
                            a->has_goal_yaw = 0;
                            a->speed = 165.f;
                            a->last_tick_ms = now;
                            sp_set_actor_anim(g, a->entity, sp_actor_anim_for_state(a->stance, 1));
                        }
                    }
                }
                if (sp_actor_is_on_turret(g, a->entity)) continue;
                if (a->team == 1 && !a->has_goal) {
                    /* Allied SP combat AI: acquire nearest visible living axis enemy and engage. */
                    int bi, best_i = -1;
                    float best_d2 = 1400.f * 1400.f;
                    float bpos[3] = {0, 0, 0};
                    if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, cur, ang)) continue;
                    for (bi = 0; bi < COD_MAX_ACTORS; ++bi) {
                        CodActor* b = &g->actors[bi];
                        float ep[3] = {0, 0, 0}, edx, edy, edz, ed2, ef = 1.f;
                        if (!b->active || b->dead || b->team != 2 || b->scripted_anim) continue;
                        if (!g->imp->entity_transform(g->eng, b->entity, NULL, NULL, ep, NULL)) continue;
                        edx = ep[0] - cur[0]; edy = ep[1] - cur[1]; edz = (ep[2] + 48.f) - (cur[2] + 54.f);
                        ed2 = edx*edx + edy*edy + edz*edz;
                        if (ed2 >= best_d2 || ed2 < 1.f) continue;
                        g->imp->trace(g->eng, cur[0], cur[1], cur[2] + 54.f, ep[0], ep[1], ep[2] + 48.f,
                                      0, 0, 0, 0, 0, 0, 1, &ef, &nx, &ny, &nz);
                        if (ef < 0.94f) continue;
                        best_d2 = ed2;
                        best_i = bi;
                        memcpy(bpos, ep, sizeof(bpos));
                    }
                    if (best_i >= 0) {
                        float edx = bpos[0] - cur[0], edy = bpos[1] - cur[1], edz = (bpos[2] + 48.f) - (cur[2] + 54.f);
                        ang[1] = atan2f(edy, edx) * 57.2957795f;
                        g->imp->entity_transform(g->eng, a->entity, cur, ang, NULL, NULL);
                        if (now >= a->next_fire_ms) {
                            float len = sqrtf(best_d2);
                            float dir[3] = { edx / len, edy / len, edz / len };
                            float muzzle[3] = { cur[0] + dir[0]*24.f, cur[1] + dir[1]*24.f, cur[2] + 52.f + dir[2]*24.f };
                            const char* shot = "cod/animations/stand_shoot_auto_straight.hxa";
                            float duration = 0.f;
                            hxSGAnimation s_anim;
                            memset(&s_anim, 0, sizeof(s_anim));
                            s_anim.clips[0] = shot;
                            s_anim.rates[0] = 1.0f;
                            s_anim.fade_seconds = 0.06f;
                            s_anim.restart_mask = 1u;
                            s_anim.once_mask = 1u;
                            a->next_fire_ms = now + 850 + ((a->entity * 131) & 511);
                            sp_play_layer(g, a->entity, &s_anim, 0, 0);
                            if (g->imp->api_version >= 18 && g->imp->animation_info &&
                                g->imp->animation_info(g->eng, shot, &duration, NULL, NULL))
                                a->shot_end_ms = now + (int)ceilf(duration * 1000.f);
                            if (g->imp->api_version >= 8 && g->imp->particle_emit) {
                                hxSGParticle flash = { "gfx/effects/muzflash2", 2, 0.06f, 5.f, 10.f, 35.f, 0.f };
                                g->imp->particle_emit(g->eng, muzzle, dir, &flash, 1);
                            }
                            if (g->imp->fx_sound)
                                g->imp->fx_sound(g->eng, "weap_m1garand_fire", cur[0], cur[1], cur[2] + 50.f);
                            {
                                float endp[3] = { muzzle[0] + dir[0]*2048.f, muzzle[1] + dir[1]*2048.f, muzzle[2] + dir[2]*2048.f };
                                sp_notify_ai_shot_triggers(g, a->entity, muzzle, endp);
                            }
                            if (((now + a->entity) & 3) == 0)
                                sp_actor_damage(g, &g->actors[best_i], 20);
                        }
                    }
                    continue;
                }
                if (a->team != 2) continue;
                if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, cur, ang)) continue;
                dx = pv.eye[0] - cur[0];
                dy = pv.eye[1] - cur[1];
                float eye_height=a->stance==2?16.f:a->stance==1?38.f:54.f;
                dz = pv.eye[2] - (cur[2] + eye_height);
                dist2 = dx*dx + dy*dy + dz*dz;
                if (dist2 > 1600.f * 1600.f || dist2 < 1.f) continue;
                if (a->has_goal && dist2 > 900.f * 900.f) continue;
                g->imp->trace(g->eng, cur[0], cur[1], cur[2] + eye_height, pv.eye[0], pv.eye[1], pv.eye[2],
                              0, 0, 0, 0, 0, 0, 1, &f, &nx, &ny, &nz);
                if (f < 0.96f) {
                    /* Retry 16u stepped toward player so wall-hugging indoor enemies don't startsolid. */
                    float len = sqrtf(dist2);
                    float sx = cur[0] + (dx / len) * 16.f;
                    float sy = cur[1] + (dy / len) * 16.f;
                    float f2 = 1.f;
                    int ss2 = g->imp->trace(g->eng, sx, sy, cur[2] + eye_height, pv.eye[0], pv.eye[1], pv.eye[2],
                                            0, 0, 0, 0, 0, 0, 1, &f2, &nx, &ny, &nz);
                    if (ss2 || f2 < 0.96f) {
                        /* Nearby infantry investigate around corners. Scripted goals
                         * and mounted gunners retain control of their movement. */
                        if(!a->has_goal && a->goal_entity==-1 && a->has_weapon &&
                           dist2<480*480 && now>=a->next_route_ms) {
                            float feet[3]={pv.eye[0],pv.eye[1],pv.eye[2]-54.f};
                            float angle=(float)(i%8)*.78539816f;
                            feet[0]+=48.f*cosf(angle);
                            feet[1]+=48.f*sinf(angle);
                            a->next_route_ms=now+750;
                            if(sp_route_step(g,cur,feet,a->stance,a->goal_pos)) {
                                a->has_goal=1;
                                a->investigating=1;
                                a->goal_node=-1;
                                a->has_goal_yaw=0;
                                a->last_tick_ms=now;
                                a->speed=sp_actor_speed_for_stance(a->stance);
                                sp_set_actor_anim(g,a->entity,sp_actor_anim_for_state(a->stance,1));
                                scene_trace(g,"combat approach",a->classname,a->entity);
                            }
                        }
                        continue;
                    }
                }
                if (a->investigating) {
                    a->has_goal=a->investigating=0;
                    sp_set_actor_anim(g,a->entity,sp_actor_anim_for_state(a->stance,0));
                }
                if (!a->has_goal && !a->hold_yaw) {
                    ang[1] = atan2f(dy, dx) * 57.2957795f;
                    g->imp->entity_transform(g->eng, a->entity, cur, ang, NULL, NULL);
                }
                if (now >= a->next_fire_ms) {
                    float len = sqrtf(dist2);
                    float dir[3] = { dx / len, dy / len, dz / len };
                    float muzzle[3] = { cur[0] + dir[0]*24.f, cur[1] + dir[1]*24.f, cur[2] + eye_height-2.f + dir[2]*24.f };
                    a->next_fire_ms = now + 950 + ((a->entity * 131) & 511);
                    if (!a->has_goal) {
                        const char* shot=a->stance==2?"cod/animations/prone_shoot_auto_straight.hxa":
                            a->stance==1?"cod/animations/crouch_shoot_auto_straight.hxa":
                            "cod/animations/stand_shoot_auto_straight.hxa";
                        float duration=0;
                        hxSGAnimation s_anim;
                        memset(&s_anim, 0, sizeof(s_anim));
                        s_anim.clips[0] = shot;
                        s_anim.rates[0] = 1.0f;
                        s_anim.fade_seconds = 0.06f;
                        s_anim.restart_mask = 1u;
                        s_anim.once_mask = 1u;
                        sp_play_layer(g, a->entity, &s_anim, 0, 0);
                        if(g->imp->api_version>=18 && g->imp->animation_info && g->imp->animation_info(g->eng,shot,&duration,NULL,NULL))
                            a->shot_end_ms=now+(int)ceilf(duration*1000.f);
                    }
                    scene_trace(g,"combat fire",a->classname,a->entity);
                    if (g->imp->api_version >= 8 && g->imp->particle_emit) {
                        hxSGParticle flash = { "gfx/effects/muzflash2", 2, 0.06f, 5.f, 10.f, 35.f, 0.f };
                        g->imp->particle_emit(g->eng, muzzle, dir, &flash, 1);
                    }
                    if (g->imp->fx_sound)
                        g->imp->fx_sound(g->eng, "weap_kar98k_fire", cur[0], cur[1], cur[2] + 50.f);
                    {
                        float endp[3] = { muzzle[0] + dir[0]*2048.f, muzzle[1] + dir[1]*2048.f, muzzle[2] + dir[2]*2048.f };
                        sp_notify_ai_shot_triggers(g, a->entity, muzzle, endp);
                    }
                    if (g->imp->api_version >= 12 && g->imp->player_finish_damage && (((a->shots++ + (unsigned)a->entity) & 1u) == 0))
                        g->imp->player_finish_damage(g->eng, 0, -1, 8);
                }
            }
        }
    }
    /* Soft actor-actor separation so living non-scripted soldiers do not stack at identical coordinates. */
    if (g->imp && g->imp->api_version >= 8 && g->imp->entity_transform && g->imp->trace) {
        int ai, bi;
        for (ai = 0; ai < COD_MAX_ACTORS; ++ai) {
            CodActor* a = &g->actors[ai];
            float pa[3], aa[3];
            if (!a->active || a->dead || a->team == 0 || a->anim_mode >= SP_ANIM_NO_PHYSICS || a->scripted_anim || sp_ent_link_find(g, a->entity)) continue;
            if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, pa, aa)) continue;
            for (bi = ai + 1; bi < COD_MAX_ACTORS; ++bi) {
                CodActor* b = &g->actors[bi];
                float pb[3], ab[3], sx, sy, d2, d, push, nx = 0, ny = 0, nz = 0, f = 1.f;
                if (!b->active || b->dead || b->team == 0 || b->anim_mode >= SP_ANIM_NO_PHYSICS || b->scripted_anim || sp_ent_link_find(g, b->entity)) continue;
                if (!g->imp->entity_transform(g->eng, b->entity, NULL, NULL, pb, ab)) continue;
                if (fabsf(pa[2] - pb[2]) > 48.f) continue;
                sx = pb[0] - pa[0];
                sy = pb[1] - pa[1];
                d2 = sx * sx + sy * sy;
                if (d2 >= 26.f * 26.f) continue;
                if (d2 < 0.01f) { sx = ((ai & 1) ? 1.f : -1.f); sy = ((bi & 1) ? 1.f : -1.f); d = 1.414f; }
                else d = sqrtf(d2);
                push = fminf((26.f - d) * 0.5f, 4.f);
                sx = (sx / d) * push;
                sy = (sy / d) * push;
                if (!g->imp->trace(g->eng, pb[0], pb[1], pb[2] + 18.f, pb[0] + sx, pb[1] + sy, pb[2] + 18.f,
                                   -10.f, -10.f, 0.f, 10.f, 10.f, 44.f, 17, &f, &nx, &ny, &nz) && f >= 1.f) {
                    pb[0] += sx; pb[1] += sy;
                    g->imp->entity_transform(g->eng, b->entity, pb, ab, NULL, NULL);
                }
                f = 1.f;
                if (!g->imp->trace(g->eng, pa[0], pa[1], pa[2] + 18.f, pa[0] - sx, pa[1] - sy, pa[2] + 18.f,
                                   -10.f, -10.f, 0.f, 10.f, 10.f, 44.f, 17, &f, &nx, &ny, &nz) && f >= 1.f) {
                    pa[0] -= sx; pa[1] -= sy;
                    g->imp->entity_transform(g->eng, a->entity, pa, aa, NULL, NULL);
                }
            }
        }
    }
    /* Continuous SP MG42 / turret firing: barrel aiming, muzzle flash, impact dust, and weapon audio. */
    if (g->imp && g->imp->api_version >= 4) {
        hxSGPlayerView pv;
        int have_pv = (g->imp->api_version >= 6 && g->imp->player_view && g->imp->player_view(g->eng, 0, &pv) && pv.health > 0);
        for (i = 0; i < 16; ++i) {
            CodSpTurretFire* tf = &g->sp_turrets[i];
            float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0}, tpos[3] = {0, 0, 0};
            float dir[3] = {1, 0, 0};
            const char* raw;
            int auto_hostile = 0;
            if (!tf->active) continue;
            if (tf->gunner < 0) { tf->firing = 0; continue; }
            if (g->imp->api_version >= 8 && g->imp->entity_transform &&
                g->imp->entity_transform(g->eng, tf->entity, NULL, NULL, pos, ang)) {
                /* ok */
            } else {
                raw = host_key(g, tf->entity, "origin");
                if (!raw || sscanf(raw, "%f %f %f", &pos[0], &pos[1], &pos[2]) != 3) continue;
                raw = host_key(g, tf->entity, "angles");
                if (raw) sscanf(raw, "%f %f %f", &ang[0], &ang[1], &ang[2]);
            }
            if (tf->gunner >= 0) {
                CodActor* ga = actor_find(g, tf->gunner);
                if (!ga || !ga->active || ga->dead) {
                    tf->firing = 0;
                    tf->gunner = -1;
                    continue;
                }
                int assigned_team = sp_flag(g,tf->entity,"@turretTeam");
                if (!tf->manual_mode && have_pv && (assigned_team ? assigned_team : ga->team) == 2 && g->imp->trace) {
                    float dx = pv.eye[0] - pos[0], dy = pv.eye[1] - pos[1], dz = pv.eye[2] - (pos[2] + 13.f);
                    float d2 = dx*dx + dy*dy + dz*dz;
                    float yr = ang[1] * 0.0174532925f;
                    float fwd_dot = (d2 > 1.f) ? ((dx * cosf(yr) + dy * sinf(yr)) / sqrtf(d2)) : 0.f;
                    if (d2 < 2200.f * 2200.f && fwd_dot > 0.25f) {
                        float f = 1.f, nx = 0, ny = 0, nz = 0;
                        g->imp->trace(g->eng, pos[0], pos[1], pos[2] + 16.f, pv.eye[0], pv.eye[1], pv.eye[2],
                                      0, 0, 0, 0, 0, 0, 1, &f, &nx, &ny, &nz);
                        if (f >= 0.94f) {
                            auto_hostile = 1;
                            if (!tf->firing) {
                                tf->firing = 1;
                                tf->next_fire_ms = now;
                                tf->next_snd_ms = now;
                                gsc_runtime_notify(g->runtime, tf->entity, "turretstatechange", NULL, 0);
                            }
                            memcpy(tpos, pv.eye, sizeof(tpos));
                        }
                    }
                    if (!auto_hostile && tf->firing) tf->firing = 0;
                }
            }
            if (!tf->firing) continue;
            if (auto_hostile || tf->target_ent >= 0) {
                int have_t = auto_hostile;
                if (!have_t) {
                    if (g->imp->api_version >= 8 && g->imp->entity_transform &&
                        g->imp->entity_transform(g->eng, tf->target_ent, NULL, NULL, tpos, NULL))
                        have_t = 1;
                    else {
                        raw = host_key(g, tf->target_ent, "origin");
                        if (raw && sscanf(raw, "%f %f %f", &tpos[0], &tpos[1], &tpos[2]) == 3) have_t = 1;
                    }
                }
                if (have_t && auto_hostile && now >= tf->next_fire_ms &&
                    g->imp->api_version >= 12 && g->imp->player_finish_damage && (((now / 90) & 3) == 0)) {
                    g->imp->player_finish_damage(g->eng, 0, -1, 6);
                }
                if (have_t) {
                    float dx = tpos[0] - pos[0], dy = tpos[1] - pos[1], dz = tpos[2] - (pos[2] + 13.f);
                    float len = sqrtf(dx*dx + dy*dy + dz*dz);
                    if (len > 1.f) {
                        dir[0] = dx / len; dir[1] = dy / len; dir[2] = dz / len;
                        if (g->imp->api_version >= 7 && g->imp->model_joint_angles) {
                            float tyaw = atan2f(dy, dx) * 57.2957795f - ang[1];
                            float tpitch = -atan2f(dz, sqrtf(dx*dx + dy*dy)) * 57.2957795f - ang[0];
                            while (tyaw > 180.f) tyaw -= 360.f;
                            while (tyaw < -180.f) tyaw += 360.f;
                            g->imp->model_joint_angles(g->eng, tf->entity, "mg01", tpitch, tyaw);
                        }
                    }
                }
            } else {
                float yr = ang[1] * 0.0174532925f;
                dir[0] = cosf(yr); dir[1] = sinf(yr); dir[2] = 0.f;
            }
            if (now >= tf->next_fire_ms) {
                tf->next_fire_ms = now + 90;
                if (g->imp->api_version >= 8 && g->imp->particle_emit) {
                    float muzzle[3] = { pos[0] + dir[0]*34.f, pos[1] + dir[1]*34.f, pos[2] + 14.f + dir[2]*34.f };
                    hxSGParticle flash = { "gfx/effects/muzflash2", 2, 0.06f, 6.f, 12.f, 40.f, 0.f };
                    g->imp->particle_emit(g->eng, muzzle, dir, &flash, 1);
                    if (g->imp->trace_query) {
                        float endp[3] = { muzzle[0] + dir[0]*2048.f, muzzle[1] + dir[1]*2048.f, muzzle[2] + dir[2]*2048.f };
                        float zero[3] = {0, 0, 0};
                        hxSGTrace hit;
                        memset(&hit, 0, sizeof(hit));
                        if (g->imp->trace_query(g->eng, muzzle, endp, zero, zero, 1, -1, &hit) && hit.fraction < 1.f) {
                            hxSGParticle dust = { "fx/smoke", 3, 0.35f, 5.f, 16.f, 65.f, 120.f };
                            g->imp->particle_emit(g->eng, hit.position, hit.normal, &dust, 1);
                        }
                        if (tf->gunner >= 0)
                            sp_notify_ai_shot_triggers(g, tf->gunner, muzzle, endp);
                    }
                }
            }
            if (now >= tf->next_snd_ms && g->imp->fx_sound) {
                tf->next_snd_ms = now + 450;
                g->imp->fx_sound(g->eng, "weap_mg42_loop", pos[0], pos[1], pos[2]);
            }
        }
    }
}

static void retire_corpse(CodGame* g, CodCorpse* corpse) {
    if (!corpse->expires_ms) return;
    if (g->imp->entity_remove(g->eng, corpse->entity)) {
        for (size_t i = 0; i < sizeof(g->motions) / sizeof(g->motions[0]); ++i)
            if (g->motions[i].id == corpse->entity) g->motions[i].active = 0;
        gsc_runtime_forget_entity(g->runtime, corpse->entity);
    }
    corpse->expires_ms = 0;
}

static void track_corpse(CodGame* g, int entity) {
    if (g->imp->entity_state) g->imp->entity_state(g->eng, entity, -1, 0);
    if (!g->imp->entity_remove) return;

    /* A corpse owns its copied pose in the live scene. The killcam has its
     * own recorded frames, and never needs to hold this entity alive. */
    CodCorpse* corpse = &g->corpses[g->next_corpse];
    g->next_corpse = (g->next_corpse + 1) % COD_CLIENTS;
    retire_corpse(g, corpse);
    corpse->entity = entity;
    corpse->expires_ms = (int64_t)g->scene_now + COD_CORPSE_LIFETIME_MS;
}

static int player_view_variant(const CodGame* game, int team) {
    if (team < 0) return 0;
    if (team == 1) return 4;
    if (!strcmp(game->allies, "british")) return 2;
    if (!strcmp(game->allies, "russian")) return 3;
    return 1;
}

static void bot_movement_sound(void* context,int client,const float* origin,float radius){zbot_hear_sound((ZBotManager*)context,client,origin,radius);}

static int handle_cmd(CodGame* g, int client, const char* cmd);
static int bot_client_command(void* game,int client,const char* cmd){return handle_cmd((CodGame*)game,client,cmd);}


static void add_weapon(CodGame* g, const char* name) {
    int i;
    if (!g || !name || !name[0] || g->nweapons >= 16) return;
    for (i = 0; i < g->nweapons; i++) {
        if (strcmp(g->weapons[i], name) == 0) return;
    }
    snprintf(g->weapons[g->nweapons], 64, "%s", name);
    g->nweapons++;
}

static void on_weapon(void* user, const char* name) { add_weapon((CodGame*)user, name); }
static void on_take(void* user) { ((CodGame*)user)->nweapons = 0; }
static void on_ambient(void* user, const char* name) {
    CodGame* g=(CodGame*)user;
    snprintf(g->ambient,sizeof(g->ambient),"%s",name?name:"");
    if(g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"g_ambient",g->ambient);
}
static void on_teams(void* user, const char* allies, const char* axis) {
    CodGame* g = (CodGame*)user;
    if (allies) snprintf(g->allies, sizeof(g->allies), "%s", allies);
    if (axis) snprintf(g->axis, sizeof(g->axis), "%s", axis);
}
static void on_gt(void* user, const char* name) {
    if (name && name[0]) snprintf(((CodGame*)user)->gametype, sizeof(((CodGame*)user)->gametype), "%s", name);
}

static int native_name(const char*,const char*);
static void scene_fx_prepare(CodGame*,const char*);
static void on_precache(void* user, int kind, const char* name) {
    CodGame* g = (CodGame*)user;
    char path[512];
    if (!name || !name[0]) return;
    /* Retail precaches an engine-owned scoreboard shader, not an archive image.
     * Our native scoreboard is a translated HUD menu: prepare its actual images.
     * Keep the shader request on failure so missing host UI is still reported. */
    if(kind==GSC_PC_SHADER && native_name(name,"hudScoreboard_mp") && g && g->imp &&
       g->imp->api_version>=9 && g->imp->precache_menu && g->imp->precache_menu(g->eng,"scoreboard"))return;
    if (kind == GSC_PC_WEAPON && native_name(name, "item_health")) {
        // Retail registers the health pickup through precacheItem. The host
        // draws the health model declared by this pack, not a weapon asset.
        kind = GSC_PC_MODEL;
        name = "xmodel/health_medium";
    }
    if (kind == GSC_PC_MODEL && strncmp(name,"xmodel/",7)!=0 && strncmp(name,"models/",7)!=0 && strncmp(name,"cod/",4)!=0)
        snprintf(path,sizeof(path),"xmodel/%s",name);
    else if (kind == GSC_PC_WEAPON && strncmp(name,"weapons/",8)!=0) {
        size_t wn = strlen(name);
        int is_mp = wn >= 3 && strcmp(name + wn - 3, "_mp") == 0;
        snprintf(path,sizeof(path),"weapons/%s/%s",(g && g->singleplayer && !is_mp)?"sp":"mp",name);
    }
    else if (kind == GSC_PC_FX) {
        size_t n=strlen(name);int suffix=n>=4 && strcmp(name+n-4,".efx")==0;
        snprintf(path,sizeof(path),"%s%s%s",strncmp(name,"fx/",3)==0?"":"fx/",name,suffix?"":".efx");
    } else snprintf(path,sizeof(path),"%s",name);
    if (g && g->singleplayer && kind == GSC_PC_MODEL && !strncmp(path, "xmodel/", 7)) {
        char* p;
        for (p = path; *p; ++p) *p = (char)tolower((unsigned char)*p);
    }
    if (kind == GSC_PC_FX) scene_fx_prepare(g,name);
    if (g && g->imp && g->imp->api_version >= 3 && g->imp->precache_asset)
        g->imp->precache_asset(g->eng, kind, path);
}
static void on_cvar(void* user, const char* name, const char* value) {
    CodGame* g = (CodGame*)user;
    if (g && g->imp && g->imp->cvar_set && name && value) g->imp->cvar_set(g->eng, name, value);
}
static const char* host_key(void* user,int id,const char* key);
static unsigned nation_asset_mask(const char* nation) {
    return !strcmp(nation,"german")?8u:!strcmp(nation,"russian")?4u:!strcmp(nation,"british")?2u:1u;
}
static void precache_view_weapon(CodGame* g,const char* weapon,const char* nation) {
        {int nation_id=!strcmp(nation,"german")?4:!strcmp(nation,"british")?2:!strcmp(nation,"russian")?3:1;
         char key[96];const char *type,*variation;snprintf(key,sizeof(key),"%s_soldiertype",nation);type=gsc_runtime_game_string(g->runtime,key);
         snprintf(key,sizeof(key),"%s_soldiervariation",nation);variation=gsc_runtime_game_string(g->runtime,key);
         if(!strcmp(nation,"american")&&!strcmp(variation,"winter"))nation_id=5;
         if(!strcmp(nation,"german")){if(!strcmp(type,"waffen"))nation_id=!strcmp(variation,"winter")?8:6;else if(!strcmp(type,"fallschirmjagergrey"))nation_id=12;else if(!strcmp(type,"fallschirmjagercamo"))nation_id=11;else if(!strcmp(type,"fallschirmjager"))nation_id=!strcmp(variation,"grey")?12:11;else if(!strcmp(type,"kriegsmarine"))nation_id=13;else if(!strcmp(variation,"winter"))nation_id=7;}
         if(!strcmp(nation,"russian")&&!strcmp(type,"veteran"))nation_id=9;
         if(!strcmp(nation,"british")&&!strcmp(type,"airborne"))nation_id=10;
         char path[192];snprintf(path,sizeof(path),"cod/viewhands/%s/%d/hands.obj",weapon,nation_id);on_precache(g,GSC_PC_MODEL,path);
         snprintf(path,sizeof(path),"cod/viewhands/%s/%d/gun.obj",weapon,nation_id);on_precache(g,GSC_PC_MODEL,path);
         snprintf(path,sizeof(path),"cod/viewhands/%s/%d/profile.txt",weapon,nation_id);on_precache(g,HX_PRECACHE_DATA,path);
         snprintf(path,sizeof(path),"cod/viewhands/%s/%d/motion.bin",weapon,nation_id);on_precache(g,HX_PRECACHE_DATA,path);}
}
static void precache_nation(CodGame* g, const char* nation) {
    on_precache(g,GSC_PC_MODEL,"xmodel/health_medium");
    static const char* german[] = {"kar98k_mp", "mp40_mp", "mp44_mp", "kar98k_sniper_mp", "luger_mp", "stielhandgranate_mp", "panzerfaust_mp", "fg42_mp", NULL};
    static const char* american[] = {"m1garand_mp", "m1carbine_mp", "thompson_mp", "bar_mp", "springfield_mp", "colt_mp", "fraggrenade_mp", "panzerfaust_mp", "fg42_mp", NULL};
    static const char* russian[] = {"mosin_nagant_mp", "ppsh_mp", "mosin_nagant_sniper_mp", "luger_mp", "rgd-33russianfrag_mp", "panzerfaust_mp", "fg42_mp", NULL};
    static const char* british[] = {"enfield_mp", "sten_mp", "bren_mp", "springfield_mp", "colt_mp", "mk1britishfrag_mp", "panzerfaust_mp", "fg42_mp", NULL};
    const char** weapons = strcmp(nation, "german") == 0 ? german : strcmp(nation, "russian") == 0 ? russian : strcmp(nation, "british") == 0 ? british : american;
    int i;
    for (i = 0; weapons[i]; ++i) {
        char key[96], short_name[64]; const char* allow;
        snprintf(short_name, sizeof(short_name), "%s", weapons[i]);
        if (strlen(short_name) > 3) short_name[strlen(short_name)-3] = '\0';
        if (strcmp(short_name, "kar98k_sniper") == 0) snprintf(short_name, sizeof(short_name), "kar98ksniper");
        if (strcmp(short_name, "mosin_nagant") == 0) snprintf(short_name, sizeof(short_name), "mosinnagant");
        if (strcmp(short_name, "mosin_nagant_sniper") == 0) snprintf(short_name, sizeof(short_name), "mosinnagantsniper");
        if(!strcmp(short_name,"springfield")&&!strcmp(nation,"british"))strcpy(short_name,"enfieldsniper");
        snprintf(key, sizeof(key), "scr_allow_%s", short_name);
        allow = g->imp && g->imp->cvar_string ? g->imp->cvar_string(g->eng, key) : NULL;
        if (allow && allow[0] && atoi(allow) == 0 && strcmp(short_name,"fg42") && strcmp(short_name,"panzerfaust")) continue;
        on_precache(g, GSC_PC_WEAPON, weapons[i]);
        precache_view_weapon(g,weapons[i],nation);

    }
    {
        static const char* pickups[]={"kar98k_mp","mp40_mp","mp44_mp","kar98k_sniper_mp",
            "m1garand_mp","m1carbine_mp","thompson_mp","bar_mp","springfield_mp",
            "mosin_nagant_mp","ppsh_mp","mosin_nagant_sniper_mp","enfield_mp","sten_mp","bren_mp",
            "luger_mp","colt_mp","stielhandgranate_mp","fraggrenade_mp","rgd-33russianfrag_mp",
            "mk1britishfrag_mp","panzerfaust_mp","fg42_mp"};
        static const unsigned nations[]={8,8,8,8,1,1,1,1,3,4,4,4,2,2,2,12,3,8,1,4,2,15,15};
        const unsigned map_nations=nation_asset_mask(g->allies[0]?g->allies:"american") |
                                  nation_asset_mask(g->axis[0]?g->axis:"german");
        unsigned w;
        for(w=0;w<sizeof(pickups)/sizeof(pickups[0]);++w){
            int placed=0,j;
            for(j=0;j<g->placed_count && !placed;++j)
                placed=!strcmp(host_key(g,g->placed[j].id,"weapon"),pickups[w]);
            if(!(nations[w]&map_nations) && !placed)continue;
            on_precache(g,GSC_PC_WEAPON,pickups[w]);
            precache_view_weapon(g,pickups[w],nation);
        }
    }

}

static int host_read(void* user, const char* path, char** text, size_t* size) {
    CodGame* g = (CodGame*)user;
    unsigned char* buf = NULL;
    unsigned int sz = 0;
    char virt[256];
    if (!g || !g->imp || !g->imp->fs_read || !path || !text || !size) return 0;
    snprintf(virt, sizeof(virt), "rawgsc/%s", path);
    if (!g->imp->fs_read(g->eng, virt, &buf, &sz) && !g->imp->fs_read(g->eng, path, &buf, &sz)) return 0;
    *text = (char*)malloc((size_t)sz + 1);
    if (!*text) {
        if (g->imp->fs_free) g->imp->fs_free(g->eng, buf);
        return 0;
    }
    memcpy(*text, buf, sz);
    (*text)[sz] = '\0';
    *size = sz;
    if (g->imp->fs_free) g->imp->fs_free(g->eng, buf);
    return 1;
}

static const char* host_cvar(void* user,const char* name) {
    CodGame* g=(CodGame*)user;
    return g->imp && g->imp->cvar_string ? g->imp->cvar_string(g->eng,name):"";
}
static int compare_id(const void* a,const void* b) {
    int x=*(const int*)a,y=*(const int*)b;return (x>y)-(x<y);
}
static int host_find(void* user,const char* key,const char* value,int* ids,int cap) {
    CodGame* g=(CodGame*)user;int count=0,n,i,tmp[4096],matches[4096];
    if(!g->imp || g->imp->api_version<4 || !g->imp->entity_find || !key || !value || cap<0 || (cap && !ids))return 0;
    if(!strcmp(key,"classname") && !strcmp(value,"player")) {
        for(i=0;i<COD_CLIENTS && count<cap;i++)if(g->players[i].active)ids[count++]=-3-i;
        if(g->singleplayer && count==0 && cap>0)ids[count++]=-3;
        return count;
    }
    if(strcmp(key,"classname")!=0 || !g->imp->entity_key)return g->imp->entity_find(g->eng,key,value,ids,cap);
    n=g->imp->entity_find(g->eng,"source_classname",value,tmp,4096);
    for(i=0;i<n && count<4096;i++) {
        if(g->singleplayer && !strncmp(value,"weapon_",7)) {
            int p;
            const char* vis = g->imp->entity_key(g->eng,tmp[i],"visible");
            int picked = 0;
            for(p=0;p<g->placed_count;p++) if(g->placed[p].id==tmp[i] && g->placed[p].picked) { picked=1; break; }
            if(picked || (vis && *vis && !atoi(vis)) || atoi(g->imp->entity_key(g->eng,tmp[i],"_hx_deleted"))) continue;
        }
        matches[count++]=tmp[i];
    }
    n=g->imp->entity_find(g->eng,"classname",value,tmp,4096);
    for(i=0;i<n && count<4096;i++) {
        const char* original=g->imp->entity_key?g->imp->entity_key(g->eng,tmp[i],"source_classname"):"";
        if(!original || !original[0])matches[count++]=tmp[i];
    }
    if(count>1)qsort(matches,(size_t)count,sizeof(int),compare_id);
    if(count>cap)count=cap;
    for(i=0;i<count;i++)ids[i]=matches[i];
    return count;
}
static const char* host_key(void* user,int id,const char* key) {
    CodGame* g=(CodGame*)user;const char* original;
    if(id<=-3 && -3-id<COD_CLIENTS && g->players[-3-id].active && !strcmp(key,"classname"))return "player";
    if(!g->imp || g->imp->api_version<4 || !g->imp->entity_key)return "";
    if(g->singleplayer && id>=0) {
        if(strcmp(key,"classname")==0) {
            CodActor* a = actor_find(g, id);
            if(a && a->classname[0]) return a->classname;
        } else if(strcmp(key,"team")==0) {
            CodActor* a = actor_find(g, id);
            if(a && a->team != 0) return a->team == 2 ? "axis" : "allies";
            original = g->imp->entity_key(g->eng, id, "source_classname");
            if(!original || !original[0]) original = g->imp->entity_key(g->eng, id, "classname");
            if(original && !strncmp(original, "actor_axis_", 11)) return "axis";
            if(original && !strncmp(original, "actor_ally_", 11)) return "allies";
        } else if(strcmp(key,"_hx_dead")==0) {
            CodActor* a = actor_find(g, id);
            return (a && a->dead) ? "1" : "";
        }
    }
    if(strcmp(key,"classname")==0) {
        original=g->imp->entity_key(g->eng,id,"source_classname");if(original && original[0])return original;
    }
    if(strcmp(key,"origin")==0) {
        const char* placed=g->imp->entity_key(g->eng,id,"spawn_placed");
        float feet[3];
        if(placed && atoi(placed) && g->imp->api_version>=5 && g->imp->spawn_anchor_origin && g->imp->spawn_anchor_origin(g->eng,id,NULL,feet)) {
            snprintf(g->origin_text,sizeof(g->origin_text),"%.9g %.9g %.9g",feet[0],feet[1],feet[2]);return g->origin_text;
        }
        original=g->imp->entity_key(g->eng,id,"cod_origin");if(original && original[0])return original;
        if(g->imp->api_version>=5 && g->imp->spawn_anchor_origin && g->imp->spawn_anchor_origin(g->eng,id,NULL,feet)) {
            snprintf(g->origin_text,sizeof(g->origin_text),"%.9g %.9g %.9g",feet[0],feet[1],feet[2]);return g->origin_text;
        }
    }
    return g->imp->entity_key(g->eng,id,key);
}
static int host_place_spawnpoint(void* user,int id) {
    CodGame* g=(CodGame*)user;float start[3],end[3],feet[3],f=1,nx=0,ny=0,nz=0;int i,solid;
    const char* raw;
    if(!g->imp || g->imp->api_version<5 || !g->imp->spawn_anchor_origin || !g->imp->trace)return 0;
    raw=host_key(g,id,"origin");
    if(!raw || sscanf(raw,"%f %f %f",&start[0],&start[1],&start[2])!=3)return 0;
    for(i=0;i<3;i++)if(!isfinite(start[i]))return 0;
    for(i=0;i<3;i++)end[i]=start[i];
    end[2]+=128.f;
    /* CoD spawn positions are feet; the native hull is 30 wide and 70 high.
     * The generic trace API currently performs a box sweep, not a capsule. */
    g->imp->trace(g->eng,start[0],start[1],start[2],end[0],end[1],end[2],-15,-15,0,15,15,70,19,&f,&nx,&ny,&nz);
    if(!isfinite(f) || f<0 || f>1)return 0;
    for(i=0;i<3;i++)start[i]+=(end[i]-start[i])*f;
    for(i=0;i<3;i++)end[i]=start[i];
    end[2]-=262144.f;
    g->imp->trace(g->eng,start[0],start[1],start[2],end[0],end[1],end[2],-15,-15,0,15,15,70,19,&f,&nx,&ny,&nz);
    if(!isfinite(f) || f<0 || f>=1 || nz<0.55f)return 0;
    for(i=0;i<3;i++)feet[i]=start[i]+(end[i]-start[i])*f;
    solid=g->imp->trace(g->eng,feet[0],feet[1],feet[2],feet[0],feet[1],feet[2],-15,-15,0,15,15,70,19,&f,&nx,&ny,&nz);
    if(solid)return 0; // Leave the previous source unchanged when placement is unsafe.
    return g->imp->spawn_anchor_origin(g->eng,id,feet,NULL);
}
static int host_state(void* user,int id,int visible,int linked) {
    CodGame* g=(CodGame*)user;
    return g->imp && g->imp->api_version>=4 && g->imp->entity_state ? g->imp->entity_state(g->eng,id,visible,linked):0;
}

static void placed_weapons(CodGame* g,int prepare) {
    int ids[4096],n,i;
    if(prepare){
        g->placed_count=0;g->placed_poll=-1;n=host_find(g,"","",ids,4096);
        for(i=0;i<n && g->placed_count<256;i++){
            const char* cls=host_key(g,ids[i],"classname");int slot;
            int is_mp_weap=!strncmp(cls,"mpweapon_",9);
            int is_sp_weap=g->singleplayer && !strncmp(cls,"weapon_",7);
            if(!is_mp_weap && !is_sp_weap)continue;
            slot=g->placed_count++;g->placed[slot].id=ids[i];g->placed[slot].visible=-1;g->placed[slot].picked=0;
            snprintf(g->placed[slot].weapon,sizeof(g->placed[slot].weapon),"%s",host_key(g,ids[i],"weapon"));
            {const char* ro=host_key(g,ids[i],"origin");g->placed[slot].origin[0]=g->placed[slot].origin[1]=g->placed[slot].origin[2]=0;if(ro)sscanf(ro,"%f %f %f",&g->placed[slot].origin[0],&g->placed[slot].origin[1],&g->placed[slot].origin[2]);}
            if(is_mp_weap)snprintf(g->placed[slot].allow,96,"scr_allow_%s",cls+9);
            else g->placed[slot].allow[0]='\0';
            on_precache(g,GSC_PC_MODEL,host_key(g,ids[i],"model"));
            on_precache(g,GSC_PC_WEAPON,host_key(g,ids[i],"weapon"));
            if(is_sp_weap)precache_view_weapon(g,host_key(g,ids[i],"weapon"),g->allies[0]?g->allies:"american");
        }
    }
    for(i=0;i<g->placed_count;i++){
        int allowed=1;
        if(g->placed[i].picked) allowed=0;
        else if(g->placed[i].allow[0]){
            const char* value=host_cvar(g,g->placed[i].allow);
            allowed=value&&*value?atoi(value)!=0:strcmp(g->placed[i].allow,"scr_allow_fg42")!=0;
        }
        if(allowed!=g->placed[i].visible){host_state(g,g->placed[i].id,allowed,allowed);g->placed[i].visible=allowed;}
    }
}
static void host_error(void* user,const char* message) {
    CodGame* g=(CodGame*)user;
    if(g->imp && g->imp->print)g->imp->print(g->eng,message);
}

static int find_or_add_trigger(CodGame* g,int id,int is_use) {
    int i;const char* model;
    for(i=0;i<g->trigger_count;i++)if(g->triggers[i].id==id)return i;
    if(g->trigger_count>=512)return -1;
    i=g->trigger_count++;
    memset(&g->triggers[i],0,sizeof(g->triggers[i]));
    g->triggers[i].id=id;
    g->triggers[i].is_use=is_use;
    model=host_key(g,id,"model");
    g->triggers[i].model=(model && model[0]=='*')?atoi(model+1):0;
    return i;
}
static void triggers_init(CodGame* g) {
    static const char* classes[]={"trigger_multiple","trigger_use","trigger_use_touch","trigger_lookat","trigger_damage","trigger_once","trigger_friendlychain","trigger_hurt"};
    int ids[512],c,n,i;
    g->trigger_count=0;g->trig_use_available=0;g->trig_use_text[0]=0;
    g->friendly_chain_node=-1;
    g->friendly_chain_start_count=0;
    memset(g->trig_use_buttons,0,sizeof(g->trig_use_buttons));
    memset(g->trig_damage_next,0,sizeof(g->trig_damage_next));
    if(g->imp && g->imp->cvar_set){
        g->imp->cvar_set(g->eng,"ui_trigger_use_available","0");
        g->imp->cvar_set(g->eng,"ui_trigger_use_text","");
    }
    for(c=0;c<8;c++){
        int kind = c==7 ? 6 : c==6 ? 5 : c==5 ? 4 : c==4 ? 3 : c==3 ? 2 : c>0 ? 1 : 0;
        n=host_find(g,"classname",classes[c],ids,512);
        for(i=0;i<n;i++)find_or_add_trigger(g,ids[i],kind);
    }
}
static int entity_point_touching(CodGame* g,int ent_id,int model_id,const float origin[3],int is_actor) {
    hxSGTrace hit;
    float pmins[3]={-15.f,-15.f,-24.f},pmaxs[3]={15.f,15.f,32.f};
    float amins[3]={-16.f,-16.f,0.f},amaxs[3]={16.f,16.f,64.f};
    const char* linked=host_key(g,ent_id,"linked");
    if(atoi(host_key(g,ent_id,"_hx_deleted")) || (linked && *linked && !atoi(linked)))return 0;
    if(model_id>0 && g->imp && g->imp->api_version>=8 && g->imp->trace_query) {
        memset(&hit,0,sizeof(hit));
        if(g->imp->trace_query(g->eng,origin,origin,is_actor?amins:pmins,is_actor?amaxs:pmaxs,4|1,-1024-model_id,&hit))
            return hit.startsolid || hit.allsolid || hit.fraction<1.f;
    }
    return 0;
}
static int entity_player_touching(CodGame* g,int ent_id,int model_id,const hxSGPlayerView* v) {
    return entity_point_touching(g,ent_id,model_id,v->origin,0);
}
static void sp_notify_ai_shot_triggers(CodGame* g, int shooter_ent, const float start[3], const float end[3]) {
    int i;
    float zero[3] = {0, 0, 0};
    GscArgument actor;
    if (!g || !g->singleplayer || !g->runtime || shooter_ent < 0 ||
        !g->imp || g->imp->api_version < 8 || !g->imp->trace_query) return;
    memset(&actor, 0, sizeof(actor));
    actor.kind = GSC_NATIVE_ENTITY;
    actor.integer = shooter_ent;
    for (i = 0; i < g->trigger_count; ++i) {
        hxSGTrace hit;
        const char* linked;
        int sf;
        if (g->triggers[i].is_use != 3 || g->triggers[i].model <= 0) continue;
        linked = host_key(g, g->triggers[i].id, "linked");
        if (atoi(host_key(g, g->triggers[i].id, "_hx_deleted")) || (linked && *linked && !atoi(linked))) continue;
        sf = atoi(host_key(g, g->triggers[i].id, "spawnflags"));
        if ((sf & 3) == 3) continue;
        memset(&hit, 0, sizeof(hit));
        if (g->imp->trace_query(g->eng, start, end, zero, zero, 4|1, -1024 - g->triggers[i].model, &hit) &&
            (hit.startsolid || hit.allsolid || hit.fraction < 1.f)) {
            gsc_runtime_notify(g->runtime, g->triggers[i].id, "trigger", &actor, 1);
            gsc_runtime_notify(g->runtime, g->triggers[i].id, "damage", &actor, 1);
        }
    }
}
static void sp_copy_spawner_keys(CodGame* g, int spawner_ent, int spawned_ent) {
    static const char* const keys[] = {
        "target", "script_noteworthy", "script_health", "script_forcegoal",
        "script_goalradius", "script_seekgoal", "script_delay", "script_delay_min",
        "script_delay_max", "script_friendname", "script_playerseek",
        "script_moveoverride", "script_group", "script_delete", "script_killspawner",
        "script_personality", "script_accuracy", "script_animname", "groupname", "radius"
    };
    size_t ki;
    if (!g || !g->runtime || spawner_ent < 0 || spawned_ent < 0) return;
    for (ki = 0; ki < sizeof(keys) / sizeof(keys[0]); ++ki) {
        const char* val = host_key(g, spawner_ent, keys[ki]);
        GscArgument arg;
        memset(&arg, 0, sizeof(arg));
        if (gsc_runtime_get_entity_value(g->runtime, spawner_ent, keys[ki], NULL, &arg) &&
            arg.kind != GSC_NATIVE_UNDEFINED) {
            gsc_runtime_set_entity_value(g->runtime, spawned_ent, keys[ki], NULL, &arg);
            continue;
        }
        if (val && val[0]) {
            char* endp = NULL;
            double num = strtod(val, &endp);
            if (endp && *endp == '\0' && strcmp(keys[ki], "target") != 0 &&
                strcmp(keys[ki], "script_noteworthy") != 0 &&
                strcmp(keys[ki], "script_friendname") != 0 &&
                strcmp(keys[ki], "script_animname") != 0 &&
                strcmp(keys[ki], "groupname") != 0) {
                if (strchr(val, '.')) { arg.kind = GSC_NATIVE_FLOAT; arg.number = num; }
                else { arg.kind = GSC_NATIVE_INT; arg.integer = (int)num; }
            } else {
                arg.kind = GSC_NATIVE_STRING;
                arg.text = val;
            }
            gsc_runtime_set_entity_value(g->runtime, spawned_ent, keys[ki], NULL, &arg);
        }
    }
}
static int entity_player_looking(CodGame* g,int entity,int model,int client,const hxSGPlayerView* view) {
    float end[3],zero[3]={0,0,0};hxSGTrace target,wall;
    float pitch=view->pitch*.01745329252f,yaw=view->yaw*.01745329252f;
    const char* linked=host_key(g,entity,"linked");
    if(model<=0 || atoi(host_key(g,entity,"_hx_deleted")) || (linked && *linked && !atoi(linked)) ||
       g->imp->api_version<8 || !g->imp->trace_query)return 0;
    end[0]=view->eye[0]+8192*cosf(pitch)*cosf(yaw);
    end[1]=view->eye[1]+8192*cosf(pitch)*sinf(yaw);
    end[2]=view->eye[2]-8192*sinf(pitch);
    if(!g->imp->trace_query(g->eng,view->eye,end,zero,zero,4|1,-1024-model,&target) ||
       (!target.startsolid && target.fraction>=1))return 0;
    if(!g->imp->trace_query(g->eng,view->eye,end,zero,zero,1,-3-client,&wall))return 0;
    return target.startsolid || wall.fraction+.0001f>=target.fraction;
}
static int sp_spawn_from_spawner(CodGame* g, int spawner_ent) {
    const hxSGImports* imp = g ? g->imp : NULL;
    float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
    const char* raw_origin;
    const char* raw_angles;
    const char* sp_cls;
    char actor_class[96];
    int spawned = -1;
    if (!g || !imp || !imp->entity_spawn || spawner_ent < 0) return -1;
    sp_cls = host_key(g, spawner_ent, "classname");
    if (!sp_cls || strncmp(sp_cls, "actor_", 6) != 0) return -1;
    {
        int count_val = 1;
        const char* raw_cnt = host_key(g, spawner_ent, "count");
        if (raw_cnt && raw_cnt[0]) count_val = atoi(raw_cnt);
        if (g->runtime) {
            GscArgument cv;
            memset(&cv, 0, sizeof(cv));
            if (gsc_runtime_get_entity_value(g->runtime, spawner_ent, "count", NULL, &cv) &&
                (cv.kind == GSC_NATIVE_INT || cv.kind == GSC_NATIVE_FLOAT)) {
                count_val = (cv.kind == GSC_NATIVE_INT) ? cv.integer : (int)cv.number;
            }
        }
        if (count_val <= 0) return -1;
        if (g->runtime) {
            GscArgument nv;
            memset(&nv, 0, sizeof(nv));
            nv.kind = GSC_NATIVE_INT;
            nv.integer = count_val - 1;
            gsc_runtime_set_entity_value(g->runtime, spawner_ent, "count", NULL, &nv);
        }
    }
    raw_origin = host_key(g, spawner_ent, "origin");
    raw_angles = host_key(g, spawner_ent, "angles");
    snprintf(actor_class, sizeof(actor_class), "%s", sp_cls);
    if (!(imp->api_version >= 8 && imp->entity_transform &&
          imp->entity_transform(g->eng, spawner_ent, NULL, NULL, pos, ang))) {
        if (raw_origin) sscanf(raw_origin, "%f %f %f", &pos[0], &pos[1], &pos[2]);
        if (raw_angles) sscanf(raw_angles, "%f %f %f", &ang[0], &ang[1], &ang[2]);
    }
    spawned = imp->entity_spawn(g->eng, actor_class, pos);
    if (spawned >= 0) {
        const char* raw_model = host_key(g, spawner_ent, "model");
        if (imp->api_version >= 8 && imp->entity_transform)
            imp->entity_transform(g->eng, spawned, pos, ang, NULL, NULL);
        if (raw_model && raw_model[0] && !native_name(raw_model, "xmodel/Airborne") && imp->entity_model) {
            char mpath[256], lpath[256], *p;
            snprintf(mpath, sizeof(mpath), "%s%s",
                     strncmp(raw_model, "xmodel/", 7) ? "xmodel/" : "", raw_model);
            snprintf(lpath, sizeof(lpath), "%s", mpath);
            for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
            if (!imp->entity_model(g->eng, spawned, mpath) &&
                !imp->entity_model(g->eng, spawned, lpath)) {
                on_precache(g, GSC_PC_MODEL, mpath);
                if (!imp->entity_model(g->eng, spawned, mpath))
                    (void)imp->entity_model(g->eng, spawned, lpath);
            }
        }
        {
            CodActor* sa = actor_find_or_add(g, spawned);
            if (sa) {
                sa->team = strncmp(actor_class, "actor_axis_", 11) == 0 ? 2 : 1;
                sa->health = 100;
                sa->dead = 0;
                snprintf(sa->classname, sizeof(sa->classname), "%s", actor_class);
                sp_actor_run_aitype(g, spawned, actor_class, NULL, NULL, 0, 0);
                if (g->runtime)
                    (void)gsc_runtime_start_loaded(g->runtime, "animscripts/init.gsc", "main", spawned);
                sp_actor_attach_weapon(g, sa, actor_class);
            }
            actor_drop_to_floor(g, spawned);
            sp_set_actor_anim(g, spawned, sp_actor_anim_for_state(0, 0));
            sp_copy_spawner_keys(g, spawner_ent, spawned);
            sp_actor_check_auto_turret(g, spawned, host_key(g, spawner_ent, "target"), 1);
        }
        if (g->runtime) {
            GscArgument spawned_arg;
            memset(&spawned_arg, 0, sizeof(spawned_arg));
            spawned_arg.kind = GSC_NATIVE_ENTITY;
            spawned_arg.integer = spawned;
            gsc_runtime_notify(g->runtime, spawner_ent, "spawned", &spawned_arg, 1);
        }
    }
    return spawned;
}

static void trigger_apply_wait(CodGame* g, int idx) {
    const char* w = host_key(g, g->triggers[idx].id, "wait");
    float wait_s = (w && w[0]) ? (float)atof(w) : 0.5f;
    if (wait_s < 0.f) {
        g->triggers[idx].fired = 1;
    } else if (wait_s > 0.f) {
        g->triggers[idx].next_fire_ms = g->scene_now + (int)(wait_s * 1000.f);
    }
}

static void trigger_diag_fire(CodGame* g, int idx, int activator) {
    if (!g || idx < 0 || idx >= g->trigger_count) return;
    g->triggers[idx].diag_fires++;
    g->triggers[idx].diag_last_act = activator;
    g->triggers[idx].diag_last_fire_ms = g->scene_now;
}
static void trigger_diag_reject(CodGame* g, int idx, const char* reason) {
    if (!g || idx < 0 || idx >= g->trigger_count || !reason) return;
    g->triggers[idx].diag_rejects++;
    g->triggers[idx].diag_last_rej = reason;
}
static void triggers_frame(CodGame* g) {
    int i,c;
    if(!g->runtime || !g->imp || g->imp->api_version<6 || !g->imp->player_view)return;
    for(i=0;i<g->trigger_count;i++) {
        int sf;
        if(g->triggers[i].is_use==1 || g->triggers[i].is_use==3 || g->triggers[i].model<=0)continue;
        if(g->triggers[i].fired){g->triggers[i].diag_last_rej="ALREADY_FIRED";continue;}
        if(g->triggers[i].next_fire_ms && g->scene_now < g->triggers[i].next_fire_ms){g->triggers[i].diag_last_rej="COOLDOWN";continue;}
        if(atoi(host_key(g,g->triggers[i].id,"_hx_deleted"))){g->triggers[i].diag_last_rej="DELETED";continue;}
        sf=atoi(host_key(g,g->triggers[i].id,"spawnflags"));
        /* CoD1 cod.def (#32): trigger_hurt (dmg default 5, 1=START_OFF, 16=SLOW, 32=ONCE). */
        if (g->triggers[i].is_use == 6) {
            if (sf & 1) { g->triggers[i].diag_last_rej = "START_OFF"; continue; }
            for (c = 0; c < COD_CLIENTS; ++c) {
                hxSGPlayerView v;
                if (!g->players[c].active || g->players[c].team < 0) continue;
                if (!g->imp->player_view(g->eng, c, &v) || v.health <= 0) continue;
                if (entity_player_touching(g, g->triggers[i].id, g->triggers[i].model, &v)) {
                    const char* ds = host_key(g, g->triggers[i].id, "dmg");
                    int dmg = (ds && ds[0]) ? atoi(ds) : 5;
                    trigger_diag_fire(g, i, -3 - c);
                    if (dmg > 0 && g->imp->api_version >= 12 && g->imp->player_finish_damage)
                        g->imp->player_finish_damage(g->eng, c, -1, dmg);
                    if (sf & 32) g->triggers[i].fired = 1;
                    else g->triggers[i].next_fire_ms = g->scene_now + ((sf & 16) ? 1000 : 50);
                }
            }
            continue;
        }
        if ((sf & 8) && g->triggers[i].is_use != 2 && g->triggers[i].is_use != 5) {
            g->triggers[i].diag_last_rej = "NOTPLAYER_MASK";
        }
        if(!(sf & 8) || g->triggers[i].is_use==2 || g->triggers[i].is_use==5) {
            for(c=0;c<COD_CLIENTS;c++) {
                hxSGPlayerView v;
                if(!g->players[c].active || g->players[c].team<0)continue;
                if(!g->imp->player_view(g->eng,c,&v) || v.health<=0)continue;
                if(g->triggers[i].is_use==2 ? entity_player_looking(g,g->triggers[i].id,g->triggers[i].model,c,&v) :
                   entity_player_touching(g,g->triggers[i].id,g->triggers[i].model,&v)) {
                    GscArgument actor;memset(&actor,0,sizeof(actor));
                    actor.kind=4;actor.integer=-3-c;
                    trigger_diag_fire(g, i, -3 - c);
                    if(g->triggers[i].is_use==4) g->triggers[i].fired=1;
                    else if(g->triggers[i].is_use==0 && g->singleplayer) trigger_apply_wait(g, i);
                    if(g->triggers[i].is_use==5 && g->singleplayer) {
                        const char* tgt=host_key(g,g->triggers[i].id,"target");
                        if(tgt && tgt[0]) {
                            int nids[8], nn=host_find(g,"targetname",tgt,nids,8), ni;
                            if(nn>0) {
                                g->friendly_chain_node=nids[0];
                                g->friendly_chain_start_count=nn>8?8:nn;
                                for(ni=0;ni<g->friendly_chain_start_count;++ni)
                                    g->friendly_chain_starts[ni]=nids[ni];
                            }
                        }
                    } else if ((g->triggers[i].is_use==0 || g->triggers[i].is_use==4) && g->singleplayer &&
                               !native_name(host_key(g, g->triggers[i].id, "targetname"), "flood_spawner")) {
                        /* CoD1 engine G_UseTargets: touching a non-flood trigger targeting
                         * actor_* spawners (spawnflags & 1, count > 0) automatically spawns them. */
                        const char* tgt = host_key(g, g->triggers[i].id, "target");
                        if (tgt && tgt[0]) {
                            int sids[32], sn = host_find(g, "targetname", tgt, sids, 32), si;
                            for (si = 0; si < sn; ++si) {
                                const char* scls = host_key(g, sids[si], "classname");
                                const char* ssf = host_key(g, sids[si], "spawnflags");
                                if (scls && strncmp(scls, "actor_", 6) == 0 && ssf && (atoi(ssf) & 1))
                                    (void)sp_spawn_from_spawner(g, sids[si]);
                            }
                        }
                    }
                    gsc_runtime_notify(g->runtime,g->triggers[i].id,"trigger",&actor,1);
                }
            }
        }
        /* CoD1 SP AI trigger overlap: spawnflags bit 0 = AI_AXIS (1), bit 1 = AI_ALLIES (2).
         * Required for friendly_chat (spawnflags=10: NOTPLAYER|AI_ALLIES, e.g. "base of fire")
         * and axis_touching triggers. */
        if (g->singleplayer && (g->triggers[i].is_use==0 || g->triggers[i].is_use==4) &&
            (sf & (1|2)) != 0 && !g->triggers[i].fired &&
            (!g->triggers[i].next_fire_ms || g->scene_now >= g->triggers[i].next_fire_ms) &&
            g->imp->api_version >= 8 && g->imp->entity_transform) {
            int ai;
            for (ai = 0; ai < COD_MAX_ACTORS; ++ai) {
                CodActor* a = &g->actors[ai];
                float apos[3] = {0, 0, 0};
                if (!a->active || a->dead) continue;
                if (a->team == 2 && !(sf & 1)) continue;
                if (a->team == 1 && !(sf & 2)) continue;
                if (a->team != 1 && a->team != 2) continue;
                if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, apos, NULL)) continue;
                if (entity_point_touching(g, g->triggers[i].id, g->triggers[i].model, apos, 1)) {
                    GscArgument actor;
                    memset(&actor, 0, sizeof(actor));
                    actor.kind = GSC_NATIVE_ENTITY;
                    actor.integer = a->entity;
                    trigger_diag_fire(g, i, a->entity);
                    if (g->triggers[i].is_use == 4) g->triggers[i].fired = 1;
                    else trigger_apply_wait(g, i);
                    gsc_runtime_notify(g->runtime, g->triggers[i].id, "trigger", &actor, 1);
                    if (atoi(host_key(g, g->triggers[i].id, "_hx_deleted")) || g->triggers[i].fired)
                        break;
                }
            }
        }
        /* CoD1 SP vehicle trigger overlap: spawnflags bit 4 = VEHICLE (16). */
        if (g->singleplayer && (g->triggers[i].is_use==0 || g->triggers[i].is_use==4) &&
            (sf & 16) != 0 && !g->triggers[i].fired &&
            (!g->triggers[i].next_fire_ms || g->scene_now >= g->triggers[i].next_fire_ms) &&
            g->imp->api_version >= 8 && g->imp->entity_transform) {
            int vids[64], vn = host_find(g, "classname", "script_vehicle", vids, 64), vi;
            for (vi = 0; vi < vn; ++vi) {
                float vpos[3] = {0, 0, 0};
                if (atoi(host_key(g, vids[vi], "_hx_deleted"))) continue;
                if (!g->imp->entity_transform(g->eng, vids[vi], NULL, NULL, vpos, NULL)) continue;
                if (entity_point_touching(g, g->triggers[i].id, g->triggers[i].model, vpos, 1)) {
                    GscArgument veh;
                    memset(&veh, 0, sizeof(veh));
                    veh.kind = GSC_NATIVE_ENTITY;
                    veh.integer = vids[vi];
                    trigger_diag_fire(g, i, vids[vi]);
                    if (g->triggers[i].is_use == 4) g->triggers[i].fired = 1;
                    else trigger_apply_wait(g, i);
                    gsc_runtime_notify(g->runtime, g->triggers[i].id, "trigger", &veh, 1);
                    if (atoi(host_key(g, g->triggers[i].id, "_hx_deleted")) || g->triggers[i].fired)
                        break;
                }
            }
        }
    }
}
static void trigger_use_think(CodGame* g,int client,int buttons) {
    hxSGPlayerView v;int pressed,i,found=-1;
    if(client<0 || client>=COD_CLIENTS || !g->imp || g->imp->api_version<6 || !g->imp->player_view)return;
    pressed=buttons&~g->trig_use_buttons[client];g->trig_use_buttons[client]=buttons;
    if(client==0){g->trig_use_available=0;g->trig_use_text[0]=0;}
    if(g->players[client].team<0 || !g->imp->player_view(g->eng,client,&v) || v.health<=0 || v.locked){
        if(client==0 && g->imp->cvar_set){g->imp->cvar_set(g->eng,"ui_trigger_use_available","0");g->imp->cvar_set(g->eng,"ui_trigger_use_text","");}
        return;
    }
    for(i=0;i<g->trigger_count;i++){
        float ox,oy,oz;const char* raw;
        if(g->triggers[i].is_use!=1)continue;
        if(entity_player_touching(g,g->triggers[i].id,g->triggers[i].model,&v)){found=i;break;}
        if(g->singleplayer && g->triggers[i].model>0 && g->imp && g->imp->api_version>=8 && g->imp->trace_query) {
            hxSGTrace uhit;
            float umins[3]={-28.f,-28.f,-24.f}, umaxs[3]={28.f,28.f,40.f};
            const char* ulinked = host_key(g, g->triggers[i].id, "linked");
            memset(&uhit, 0, sizeof(uhit));
            if (!(ulinked && *ulinked && !atoi(ulinked)) &&
                g->imp->trace_query(g->eng, v.origin, v.origin, umins, umaxs, 4|1, -1024-g->triggers[i].model, &uhit) &&
                (uhit.startsolid || uhit.allsolid || uhit.fraction < 1.f)) {
                found = i;
                break;
            }
        }
        raw=host_key(g,g->triggers[i].id,"origin");
        if(raw && sscanf(raw,"%f %f %f",&ox,&oy,&oz)==3){
            float dx=ox-v.origin[0],dy=oy-v.origin[1],dz=oz-v.origin[2];
            if(dx*dx+dy*dy+dz*dz<=96.f*96.f){found=i;break;}
        }
    }
    if(found>=0){
        if(client==0){
            g->trig_use_available=1;
            if (g->singleplayer && g->triggers[found].hint[0]) {
                char loc[256];
                const char* src;
                char* dst = g->trig_use_text;
                char* end = g->trig_use_text + sizeof(g->trig_use_text) - 1;
                sp_loc_format(g, g->triggers[found].hint, NULL, 0, loc, sizeof(loc));
                src = loc[0] ? loc : g->triggers[found].hint;
                while (*src && dst < end) {
                    if (src[0] == '%' && src[1] == 's') {
                        *dst++ = 'F';
                        src += 2;
                    } else if (src[0] == '&' && src[1] == '&' && src[2] == '1') {
                        *dst++ = 'F';
                        src += 3;
                    } else if (strncmp(src, "[{+activate}]", 13) == 0) {
                        *dst++ = 'F';
                        src += 13;
                    } else {
                        *dst++ = *src++;
                    }
                }
                *dst = '\0';
            } else {
                snprintf(g->trig_use_text,sizeof(g->trig_use_text),"%s",g->triggers[found].hint);
            }
            if(g->imp->cvar_set){
                g->imp->cvar_set(g->eng,"ui_trigger_use_available","1");
                g->imp->cvar_set(g->eng,"ui_trigger_use_text",g->trig_use_text);
            }
        }
        if(pressed&8){
            GscArgument actor;memset(&actor,0,sizeof(actor));
            actor.kind=4;actor.integer=-3-client;
            gsc_runtime_notify(g->runtime,g->triggers[found].id,"trigger",&actor,1);
        }
    }else if(client==0 && g->imp->cvar_set){
        g->imp->cvar_set(g->eng,"ui_trigger_use_available","0");
        g->imp->cvar_set(g->eng,"ui_trigger_use_text","");
    }
}


static float turret_angle(float x) { x=fmodf(x+180.f,360.f);if(x<0)x+=360.f;return x-180.f; }
static float turret_clamp(float x,float lo,float hi) { return x<lo?lo:x>hi?hi:x; }
static float turret_number(const char* data,const char* key,float fallback) {
    char needle[80];const char* p;char* end;float value;
    snprintf(needle,sizeof(needle),"\\%s\\",key);p=strstr(data,needle);
    if(!p)return fallback;
    value=strtof(p+strlen(needle),&end);
    return end!=p+strlen(needle) && (*end=='\\' || !*end) && isfinite(value)?value:fallback;
}
static void turret_init(CodGame* g) {
    int ids[COD_TURRETS],i;CodTurrets* ts=&g->turrets;
    g->hint_available=0;g->last_hint=-1;
    if(g->imp && g->imp->cvar_set){g->imp->cvar_set(g->eng,"ui_default_use_key","F");g->imp->cvar_set(g->eng,"ui_default_crouch_key","C");g->imp->cvar_set(g->eng,"ui_default_prone_key","CTRL");g->imp->cvar_set(g->eng,"ui_default_melee_key","SHIFT");g->imp->cvar_set(g->eng,"ui_use_available","0");g->imp->cvar_set(g->eng,"ui_turret_use_available","0");g->imp->cvar_set(g->eng,"ui_turret_use_text","use MG42");g->imp->cvar_set(g->eng,"ui_use_icon","gfx/icons/hint_usable.dds");}
    memset(ts,0,sizeof(*ts));for(i=0;i<COD_CLIENTS;i++)ts->clients[i].mounted=-1;
    if(!g->imp || g->imp->api_version<6 || !g->imp->player_view || !g->imp->player_view_lock || !g->imp->entity_find)return;
    ts->count=host_find(g,"classname","misc_mg42",ids,COD_TURRETS);
    for(i=0;i<ts->count;i++) {
        CodTurret* t=&ts->guns[i];const char* value;char path[160];unsigned char* data=NULL;unsigned int size=0;
        t->id=ids[i];t->owner=-1;t->damage=60;t->delay=50;t->left=t->right=45;t->top=t->bottom=40;t->spacing=46;
        value=host_key(g,t->id,"origin");if(sscanf(value,"%f %f %f",&t->origin[0],&t->origin[1],&t->origin[2])!=3){t->owner=-2;continue;}
        value=host_key(g,t->id,"angles");sscanf(value,"%f %f",&t->pitch,&t->yaw);
        value=host_key(g,t->id,"weaponinfo");
        snprintf(path,sizeof(path),"weapons/%s/%s",g->singleplayer?"sp":"mp",value&&*value?value:(g->singleplayer?"mg42_bipod_stand":"mg42_bipod_stand_mp"));
        if(g->imp->fs_read && g->imp->fs_read(g->eng,path,&data,&size)) {
            char* text=(char*)malloc((size_t)size+1);
            if(text) {memcpy(text,data,size);text[size]=0;
                t->left=turret_clamp(turret_number(text,"leftArc",45),0,180);t->right=turret_clamp(turret_number(text,"rightArc",45),0,180);
                t->top=turret_clamp(turret_number(text,"topArc",40),0,89);t->bottom=turret_clamp(turret_number(text,"bottomArc",40),0,89);
                t->spacing=turret_clamp(turret_number(text,"playerPositionDist",46),16,96);
                t->damage=(int)turret_clamp(turret_number(text,"damage",60),1,1000);
                t->delay=(int)turret_clamp(turret_number(text,"fireTime",.05f)*1000,10,5000);free(text);
            }if(g->imp->fs_free)g->imp->fs_free(g->eng,data);
        }

        {const char* model=host_key(g,t->id,"model");char tags[256];unsigned char* raw=NULL;unsigned int bytes=0;
         t->aim[2]=13;memcpy(t->butt,t->aim,sizeof(t->aim));t->butt[0]-=46;memcpy(t->flash,t->aim,sizeof(t->aim));t->flash[0]+=11;
         if(model && *model){snprintf(tags,sizeof(tags),"%s.hxtags",model);
          if(g->imp->fs_read(g->eng,tags,&raw,&bytes)) {char* txt=(char*)malloc(bytes+1);if(txt){char* line;memcpy(txt,raw,bytes);txt[bytes]=0;
           line=strstr(txt,"tag_aim ");if(line)sscanf(line+8,"%f %f %f",&t->aim[0],&t->aim[1],&t->aim[2]);
           line=strstr(txt,"tag_butt ");if(line)sscanf(line+9,"%f %f %f",&t->butt[0],&t->butt[1],&t->butt[2]);free(txt);}g->imp->fs_free(g->eng,raw);}
         }
        }

        {float rad=t->yaw*.01745329252f,start[3],end[3],f=1,nx,ny,nz;int step;
         start[0]=t->origin[0]+cosf(rad)*t->aim[0]-sinf(rad)*t->aim[1];start[1]=t->origin[1]+sinf(rad)*t->aim[0]+cosf(rad)*t->aim[1];start[2]=t->origin[2]+t->aim[2];t->rest=-90;
         if(g->imp->trace)for(step=0;step<=30;step++){float pitch=-3.f*step*.01745329252f,dx=t->butt[0]-t->aim[0],dy=t->butt[1]-t->aim[1],dz=t->butt[2]-t->aim[2];float x=cosf(pitch)*dx+sinf(pitch)*dz,z=-sinf(pitch)*dx+cosf(pitch)*dz;
           end[0]=start[0]+cosf(rad)*x-sinf(rad)*dy;end[1]=start[1]+sinf(rad)*x+cosf(rad)*dy;end[2]=start[2]+z;
           g->imp->trace(g->eng,start[0],start[1],start[2],end[0],end[1],end[2],0,0,0,0,0,0,17,&f,&nx,&ny,&nz);
           if(f<1){t->rest=-3.f*step;break;}
         }
         if(g->imp->api_version>=7 && g->imp->model_joint_angles) {
           int manned = 0, ti;
           for (ti = 0; ti < 16; ++ti) {
             if (g->sp_turrets[ti].active && g->sp_turrets[ti].entity == t->id && g->sp_turrets[ti].gunner >= 0) {
               manned = 1;
               break;
             }
           }
           g->imp->model_joint_angles(g->eng, t->id, "mg01", manned ? 0.f : t->rest, 0);
         }
        }
        on_precache(g,GSC_PC_WEAPON,path);
        value=host_key(g,t->id,"model");if(value&&*value)on_precache(g,GSC_PC_MODEL,value);
    }
    if(g->imp->cvar_set){char n[24];snprintf(n,sizeof(n),"%d",ts->count);g->imp->cvar_set(g->eng,"g_mg42_count",n);g->imp->cvar_set(g->eng,"ui_mg42_mounted","0");}
}
static void turret_release(CodGame* g,int client) {
    CodTurretClient* c;CodTurret* t;
    if(client<0 || client>=COD_CLIENTS)return;
    c=&g->turrets.clients[client];if(c->mounted<0)return;
    if(client==0)g->hint_available=0;
    t=&g->turrets.guns[c->mounted];t->owner=-1;c->mounted=-1;c->next_fire=0;
    if(g->imp && g->imp->api_version>=6 && g->imp->player_view_lock)g->imp->player_view_lock(g->eng,client,NULL,0,0);
    if(g->imp && g->imp->api_version>=7 && g->imp->model_joint_angles)g->imp->model_joint_angles(g->eng,t->id,"mg01",t->rest,0);
    gsc_runtime_notify(g->runtime,t->id,"deactivated",NULL,0);
    if(client==0 && g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"ui_mg42_mounted","0");
}
static void turret_think(CodGame* g,int client,int buttons,float pitch,float yaw) {
    CodTurretClient* c;hxSGPlayerView v;CodTurret* t=NULL;int pressed,i,time;
    if(client<0 || client>=COD_CLIENTS || !g->imp || g->imp->api_version<6 || !g->imp->player_view || !g->imp->player_view_lock)return;
    if(client==0)g->hint_available=0;
    c=&g->turrets.clients[client];pressed=buttons&~c->buttons;c->buttons=buttons;
    if(!g->imp->player_view(g->eng,client,&v) || v.health<=0){turret_release(g,client);return;}
    if(c->mounted>=0) {
        if(!v.locked){turret_release(g,client);return;}
        if(pressed&8){turret_release(g,client);return;}
        t=&g->turrets.guns[c->mounted];
    } else if(v.grounded && g->imp->trace) {
        float best=96.f*96.f;
        for(i=0;i<g->turrets.count;i++) {
            CodTurret* candidate=&g->turrets.guns[i];float dx=candidate->origin[0]-v.origin[0],dy=candidate->origin[1]-v.origin[1],dz=candidate->origin[2]-v.eye[2];
            float d=dx*dx+dy*dy+dz*dz,f=1,nx,ny,nz,rad=candidate->yaw*.01745329252f;
            float target[3]={candidate->origin[0]+cosf(rad)*candidate->aim[0]-sinf(rad)*candidate->aim[1],candidate->origin[1]+sinf(rad)*candidate->aim[0]+cosf(rad)*candidate->aim[1],candidate->origin[2]+candidate->aim[2]};
            const char* visible=host_key(g,candidate->id,"visible");
            if(g->singleplayer && sp_flag(g,candidate->id,"@unusable"))continue;
            if(candidate->owner!=-1 || (*visible && !atoi(visible)) || d>=best || dx*cosf(rad)+dy*sinf(rad)<=0)continue;
            /* Interact from behind and while looking toward the gun, not through walls. */
            if(dx*cosf(yaw*.01745329252f)+dy*sinf(yaw*.01745329252f)<.5f*sqrtf(dx*dx+dy*dy))continue;
            g->imp->trace(g->eng,v.eye[0],v.eye[1],v.eye[2],target[0],target[1],target[2],0,0,0,0,0,0,17,&f,&nx,&ny,&nz);
            if(f<.999f)continue;
            t=candidate;best=d;
        }
        if(t) {
            float rad=t->yaw*.01745329252f,end[3],f=1,nx,ny,nz;int solid;
            c->anchor[0]=t->origin[0]-cosf(rad)*t->spacing;c->anchor[1]=t->origin[1]-sinf(rad)*t->spacing;c->anchor[2]=v.origin[2];
            solid=g->imp->trace(g->eng,v.origin[0],v.origin[1],v.origin[2],c->anchor[0],c->anchor[1],c->anchor[2],-15,-15,-24,15,15,32,17,&f,&nx,&ny,&nz);
            if(solid || f<.999f)return;
            memcpy(end,c->anchor,sizeof(end));end[2]-=48;
            solid=g->imp->trace(g->eng,c->anchor[0],c->anchor[1],c->anchor[2],end[0],end[1],end[2],-15,-15,-24,15,15,32,17,&f,&nx,&ny,&nz);
            if(solid || f>=1 || nz<.55f)return;
            c->anchor[2]+=(end[2]-c->anchor[2])*f;
            if(client==0)g->hint_available=1;
            if(!(pressed&8))return;
            c->mounted=(int)(t-g->turrets.guns);t->owner=client;
            if(client==0 && g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"ui_mg42_mounted","1");
            {GscArgument actor;memset(&actor,0,sizeof(actor));actor.kind=4;actor.integer=-3-client;gsc_runtime_notify(g->runtime,t->id,"activated",&actor,1);}
        }
    }
    if(!t)return;
    if(client==0)g->hint_available=1;
    pitch=t->pitch+turret_clamp(turret_angle(pitch-t->pitch),-t->top,t->bottom);
    yaw=t->yaw+turret_clamp(turret_angle(yaw-t->yaw),-t->left,t->right);
    if(g->imp->api_version>=7 && g->imp->model_joint_angles)g->imp->model_joint_angles(g->eng,t->id,"mg01",pitch-t->pitch,turret_angle(yaw-t->yaw));
    if(!g->imp->player_view_lock(g->eng,client,c->anchor,pitch,yaw)){turret_release(g,client);return;}
    time=g->imp->level_time_ms?g->imp->level_time_ms(g->eng):0;
    if((buttons&1) && time>=c->next_fire && g->imp->player_hitscan) {
        float eye[3];for(i=0;i<3;i++)eye[i]=c->anchor[i]+v.eye[i]-v.origin[i];
        /* Camera ray fallback until animated native muzzle tags are available. */
        if(g->imp->player_hitscan(g->eng,client,eye,pitch,yaw,t->damage,8192)) {
            c->next_fire=time+t->delay;gsc_runtime_notify(g->runtime,t->id,"fire",NULL,0);
        }
    }
}

static int native_name(const char* a,const char* b) {
    while(*a&&*b){unsigned x=(unsigned char)*a++,y=(unsigned char)*b++;
        if(x>='A'&&x<='Z')x+=32;if(y>='A'&&y<='Z')y+=32;if(x!=y)return 0;}
    return *a==*b;
}
static int scene_vec(const GscNativeValue *value, float out[3]) {
    int i;
    if (value->kind != GSC_NATIVE_VECTOR)
        return 0;
    for (i = 0; i < 3; i++) {
        if (!isfinite(value->vector[i]) || fabs(value->vector[i]) > 1e7)
            return 0;
        out[i] = (float)value->vector[i];
    }
    return 1;
}
static float scene_fx_number(const char *text, const char *key, float fallback) {
    const char *p = text;
    size_t n = strlen(key);
    while ((p = strstr(p, key)) != NULL) {
        if ((p == text || isspace((unsigned char)p[-1])) && isspace((unsigned char)p[n])) {
            char *end;
            float f = strtof(p + n, &end);
            if (end != p + n && isfinite(f))
                return f;
        }
        p += n;
    }
    return fallback;
}
static int scene_fx_path(const char *name, char path[256]) {
    char clean[256];
    size_t n;
    int suffix;
    if (!name) return 0;
    while (*name && isspace((unsigned char)*name)) name++;
    n = strlen(name);
    while (n > 0 && isspace((unsigned char)name[n - 1])) n--;
    if (!n || n >= 240)
        return 0;
    memcpy(clean, name, n);
    clean[n] = '\0';
    if (strstr(clean, "..") || strchr(clean, ':'))
        return 0;
    suffix = n >= 4 && native_name(clean + n - 4, ".efx");
    return snprintf(path, 256, "%s%s%s",
                    (n >= 3 && !strncmp(clean, "fx/", 3)) ? "" : "fx/",
                    clean, suffix ? "" : ".efx") < 256;
}
static void scene_fx_parse_text(CodGame *g, CodFx *fx, char *text, int rdepth) {
    char *p = text;
    if (!g || !fx || !text || rdepth > 4) return;
    while (*p && fx->count < 16) {
        char *begin, *end, *shaders, *sizeblock;
        int depth = 0, part, matched = 0, is_runner = 0;
        while (*p && isspace((unsigned char)*p)) p++;
        if (!*p) break;
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if ((strncmp(p, "Particle", 8) == 0 && (isspace((unsigned char)p[8]) || p[8] == '{')) ||
            (strncmp(p, "OrientedParticle", 16) == 0 && (isspace((unsigned char)p[16]) || p[16] == '{')) ||
            (strncmp(p, "Tail", 4) == 0 && (isspace((unsigned char)p[4]) || p[4] == '{')) ||
            (strncmp(p, "Line", 4) == 0 && (isspace((unsigned char)p[4]) || p[4] == '{')) ||
            (strncmp(p, "Cylinder", 8) == 0 && (isspace((unsigned char)p[8]) || p[8] == '{'))) {
            matched = 1;
        } else if (strncmp(p, "FxRunner", 8) == 0 && (isspace((unsigned char)p[8]) || p[8] == '{')) {
            is_runner = 1;
        }
        begin = strchr(p, '{');
        if (!begin) break;
        for (end = begin; *end; end++) {
            if (*end == '{') depth++;
            else if (*end == '}' && !--depth) break;
        }
        if (!*end) break;
        *end = 0;
        if (is_runner && rdepth < 4) {
            char *pf = strstr(begin, "playfx");
            if (pf && (pf = strchr(pf, '[')) != NULL) {
                char *q = pf + 1;
                while (*q && *q != ']' && fx->count < 16) {
                    char child_name[192], child_path[256];
                    char *child_text = NULL;
                    size_t child_sz = 0, cn = 0;
                    while (*q && isspace((unsigned char)*q)) q++;
                    if (*q == ']' || !*q) break;
                    if (*q == '"') q++;
                    while (q[cn] && !isspace((unsigned char)q[cn]) && q[cn] != ']' && q[cn] != '"' && cn < sizeof(child_name) - 1)
                        cn++;
                    if (!cn) break;
                    memcpy(child_name, q, cn);
                    child_name[cn] = 0;
                    q += cn;
                    if (*q == '"') q++;
                    if (scene_fx_path(child_name, child_path) &&
                        host_read(g, child_path, &child_text, &child_sz) && child_sz <= 1024 * 1024) {
                        scene_fx_parse_text(g, fx, child_text, rdepth + 1);
                    }
                    free(child_text);
                }
            }
        } else if (matched && fx->count < 16) {
            part = fx->count;
            shaders = strstr(begin, "shaders");
            sizeblock = strstr(begin, "size");
            if (shaders && (shaders = strchr(shaders, '[')) != NULL) {
                char *q = shaders + 1;
                size_t n = 0;
                while (isspace((unsigned char)*q)) q++;
                if (*q == '"') q++;
                while (q[n] && !isspace((unsigned char)q[n]) && q[n] != ']' && q[n] != '"' && n < 191)
                    n++;
                if (n) {
                    hxSGParticle *def = &fx->parts[part];
                    int cnt = (int)scene_fx_number(begin, "count", 1);
                    float life = scene_fx_number(begin, "life", 500) * .001f;
                    if (cnt < 1) cnt = 1;
                    if (cnt > 64) cnt = 64;
                    if (life <= 0.02f) life = 0.5f;
                    if (life > 30.f) life = 30.f;
                    memcpy(fx->shaders[part], q, n);
                    fx->shaders[part][n] = 0;
                    def->material = fx->shaders[part];
                    def->count = cnt;
                    def->lifetime = life;
                    def->speed = scene_fx_number(begin, "velocity", 40);
                    def->gravity = scene_fx_number(begin, "gravity", 0);
                    def->start_size = fabsf(sizeblock ? scene_fx_number(sizeblock, "start", 10) : 10);
                    def->end_size = fabsf(sizeblock ? scene_fx_number(sizeblock, "end", 40) : 40);
                    on_precache(g, GSC_PC_SHADER, def->material);
                    fx->count++;
                }
            }
        }
        p = end + 1;
    }
}

static void scene_fx_prepare(CodGame *g, const char *name) {
    char path[256], *text = NULL;
    size_t size;
    int id;
    if (!scene_fx_path(name, path))
        return;
    for (id = 0; id < 64; id++)
        if (g->effects[id].active && !strcmp(g->effects[id].name, path))
            return;
    if (g->clock_started) {
        host_error(g, "GSC FX must be precached before gameplay");
        return;
    }
    for (id = 0; id < 64; id++)
        if (!g->effects[id].active)
            break;
    if (id == 64 || !host_read(g, path, &text, &size) || size > 1024 * 1024) {
        free(text);
        host_error(g, "GSC FX precache failed");
        return;
    }
    {
        CodFx *fx = &g->effects[id];
        memset(fx, 0, sizeof(*fx));
        strcpy(fx->name, path);
        scene_fx_parse_text(g, fx, text, 0);
        fx->active = fx->count > 0;
        if (!fx->active)
            host_error(g, "GSC FX has no supported particle elements");
    }
    free(text);
}
static int scene_fx_native(CodGame *g, const char *name, int receiver, const GscNativeValue *args,
                           int argc) {
    char path[256];
    float origin[3], forward[3] = {0, 0, 1};
    int i;
    if (receiver || (!native_name(name, "playFx") && !native_name(name, "playFxOnTag")))
        return 0;
    if (native_name(name, "playFxOnTag")) {
        int ent_id;
        if (argc != 3 || (args[0].kind != GSC_NATIVE_STRING && args[0].kind != GSC_NATIVE_INT) ||
            args[1].kind != GSC_NATIVE_ENTITY || args[2].kind != GSC_NATIVE_STRING ||
            !g->imp->particle_emit)
            return -1;
        if (args[0].kind == GSC_NATIVE_STRING) {
            if (!scene_fx_path(args[0].text, path)) return -1;
        } else {
            path[0] = 0;
        }
        ent_id = args[1].integer;
        if (ent_id <= -3) {
            hxSGPlayerView view;
            if (!g->imp->player_view || !g->imp->player_view(g->eng, -3 - ent_id, &view)) return -1;
            memcpy(origin, view.origin, sizeof(origin));
        } else if (ent_id >= 0) {
            const char* raw;
            if (!g->imp->entity_transform || !g->imp->entity_transform(g->eng, ent_id, NULL, NULL, origin, NULL)) {
                raw = host_key(g, ent_id, "origin");
                if (!raw || sscanf(raw, "%f %f %f", &origin[0], &origin[1], &origin[2]) != 3) return -1;
            }
        } else return -1;
        for (i = 0; i < 64; i++)
            if (g->effects[i].active && ((path[0] && !strcmp(g->effects[i].name, path)) || (args[0].kind == GSC_NATIVE_INT && i == args[0].integer))) {
                int emitted = g->imp->particle_emit(g->eng, origin, forward, g->effects[i].parts,
                                                    g->effects[i].count);
                return (emitted || g->singleplayer) ? 1 : -1;
            }
        return 1;
    }
    if (argc < 2 || argc > 4 || !g->imp->particle_emit)
        return -1;
    if (args[0].kind == GSC_NATIVE_UNDEFINED && g->singleplayer)
        return 1;
    if ((args[0].kind != GSC_NATIVE_STRING && args[0].kind != GSC_NATIVE_INT) ||
        !scene_vec(args + 1, origin))
        return -1;
    if (args[0].kind == GSC_NATIVE_STRING) {
        if (!scene_fx_path(args[0].text, path))
            return g->singleplayer ? 1 : -1;
    } else {
        path[0] = 0;
    }
    if (argc >= 3 && !scene_vec(args + 2, forward))
        return -1;
    if (argc == 4) {
        float up[3];
        if (!scene_vec(args + 3, up))
            return -1;
    }
    for (i = 0; i < 64; i++)
        if (g->effects[i].active &&
            ((path[0] && !strcmp(g->effects[i].name, path)) ||
             (args[0].kind == GSC_NATIVE_INT && i == args[0].integer))) {
            int emitted = g->imp->particle_emit(g->eng, origin, forward, g->effects[i].parts,
                                                g->effects[i].count);
            return (emitted || g->singleplayer) ? 1 : -1;
        }
    return g->singleplayer ? 1 : -1;
}

#define COD_HUD_BASE 1073741824
static float presentation_fraction(int now, int start, int end) {
    return end <= start || now >= end ? 1 : now <= start ? 0 : (float)(now - start) / (end - start);
}
static hxSGHud presentation_current(CodGame *g, CodHud *h) {
    hxSGHud value = h->value;
    float t;
    int i;
    if (h->fade_end) {
        t = presentation_fraction(g->scene_now, h->fade_start, h->fade_end);
        for (i = 0; i < 4; i++)
            value.color[i] = h->fade_from[i] + (value.color[i] - h->fade_from[i]) * t;
    }
    if (h->move_end) {
        t = presentation_fraction(g->scene_now, h->move_start, h->move_end);
        value.x = h->move_from[0] + (value.x - h->move_from[0]) * t;
        value.y = h->move_from[1] + (value.y - h->move_from[1]) * t;
    }
    if (h->scale_end) {
        t = presentation_fraction(g->scene_now, h->scale_start, h->scale_end);
        value.width = h->scale_from[0] + (value.width - h->scale_from[0]) * t;
        value.height = h->scale_from[1] + (value.height - h->scale_from[1]) * t;
    }
    return value;
}
static int presentation_sync(CodGame *g, int id) {
    if(g->hud[id].retired_owner)return 1;
    CodHud *h = &g->hud[id];
    hxSGHud value = presentation_current(g, h);
    value.text = h->text;
    value.shader = h->shader;
    return g->imp->hud_update && g->imp->hud_update(g->eng, id, h->active ? &value : NULL);
}
static int presentation_number(const GscNativeValue *v, double *n) {
    if (v->kind == GSC_NATIVE_INT)
        *n = v->integer;
    else if (v->kind == GSC_NATIVE_FLOAT)
        *n = v->number;
    else
        return 0;
    return isfinite(*n);
}
static int presentation_field(CodGame *g, int entity, const char *name, const GscNativeValue *value,
                              GscNativeValue *out) {
    int id, i;
    double number;
    CodHud *h;
    float *target = NULL;
    if (entity < COD_HUD_BASE)
        return 0;
    for (id = 0; id < 128; id++)
        if (g->hud[id].active && g->hud[id].handle == entity - COD_HUD_BASE)
            break;
    if (id == 128)
        return -1;
    h = &g->hud[id];
    if (native_name(name, "x"))
        target = &h->value.x;
    else if (native_name(name, "y"))
        target = &h->value.y;
    else if (native_name(name, "alpha"))
        target = &h->value.color[3];
    else if (native_name(name, "fontScale"))
        target = &h->value.scale;
    if (target) {
        if (value) {
            if (!presentation_number(value, &number))
                return -1;
            *target = (float)number;
            return presentation_sync(g, id) ? 1 : -1;
        }
        out->kind = GSC_NATIVE_FLOAT;
        out->number = *target;
        return 1;
    }
    if (native_name(name, "color")) {
        if (value) {
            if (value->kind != GSC_NATIVE_VECTOR)
                return -1;
            for (i = 0; i < 3; i++) {
                if (value->vector[i] < 0 || value->vector[i] > 1 || !isfinite(value->vector[i]))
                    return -1;
            }
            for (i = 0; i < 3; i++)
                h->value.color[i] = (float)value->vector[i];
            return presentation_sync(g, id) ? 1 : -1;
        }
        out->kind = GSC_NATIVE_VECTOR;
        for (i = 0; i < 3; i++)
            out->vector[i] = h->value.color[i];
        return 1;
    }
    if (native_name(name, "alignX") || native_name(name, "alignY") ||
        native_name(name, "horzAlign") || native_name(name, "vertAlign")) {
        int horizontal = native_name(name, "alignX") || native_name(name, "horzAlign");
        int *align = horizontal ? &h->value.align_x : &h->value.align_y;
        if (value) {
            const char *s;
            if (value->kind != GSC_NATIVE_STRING)
                return -1;
            s = value->text;
            if (native_name(s, "left") || native_name(s, "top"))
                *align = 0;
            else if (native_name(s, "center") || native_name(s, "middle"))
                *align = 1;
            else if (native_name(s, "right") || native_name(s, "bottom"))
                *align = 2;
            else
                return -1;
            return presentation_sync(g, id) ? 1 : -1;
        }
        out->kind = GSC_NATIVE_STRING;
        out->text = *align == 1   ? "center"
                    : *align == 2 ? (horizontal ? "right" : "bottom")
                                  : (horizontal ? "left" : "top");
        return 1;
    }
    return 0;
}
static int objective_sync(CodGame *g, int id) {
    CodObjective *o = &g->objectives[id];
    if(o->active && o->player>=0){
        hxSGPlayerView view;if(!g->imp->player_view || !g->imp->player_view(g->eng,o->player,&view))return 0;
        memcpy(o->value.position,view.origin,sizeof(o->value.position));
    }
    o->value.icon = o->icon;
    return g->imp->objective_update &&
           g->imp->objective_update(g->eng, id, o->active ? &o->value : NULL);
}
static void sp_objective_demote_currents(CodGame *g, int keep_id) {
    int i;
    if (!g || !g->singleplayer) return;
    for (i = 0; i < 16; ++i) {
        if (i != keep_id && g->objectives[i].active && g->objectives[i].sp_state == 1) {
            g->objectives[i].sp_state = 3;
            g->objectives[i].value.state = 0;
            objective_sync(g, i);
        }
    }
}
static void sp_update_friendly_aim(CodGame* g) {
    hxSGPlayerView pv;
    float pitch, yaw, cp, sp, cy, sy, fx, fy, fz, max_t = 1024.f;
    float f = 1.f, nx = 0, ny = 0, nz = 0;
    int i, best = -1;
    float best_t = 1025.f;
    char fname[128] = "";
    if (!g || !g->singleplayer || !g->imp || !g->imp->cvar_set ||
        g->imp->api_version < 6 || !g->imp->player_view || !g->imp->entity_transform)
        return;
    if (!g->imp->player_view(g->eng, 0, &pv) || pv.health <= 0) {
        g->imp->cvar_set(g->eng, "ui_friendly_aim", "0");
        g->imp->cvar_set(g->eng, "ui_friendly_name", "");
        return;
    }
    pitch = pv.pitch * 0.01745329252f;
    yaw = pv.yaw * 0.01745329252f;
    cp = cosf(pitch); sp = sinf(pitch); cy = cosf(yaw); sy = sinf(yaw);
    fx = cp * cy; fy = cp * sy; fz = -sp;
    if (g->imp->trace) {
        g->imp->trace(g->eng, pv.eye[0], pv.eye[1], pv.eye[2],
                      pv.eye[0] + fx * max_t, pv.eye[1] + fy * max_t, pv.eye[2] + fz * max_t,
                      0, 0, 0, 0, 0, 0, 1, &f, &nx, &ny, &nz);
        if (isfinite(f) && f >= 0.f && f < 1.f) max_t *= f;
    }
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        CodActor* a = &g->actors[i];
        float apos[3] = {0, 0, 0}, rx, ry, rz, t, px, py, pz, dx, dy;
        if (!a->active || a->dead || a->team != 1) continue;
        if (!g->imp->entity_transform(g->eng, a->entity, NULL, NULL, apos, NULL)) continue;
        rx = apos[0] - pv.eye[0]; ry = apos[1] - pv.eye[1]; rz = (apos[2] + 40.f) - pv.eye[2];
        t = rx * fx + ry * fy + rz * fz;
        if (t < 12.f || t > max_t + 16.f || t >= best_t) continue;
        px = pv.eye[0] + fx * t; py = pv.eye[1] + fy * t; pz = pv.eye[2] + fz * t;
        dx = px - apos[0]; dy = py - apos[1];
        if (dx * dx + dy * dy <= 18.f * 18.f && pz >= apos[2] - 2.f && pz <= apos[2] + 72.f) {
            best = i;
            best_t = t;
        }
    }
    if (best >= 0) {
        int ent = g->actors[best].entity;
        if (g->runtime) {
            GscArgument nv;
            memset(&nv, 0, sizeof(nv));
            if (gsc_runtime_get_entity_value(g->runtime, ent, "name", NULL, &nv) &&
                nv.kind == GSC_NATIVE_STRING && nv.text && nv.text[0]) {
                const char* raw = (nv.text[0] == '@') ? (nv.text + 1) : nv.text;
                sp_loc_format(g, raw, NULL, 0, fname, sizeof(fname));
                if (!fname[0]) snprintf(fname, sizeof(fname), "%s", raw);
            }
        }
        if (!fname[0]) {
            const char* raw = host_key(g, ent, "script_friendname");
            if (!raw || !raw[0]) raw = host_key(g, ent, "name");
            if (raw && raw[0]) snprintf(fname, sizeof(fname), "%s", raw);
        }
        if (!fname[0]) {
            static const char* k_us_names[] = {
                "Pvt. Weir", "Pvt. Perlman", "Cpl. Holm", "Pvt. Avery",
                "Pvt. Fincher", "Pvt. McManus", "Cpl. Roe", "Pvt. Messerly",
                "Pvt. Kirkpatrick", "Pvt. Griffen", "Cpl. O'Neill", "Pvt. Farrell",
                "Pvt. Jacobs", "Pvt. Scott", "Pvt. Vickers", "Cpl. Vaughn"
            };
            snprintf(fname, sizeof(fname), "%s", k_us_names[(unsigned)ent % (sizeof(k_us_names) / sizeof(k_us_names[0]))]);
        }
        g->imp->cvar_set(g->eng, "ui_friendly_aim", "1");
        g->imp->cvar_set(g->eng, "ui_friendly_name", fname);
    } else {
        g->imp->cvar_set(g->eng, "ui_friendly_aim", "0");
        g->imp->cvar_set(g->eng, "ui_friendly_name", "");
    }
}

/* Slots 16..31 are the SP friendly overlay. Keep explicit vehicle markers
 * ahead of automatically collected soldiers and store membership in the VM. */
static void sp_compass_marker(CodGame *g, int slot, int ent) {
    CodObjective *o = &g->objectives[slot];
    if (o->active && o->value.entity == ent && o->value.state == 1) return;
    memset(o, 0, sizeof(*o));
    o->active = 1;
    o->player = -1;
    o->value.state = 1;
    o->value.team = -1;
    o->value.entity = ent;
    strcpy(o->icon, "gfx/hud/hud@objective_friendly.dds");
    if (!objective_sync(g,slot)) o->active = 0;
}

static int sp_compass_vehicle(CodGame *g, int index) {
    char key[24];
    GscArgument v;
    snprintf(key,sizeof(key),"@compassVehicle%d",index);
    if (gsc_runtime_get_entity_value(g->runtime,-1,key,NULL,&v) &&
        v.kind == GSC_NATIVE_ENTITY && v.integer >= 0) return v.integer;
    return -1;
}

static void sp_sync_friendly_compass(CodGame *g) {
    int hidden = 0, slot = 16;
    if (!g || !g->singleplayer || !g->runtime || !g->imp || !g->imp->objective_update) return;
    gsc_runtime_level_int(g->runtime,"@hideFriendlies",&hidden);
    for (int i=0; i<16; ++i) {
        int vehicle = sp_compass_vehicle(g,i);
        if (vehicle >= 0) sp_compass_marker(g,slot++,vehicle);
    }
    for (int ai=0; !hidden && ai<COD_MAX_ACTORS && slot<32; ++ai) {
        const CodActor *actor = &g->actors[ai];
        int ent = actor->entity;
        const char *value;
        GscArgument draw;
        if (!actor->active || actor->dead || actor->team != 1) continue;
        value = host_key(g,ent,"spawnflags");
        if (value && (atoi(value)&1)) continue;
        value = host_key(g,ent,"visible");
        if (value && *value && !atoi(value)) continue;
        value = host_key(g,ent,"_hx_deleted");
        if (value && atoi(value)) continue;
        value = host_key(g,ent,"model");
        if (!value || !*value) continue;
        if (gsc_runtime_get_entity_value(g->runtime,ent,"drawoncompass",NULL,&draw) &&
            draw.kind == GSC_NATIVE_INT && !draw.integer) continue;
        sp_compass_marker(g,slot++,ent);
    }
    while (slot < 32) {
        if (g->objectives[slot].active) {
            g->objectives[slot].active = 0;
            objective_sync(g,slot);
        }
        ++slot;
    }
}
static int format_native_text(const GscNativeValue* args,int argc,char* out,size_t capacity){
    int i;size_t used=0;
    if(argc<1 || argc>16 || args[0].kind!=GSC_NATIVE_STRING)return 0;
    for(i=0;i<argc;++i){
        char number[64];const char* part;size_t length;
        if(args[i].kind==GSC_NATIVE_STRING)part=args[i].text;
        else if(args[i].kind==GSC_NATIVE_INT){snprintf(number,sizeof(number),"%d",args[i].integer);part=number;}
        else if(args[i].kind==GSC_NATIVE_FLOAT){snprintf(number,sizeof(number),"%g",args[i].number);part=number;}
        else return 0;
        if(!part)return 0;length=strlen(part);
        if(used+length+(i?1:0)>=capacity)return 0;
        if(i)out[used++]='\x1f';memcpy(out+used,part,length);used+=length;
    }
    out[used]=0;return 1;
}
static int presentation_native(CodGame *g, const char *name, int receiver, int entity,
                               const GscNativeValue *args, int argc, GscNativeValue *out) {
    int id, i;
    double number;
    if (g->imp->api_version < 8)
        return 0;
    if (!receiver && (native_name(name, "newHudElem") || native_name(name, "newClientHudElem") ||
                      native_name(name, "newTeamHudElem"))) {
        int client = -1, team = -1;
        if (!g->imp->hud_update)
            return -1;
        if (native_name(name, "newClientHudElem")) {
            if (argc != 1 || args[0].kind != GSC_NATIVE_ENTITY || args[0].integer > -3)
                return -1;
            client = -3 - args[0].integer;
            if (client >= COD_CLIENTS)
                return -1;
        } else if (native_name(name, "newTeamHudElem")) {
            if (argc != 1 || args[0].kind != GSC_NATIVE_STRING)
                return -1;
            team = native_name(args[0].text, "allies") ? 0
                   : native_name(args[0].text, "axis") ? 1
                                                       : -1;
            if (team < 0)
                return -1;
        } else if (argc)
            return -1;
        for (id = 0; id < 128; id++) {
            int reserved = (id == g->announcement_id), k;
            for (k = 0; k < COD_CLIENTS && !reserved; k++) if (id == g->client_announcement_id[k]) reserved = 1;
            if (!g->hud[id].active && !reserved)
                break;
        }
        if (id == 128)
            return -1;
        {
            CodHud *h = &g->hud[id];
            memset(h, 0, sizeof(*h));
            if (g->hud_next >= INT_MAX - COD_HUD_BASE)
                return -1;
            h->handle = ++g->hud_next;
            h->active = 1;
            h->value.client = client;
            h->value.team = team;
            h->value.scale = 1;
            for (i = 0; i < 4; i++)
                h->value.color[i] = 1;
            if (!presentation_sync(g, id))
                return -1;
        }
        out->kind = GSC_NATIVE_ENTITY;
        out->integer = COD_HUD_BASE + g->hud[id].handle;
        return 1;
    }
    if (receiver && entity >= COD_HUD_BASE) {
        CodHud *h;
        for (id = 0; id < 128; id++)
            if (g->hud[id].active && g->hud[id].handle == entity - COD_HUD_BASE)
                break;
        if (id == 128)
            return -1;
        h = &g->hud[id];
        if (native_name(name, "fadeOverTime") || native_name(name, "moveOverTime") ||
            native_name(name, "scaleOverTime")) {
            hxSGHud current = presentation_current(g, h);
            int duration;
            int scaling = native_name(name, "scaleOverTime");
            if (argc != (scaling ? 3 : 1) || !presentation_number(args, &number) || number < 0 ||
                number > 86400 || g->scene_now > INT_MAX - (int)(number * 1000))
                return -1;
            duration = (int)(number * 1000);
            if (native_name(name, "fadeOverTime")) {
                h->fade_start = g->scene_now;
                h->fade_end = g->scene_now + duration;
                for (i = 0; i < 4; i++)
                    h->fade_from[i] = current.color[i];
            } else if (scaling) {
                double width, height;
                if (!presentation_number(args + 1, &width) ||
                    !presentation_number(args + 2, &height) || width < 0 || height < 0)
                    return -1;
                h->scale_start = g->scene_now;
                h->scale_end = g->scene_now + duration;
                h->scale_from[0] = current.width;
                h->scale_from[1] = current.height;
                h->value.width = (float)width;
                h->value.height = (float)height;
            } else {
                h->move_start = g->scene_now;
                h->move_end = g->scene_now + duration;
                h->move_from[0] = current.x;
                h->move_from[1] = current.y;
            }
            return presentation_sync(g, id) ? 1 : -1;
        }
        if (native_name(name, "destroy")) {
            if (argc)
                return -1;
            h->active = 0;
            return presentation_sync(g, id) ? 1 : -1;
        }
        if (native_name(name, "setText")) {
            int i;size_t used=0;
            if(argc<1 || argc>16 || args[0].kind!=GSC_NATIVE_STRING)return -1;
            for(i=0;i<argc;i++){
                char number[64];const char* part;size_t length;
                if(args[i].kind==GSC_NATIVE_STRING)part=args[i].text;
                else if(args[i].kind==GSC_NATIVE_INT){snprintf(number,sizeof(number),"%d",args[i].integer);part=number;}
                else if(args[i].kind==GSC_NATIVE_FLOAT){snprintf(number,sizeof(number),"%g",args[i].number);part=number;}
                else return -1;
                length=strlen(part);if(used+length+(i?1:0)>=sizeof(h->text))return -1;
                if(i)h->text[used++]='\x1f';memcpy(h->text+used,part,length);used+=length;
            }
            h->text[used]=0;h->shader[0]=0;h->timer=0;
            return presentation_sync(g,id)?1:-1;
        }
        if (native_name(name, "setValue")) {
            if (argc != 1 || !presentation_number(args, &number))
                return -1;
            snprintf(h->text, sizeof(h->text), "%g", number);
            h->shader[0] = 0;
            h->timer = 0;
            return presentation_sync(g, id) ? 1 : -1;
        }
        if (native_name(name, "setShader")) {
            if (argc != 3 || args[0].kind != GSC_NATIVE_STRING ||
                strlen(args[0].text) >= sizeof(h->shader))
                return -1;
            strcpy(h->shader, args[0].text);
            if (!presentation_number(args + 1, &number))
                return -1;
            h->value.width = (float)number;
            if (!presentation_number(args + 2, &number))
                return -1;
            h->value.height = (float)number;
            h->timer = 0;
            return presentation_sync(g, id) ? 1 : -1;
        }
        if (native_name(name, "setClock")) {
            double total = 60.0, w = 64.0, hh = 64.0;
            const char* sh = "gfx/hud/stopwatch.tga";
            float angle;
            if (argc < 1 || !presentation_number(args, &number) || number < 0 || number > 86400)
                return -1;
            if (argc >= 2) (void)presentation_number(args + 1, &total);
            if (argc >= 3 && args[2].kind == GSC_NATIVE_STRING && args[2].text[0]) {
                sh = native_name(args[2].text, "hudStopwatch") ? "gfx/hud/stopwatch.tga" : args[2].text;
            }
            if (argc >= 4) (void)presentation_number(args + 3, &w);
            if (argc >= 5) (void)presentation_number(args + 4, &hh);
            snprintf(h->shader, sizeof(h->shader), "%s", sh);
            h->value.width = (float)(w > 0 ? w : 64.0);
            h->value.height = (float)(hh > 0 ? hh : 64.0);
            h->timer = 0;
            h->clock_start = g->scene_now;
            h->clock_end = g->scene_now + (int)(number * 1000.0);
            h->clock_total = (float)(total > 0.0 ? total : 60.0);
            angle = (float)((number / (double)h->clock_total) * 360.0);
            snprintf(h->text, sizeof(h->text), "clock:%.1f", angle);
            return presentation_sync(g, id) ? 1 : -1;
        }
        if (native_name(name, "setTimer") || native_name(name, "setTimerUp") || native_name(name,"setTenthsTimer") || native_name(name,"setTenthsTimerUp")) {
            if (argc != 1 || !presentation_number(args, &number) || number < 0 || number > 86400)
                return -1;
            h->timer = native_name(name,"setTenthsTimer")?3:native_name(name,"setTenthsTimerUp")?4:native_name(name,"setTimer")?1:2;
            if (g->scene_now > INT_MAX - (int)(number * 1000))
                return -1;
            h->timer_end = g->scene_now + (h->timer==1 || h->timer==3 ? 1 : -1) * (int)(number * 1000);
            h->timer_last = -1;
            return 1;
        }
        return 0;
    }
    if (!receiver && !strncmp(name, "objective_", 10)) {
        CodObjective *o;
        if (argc < 1 || args[0].kind != GSC_NATIVE_INT || (id = args[0].integer) < 0 || id >= 32 ||
            !g->imp->objective_update)
            return -1;
        o = &g->objectives[id];
        if (native_name(name, "objective_add")) {
            if (argc < 2 || argc > 5)
                return -1;
            if (args[1].kind != GSC_NATIVE_STRING)
                return -1;
            if (o->active && !g->singleplayer)
                return -1;
            memset(o, 0, sizeof(*o));
            o->player=-1;
            o->active = 1;
            o->value.team = -1;
            o->value.entity = -1;
            if (g->singleplayer) {
                if (native_name(args[1].text, "current")) {
                    sp_objective_demote_currents(g, id);
                    o->sp_state = 1;
                    o->value.state = 1;
                } else if (native_name(args[1].text, "active")) {
                    o->sp_state = 3;
                    o->value.state = 0;
                } else if (native_name(args[1].text, "done")) {
                    o->sp_state = 2;
                    o->value.state = 2;
                } else if (native_name(args[1].text, "invisible") || native_name(args[1].text, "empty") || native_name(args[1].text, "failed")) {
                    o->sp_state = 0;
                    o->value.state = 0;
                } else
                    return -1;
            } else {
                if (native_name(args[1].text, "current") || native_name(args[1].text, "active"))
                    o->value.state = 1;
                else if (native_name(args[1].text, "done"))
                    o->value.state = 2;
                else if (native_name(args[1].text, "invisible") || native_name(args[1].text, "empty") || native_name(args[1].text, "failed"))
                    o->value.state = 0;
                else
                    return -1;
            }
            if (argc >= 3 && args[2].kind == GSC_NATIVE_STRING) {
                /* SP signature: objective_add(id, state, text [, pos]) */
                if (g->singleplayer) sp_loc_format(g, args[2].text, NULL, 0, o->desc, sizeof(o->desc));
                else snprintf(o->desc, sizeof(o->desc), "%s", args[2].text);
                if (argc >= 4) (void)scene_vec(args + 3, o->value.position);
            } else {
                if (argc >= 3 && !scene_vec(args + 2, o->value.position) && !g->singleplayer)
                    return -1;
                if (argc == 4) {
                    if (args[3].kind != GSC_NATIVE_STRING || strlen(args[3].text) >= sizeof(o->icon)) {
                        if (!g->singleplayer) return -1;
                    } else {
                        strcpy(o->icon, args[3].text);
                    }
                }
            }
            if (g->singleplayer && !o->icon[0])
                strcpy(o->icon, "gfx/hud/objective.dds");
        } else {
            /* HQ updates icon/team metadata after deleting the visible slot.
             * Preserve those properties without reactivating the objective. */
            if (!o->active && !native_name(name, "objective_delete") &&
                !native_name(name,"objective_icon") && !native_name(name,"objective_team") &&
                !native_name(name,"objective_string") && !native_name(name,"objective_current") &&
                !native_name(name,"objective_ring"))
                return -1;
            if (native_name(name, "objective_delete")) {
                if (argc != 1)
                    return -1;
                o->active = 0;
            } else if (native_name(name, "objective_position")) {
                if (argc != 2 || !scene_vec(args + 1, o->value.position))
                    return -1;
                o->value.entity = -1;
                o->player=-1;
            } else if (native_name(name, "objective_icon")) {
                if (argc != 2 || args[1].kind != GSC_NATIVE_STRING ||
                    strlen(args[1].text) >= sizeof(o->icon))
                    return -1;
                strcpy(o->icon, args[1].text);
            } else if (native_name(name, "objective_onEntity")) {
                if (argc != 2 || args[1].kind != GSC_NATIVE_ENTITY || args[1].integer==-1 || args[1].integer==-2 || args[1].integer < -3-(COD_CLIENTS-1))
                    return -1;
                o->player=args[1].integer<=-3?-3-args[1].integer:-1;
                o->value.entity = o->player>=0?-1:args[1].integer;
            } else if (native_name(name, "objective_team")) {
                if (argc != 2 || args[1].kind != GSC_NATIVE_STRING)
                    return -1;
                o->value.team = native_name(args[1].text, "allies") ? 0
                                : native_name(args[1].text, "axis") ? 1
                                : native_name(args[1].text, "none") ? -1
                                                                    : -2;
                if (o->value.team == -2)
                    return -1;
            } else if (native_name(name, "objective_state")) {
                if (argc != 2 || args[1].kind != GSC_NATIVE_STRING)
                    return -1;
                if (g->singleplayer) {
                    if (native_name(args[1].text, "current")) {
                        sp_objective_demote_currents(g, id);
                        o->sp_state = 1;
                        o->value.state = 1;
                        if (!o->icon[0]) strcpy(o->icon, "gfx/hud/objective.dds");
                    } else if (native_name(args[1].text, "active")) {
                        o->sp_state = 3;
                        o->value.state = 0;
                    } else if (native_name(args[1].text, "done")) {
                        o->sp_state = 2;
                        o->value.state = 2;
                    } else if (native_name(args[1].text, "invisible") || native_name(args[1].text, "empty") || native_name(args[1].text, "failed")) {
                        o->sp_state = 0;
                        o->value.state = 0;
                    } else
                        return -1;
                } else {
                    o->value.state = (native_name(args[1].text, "current") || native_name(args[1].text, "active")) ? 1
                                     : native_name(args[1].text, "done") ? 2
                                     : (native_name(args[1].text, "invisible") || native_name(args[1].text, "empty") || native_name(args[1].text, "failed")) ? 0
                                                                              : -1;
                    if (o->value.state < 0)
                        return -1;
                }
            } else if (native_name(name, "objective_string")) {
                if (argc >= 2 && args[1].kind == GSC_NATIVE_STRING && args[1].text[0]) {
                    if (g->singleplayer) sp_loc_format(g, args[1].text, args + 2, argc - 2, o->desc, sizeof(o->desc));
                    else snprintf(o->desc, sizeof(o->desc), "%s", args[1].text);
                    sp_sync_objectives_ui(g);
                }
                if (g->singleplayer && argc >= 2 && args[1].kind == GSC_NATIVE_STRING && args[1].text[0] &&
                    g->imp && g->imp->api_version >= 12 && g->imp->player_ui && g->players[0].active) {
                    g->imp->player_ui(g->eng, 0, 4, o->desc[0] ? o->desc : args[1].text, "");
                }
                return 1;
            } else if (native_name(name, "objective_ring")) {
                return 1;
            } else if (native_name(name, "objective_current")) {
                if (g->singleplayer) {
                    sp_objective_demote_currents(g, id);
                    o->sp_state = 1;
                    if (!o->icon[0]) strcpy(o->icon, "gfx/hud/objective.dds");
                }
                o->value.state = 1;
            } else
                return 0;
        }
        sp_sync_objectives_ui(g);
        return objective_sync(g, id) ? 1 : -1;
    }
    return 0;
}
static void presentation_tick(CodGame *g, int now) {
    int objective;
    for(objective=0;objective<32;++objective)if(g->objectives[objective].active && g->objectives[objective].player>=0)objective_sync(g,objective);
    int animated;
    for (animated = 0; animated < 128; animated++) {
        CodHud *h = &g->hud[animated];
        if (!h->active || (!h->fade_end && !h->move_end && !h->scale_end))
            continue;
        presentation_sync(g, animated);
        if (h->fade_end && now >= h->fade_end)
            h->fade_end = 0;
        if (h->move_end && now >= h->move_end)
            h->move_end = 0;
        if (h->scale_end && now >= h->scale_end)
            h->scale_end = 0;
    }

    int id;
    for (id = 0; id < 128; id++) {
        CodHud *h = &g->hud[id];
        if (!h->active) continue;
        if (h->clock_end > h->clock_start) {
            float rem = (h->clock_end > now) ? (float)(h->clock_end - now) * 0.001f : 0.f;
            float angle = (h->clock_total > 0.f) ? (rem / h->clock_total) * 360.f : 0.f;
            snprintf(h->text, sizeof(h->text), "clock:%.1f", angle);
            presentation_sync(g, id);
            if (now >= h->clock_end) h->clock_end = h->clock_start;
        }
        if (h->timer) {
            const int divisor=h->timer>=3?100:1000;
            const int delta=h->timer==1 || h->timer==3?h->timer_end-now:now-h->timer_end;
            int seconds=delta>0?(delta+(h->timer==1 || h->timer==3?divisor-1:0))/divisor:0;
            if (seconds != h->timer_last) {
                h->timer_last = seconds;
                if(h->timer>=3)snprintf(h->text,sizeof(h->text),"%d.%d",seconds/10,seconds%10);
                else snprintf(h->text, sizeof(h->text), "%d:%02d", seconds / 60, seconds % 60);
                presentation_sync(g, id);
            }
        }
    }
}

static int scene_field(void *user, int entity, const char *name, const GscNativeValue *value,
                       GscNativeValue *out) {
    CodGame *g = (CodGame *)user;
    float v[3];
    int rotation = native_name(name, "angles"), i;
    {
        int status = presentation_field(g, entity, name, value, out);
        if (status)
            return status;
    }

    if (g->singleplayer && entity >= 0 && native_name(name,"health")) {
        CodActor *actor = actor_find(g,entity);
        if (actor) {
            if (value) {
                double health;
                if (!presentation_number(value,&health) || health > INT_MAX) return -1;
                if (health < 1) sp_actor_damage(g,actor,actor->health);
                else if (!actor->dead) actor->health = (int)health;
            } else {
                out->kind = GSC_NATIVE_INT;
                out->integer = actor->health;
            }
            return 1;
        }
    }
    if(entity<=-3 && native_name(name,"archivetime")){
        float seconds=0;double number=0;const int client=-3-entity;
        if(!g->imp || g->imp->api_version<16 || !g->imp->player_archive || client<0 || client>=COD_CLIENTS)return -1;
        if(value){if(!presentation_number(value,&number) || number<0 || number>60)return -1;seconds=(float)number;}
        if(!g->imp->player_archive(g->eng,client,value?&seconds:NULL,&seconds))return -1;
        if(!value){out->kind=GSC_NATIVE_FLOAT;out->number=seconds;}return 1;
    }

    if(entity<=-3 && (native_name(name,"headicon") || native_name(name,"headiconteam") || native_name(name,"statusicon"))){
        const int client=-3-entity,team_field=native_name(name,"headiconteam"),head=native_name(name,"headicon");char* field;
        if(client<0 || client>=COD_CLIENTS)return -1;
        field=team_field?g->players[client].headiconteam:head?g->players[client].headicon:g->players[client].statusicon;
        if(value){
            int team=-1;
            if(value->kind!=GSC_NATIVE_STRING || !g->imp || g->imp->api_version<15 || !g->imp->player_icon)return -1;
            if(team_field){
                if(strlen(value->text)>=16)return -1;team=native_name(value->text,"allies")?0:native_name(value->text,"axis")?1:-1;
                if(team<0 && !native_name(value->text,"none") && value->text[0])return -1;
            }else if(strlen(value->text)>=256)return -1;
            if(!g->imp->player_icon(g->eng,client,team_field?2:head?0:1,team_field?NULL:value->text,team))return -1;
            strcpy(field,value->text);
        }else{out->kind=GSC_NATIVE_STRING;out->text=field;}
        return 1;
    }

    if(entity<=-3 && g->imp && g->imp->api_version>=12 && g->imp->player_state) {
        int client=-3-entity;hxSGPlayerState state={0};
        int property=native_name(name,"health")?1:native_name(name,"score")?2:native_name(name,"deaths")?3:native_name(name,"sessionteam")?4:native_name(name,"sessionstate")?5:native_name(name,"spectatorclient")?6:0;
        if(client<0 || client>=COD_CLIENTS)return -1;
        if(native_name(name,"maxhealth")) {
            if(value){if(value->kind!=GSC_NATIVE_INT || value->integer<1 || value->integer>1000000)return -1;g->players[client].maxhealth=value->integer;}
            else {out->kind=GSC_NATIVE_INT;out->integer=g->players[client].maxhealth?g->players[client].maxhealth:100;}
            return 1;
        }
        if(property) {
            if(value){
                if(property<=3 || property==6){
                    if(value->kind!=GSC_NATIVE_INT)return -1;
                    state.mask=property==1?HX_PLAYER_HEALTH:property==2?HX_PLAYER_SCORE:property==3?HX_PLAYER_DEATHS:HX_PLAYER_SPECTATE;
                    state.health=value->integer;state.score=value->integer;state.deaths=value->integer;state.spectator=value->integer;
                }else{
                    if(value->kind!=GSC_NATIVE_STRING)return -1;
                    if(property==4){
                        int team=native_name(value->text,"axis")?1:native_name(value->text,"allies")?0:-1;
                        GscArgument pers={0};
                        if(native_name(value->text,"none") && gsc_runtime_get_entity_value(g->runtime,entity,"pers","team",&pers) && pers.kind==3)team=native_name(pers.text,"axis")?1:native_name(pers.text,"allies")?0:-1;
                        g->players[client].team=team;snprintf(g->players[client].sessionteam,sizeof(g->players[client].sessionteam),"%s",value->text);
                        if(g->imp->player_set_team)g->imp->player_set_team(g->eng,client,team);
                        state.mask=HX_PLAYER_TEAM|HX_PLAYER_VIEW_VARIANT;state.team=team;
                        state.view_variant=player_view_variant(g,team);
                    }else{
                        int mode=native_name(value->text,"playing")?1:native_name(value->text,"dead")?2:native_name(value->text,"intermission")?3:native_name(value->text,"spectator")?0:-1;
                        const int was_intermission = g->players[client].state == 3;
                        if(mode<0)return -1;
                        state.mask=HX_PLAYER_STATE;state.state=mode;
                        if(!g->imp->player_state(g->eng,client,&state,NULL))return -1;
                        g->players[client].state=mode;
                        if(was_intermission != (mode == 3) && g->imp->player_ui)
                            g->imp->player_ui(g->eng, client, mode == 3 ? 1 : 2, "scoreboard", "");
                        return 1;
                    }
                }
                return g->imp->player_state(g->eng,client,&state,NULL)?1:-1;
            }
            if(!g->imp->player_state(g->eng,client,NULL,&state))return -1;
            if(property==4 || property==5){out->kind=GSC_NATIVE_STRING;out->text=property==4?g->players[client].sessionteam:g->players[client].state==0?"spectator":g->players[client].state==1?"playing":g->players[client].state==2?"dead":"intermission";}
            else{out->kind=GSC_NATIVE_INT;out->integer=property==1?state.health:property==2?state.score:property==3?state.deaths:state.spectator;}
            return 1;
        }
    }


    if(entity<=-3 && native_name(name,"model")) {
        int client=-3-entity;if(client<0 || client>=COD_CLIENTS)return -1;
        if(value){if(value->kind!=GSC_NATIVE_STRING || !g->imp || g->imp->api_version<12 || !g->imp->player_model || strlen(value->text)>=256 || !g->imp->player_model(g->eng,client,0,value->text,""))return -1;strcpy(g->players[client].body,value->text);}
        else{out->kind=GSC_NATIVE_STRING;out->text=g->players[client].body;}return 1;
    }

    if(entity<=-3 && native_name(name,"name")) {
        const char* name;
        if(value || !g->imp || g->imp->api_version<11 || !g->imp->player_name || !(name=g->imp->player_name(g->eng,-3-entity)))return -1;
        out->kind=GSC_NATIVE_STRING;out->text=name;return 1;
    }
    if (!rotation && !native_name(name, "origin"))
        return 0;
    if (entity <= -3) {
        int client = -3 - entity;
        hxSGPlayerView view;
        if (client < 0 || client >= COD_CLIENTS || !g->imp)
            return -1;
        if (value) {
            hxSGPlayerState state = {0};
            if (!scene_vec(value, v) || g->imp->api_version < 12 || !g->imp->player_state)
                return -1;
            state.mask = rotation ? HX_PLAYER_ANGLES : HX_PLAYER_ORIGIN;
            if (rotation) memcpy(state.angles, v, sizeof(v));
            else memcpy(state.origin, v, sizeof(v));
            return g->imp->player_state(g->eng, client, &state, NULL) ? 1 : -1;
        }
        if (g->imp->api_version < 6 || !g->imp->player_view ||
            !g->imp->player_view(g->eng, client, &view))
            return -1;
        out->kind = GSC_NATIVE_VECTOR;
        if (rotation) {
            out->vector[0] = view.pitch;
            out->vector[1] = view.yaw;
            out->vector[2] = 0;
        } else {
            out->vector[0] = view.origin[0];
            out->vector[1] = view.origin[1];
            out->vector[2] = view.origin[2] - 24.f;
        }
        return 1;
    }
    if (entity < 0)
        return 0;
    if (!g->imp || g->imp->api_version < 8 || !g->imp->entity_transform)
        return -1;
    if (!rotation && g->imp->spawn_anchor_origin && atoi(host_key(g, entity, "spawn_anchor"))) {
        if (value) {
            if (!scene_vec(value, v))
                return -1;
            return g->imp->spawn_anchor_origin(g->eng, entity, v, NULL) ? 1 : -1;
        }
        if (!g->imp->spawn_anchor_origin(g->eng, entity, NULL, v))
            return -1;
        out->kind = GSC_NATIVE_VECTOR;
        for (i = 0; i < 3; i++)
            out->vector[i] = v[i];
        return 1;
    }
    if (value) {
        if (!scene_vec(value, v))
            return -1;
        if (!g->imp->entity_transform(g->eng, entity, rotation ? NULL : v, rotation ? v : NULL,
                                      NULL, NULL))
            return -1;
        for (i = 0; i < 256; i++)
            if (g->motions[i].active && g->motions[i].id == entity &&
                g->motions[i].rotation == rotation)
                g->motions[i].active = 0;
        return 1;
    }
    if (!g->imp->entity_transform(g->eng, entity, NULL, NULL, rotation ? NULL : v,
                                  rotation ? v : NULL))
        return -1;
    out->kind = GSC_NATIVE_VECTOR;
    for (i = 0; i < 3; i++)
        out->vector[i] = v[i];
    return 1;
}
static void scene_motion_tick(CodGame *g, int now) {
    int i, k;
    for (i = 0; i < 256; i++)
        if (g->motions[i].active) {
            CodMotion *m = &g->motions[i];
            float v[3];
            double t = now >= m->end     ? 1.0
                       : now <= m->start ? 0
                                         : (double)(now - m->start) / (m->end - m->start);
            if (t > 0 && t < 1 && (m->accel > 0 || m->decel > 0)) {
                const double duration = m->end - m->start, elapsed = now - m->start,
                             remaining = m->end - now;
                const double denominator = duration - .5 * (m->accel + m->decel);
                t = m->accel > 0 && elapsed < m->accel
                        ? .5 * elapsed * elapsed / m->accel / denominator
                    : m->decel > 0 && remaining < m->decel
                        ? 1 - .5 * remaining * remaining / m->decel / denominator
                        : (elapsed - .5 * m->accel) / denominator;
            }
            if (m->gravity) {
                double elapsed_sec = (double)(now - m->start) * 0.001;
                double max_sec = (double)(m->end - m->start) * 0.001;
                if (elapsed_sec > max_sec) elapsed_sec = max_sec;
                v[0] = (float)(m->from[0] + m->velocity[0] * elapsed_sec);
                v[1] = (float)(m->from[1] + m->velocity[1] * elapsed_sec);
                v[2] = (float)(m->from[2] + m->velocity[2] * elapsed_sec - 0.5 * 800.0 * elapsed_sec * elapsed_sec);
            } else {
                for (k = 0; k < 3; k++)
                    v[k] = (float)(m->from[k] + (m->to[k] - m->from[k]) * t);
            }
            if (!g->imp->entity_transform(g->eng, m->id, m->rotation ? NULL : v,
                                          m->rotation ? v : NULL, NULL, NULL)) {
                m->active = 0;
                host_error(g, "GSC mover transform rejected");
                continue;
            }
            if (t >= 1) {
                m->active = 0;
                gsc_runtime_notify(g->runtime, m->id, m->rotation ? "rotatedone" : "movedone", NULL,
                                   0);
            }
        }
}
static int vehicle_node(CodGame* g, const char* targetname) {
    int ids[64], count, i;
    if (!targetname || !*targetname) return -1;
    count = host_find(g, "targetname", targetname, ids, 64);
    for (i = 0; i < count; ++i) {
        const char* cls = host_key(g, ids[i], "classname");
        if (native_name(cls, "info_vehicle_node") || native_name(cls, "info_vehicle_node_rotate"))
            return ids[i];
    }
    return -1;
}

static int vehicle_pose(CodGame* g, int node, float pos[3], float angles[3]) {
    const char* raw;
    if (!g->imp->entity_transform(g->eng, node, NULL, NULL, pos, angles)) return 0;
    raw = host_key(g, node, "angles");
    if (raw && *raw) sscanf(raw, "%f %f %f", angles, angles + 1, angles + 2);
    return 1;
}

static int sp_vehicle_is_aircraft(CodGame* g, int ent) {
    const char* m = host_key(g, ent, "model");
    const char* vt = host_key(g, ent, "vehicletype");
    if (m && (strstr(m, "c47") || strstr(m, "C47") || strstr(m, "stuka") || strstr(m, "Stuka") || strstr(m, "plane")))
        return 1;
    if (vt && (strstr(vt, "c47") || strstr(vt, "C47") || strstr(vt, "stuka") || strstr(vt, "Stuka") || strstr(vt, "plane")))
        return 1;
    return 0;
}

static void sp_vehicle_ground_z(CodGame* g, int ent, float pos[3]) {
    float f = 1.f, nx = 0.f, ny = 0.f, nz = 0.f;
    if (!g || !g->imp || !g->imp->trace || sp_vehicle_is_aircraft(g, ent)) return;
    if (!g->imp->trace(g->eng, pos[0], pos[1], pos[2] + 64.f, pos[0], pos[1], pos[2] - 256.f,
                       0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1, &f, &nx, &ny, &nz) &&
        isfinite(f) && f >= 0.f && f < 1.f && nz >= 0.55f) {
        pos[2] = (pos[2] + 64.f) + (-320.f) * f;
    }
}

static void vehicle_paths_tick(CodGame* g, int now) {
    size_t i;
    for (i = 0; i < sizeof(g->vehicle_paths) / sizeof(g->vehicle_paths[0]); ++i) {
        CodVehiclePath* path = &g->vehicle_paths[i];
        float pos[3], angles[3], fraction;
        int axis;
        int is_air;
        if (!path->active || !path->running) continue;
        is_air = sp_vehicle_is_aircraft(g, path->entity);
        if (path->wait_node >= 0 && path->node == path->wait_node) {
            path->wait_node = -1;
            gsc_runtime_notify(g->runtime, path->entity, "reached_wait_node", NULL, 0);
        }
        if (path->end && now >= path->end) {
            GscArgument veh_arg, node_arg;
            int reached = path->next;
            float end_pos[3] = { path->to[0], path->to[1], path->to[2] };
            sp_vehicle_ground_z(g, path->entity, end_pos);
            g->imp->entity_transform(g->eng, path->entity, end_pos, NULL, NULL, NULL);
            path->node = reached;
            path->end = 0;
            memset(&veh_arg, 0, sizeof(veh_arg));
            veh_arg.kind = 4;
            veh_arg.integer = path->entity;
            memset(&node_arg, 0, sizeof(node_arg));
            node_arg.kind = 4;
            node_arg.integer = reached;
            gsc_runtime_notify(g->runtime, reached, "trigger", &veh_arg, 1);
            gsc_runtime_notify(g->runtime, path->entity, "reached_node", &node_arg, 1);
            if (path->wait_node >= 0 && path->wait_node == reached) {
                path->wait_node = -1;
                gsc_runtime_notify(g->runtime, path->entity, "reached_wait_node", NULL, 0);
            }
        }
        if (!path->end) {
            float target_angles[3], distance_sq = 0;
            float speed = strtof(host_key(g, path->node, "speed"), NULL);
            if (path->switch_from >= 0 && path->node == path->switch_from && path->switch_to >= 0) {
                path->next = path->switch_to;
                path->switch_from = -1;
                path->switch_to = -1;
            } else {
                path->next = vehicle_node(g, host_key(g, path->node, "target"));
            }
            if (path->next < 0 || !vehicle_pose(g, path->node, path->from, path->angles) ||
                !vehicle_pose(g, path->next, path->to, target_angles)) {
                path->running = 0;
                scene_trace(g, "reached_end_node", "", path->entity);
                gsc_runtime_notify(g->runtime, path->entity, "reached_end_node", NULL, 0);
                continue;
            }
            if (!is_air) {
                float dx = path->to[0] - path->from[0], dy = path->to[1] - path->from[1];
                if (dx * dx + dy * dy > 1.f) {
                    float travel_yaw = atan2f(dy, dx) * 57.2957795f;
                    path->angles[0] = 0.f; path->angles[1] = travel_yaw; path->angles[2] = 0.f;
                    target_angles[0] = 0.f; target_angles[1] = travel_yaw; target_angles[2] = 0.f;
                }
            }
            for (axis = 0; axis < 3; ++axis) {
                float distance = path->to[axis] - path->from[axis];
                distance_sq += distance * distance;
                path->angle_delta[axis] = remainderf(target_angles[axis] - path->angles[axis], 360.f);
            }
            /* CoD vehicle path speed keys are in miles per hour; setSpeed overrides node speed. */
            if (path->speed_mph > 0.f) speed = path->speed_mph;
            if (!isfinite(speed) || speed <= 0) speed = 25.f;
            if (path->wait_speed_armed && fabsf(speed - path->wait_speed_mph) <= 0.5f) {
                path->wait_speed_armed = 0;
                gsc_runtime_notify(g->runtime, path->entity, "reached_wait_speed", NULL, 0);
            }
            path->start = now;
            path->end = now + (int)fmaxf(1.f, sqrtf(distance_sq) * 1000.f / (speed * 17.6f));
        }
        fraction = (float)(now - path->start) / (path->end - path->start);
        for (axis = 0; axis < 3; ++axis) {
            pos[axis] = path->from[axis] + fraction * (path->to[axis] - path->from[axis]);
            angles[axis] = path->angles[axis] + fraction * path->angle_delta[axis];
        }
        sp_vehicle_ground_z(g, path->entity, pos);
        if (!g->imp->entity_transform(g->eng, path->entity, pos, angles, NULL, NULL))
            path->active = 0;
    }
}

static void tag_angles(const float axes[9], float angles[3]) {
    const float degrees = 57.295779513f;
    angles[0] = -atan2f(axes[2], hypotf(axes[0], axes[1])) * degrees;
    angles[1] = atan2f(axes[1], axes[0]) * degrees;
    angles[2] = atan2f(axes[5], axes[8]) * degrees;
}

static const CodSceneRootClip* sp_root_clip(CodGame* g, const char* name, int load) {
    unsigned i;
    size_t size;
    char path[128];
    CodSceneRootClip* clip;
    for (i = 0; i < g->root_clip_count; ++i)
        if (native_name(g->root_clips[i].name, name))
            return g->root_clips[i].count ? &g->root_clips[i] : NULL;
    if (!load || g->root_clip_count >= sizeof(g->root_clips) / sizeof(*g->root_clips) ||
        strlen(name) >= sizeof(g->root_clips[0].name)) return NULL;
    clip = &g->root_clips[g->root_clip_count++];
    snprintf(clip->name, sizeof(clip->name), "%s", name);
    snprintf(path, sizeof(path), "cod/animation_roots/%s", name);
    if (!host_read(g, path, &clip->samples, &size)) return NULL;
    if (size % 16 || size > 65536u * 16u) return NULL;
    clip->count = (unsigned)(size / 16);
    for (i = 0; i < clip->count * 4; ++i) {
        float sample;
        memcpy(&sample, clip->samples + i * 4, sizeof(sample));
        if (!isfinite(sample)) {
            clip->count = 0;
            return NULL;
        }
    }
    return clip->count ? clip : NULL;
}

static void sp_root_pose(const CodSceneRootClip* clip, float progress, float pos[3], float angles[3]) {
    float a[4], b[4], t[4], axes[9], rotated[9];
    const float rad = 0.01745329252f;
    float p = angles[0] * rad, y = angles[1] * rad, r = angles[2] * rad;
    float sp = sinf(p), cp = cosf(p), sy = sinf(y), cy = cosf(y), sr = sinf(r), cr = cosf(r);
    float frame = progress * (clip->count - 1);
    unsigned first = (unsigned)frame, next = first + 1 < clip->count ? first + 1 : first;
    int i;
    memcpy(a, clip->samples + first * 16, sizeof(a));
    memcpy(b, clip->samples + next * 16, sizeof(b));
    for (i = 0; i < 3; ++i) t[i] = a[i] + (b[i] - a[i]) * (frame - first);
    t[3] = (a[3] + remainderf(b[3] - a[3], 360.f) * (frame - first)) * rad;
    axes[0] = cp * cy; axes[1] = cp * sy; axes[2] = -sp;
    axes[3] = sr * sp * cy - cr * sy; axes[4] = sr * sp * sy + cr * cy; axes[5] = sr * cp;
    axes[6] = cr * sp * cy + sr * sy; axes[7] = cr * sp * sy - sr * cy; axes[8] = cr * cp;
    for (i = 0; i < 3; ++i) {
        pos[i] += axes[i] * t[0] + axes[i + 3] * t[1] + axes[i + 6] * t[2];
        rotated[i] = axes[i] * cosf(t[3]) + axes[i + 3] * sinf(t[3]);
        rotated[i + 3] = axes[i + 3] * cosf(t[3]) - axes[i] * sinf(t[3]);
        rotated[i + 6] = axes[i + 6];
    }
    tag_angles(rotated, angles);
}

static void sp_root_update(CodGame* g, CodSceneRoot* root) {
    float pos[3], angles[3], progress;
    int elapsed = g->scene_now - root->start;
    if (atoi(host_key(g, root->entity, "_hx_deleted"))) {
        root->clip = NULL;
        return;
    }
    memcpy(pos, root->origin, sizeof(pos));
    memcpy(angles, root->angles, sizeof(angles));
    if (root->parent >= 0) {
        float parent_pos[3], parent_angles[3];
        int i;
        if (!g->imp->entity_transform(g->eng, root->parent, NULL, NULL, parent_pos, parent_angles)) {
            root->clip = NULL;
            return;
        }
        for (i = 0; i < 3; ++i) {
            pos[i] += parent_pos[i];
            angles[i] += parent_angles[i];
        }
    }
    progress = elapsed >= root->duration ? 1.f : elapsed <= 0 ? 0.f : (float)elapsed / root->duration;
    CodActor *actor = actor_find(g,root->entity);
    float unused_translation[3] = {0};
    sp_root_pose(root->clip, progress,
                 actor && actor->anim_mode == SP_ANIM_ANGLES ? unused_translation : pos, angles);
    if (!g->imp->entity_transform(g->eng, root->entity, pos, angles, NULL, NULL) ||
        (progress == 1.f && root->parent < 0))
        root->clip = NULL;
}

static CodSceneRoot* sp_root_slot(CodGame* g, int entity) {
    CodSceneRoot* free_slot = NULL;
    unsigned i;
    for (i = 0; i < sizeof(g->scene_roots) / sizeof(*g->scene_roots); ++i) {
        CodSceneRoot* slot = &g->scene_roots[i];
        if (slot->clip && slot->entity == entity) return slot;
        if (!slot->clip && !free_slot) free_slot = slot;
    }
    return free_slot;
}

static void sp_roots_tick(CodGame* g) {
    unsigned i;
    for (i = 0; i < sizeof(g->scene_roots) / sizeof(*g->scene_roots); ++i)
        if (g->scene_roots[i].clip) sp_root_update(g, &g->scene_roots[i]);
}

static void sp_roots_reset(CodGame* g) {
    unsigned i;
    for (i = 0; i < g->root_clip_count; ++i) free(g->root_clips[i].samples);
    memset(g->root_clips, 0, sizeof(g->root_clips));
    memset(g->scene_roots, 0, sizeof(g->scene_roots));
    g->root_clip_count = 0;
}

static void sp_align_chess_floor(CodGame* g, int marker, float contact[3]) {
    hxSGImports* imp = g->imp;
    float marker_origin[3], node_origin[3], fraction = 1.f, nx, ny, nz;
    const float drop = 96.f;
    int node;
    if (!g->singleplayer || !native_name(g->map, "pathfinder") || !imp->trace ||
        !imp->entity_transform ||
        !native_name(host_key(g, marker, "model"), "xmodel/chessgame_animnode") ||
        host_find(g, "targetname", "chess", &node, 1) != 1 ||
        !imp->entity_transform(g->eng, marker, NULL, NULL, marker_origin, NULL) ||
        !imp->entity_transform(g->eng, node, NULL, NULL, node_origin, NULL))
        return;
    /* The reference node is inside the wall. Sample the floor beneath the
     * authored crate tag, which is inside the playable room. */
    if (imp->trace(g->eng, contact[0], contact[1], contact[2],
                   contact[0], contact[1], contact[2] - drop,
                   0, 0, 0, 0, 0, 0, 1, &fraction, &nx, &ny, &nz) ||
        !isfinite(fraction) || fraction <= 0.f || fraction >= 1.f || nz < .7f)
        return;
    marker_origin[2] -= drop * fraction;
    node_origin[2] -= drop * fraction;
    if (!imp->entity_transform(g->eng, node, node_origin, NULL, NULL, NULL)) return;
    if (imp->entity_transform(g->eng, marker, marker_origin, NULL, NULL, NULL)) {
        contact[2] -= drop * fraction;
        scene_trace(g, "aligned chess floor", "TAG_crate", marker);
    } else {
        node_origin[2] += drop * fraction;
        imp->entity_transform(g->eng, node, node_origin, NULL, NULL, NULL);
    }
}

static void sp_prepare_player_link_pose(CodGame* g, int entity) {
    const char* animation = gsc_runtime_get_entity_animation(g->runtime, entity, "player_anim");
    char clip[192];
    hxSGAnimation command = {0};
    float duration;
    if (!animation || !g->imp->entity_animation || !g->imp->animation_info ||
        strspn(animation, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(animation) ||
        snprintf(clip, sizeof(clip), "cod/animations/%s.hxa", animation) >= (int)sizeof(clip) ||
        !g->imp->animation_info(g->eng, clip, &duration, NULL, NULL)) return;
    /* Hold the authored first pose through the intro fade. animScripted
     * restarts the same clip at its normal rate when the scene starts. */
    command.clips[0] = clip;
    command.restart_mask = command.once_mask = 1;
    if (g->imp->entity_animation(g->eng, entity, &command))
        scene_trace(g, "held initial pose", animation, entity);
}

static CodEntLink* sp_ent_link_find(CodGame* g, int child) {
    int i;
    if (!g || child < 0) return NULL;
    for (i = 0; i < 128; ++i)
        if (g->ent_links[i].active && g->ent_links[i].child == child) return &g->ent_links[i];
    return NULL;
}

static void sp_ent_link_clear(CodGame* g, int child) {
    CodEntLink* lk = sp_ent_link_find(g, child);
    CodSceneRoot* root = sp_root_slot(g, child);
    if (root && root->clip && root->parent >= 0) {
        float pos[3], angles[3];
        int i;
        if (g->imp->entity_transform(g->eng, root->parent, NULL, NULL, pos, angles)) {
            for (i = 0; i < 3; ++i) {
                root->origin[i] += pos[i];
                root->angles[i] += angles[i];
            }
            root->parent = -1;
        } else root->clip = NULL;
    }
    if (lk) lk->active = 0;
    {
        CodActor* a = actor_find(g, child);
        if (a && a->active && !a->dead && a->team != 0)
            actor_drop_to_floor(g, child);
    }
}

static void sp_ent_link_set_ex(CodGame* g, int child, int parent, const char* tag,
                               const float* offset, const float* ang_offset) {
    CodEntLink* lk;
    float cpos[3] = {0, 0, 0}, cang[3] = {0, 0, 0};
    float ppos[3] = {0, 0, 0}, pang[3] = {0, 0, 0};
    int i;
    if (!g || child < 0 || parent < 0 || child == parent) return;
    if (!g->imp || g->imp->api_version < 8 || !g->imp->entity_transform) return;
    if (!g->imp->entity_transform(g->eng, child, NULL, NULL, cpos, cang)) return;
    if (!g->imp->entity_transform(g->eng, parent, NULL, NULL, ppos, pang)) return;
    lk = sp_ent_link_find(g, child);
    if (!lk) {
        for (i = 0; i < 128; ++i) {
            if (!g->ent_links[i].active) { lk = &g->ent_links[i]; break; }
        }
    }
    if (!lk) return;
    memset(lk, 0, sizeof(*lk));
    lk->active = 1;
    lk->child = child;
    lk->parent = parent;
    if (tag && tag[0]) {
        snprintf(lk->tag, sizeof(lk->tag), "%s", tag);
        if (offset) memcpy(lk->offset, offset, sizeof(lk->offset));
        if (ang_offset) memcpy(lk->ang_offset, ang_offset, sizeof(lk->ang_offset));
    } else {
        for (i = 0; i < 3; ++i) {
            lk->offset[i] = cpos[i] - ppos[i];
            lk->ang_offset[i] = cang[i] - pang[i];
        }
    }
}

static void sp_sync_ent_links(CodGame* g) {
    int i, k;
    if (!g || !g->singleplayer || !g->imp || g->imp->api_version < 8 || !g->imp->entity_transform) return;
    for (i = 0; i < 128; ++i) {
        CodEntLink* lk = &g->ent_links[i];
        float ppos[3] = {0, 0, 0}, pang[3] = {0, 0, 0};
        float cpos[3], cang[3];
        if (!lk->active) continue;
        if (atoi(host_key(g, lk->child, "_hx_deleted")) || atoi(host_key(g, lk->parent, "_hx_deleted"))) {
            lk->active = 0;
            continue;
        }
        {
            int has_root = 0, j;
            for (j = 0; j < 128; ++j) {
                if (g->scene_roots[j].clip && g->scene_roots[j].entity == lk->child) {
                    has_root = 1;
                    break;
                }
            }
            if (has_root) continue;
        }
        if (lk->tag[0] && g->imp->api_version >= 23 && g->imp->entity_tag_transform) {
            float axes[9];
            if (!g->imp->entity_tag_transform(g->eng, lk->parent, lk->tag, ppos, axes)) continue;
            tag_angles(axes, pang);
            for (k = 0; k < 3; ++k) {
                cpos[k] = ppos[k] + axes[k] * lk->offset[0] + axes[k + 3] * lk->offset[1] + axes[k + 6] * lk->offset[2];
                cang[k] = pang[k] + lk->ang_offset[k];
            }
        } else {
            if (!g->imp->entity_transform(g->eng, lk->parent, NULL, NULL, ppos, pang)) {
                lk->active = 0;
                continue;
            }
            for (k = 0; k < 3; ++k) {
                cpos[k] = ppos[k] + lk->offset[k];
                cang[k] = pang[k] + lk->ang_offset[k];
            }
        }
        if (!g->imp->entity_transform(g->eng, lk->child, cpos, cang, NULL, NULL)) {
            lk->active = 0;
            continue;
        }
        {
            CodActor* a = actor_find(g, lk->child);
            if (a) a->has_goal = 0;
        }
    }
}

static void sync_player_tag_links(CodGame* g) {
    hxSGImports* imp = g->imp;
    int client;
    if (imp->api_version < 23 || !imp->entity_tag_transform || !imp->player_view_lock ||
        !imp->player_view) return;
    for (client = 0; client < COD_CLIENTS; ++client) {
        struct CodPlayerTagLink* link = &g->player_tag_links[client];
        const int parent = g->players[client].link_entity;
        hxSGPlayerView view;
        hxSGPlayerState state;
        float position[3], axes[9], angles[3];
        int i;
        if (!link->tag[0] || !g->players[client].linked ||
            !imp->player_view(g->eng, client, &view) || view.health <= 0 ||
            !imp->player_state || !imp->player_state(g->eng, client, NULL, &state)) continue;
        if (!link->prepared) {
            link->prepared = 1;
            sp_prepare_player_link_pose(g, parent);
        }
        if (!imp->entity_tag_transform(g->eng, parent, link->tag, position, axes)) {
            if (g->scene_now % 1000 < 16) scene_trace(g, "tag unavailable", host_key(g, parent, "model"), parent);
            continue;
        }
        tag_angles(axes, angles);
        for (i = 0; i < 3; ++i) {
            position[i] += axes[i] * link->offset[0] + axes[i + 3] * link->offset[1] +
                           axes[i + 6] * link->offset[2];
            position[i] += view.origin[i] - state.origin[i];
        }
        if (imp->player_view_lock(g->eng, client, position,
                                  angles[0] + link->angle_offset[0],
                                  angles[1] + link->angle_offset[1]) && !link->sampled) {
            link->sampled = 1;
            scene_trace(g, "linked player to tag", link->tag, parent);
        }
        if (link->sampled && g->scene_now != link->last_trace && g->scene_now % 1000 < 16) {
            link->last_trace = g->scene_now;
            char sample[160];
            snprintf(sample, sizeof(sample), "%s origin %.1f %.1f %.1f pitch %.1f yaw %.1f",
                     link->tag, position[0], position[1], position[2], angles[0], angles[1]);
            scene_trace(g, "tag camera", sample, client);
        }
    }
}

static void release_player_tag(CodGame* g, int client) {
    struct CodPlayerTagLink* link = &g->player_tag_links[client];
    if (link->sampled && g->imp->player_view_lock)
        g->imp->player_view_lock(g->eng, client, NULL, 0, 0);
    memset(link, 0, sizeof(*link));
}

static void sp_play_music(CodGame* g, const char* alias) {
    if (g->imp->fx_sound) {
        scene_trace(g, "musicPlay", alias, 0);
        g->imp->fx_sound(g->eng, alias, 0.f, 0.f, 0.f);
    }
}

static void fog_publish(CodGame* g,int now) {
    static const char* names[5]={"r_fogStart","r_fogEnd","r_fogRed","r_fogGreen","r_fogBlue"};
    int i;float t=g->fog_end>g->fog_start?(float)(now-g->fog_start)/(g->fog_end-g->fog_start):1.f;
    if(t<0)t=0;if(t>1)t=1;
    for(i=0;i<5;i++){char text[48];snprintf(text,sizeof(text),"%.9g",g->fog_from[i]+(g->fog_target[i]-g->fog_from[i])*t);g->imp->cvar_set(g->eng,names[i],text);}
}
/* The v18 host exposes a full-body clip, not arbitrary animtree weights.
 * Validate the complete note list before replacing any active playback. */
static int restart_flagged_clip(CodGame* g, int entity, const GscNativeValue* args,
                                int argc, int all) {
    hxSGImports* imp = g->imp;
    hxSGAnimation command = {0};
    hxSGAnimationNote notes_stack[64];
    hxSGAnimationNote* notes = notes_stack;
    char path[192];
    double weight=1, fade=0, rate=1, ms;
    float duration, speed;
    int i, loop, count, needed, free_slots=0, reusable=0, needed_inactive, first=all?3:2;
    if (entity<0 || argc<first || argc>first+3 || imp->api_version<18 ||
        !imp->animation_info || !imp->animation_note || !imp->entity_animation ||
        args[0].kind!=GSC_NATIVE_STRING || !args[0].text[0] ||
        strlen(args[0].text)>=sizeof(g->pending_notifies[0].event) ||
        args[1].kind!=GSC_NATIVE_ANIMATION || !args[1].text[0]) return -1;
    if (all && (args[2].kind!=GSC_NATIVE_ANIMATION ||
        (!native_name(args[2].text,"body") && !native_name(args[2].text,"root")))) return -1;
    if ((argc>first && !presentation_number(args+first,&weight)) ||
        (argc>first+1 && !presentation_number(args+first+1,&fade)) ||
        (argc>first+2 && !presentation_number(args+first+2,&rate)) ||
        (!g->singleplayer && weight!=1) || (g->singleplayer && (weight<0 || weight>1.01)) ||
        fade<0 || fade>FLT_MAX || rate<=0 || rate>FLT_MAX) return -1;
    int face = g->singleplayer && sp_face_event(args[0].text);
    if (strspn(args[1].text,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")!=strlen(args[1].text) ||
        snprintf(path,sizeof(path),"cod/animations/%s.hxa",args[1].text)>=(int)sizeof(path) ||
        !imp->animation_info(g->eng,path,&duration,&loop,&speed) || !isfinite(duration) || duration<=0) {
        if (g->singleplayer) {
            sp_diag_record_noop(g, "setFlaggedAnim*", entity, "MISSING_CLIP");
            cancel_anim_channel(g, entity, face);
            return schedule_notify_ex(g, entity, 100, args[0].text, "end") ? 1 : -1;
        }
        return -1;
    }
    ms=duration*1000.0/rate;
    if (!isfinite(ms) || ms>INT_MAX-g->scene_now-250) return -1;
    count=imp->animation_note(g->eng,path,-1,NULL);
    needed = count ? count : 1;
    if (count < 0 || needed > COD_PENDING_NOTIFIES_MAX) return -1;
    for(i=0;i<g->pending_notify_cap;i++){
        CodPendingNotify* p=&g->pending_notifies[i];
        if(!p->active) ++free_slots;
        else if(p->entity==entity && p->note[0] && sp_face_event(p->event)==face) ++reusable;
    }
    needed_inactive = needed - reusable;
    if(needed_inactive > free_slots && !pending_notify_reserve_free(g, needed_inactive)) return -1;
    if (count > (int)(sizeof(notes_stack) / sizeof(notes_stack[0]))) {
        notes = (hxSGAnimationNote*)malloc((size_t)count * sizeof(hxSGAnimationNote));
        if (!notes) return -1;
    }
    for(i=0;i<count;i++){
        hxSGAnimationNote* n=notes+i;
        if(!imp->animation_note(g->eng,path,i,n) || !isfinite(n->time) ||
           n->time<0 || n->time>1 || !n->name[0] || !memchr(n->name,0,sizeof(n->name))) {
            if (notes != notes_stack) free(notes);
            return -1;
        }
    }
    command.clips[0]=path;command.rates[0]=(float)rate;command.fade_seconds=(float)fade;
    command.restart_mask=command.once_mask=1;
    if(!sp_play_layer(g,entity,&command,face,g->scene_now+(int)ceil(ms))) {
        if (notes != notes_stack) free(notes);
        return -1;
    }
    cancel_anim_channel(g,entity,face);
    CodActor* actor=actor_find(g,entity);
    if(actor && !face){actor->scripted_anim=1;actor->scripted_anim_end_ms=g->scene_now+(int)ceil(ms);}
    for(i=0;i<count;i++) {
        if (!schedule_notify_ex(g,entity,(int)ceil(notes[i].time*ms),args[0].text,notes[i].name)) {
            if (notes != notes_stack) free(notes);
            return -1;
        }
    }
    if(!count && !schedule_notify_ex(g,entity,(int)ceil(ms),args[0].text,"end")) {
        if (notes != notes_stack) free(notes);
        return -1;
    }
    if (notes != notes_stack) free(notes);
    return 1;
}

#include "sp_queries.inc"

static int scene_native(CodGame *g, const char *name, int receiver, int entity,
                        const GscNativeValue *args, int argc, GscNativeValue *out) {
    hxSGImports *imp = g->imp;
    float v[3], a[3];
    int i;
    if (imp->api_version < 8)
        return 0;
    {
        int status = g->singleplayer ? sp_query_native(g, name, receiver, entity, args, argc, out) : 0;
        if (status) return status;
        status = presentation_native(g, name, receiver, entity, args, argc, out);
        if (status)
            return status;
    }
    {
        int status = scene_fx_native(g, name, receiver, args, argc);
        if (status)
            return status;
    }
    if(!receiver && native_name(name,"musicPlay")) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0]) {
            if (g->singleplayer && !g->clock_started) {
                snprintf(g->sp_pending_music, sizeof(g->sp_pending_music), "%s", args[0].text);
                on_precache(g, GSC_PC_SOUND, g->sp_pending_music);
                scene_trace(g, "queued musicPlay", g->sp_pending_music, 0);
            } else if (imp->api_version >= 4) {
                sp_play_music(g, args[0].text);
            }
        }
        return 1;
    }
    if(!receiver && native_name(name,"musicStop")) {
        g->sp_pending_music[0] = 0;
        return 1;
    }
    if(!receiver && (native_name(name,"badplace_cylinder") ||
                     native_name(name,"badplace_arc") ||
                     native_name(name,"badplace_brush") ||
                     native_name(name,"badplace_delete") ||
                     native_name(name,"precacheVehicle") ||
                     native_name(name,"precacheTurret") ||
                     native_name(name,"print3d") ||
                     native_name(name,"line") ||
                     native_name(name,"magicBullet"))) {
        return 1;
    }
    if(!receiver && native_name(name,"getDifficulty")) {
        out->kind = GSC_NATIVE_INT;
        out->integer = 1;
        return 1;
    }
    if(!receiver && native_name(name,"randomFloatRange")) {
        double lo = 0.0, hi = 1.0, r;
        if (argc >= 2 && presentation_number(args, &lo) && presentation_number(args + 1, &hi)) {
            r = (double)(rand() & 0x7fff) / 32767.0;
            out->kind = GSC_NATIVE_FLOAT;
            out->number = (hi > lo) ? (lo + r * (hi - lo)) : lo;
            return 1;
        }
        return -1;
    }
    if(!receiver && native_name(name,"randomIntRange")) {
        double lo = 0.0, hi = 1.0;
        if (argc >= 2 && presentation_number(args, &lo) && presentation_number(args + 1, &hi)) {
            int a = (int)lo, b = (int)hi;
            out->kind = GSC_NATIVE_INT;
            out->integer = (b > a) ? (a + (rand() % (b - a))) : a;
            return 1;
        }
        return -1;
    }
    if(!receiver && native_name(name,"vectorDot")) {
        float va[3], vb[3];
        if (argc == 2 && scene_vec(args, va) && scene_vec(args + 1, vb)) {
            out->kind = GSC_NATIVE_FLOAT;
            out->number = va[0]*vb[0] + va[1]*vb[1] + va[2]*vb[2];
            return 1;
        }
        return -1;
    }
    if(!receiver && native_name(name,"lengthSquared")) {
        float v[3];
        if (argc == 1 && scene_vec(args, v)) {
            out->kind = GSC_NATIVE_FLOAT;
            out->number = v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
            return 1;
        }
        return -1;
    }
    if(receiver && native_name(name,"isStanceAllowed")) {
        out->kind = GSC_NATIVE_INT;
        out->integer = 1;
        return 1;
    }
    if (receiver && g->singleplayer && entity >= 0) {
        if (native_name(name, "enterCriticalSection") || native_name(name, "leaveCriticalSection") ||
            native_name(name, "isInCriticalSection")) {
            GscArgument flag = {0};
            const int enter = native_name(name, "enterCriticalSection");
            if (argc != (enter ? 1 : 0) || (enter && args[0].kind != GSC_NATIVE_STRING)) return -1;
            /* Keep this per receiver, including across waits and VM saves. */
            if (native_name(name, "isInCriticalSection")) {
                out->kind = GSC_NATIVE_INT;
                out->integer = gsc_runtime_get_entity_value(g->runtime, entity, "@critical", NULL, &flag)
                               && flag.kind == GSC_NATIVE_INT && flag.integer;
                return 1;
            }
            flag.kind = GSC_NATIVE_INT;
            flag.integer = enter;
            return gsc_runtime_set_entity_value(g->runtime, entity, "@critical", NULL, &flag) ? 1 : -1;
        }
        if (native_name(name,"connectPaths") || native_name(name,"disconnectPaths"))
            return argc ? -1 : sp_paths_toggle(g,entity,native_name(name,"disconnectPaths"));
        if (native_name(name,"dumpHistory")) {
            char line[272];
            if (argc || !imp->print) return -1;
            snprintf(line,sizeof(line),"AIHISTORY entity %d",entity);
            imp->print(g->eng,line);
            for (unsigned n=g->history_size; n; --n) {
                unsigned i=(g->history_next+COD_HISTORY-n)%COD_HISTORY;
                if (g->history[i].entity != entity) continue;
                snprintf(line,sizeof(line),"AIHISTORY %d ms [%d] %s (%s)",g->history[i].time,
                         entity,g->history[i].state,g->history[i].reason);
                imp->print(g->eng,line);
            }
            return 1;
        }
        if (native_name(name, "trackScriptState")) {
            if (argc != 2 || args[0].kind != GSC_NATIVE_STRING || args[1].kind != GSC_NATIVE_STRING)
                return -1;
            unsigned slot = g->history_next;
            g->history_next = (slot+1)%COD_HISTORY;
            if (g->history_size<COD_HISTORY) ++g->history_size;
            g->history[slot].entity = entity;
            g->history[slot].time = g->scene_now;
            snprintf(g->history[slot].state,sizeof(g->history[slot].state),"%s",args[0].text);
            snprintf(g->history[slot].reason,sizeof(g->history[slot].reason),"%s",args[1].text);
            scene_trace(g, args[1].text, args[0].text, entity);
            return 1;
        }
    }
    if (!receiver && g->singleplayer && native_name(name, "getEntByNum")) {
        int id;
        const char *cls;
        if (argc != 1 || args[0].kind != GSC_NATIVE_INT) return -1;
        id = args[0].integer;
        out->kind = GSC_NATIVE_UNDEFINED;
        if (id < 0) return 1;
        if (id < COD_CLIENTS && g->players[id].active) id = -3 - id;
        else {
            cls = host_key(g, id, "classname");
            if (!cls || !*cls) return 1;
            const char *deleted = host_key(g, id, "_hx_deleted");
            if (deleted && atoi(deleted)) return 1;
        }
        out->kind = GSC_NATIVE_ENTITY;
        out->integer = id;
        return 1;
    }
    if(receiver && native_name(name,"getEntNum")) {
        out->kind = GSC_NATIVE_INT;
        out->integer = (entity <= -3) ? (-3 - entity) : entity;
        return 1;
    }
    if(receiver && g->singleplayer &&
       (native_name(name,"pushPlayer") || native_name(name,"allowLeanLeft") || native_name(name,"allowLeanRight"))) {
        GscArgument flag = {0};
        const char *key = native_name(name,"pushPlayer") ? "@pushPlayer" :
                          (native_name(name,"allowLeanLeft") ? "@allowLeanLeft" : "@allowLeanRight");
        if (argc != 1 || args[0].kind != GSC_NATIVE_INT) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = args[0].integer ? 1 : 0;
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, key, NULL, &flag);
        return 1;
    }
    if(receiver && g->singleplayer && native_name(name,"enableLinkto")) {
        GscArgument flag = {0};
        if (argc != 0) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = 1;
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@linktoEnabled", NULL, &flag);
        return 1;
    }
    if(receiver && g->singleplayer && native_name(name,"setTurretAccuracy")) {
        double acc = 0.0;
        GscArgument val = {0};
        if (argc != 1 || !presentation_number(args, &acc)) return -1;
        val.kind = GSC_NATIVE_FLOAT;
        val.number = acc < 0.0 ? 0.0 : (acc > 1.0 ? 1.0 : acc);
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@turretAccuracy", NULL, &val);
        return 1;
    }
    if(receiver && g->singleplayer &&
       (native_name(name,"setTurretTargetEnt") || native_name(name,"setTurretTargetVec") ||
        native_name(name,"clearTurretTarget") || native_name(name,"fireTurret"))) {
        int ti, slot = -1;
        for (ti = 0; ti < 16; ++ti) {
            if (g->sp_turrets[ti].active && g->sp_turrets[ti].entity == entity) { slot = ti; break; }
            if (!g->sp_turrets[ti].active && slot < 0) slot = ti;
        }
        if (slot < 0) return -1;
        if (!g->sp_turrets[slot].active) {
            memset(&g->sp_turrets[slot], 0, sizeof(g->sp_turrets[slot]));
            g->sp_turrets[slot].active = 1;
            g->sp_turrets[slot].entity = entity;
            g->sp_turrets[slot].gunner = -1;
            g->sp_turrets[slot].target_ent = -1;
        }
        if (native_name(name,"setTurretTargetEnt")) {
            if (argc < 1 || args[0].kind != GSC_NATIVE_ENTITY) return -1;
            g->sp_turrets[slot].target_ent = args[0].integer;
            return 1;
        }
        if (native_name(name,"setTurretTargetVec")) {
            float tv[3];
            GscArgument varg = {0};
            if (argc != 1 || !scene_vec(args, tv)) return -1;
            g->sp_turrets[slot].target_ent = -1;
            varg.kind = GSC_NATIVE_VECTOR;
            varg.vector[0] = tv[0]; varg.vector[1] = tv[1]; varg.vector[2] = tv[2];
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@turretTargetVec", NULL, &varg);
            return 1;
        }
        if (native_name(name,"clearTurretTarget")) {
            GscArgument u = {0};
            u.kind = GSC_NATIVE_UNDEFINED;
            g->sp_turrets[slot].target_ent = -1;
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@turretTargetVec", NULL, &u);
            return 1;
        }
        /* fireTurret */
        g->sp_turrets[slot].firing = 1;
        g->sp_turrets[slot].next_fire_ms = g->scene_now;
        schedule_notify(g, entity, 0, "turret_fire");
        return 1;
    }
    if(receiver && g->singleplayer &&
       (native_name(name,"setSpeed") || native_name(name,"resumeSpeed") ||
        native_name(name,"setWaitSpeed") || native_name(name,"setSwitchNode") ||
        native_name(name,"freeVehicle") || native_name(name,"makeVehicleUsable") ||
        native_name(name,"makeVehicleUnusable") || native_name(name,"joltBody"))) {
        size_t vi;
        CodVehiclePath *vp = NULL;
        for (vi = 0; vi < sizeof(g->vehicle_paths) / sizeof(g->vehicle_paths[0]); ++vi) {
            if (g->vehicle_paths[vi].active && g->vehicle_paths[vi].entity == entity) { vp = &g->vehicle_paths[vi]; break; }
            if (!g->vehicle_paths[vi].active && !vp) vp = &g->vehicle_paths[vi];
        }
        if (native_name(name,"setSpeed")) {
            double spd = 0.0;
            GscArgument sarg = {0};
            if (argc < 1 || !presentation_number(args, &spd)) return -1;
            if (vp) {
                if (!vp->active) { memset(vp, 0, sizeof(*vp)); vp->active = 1; vp->entity = entity; vp->node = vp->next = vp->wait_node = vp->switch_from = vp->switch_to = -1; }
                vp->speed_mph = (float)spd;
                if (vp->wait_speed_armed && fabsf(vp->speed_mph - vp->wait_speed_mph) <= 0.5f) {
                    vp->wait_speed_armed = 0;
                    schedule_notify(g, entity, 0, "reached_wait_speed");
                }
            }
            sarg.kind = GSC_NATIVE_FLOAT; sarg.number = spd;
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@vehicleSpeed", NULL, &sarg);
            return 1;
        }
        if (native_name(name,"resumeSpeed")) {
            if (vp && vp->active && vp->entity == entity) vp->speed_mph = 0.f;
            return 1;
        }
        if (native_name(name,"setWaitSpeed")) {
            double wspd = 0.0;
            if (argc != 1 || !presentation_number(args, &wspd)) return -1;
            if (vp) {
                if (!vp->active) { memset(vp, 0, sizeof(*vp)); vp->active = 1; vp->entity = entity; vp->node = vp->next = vp->wait_node = vp->switch_from = vp->switch_to = -1; }
                vp->wait_speed_mph = (float)wspd;
                vp->wait_speed_armed = 1;
                if (fabsf(vp->speed_mph - vp->wait_speed_mph) <= 0.5f) {
                    vp->wait_speed_armed = 0;
                    schedule_notify(g, entity, 0, "reached_wait_speed");
                }
            }
            return 1;
        }
        if (native_name(name,"setSwitchNode")) {
            if (argc != 2 || args[0].kind != GSC_NATIVE_ENTITY || args[1].kind != GSC_NATIVE_ENTITY) return -1;
            if (vp) {
                if (!vp->active) { memset(vp, 0, sizeof(*vp)); vp->active = 1; vp->entity = entity; vp->node = vp->next = vp->wait_node = -1; }
                vp->switch_from = args[0].integer;
                vp->switch_to = args[1].integer;
            }
            return 1;
        }
        if (native_name(name,"makeVehicleUsable") || native_name(name,"makeVehicleUnusable")) {
            GscArgument flag = {0};
            flag.kind = GSC_NATIVE_INT;
            flag.integer = native_name(name,"makeVehicleUsable") ? 1 : 0;
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@vehicleUsable", NULL, &flag);
            return 1;
        }
        if (native_name(name,"freeVehicle")) {
            GscArgument u = {0}; u.kind = GSC_NATIVE_UNDEFINED;
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@vehicleOwner", NULL, &u);
            return 1;
        }
        /* joltBody */
        if (argc < 2) return -1;
        return 1;
    }
    if(receiver && g->singleplayer && native_name(name,"playerLinkTo")) {
        int parent;
        const char *tag = "";
        size_t li;
        CodEntLink *slot = NULL;
        if (argc < 1 || args[0].kind != GSC_NATIVE_ENTITY) return -1;
        parent = args[0].integer;
        if (argc >= 2 && args[1].kind == GSC_NATIVE_STRING) tag = args[1].text;
        for (li = 0; li < sizeof(g->ent_links) / sizeof(g->ent_links[0]); ++li) {
            if (g->ent_links[li].active && g->ent_links[li].child == entity) { slot = &g->ent_links[li]; break; }
            if (!g->ent_links[li].active && !slot) slot = &g->ent_links[li];
        }
        if (slot) {
            memset(slot, 0, sizeof(*slot));
            slot->active = 1;
            slot->child = entity;
            slot->parent = parent;
            snprintf(slot->tag, sizeof(slot->tag), "%s", tag);
        }
        return 1;
    }
    if(receiver && native_name(name,"isFiringTurret")) {
        int ti;
        out->kind = GSC_NATIVE_INT;
        out->integer = 0;
        for (ti = 0; ti < 16; ++ti)
            if (g->sp_turrets[ti].active && g->sp_turrets[ti].entity == entity && g->sp_turrets[ti].firing)
                out->integer = 1;
        return 1;
    }
    if(receiver && native_name(name,"viewKick")) {
        double strength = 0.0;
        float korg[3];
        GscArgument val = {0};
        if (argc != 2 || !presentation_number(args, &strength) || !scene_vec(args + 1, korg)) return -1;
        val.kind = GSC_NATIVE_FLOAT;
        val.number = strength;
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "@viewKick", NULL, &val);
        if (g->singleplayer) scene_trace(g, "viewKick", "", (int)(strength * 100.0));
        return 1;
    }
    if(!receiver && native_name(name,"precacheShellShock")) {
        GscArgument flag = {0};
        char key[160];
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING || !args[0].text[0]) return -1;
        flag.kind = GSC_NATIVE_INT; flag.integer = 1;
        snprintf(key, sizeof(key), "@shellshock_%s", args[0].text);
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, -1, key, NULL, &flag);
        return 1;
    }
    if(receiver && native_name(name,"shellShock")) {
        if (g->singleplayer && entity <= -3 && -3 - entity < COD_CLIENTS &&
            imp->api_version >= 11 && imp->player_ui) {
            double dur_s = 5.0;
            int id;
            if (argc >= 2) presentation_number(args + 1, &dur_s);
            if (dur_s < 1.0) dur_s = 1.0;
            if (dur_s > 15.0) dur_s = 15.0;
            if (imp->sound_alias_exists && imp->sound_alias_exists(g->eng, "shellshock_loop"))
                imp->player_ui(g->eng, -3 - entity, 6, "", "shellshock_loop");
            else if (imp->sound_alias_exists && imp->sound_alias_exists(g->eng, "weapons_rocket_explosion"))
                imp->player_ui(g->eng, -3 - entity, 6, "", "weapons_rocket_explosion");
            if (imp->hud_update) {
                for (id = 0; id < 128 && g->hud[id].active; ++id) {}
                if (id < 128) {
                    CodHud* h = &g->hud[id];
                    memset(h, 0, sizeof(*h));
                    h->active = 1;
                    h->value.client = -3 - entity;
                    h->value.team = -1;
                    h->value.x = 0.f;
                    h->value.y = 0.f;
                    h->value.width = 640.f;
                    h->value.height = 480.f;
                    h->value.scale = 1.f;
                    h->value.color[0] = 0.92f;
                    h->value.color[1] = 0.86f;
                    h->value.color[2] = 0.72f;
                    h->value.color[3] = 0.0f;
                    snprintf(h->shader, sizeof(h->shader), "white");
                    h->fade_from[0] = 0.95f;
                    h->fade_from[1] = 0.90f;
                    h->fade_from[2] = 0.78f;
                    h->fade_from[3] = 0.72f;
                    h->fade_start = g->scene_now;
                    h->fade_end = g->scene_now + (int)(dur_s * 1000.0);
                    presentation_sync(g, id);
                }
            }
        }
        return 1;
    }
    if(receiver && native_name(name,"setNormalHealth")) {
        double frac = 0.0, maximum = 100.0;
        GscArgument max_arg, hp_arg = {0};
        if (argc != 1 || (args[0].kind != GSC_NATIVE_FLOAT && args[0].kind != GSC_NATIVE_INT)) return -1;
        frac = args[0].kind == GSC_NATIVE_FLOAT ? args[0].number : (double)args[0].integer;
        if (frac < 0.0) frac = 0.0;
        if (frac > 1.0) frac = 1.0;
        if (g->runtime && gsc_runtime_get_entity_value(g->runtime, entity, "maxhealth", NULL, &max_arg)) {
            if (max_arg.kind == GSC_NATIVE_INT && max_arg.integer > 0) maximum = max_arg.integer;
            if (max_arg.kind == GSC_NATIVE_FLOAT && max_arg.number > 0) maximum = max_arg.number;
        }
        {
            int hp = (int)(frac * maximum + 0.5);
            CodActor *actor = g->singleplayer ? actor_find(g, entity) : NULL;
            if (actor) {
                actor->health = hp;
                actor->dead = hp <= 0 ? 1 : 0;
            }
            hp_arg.kind = GSC_NATIVE_INT;
            hp_arg.integer = hp;
            if (g->runtime) gsc_runtime_set_entity_value(g->runtime, entity, "health", NULL, &hp_arg);
        }
        return 1;
    }
    if(receiver && (native_name(name,"freezeControls") ||
                    native_name(name,"enableGrenadeTouchDamage") ||
                    native_name(name,"disableGrenadeTouchDamage") ||
                    native_name(name,"enableGrenadeBounce") ||
                    native_name(name,"disableGrenadeBounce") ||
                    native_name(name,"allowProne") ||
                    native_name(name,"allowCrouch") ||
                    native_name(name,"allowStand") ||
                    native_name(name,"connectPaths") ||
                    native_name(name,"disconnectPaths") ||
                    native_name(name,"setLookAtAnimNodes") ||
                    native_name(name,"setProneAnimNodes"))) {
        return 1;
    }
    if (receiver && g->singleplayer && native_name(name, "setFriendlyChain")) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY && args[0].integer >= 0)
            g->friendly_chain_node = args[0].integer;
            g->friendly_chain_starts[0] = args[0].integer;
            g->friendly_chain_start_count = 1;
        return 1;
    }
    if(receiver && native_name(name,"getFractionMaxAmmo")) {
        int cid = entity <= -3 ? -3 - entity : -1;
        out->kind = GSC_NATIVE_FLOAT;
        out->number = 1.0;
        if (cid >= 0 && cid < COD_CLIENTS && argc >= 1 && args[0].kind == GSC_NATIVE_STRING &&
            imp && imp->api_version >= 12 && imp->player_weapon && imp->player_weapon_name) {
            int slot;
            for (slot = 0; slot < 4; ++slot) {
                const char* wn = imp->player_weapon_name(g->eng, cid, slot);
                if (wn && native_name(wn, args[0].text)) {
                    int clip = imp->player_weapon(g->eng, cid, HX_WEAPON_GET_CLIP, slot, NULL, 0);
                    int reserve = imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK, slot, NULL, 0);
                    int total = (clip > 0 ? clip : 0) + (reserve > 0 ? reserve : 0);
                    if (total <= 0) out->number = 0.0;
                    else if (slot == 3) out->number = (total >= 4) ? 1.0 : (double)total / 4.0;
                    else out->number = (total >= 30) ? 1.0 : (double)total / 30.0;
                    break;
                }
            }
        }
        return 1;
    }
    if (!receiver && native_name(name, "anglesToRight")) {
        float ang[3] = {0, 0, 0};
        if (argc != 1 || !scene_vec(args, ang)) return -1;
        {
            const float d2r = 0.017453292519943295f;
            float sp = sinf(ang[0] * d2r), cp = cosf(ang[0] * d2r);
            float sy = sinf(ang[1] * d2r), cy = cosf(ang[1] * d2r);
            float sr = sinf(ang[2] * d2r), cr = cosf(ang[2] * d2r);
            out->kind = GSC_NATIVE_VECTOR;
            out->vector[0] = (-1.f * sr * sp * cy + -1.f * cr * -sy);
            out->vector[1] = (-1.f * sr * sp * sy + -1.f * cr * cy);
            out->vector[2] = (-1.f * sr * cp);
        }
        return 1;
    }
    if (!receiver && g->singleplayer && native_name(name, "playLoopedFX")) {
        float pos[3] = {0, 0, 0}, fwd[3] = {0, 0, 0};
        double repeat = 0.0, cull = 0.0;
        if (argc >= 2) presentation_number(args + 1, &repeat);
        if (argc >= 3) scene_vec(args + 2, pos);
        if (argc >= 4) {
            if (!presentation_number(args + 3, &cull))
                scene_vec(args + 3, fwd);
        }
        if (argc >= 5 && !fwd[0] && !fwd[1] && !fwd[2])
            scene_vec(args + 4, fwd);
        if (imp && imp->entity_spawn) {
            int id = imp->entity_spawn(g->eng, "script_origin", pos);
            if (id >= 0) {
                GscArgument varg = {0};
                if (argc >= 1 && args[0].kind == GSC_NATIVE_INT) {
                    varg.kind = GSC_NATIVE_INT; varg.integer = args[0].integer;
                    gsc_runtime_set_entity_value(g->runtime, id, "@fxId", NULL, &varg);
                }
                varg.kind = GSC_NATIVE_FLOAT; varg.number = repeat;
                gsc_runtime_set_entity_value(g->runtime, id, "@fxRepeat", NULL, &varg);
                if (cull > 0.0) {
                    varg.kind = GSC_NATIVE_FLOAT; varg.number = cull;
                    gsc_runtime_set_entity_value(g->runtime, id, "@fxCullDist", NULL, &varg);
                }
                if ((fwd[0] || fwd[1] || fwd[2]) && imp->entity_transform) {
                    float ang[3] = {0, atan2f(fwd[1], fwd[0]) * 57.2957795f, 0};
                    imp->entity_transform(g->eng, id, NULL, ang, NULL, NULL);
                }
                out->kind = GSC_NATIVE_ENTITY;
                out->integer = id;
            }
        }
        return 1;
    }
    if (!receiver && g->singleplayer && native_name(name, "getWeaponClassname")) {
        static char wcls_buf[96];
        out->kind = GSC_NATIVE_STRING;
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0]) {
            snprintf(wcls_buf, sizeof(wcls_buf), "%s%s",
                     strncmp(args[0].text, "weapon_", 7) ? "weapon_" : "", args[0].text);
            out->text = wcls_buf;
        } else {
            out->text = "";
        }
        return 1;
    }
    if(!receiver && (native_name(name,"isSentient") || native_name(name,"isAI"))) {
        int ai_only = native_name(name, "isAI");
        out->kind = GSC_NATIVE_INT;
        out->integer = 0;
        if (argc == 1 && args[0].kind == GSC_NATIVE_ENTITY) {
            if (!ai_only && args[0].integer <= -3 && -3 - args[0].integer < COD_CLIENTS) out->integer = 1;
            else if (args[0].integer >= 0) {
                const char* cls = host_key(g, args[0].integer, "classname");
                if (!sp_entity_is_non_ai_class(g, args[0].integer) &&
                    ((cls && !strncmp(cls, "actor_", 6)) || actor_find(g, args[0].integer) != NULL))
                    out->integer = 1;
            }
        }
        return 1;
    }
    if(!receiver && native_name(name,"getWeaponModel")) {
        static char weapon_model_buf[256];
        weapon_model_buf[0] = '\0';
        out->kind = GSC_NATIVE_STRING;
        out->text = "";
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0] &&
            !native_name(args[0].text, "none")) {
            char wpath[160];
            unsigned char* raw = NULL;
            unsigned int sz = 0;
            size_t wn = strlen(args[0].text);
            int is_mp = wn >= 3 && !strcmp(args[0].text + wn - 3, "_mp");
            snprintf(wpath, sizeof(wpath), "weapons/%s/%s",
                     (g->singleplayer && !is_mp) ? "sp" : "mp", args[0].text);
            if (imp && imp->fs_read && imp->fs_read(g->eng, wpath, &raw, &sz)) {
                const char* p = (const char*)raw;
                const char* end = p + sz;
                while (p < end) {
                    const char *k, *v;
                    size_t kl, vl;
                    if (*p++ != '\\') continue;
                    k = p; while (p < end && *p != '\\') p++; kl = (size_t)(p - k);
                    if (p >= end) break;
                    v = ++p; while (p < end && *p != '\\') p++; vl = (size_t)(p - v);
                    if (kl == 10 && !memcmp(k, "worldModel", 10) && vl > 0 && vl < 220) {
                        if (vl >= 7 && !strncmp(v, "xmodel/", 7))
                            snprintf(weapon_model_buf, sizeof(weapon_model_buf), "%.*s", (int)vl, v);
                        else
                            snprintf(weapon_model_buf, sizeof(weapon_model_buf), "xmodel/%.*s", (int)vl, v);
                        out->text = weapon_model_buf;
                        break;
                    }
                }
                if (imp->fs_free) imp->fs_free(g->eng, raw);
            }
        }
        return 1;
    }
    if(receiver && (native_name(name,"useTurret") || native_name(name,"stopUseTurret") || native_name(name,"setMode") ||
                    native_name(name,"setTargetEntity") || native_name(name,"clearTargetEntity") ||
                    native_name(name,"startFiring") || native_name(name,"stopFiring") || native_name(name,"shootTurret") ||
                    native_name(name,"getTurretOwner") || native_name(name,"setSoundBlend"))) {
        if (native_name(name, "setSoundBlend")) {
            double weight = 0.0;
            GscArgument varg = {0};
            if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
                varg.kind = GSC_NATIVE_STRING; varg.text = args[0].text;
                gsc_runtime_set_entity_value(g->runtime, entity, "@soundBlend1", NULL, &varg);
            }
            if (argc >= 2 && args[1].kind == GSC_NATIVE_STRING) {
                varg.kind = GSC_NATIVE_STRING; varg.text = args[1].text;
                gsc_runtime_set_entity_value(g->runtime, entity, "@soundBlend2", NULL, &varg);
            }
            if (argc >= 3 && presentation_number(args + 2, &weight)) {
                varg.kind = GSC_NATIVE_FLOAT; varg.number = weight;
                gsc_runtime_set_entity_value(g->runtime, entity, "@soundBlendWeight", NULL, &varg);
            }
            return 1;
        }
        if (native_name(name, "getTurretOwner")) {
            int ti;
            out->kind = GSC_NATIVE_UNDEFINED;
            for (ti = 0; ti < 16; ++ti) {
                if (g->sp_turrets[ti].active && g->sp_turrets[ti].entity == entity && g->sp_turrets[ti].gunner >= 0) {
                    CodActor* ga = actor_find(g, g->sp_turrets[ti].gunner);
                    if (ga && ga->active && !ga->dead) {
                        out->kind = GSC_NATIVE_ENTITY;
                        out->integer = ga->entity;
                    }
                    break;
                }
            }
            return 1;
        }
        if (entity >= 0) {
            if (native_name(name, "useTurret")) {
                if (argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY)
                    sp_actor_mount_turret(g, entity, args[0].integer, 0, 0);
            } else if (native_name(name, "stopUseTurret")) {
                int ti;
                for (ti = 0; ti < 16; ++ti) {
                    if (g->sp_turrets[ti].active && g->sp_turrets[ti].gunner == entity) {
                        int tid = g->sp_turrets[ti].entity;
                        g->sp_turrets[ti].firing = 0;
                        g->sp_turrets[ti].gunner = -1;
                        if (g->runtime) gsc_runtime_notify(g->runtime, tid, "turretownerchange", NULL, 0);
                    }
                }
                {
                    CodActor* a = actor_find(g, entity);
                    if (a && !a->dead && !a->has_weapon)
                        sp_actor_attach_weapon(g, a, a->classname);
                }
            } else if (native_name(name, "setMode")) {
                CodSpTurretFire* tf = sp_turret_find_or_add(g, entity);
                if (tf && argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
                    tf->manual_mode = (native_name(args[0].text, "manual") || native_name(args[0].text, "manual_ai")) ? 1 : 0;
                }
            } else if (native_name(name, "setTargetEntity")) {
                CodSpTurretFire* tf = sp_turret_find_or_add(g, entity);
                if (tf && argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY)
                    tf->target_ent = args[0].integer;
            } else if (native_name(name, "clearTargetEntity")) {
                CodSpTurretFire* tf = sp_turret_find_or_add(g, entity);
                if (tf) tf->target_ent = -1;
            } else if (native_name(name, "startFiring") || native_name(name, "stopFiring") || native_name(name, "shootTurret")) {
                CodSpTurretFire* tf = sp_turret_find_or_add(g, entity);
                int want_fire = native_name(name, "startFiring");
                int is_stop = native_name(name, "stopFiring");
                int was_firing = (tf && tf->firing);
                int allowed_fire = (tf && (tf->manual_mode || tf->target_ent >= 0));
                if (tf) {
                    if (want_fire) {
                        if (allowed_fire) {
                            tf->firing = 1;
                            tf->next_fire_ms = g->scene_now;
                            tf->next_snd_ms = g->scene_now + 450;
                            if (tf->gunner >= 0)
                                sp_set_actor_anim(g, tf->gunner, "cod/animations/standMG42gunner_fire_forward_15down.hxa");
                        }
                    } else if (is_stop) {
                        tf->firing = 0;
                        if (tf->gunner >= 0)
                            sp_set_actor_anim(g, tf->gunner, "cod/animations/standMG42gunner_aim_forward_15down.hxa");
                        if (imp && imp->api_version >= 7 && imp->model_joint_angles)
                            imp->model_joint_angles(g->eng, entity, "mg01", 0.f, 0.f);
                    }
                }
                if (((want_fire && allowed_fire) || (!want_fire && !is_stop && allowed_fire) || (is_stop && was_firing)) &&
                    imp && imp->api_version >= 4 && imp->fx_sound) {
                    const char* snd = is_stop ? "weap_mg42_cooldown" : "weap_mg42_loop";
                    float pos[3] = {0, 0, 0};
                    const char* raw = host_key(g, entity, "origin");
                    if (imp->api_version >= 8 && imp->entity_transform &&
                        imp->entity_transform(g->eng, entity, NULL, NULL, pos, NULL)) {
                        imp->fx_sound(g->eng, snd, pos[0], pos[1], pos[2]);
                    } else if (raw && sscanf(raw, "%f %f %f", &pos[0], &pos[1], &pos[2]) == 3) {
                        imp->fx_sound(g->eng, snd, pos[0], pos[1], pos[2]);
                    }
                }
            }
        }
        return 1;
    }
    if(receiver && (native_name(name,"stalingradSpawn") || native_name(name,"doSpawn"))) {
        int spawned;
        int force = (argc >= 1 && args[0].kind == GSC_NATIVE_INT && args[0].integer != 0);
        out->kind = GSC_NATIVE_UNDEFINED;
        if (!g->singleplayer || entity < 0) return 1;
        if (force) {
            GscArgument fv = {0};
            fv.kind = GSC_NATIVE_INT; fv.integer = 1;
            gsc_runtime_set_entity_value(g->runtime, entity, "@forceSpawn", NULL, &fv);
        }
        spawned = sp_spawn_from_spawner(g, entity);
        if (spawned >= 0) {
            out->kind = GSC_NATIVE_ENTITY;
            out->integer = spawned;
        }
        return 1;
    }
    if(receiver && native_name(name,"doDamage")) {
        if (g->singleplayer && argc >= 1) {
            int cid = entity <= -3 ? -3 - entity : -1;
            int dmg = (args[0].kind == GSC_NATIVE_INT) ? args[0].integer :
                      (args[0].kind == GSC_NATIVE_FLOAT) ? (int)args[0].number : 100;
            float dmg_pos[3] = {0, 0, 0};
            int has_pos = (argc >= 2 && scene_vec(args + 1, dmg_pos));
            GscArgument atk_arg = {0};
            if (argc >= 3) {
                atk_arg.kind = args[2].kind;
                atk_arg.integer = args[2].integer;
                atk_arg.number = args[2].number;
                atk_arg.text = args[2].text;
                memcpy(atk_arg.vector, args[2].vector, sizeof(atk_arg.vector));
            } else {
                atk_arg.kind = GSC_NATIVE_UNDEFINED;
            }
            if (has_pos) {
                GscArgument pv = {0};
                pv.kind = GSC_NATIVE_VECTOR;
                pv.vector[0] = dmg_pos[0]; pv.vector[1] = dmg_pos[1]; pv.vector[2] = dmg_pos[2];
                gsc_runtime_set_entity_value(g->runtime, entity, "@lastDamagePos", NULL, &pv);
            }
            if (cid >= 0 && cid < COD_CLIENTS) {
                hxSGPlayerState st = {0};
                if (imp->player_state && imp->player_state(g->eng, cid, NULL, &st)) {
                    st.health -= dmg;
                    if (st.health < 0) st.health = 0;
                    imp->player_state(g->eng, cid, &st, NULL);
                }
                GscArgument nargs[2] = {{0}, {0}};
                nargs[0].kind = GSC_NATIVE_INT; nargs[0].integer = dmg;
                nargs[1] = atk_arg;
                gsc_runtime_notify(g->runtime, entity, "damage", nargs, 2);
            } else if (entity >= 0) {
                CodActor* a = actor_find(g, entity);
                if (has_pos && imp->entity_transform) {
                    float ep[3] = {0}, ea[3] = {0};
                    if (imp->entity_transform(g->eng, entity, NULL, NULL, ep, ea)) {
                        float dx = dmg_pos[0] - ep[0], dy = dmg_pos[1] - ep[1];
                        GscArgument hy = {0};
                        hy.kind = GSC_NATIVE_FLOAT;
                        hy.number = (dx || dy) ? remainderf(atan2f(dy, dx) * 57.2957795f - ea[1], 360.f) : 0.0;
                        gsc_runtime_set_entity_value(g->runtime, entity, "@predHitYaw", NULL, &hy);
                    }
                }
                if (a) {
                    sp_actor_damage(g, a, dmg);
                } else {
                    GscArgument nargs[4] = {{0}, {0}, {0}, {0}};
                    nargs[0].kind = GSC_NATIVE_INT; nargs[0].integer = dmg;
                    nargs[1] = atk_arg;
                    nargs[2].kind = GSC_NATIVE_VECTOR;
                    nargs[3].kind = GSC_NATIVE_VECTOR;
                    if (has_pos) {
                        nargs[3].vector[0] = dmg_pos[0]; nargs[3].vector[1] = dmg_pos[1]; nargs[3].vector[2] = dmg_pos[2];
                    }
                    gsc_runtime_notify(g->runtime, entity, "damage", nargs, 4);
                }
            }
        }
        return 1;
    }
    if(!receiver && native_name(name,"getCycleOriginOffset")) {
        float angles[3] = {0}, p0[3] = {0}, a0[3] = {0}, p1[3] = {0}, a1[3] = {0}, delta[3] = {0};
        if (argc > 0) scene_vec(args, angles);
        memcpy(a0, angles, sizeof(a0));
        memcpy(a1, angles, sizeof(a1));
        if (g->singleplayer && argc >= 2 && args[1].kind == GSC_NATIVE_ANIMATION) {
            const CodSceneRootClip* root = sp_root_clip(g, args[1].text, 0);
            if (root) {
                sp_root_pose(root, 0.f, p0, a0);
                sp_root_pose(root, 1.f, p1, a1);
                delta[0] = p1[0] - p0[0];
                delta[1] = p1[1] - p0[1];
                delta[2] = p1[2] - p0[2];
            }
        }
        if (delta[0]*delta[0] + delta[1]*delta[1] + delta[2]*delta[2] < 1.f) {
            float yr = angles[1] * 0.01745329252f;
            delta[0] = cosf(yr) * 64.f;
            delta[1] = sinf(yr) * 64.f;
        }
        out->kind = GSC_NATIVE_VECTOR;
        out->vector[0] = delta[0];
        out->vector[1] = delta[1];
        out->vector[2] = delta[2];
        return 1;
    }
    if(!receiver && (native_name(name,"getStartOrigin") || native_name(name,"getStartAngles"))) {
        float pos[3] = {0}, angles[3] = {0};
        const float* vec = native_name(name, "getStartAngles") ? angles : pos;
        if (argc > 0) scene_vec(args, pos);
        if (argc > 1) scene_vec(args + 1, angles);
        if (g->singleplayer && argc >= 3 && args[2].kind == GSC_NATIVE_ANIMATION) {
            const CodSceneRootClip* root = sp_root_clip(g, args[2].text, 0);
            if (root) sp_root_pose(root, 0.f, pos, angles);
        }
        out->kind = GSC_NATIVE_VECTOR;
        out->vector[0] = vec[0];
        out->vector[1] = vec[1];
        out->vector[2] = vec[2];
        return 1;
    }
    if(receiver && native_name(name,"useAnimTree")) {
        if (entity >= 0 && argc >= 1 && args[0].kind == GSC_NATIVE_ANIMTREE && args[0].text) {
            /* Generic entities (including script_model) store anim_tree in CodEntState without becoming AI. */
            CodEntState* es = g->singleplayer ? ent_state_find_or_add(g, entity) : NULL;
            if (es)
                snprintf(es->anim_tree, sizeof(es->anim_tree), "%s", args[0].text);
        }
        return 1;
    }
    if(receiver && native_name(name,"animScripted")) {
        float pos[3], angles[3], duration, speed;
        char clip[192];
        int loop, notes = 0, has_end = 0, i;
        hxSGAnimation command = {0};
        const char* anim;
        if (entity < 0 || argc < 4 || argc > 5 || args[0].kind != GSC_NATIVE_STRING ||
            !scene_vec(args + 1, pos) || !scene_vec(args + 2, angles) ||
            args[3].kind != GSC_NATIVE_ANIMATION ||
            (argc == 5 && args[4].kind != GSC_NATIVE_STRING) || imp->api_version < 17 ||
            !imp->entity_transform || !imp->entity_animation || !imp->animation_info)
            return -1;
        int skip_ground = 0;
        if (argc == 5 && args[4].text) {
            GscArgument mv = {0};
            mv.kind = GSC_NATIVE_STRING; mv.text = args[4].text;
            gsc_runtime_set_entity_value(g->runtime, entity, "@scriptedAnimMode", NULL, &mv);
            if (native_name(args[4].text, "deathplant") || native_name(args[4].text, "nogravity"))
                skip_ground = 1;
        }
        /* Never start or loop a scripted animation on an already-dead actor (e.g. chess_talk
         * anim_loop continuing after a distant grenade kills the bunker actors). */
        if (g->singleplayer) {
            CodActor* dead_chk = actor_find(g, entity);
            if (dead_chk && dead_chk->dead) return 1;
        }
        anim = args[3].text;
        if (strspn(anim, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(anim) ||
            snprintf(clip, sizeof(clip), "cod/animations/%s.hxa", anim) >= (int)sizeof(clip))
            return -1;
        if (!imp->animation_info(g->eng, clip, &duration, &loop, &speed)) {
            if (!imp->precache_asset || !imp->precache_asset(g->eng, HX_PRECACHE_ANIMATION, clip) ||
                !imp->animation_info(g->eng, clip, &duration, &loop, &speed))
                return -1;
        }
        command.clips[0] = clip;
        command.rates[0] = 1.f;
        command.restart_mask = command.once_mask = 1;
        {
            const CodSceneRootClip* clip_root = g->singleplayer ? sp_root_clip(g, anim, 0) : NULL;
            CodEntLink* link = g->singleplayer ? sp_ent_link_find(g, entity) : NULL;
            CodSceneRoot* root = g->singleplayer ? sp_root_slot(g, entity) : NULL;
            CodSceneRoot staged = {0};
            int axis;
            if (clip_root && !root) return -1;
            /* CoD1 Radiant node_scripted origins sit above terrain (+16..24u); ground non-linked
             * real AI actors (team != 0) onto the floor beneath the scripted node with a point
             * trace so adjacent trees/props do not cause startsolid. Do NOT ground script_models
             * (team == 0) such as hanging_treeguy, which share exact node coordinates with rig
             * props like parachute_animrig_treeguy. */
            {
                CodActor* ga = actor_find(g, entity);
                if (g->singleplayer && !link && !skip_ground && ga && ga->team != 0 && ga->anim_mode == SP_ANIM_NORMAL && imp->trace) {
                    float gf = 1.f, gnx = 0.f, gny = 0.f, gnz = 0.f;
                    int gsolid = imp->trace(g->eng, pos[0], pos[1], pos[2] + 32.f,
                                            pos[0], pos[1], pos[2] - 96.f,
                                            0.f, 0.f, 0.f, 0.f, 0.f, 0.f,
                                            1, &gf, &gnx, &gny, &gnz);
                    if (!gsolid && isfinite(gf) && gf >= 0.f && gf < 1.f && gnz >= 0.55f)
                        pos[2] = (pos[2] + 32.f) + (-128.f) * gf;
                }
            }
            if (clip_root) {
                staged.clip = clip_root;
                staged.entity = entity;
                staged.parent = link ? link->parent : -1;
                staged.start = g->scene_now;
                staged.duration = (int)ceilf(duration * 1000.f);
                memcpy(staged.origin, pos, sizeof(pos));
                memcpy(staged.angles, angles, sizeof(angles));
                if (link) {
                    float parent_pos[3], parent_angles[3];
                    if (!imp->entity_transform(g->eng, link->parent, NULL, NULL, parent_pos, parent_angles))
                        return -1;
                    for (axis = 0; axis < 3; ++axis) {
                        staged.origin[axis] -= parent_pos[axis];
                        staged.angles[axis] -= parent_angles[axis];
                    }
                }
            }
            if ((!clip_root && !imp->entity_transform(g->eng, entity, link ? NULL : pos, angles, NULL, NULL)) ||
                !sp_play_layer(g, entity, &command, 0, 0)) return -1;
            if (root) *root = staged;
            if (clip_root) {
                float actual[3];
                sp_root_update(g, root);
                if (imp->entity_transform(g->eng, entity, NULL, NULL, actual, NULL)) {
                    char sample[160];
                    snprintf(sample, sizeof(sample), "%s %.1f %.1f %.1f", anim, actual[0], actual[1], actual[2]);
                    scene_trace(g, "scripted root", sample, entity);
                }
            }
        }
        {
            CodActor* sa = actor_find(g, entity);
            if (sa) {
                sa->scripted_anim = 1;
                sa->scripted_anim_end_ms = g->scene_now + (int)ceilf(duration * 1000.f) + 250;
            }
        }
        cancel_anim_channel(g, entity, 0);
        scene_trace(g, "animScripted", anim, entity);
        if (imp->api_version >= 18 && imp->animation_note)
            notes = imp->animation_note(g->eng, clip, -1, NULL);
        for (i = 0; i < notes; ++i) {
            hxSGAnimationNote note;
            if (imp->animation_note(g->eng, clip, i, &note)) {
                if (native_name(note.name, "end")) has_end = 1;
                if (!schedule_notify_ex(g, entity, (int)ceilf(note.time * duration * 1000), args[0].text, note.name))
                    return -1;
            }
        }
        if ((!notes || (g->singleplayer && !has_end)) &&
            !schedule_notify_ex(g, entity, (int)ceilf(duration * 1000), args[0].text, "end"))
            return -1;
        return 1;
    }
    if (receiver && native_name(name, "stopAnimScripted")) {
        if (entity < 0 || argc) return -1;
        if (g->singleplayer) {
            CodSceneRoot* root = sp_root_slot(g, entity);
            if (root) root->clip = NULL;
        }
        cancel_anim_channel(g, entity, 0);
        {
            CodActor* sa = actor_find(g, entity);
            if (sa) {
                sa->scripted_anim = 0;
                if (!sa->dead) {
                    sp_resume_actor(g,sa);
                    return 1;
                }
            }
        }
        if (imp->api_version >= 17 && imp->entity_animation)
            imp->entity_animation(g->eng, entity, NULL);
        return 1;
    }
    if(receiver && (native_name(name,"setAnimKnobRestart") ||
                    native_name(name,"setAnimKnobAllRestart"))) {
        cancel_anim_channel(g, entity, 0);
        if (argc >= 1 && (args[0].kind == GSC_NATIVE_ANIMATION || args[0].kind == GSC_NATIVE_STRING) &&
            args[0].text[0] && imp && imp->api_version >= 15 && imp->entity_animation) {
            char apath[192];
            hxSGAnimation cmd = {0};
            snprintf(apath, sizeof(apath), "cod/animations/%s.hxa", args[0].text);
            cmd.clips[0] = apath;
            cmd.rates[0] = 1.f;
            cmd.restart_mask = 1;
            sp_play_layer(g, entity, &cmd, 0, 0);
        }
        return 1;
    }
    if(receiver && (native_name(name,"setAnimKnobAll") ||
                    native_name(name,"setAnimKnob") ||
                    native_name(name,"setAnim") ||
                    native_name(name,"clearAnim"))) {
        sp_diag_record_noop(g, name, entity, "STUB");
        return 1;
    }
    if(receiver && (native_name(name,"setFlaggedAnimKnobAllRestart") ||
                    native_name(name,"setFlaggedAnimKnobRestart") ||
                    native_name(name,"setFlaggedAnim") ||
                    native_name(name,"setFlaggedAnimRestart") ||
                    (g->singleplayer && (native_name(name,"setFlaggedAnimKnobAll") ||
                                         native_name(name,"setFlaggedAnimKnob"))))) {
        int is_all = native_name(name,"setFlaggedAnimKnobAllRestart") || native_name(name,"setFlaggedAnimKnobAll");
        return restart_flagged_clip(g,entity,args,argc,is_all);
    }
    if (receiver && g->singleplayer && entity >= 0 && native_name(name, "teleport")) {
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        int has_ang = (argc >= 2 && scene_vec(args + 1, ang));
        if (argc >= 1 && scene_vec(args, pos) && imp && imp->api_version >= 8 && imp->entity_transform) {
            imp->entity_transform(g->eng, entity, pos, has_ang ? ang : NULL, NULL, NULL);
            if (actor_find(g, entity) != NULL && sp_ent_link_find(g, entity) == NULL)
                actor_drop_to_floor(g, entity);
        }
        return 1;
    }
    if (receiver && g->singleplayer && entity >= 0 && native_name(name, "detach")) {
        CodEntState* es = ent_state_find(g, entity);
        if (es && argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0]) {
            const char* want_model = args[0].text;
            const char* want_tag = (argc >= 2 && args[1].kind == GSC_NATIVE_STRING) ? args[1].text : "";
            int ai, removed = 0;
            for (ai = 0; ai < es->attach_count; ++ai) {
                int m_ok = native_name(es->attachments[ai].model, want_model) ||
                           (!strncmp(es->attachments[ai].model, "xmodel/", 7) && native_name(es->attachments[ai].model + 7, want_model)) ||
                           (!strncmp(want_model, "xmodel/", 7) && native_name(es->attachments[ai].model, want_model + 7));
                int t_ok = (!want_tag[0] || native_name(es->attachments[ai].tag, want_tag));
                if (m_ok && t_ok) {
                    int k;
                    for (k = ai; k + 1 < es->attach_count; ++k) es->attachments[k] = es->attachments[k + 1];
                    es->attach_count--;
                    if (native_name(want_tag, "tag_weapon_right") || !strncmp(want_model, "xmodel/weapon_", 14) || !strncmp(want_model, "weapon_", 7)) {
                        CodActor* a = actor_find(g, entity);
                        if (a) a->has_weapon = 0;
                    }
                    removed = 1;
                    break;
                }
            }
            if (removed && imp && imp->api_version >= 22 && imp->entity_attach) {
                imp->entity_attach(g->eng, entity, 2, "", "");
                for (ai = 0; ai < es->attach_count; ++ai) {
                    char mpath[256], lpath[256], *p;
                    snprintf(mpath, sizeof(mpath), "%s%s",
                             strncmp(es->attachments[ai].model, "xmodel/", 7) ? "xmodel/" : "", es->attachments[ai].model);
                    if (!imp->entity_attach(g->eng, entity, 1, mpath, es->attachments[ai].tag)) {
                        snprintf(lpath, sizeof(lpath), "%s", mpath);
                        for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
                        (void)imp->entity_attach(g->eng, entity, 1, lpath, es->attachments[ai].tag);
                    }
                }
            }
        }
        return 1;
    }
    if (receiver && g->singleplayer && entity >= 0 && native_name(name, "getWheelSurface")) {
        out->kind = GSC_NATIVE_STRING;
        out->text = "dirt";
        return 1;
    }
    if (receiver && (native_name(name, "getTagOrigin") || native_name(name, "getTagAngles"))) {
        float pos[3] = {0, 0, 0}, axes[9];
        int angles = native_name(name, "getTagAngles");
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING || entity < 0) return -1;
        if (imp->api_version >= 23 && imp->entity_tag_transform &&
            imp->entity_tag_transform(g->eng, entity, args[0].text,
                                      angles ? NULL : pos, angles ? axes : NULL)) {
            if (angles) tag_angles(axes, pos);
            else if (native_name(args[0].text, "TAG_crate")) sp_align_chess_floor(g, entity, pos);
            scene_trace(g, name, args[0].text, entity);
        } else if (angles) {
            if (!imp->entity_transform ||
                !imp->entity_transform(g->eng, entity, NULL, NULL, NULL, pos)) {
                const char* raw = host_key(g, entity, "angles");
                if (raw) sscanf(raw, "%f %f %f", pos, pos + 1, pos + 2);
            }
        } else if (!imp->entity_transform ||
                   !imp->entity_transform(g->eng, entity, NULL, NULL, pos, NULL)) {
            const char* raw = host_key(g, entity, "origin");
            if (raw) sscanf(raw, "%f %f %f", pos, pos + 1, pos + 2);
        }
        out->kind = GSC_NATIVE_VECTOR;
        for (i = 0; i < 3; ++i) out->vector[i] = pos[i];
        return 1;
    }
    if (g->singleplayer && receiver && entity >= 0 &&
        (native_name(name, "attachPath") || native_name(name, "startPath") || native_name(name, "setWaitNode"))) {
        size_t i;
        CodVehiclePath* free_path = NULL;
        int attach = native_name(name, "attachPath");
        int set_wait = native_name(name, "setWaitNode");
        for (i = 0; i < sizeof(g->vehicle_paths) / sizeof(g->vehicle_paths[0]); ++i) {
            CodVehiclePath* path = &g->vehicle_paths[i];
            if (path->active && path->entity == entity) {
                free_path = path;
                break;
            }
            if (!path->active && !free_path) free_path = path;
        }
        if (!free_path) return -1;
        if (attach) {
            float pos[3], angles[3];
            if (argc != 1 || args[0].kind != GSC_NATIVE_ENTITY || args[0].integer < 0 ||
                !imp->entity_transform || !vehicle_pose(g, args[0].integer, pos, angles) ||
                !imp->entity_transform(g->eng, entity, pos, angles, NULL, NULL))
                return -1;
            *free_path = (CodVehiclePath){.active = 1, .entity = entity, .node = args[0].integer,
                                          .wait_node = -1, .switch_from = -1, .switch_to = -1};
        } else if (set_wait) {
            if (argc != 1 || args[0].kind != GSC_NATIVE_ENTITY || args[0].integer < 0 || !free_path->active)
                return 1;
            free_path->wait_node = args[0].integer;
        } else {
            if (argc || !free_path->active) return -1;
            free_path->running = 1;
            scene_trace(g, "startPath", "", entity);
        }
        return 1;
    }
    if(!receiver && native_name(name,"spawnVehicle")) {
        /* spawnVehicle(model, targetname, vehicletype, origin, angles) */
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0};
        int spawned = -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        if (g->singleplayer && argc >= 4 && imp && imp->entity_spawn) {
            scene_vec(args + 3, pos);
            if (argc >= 5) scene_vec(args + 4, ang);
            spawned = imp->entity_spawn(g->eng, "script_model", pos);
            if (spawned >= 0) {
                if (imp->api_version >= 8 && imp->entity_transform)
                    imp->entity_transform(g->eng, spawned, pos, ang, NULL, NULL);
                if (args[0].kind == GSC_NATIVE_STRING && args[0].text[0] && imp->entity_model) {
                    char mpath[256];
                    snprintf(mpath, sizeof(mpath), "%s%s",
                             strncmp(args[0].text, "xmodel/", 7) ? "xmodel/" : "", args[0].text);
                    imp->entity_model(g->eng, spawned, mpath);
                }
                out->kind = GSC_NATIVE_ENTITY;
                out->integer = spawned;
            }
        }
        return 1;
    }
    if(receiver && (native_name(name,"setGoalNode") || native_name(name,"setGoalPos") || native_name(name,"setGoalEntity"))) {
        CodActor* a = actor_find_or_add(g, entity);
        float target[3] = {0, 0, 0};
        int ok = 0;
        if (!a || argc < 1) {
            sp_diag_record_noop(g, name, entity, !a ? "NO_ACTOR" : "NO_ARGS");
            return 1;
        }
        a->investigating=a->route_waypoint=a->has_final_goal=0;
        if (native_name(name, "setGoalPos")) {
            a->goal_entity = -1;
            ok = scene_vec(args, target);
        } else if (args[0].kind == GSC_NATIVE_ENTITY) {
            int tid = args[0].integer;
            if (tid >= 0) {
                const char* raw = host_key(g, tid, "origin");
                a->goal_entity = native_name(name, "setGoalEntity") ? tid : -1;
                if (imp->api_version >= 8 && imp->entity_transform &&
                    imp->entity_transform(g->eng, tid, NULL, NULL, target, NULL))
                    ok = 1;
                else if (raw && sscanf(raw, "%f %f %f", &target[0], &target[1], &target[2]) == 3)
                    ok = 1;
            } else if (tid <= -3 && -3 - tid < COD_CLIENTS && imp->api_version >= 6 && imp->player_view) {
                hxSGPlayerView pv;
                a->goal_entity = native_name(name, "setGoalEntity") ? tid : -1;
                if (imp->player_view(g->eng, -3 - tid, &pv)) {
                    memcpy(target, pv.origin, sizeof(target));
                    if (a->team == 1) {
                        const unsigned index = (unsigned)(a - g->actors);
                        const float angle = (index % 16) * 0.392699082f;
                        const float radius = 72.f + (index / 16) * 36.f;
                        target[0] += cosf(angle) * radius;
                        target[1] += sinf(angle) * radius;
                    }
                    ok = 1;
                }
            }
        }
        if (ok) {
            float cur[3] = {0, 0, 0}, dx, dy;
            int goal_tid = (!native_name(name, "setGoalPos") && args[0].kind == GSC_NATIVE_ENTITY) ? args[0].integer : -1;
            const char* gcls = (goal_tid >= 0) ? host_key(g, goal_tid, "classname") : "";
            const char* move_clip;
            if (goal_tid >= 0) {
                const char* ntgt = host_key(g, goal_tid, "target");
                if (ntgt && ntgt[0]) {
                    int ti;
                    for (ti = 0; ti < 16; ++ti) {
                        if (g->sp_turrets[ti].active && g->sp_turrets[ti].gunner == entity &&
                            native_name(host_key(g, g->sp_turrets[ti].entity, "targetname"), ntgt)) {
                            a->has_goal = 0;
                            schedule_notify(g, entity, 50, "goal");
                            return 1;
                        }
                    }
                }
            }
            a->has_goal_yaw = 0;
            a->goal_node = goal_tid;
            a->traverse_mode = 0;
            if (goal_tid >= 0) {
                const char* ra = host_key(g, goal_tid, "angles");
                float ap = 0, ay = 0, ar = 0;
                if (ra && sscanf(ra, "%f %f %f", &ap, &ay, &ar) >= 2) {
                    a->goal_yaw = ay;
                    a->has_goal_yaw = 1;
                }
                /* Honor CoD1 node_pathnode spawnflags (bit 2=DONT_STAND, 3=DONT_CROUCH, 4=DONT_PRONE)
                 * while always preserving explicit @stances restrictions (e.g. crouch-only pipe). */
                if (strncmp(gcls, "node_", 5) == 0) {
                    int nsf = atoi(host_key(g, goal_tid, "spawnflags"));
                    int dont_stand = (nsf & 4) || strstr(gcls, "crouch") != NULL;
                    int dont_crouch = (nsf & 8) != 0;
                    int dont_prone = (nsf & 16) != 0;
                    GscArgument sm = {0};
                    int smask = (gsc_runtime_get_entity_value(g->runtime, entity, "@stances", NULL, &sm) &&
                                 sm.kind == GSC_NATIVE_INT) ? sm.integer : 7;
                    if (dont_stand && a->stance == 0) {
                        a->stance = (!dont_crouch && (smask & 2)) ? 1 : (!dont_prone && (smask & 4)) ? 2 : 1;
                        a->speed = sp_actor_speed_for_stance(a->stance);
                    } else if (dont_crouch && a->stance == 1) {
                        a->stance = (!dont_stand && (smask & 1)) ? 0 : (!dont_prone && (smask & 4)) ? 2 : a->stance;
                        a->speed = sp_actor_speed_for_stance(a->stance);
                    } else if (dont_prone && a->stance == 2) {
                        a->stance = (!dont_crouch && (smask & 2)) ? 1 : (!dont_stand && (smask & 1)) ? 0 : a->stance;
                        a->speed = sp_actor_speed_for_stance(a->stance);
                    }
                }
                /* Approaching a vault is still ordinary movement. Training
                 * runners can still be under a low ceiling at this point. */
                if (native_name(gcls, "node_negotiation_end") && a->next_traverse > 0) {
                    a->traverse_mode = a->next_traverse;
                    a->next_traverse = 0;
                }
            }
            memcpy(a->goal_pos, target, sizeof(target));
            if (imp->api_version >= 8 && imp->entity_transform &&
                imp->entity_transform(g->eng, entity, NULL, NULL, cur, NULL)) {
                memcpy(a->goal_start, cur, sizeof(cur));
            }
            dx = target[0] - cur[0];
            dy = target[1] - cur[1];
            if (a->traverse_mode == 0 && (dx*dx + dy*dy < 12.f*12.f)) {
                a->has_goal = 0;
                sp_set_actor_anim(g, entity, sp_actor_anim_for_state(a->stance, 0));
                schedule_notify(g, entity, 50, "goal");
            } else {
                float wp[3];
                if (a->traverse_mode == 0 && a->stance == 0 && imp->trace &&
                    !sp_walk_clear(g, cur, (float[3]){target[0], target[1], cur[2]}, a->stance) &&
                    sp_route_step(g, cur, target, a->stance, wp)) {
                    float wdx = wp[0] - target[0], wdy = wp[1] - target[1];
                    if (wdx * wdx + wdy * wdy > 16.f) {
                        memcpy(a->final_goal_pos, target, sizeof(a->final_goal_pos));
                        a->has_final_goal = 1;
                        memcpy(a->goal_pos, wp, sizeof(wp));
                        a->route_waypoint = 1;
                    }
                }
                a->scripted_anim = 0;
                a->scripted_anim_end_ms = 0;
                a->has_goal = 1;
                a->last_tick_ms = g->scene_now;
                a->diag_goal_id++;
                a->diag_goal_init_dist = sqrtf(dx*dx + dy*dy);
                a->diag_goal_last_dist = a->diag_goal_init_dist;
                a->diag_goal_set_ms = g->scene_now;
                a->diag_goal_progress_ms = g->scene_now;
                a->diag_nav_blocked = 0;
                if (a->traverse_mode == 1) move_clip = "cod/animations/jump_over_low_wall.hxa";
                else if (a->traverse_mode == 2) move_clip = "cod/animations/ladder_climbup.hxa";
                else if (a->traverse_mode == 3) move_clip = "cod/animations/ladder_climbdown.hxa";
                else move_clip = sp_actor_anim_for_state(a->stance, 1);
                sp_set_actor_anim(g, entity, move_clip);
            }
        } else {
            sp_diag_record_noop(g, name, entity, "UNRESOLVED_TARGET");
        }
        return 1;
    }
    if(!receiver && native_name(name,"getKeyBinding")) {
        const char* cmd = (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) ? args[0].text : "";
        const char* key = cmd;
        if (native_name(cmd, "+forward")) key = "W";
        else if (native_name(cmd, "+back")) key = "S";
        else if (native_name(cmd, "+moveleft")) key = "A";
        else if (native_name(cmd, "+moveright")) key = "D";
        else if (native_name(cmd, "+scores")) key = "TAB";
        else if (native_name(cmd, "+activate")) key = "F";
        else if (native_name(cmd, "+melee")) key = "SHIFT";
        else if (native_name(cmd, "+reload")) key = "R";
        else if (native_name(cmd, "+gostand") || native_name(cmd, "+moveup") || native_name(cmd, "raisestance")) key = "SPACE";
        else if (native_name(cmd, "+gocrouch") || native_name(cmd, "gocrouch") || native_name(cmd, "togglecrouch") || native_name(cmd, "lowerstance")) key = "C";
        else if (native_name(cmd, "+goprone") || native_name(cmd, "goprone") || native_name(cmd, "toggleprone")) key = "CTRL";
        else if (native_name(cmd, "+speed") || native_name(cmd, "+speed_throw") || native_name(cmd, "toggleads")) key = "MOUSE2";
        else if (native_name(cmd, "+attack")) key = "MOUSE1";
        else if (native_name(cmd, "+frag")) key = "G";
        else if (native_name(cmd, "+leanleft")) key = "Q";
        else if (native_name(cmd, "+leanright")) key = "E";
        else if (native_name(cmd, "weaponslot primary")) key = "1";
        else if (native_name(cmd, "weaponslot primaryb")) key = "2";
        else if (native_name(cmd, "weaponslot pistol")) key = "3";
        else if (native_name(cmd, "weaponslot grenade")) key = "4";
        else if (native_name(cmd, "weapnext")) key = "MWHEELUP";
        memset(g->keybind_fields, 0, sizeof(g->keybind_fields));
        g->keybind_fields[0].name = "count";
        g->keybind_fields[0].value.kind = GSC_NATIVE_INT;
        g->keybind_fields[0].value.integer = 1;
        g->keybind_fields[1].name = "key1";
        g->keybind_fields[1].value.kind = GSC_NATIVE_STRING;
        g->keybind_fields[1].value.text = key;
        g->keybind_fields[2].name = "key2";
        g->keybind_fields[2].value.kind = GSC_NATIVE_STRING;
        g->keybind_fields[2].value.text = "";
        out->kind = GSC_NATIVE_RECORD;
        out->fields = g->keybind_fields;
        out->field_count = 3;
        return 1;
    }
    if(!receiver && native_name(name,"saveGame")) {
        if (g->singleplayer && g->map[0]) {
            char slot[64];
            const char* desc = (argc >= 2 && args[1].kind == GSC_NATIVE_STRING && args[1].text)
                ? args[1].text : NULL;
            if (argc >= 1 && args[0].kind == GSC_NATIVE_INT) {
                snprintf(slot, sizeof(slot), "autosave_%s_%d", g->map, args[0].integer);
            } else if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text && args[0].text[0]) {
                snprintf(slot, sizeof(slot), "%s", args[0].text);
            } else {
                snprintf(slot, sizeof(slot), "autosave_%s", g->map);
            }
            sp_save_game(g, slot, COD_SAVE_KIND_AUTOSAVE, desc);
        }
        return 1;
    }
    if(!receiver && native_name(name,"earthquake")) {
        double scale = 0.0, dur = 0.0, radius = 0.0;
        float qorg[3];
        GscArgument qval = {0};
        if (argc != 4 || !presentation_number(args, &scale) || !presentation_number(args + 1, &dur) ||
            !scene_vec(args + 2, qorg) || !presentation_number(args + 3, &radius) ||
            scale < 0.0 || dur < 0.0 || radius < 0.0) return -1;
        qval.kind = GSC_NATIVE_FLOAT;
        qval.number = scale;
        if (g->runtime) gsc_runtime_set_entity_value(g->runtime, -1, "@earthquakeScale", NULL, &qval);
        if (g->singleplayer) scene_trace(g, "earthquake", "", (int)(dur * 1000.0));
        return 1;
    }
    if(receiver && g->singleplayer && native_name(name,"orientMode")) {
        CodActor* a=actor_find(g,entity);
        float origin[3], angles[3], pt[3];
        if(!a || (argc!=1 && argc!=2) || args[0].kind!=GSC_NATIVE_STRING)return -1;
        if(argc==1){
            if(native_name(args[0].text,"face current"))a->hold_yaw=1;
            else if(native_name(args[0].text,"face default") ||
                    native_name(args[0].text,"face enemy") ||
                    native_name(args[0].text,"face motion") ||
                    native_name(args[0].text,"face goal"))a->hold_yaw=0;
            else return -1;
            return 1;
        }
        if(native_name(args[0].text,"face angle")){
            float yaw;
            if(args[1].kind==GSC_NATIVE_FLOAT)yaw=(float)args[1].number;
            else if(args[1].kind==GSC_NATIVE_INT)yaw=(float)args[1].integer;
            else return -1;
            a->hold_yaw=1;a->goal_yaw=yaw;a->has_goal_yaw=1;
            if(imp->entity_transform && imp->entity_transform(g->eng,entity,NULL,NULL,NULL,angles)){
                angles[1]=yaw;imp->entity_transform(g->eng,entity,NULL,angles,NULL,NULL);
            }
            return 1;
        }
        if(native_name(args[0].text,"face point")){
            if(!scene_vec(args+1,pt))return -1;
            a->hold_yaw=1;
            if(imp->entity_transform && imp->entity_transform(g->eng,entity,NULL,NULL,origin,angles)){
                float dx=pt[0]-origin[0],dy=pt[1]-origin[1];
                if(dx!=0.f || dy!=0.f){
                    float yaw=atan2f(dy,dx)*57.2957795f;
                    a->goal_yaw=yaw;a->has_goal_yaw=1;angles[1]=yaw;
                    imp->entity_transform(g->eng,entity,NULL,angles,NULL,NULL);
                }
            }
            return 1;
        }
        return -1;
    }
    if(receiver && g->singleplayer && native_name(name,"updateProne")) {
        /* Keep ground tilt updated while prone and release it when leaving prone
         * without interrupting the active animation clip. */
        CodActor* a=actor_find(g,entity);
        float angles[3];
        if(!a || argc<2 || !imp->entity_transform ||
           !imp->entity_transform(g->eng,entity,NULL,NULL,NULL,angles))return -1;
        angles[0]=angles[2]=0;
        return imp->entity_transform(g->eng,entity,NULL,angles,NULL,NULL)?1:-1;
    }
    if(receiver && g->singleplayer && (native_name(name,"enterProne") || native_name(name,"exitProne"))) {
        CodActor* a=actor_find(g,entity);
        if(!a)return -1;
        a->stance=native_name(name,"enterProne")?2:0;
        a->speed=sp_actor_speed_for_stance(a->stance);
        if(!a->scripted_anim && !a->dead)
            sp_set_actor_anim(g,entity,sp_actor_anim_for_state(a->stance,a->has_goal));
        return 1;
    }
    if(receiver && native_name(name,"allowedStances")) return g->singleplayer ? -1 : 1;
    if(receiver && native_name(name,"getStance")) {
        hxSGPlayerView view;
        int cid = entity <= -3 ? -3 - entity : -1;
        out->kind = GSC_NATIVE_STRING;
        out->text = "stand";
        CodActor* actor=g->singleplayer?actor_find(g,entity):NULL;
        if(actor) out->text=actor->stance==2?"prone":actor->stance==1?"crouch":"stand";
        if (cid >= 0 && cid < COD_CLIENTS && imp && imp->api_version >= 6 &&
            imp->player_view && imp->player_view(g->eng, cid, &view)) {
            float h = view.eye[2] - view.origin[2];
            if (h < 24.f) out->text = "prone";
            else if (h < 48.f) out->text = "crouch";
        }
        return 1;
    }
    if(!receiver && (native_name(name,"missionFailed") || native_name(name,"missionSuccess") || native_name(name,"changeLevel"))) {
        if (native_name(name, "missionFailed") && g->singleplayer) {
            const char* raw_q = host_cvar(g, "ui_deadquote");
            const char* key_q = (raw_q && raw_q[0] == '@') ? (raw_q + 1) : raw_q;
            char msg[256];
            if (key_q && key_q[0]) sp_loc_format(g, key_q, NULL, 0, msg, sizeof(msg));
            else sp_loc_format(g, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN", NULL, 0, msg, sizeof(msg));
            if (!msg[0] || !strcmp(msg, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN"))
                snprintf(msg, sizeof(msg), "Mission Failed!");
            if (imp && imp->cvar_set) imp->cvar_set(g->eng, "ui_deadquote_text", msg);
            if (imp && imp->api_version >= 12 && imp->player_ui && g->players[0].active)
                imp->player_ui(g->eng, 0, 1, "deadscreen", "");
            g->sp_mission_fail_ms = 0; /* Stays open until user clicks Restart Level / Main Menu. */
        }
        if ((native_name(name, "missionSuccess") || native_name(name, "changeLevel")) && g->singleplayer) {
            if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0]) {
                int is_change = native_name(name, "changeLevel");
                int persistent = (argc >= 2 && args[1].kind == GSC_NATIVE_INT && args[1].integer != 0) ? 1 : 0;
                snprintf(g->sp_next_map, sizeof(g->sp_next_map), "%s", args[0].text);
                if (imp && imp->cvar_set)
                    imp->cvar_set(g->eng, "ui_nextmap_persistent", persistent ? "1" : "0");
                if (is_change) {
                    if (!g->sp_next_map_ms) g->sp_next_map_ms = g->scene_now + 300;
                } else {
                    /* Retail CoD1: missionSuccess opens persistent victoryscreen with quote + Next Level / Main Menu. */
                    const char* raw_q = host_cvar(g, "ui_victoryquote");
                    const char* key_q = (raw_q && raw_q[0] == '@') ? (raw_q + 1) : raw_q;
                    char qmsg[256], title[128];
                    qmsg[0] = '\0';
                    if (key_q && key_q[0]) sp_loc_format(g, key_q, NULL, 0, qmsg, sizeof(qmsg));
                    if (!qmsg[0] || (key_q && !strcmp(qmsg, key_q)))
                        snprintf(qmsg, sizeof(qmsg), "Mission Accomplished!");
                    snprintf(title, sizeof(title), "%s", g->map[0] ? g->map : "");
                    if (title[0] >= 'a' && title[0] <= 'z') title[0] = (char)(title[0] - 'a' + 'A');
                    if (imp && imp->cvar_set) {
                        imp->cvar_set(g->eng, "ui_victoryquote_text", qmsg);
                        imp->cvar_set(g->eng, "ui_victory_title", title);
                    }
                    if (imp && imp->api_version >= 12 && imp->player_ui && g->players[0].active)
                        imp->player_ui(g->eng, 0, 1, "victoryscreen", "");
                    g->sp_next_map_ms = 0; /* Stays open until user clicks Next Level / Main Menu. */
                }
            }
        }
        if (imp && imp->print) {
            char msg[256];
            snprintf(msg, sizeof(msg), "SP %s%s%s\n", name,
                     (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) ? ": " : "",
                     (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) ? args[0].text : "");
            imp->print(g->eng, msg);
        }
        return 1;
    }
    if(!receiver && native_name(name,"setCullFog")) {
        double values[6];float t;int k;
        if(argc!=6 || !imp->cvar_set)return -1;
        for(k=0;k<6;k++)if(!presentation_number(args+k,values+k))return -1;
        if(values[0]<0 || values[1]<=values[0] || values[1]>1e8 || values[5]<0 || values[5]>86400)return -1;
        for(k=2;k<5;k++)if(values[k]<0 || values[k]>1)return -1;
        if(g->scene_now>INT_MAX-(int)(values[5]*1000))return -1;
        t=g->fog_end>g->fog_start?(float)(g->scene_now-g->fog_start)/(g->fog_end-g->fog_start):1.f;
        if(t<0)t=0;if(t>1)t=1;
        for(k=0;k<5;k++){g->fog_from[k]+=(g->fog_target[k]-g->fog_from[k])*t;g->fog_target[k]=(float)values[k];}
        g->fog_start=g->scene_now;g->fog_end=g->scene_now+(int)(values[5]*1000);
        fog_publish(g,g->scene_now);return 1;
    }
    if(!receiver && native_name(name,"setExpFog")) {
        double density, colors[3], trans; float t, target[5]; int k;
        if(argc!=5 || !imp->cvar_set)return -1;
        if(!presentation_number(args,&density) || density<=0 || density>=1)return -1;
        for(k=0;k<3;k++)if(!presentation_number(args+1+k,colors+k) || colors[k]<0 || colors[k]>1)return -1;
        if(!presentation_number(args+4,&trans) || trans<0 || trans>86400)return -1;
        if(g->scene_now>INT_MAX-(int)(trans*1000))return -1;
        target[0]=0.f; target[1]=(float)(3.0/density);
        for(k=0;k<3;k++)target[2+k]=(float)colors[k];
        t=g->fog_end>g->fog_start?(float)(g->scene_now-g->fog_start)/(g->fog_end-g->fog_start):1.f;
        if(t<0)t=0;if(t>1)t=1;
        for(k=0;k<5;k++){g->fog_from[k]+=(g->fog_target[k]-g->fog_from[k])*t;g->fog_target[k]=target[k];}
        g->fog_start=g->scene_now;g->fog_end=g->scene_now+(int)(trans*1000);
        fog_publish(g,g->scene_now);return 1;
    }
    if (!receiver && native_name(name, "spawn")) {
        int id;
        int sp_extra;
        if (g->singleplayer && argc >= 2 && args[1].kind == GSC_NATIVE_UNDEFINED) {
            out->kind = GSC_NATIVE_UNDEFINED;
            return 1;
        }
        if (((g->singleplayer && (argc < 2 || argc > 5)) || (!g->singleplayer && argc != 2)) ||
            args[0].kind != GSC_NATIVE_STRING || !scene_vec(args + 1, v) ||
            !imp->entity_spawn)
            return -1;
        sp_extra = g->singleplayer &&
                   ((!strncmp(args[0].text, "weapon_", 7) && args[0].text[7]) ||
                    (!strncmp(args[0].text, "item_ammo_", 10) && args[0].text[10]) ||
                    !strncmp(args[0].text, "item_health", 11) ||
                    !strcmp(args[0].text, "sound_blend") ||
                    !strcmp(args[0].text, "trigger_radius"));
        if (!sp_extra && strcmp(args[0].text, "script_origin") && strcmp(args[0].text, "script_model") &&
            strcmp(args[0].text, "item_health") && strcmp(args[0].text, "item_armor"))
            return -1;
        id = imp->entity_spawn(g->eng, args[0].text, v);
        if (id < 0)
            return -1;
        ent_state_clear(g, id);
        {
            CodActor* old_a = actor_find(g, id);
            if (old_a) old_a->active = 0;
        }
        if (g->singleplayer && argc >= 3 && args[2].kind == GSC_NATIVE_INT) {
            GscArgument sf = {0};
            sf.kind = GSC_NATIVE_INT; sf.integer = args[2].integer;
            gsc_runtime_set_entity_value(g->runtime, id, "spawnflags", NULL, &sf);
        }
        if (g->singleplayer && argc >= 5 && !strcmp(args[0].text, "trigger_radius")) {
            double rad = 0.0, hgt = 0.0;
            if (presentation_number(args + 3, &rad) && presentation_number(args + 4, &hgt)) {
                GscArgument rv = {0}, hv = {0};
                rv.kind = GSC_NATIVE_FLOAT; rv.number = rad;
                hv.kind = GSC_NATIVE_FLOAT; hv.number = hgt;
                gsc_runtime_set_entity_value(g->runtime, id, "radius", NULL, &rv);
                gsc_runtime_set_entity_value(g->runtime, id, "height", NULL, &hv);
            }
        }
        out->kind = GSC_NATIVE_ENTITY;
        out->integer = id;
        return 1;
    }
    if (receiver && native_name(name, "delete")) {
        if (argc || entity < 0 || !imp->entity_remove || !imp->entity_remove(g->eng, entity))
            return -1;
        ent_state_clear_attachments(g, entity);
        ent_state_clear(g, entity);
        {
            CodActor* a = actor_find(g, entity);
            if (a) a->active = 0;
        }
        if(g->imp->api_version>=11 && g->imp->entity_loop_sound)g->imp->entity_loop_sound(g->eng,entity,NULL);
        sp_paths_remove(g,entity);
        for (i=0; i<16; ++i) {
            CodSpTurretFire *tf = &g->sp_turrets[i];
            if (!tf->active) continue;
            if (tf->entity == entity) tf->active = 0;
            if (tf->target_ent == entity) tf->target_ent = -1;
            if (tf->gunner == entity) { tf->gunner = -1; tf->firing = 0; }
        }
        for (i = 0; i < (int)(sizeof(g->vehicle_paths) / sizeof(g->vehicle_paths[0])); ++i)
            if (g->vehicle_paths[i].entity == entity) g->vehicle_paths[i].active = 0;
        for (i = 0; i < g->pending_notify_cap; ++i)
            if (g->pending_notifies[i].entity == entity) g->pending_notifies[i].active = 0;
        for (i = 0; i < 256; i++)
            if (g->motions[i].id == entity)
                g->motions[i].active = 0;
        for(i=0;i<COD_CLIENTS;i++)if(g->players[i].linked && g->players[i].link_entity==entity){
            if(g->imp->api_version>=11 && g->imp->player_script_control)g->imp->player_script_control(g->eng,i,0,-1);
            release_player_tag(g, i);
            g->players[i].linked=0;
        }
        gsc_runtime_notify(g->runtime, entity, "death", NULL, 0);
        return 1;
    }
    if (receiver && native_name(name, "setModel")) {
        char path[256], lpath[256];
        char* p;
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING || !imp->entity_model)
            return -1;
        if (snprintf(path, sizeof(path), "%s%s",
                     strncmp(args[0].text, "xmodel/", 7) ? "xmodel/" : "",
                     args[0].text) >= (int)sizeof(path))
            return -1;
        if (imp->entity_model(g->eng, entity, path)) {
            scene_trace(g, name, path, entity);
            return 1;
        }
        if (g->singleplayer) {
            snprintf(lpath, sizeof(lpath), "%s", path);
            for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
            if (imp->entity_model(g->eng, entity, lpath)) {
                scene_trace(g, name, lpath, entity);
                return 1;
            }
            on_precache(g, GSC_PC_MODEL, lpath);
            if (imp->entity_model(g->eng, entity, lpath)) {
                scene_trace(g, name, lpath, entity);
                return 1;
            }
            if (imp->fs_read) {
                unsigned char* raw = NULL;
                unsigned int rsz = 0;
                int exists = imp->fs_read(g->eng, path, &raw, &rsz);
                if (exists) { if (imp->fs_free) imp->fs_free(g->eng, raw); }
                else {
                    exists = imp->fs_read(g->eng, lpath, &raw, &rsz);
                    if (exists && imp->fs_free) imp->fs_free(g->eng, raw);
                }
                if (!exists) {
                    char msg[320];
                    snprintf(msg, sizeof(msg), "GSC SP warning: setModel missing model '%s'", path);
                    host_error(g, msg);
                    return 1;
                }
            }
        }
        return -1;
    }
    if (receiver && entity >= 0 && native_name(name, "setOrigin")) {
        if (argc != 1)
            return -1;
        return scene_field(g, entity, "origin", args, out);
    }
    if (receiver && native_name(name, "LocalToWorldCoords")) {
        float local[3], origin[3], angles[3];
        double p, y, r, sp, cp, sy, cy, sr, cr;
        if (entity < 0 || argc != 1 || !scene_vec(args, local) || !imp->entity_transform ||
            !imp->entity_transform(g->eng, entity, NULL, NULL, origin, angles))
            return -1;
        for (i = 0; i < 3; ++i)
            if (!isfinite(origin[i]) || !isfinite(angles[i])) return -1;
        /* Match the Helix model basis: local +X forward, +Y left, +Z up.
         * The public pose query exposes rigid origin/angles, not model scale. */
        p = angles[0] * 0.017453292519943295;
        y = angles[1] * 0.017453292519943295;
        r = angles[2] * 0.017453292519943295;
        sp = sin(p); cp = cos(p); sy = sin(y); cy = cos(y); sr = sin(r); cr = cos(r);
        out->kind = GSC_NATIVE_VECTOR;
        out->vector[0] = origin[0] + local[0]*cp*cy + local[1]*(sr*sp*cy-cr*sy) + local[2]*(cr*sp*cy+sr*sy);
        out->vector[1] = origin[1] + local[0]*cp*sy + local[1]*(sr*sp*sy+cr*cy) + local[2]*(cr*sp*sy-sr*cy);
        out->vector[2] = origin[2] - local[0]*sp + local[1]*sr*cp + local[2]*cr*cp;
        return 1;
    }
    if (receiver && (native_name(name, "getOrigin") || native_name(name, "getAngles"))) {
        if (argc)
            return -1;
        return scene_field(g, entity, native_name(name, "getOrigin") ? "origin" : "angles", NULL,
                           out);
    }
    if (receiver && (native_name(name, "moveTo") || native_name(name, "moveX") ||
                     native_name(name, "moveY") || native_name(name, "moveZ") ||
                     native_name(name, "rotateTo") || native_name(name, "rotateX") ||
                     native_name(name, "rotateY") || native_name(name, "rotateZ") ||
                     native_name(name, "rotateYaw") || native_name(name, "rotatePitch") || native_name(name, "rotateRoll") ||
                     native_name(name, "rotateVelocity") || native_name(name, "moveGravity"))) {
        int is_rot_vel = native_name(name, "rotateVelocity");
        int is_move_grav = native_name(name, "moveGravity");
        int rotation = is_rot_vel || native_name(name, "rotateTo") || native_name(name, "rotateX") ||
                       native_name(name, "rotateY") || native_name(name, "rotateZ") ||
                       native_name(name, "rotateYaw") || native_name(name, "rotatePitch") || native_name(name, "rotateRoll");
        int axis = native_name(name, "moveX") || native_name(name, "rotateX") || native_name(name, "rotateRoll") ? 0
                   : native_name(name, "moveY") || native_name(name, "rotateY") || native_name(name, "rotatePitch") ? 1
                                                                                : 2;
        int absolute = native_name(name, "moveTo") || native_name(name, "rotateTo"), slot = -1;
        double seconds, accel = 0, decel = 0;
        float vel[3] = {0};
        if (rotation && !absolute && !is_rot_vel)
            axis = (native_name(name, "rotateX") || native_name(name, "rotateRoll")) ? 2
                 : (native_name(name, "rotateY") || native_name(name, "rotatePitch")) ? 0 : 1;
        if (argc < 2 || argc > 4 || !imp->entity_transform ||
            (args[1].kind != GSC_NATIVE_INT && args[1].kind != GSC_NATIVE_FLOAT))
            return -1;
        seconds = args[1].kind == GSC_NATIVE_INT ? args[1].integer : args[1].number;
        if (!isfinite(seconds) || seconds < 0 || seconds > 86400)
            return -1;
        if (argc >= 3 && !presentation_number(args + 2, &accel))
            return -1;
        if (argc == 4 && !presentation_number(args + 3, &decel))
            return -1;
        if (accel < 0 || decel < 0 || accel + decel > seconds ||
            g->scene_now > INT_MAX - (int)(seconds * 1000))
            return -1;
        if (!imp->entity_transform(g->eng, entity, NULL, NULL, rotation ? NULL : v,
                                   rotation ? v : NULL))
            return -1;
        memcpy(a, v, sizeof(a));
        if (is_rot_vel || is_move_grav) {
            if (!scene_vec(args, vel))
                return -1;
            if (is_rot_vel) {
                for (i = 0; i < 3; i++) a[i] = (float)(v[i] + vel[i] * seconds);
            }
        } else if (absolute) {
            if (!scene_vec(args, a))
                return -1;
        } else {
            if (args[0].kind != GSC_NATIVE_INT && args[0].kind != GSC_NATIVE_FLOAT)
                return -1;
            a[axis] += (float)(args[0].kind == GSC_NATIVE_INT ? args[0].integer : args[0].number);
        }
        for (i = 0; i < 256; i++)
            if (g->motions[i].active && g->motions[i].id == entity &&
                g->motions[i].rotation == rotation) {
                slot = i;
                break;
            }
        if (slot < 0)
            for (i = 0; i < 256; i++)
                if (!g->motions[i].active) {
                    slot = i;
                    break;
                }
        if (slot < 0)
            return -1;
        {
            CodMotion *m = &g->motions[slot];
            m->active = 1;
            m->id = entity;
            m->rotation = rotation;
            m->gravity = is_move_grav;
            m->start = g->scene_now;
            m->end = m->start + (int)(seconds * 1000);
            m->accel = (float)(accel * 1000);
            m->decel = (float)(decel * 1000);
            memcpy(m->from, v, sizeof(v));
            memcpy(m->to, a, sizeof(a));
            if (is_move_grav) memcpy(m->velocity, vel, sizeof(vel));
        }
        return 1;
    }
    if (!receiver && native_name(name, "bulletTrace")) {
        hxSGTrace hit;
        float zero[3] = {0};
        int mask = 1 | 128, ignore = -1;
        if (argc != 4 || !scene_vec(args, v) || !scene_vec(args + 1, a) ||
            args[2].kind != GSC_NATIVE_INT || !imp->trace_query)
            return -1;
        if (args[2].integer)
            mask |= 2;
        if (args[3].kind == GSC_NATIVE_ENTITY)
            ignore = args[3].integer;
        else if (args[3].kind != GSC_NATIVE_UNDEFINED)
            return -1;
        if (!imp->trace_query(g->eng, v, a, zero, zero, mask, ignore, &hit))
            return -1;
        memset(g->trace_fields, 0, sizeof(g->trace_fields));
        g->trace_fields[0].name = "fraction";
        g->trace_fields[0].value.kind = GSC_NATIVE_FLOAT;
        g->trace_fields[0].value.number = hit.fraction;
        g->trace_fields[1].name = "position";
        g->trace_fields[1].value.kind = GSC_NATIVE_VECTOR;
        g->trace_fields[2].name = "normal";
        g->trace_fields[2].value.kind = GSC_NATIVE_VECTOR;
        for (i = 0; i < 3; i++) {
            g->trace_fields[1].value.vector[i] = hit.position[i];
            g->trace_fields[2].value.vector[i] = hit.normal[i];
        }
        g->trace_fields[3].name = "entity";
        if (hit.entity != -1) {
            g->trace_fields[3].value.kind = GSC_NATIVE_ENTITY;
            g->trace_fields[3].value.integer = hit.entity;
        }
        g->trace_fields[4].name = "surfacetype";
        g->trace_fields[4].value.kind = GSC_NATIVE_STRING;
        g->trace_fields[4].value.text = cod_surface_name(hit.surface_flags);
        out->kind = GSC_NATIVE_RECORD;
        out->fields = g->trace_fields;
        out->field_count = 5;
        return 1;
    }
    return 0;
}

static int host_native(void* user,const char* name,int receiver,int entity,
                       const GscNativeValue* args,int argc,GscNativeValue* out) {
    CodGame* g=(CodGame*)user;
    if(!receiver && native_name(name,"animHasNotetrack")){
        int found;if(argc!=2 || args[0].kind!=GSC_NATIVE_ANIMATION || args[1].kind!=GSC_NATIVE_STRING || !cod_animation_has_note(g->animations,args[0].tree,args[0].text,args[1].text,&found))return -1;
        out->kind=GSC_NATIVE_INT;out->integer=found;return 1;
    }
    if(!receiver && native_name(name,"getAnimLength")){
        float seconds;if(argc!=1 || args[0].kind!=GSC_NATIVE_ANIMATION || !cod_animation_length(g->animations,args[0].tree,args[0].text,&seconds))return -1;
        out->kind=GSC_NATIVE_FLOAT;out->number=seconds;return 1;
    }
hxSGImports* imp=g->imp;
    int client=entity<=-3?-3-entity:-1;
    if(!imp)return -1;

    if(!receiver && native_name(name,"exitLevel")){
        char rotation[4096],key[64],value[128];const char* raw;char* cursor;int consumed;
        if(argc!=1 || args[0].kind!=GSC_NATIVE_INT || imp->api_version<12 || !imp->request_map || (args[0].integer && (imp->api_version<15 || !imp->request_transition)))return -1;
        raw=host_cvar(g,"sv_mapRotationCurrent");if(!raw || !*raw)raw=host_cvar(g,"sv_mapRotation");
        if(!raw || !*raw)return (args[0].integer?imp->request_transition(g->eng,NULL,1):imp->request_map(g->eng,NULL))?1:-1;
        if(strlen(raw)>=sizeof(rotation))return -1;strcpy(rotation,raw);cursor=rotation;
        while(sscanf(cursor," %63s %127s %n",key,value,&consumed)==2){
            cursor+=consumed;
            if(native_name(key,"gametype"))on_cvar(g,"g_gametype",value);
            else if(native_name(key,"map")){
                if(!(args[0].integer?imp->request_transition(g->eng,value,1):imp->request_map(g->eng,value)))return -1;
                on_cvar(g,"sv_mapRotationCurrent",cursor);return 1;
            }else return -1;
        }
        return -1;
    }


    if(receiver && native_name(name,"attackButtonPressed")){
        if(argc || client<0 || client>=COD_CLIENTS)return -1;out->kind=GSC_NATIVE_INT;out->integer=(g->trig_use_buttons[client]&1)!=0;return 1;
    }
    if(receiver && native_name(name,"playLocalSound")){
        if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || client<0 || client>=COD_CLIENTS || imp->api_version<12 || !imp->player_ui)return -1;
        return imp->player_ui(g->eng,client,6,args[0].text,"")?1:-1;
    }


    if(receiver && native_name(name,"allowSpectateTeam")) {
        int category;if(argc!=2 || args[0].kind!=GSC_NATIVE_STRING || args[1].kind!=GSC_NATIVE_INT || client<0 || client>=COD_CLIENTS || imp->api_version<12 || !imp->player_spectate_permission)return -1;
        category=native_name(args[0].text,"allies")?0:native_name(args[0].text,"axis")?1:native_name(args[0].text,"freelook")?2:native_name(args[0].text,"none")?3:-1;
        if(category<0)return -1;return imp->player_spectate_permission(g->eng,client,category,args[1].integer!=0)?1:-1;
    }


    if(!receiver && native_name(name,"map_restart")){
        if(argc!=1 || args[0].kind!=GSC_NATIVE_INT || imp->api_version<12 || !imp->request_restart)return -1;
        if(imp->cvar_set)imp->cvar_set(g->eng,"g_weather_active","1");
        return imp->request_restart(g->eng,args[0].integer!=0)?1:-1;
    }
    if(!receiver && native_name(name,"obituary")){
        int victim,attacker=-1;if(argc!=4 || args[0].kind!=GSC_NATIVE_ENTITY || args[0].integer>-3 || args[2].kind!=GSC_NATIVE_STRING || imp->api_version<12 || !imp->player_obituary)return -1;
        victim=-3-args[0].integer;if(args[1].kind==GSC_NATIVE_ENTITY && args[1].integer<=-3)attacker=-3-args[1].integer;
        const char* icon=args[2].text;
        if((!icon || !*icon || !strcmp(icon,"none")) && args[3].kind==GSC_NATIVE_STRING && args[3].text && *args[3].text)
            icon=args[3].text;
        return imp->player_obituary(g->eng,victim,attacker,icon)?1:-1;
    }
    if(receiver && client>=0 && client<COD_CLIENTS && imp->api_version>=12 && (native_name(name,"dropItem") || native_name(name,"dropHealth") || native_name(name,"clonePlayer"))){
        int item=native_name(name,"dropItem"),clone=native_name(name,"clonePlayer"),id;
        if(argc!=(item?1:0) || (item && args[0].kind!=GSC_NATIVE_STRING))return -1;
        if(item && (!strcmp(args[0].text,"none") || !args[0].text[0]))return 1;
        if(clone){if(!imp->player_clone)return -1;id=imp->player_clone(g->eng,client);}
        else {if(!imp->player_drop_item)return -1;id=imp->player_drop_item(g->eng,client,item?args[0].text:NULL);}
        if(id<0)return -1;
        if(clone)track_corpse(g,id);
        out->kind=GSC_NATIVE_ENTITY;out->integer=id;return 1;
    }


    if(receiver && entity>=0 && g->singleplayer) {
        if(native_name(name,"detachAll")) {
            ent_state_clear_attachments(g, entity);
            return 1;
        }
        if(native_name(name,"attach")) {
            CodEntState* es = ent_state_find_or_add(g, entity);
            if (!es) return 1;
            if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && es->attach_count < 8) {
                int idx = es->attach_count++;
                const char* tag = (argc > 1 && args[1].kind == GSC_NATIVE_STRING) ? args[1].text : "";
                char mpath[256];
                char* p;
                snprintf(es->attachments[idx].model, sizeof(es->attachments[idx].model), "%s", args[0].text);
                snprintf(es->attachments[idx].tag, sizeof(es->attachments[idx].tag), "%s", tag);
                es->attachments[idx].ignore = (argc > 2 && args[2].kind == GSC_NATIVE_INT) ? (args[2].integer != 0) : 0;
                es->attachments[idx].ent_id = -1;
                snprintf(mpath, sizeof(mpath), "%s%s",
                         strncmp(args[0].text, "xmodel/", 7) ? "xmodel/" : "", args[0].text);
                on_precache(g, GSC_PC_MODEL, mpath);
                if (imp && imp->api_version >= 22 && imp->entity_attach) {
                    if (!imp->entity_attach(g->eng, entity, 1, mpath, tag)) {
                        for (p = mpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
                        (void)imp->entity_attach(g->eng, entity, 1, mpath, tag);
                    }
                }
            }
            return 1;
        }
        if(native_name(name,"getAttachSize")) {
            CodEntState* es = ent_state_find(g, entity);
            out->kind = GSC_NATIVE_INT;
            out->integer = es ? es->attach_count : 0;
            return 1;
        }
        if(native_name(name,"getAttachModelName") || native_name(name,"getAttachTagName") || native_name(name,"getAttachIgnoreCollision")) {
            CodEntState* es = ent_state_find(g, entity);
            int idx = (argc == 1 && args[0].kind == GSC_NATIVE_INT) ? args[0].integer : -1;
            if (!es || idx < 0 || idx >= es->attach_count) return -1;
            if (native_name(name,"getAttachIgnoreCollision")) {
                out->kind = GSC_NATIVE_INT; out->integer = es->attachments[idx].ignore;
            } else {
                out->kind = GSC_NATIVE_STRING;
                out->text = native_name(name,"getAttachModelName") ? es->attachments[idx].model : es->attachments[idx].tag;
            }
            return 1;
        }
    }

    if(receiver && client>=0 && client<COD_CLIENTS && imp->api_version>=12) {
        if(native_name(name,"setModel") || native_name(name,"attach") || native_name(name,"detachAll")) {
            int detach=native_name(name,"detachAll"),body=native_name(name,"setModel"),index=g->players[client].attach_count;
            const char* tag="";int ignore=0;
            if(!imp->player_model || argc<(detach?0:1) || argc>(detach?0:body?1:3) || (!detach && (args[0].kind!=GSC_NATIVE_STRING || strlen(args[0].text)>=256)))return -1;
            if(!detach && !body){if(index>=16)return -1;if(argc>1){if(args[1].kind!=GSC_NATIVE_STRING || strlen(args[1].text)>=96)return -1;tag=args[1].text;}if(argc>2){if(args[2].kind!=GSC_NATIVE_INT)return -1;ignore=args[2].integer!=0;}}
            if(!imp->player_model(g->eng,client,detach?2:body?0:1,detach?"":args[0].text,tag))return -1;
            if(detach)g->players[client].attach_count=0;
            else if(body)strcpy(g->players[client].body,args[0].text);
            else{strcpy(g->players[client].attachments[index].model,args[0].text);strcpy(g->players[client].attachments[index].tag,tag);g->players[client].attachments[index].ignore=ignore;g->players[client].attach_count++;}return 1;
        }
        if(native_name(name,"getAttachSize")){if(argc)return -1;out->kind=GSC_NATIVE_INT;out->integer=g->players[client].attach_count;return 1;}
        if(native_name(name,"getAttachModelName") || native_name(name,"getAttachTagName") || native_name(name,"getAttachIgnoreCollision")){
            int index;if(argc!=1 || args[0].kind!=GSC_NATIVE_INT || (index=args[0].integer)<0 || index>=g->players[client].attach_count)return -1;
            if(native_name(name,"getAttachIgnoreCollision")){out->kind=GSC_NATIVE_INT;out->integer=g->players[client].attachments[index].ignore;}
            else{out->kind=GSC_NATIVE_STRING;out->text=native_name(name,"getAttachModelName")?g->players[client].attachments[index].model:g->players[client].attachments[index].tag;}return 1;
        }
        if(native_name(name,"getViewModel")){if(argc)return -1;out->kind=GSC_NATIVE_STRING;out->text=g->players[client].viewmodel;return 1;}
        if(native_name(name,"setViewModel")){
            hxSGPlayerState state={0};const char* model;
            if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || !imp->player_state || strlen(args[0].text)>=256)return -1;model=args[0].text;
            if(strncmp(model,"xmodel/viewmodel_hands_",23))return -1;
            model+=23;
            state.mask=HX_PLAYER_VIEW_VARIANT;state.view_variant=0;
            {static const char* variants[]={"us","british","russian","whermact","uswinter","waffen","whermact_winter","waffen_winter","russian_vetrn","british_air","fallschirmjager","fallschirmjager_grey","kriegsmarine"};int variant;
             for(variant=0;variant<13;variant++)if(!strcmp(model,variants[variant])){state.view_variant=variant+1;break;}
}
            if(!state.view_variant || !imp->player_state(g->eng,client,&state,NULL))return -1;
            strcpy(g->players[client].viewmodel,args[0].text);return 1;
        }
    }


    if(native_name(name,"iprintln") || native_name(name,"iprintlnBold")) {
        int i,first=receiver?client:0,last=receiver?client:COD_CLIENTS-1;char argument[256];const char* value="";
        if(imp->api_version<12 || !imp->player_ui || argc<1 || (argc>2 && !g->singleplayer) || args[0].kind!=GSC_NATIVE_STRING || (receiver && (client<0 || client>=COD_CLIENTS)))return -1;
        if (g->singleplayer) {
            char formatted[512];
            sp_loc_format(g, args[0].text, args + 1, argc - 1, formatted, sizeof(formatted));
            for(i=first;i<=last;i++)if(g->players[i].active && !imp->player_ui(g->eng,i,native_name(name,"iprintlnBold")?5:4,formatted,""))return -1;
            return 1;
        }
        if(argc>=2){
            if(args[1].kind==GSC_NATIVE_STRING)value=args[1].text;
            else if(args[1].kind==GSC_NATIVE_ENTITY && args[1].integer<=-3 && imp->player_name)value=imp->player_name(g->eng,-3-args[1].integer);
            else if(args[1].kind==GSC_NATIVE_INT){snprintf(argument,sizeof(argument),"%d",args[1].integer);value=argument;}
            else return -1;
            if(!value)return -1;
        }
        for(i=first;i<=last;i++)if(g->players[i].active && !imp->player_ui(g->eng,i,native_name(name,"iprintlnBold")?5:4,args[0].text,value))return -1;
        return 1;
    }


    if(imp->api_version>=12 && !receiver && native_name(name,"positionWouldTelefrag")) {
        int i,j;double point[3];if(argc!=1 || args[0].kind!=GSC_NATIVE_VECTOR)return -1;
        memcpy(point,args[0].vector,sizeof(point));out->kind=GSC_NATIVE_INT;out->integer=0;
        for(i=0;i<COD_CLIENTS;i++)if(g->players[i].active && g->players[i].state==1){
            hxSGPlayerState state={0};if(!imp->player_state || !imp->player_state(g->eng,i,NULL,&state))continue;
            if(state.health<=0)continue;
            for(j=0;j<3;j++)if(fabs(point[j]-state.origin[j])>=(j==2?70:30))break;
            if(j==3){out->integer=1;break;}
        }return 1;
    }
    if(!receiver && native_name(name,"resetTimeout")) {
        /* There is no wall-clock watchdog to reset: the VM is preempted by its
         * bounded instruction slices even within an uninterrupted script call. */
        return argc==0?1:-1;
    }

    if(receiver && client>=0 && client<COD_CLIENTS && imp->api_version>=12) {
        if(native_name(name,"getEntityNumber") || native_name(name,"getGuid")){
            if(argc)return -1;out->kind=GSC_NATIVE_INT;out->integer=native_name(name,"getGuid")?0:client;return 1;
        }
        if(native_name(name,"setClientCvar") || native_name(name,"openMenu") || native_name(name,"closeMenu") || native_name(name,"closeInGameMenu")) {
            int set=native_name(name,"setClientCvar"),closeall=native_name(name,"closeInGameMenu") || (native_name(name,"closeMenu") && argc==0);char number[512];const char* value="",*key=closeall?"":argc?args[0].text:"";
            if(!imp->player_ui || (set?(argc!=2 && argc!=3):argc!=(closeall?0:1)) || (!closeall && args[0].kind!=GSC_NATIVE_STRING))return -1;
            if(set){
                if(args[1].kind==GSC_NATIVE_STRING)value=args[1].text;
                else if(args[1].kind==GSC_NATIVE_INT){snprintf(number,sizeof(number),"%d",args[1].integer);value=number;}
                else if(args[1].kind==GSC_NATIVE_FLOAT){snprintf(number,sizeof(number),"%.9g",args[1].number);value=number;}else return -1;

                if(argc==3){
                    const char* argument;char argnumber[64];const char* format=value;
                    if(args[2].kind==GSC_NATIVE_STRING)argument=args[2].text;
                    else if(args[2].kind==GSC_NATIVE_INT){snprintf(argnumber,sizeof(argnumber),"%d",args[2].integer);argument=argnumber;}
                    else return -1;
                    if(format==number){char copy[512];snprintf(copy,sizeof(copy),"%s",format);snprintf(number,sizeof(number),"%s\t%s",copy,argument);}
                    else if(snprintf(number,sizeof(number),"%s\t%s",format,argument)>=(int)sizeof(number))return -1;
                    value=number;
                }
                if(native_name(key,"g_scriptMainMenu"))key="ui_menu_session";
            }
            if(!set && !closeall && native_name(name,"openMenu"))snprintf(g->players[client].current_menu,sizeof(g->players[client].current_menu),"%s",key);
            return imp->player_ui(g->eng,client,set?(argc==3?7:0):closeall?3:native_name(name,"openMenu")?1:2,key,value)?1:-1;
        }
        if(native_name(name,"spawn") || native_name(name,"setOrigin") || native_name(name,"setPlayerAngles")) {
            float origin[3],angles[3];int i;hxSGPlayerState state={0};int spawn=native_name(name,"spawn"),rotate=native_name(name,"setPlayerAngles");
            if(argc!=(spawn?2:1) || args[0].kind!=GSC_NATIVE_VECTOR || (spawn && args[1].kind!=GSC_NATIVE_VECTOR) || !imp->player_state)return -1;
            for(i=0;i<3;i++){origin[i]=(float)args[0].vector[i];angles[i]=(float)(spawn?args[1].vector[i]:args[0].vector[i]);}
            if(spawn){if(!imp->player_spawn || !imp->player_spawn(g->eng,client,origin,angles))return -1;g->players[client].linked=0;return 1;}
            state.mask=rotate?HX_PLAYER_ANGLES:HX_PLAYER_ORIGIN;memcpy(state.origin,origin,sizeof(origin));memcpy(state.angles,angles,sizeof(angles));
            return imp->player_state(g->eng,client,&state,NULL)?1:-1;
        }
        if(native_name(name,"suicide") || native_name(name,"finishPlayerDamage")) {
            int suicide=native_name(name,"suicide"),attacker=-1,damage;
            if(!imp->player_finish_damage || argc!=(suicide?0:9))return -1;
            if(suicide){damage=1000000;attacker=client;}
            else{if(args[2].kind!=GSC_NATIVE_INT)return -1;damage=args[2].integer;if(args[1].kind==GSC_NATIVE_ENTITY && args[1].integer<=-3)attacker=-3-args[1].integer;}
            if(imp->api_version>=15 && imp->player_damage_event){
                hxSGDamage d={0};int i;d.victim=client;d.attacker=attacker;d.inflictor=-1;d.amount=damage;
                d.weapon="none";d.means=suicide?"MOD_SUICIDE":"MOD_UNKNOWN";d.hit_location="none";
                if(!suicide){
                    if(args[3].kind!=GSC_NATIVE_INT || args[4].kind!=GSC_NATIVE_STRING || args[5].kind!=GSC_NATIVE_STRING || args[8].kind!=GSC_NATIVE_STRING)return -1;
                    d.flags=args[3].integer;d.means=args[4].text;d.weapon=args[5].text;d.hit_location=args[8].text;
                    if(args[0].kind==GSC_NATIVE_ENTITY)d.inflictor=args[0].integer;
                    if(args[6].kind==GSC_NATIVE_VECTOR){d.has_point=1;for(i=0;i<3;i++)d.point[i]=(float)args[6].vector[i];}
                    if(args[7].kind==GSC_NATIVE_VECTOR){d.has_direction=1;for(i=0;i<3;i++)d.direction[i]=(float)args[7].vector[i];}
                }
                return imp->player_damage_event(g->eng,&d,1)?1:-1;
            }
            return imp->player_finish_damage(g->eng,client,attacker,damage)?1:-1;
        }
        if(native_name(name,"getCurrentWeapon") || native_name(name,"getWeaponSlotWeapon")) {
            int slot=-1;if(!imp->player_weapon_name)return -1;
            if(native_name(name,"getCurrentWeapon")){if(argc)return -1;}
            else {if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING)return -1;slot=native_name(args[0].text,"primary")?0:native_name(args[0].text,"primaryb")?1:native_name(args[0].text,"pistol")?2:native_name(args[0].text,"grenade")?3:-2;if(slot<0)return -1;}
            out->text=imp->player_weapon_name(g->eng,client,slot);if(!out->text)return -1;out->kind=GSC_NATIVE_STRING;return 1;
        }
        {
            int operation=native_name(name,"takeWeapon")?HX_WEAPON_TAKE:native_name(name,"giveMaxAmmo")?HX_WEAPON_MAX_AMMO:native_name(name,"setSpawnWeapon") || native_name(name,"switchToWeapon")?HX_WEAPON_SWITCH:native_name(name,"hasWeapon")?HX_WEAPON_HAS:native_name(name,"setWeaponSlotWeapon")?HX_WEAPON_SLOT_SET:native_name(name,"getWeaponSlotClipAmmo")?HX_WEAPON_GET_CLIP:native_name(name,"setWeaponSlotClipAmmo")?HX_WEAPON_SET_CLIP:native_name(name,"getWeaponSlotAmmo")?HX_WEAPON_GET_STOCK:native_name(name,"setWeaponSlotAmmo")?HX_WEAPON_SET_STOCK:0;
            if(operation){
                int slot=0,value=0,result,slotop=operation>=HX_WEAPON_GET_CLIP && operation<=HX_WEAPON_SLOT_SET;const char* weapon=NULL;
                int write=operation==HX_WEAPON_SLOT_SET || operation==HX_WEAPON_SET_CLIP || operation==HX_WEAPON_SET_STOCK;
                if(!imp->player_weapon || argc!=(write?2:1) || args[0].kind!=GSC_NATIVE_STRING)return -1;
                if(slotop){slot=native_name(args[0].text,"primary")?0:native_name(args[0].text,"primaryb")?1:native_name(args[0].text,"pistol")?2:native_name(args[0].text,"grenade")?3:-1;if(slot<0)return -1;}else weapon=args[0].text;
                if(operation==HX_WEAPON_SLOT_SET){if(args[1].kind!=GSC_NATIVE_STRING)return -1;weapon=args[1].text;}
                else if(write){if(args[1].kind!=GSC_NATIVE_INT)return -1;value=args[1].integer;}
                result=imp->player_weapon(g->eng,client,operation,slot,weapon,value);
                if (g->singleplayer && operation == HX_WEAPON_SWITCH)
                    scene_trace(g, "switchToWeapon", weapon, result);
                if(result<0)return -1;
                if(operation==HX_WEAPON_HAS || operation==HX_WEAPON_GET_CLIP || operation==HX_WEAPON_GET_STOCK){out->kind=GSC_NATIVE_INT;out->integer=result;}
                return 1;
            }
        }
    }

    if(!receiver && native_name(name,"setArchive")) {
        if(argc!=1 || args[0].kind!=GSC_NATIVE_INT || imp->api_version<10 || !imp->snapshot_archive)return -1;
        return imp->snapshot_archive(g->eng,args[0].integer!=0)?1:-1;
    }
    if(!receiver && (native_name(name,"precacheStatusIcon") || native_name(name,"precacheHeadIcon"))) {
        int i,head=native_name(name,"precacheHeadIcon"),*count=head?&g->head_icon_count:&g->status_icon_count;
        char (*icons)[256]=head?g->head_icons:g->status_icons;
        if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || !args[0].text || !args[0].text[0] || strlen(args[0].text)>=256 || imp->api_version<3 || !imp->precache_asset)return -1;
        for(i=0;i<*count;i++)if(native_name(icons[i],args[0].text))return 1;
        if(*count>=(head?15:16) || !imp->precache_asset(g->eng,HX_PRECACHE_SHADER,args[0].text))return -1;
        strcpy(icons[(*count)++],args[0].text);return 1;
    }
    if(!receiver && (native_name(name,"setTeamScore") || native_name(name,"getTeamScore"))) {
        int set=native_name(name,"setTeamScore"),team,result,value;
        if(argc!=(set?2:1) || args[0].kind!=GSC_NATIVE_STRING || imp->api_version<10 || !imp->team_score)return -1;
        team=native_name(args[0].text,"allies")?0:native_name(args[0].text,"axis")?1:-1;
        if(team<0 || (set && args[1].kind!=GSC_NATIVE_INT))return -1;
        value=set?args[1].integer:0;
        if(!imp->team_score(g->eng,team,set?&value:NULL,&result))return -1;
        if(!set){out->kind=GSC_NATIVE_INT;out->integer=result;}
        return 1;
    }
    if(!receiver && native_name(name,"precacheMenu")) {
        if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || imp->api_version<9 || !imp->precache_menu)return -1;
        return imp->precache_menu(g->eng,args[0].text)?1:-1;
    }
    if(!receiver && native_name(name,"precacheString")) {
        if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || imp->api_version<9 || !imp->precache_text)return -1;
        return imp->precache_text(g->eng,args[0].text)?1:-1;
    }
    if(!receiver && native_name(name,"makeCvarServerInfo")) {
        if(argc!=2 || args[0].kind!=GSC_NATIVE_STRING || args[1].kind!=GSC_NATIVE_STRING || imp->api_version<9 || !imp->cvar_serverinfo)return -1;
        return imp->cvar_serverinfo(g->eng,args[0].text,args[1].text)?1:-1;
    }
    if(!receiver && native_name(name,"setClientNameMode")) {
        int mode;
        if(argc!=1 || args[0].kind!=GSC_NATIVE_STRING || imp->api_version<15 || !imp->client_name_mode)return -1;
        mode=native_name(args[0].text,"auto_change")?0:native_name(args[0].text,"manual_change")?1:-1;
        return mode>=0 && imp->client_name_mode(g->eng,mode)?1:-1;
    }
    if(!receiver && native_name(name,"updateClientNames")){
        if(argc || imp->api_version<15 || !imp->client_name_mode)return -1;
        return imp->client_name_mode(g->eng,2)?1:-1;
    }
    if(receiver && (native_name(name,"sayAll") || native_name(name,"sayTeam") || native_name(name,"vsay"))){
        char command[512];
        if(client<0 || client>=COD_CLIENTS || argc!=1 || args[0].kind!=GSC_NATIVE_STRING || imp->api_version<13 || !imp->client_message)return -1;
        if(snprintf(command,sizeof(command),"%s %s",native_name(name,"vsay")?"vsay":native_name(name,"sayTeam")?"say_team":"say",args[0].text)>=(int)sizeof(command))return -1;
        return imp->client_message(g->eng,client,command)?1:-1;
    }
    if(receiver && (native_name(name,"autoDemoStart") || native_name(name,"autoDemoStop") || native_name(name,"autoScreenshot"))) {
        int is_shot = native_name(name,"autoScreenshot");
        int is_stop = native_name(name,"autoDemoStop");
        const char* cvar_name = is_shot ? "g_autoscreenshot" : "g_autodemo";
        const char* cmd = is_shot ? "E" : (is_stop ? "D" : "C");
        if(argc || client<0 || client>=COD_CLIENTS)return -1;
        if(imp->cvar_int && imp->cvar_int(g->eng, cvar_name)) {
            if(imp->api_version>=13 && imp->client_message) imp->client_message(g->eng, client, cmd);
            out->kind = GSC_NATIVE_INT; out->integer = 1;
        }
        return 1;
    }
    if(receiver && native_name(name,"pingPlayer")) {
        if(argc || client<0 || client>=COD_CLIENTS)return -1;
        return 1;
    }
    if(receiver && native_name(name,"setHintString")) {
        int slot;
        if(entity<0 || (argc!=1 && argc!=2) || args[0].kind!=GSC_NATIVE_STRING)return -1;
        if(argc==2 && args[1].kind!=GSC_NATIVE_STRING)return -1;
        if(!g->clock_started && imp->api_version>=9 && imp->precache_text) {
            if(args[0].text[0])imp->precache_text(g->eng,args[0].text);
            if(argc==2 && args[1].text[0])imp->precache_text(g->eng,args[1].text);
        }
        slot=find_or_add_trigger(g,entity,1);
        if(slot>=0) {
            if(argc==2 && args[1].text[0])
                snprintf(g->triggers[slot].hint,sizeof(g->triggers[slot].hint),"%s\t%s",args[0].text,args[1].text);
            else
                snprintf(g->triggers[slot].hint,sizeof(g->triggers[slot].hint),"%s",args[0].text);
        }
        return 1;
    }
    if(!receiver && native_name(name,"announcement")) {
        int id=g->announcement_id,i;CodHud* h;char formatted[1024];
        if (imp && imp->cvar_set && (!strcmp(g->gametype, "sd") || !strcmp(g->gametype, "re"))) {
            imp->cvar_set(g->eng, "g_weather_active", "0");
        }
        if(!format_native_text(args,argc,formatted,sizeof(formatted)) || imp->api_version<8 || !imp->hud_update)return -1;
        if(id<0){for(id=0;id<128 && g->hud[id].active;id++);if(id>=128)return -1;g->announcement_id=id;}
        h=&g->hud[id];memset(h,0,sizeof(*h));h->active=1;h->value.client=h->value.team=-1;h->value.x=320;h->value.y=100;h->value.align_x=1;h->value.scale=1;
        for(i=0;i<4;i++)h->value.color[i]=1;
        strcpy(h->text,formatted);g->announcement_end=g->scene_now+5000;
        return presentation_sync(g,id)?1:-1;
    }
    if(!receiver && native_name(name,"clientAnnouncement")) {
        int target_client, id, i; CodHud* h;char formatted[1024];
        if(argc<2 || args[0].kind!=GSC_NATIVE_ENTITY || !format_native_text(args+1,argc-1,formatted,sizeof(formatted)) || imp->api_version<8 || !imp->hud_update)return -1;
        target_client = args[0].integer<=-3 ? -3-args[0].integer : args[0].integer;
        if(target_client<0 || target_client>=COD_CLIENTS)return -1;
        id = g->client_announcement_id[target_client];
        if(id<0){for(id=0;id<128 && g->hud[id].active;id++);if(id>=128)return -1;g->client_announcement_id[target_client]=id;}
        h=&g->hud[id];memset(h,0,sizeof(*h));h->active=1;h->value.client=target_client;h->value.team=-1;h->value.x=320;h->value.y=100;h->value.align_x=1;h->value.scale=1;
        for(i=0;i<4;i++)h->value.color[i]=1;
        strcpy(h->text,formatted);g->client_announcement_end[target_client]=g->scene_now+5000;
        return presentation_sync(g,id)?1:-1;
    }
    if(receiver && (native_name(name,"playLoopSound") || native_name(name,"stopLoopSound"))) {
        int stop=native_name(name,"stopLoopSound");
        if(entity<0 || (stop?(argc<0 || argc>1):(argc<1 || (!g->singleplayer && argc!=1) || argc>2)) || (argc && args[0].kind!=GSC_NATIVE_STRING) || imp->api_version<11 || !imp->entity_loop_sound)return -1;
        if (!stop && g->singleplayer && argc == 2) {
            double fade = 0.0;
            if (presentation_number(args + 1, &fade)) {
                GscArgument fv = {0};
                fv.kind = GSC_NATIVE_FLOAT; fv.number = fade;
                gsc_runtime_set_entity_value(g->runtime, entity, "@loopSoundFade", NULL, &fv);
            }
        }
        return (imp->entity_loop_sound(g->eng,entity,stop?NULL:args[0].text) || g->singleplayer)?1:-1;
    }
    if(receiver && native_name(name,"useButtonPressed")) {
        if(argc || client<0 || client>=COD_CLIENTS)return -1;
        out->kind=GSC_NATIVE_INT;out->integer=(g->trig_use_buttons[client]&8)!=0;return 1;
    }
    if(receiver && (native_name(name,"linkTo") || native_name(name,"unlink") || native_name(name,"disableWeapon") || native_name(name,"enableWeapon"))) {
        int attach=native_name(name,"linkTo"),detach=native_name(name,"unlink");float origin[3];
        if (g->singleplayer && (attach || detach) && client < 0 && entity >= 0) {
            if (attach && argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY && args[0].integer >= 0) {
                const char* tag = (argc >= 2 && args[1].kind == GSC_NATIVE_STRING) ? args[1].text : "";
                float off[3] = {0, 0, 0}, aoff[3] = {0, 0, 0};
                int has_off = (argc >= 3 && scene_vec(args + 2, off));
                int has_aoff = (argc >= 4 && scene_vec(args + 3, aoff));
                sp_ent_link_set_ex(g, entity, args[0].integer, tag, has_off ? off : NULL, has_aoff ? aoff : NULL);
            } else if (detach) {
                sp_ent_link_clear(g, entity);
            }
            return 1;
        }
        if(client<0 || client>=COD_CLIENTS || imp->api_version<11 || !imp->player_script_control)return -1;
        if(attach){
            if((argc<1 || (!g->singleplayer && argc!=1) || argc>4) || args[0].kind!=GSC_NATIVE_ENTITY || args[0].integer<0 || !imp->entity_transform || !imp->entity_transform(g->eng,args[0].integer,NULL,NULL,origin,NULL))return -1;
            if (g->singleplayer && argc >= 2 && args[1].kind == GSC_NATIVE_STRING &&
                args[1].text[0] && imp->api_version >= 23 && imp->entity_tag_transform) {
                struct CodPlayerTagLink link = {0};
                if (strlen(args[1].text) >= sizeof(link.tag) ||
                    (argc > 2 && !scene_vec(args + 2, link.offset)) ||
                    (argc > 3 && !scene_vec(args + 3, link.angle_offset))) return -1;
                snprintf(link.tag, sizeof(link.tag), "%s", args[1].text);
                release_player_tag(g, client);
                link.last_trace = -1;
                g->player_tag_links[client] = link;
                scene_trace(g, "requested player tag", link.tag, args[0].integer);
            } else {
                if(!imp->player_script_control(g->eng,client,1,-1))return -1;
            }
            g->players[client].linked=1;g->players[client].link_entity=args[0].integer;
        }else if(detach){
            if (argc) return -1;
            if (g->player_tag_links[client].tag[0]) release_player_tag(g, client);
            else if (!imp->player_script_control(g->eng,client,0,-1)) return -1;
            g->players[client].linked=0;
        }else if(argc || !imp->player_script_control(g->eng,client,-1,native_name(name,"disableWeapon")))return -1;
        return 1;
    }
    if(receiver && native_name(name,"getEntityNumber")) {if(argc)return -1;out->kind=GSC_NATIVE_INT;out->integer=client>=0?client:entity;return 1;}
    if(receiver && native_name(name,"getGuid")) {if(argc || client<0 || client>=COD_CLIENTS)return -1;out->kind=GSC_NATIVE_STRING;out->text=host_key(g,entity,"guid");return 1;}
    if(receiver && native_name(name,"isLookingAt")) {
        hxSGPlayerView view;const char* model;
        if(argc!=1 || client<0 || client>=COD_CLIENTS || args[0].kind!=GSC_NATIVE_ENTITY ||
           args[0].integer<0 || !imp->player_view || !imp->player_view(g->eng,client,&view))return -1;
        model=host_key(g,args[0].integer,"model");
        out->kind=GSC_NATIVE_INT;
        out->integer=entity_player_looking(g,args[0].integer,model && model[0]=='*'?atoi(model+1):0,client,&view);
        return 1;
    }
    if(receiver && native_name(name,"isTouching")) {
        int trig_ent=-1,cl=-1,other_ent=-1,model_id=0;const char* model;hxSGPlayerView v;
        if(argc!=1)return -1;
        out->kind=GSC_NATIVE_INT;out->integer=0;
        if(args[0].kind!=GSC_NATIVE_ENTITY)return 1;
        if(entity<=-3 && args[0].integer>=0){trig_ent=args[0].integer;cl=-3-entity;}
        else if(entity>=0 && args[0].integer<=-3){trig_ent=entity;cl=-3-args[0].integer;}
        else if(entity>=0 && args[0].integer>=0) {
            const char* m0 = host_key(g, entity, "model");
            const char* m1 = host_key(g, args[0].integer, "model");
            if (m0 && m0[0] == '*') { trig_ent = entity; model_id = atoi(m0 + 1); other_ent = args[0].integer; }
            else if (m1 && m1[0] == '*') { trig_ent = args[0].integer; model_id = atoi(m1 + 1); other_ent = entity; }
            if (trig_ent >= 0 && model_id > 0 && other_ent >= 0) {
                float opos[3] = {0, 0, 0};
                int have_pos = 0;
                if (imp->api_version >= 8 && imp->entity_transform &&
                    imp->entity_transform(g->eng, other_ent, NULL, NULL, opos, NULL))
                    have_pos = 1;
                else {
                    const char* raw = host_key(g, other_ent, "origin");
                    if (raw && sscanf(raw, "%f %f %f", &opos[0], &opos[1], &opos[2]) == 3) have_pos = 1;
                }
                if (have_pos) out->integer = entity_point_touching(g, trig_ent, model_id, opos, 1);
            }
            return 1;
        }
        if(trig_ent<0 || cl<0 || cl>=COD_CLIENTS || imp->api_version<6 || !imp->player_view || !imp->player_view(g->eng,cl,&v))return 1;
        model=host_key(g,trig_ent,"model");
        model_id=(model && model[0]=='*')?atoi(model+1):0;
        out->integer=entity_player_touching(g,trig_ent,model_id,&v);
        return 1;
    }
    if(!receiver && native_name(name,"setPlayerIgnoreRadiusDamage")){
        if(argc!=1 || args[0].kind!=GSC_NATIVE_INT)return -1;g->radius_ignore_players=args[0].integer!=0;return 1;
    }
    if(!receiver && native_name(name,"radiusDamage")) {
        float org[3];double range,max_dmg,min_dmg;int c;
        if(argc<4 || !scene_vec(args,org) || !presentation_number(args+1,&range) ||
           !presentation_number(args+2,&max_dmg) || !presentation_number(args+3,&min_dmg))return -1;
        if(range<=0 || max_dmg<0 || max_dmg>1000000 || min_dmg<0 || min_dmg>max_dmg || imp->api_version<6 || !imp->player_view || !imp->player_hitscan)return -1;
        if(argc>6)return -1;
        if(imp->api_version>=15 && imp->radius_damage){
            int attacker=-1,inflictor=-1;
            if(argc>4){if(args[4].kind!=GSC_NATIVE_ENTITY && args[4].kind!=GSC_NATIVE_UNDEFINED)return -1;if(args[4].kind==GSC_NATIVE_ENTITY)attacker=args[4].integer;}
            if(argc>5){if(args[5].kind!=GSC_NATIVE_ENTITY && args[5].kind!=GSC_NATIVE_UNDEFINED)return -1;if(args[5].kind==GSC_NATIVE_ENTITY)inflictor=args[5].integer;}
            return imp->radius_damage(g->eng,org,(float)range,(int)max_dmg,(int)min_dmg,attacker,inflictor,g->radius_ignore_players)?1:-1;
        }
        if(g->radius_ignore_players)return 1;
        for(c=0;c<COD_CLIENTS;c++) {
            hxSGPlayerView view;float dx,dy,dz,dist;int dmg;
            if(!g->players[c].active || g->players[c].team<0)continue;
            if(!imp->player_view(g->eng,c,&view) || view.health<=0)continue;
            dx=view.origin[0]-org[0];dy=view.origin[1]-org[1];dz=(view.origin[2]-24.f)-org[2];
            dist=sqrtf(dx*dx+dy*dy+dz*dz);
            if(dist>(float)range)continue;
            dmg=(int)(max_dmg-(max_dmg-min_dmg)*(dist/range)+0.5);
            if(dmg>0 && !imp->player_hitscan(g->eng,-3-c,org,0,0,dmg,(float)range))return -1;
        }
        return 1;
    }
    {int status=scene_native(g,name,receiver,entity,args,argc,out);if(status)return status;}
    if(receiver && (native_name(name,"giveWeapon")||native_name(name,"takeAllWeapons"))) {
        if(client<0||client>=COD_CLIENTS||imp->api_version<2)return -1;
        if(native_name(name,"giveWeapon")) {
            if(argc!=1||args[0].kind!=GSC_NATIVE_STRING||!imp->player_give_weapon)return -1;
            if (g->singleplayer) scene_trace(g, "giveWeapon", args[0].text, client);
            imp->player_give_weapon(g->eng,client,args[0].text);
            if(g->singleplayer && imp->api_version>=12 && imp->player_weapon) {
                int granted = imp->player_weapon(g->eng,client,HX_WEAPON_MAX_AMMO,0,args[0].text,0);
                scene_trace(g, "grant ammo", args[0].text, granted);
            }
        } else {
            if(argc||!imp->player_take_weapons)return -1;
            imp->player_take_weapons(g->eng,client);
        }
        return 1;
    }
    if(receiver && (native_name(name,"getPlayerAngles")||
                    native_name(name,"isOnGround"))) {
        hxSGPlayerView view;
        if(argc||client<0||client>=COD_CLIENTS||imp->api_version<6||!imp->player_view||
           !imp->player_view(g->eng,client,&view))return -1;
        if(native_name(name,"isOnGround")){out->kind=GSC_NATIVE_INT;out->integer=view.grounded;}
        else {out->kind=GSC_NATIVE_VECTOR;out->vector[0]=view.pitch;out->vector[1]=view.yaw;out->vector[2]=0;}
        return 1;
    }
    if(!receiver && native_name(name,"addtestclient")) {
        int slot = -1;
        if(argc) return -1;
        if(g->zbot.initialized) slot = zbot_add_bot(&g->zbot, NULL, NULL, "testclient");
        else if(imp->api_version>=13 && imp->bot_connect) slot = imp->bot_connect(g->eng, "testclient");
        if(slot >= 0 && slot < COD_CLIENTS) {
            out->kind = GSC_NATIVE_ENTITY;
            out->integer = -3 - slot;
        } else {
            out->kind = GSC_NATIVE_UNDEFINED;
        }
        return 1;
    }
    if(!receiver && (native_name(name,"isPlayer")||native_name(name,"isAlive"))) {
        hxSGPlayerView view;int id;
        out->kind=GSC_NATIVE_INT;out->integer=0;
        if(argc!=1)return g->singleplayer?1:-1;
        if(args[0].kind!=GSC_NATIVE_ENTITY)return 1;
        if(args[0].integer>=0) {
            if(g->singleplayer && native_name(name,"isAlive")) {
                CodActor* a = actor_find(g, args[0].integer);
                const char* cls = host_key(g, args[0].integer, "classname");
                if (a) {
                    out->integer = (a->active && !a->dead && !atoi(host_key(g, args[0].integer, "_hx_deleted"))) ? 1 : 0;
                } else if (cls && !strncmp(cls, "actor_", 6) && !atoi(host_key(g, args[0].integer, "_hx_deleted"))) {
                    out->integer = 1;
                }
            }
            return 1;
        }
        if(args[0].integer>-3)return 1;
        id=-3-args[0].integer;
        if(id<0||id>=COD_CLIENTS||!g->players[id].active)return 1;
        if(native_name(name,"isPlayer"))out->integer=1;
        else {
            if(g->players[id].team<0)return 1;
            if(imp->api_version<6||!imp->player_view||!imp->player_view(g->eng,id,&view))
                return g->singleplayer?1:-1;
            out->integer=view.health>0;
        }
        return 1;
    }
    if(native_name(name,"playSound")) {
        float origin[3];hxSGPlayerView view;const char* raw;
        if(!receiver||(argc!=1 && !(g->singleplayer && (argc==2 || argc==3) && args[1].kind==GSC_NATIVE_STRING))||args[0].kind!=GSC_NATIVE_STRING||!imp->fx_sound)return -1;
        if(client>=0&&client<COD_CLIENTS){
            if(imp->api_version>=6 && imp->player_view && imp->player_view(g->eng,client,&view))
                memcpy(origin,view.origin,sizeof(origin));
            else if(g->singleplayer)
                memset(origin,0,sizeof(origin));
            else
                return -1;
        }else if(imp->api_version<8||!imp->entity_transform||!imp->entity_transform(g->eng,entity,NULL,NULL,origin,NULL)){
            raw=host_key(g,entity,"origin");
            if(!raw||sscanf(raw,"%f %f %f",origin,origin+1,origin+2)!=3)return -1;
        }
        imp->fx_sound(g->eng,args[0].text,origin[0],origin[1],origin[2]);
        {
            int dur = g->singleplayer ? sp_show_subtitle(g, args[0].text) : 1200;
            if (g->singleplayer) scene_trace(g, "playSound", args[0].text, dur);
            if (g->singleplayer && argc == 3) {
                GscArgument fv = {0};
                fv.kind = args[2].kind;
                fv.integer = args[2].integer;
                fv.number = args[2].number;
                fv.text = args[2].text;
                gsc_runtime_set_entity_value(g->runtime, entity, "@playSoundFlag", NULL, &fv);
            }
            if(g->singleplayer && argc>=2 && args[1].text[0])
                schedule_notify(g, entity, dur, args[1].text);
        }
        return 1;
    }
    if(!receiver && (native_name(name,"print")||native_name(name,"println")||native_name(name,"logPrint"))) {
        char message[2048];size_t used=0;int i;
        if(!imp->print)return -1;
        for(i=0;i<argc;i++) {
            int n;
            if(args[i].kind==GSC_NATIVE_STRING)n=snprintf(message+used,sizeof(message)-used,"%s",args[i].text);
            else if(args[i].kind==GSC_NATIVE_INT)n=snprintf(message+used,sizeof(message)-used,"%d",args[i].integer);
            else if(args[i].kind==GSC_NATIVE_FLOAT)n=snprintf(message+used,sizeof(message)-used,"%g",args[i].number);
            else if(args[i].kind==GSC_NATIVE_VECTOR)n=snprintf(message+used,sizeof(message)-used,"(%g, %g, %g)",args[i].vector[0],args[i].vector[1],args[i].vector[2]);
            else if(args[i].kind==GSC_NATIVE_ENTITY)n=snprintf(message+used,sizeof(message)-used,"ent#%d",args[i].integer);
            else if(args[i].kind==GSC_NATIVE_UNDEFINED)n=snprintf(message+used,sizeof(message)-used,"undefined");
            else n=snprintf(message+used,sizeof(message)-used,"?");
            if(n<0||(size_t)n>=sizeof(message)-used)return -1;used+=(size_t)n;
        }
        message[used]=0;
        if(g->singleplayer && !native_name(name,"logPrint")){
            size_t k;int only_stars=1;
            for(k=0;k<used;++k)if(message[k]!='*' && message[k]!=' ' && message[k]!='\t' && message[k]!='\r' && message[k]!='\n'){only_stars=0;break;}
            if(only_stars)return 1;
        }
        imp->print(g->eng,message);return 1;
    }
    return 0;
}

#define COD_NATIVE(name, flags) \
static int bound_##name(void* user,int receiver,int entity,const GscNativeValue* args,int argc,GscNativeValue* out){ \
    return host_native(user,#name,receiver,entity,args,argc,out); \
}
#include "gsc/cod1_natives.inc"
#undef COD_NATIVE
static int bound_placeSpawnpoint(void* user,int receiver,int entity,const GscNativeValue* args,int argc,GscNativeValue* out){
    (void)args;(void)out;return receiver && !argc && entity>=0 && host_place_spawnpoint(user,entity)?1:-1;
}
static int bound_world_state(void* user,int entity,int argc,int visible,int linked){
    return !argc && entity>=0 && host_state(user,entity,visible,linked)?1:-1;
}
#define COD_STATE(name, visible, linked) \
static int bound_##name(void* user,int receiver,int entity,const GscNativeValue* args,int argc,GscNativeValue* out){ \
    (void)args;(void)out;return receiver?bound_world_state(user,entity,argc,visible,linked):-1; \
}
COD_STATE(hide,0,-1) COD_STATE(show,1,-1) COD_STATE(notSolid,-1,0) COD_STATE(solid,-1,1)
COD_STATE(unlinkFromWorld,-1,0) COD_STATE(linkIntoWorld,-1,1)
#undef COD_STATE
static GscRuntime* create_linked_runtime(CodGame* g,const GscHost* host){
    GscNativeBinding entries[]={
#define COD_NATIVE(name, flags) {#name,flags,bound_##name,NULL},
#define COD_SPECIAL COD_NATIVE
#include "gsc/cod1_natives.inc"
#undef COD_SPECIAL
#undef COD_NATIVE
    };
    int i;for(i=0;i<(int)(sizeof(entries)/sizeof(*entries));++i)entries[i].user=g;
    return gsc_runtime_create_linked(host,entries,(int)(sizeof(entries)/sizeof(*entries)));
}
static int host_sound_alias_exists(void* user,const char* name){CodGame* g=(CodGame*)user;return g->imp && g->imp->api_version>=12 && g->imp->sound_alias_exists && g->imp->sound_alias_exists(g->eng,name);}
/* Opt-in mod callback, not an invented stock CoD1 animation setter. */
static void on_animation_note(void* user,int client,const char* clip,const char* note,int layer){
    CodGame* g=(CodGame*)user;GscArgument args[3]={{0}};if(!g->runtime || !g->players[client].active)return;
    args[0].kind=3;args[0].text=note;args[1].kind=3;args[1].text=clip;args[2].kind=1;args[2].integer=layer;
    gsc_runtime_call_level(g->runtime,"callbackAnimationNotetrack",-3-client,args,3);
}
static void on_animation_reference(void* user,const char* tree,const char* clip){
    CodGame* g=(CodGame*)user;
    cod_animation_reference(g->animations,tree,clip);
    if (g && g->singleplayer && clip && clip[0]) {
        char apath[192];
        if (strspn(clip, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") == strlen(clip) &&
            snprintf(apath, sizeof(apath), "cod/animations/%s.hxa", clip) < (int)sizeof(apath)) {
            on_precache(g, HX_PRECACHE_ANIMATION, apath);
            sp_root_clip(g, clip, 1);
        }
    }
}
static void ensure_gsc_runtime(CodGame* g) {
    GscHost host;
    if (!g || g->runtime) return;
    memset(&host, 0, sizeof(host));
    host.user = g;
    host.animation_reference=on_animation_reference;host.native_call = host_native;host.native_field=scene_field;host.sound_alias_exists=host_sound_alias_exists;
    host.read_file = host_read;
    host.ambient = on_ambient;
    host.give_weapon = on_weapon;
    host.take_weapons = on_take;
    host.set_team_names = on_teams;
    host.set_gametype = on_gt;
    host.precache = on_precache;
    host.set_cvar = on_cvar;
    host.get_cvar=host_cvar;host.entity_find=host_find;host.entity_key=host_key;
    host.entity_state=host_state;host.error=host_error;host.place_spawnpoint=host_place_spawnpoint;
    g->runtime=g->linked_mode?create_linked_runtime(g,&host):gsc_runtime_create(&host);
    if(g->runtime && g->singleplayer){
        GscArgument player={0}, script={0};
        player.kind=4;
        player.integer=-3;
        gsc_runtime_set_entity_value(g->runtime,-1,"player",NULL,&player);
        script.kind=3;
        script.text=g->map;
        gsc_runtime_set_entity_value(g->runtime,-1,"script",NULL,&script);
    }
}

static int run_script(CodGame* g, const char* path) {
    char* text = NULL;
    size_t sz = 0;
    char names[16][64];
    int n, i, ok;
    GscHost host;
    if (!host_read(g, path, &text, &sz)) {
        if (g->imp->print) {
            char msg[256];
            snprintf(msg, sizeof(msg), "GSC missing: %s", path);
            g->imp->print(g->eng, msg);
        }
        return 0;
    }
    (void)host;
    ensure_gsc_runtime(g);
    ok=g->runtime && (g->linked_mode?(g->linked_prepared || gsc_runtime_add_source(g->runtime,path,text,sz)):gsc_runtime_start(g->runtime,path,text,sz,"main",-1));
    if(g->linked_mode && !ok)g->script_failed=1;
    if (g->imp->print) {
        char msg[256];
        snprintf(msg, sizeof(msg), "GSC main: %s (%s)", path, ok ? (g->linked_mode?"prepared":"runtime scheduled") : "runtime failed");
        g->imp->print(g->eng, msg);
    }
    n = g->linked_mode?0:gsc_vm_scan_weapons(text, sz, names, 16);
    for (i = 0; i < n; i++) add_weapon(g, names[i]);
    free(text);
    return ok;
}

static void scene_reset(CodGame* g) {
    int id;
    sp_roots_reset(g);
    for (id = 0; id < COD_CLIENTS; ++id) retire_corpse(g, &g->corpses[id]);
    g->next_corpse = 0;
    if(g->imp&&g->imp->api_version>=8){
        for(id=0;id<128;id++)if(g->hud[id].active&&g->imp->hud_update)g->imp->hud_update(g->eng,id,NULL);
        for(id=0;id<32;id++)if(g->objectives[id].active&&g->imp->objective_update)g->imp->objective_update(g->eng,id,NULL);
    }
    memset(g->hud,0,sizeof(g->hud));memset(g->objectives,0,sizeof(g->objectives));memset(g->motions,0,sizeof(g->motions));
    memset(g->actors,0,sizeof(g->actors));
    if (g->ent_states && g->ent_state_cap > 0)
        memset(g->ent_states, 0, (size_t)g->ent_state_cap * sizeof(CodEntState));
    if (g->pending_notifies && g->pending_notify_cap > 0)
        memset(g->pending_notifies,0,(size_t)g->pending_notify_cap*sizeof(CodPendingNotify));
    memset(g->vehicle_paths, 0, sizeof(g->vehicle_paths));
    memset(g->ent_links, 0, sizeof(g->ent_links));
    memset(g->player_tag_links, 0, sizeof(g->player_tag_links));
    g->sp_pending_music[0] = 0;
    memset(g->sp_turrets,0,sizeof(g->sp_turrets));
    g->block_count = 0;
    g->history_size = g->history_next = 0;
    g->friendly_chain_node = -1;
    g->friendly_chain_start_count = 0;
    g->sp_actors_grounded = 0;
    g->sp_last_weapon_trace[0] = 0;
    g->sp_mission_fail_ms = 0;
    g->sp_next_map_ms = 0;
    g->sp_next_map[0] = '\0';
    g->diag_frames = 0;
    g->diag_dumped = 0;
    g->diag_times_parsed = 0;
    g->diag_times_count = 0;
    g->diag_times_next = 0;
    memset(g->diag_noops, 0, sizeof(g->diag_noops));
    g->diag_noop_count = 0;
    g->diag_noop_total = 0;
    memset(&g->diag_prev, 0, sizeof(g->diag_prev));
    if (g->imp && g->imp->cvar_set) g->imp->cvar_set(g->eng, "ui_flash_text", "");
    for(id=0;id<COD_CLIENTS;id++){g->client_announcement_id[id]=-1;g->client_announcement_end[id]=0;}
}
static void sg_init(hxServerGame* self, hxSGEngine* eng, hxSGImports* imp, const char* map_name, int restart) {
    CodGame* g = (CodGame*)self;
    char path[160],map_path[160],gametype_path[160];
    const char* gt;
    const char* requested=imp && imp->cvar_string?imp->cvar_string(eng,"g_gsc_runtime"):"";
    const int linked=requested && native_name(requested,"linked");
    const int invalid=requested && requested[0] && !linked && !native_name(requested,"legacy");
    int map_ok=0,gametype_ok=0;
    (void)restart;
    scene_reset(g);
    gt=imp && imp->cvar_string?imp->cvar_string(eng,"g_gametype"):"";
    if(!gt || !gt[0])gt="dm";
    if(!restart || !g->preserving || linked!=g->linked_mode ||
       (linked && (strcmp(g->map,map_name?map_name:"") || strcmp(g->gametype,gt)))){
        gsc_runtime_destroy(g->runtime);g->runtime=NULL;g->linked_prepared=g->linked_callback=0;memset(g->reconnecting,0,sizeof(g->reconnecting));
    }
    g->linked_mode=linked;g->script_failed=invalid;
    g->preserving=0;g->clock_started=0;g->radius_ignore_players=0;
    g->last_threads=g->last_errors=g->last_start=-1;
    g->eng = eng;
    g->imp = imp;
    memset(g->motions,0,sizeof(g->motions));
    memset(g->hud,0,sizeof(g->hud));memset(g->hud_used,0,sizeof(g->hud_used));memset(g->objectives,0,sizeof(g->objectives));g->scene_now=0;g->hud_next=0;g->announcement_id=-1;g->announcement_end=0;memset(g->fog_from,0,sizeof(g->fog_from));memset(g->fog_target,0,sizeof(g->fog_target));g->fog_start=g->fog_end=0;memset(g->effects,0,sizeof(g->effects));
    g->nweapons = 0;
    memset(g->status_icons,0,sizeof(g->status_icons));g->status_icon_count=0;memset(g->head_icons,0,sizeof(g->head_icons));g->head_icon_count=0;
    memset(g->players,0,sizeof(g->players));
    memset(g->connecting,0,sizeof(g->connecting));memset(g->begin_pending,0,sizeof(g->begin_pending));memset(g->response_count,0,sizeof(g->response_count));
    g->allies[0] = g->axis[0] = g->ambient[0] = '\0';
    snprintf(g->map, sizeof(g->map), "%s", map_name ? map_name : "");
    snprintf(g->gametype, sizeof(g->gametype), "dm");
    if (imp && imp->cvar_string) {
        gt = imp->cvar_string(eng, "g_gametype");
        if (gt && gt[0]) snprintf(g->gametype, sizeof(g->gametype), "%s", gt);
    }
    if (!g->map[0]) return;
    cod_footsteps_init(&g->footsteps,eng,imp);
    g->footsteps.on_sound=bot_movement_sound;g->footsteps.sound_context=&g->zbot;
    g->animations=cod_animation_init(g->animations,eng,imp);
    cod_animation_note_callback(g->animations,on_animation_note,g);
    triggers_init(g);
#ifdef COD_SINGLEPLAYER
    g->singleplayer = 1;
    g->sp_pending_load[0] = '\0';
    if (imp && imp->cvar_string) {
        const char* pend = imp->cvar_string(eng, "ui_sp_pending_load");
        if (pend && pend[0]) {
            snprintf(g->sp_pending_load, sizeof(g->sp_pending_load), "%s", pend);
            if (imp->cvar_set) imp->cvar_set(eng, "ui_sp_pending_load", "");
        }
    }
    if (imp && imp->cvar_set) imp->cvar_set(eng, "mapname", g->map);
    sp_loc_load(g);
#else
    g->singleplayer = 0;
#endif
    if (g->singleplayer) {
        snprintf(map_path, sizeof(map_path), "maps/%s.gsc", g->map);
        if(invalid)host_error(g,"GSC unknown g_gsc_runtime selector; expected legacy or linked");
        else if (linked) {
            map_ok = run_script(g, map_path);
            if(!map_ok)g->script_failed=1;
            if(!g->script_failed && !g->linked_prepared){
                char* init_src = NULL;
                size_t init_sz = 0;
                if (host_read(g, "animscripts/init.gsc", &init_src, &init_sz) && init_src && init_sz) {
                    if (!gsc_runtime_add_source(g->runtime, "animscripts/init.gsc", init_src, init_sz) ||
                        !gsc_runtime_require_entry(g->runtime, "animscripts/init.gsc", "main"))
                        g->script_failed = 1;
                    free(init_src);
                }
                {
                    static int ai_ids[8192];
                    char seen_ai[64][96];
                    int seen_n = 0, an = host_find(g, "", "", ai_ids, 8192), ai_i, ai_k;
                    for (ai_i = 0; ai_i < an && !g->script_failed; ++ai_i) {
                        const char* acls = host_key(g, ai_ids[ai_i], "classname");
                        char aipath[160];
                        int dup = 0;
                        char* asrc = NULL;
                        size_t asz = 0;
                        if (!acls || strncmp(acls, "actor_", 6) != 0) continue;
                        snprintf(aipath, sizeof(aipath), "aitype/%s.gsc", acls + 6);
                        for (ai_k = 0; ai_k < seen_n; ++ai_k) {
                            if (native_name(seen_ai[ai_k], aipath)) { dup = 1; break; }
                        }
                        if (dup) continue;
                        if (seen_n < 64) snprintf(seen_ai[seen_n++], sizeof(seen_ai[0]), "%s", aipath);
                        if (host_read(g, aipath, &asrc, &asz) && asrc && asz) {
                            if (!gsc_runtime_add_source(g->runtime, aipath, asrc, asz) ||
                                !gsc_runtime_require_entry(g->runtime, aipath, "precache") ||
                                !gsc_runtime_require_entry(g->runtime, aipath, "main"))
                                g->script_failed = 1;
                            free(asrc);
                        }
                    }
                }
                if(!gsc_runtime_require_entry(g->runtime,map_path,"main"))g->script_failed=1;
                if(!g->script_failed && !gsc_runtime_link(g->runtime))g->script_failed=1;
                if(!g->script_failed)g->linked_prepared=1;
            }
            if (!g->script_failed) {
                sp_actors_init(g);
                if(!gsc_runtime_start(g->runtime,map_path,NULL,0,"main",-1))g->script_failed=1;
            }
        } else {
            ensure_gsc_runtime(g);
            sp_actors_init(g);
            map_ok = run_script(g, map_path);
        }
    } else {
        snprintf(map_path, sizeof(map_path), "maps/mp/%s.gsc", g->map);
        snprintf(gametype_path, sizeof(gametype_path), "maps/mp/gametypes/%s.gsc", g->gametype);
        if(invalid)host_error(g,"GSC unknown g_gsc_runtime selector; expected legacy or linked");
        else {map_ok=run_script(g,map_path);gametype_ok=run_script(g,gametype_path);}
        if(linked){
            if(!gametype_ok)g->script_failed=1;
            if(!g->script_failed && !g->linked_prepared){
                char* text=NULL;size_t size=0;
                if(host_read(g,"maps/mp/gametypes/_callbacksetup.gsc",&text,&size)){
                    g->linked_callback=1;
                    if(!gsc_runtime_add_source(g->runtime,"maps/mp/gametypes/_callbacksetup.gsc",text,size))g->script_failed=1;
                    free(text);
                }
                if(map_ok && !gsc_runtime_require_entry(g->runtime,map_path,"main"))g->script_failed=1;
                if(!gsc_runtime_require_entry(g->runtime,gametype_path,"main"))g->script_failed=1;
                if(g->linked_callback && !gsc_runtime_require_entry(g->runtime,"maps/mp/gametypes/_callbacksetup.gsc","CodeCallback_StartGameType"))g->script_failed=1;
                if(!g->script_failed && !gsc_runtime_link(g->runtime))g->script_failed=1;
                if(!g->script_failed)g->linked_prepared=1;
            }
            if(!g->script_failed){
                if(map_ok && !gsc_runtime_start(g->runtime,map_path,NULL,0,"main",-1))g->script_failed=1;
                if(!gsc_runtime_start(g->runtime,gametype_path,NULL,0,"main",-1))g->script_failed=1;
                if(g->linked_callback && !gsc_runtime_start_gametype(g->runtime))g->script_failed=1;
            }
        }else if(!invalid)gsc_runtime_start_gametype(g->runtime);
    }
    if(imp && imp->api_version>=12 && imp->sound_alias_exists)gsc_runtime_precache_dependencies(g->runtime);
    {
        int pass;
        for(pass=0;pass<32;pass++){
            int used=gsc_runtime_tick(g->runtime,0,200000);
            if(!gsc_runtime_loading_pending(g->runtime) || !used)break;
        }
        if(gsc_runtime_loading_pending(g->runtime))host_error(g,"GSC loading barrier has unfinished runnable/startup work");
    }
    if(imp && imp->cvar_set) {
        char value[32];
        g->last_threads=gsc_runtime_threads(g->runtime);g->last_errors=gsc_runtime_errors(g->runtime);
        if(g->script_failed && !g->last_errors)g->last_errors=1;
        imp->cvar_set(eng,"g_gsc_runtime_active",g->script_failed?"failed":linked?"linked":"legacy");
        imp->cvar_set(eng,"g_gsc_linked",linked && g->linked_prepared && !g->script_failed?"1":"0");
        snprintf(value,sizeof(value),"%d",g->last_threads);imp->cvar_set(eng,"g_gsc_threads",value);
        snprintf(value,sizeof(value),"%d",g->last_errors);imp->cvar_set(eng,"g_gsc_errors",value);
        imp->cvar_set(eng,"g_gsc_start_callback",gsc_runtime_level_function(g->runtime,"callbackStartGameType"));
        g->last_start=gsc_runtime_start_dispatched(g->runtime);
        snprintf(value,sizeof(value),"%d",g->last_start);imp->cvar_set(eng,"g_gsc_start_dispatched",value);
        if (g->singleplayer && imp->print) {
            int oi, on = 0;
            char msg[256], mstat[128];
            for (oi = 0; oi < 16; ++oi) if (g->objectives[oi].active) ++on;
            gsc_runtime_main_status(g->runtime, mstat, sizeof(mstat));
            snprintf(msg, sizeof(msg), "GSC SP init: threads=%d errors=%d objectives=%d main=[%s]",
                     g->last_threads, g->last_errors, on, mstat);
            imp->print(eng, msg);
        }
    }
    turret_init(g);
    placed_weapons(g,1);
    if (g->singleplayer) {
        static const char* sp_core[] = {
            "m1garand","m1carbine","thompson","bar","springfield","colt","fraggrenade",
            "kar98k","mp40","mp44","luger","stielhandgranate",
            "enfield","sten","bren","mosin_nagant","ppsh",NULL
        };
        const char* nation = g->allies[0] ? g->allies : "american";
        int wi;
        on_precache(g, GSC_PC_MODEL, "xmodel/health_medium");
        on_precache(g, GSC_PC_MODEL, "xmodel/health_small");
        on_precache(g, GSC_PC_MODEL, "xmodel/health_large");
        on_precache(g, GSC_PC_SHADER, "gfx/hud/objective.dds");
        on_precache(g, GSC_PC_SHADER, "gfx/hud/hud@objective_friendly.dds");
        on_precache(g, GSC_PC_SHADER, "gfx/hud/friendlyfire.dds");
        on_precache(g, GSC_PC_SHADER, "gfx/effects/muzflash2");
        on_precache(g, GSC_PC_SHADER, "gfx/hud/stopwatch.tga");
        on_precache(g, GSC_PC_SHADER, "gfx/hud/stopwatchneedle.dds");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/unarmed_standidle_officer.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/unarmed_run_officer.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/crouch_alert_A_idle.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/crouchrun_loop_forward_1.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/prone_aim_idle.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/prone_crawl.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/standMG42gunner_aim_forward_15down.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/standMG42gunner_fire_forward_15down.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/jump_over_low_wall.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/ladder_climbup.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/ladder_climbdown.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/death_stand_dropinplace.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/stand_aim_straight.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/crouch_aim_straight.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/stand_aim_straight_loop1.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/stand_shoot_auto_straight.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/prone_shoot_auto_straight.hxa");
        on_precache(g, HX_PRECACHE_ANIMATION, "cod/animations/crouch_shoot_auto_straight.hxa");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_kAr98");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_MP40");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_fg42");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_mp44");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_M1Garand");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_M1Carbine");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_bar");
        on_precache(g, GSC_PC_MODEL, "xmodel/weapon_springfield");
        for (wi = 0; sp_core[wi]; ++wi) {
            on_precache(g, GSC_PC_WEAPON, sp_core[wi]);
            precache_view_weapon(g, sp_core[wi], nation);
        }
    } else {
        precache_nation(g, g->allies[0] ? g->allies : "american");
        precache_nation(g, g->axis[0] ? g->axis : "german");
    }
    if (imp && imp->cvar_set) {
        const char* layout=imp->cvar_string?imp->cvar_string(eng,"scr_layoutimage"):NULL;
        if (!layout || !layout[0]) {
            snprintf(path,sizeof(path),"levelshots/layouts/hud@layout_%s.dds",g->map);
            imp->cvar_set(eng,"scr_layoutimage",path);
        }
        if (g->ambient[0]) {
            imp->cvar_set(eng, "g_ambient", g->ambient);
        }
        imp->cvar_set(eng, "g_weather_active", "1");
        imp->cvar_set(eng, "g_allies", g->allies);
        imp->cvar_set(eng, "g_axis", g->axis);
        imp->cvar_set(eng,"ui_scoreboard_teamplay",strcmp(g->gametype,"dm")?"1":"0");
        imp->cvar_set(eng,"vote_gametypes","dm tdm sd re bel hq");
        imp->cvar_set(eng,"vote_error_invalid","GAME_INVALIDVOTESTRING");
        {const char* labels[][2]={{"passed","GAME_VOTEPASSED"},{"failed","GAME_VOTEFAILED"},{"yes","MENU_VOTE_YES"},{"no","MENU_VOTE_NO"},{"map","GAME_VOTE_MAP"},{"map_restart","GAME_VOTE_MAPRESTART"},{"map_rotate","GAME_VOTE_NEXTMAP"},{"typemap","GAME_VOTE_GAMETYPE"},{"g_gametype","GAME_VOTE_GAMETYPE"},{"clientkick","GAME_VOTE_KICK"},{"kick","GAME_VOTE_KICK"},{"friendlyfire","PATCH_1_5_VOTE_FRIENDLYFIRE"},{"killcam","PATCH_1_5_VOTE_KILLCAM"},{"drawfriend","PATCH_1_5_VOTE_DRAWFRIEND"}};unsigned k;
         for(k=0;k<sizeof(labels)/sizeof(labels[0]);++k){char key[96];snprintf(key,sizeof(key),"vote_label_%s",labels[k][0]);imp->cvar_set(eng,key,labels[k][1]);}}

        imp->cvar_set(eng,"vote_cvar_friendlyfire","scr_friendlyfire");imp->cvar_set(eng,"vote_max_friendlyfire","3");
        imp->cvar_set(eng,"vote_cvar_killcam","scr_killcam");imp->cvar_set(eng,"vote_max_killcam","1");
        imp->cvar_set(eng,"vote_cvar_drawfriend","scr_drawfriend");imp->cvar_set(eng,"vote_max_drawfriend","1");
        imp->cvar_set(eng,"ui_scoreboard_sort_team_score","1");
        imp->cvar_set(eng,"ui_scoreboard_player_singular","CGAME_SB_PLAYER");
        imp->cvar_set(eng,"ui_scoreboard_player_plural","CGAME_SB_PLAYERS");
        const char* allies_label = !strcmp(g->allies,"british") ? "@MPSCRIPT_BRITISH" :
            !strcmp(g->allies,"russian") ? "@MPSCRIPT_RUSSIAN" : "@MPSCRIPT_AMERICAN";
        imp->cvar_set(eng,"ui_scoreboard_team_0_label",allies_label);
        imp->cvar_set(eng,"ui_scoreboard_team_1_label","@MPSCRIPT_GERMAN");
        imp->cvar_set(eng,"ui_scoreboard_team_-1_label","@CGAME_SPECTATORS");
        snprintf(path,sizeof(path),"gfx/hud/hud@mpflag_%s.dds",g->allies[0]?g->allies:"american");
        imp->cvar_set(eng,"ui_scoreboard_team_0_icon",path);
        imp->cvar_set(eng,"ui_scoreboard_team_1_icon","gfx/hud/hud@mpflag_german.tga");
        imp->cvar_set(eng,"ui_scoreboard_team_-1_icon","gfx/hud/hud@mpflag_spectator.dds");
        imp->cvar_set(eng,"ui_scoreboard_gametype",!strcmp(g->gametype,"sd")?"@SD_SEARCH_AND_DESTROY":!strcmp(g->gametype,"tdm")?"@TDM_TEAM_DEATHMATCH":!strcmp(g->gametype,"re")?"@RE_RETRIEVAL":!strcmp(g->gametype,"bel")?"@BEL_BEHIND_ENEMY_LINES":!strcmp(g->gametype,"hq")?"@HQ_HEADQUARTERS":"@DM_DEATHMATCH");
        imp->cvar_set(eng,"ui_spectator_next_text","CGAME_FOLLOWNEXTPLAYER\037{+attack}");
        imp->cvar_set(eng,"ui_spectator_previous_text","CGAME_FOLLOWPREVIOUSPLAYER\037{+ads}");
        imp->cvar_set(eng,"ui_spectator_stop_text","CGAME_FOLLOWSTOP\037{+activate}");

        /* The GSC connection callback owns the briefing and entry menus. */
        imp->cvar_set(eng, "ui_start_menu", "");
        snprintf(path, sizeof(path), "team_%sgerman", g->allies[0] ? g->allies : "american");
        imp->cvar_set(eng, "ui_menu_team", path);
        imp->cvar_set(eng, "ui_menu_session", path);
        imp->cvar_set(eng, "ui_menu_viewmap", "viewmap");
        imp->cvar_set(eng, "ui_menu_callvote", "callvote");
        snprintf(path, sizeof(path), "weapon_%s", g->allies[0] ? g->allies : "american");
        imp->cvar_set(eng, "ui_menu_weapon", path);
        imp->cvar_set(eng,"ui_voice_spatial","1");imp->cvar_set(eng,"ui_voice_teamtext","1");
        imp->cvar_set(eng, "ui_voice_prefix", g->allies[0] ? g->allies : "american");
        imp->cvar_set(eng, "ui_voice_allies", g->allies[0] ? g->allies : "american");
        imp->cvar_set(eng, "ui_voice_axis", g->axis[0] ? g->axis : "german");
        imp->cvar_set(eng, "ui_sound_alias_german_youre_crazy", "german_are_you_crazy");
        {
            static const char* weapons[] = { "kar98k", "mp40", "mp44", "kar98ksniper", "m1garand", "m1carbine", "thompson", "bar", "springfield", "enfield", "sten", "bren", "enfieldsniper", "mosinnagant", "svt40", "ppsh", "mosinnagantsniper", "panzerfaust", "fg42" };
            unsigned i;
            for (i = 0; i < sizeof(weapons)/sizeof(weapons[0]); ++i) {
                char key[96], value[32]; const char* configured;
                snprintf(key, sizeof(key), "scr_allow_%s", weapons[i]);
                configured = imp->cvar_string ? imp->cvar_string(eng, key) : NULL;
                snprintf(value, sizeof(value), "%s", configured && configured[0] ? configured : (strcmp(weapons[i], "fg42") == 0 ? "0" : "1"));
                snprintf(key, sizeof(key), "ui_allow_%s", weapons[i]);
                imp->cvar_set(eng, key, value);
            }
            const char* allow_vote = imp->cvar_string ? imp->cvar_string(eng, "g_allowVote") : NULL;
            char vote[32]; snprintf(vote, sizeof(vote), "%s", allow_vote && allow_vote[0] ? allow_vote : "1");
            imp->cvar_set(eng, "ui_allowvote", vote);
            {const char* names[]={"maprestart","maprotate","map","typemap","kick","tempbanuser","drawfriend","friendlyfire","killcam"};unsigned k;
             for(k=0;k<sizeof(names)/sizeof(names[0]);++k){char key[96],ui[96];const char* current;
                snprintf(key,sizeof(key),"g_allowVote%s",!strcmp(names[k],"typemap")?"gametype":names[k]);current=imp->cvar_string?imp->cvar_string(eng,key):NULL;
                snprintf(ui,sizeof(ui),"ui_allowvote%s",names[k]);imp->cvar_set(eng,ui,current && current[0]?current:"1");}}

        }
    }
    if (!g->singleplayer) {
        if(!restart || !g->zbot.initialized)zbot_init(&g->zbot, eng, imp, g, bot_client_command, g->map, g->gametype, g->allies, g->axis);
        else zbot_restart_round(&g->zbot);
        g->zbot.attacking_team=!strcmp(gsc_runtime_game_string(g->runtime,"attackers"),"axis")?1:0;
    }
}


static const char* player_nation(const CodGame* g,int team){return team==1?"german":g->allies[0]?g->allies:"american";}
static const char* default_primary(const char* nation){return !strcmp(nation,"german")?"mp40_mp":!strcmp(nation,"russian")?"mosin_nagant_mp":!strcmp(nation,"british")?"enfield_mp":"m1garand_mp";}
static int weapon_allowed(CodGame* g,int team,const char* name) {
    static const char* german[]={"kar98k_mp","mp40_mp","mp44_mp","kar98k_sniper_mp","panzerfaust_mp","fg42_mp",NULL};
    static const char* american[]={"m1garand_mp","m1carbine_mp","thompson_mp","bar_mp","springfield_mp",NULL};
    static const char* british[]={"enfield_mp","sten_mp","bren_mp","springfield_mp",NULL};
    static const char* russian[]={"mosin_nagant_mp","ppsh_mp","mosin_nagant_sniper_mp",NULL};
    const char* nation=player_nation(g,team);const char** names=!strcmp(nation,"german")?german:!strcmp(nation,"russian")?russian:!strcmp(nation,"british")?british:american;
    int i;if(team<0)return 0;
    for(i=0;names[i];i++)if(!strcmp(names[i],name)){
        char key[96],short_name[64];const char* allow;
        snprintf(short_name,sizeof(short_name),"%s",name);short_name[strlen(short_name)-3]=0;
        if(!strcmp(short_name,"kar98k_sniper"))strcpy(short_name,"kar98ksniper");
        if(!strcmp(short_name,"mosin_nagant"))strcpy(short_name,"mosinnagant");
        if(!strcmp(short_name,"mosin_nagant_sniper"))strcpy(short_name,"mosinnagantsniper");
        if(!strcmp(short_name,"springfield")&&!strcmp(nation,"british"))strcpy(short_name,"enfieldsniper");
        snprintf(key,sizeof(key),"scr_allow_%s",short_name);allow=g->imp&&g->imp->cvar_string?g->imp->cvar_string(g->eng,key):NULL;
        if(allow&&*allow)return atoi(allow)!=0;
        return strcmp(name,"fg42_mp")!=0;
    }
    return 0;
}
static void give_player_loadout(CodGame* g,int client) {
    const char *nation,*pistol,*grenade;int team;
    if(!g || !g->imp || client<0 || client>=COD_CLIENTS || g->players[client].team<0)return;
    team=g->players[client].team;nation=player_nation(g,team);
    pistol=team==1||!strcmp(nation,"russian")?"luger_mp":"colt_mp";
    grenade=team==1?"stielhandgranate_mp":!strcmp(nation,"russian")?"rgd-33russianfrag_mp":!strcmp(nation,"british")?"mk1britishfrag_mp":"fraggrenade_mp";
    if(g->imp->player_take_weapons)g->imp->player_take_weapons(g->eng,client);
    if(g->imp->player_give_weapon){g->imp->player_give_weapon(g->eng,client,pistol);g->imp->player_give_weapon(g->eng,client,g->players[client].weapon);g->imp->player_give_weapon(g->eng,client,grenade);}
}
static void sync_player_script(CodGame* g,int client) {
    GscArgument value;const char* team=g->players[client].team<0?"spectator":g->players[client].team==1?"axis":"allies";
    memset(&value,0,sizeof(value));value.kind=3;value.text=team;
    gsc_runtime_set_entity_value(g->runtime,-3-client,"sessionteam",NULL,&value);
    gsc_runtime_set_entity_value(g->runtime,-3-client,"pers","team",&value);
    value.text=g->players[client].weapon;gsc_runtime_set_entity_value(g->runtime,-3-client,"pers","weapon",&value);
    value.text=g->players[client].team<0?"spectator":"playing";gsc_runtime_set_entity_value(g->runtime,-3-client,"sessionstate",NULL,&value);
}
static void apply_team(CodGame* g,int client,int team) {
    const char* nation;char menu[96];
    if(!g || !g->imp || client<0 || client>=COD_CLIENTS)return;
    turret_release(g,client);g->players[client].active=1;g->players[client].team=team;
    nation=player_nation(g,team);
    if(team<0)g->players[client].weapon[0]=0;
    else if(!weapon_allowed(g,team,g->players[client].weapon))snprintf(g->players[client].weapon,sizeof(g->players[client].weapon),"%s",default_primary(nation));
    if(team>=0 && !weapon_allowed(g,team,g->players[client].weapon)){
        static const char* choices[]={"m1garand_mp","m1carbine_mp","thompson_mp","bar_mp","springfield_mp","kar98k_mp","mp40_mp","mp44_mp","kar98k_sniper_mp","enfield_mp","sten_mp","bren_mp","mosin_nagant_mp","ppsh_mp","mosin_nagant_sniper_mp","panzerfaust_mp","fg42_mp"};unsigned i;
        g->players[client].weapon[0]=0;for(i=0;i<sizeof(choices)/sizeof(choices[0]);i++)if(weapon_allowed(g,team,choices[i])){snprintf(g->players[client].weapon,sizeof(g->players[client].weapon),"%s",choices[i]);break;}
    }

    if(client==0 && g->imp->cvar_set){
        g->imp->cvar_set(g->eng,"g_team",team<0?"spectator":team==1?"axis":"allies");
        snprintf(menu,sizeof(menu),"weapon_%s",nation);g->imp->cvar_set(g->eng,"ui_menu_weapon",menu);
        g->imp->cvar_set(g->eng,"ui_voice_prefix",nation);
    }
    if(g->imp->player_set_team)g->imp->player_set_team(g->eng,client,team);
    if(g->imp->player_state){
        hxSGPlayerState state={0};
        state.mask=HX_PLAYER_VIEW_VARIANT;
        state.view_variant=player_view_variant(g,team);
        g->imp->player_state(g->eng,client,&state,NULL);
    }
    if(team>=0)give_player_loadout(g,client);else if(g->imp->player_take_weapons)g->imp->player_take_weapons(g->eng,client);
    g->players[client].linked=0;g->trig_use_buttons[client]=0;sync_player_script(g,client);
}
static int auto_team(CodGame* g,int client){int allies=0,axis=0,i;for(i=0;i<COD_CLIENTS;i++)if(i!=client&&g->players[i].active){allies+=g->players[i].team==0;axis+=g->players[i].team==1;}return allies<=axis?0:1;}


static int script_available(CodGame* g) {
    return g->runtime && g->imp && g->imp->api_version>=12 && g->imp->script_player_rules && g->imp->player_state && gsc_runtime_level_function(g->runtime,"callbackPlayerConnect")[0];
}
static int lifecycle_ready(CodGame* g) {return script_available(g) && gsc_runtime_start_complete(g->runtime);}
static void lifecycle_tick(CodGame* g) {gsc_runtime_tick(g->runtime,g->scene_now,20000);}
static int pump_player_event(CodGame* g,int client) {
    GscArgument event[2]={{0}};int i;
    if(!lifecycle_ready(g) || !g->players[client].active)return 0;
    if(g->connecting[client]){
        g->connecting[client]=0;gsc_runtime_call_level(g->runtime,"callbackPlayerConnect",-3-client,NULL,0);return 1;
    }
    if(g->begin_pending[client] && gsc_runtime_is_waiting(g->runtime,-3-client,"begin")){
        g->begin_pending[client]=0;gsc_runtime_notify(g->runtime,-3-client,"begin",NULL,0);return 1;
    }
    while(g->response_count[client] && g->responses[client][0].deadline<g->scene_now){
        for(i=1;i<g->response_count[client];i++)g->responses[client][i-1]=g->responses[client][i];g->response_count[client]--;
    }
    if(!g->response_count[client] || !gsc_runtime_is_waiting(g->runtime,-3-client,"menuresponse"))return 0;
    event[0].kind=event[1].kind=3;event[0].text=g->responses[client][0].menu;event[1].text=g->responses[client][0].response;
    /* Retail emits close from both the briefing action and its onClose. A
     * delayed duplicate must not put an already joined player back in the menu. */
    if(g->responses[client][0].kind==0 && !strcmp(event[1].text,"close") &&
       !strcmp(event[0].text,gsc_runtime_game_string(g->runtime,"menu_serverinfo"))) {
        GscArgument skipped={0};
        if(gsc_runtime_get_entity_value(g->runtime,-3-client,"pers","skipserverinfo",&skipped) &&
           skipped.kind==1 && skipped.integer) {
            for(i=1;i<g->response_count[client];i++)g->responses[client][i-1]=g->responses[client][i];
            g->response_count[client]--;
            return 0;
        }
    }
    if(g->responses[client][0].kind==1)event[0].text=gsc_runtime_game_string(g->runtime,"menu_team");
    if(g->responses[client][0].kind==2)event[0].text=g->players[client].current_menu;
    gsc_runtime_notify(g->runtime,-3-client,"menuresponse",event,2);
    for(i=1;i<g->response_count[client];i++)g->responses[client][i-1]=g->responses[client][i];g->response_count[client]--;return 1;
}
static int queue_player_event(CodGame* g,int client,int kind,const char* menu,const char* response){
    int slot=g->response_count[client];if(slot>=8){host_error(g,"GSC client response queue full");return 1;}
    g->responses[client][slot].kind=kind;g->responses[client][slot].deadline=g->scene_now+2000;
    snprintf(g->responses[client][slot].menu,128,"%s",menu);snprintf(g->responses[client][slot].response,128,"%s",response);
    g->response_count[client]++;if(pump_player_event(g,client))lifecycle_tick(g);return 1;
}
static int sg_damage(hxServerGame* self,int victim,int attacker,int damage) {
    CodGame* g=(CodGame*)self;GscArgument args[9]={{0}};
    if(!lifecycle_ready(g))return 0;
    if(attacker>=0){args[0].kind=args[1].kind=4;args[0].integer=args[1].integer=-3-attacker;}
    args[2].kind=1;args[2].integer=damage;args[3].kind=1;
    args[4].kind=3;args[4].text="MOD_UNKNOWN";
    args[5].kind=3;args[5].text=g->imp->player_weapon_name && attacker>=0?g->imp->player_weapon_name(g->eng,attacker,-1):"none";
    args[8].kind=3;args[8].text="none";
    return gsc_runtime_call_level(g->runtime,"callbackPlayerDamage",-3-victim,args,9);
}
static const char* damage_means(const hxSGDamage* d) {
    static const char* means[]={"MOD_UNKNOWN","MOD_RIFLE_BULLET","MOD_PROJECTILE","MOD_PROJECTILE_SPLASH","MOD_GRENADE_SPLASH","MOD_FALLING","MOD_TRIGGER_HURT","MOD_MELEE"};
    if(d->means && *d->means)return d->means;
    if(d->cause==1 && d->weapon_class){
        if(native_name(d->weapon_class,"pistol"))return "MOD_PISTOL_BULLET";
        if(native_name(d->weapon_class,"smg"))return "MOD_SMG_BULLET";
        if(native_name(d->weapon_class,"mg"))return "MOD_MG_BULLET";
    }
    if(d->cause==3 && (!d->weapon || !strcmp(d->weapon,"none")))return "MOD_EXPLOSIVE";
    return means[d->cause>=0 && d->cause<8?d->cause:0];
}
static const char* damage_location(const hxSGDamage* d){
    static const char* hit[]={"none","head","torso_upper","right_hand","right_leg_upper"};
    return d->hit_location && *d->hit_location?d->hit_location:hit[d->hit_group>=0 && d->hit_group<5?d->hit_group:0];
}
static void unlink_dead_player(CodGame* g, int client) {
    turret_release(g, client);
    if (!g->players[client].linked) return;
    release_player_tag(g, client);
    if (g->imp->api_version >= 11 && g->imp->player_script_control)
        g->imp->player_script_control(g->eng, client, 0, -1);
    g->players[client].linked = 0;
    g->players[client].link_entity = -1;
}

static void sg_killed_detail(hxServerGame* self,const hxSGDamage* d){
    CodGame* g=(CodGame*)self;GscArgument args[7]={{0}};int i;
    if(!d || !lifecycle_ready(g) || d->victim<0 || d->victim>=COD_CLIENTS)return;
    unlink_dead_player(g,d->victim);
    if(g->imp && g->imp->level_time_ms)cod_animation_frame(g->animations,d->victim,g->imp->level_time_ms(g->eng),0);
    if(d->inflictor!=-1){args[0].kind=4;args[0].integer=d->inflictor;}
    if(d->attacker>=0){args[1].kind=4;args[1].integer=-3-d->attacker;}
    args[2].kind=1;args[2].integer=d->amount;args[3].kind=3;args[3].text=damage_means(d);
    args[4].kind=3;args[4].text=d->weapon?d->weapon:"none";
    if(d->has_direction){args[5].kind=5;for(i=0;i<3;i++)args[5].vector[i]=d->direction[i];}
    args[6].kind=3;args[6].text=damage_location(d);
    gsc_runtime_call_level(g->runtime,"callbackPlayerKilled",-3-d->victim,args,7);
    /* Stock DM/TDM own their bounded health queues in GSC. Round-based
     * SD/RE omit that drop, so provide the requested death pickup there. */
    if((!strcmp(g->gametype,"sd") || !strcmp(g->gametype,"re")) && g->imp->api_version>=12 && g->imp->player_drop_item)g->imp->player_drop_item(g->eng,d->victim,NULL);
}

static int sg_damage_detail(hxServerGame* self,const hxSGDamage* d) {
    CodGame* g=(CodGame*)self;GscArgument args[9]={{0}};int i;
    static const char* means[]={"MOD_UNKNOWN","MOD_RIFLE_BULLET","MOD_PROJECTILE","MOD_PROJECTILE_SPLASH","MOD_GRENADE_SPLASH","MOD_FALLING","MOD_TRIGGER_HURT","MOD_MELEE"};
    static const char* hit[]={"none","head","torso_upper","right_hand","right_leg_upper"};
    if(!d || d->victim<0 || d->victim>=COD_CLIENTS || !lifecycle_ready(g))return 0;
    if(d->inflictor!=-1){args[0].kind=4;args[0].integer=d->inflictor;}
    if(d->attacker>=0){args[1].kind=4;args[1].integer=-3-d->attacker;}
    args[2].kind=1;args[2].integer=d->amount;args[3].kind=1;args[3].integer=d->flags;
    args[4].kind=3;args[4].text=damage_means(d);
    args[5].kind=3;args[5].text=d->weapon?d->weapon:"none";
    if(d->has_point){args[6].kind=5;for(i=0;i<3;i++)args[6].vector[i]=d->point[i];}
    if(d->has_direction){args[7].kind=5;for(i=0;i<3;i++)args[7].vector[i]=d->direction[i];}
    args[8].kind=3;args[8].text=damage_location(d);
    return gsc_runtime_call_level(g->runtime,"callbackPlayerDamage",-3-d->victim,args,9);
}

static void sg_killed(hxServerGame* self,int victim,int attacker,int damage) {
    CodGame* g=(CodGame*)self;GscArgument args[7]={{0}};
    if(!lifecycle_ready(g) || victim<0 || victim>=COD_CLIENTS)return;
    unlink_dead_player(g,victim);
    if(attacker>=0){args[0].kind=args[1].kind=4;args[0].integer=args[1].integer=-3-attacker;}
    args[2].kind=1;args[2].integer=damage;args[3].kind=3;args[3].text=attacker==victim?"MOD_SUICIDE":"MOD_UNKNOWN";
    args[4].kind=3;args[4].text=g->imp->player_weapon_name && attacker>=0?g->imp->player_weapon_name(g->eng,attacker,-1):"none";
    args[6].kind=3;args[6].text="none";
    gsc_runtime_call_level(g->runtime,"callbackPlayerKilled",-3-victim,args,7);
    if((!strcmp(g->gametype,"sd") || !strcmp(g->gametype,"re")) && g->imp->api_version>=12 && g->imp->player_drop_item)g->imp->player_drop_item(g->eng,victim,NULL);
}

static int handle_cmd(CodGame* g,int client,const char* cmd) {
    char verb[32],arg[64],extra[2];
    if(!g || !cmd || client<0 || client>=COD_CLIENTS)return 0;
    if(sscanf(cmd,"%31s %63s",verb,arg)!=2)return 0;
    if(strcmp(verb,"menuresponse") && sscanf(cmd,"%31s %63s %1s",verb,arg,extra)!=2)return 0;
    if(!strcmp(verb,"vsay")){hxSGBotState source;if(g->imp->bot_state && g->imp->bot_state(g->eng,client,&source))zbot_hear_sound(&g->zbot,client,source.origin,900);zbot_voice_order(&g->zbot,client,arg);return 1;}
    if(!strcmp(verb,"botmenu") && zbot_is_bot(&g->zbot,client) && lifecycle_ready(g)){
        GscArgument value={0};ZBotAgent* bot=&g->zbot.bots[client];
        const char* menu=g->players[client].current_menu;const char* response=NULL;
        if(gsc_runtime_get_entity_value(g->runtime,-3-client,"pers","weapon",&value) && value.kind==3 && value.text && value.text[0])return 2;
        if(!gsc_runtime_is_waiting(g->runtime,-3-client,"menuresponse") || g->response_count[client])return 1;
        if(!strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_serverinfo")))response="close";
        else if(!strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_team")))response=!strcmp(g->gametype,"bel")?"axis":bot->desired_team==1?"axis":bot->desired_team==0?"allies":"autoassign";
        else if(menu[0] && (!strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_allies")) || !strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_axis")) || !strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_all")) || !strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_allies_only")) || !strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_axis_only")))){
            int team=!strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_axis")) || !strcmp(menu,gsc_runtime_game_string(g->runtime,"menu_weapon_axis_only"));
            const char* nation=player_nation(g,team);
            const char* weapon=zbot_weapon_for(nation,g->zbot.profiles[bot->profile_idx].pref_class);
            if(!weapon_allowed(g,team,weapon))weapon=default_primary(nation);
            if(!weapon_allowed(g,team,weapon))return 1;
            snprintf(bot->desired_weapon,sizeof(bot->desired_weapon),"%s",weapon);response=bot->desired_weapon;
        }
        if(response && menu[0])return queue_player_event(g,client,0,menu,response);
        return 1;
    }
    if(script_available(g)) {
        if(!strcmp(verb,"menuresponse")){
            char menu[128],response[128];if(sscanf(cmd,"%*s %127s %127s",menu,response)!=2)return 1;
            if(!strncmp(menu,"quick",5))return 0;
            return queue_player_event(g,client,0,menu,response);
        }
        if(!strcmp(verb,"team") || !strcmp(verb,"weapon"))return queue_player_event(g,client,!strcmp(verb,"team")?1:2,"",arg);
    }
    if(!strcmp(verb,"team")){
        if(!strcmp(arg,"axis")||!strcmp(arg,"german"))apply_team(g,client,1);
        else if(!strcmp(arg,"allies")||!strcmp(arg,player_nation(g,0)))apply_team(g,client,0);
        else if(!strcmp(arg,"autoassign"))apply_team(g,client,auto_team(g,client));
        else if(!strcmp(arg,"spectator"))apply_team(g,client,-1);
        return 1;
    }
    if(!strcmp(verb,"weapon")) {
        char name[64];size_t n=strlen(arg);snprintf(name,sizeof(name),"%s",arg);
        if(!strcmp(arg,"kar98ksniper"))strcpy(name,"kar98k_sniper");
        if(!strcmp(arg,"mosinnagant"))strcpy(name,"mosin_nagant");
        if(!strcmp(arg,"mosinnagantsniper"))strcpy(name,"mosin_nagant_sniper");
        if(!strcmp(arg,"enfieldsniper"))strcpy(name,"springfield");
        n=strlen(name);if(n<3||strcmp(name+n-3,"_mp")){if(n+3>=sizeof(name))return 1;strcat(name,"_mp");}
        if(weapon_allowed(g,g->players[client].team,name)){
            snprintf(g->players[client].weapon,sizeof(g->players[client].weapon),"%s",name);give_player_loadout(g,client);sync_player_script(g,client);
        }else if(g->imp && g->imp->print)g->imp->print(g->eng,"Weapon selection unavailable for this team.\n");
        return 1;
    }
    return 0;
}
static void sg_begin(hxServerGame* self,int client) {
    CodGame* g=(CodGame*)self;
    if(!g->imp || client<0 || client>=COD_CLIENTS || g->script_failed)return;
    if(g->singleplayer){
        if(client==0){
            hxSGPlayerState st={0};
            g->players[0].active=1;g->players[0].team=0;
            strcpy(g->players[0].sessionteam,"allies");
            if(g->imp->player_set_team)g->imp->player_set_team(g->eng,0,0);
            if(g->imp->api_version>=12 && g->imp->player_state){
                st.mask=HX_PLAYER_TEAM|HX_PLAYER_VIEW_VARIANT;
                st.team=0;st.view_variant=player_view_variant(g,0);
                g->imp->player_state(g->eng,0,&st,NULL);
            }
        }
        return;
    }
    if(script_available(g)){g->begin_pending[client]=1;if(pump_player_event(g,client))lifecycle_tick(g);}
    else apply_team(g,client,-1);
}

static int sg_drain_disconnects(hxServerGame* self,int max_virtual_ms) {
    CodGame* g=(CodGame*)self;int elapsed,i,pending=0;
    if(!g->runtime)return 0;
    if(max_virtual_ms<0)max_virtual_ms=0;if(max_virtual_ms>5000)max_virtual_ms=5000;
    for(elapsed=0;elapsed<=max_virtual_ms;elapsed+=10){
        pending=0;
        for(i=0;i<COD_CLIENTS*2;i++)if(g->retired_players[i] && gsc_runtime_entity_busy(g->runtime,g->retired_players[i]))pending++;
        if(!pending)break;
        gsc_runtime_tick(g->runtime,g->scene_now+elapsed,20000);
    }
    return pending;
}

static void sg_shutdown(hxServerGame* self, int restart) {
    CodGame* g=(CodGame*)self;
    int i;for(i=0;i<COD_CLIENTS;i++)turret_release(g,i);
    if(!restart){zbot_shutdown(&g->zbot);cod_animation_free(g->animations);g->animations=NULL;}
    if(g->imp && g->imp->api_version>=12 && g->imp->script_player_rules)g->imp->script_player_rules(g->eng,0);
    scene_reset(g);memset(g->retired_players,0,sizeof(g->retired_players));
    if(!g->singleplayer && restart && g->runtime && gsc_runtime_reset_map(g->runtime)){
        g->preserving=1;for(i=0;i<COD_CLIENTS;i++)g->reconnecting[i]=g->players[i].active;
    }else{gsc_runtime_destroy(g->runtime);g->runtime=NULL;g->preserving=0;memset(g->reconnecting,0,sizeof(g->reconnecting));}
    if(g->imp && g->imp->cvar_set){g->imp->cvar_set(g->eng,"g_gsc_threads","0");g->imp->cvar_set(g->eng,"g_gsc_errors","0");}
    if(g->imp && g->imp->cvar_set){g->imp->cvar_set(g->eng,"g_gsc_start_callback","");g->imp->cvar_set(g->eng,"g_gsc_start_dispatched","0");}
}
static int bot_script_integer(CodGame* g,int entity,const char* field,int* out){
    GscArgument value={0};if(!gsc_runtime_get_entity_value(g->runtime,entity,field,NULL,&value))return 0;
    if(value.kind==1){*out=value.integer;return 1;}return 0;
}
static int bot_script_position(CodGame* g,int entity,float* out){
    GscArgument value={0};int i;if(!gsc_runtime_get_entity_value(g->runtime,entity,"origin",NULL,&value) || value.kind!=5)return 0;
    for(i=0;i<3;++i)out[i]=(float)value.vector[i];return 1;
}
static int bot_script_entity(CodGame* g,int entity,const char* field,int* out){
    GscArgument value={0};if(!gsc_runtime_get_entity_value(g->runtime,entity,field,NULL,&value) || value.kind!=4 || value.integer<0)return 0;
    *out=value.integer;return 1;
}
static int bot_trigger_model(CodGame* g,int entity){const char* model=host_key(g,entity,"model");return model && model[0]=='*'?atoi(model+1):0;}
static void bot_objectives(CodGame* g){
    struct Objective {int id,owner,carrier;ZBotObjectiveTask pickup,goal;} objectives[32];
    int ids[32],count=0,n,i,client,hq=!strcmp(g->gametype,"hq"),re=!strcmp(g->gametype,"re");
    if(!g->runtime || !g->zbot.initialized || (!hq && !re))return;
    n=gsc_runtime_find_entities(g->runtime,"targetname",hq?"hqradio":"retrieval_objective",ids,32);
    if(re)g->zbot.attacking_team=native_name(gsc_runtime_game_string(g->runtime,"re_attackers"),"axis")?1:0;
    for(i=0;i<n && count<32;++i){
        struct Objective* objective=&objectives[count];int hidden=1,trigger,goal,num;
        GscArgument value={0};memset(objective,0,sizeof(*objective));objective->id=ids[i];objective->owner=objective->carrier=-1;
        if(hq){
            if(!bot_script_integer(g,ids[i],"hidden",&hidden) || hidden || !bot_script_position(g,ids[i],objective->pickup.origin))continue;
            if(gsc_runtime_get_entity_value(g->runtime,ids[i],"team",NULL,&value) && value.kind==3)
                objective->owner=native_name(value.text,"allies")?0:native_name(value.text,"axis")?1:-1;
            objective->pickup.kind=ZBOT_OBJECTIVE_HQ;objective->pickup.entity=ids[i];objective->pickup.radius=75;objective->pickup.origin[2]+=24;
            if(bot_script_integer(g,ids[i],"radius",&num) && num>0 && num<115)objective->pickup.radius=num*.65f;
        }else{
            if(!bot_script_entity(g,ids[i],"trigger",&trigger) || !bot_script_entity(g,ids[i],"goal",&goal) ||
               !bot_script_position(g,trigger,objective->pickup.origin) || !bot_script_position(g,goal,objective->goal.origin))continue;
            objective->pickup.kind=ZBOT_OBJECTIVE_RE_PICKUP;objective->pickup.entity=trigger;objective->pickup.radius=64;objective->pickup.origin[2]+=24;
            objective->goal.kind=ZBOT_OBJECTIVE_RE_DELIVER;objective->goal.entity=goal;objective->goal.model=bot_trigger_model(g,goal);objective->goal.radius=64;objective->goal.origin[2]+=24;
            if(bot_script_integer(g,ids[i],"objnum",&num))for(client=0;client<COD_CLIENTS;++client)if(g->players[client].active &&
                gsc_runtime_get_entity_index(g->runtime,-3-client,"hasobj",num,&value) && value.kind==4 && value.integer==ids[i]){objective->carrier=client;break;}
        }
        ++count;
    }
    for(client=0;client<COD_CLIENTS;++client)if(zbot_is_bot(&g->zbot,client)){
        hxSGBotState state;ZBotObjectiveTask task={0};float best=1e30f;
        if(!g->imp->bot_state || !g->imp->bot_state(g->eng,client,&state) || state.health<=0){zbot_set_objective(&g->zbot,client,NULL);continue;}
        for(i=0;i<count;++i){
            struct Objective* objective=&objectives[i];ZBotObjectiveTask candidate=objective->pickup;float score=0;int axis;
            if(hq){if(objective->owner==state.team){candidate.kind=ZBOT_OBJECTIVE_GUARD;score=-1e12f;}}
            else if(objective->carrier==client) {task=objective->goal;break;}
            else if(state.team!=g->zbot.attacking_team || objective->carrier>=0){candidate=objective->carrier>=0?objective->goal:objective->pickup;candidate.kind=ZBOT_OBJECTIVE_GUARD;}
            else score=-1e11f;
            for(axis=0;axis<3;++axis){float delta=state.origin[axis]-candidate.origin[axis];score+=delta*delta;}
            if(score<best){best=score;task=candidate;}
        }
        zbot_set_objective(&g->zbot,client,task.kind?&task:NULL);
    }
}
#include "sp_save.inc"

static void sg_frame(hxServerGame* self, int time_ms) {
    CodGame* g=(CodGame*)self;int i;
    if(time_ms>=g->placed_poll){placed_weapons(g,0);if(g->singleplayer)sp_sync_friendly_compass(g);g->placed_poll=time_ms+500;}
    for(i=0;i<COD_CLIENTS;i++)if(g->turrets.clients[i].mounted>=0) {
        hxSGPlayerView v;
        if(!g->imp || g->imp->api_version<6 || !g->imp->player_view || !g->imp->player_view(g->eng,i,&v) || v.health<=0 || !v.locked)turret_release(g,i);
    }
    if(g->imp && g->imp->cvar_set && g->last_hint!=g->hint_available){g->last_hint=g->hint_available;g->imp->cvar_set(g->eng,"ui_use_available",g->hint_available?"1":"0");g->imp->cvar_set(g->eng,"ui_turret_use_available",g->hint_available?"1":"0");}
    if(g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"ui_turret_use_text",g->turrets.clients[0].mounted>=0?"leave MG42":"use MG42");
    if(!g->clock_started){g->clock_origin=time_ms;g->clock_started=1;}
    g->scene_now=time_ms-g->clock_origin;
    if (g->singleplayer && g->sp_pending_load[0] && g->players[0].active) {
        sp_apply_pending_load(g);
    }
    if (g->sp_pending_music[0]) {
        sp_play_music(g, g->sp_pending_music);
        g->sp_pending_music[0] = 0;
    }
    for (i = 0; i < COD_CLIENTS; ++i)
        if (g->corpses[i].expires_ms && g->scene_now >= g->corpses[i].expires_ms)
            retire_corpse(g, &g->corpses[i]);
    if(g->announcement_id>=0 && g->announcement_end && g->scene_now>=g->announcement_end){
        if(g->imp->hud_update)g->imp->hud_update(g->eng,g->announcement_id,NULL);
        g->hud[g->announcement_id].active=0;g->announcement_end=0;
    }
    if(g->singleplayer && g->sp_subtitle_end && g->scene_now>=g->sp_subtitle_end){
        if(g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"ui_sp_subtitle","");
        g->sp_subtitle_end=0;
    }
    if(g->singleplayer && g->sp_mission_fail_ms && g->scene_now>=g->sp_mission_fail_ms){
        g->sp_mission_fail_ms=0;
        if(g->imp && g->imp->cvar_set)g->imp->cvar_set(g->eng,"ui_flash_text","");
        if(g->imp && g->imp->api_version>=12 && g->imp->request_restart)g->imp->request_restart(g->eng,0);
        return;
    }
    if(g->singleplayer && g->sp_next_map_ms && g->scene_now>=g->sp_next_map_ms){
        char next_map[64];
        snprintf(next_map,sizeof(next_map),"%s",g->sp_next_map);
        g->sp_next_map_ms=0;g->sp_next_map[0]='\0';
        if(next_map[0] && g->imp && g->imp->api_version>=12 && g->imp->request_map)
            g->imp->request_map(g->eng,next_map);
        return;
    }
    for(i=0;i<COD_CLIENTS;i++)if(g->client_announcement_id[i]>=0 && g->client_announcement_end[i] && g->scene_now>=g->client_announcement_end[i]){
        if(g->imp->hud_update)g->imp->hud_update(g->eng,g->client_announcement_id[i],NULL);
        g->hud[g->client_announcement_id[i]].active=0;g->client_announcement_end[i]=0;
    }
    if(g->fog_end>g->fog_start){fog_publish(g,g->scene_now);if(g->scene_now>=g->fog_end)g->fog_start=g->fog_end;}
    scene_motion_tick(g,g->scene_now);presentation_tick(g,g->scene_now);
    if (g->singleplayer && !g->sp_actors_grounded) {
        int ai;
        g->sp_actors_grounded = 1;
        for (ai = 0; ai < COD_MAX_ACTORS; ++ai) {
            int is_gunner = 0, ti;
            if (!g->actors[ai].active || g->actors[ai].scripted_anim ||
                sp_ent_link_find(g, g->actors[ai].entity)) continue;
            actor_drop_to_floor(g, g->actors[ai].entity);
            for (ti = 0; ti < 16; ++ti) {
                if (g->sp_turrets[ti].active && g->sp_turrets[ti].gunner == g->actors[ai].entity) {
                    is_gunner = 1;
                    break;
                }
            }
            {
                CodEntState* es = ent_state_find(g, g->actors[ai].entity);
                if (!es || !es->body_clip[0])
                    sp_set_actor_anim(g, g->actors[ai].entity,
                                      is_gunner ? "cod/animations/standMG42gunner_aim_forward_15down.hxa"
                                                : sp_actor_anim_for_state(g->actors[ai].stance, 0));
            }
        }
        sp_sync_friendly_compass(g);
    }
    if (g->singleplayer) vehicle_paths_tick(g, g->scene_now);
    if (g->singleplayer) sp_sync_ent_links(g);
    if (g->singleplayer) sp_roots_tick(g);
    if (g->singleplayer) sync_player_tag_links(g);
    if (g->singleplayer) sp_update_friendly_aim(g);
    if (g->singleplayer) sp_grenades_tick(g, g->scene_now);
    actors_and_notifies_tick(g,g->scene_now);
    triggers_frame(g);
    for(i=0;i<COD_CLIENTS;i++)pump_player_event(g,i);
    gsc_runtime_tick(g->runtime,time_ms-g->clock_origin,20000);
    g->diag_frames++;
    if (g->imp && g->imp->cvar_string && g->imp->print) {
        if (!g->diag_times_parsed) {
            const char* dt = g->imp->cvar_string(g->eng, "g_gsc_diag_dump_times");
            g->diag_times_parsed = 1;
            g->diag_times_count = 0;
            g->diag_times_next = 0;
            if (dt && dt[0]) {
                const char* p = dt;
                while (*p && g->diag_times_count < 16) {
                    char* end = NULL;
                    long v = strtol(p, &end, 10);
                    if (end == p) { ++p; continue; }
                    if (v >= 0) g->diag_times_ms[g->diag_times_count++] = (int)v;
                    p = end;
                    while (*p == ',' || *p == ' ' || *p == ';') ++p;
                }
            }
        }
        if (g->diag_times_next < g->diag_times_count &&
            g->scene_now >= g->diag_times_ms[g->diag_times_next]) {
            while (g->diag_times_next < g->diag_times_count &&
                   g->scene_now >= g->diag_times_ms[g->diag_times_next])
                g->diag_times_next++;
            sp_diag_dump(g, "all", INT_MIN);
        } else if (!g->diag_dumped) {
            const char* df = g->imp->cvar_string(g->eng, "g_gsc_diag_dump_frame");
            const char* dm = g->imp->cvar_string(g->eng, "g_gsc_diag_dump_ms");
            int dump_frame = (df && df[0]) ? atoi(df) : 0;
            int dump_ms = (dm && dm[0]) ? atoi(dm) : 0;
            if ((dump_frame > 0 && g->diag_frames >= dump_frame) ||
                (dump_ms > 0 && g->scene_now >= dump_ms)) {
                g->diag_dumped = 1;
                sp_diag_dump(g, "all", INT_MIN);
            }
        }
    }
    if (g->singleplayer && g->imp->player_weapon_name) {
        const char* weapon = g->imp->player_weapon_name(g->eng, 0, -1);
        if (weapon && strcmp(weapon, g->sp_last_weapon_trace)) {
            snprintf(g->sp_last_weapon_trace, sizeof(g->sp_last_weapon_trace), "%s", weapon);
            scene_trace(g, "held weapon", weapon, 0);
        }
    }
    if (g->singleplayer) sp_sync_ent_links(g);
    if (g->singleplayer) sp_roots_tick(g);
    if (g->singleplayer) sync_player_tag_links(g);
    for(i=0;i<COD_CLIENTS*2;i++)if(g->retired_players[i] && !gsc_runtime_entity_busy(g->runtime,g->retired_players[i])){
        int id;for(id=0;id<128;id++)if(g->hud[id].active && g->hud[id].retired_owner==g->retired_players[i]){
            gsc_runtime_forget_entity(g->runtime,COD_HUD_BASE+g->hud[id].handle);g->hud[id].active=0;
        }
        gsc_runtime_forget_entity(g->runtime,g->retired_players[i]);g->retired_players[i]=0;
    }
    for(i=0;i<COD_CLIENTS;i++)cod_animation_frame(g->animations,i,time_ms,g->turrets.clients[i].mounted>=0);
    if(g->imp && g->imp->cvar_set && g->imp->cvar_string){const char* names[]={"friendlyfire","killcam","drawfriend"};int n;
        for(n=0;n<3;++n){char source[64],dest[64];const char* current;snprintf(source,sizeof(source),"scr_%s",names[n]);snprintf(dest,sizeof(dest),"ui_%s",names[n]);current=g->imp->cvar_string(g->eng,source);g->imp->cvar_set(g->eng,dest,current && current[0]?current:"0");}}
    bot_objectives(g);
    zbot_run_frame(&g->zbot,time_ms);
    cod_footsteps_frame(&g->footsteps,g->eng,g->imp,time_ms);
    if(g->imp && g->imp->cvar_set) {
        char value[32];int threads=gsc_runtime_threads(g->runtime),errors=gsc_runtime_errors(g->runtime);
        if(g->script_failed && !errors)errors=1;
        if(threads!=g->last_threads){snprintf(value,sizeof(value),"%d",threads);g->imp->cvar_set(g->eng,"g_gsc_threads",value);g->last_threads=threads;}
        if(errors!=g->last_errors){snprintf(value,sizeof(value),"%d",errors);g->imp->cvar_set(g->eng,"g_gsc_errors",value);g->last_errors=errors;}
        if(gsc_runtime_start_dispatched(g->runtime)!=g->last_start) {
            g->last_start=gsc_runtime_start_dispatched(g->runtime);snprintf(value,sizeof(value),"%d",g->last_start);
            g->imp->cvar_set(g->eng,"g_gsc_start_dispatched",value);
            g->imp->cvar_set(g->eng,"g_gsc_start_callback",gsc_runtime_level_function(g->runtime,"callbackStartGameType"));
        }
    }
}
static int sg_connect(hxServerGame* self, int client, const char* info) {
    CodGame* g=(CodGame*)self;(void)info;
    if(client<0 || client>=COD_CLIENTS || g->script_failed)return 1;
    memset(&g->footsteps.clients[client],0,sizeof(g->footsteps.clients[client]));
    cod_animation_reset_client(g->animations,client);
    if(g->imp && g->imp->api_version>=17 && g->imp->entity_animation)g->imp->entity_animation(g->eng,-3-client,NULL);
    if(g->singleplayer){
        if(client==0){
            hxSGPlayerState st={0};
            const int linked = g->players[0].linked;
            const int link_entity = g->players[0].link_entity;
            memset(&g->players[0],0,sizeof(g->players[0]));
            /* The level main can link the first player before client_connect. */
            g->players[0].linked = linked;
            g->players[0].link_entity = link_entity;
            g->players[0].active=1;g->players[0].team=0;
            strcpy(g->players[0].sessionteam,"allies");
            if(g->imp && g->imp->api_version>=12 && g->imp->script_player_rules)
                g->imp->script_player_rules(g->eng,0);
            if(g->imp && g->imp->player_set_team)g->imp->player_set_team(g->eng,0,0);
            if(g->imp && g->imp->api_version>=12 && g->imp->player_state){
                st.mask=HX_PLAYER_TEAM|HX_PLAYER_VIEW_VARIANT;
                st.team=0;st.view_variant=player_view_variant(g,0);
                g->imp->player_state(g->eng,0,&st,NULL);
            }
            if(g->runtime){
                GscArgument player={0};player.kind=4;player.integer=-3;
                gsc_runtime_set_entity_value(g->runtime,-1,"player",NULL,&player);
            }
        }
        return 0;
    }
    if(script_available(g)) {
        if(!g->reconnecting[client])gsc_runtime_forget_entity(g->runtime,-3-client);
        g->reconnecting[client]=0;
        memset(&g->players[client],0,sizeof(g->players[client]));g->players[client].active=1;g->players[client].team=-1;
        strcpy(g->players[client].sessionteam,"spectator");
        g->imp->script_player_rules(g->eng,1);g->imp->player_set_team(g->eng,client,-1);
        {hxSGPlayerState initial={0};initial.mask=HX_PLAYER_STATE;initial.state=0;g->imp->player_state(g->eng,client,&initial,NULL);}
        if(g->imp->player_ui)g->imp->player_ui(g->eng,client,2,"scoreboard","");
        if(g->imp->player_take_weapons)g->imp->player_take_weapons(g->eng,client);
        g->response_count[client]=g->begin_pending[client]=0;g->connecting[client]=1;
        if(pump_player_event(g,client))lifecycle_tick(g);
    }
    return 0;
}
static void sg_disconnect(hxServerGame* self, int client) {
    CodGame* g=(CodGame*)self;turret_release(g,client);
    {int id;for(id=0;id<32;++id)if(g->objectives[id].active && g->objectives[id].player==client)g->objectives[id].player=-1;}
    if(client>=0 && client<COD_CLIENTS){
        release_player_tag(g, client);
        memset(&g->footsteps.clients[client],0,sizeof(g->footsteps.clients[client]));
    }
    zbot_client_disconnect(&g->zbot,client);
    cod_animation_reset_client(g->animations,client);
    if(g->imp && g->imp->api_version>=17 && g->imp->entity_animation)g->imp->entity_animation(g->eng,-3-client,NULL);
    if(lifecycle_ready(g) && client>=0 && client<COD_CLIENTS){
        int retired,slot,id;
        gsc_runtime_notify(g->runtime,-3-client,"disconnect",NULL,0);
        gsc_runtime_cancel_entity_threads(g->runtime,-3-client);
        gsc_runtime_call_level(g->runtime,"callbackPlayerDisconnect",-3-client,NULL,0);lifecycle_tick(g);
        retired=gsc_runtime_retire_entity(g->runtime,-3-client);
        for(slot=0;slot<COD_CLIENTS*2 && g->retired_players[slot];slot++);
        if(slot<COD_CLIENTS*2)g->retired_players[slot]=retired;
        else{host_error(g,"GSC pending disconnect limit");gsc_runtime_forget_entity(g->runtime,retired);}
        for(id=0;id<128;id++)if(g->hud[id].active && g->hud[id].value.client==client){
            g->hud[id].retired_owner=retired;if(g->imp->hud_update)g->imp->hud_update(g->eng,id,NULL);
        }
    }
    if(client>=0&&client<COD_CLIENTS){memset(&g->players[client],0,sizeof(g->players[client]));g->connecting[client]=g->begin_pending[client]=g->response_count[client]=0;}
}
static int sg_command(hxServerGame* self, int client, const char* cmd) {
    CodGame* g = (CodGame*)self;
    return handle_cmd(g, client, cmd);
}
static void sg_think(hxServerGame* self, int client, int msec, int f, int r, int u, int p, int y, int ro, int b,
                     int w) {
    (void)msec;(void)f;(void)r;(void)u;(void)ro;(void)w;
    if(client>=0 && client<COD_CLIENTS && ((CodGame*)self)->players[client].team>=0) {
        turret_think((CodGame*)self,client,b,p*.01f,y*.01f);
        trigger_use_think((CodGame*)self,client,b);
    }
}
static void sp_diag_record_noop(CodGame* g, const char* name, int entity, const char* reason) {
    int i;
    if (!g || !name || !name[0] || !reason || !reason[0]) return;
    g->diag_noop_total++;
    for (i = 0; i < g->diag_noop_count; ++i) {
        if (native_name(g->diag_noops[i].name, name) && !strcmp(g->diag_noops[i].reason, reason)) {
            g->diag_noops[i].count++;
            g->diag_noops[i].last_entity = entity;
            g->diag_noops[i].last_ms = g->scene_now;
            return;
        }
    }
    if (g->diag_noop_count < (int)(sizeof(g->diag_noops) / sizeof(g->diag_noops[0]))) {
        CodDiagNoop* n = &g->diag_noops[g->diag_noop_count++];
        size_t k;
        memset(n, 0, sizeof(*n));
        for (k = 0; name[k] && k + 1 < sizeof(n->name); ++k)
            n->name[k] = (char)tolower((unsigned char)name[k]);
        n->name[k] = '\0';
        snprintf(n->reason, sizeof(n->reason), "%s", reason);
        n->count = 1;
        n->last_entity = entity;
        n->last_ms = g->scene_now;
    }
}

static int sp_diag_count_notifies(const CodGame* g, int filter_ent) {
    int i, n = 0;
    if (!g || !g->pending_notifies) return 0;
    for (i = 0; i < g->pending_notify_cap; ++i) {
        if (!g->pending_notifies[i].active) continue;
        if (filter_ent == INT_MIN || g->pending_notifies[i].entity == filter_ent) ++n;
    }
    return n;
}

static void sp_diag_entity_tag(CodGame* g, int ent, char* buf, size_t cap) {
    if (ent == INT_MIN) { snprintf(buf, cap, "-"); return; }
    if (ent == -1) { snprintf(buf, cap, "level"); return; }
    if (ent == -2) { snprintf(buf, cap, "game"); return; }
    if (ent <= -3) { snprintf(buf, cap, "player#%d", -3 - ent); return; }
    {
        const char* cls = host_key(g, ent, "classname");
        const char* tn = host_key(g, ent, "targetname");
        if (tn && tn[0]) snprintf(buf, cap, "%d(%s/%s)", ent, cls && cls[0] ? cls : "?", tn);
        else if (cls && cls[0]) snprintf(buf, cap, "%d(%s)", ent, cls);
        else snprintf(buf, cap, "%d", ent);
    }
}

static int sp_diag_notify_matches_wait(const CodGame* g, const GscNotifyDiag* nd, const GscThreadDiag* d) {
    if (!g || !g->runtime || !nd || !d || d->state != 2) return GSC_NOTIFY_MATCH_NO;
    return gsc_runtime_notify_matches_wait(g->runtime, nd->seq, d->index, d->wait_id);
}

static const char* sp_diag_actor_state(CodGame* g, const CodActor* a, const float pos[3], float dist) {
    int stall_ms, prog_ms;
    if (!a) return "UNKNOWN";
    if (a->scripted_anim && g->scene_now < a->scripted_anim_end_ms) return "SCRIPTED_ANIM";
    if (sp_ent_link_find(g, a->entity) != NULL) return "LINKED";
    if (!a->has_goal) return "IDLE_INTENTIONAL";
    if (a->anim_mode >= SP_ANIM_NO_PHYSICS) return "BLOCKED_ANIM_MODE";
    if (dist >= 0.f && dist < 12.f) return "GOAL_WAITING";
    stall_ms = a->diag_pos_valid ? (g->scene_now - a->diag_last_move_ms) : 0;
    prog_ms = g->scene_now - a->diag_goal_progress_ms;
    if (stall_ms < 500 || prog_ms < 500) return "MOVING";
    if (g->imp && g->imp->trace && a->traverse_mode == 0) {
        float tgt[3] = { a->goal_pos[0], a->goal_pos[1], pos[2] };
        if (!sp_walk_clear(g, pos, tgt, a->stance)) {
            float wp[3];
            if (sp_route_step(g, pos, a->goal_pos, a->stance, wp)) return "NAV_BLOCKED";
            return "NO_ROUTE_FOUND";
        }
    }
    return "STALLED_GOAL";
}

static int sp_diag_state_is_abnormal(const char* st) {
    return !strcmp(st, "NAV_BLOCKED") || !strcmp(st, "NO_ROUTE_FOUND") || !strcmp(st, "STALLED_GOAL");
}

static void sp_diag_emit_delta(CodGame* g, const CodDiagSnapshot* cur) {
    const CodDiagSnapshot* prev = &g->diag_prev;
    int i, j, moved = 0, st_chg = 0, goal_chg = 0, goal_prog = 0, goal_regr = 0, wp_chg = 0;
    int w_new = 0, w_woken = 0, w_ended = 0, w_other = 0, w_pers = 0;
    int t_fired = 0, t_rej = 0;
    char line[512];
    if (!g || !prev->valid || !cur || !g->imp || !g->imp->print) return;
    for (i = 0; i < cur->actor_count; ++i) {
        const CodDiagActorSnap* ca = &cur->actors[i];
        for (j = 0; j < prev->actor_count; ++j) {
            const CodDiagActorSnap* pa = &prev->actors[j];
            if (pa->entity != ca->entity) continue;
            {
                float dx = ca->pos[0] - pa->pos[0], dy = ca->pos[1] - pa->pos[1], dz = ca->pos[2] - pa->pos[2];
                if (dx*dx + dy*dy + dz*dz > 0.25f) ++moved;
            }
            if (strcmp(ca->state, pa->state) != 0) ++st_chg;
            if (ca->has_goal != pa->has_goal || ca->goal_id != pa->goal_id ||
                ca->goal_node != pa->goal_node || ca->goal_entity != pa->goal_entity) {
                ++goal_chg;
            } else if (ca->has_goal && pa->has_goal) {
                if (ca->final_dist + 1.f < pa->final_dist) ++goal_prog;
                else if (ca->final_dist > pa->final_dist + 1.f) ++goal_regr;
                if (ca->has_waypoint != pa->has_waypoint) {
                    ++wp_chg;
                } else if (ca->has_waypoint) {
                    float wdx = ca->wp_pos[0] - pa->wp_pos[0], wdy = ca->wp_pos[1] - pa->wp_pos[1];
                    if (wdx*wdx + wdy*wdy > 1.f) ++wp_chg;
                }
            }
            break;
        }
    }
    for (i = 0; i < cur->wait_id_count; ++i) {
        int found = 0;
        for (j = 0; j < prev->wait_id_count; ++j)
            if (prev->wait_ids[j] == cur->wait_ids[i]) { found = 1; break; }
        if (found) ++w_pers;
        else ++w_new;
    }
    for (i = 0; i < prev->wait_id_count; ++i) {
        int found = 0;
        for (j = 0; j < cur->wait_id_count; ++j)
            if (cur->wait_ids[j] == prev->wait_ids[i]) { found = 1; break; }
        if (!found) {
            int outc = g->runtime ? gsc_runtime_wait_outcome(g->runtime, prev->wait_ids[i]) : GSC_WAIT_OUTCOME_NONE;
            if (outc == GSC_WAIT_OUTCOME_WOKEN) ++w_woken;
            else if (outc == GSC_WAIT_OUTCOME_ENDED) ++w_ended;
            else ++w_other;
        }
    }
    for (i = 0; i < cur->trigger_count; ++i) {
        for (j = 0; j < prev->trigger_count; ++j) {
            if (prev->triggers[j].entity != cur->triggers[i].entity) continue;
            if (cur->triggers[i].fires > prev->triggers[j].fires) t_fired += cur->triggers[i].fires - prev->triggers[j].fires;
            if (cur->triggers[i].rejects > prev->triggers[j].rejects) t_rej += cur->triggers[i].rejects - prev->triggers[j].rejects;
            break;
        }
    }
    snprintf(line, sizeof(line),
             "GSC_DIAG DELTA from=%dms to=%dms dt=%dms actors_moved=%d state_changed=%d goals_changed=%d goals_progressed=%d goals_regressed=%d waypoints_changed=%d waits_new=%d waits_woken=%d waits_ended=%d waits_other_gone=%d waits_persisted=%d triggers_fired=%d triggers_rejected=%d noops_delta=%d",
             prev->time_ms, cur->time_ms, cur->time_ms - prev->time_ms,
             moved, st_chg, goal_chg, goal_prog, goal_regr, wp_chg,
             w_new, w_woken, w_ended, w_other, w_pers, t_fired, t_rej,
             cur->noop_total - prev->noop_total);
    g->imp->print(g->eng, line);
}

static void sp_diag_dump(CodGame* g, const char* mode, int filter_ent) {
    int show_summary, show_actors, show_threads, show_events, show_missed, show_noops, show_triggers, show_delta;
    int total_threads = 0, fetched = 0, i;
    int run_cnt = 0, wait_t_cnt = 0, wait_ev_cnt = 0, stuck_cnt = 0;
    int actor_cnt = 0, goal_cnt = 0, stalled_cnt = 0, scripted_cnt = 0;
    int active_notifies = 0, total_unmatched_ev = 0;
    GscThreadDiag* tbuf = NULL;
    CodDiagSnapshot* snap = NULL;
    char line[512];
    if (!g || !g->imp || !g->imp->print) return;
    if (!mode || !mode[0]) mode = "summary";
    show_summary = !strcmp(mode, "summary") || !strcmp(mode, "all");
    show_actors = !strcmp(mode, "actors") || !strcmp(mode, "all");
    show_threads = !strcmp(mode, "threads") || !strcmp(mode, "all");
    show_events = !strcmp(mode, "events");
    show_missed = !strcmp(mode, "missed") || !strcmp(mode, "all");
    show_noops = !strcmp(mode, "noops") || !strcmp(mode, "all");
    show_triggers = !strcmp(mode, "triggers");
    show_delta = !strcmp(mode, "delta") || !strcmp(mode, "all");

    if (show_delta && filter_ent == INT_MIN) {
        snap = (CodDiagSnapshot*)calloc(1, sizeof(CodDiagSnapshot));
        if (snap) {
            snap->valid = 1;
            snap->time_ms = g->scene_now;
            snap->frame = g->diag_frames;
            snap->noop_total = g->diag_noop_total;
        }
    }

    if (g->runtime) {
        gsc_runtime_inspect_threads(g->runtime, filter_ent, NULL, 0, &total_threads);
        if (total_threads > 0) {
            tbuf = (GscThreadDiag*)calloc((size_t)total_threads, sizeof(GscThreadDiag));
            if (tbuf)
                fetched = gsc_runtime_inspect_threads(g->runtime, filter_ent, tbuf, total_threads, &total_threads);
        }
        for (i = 0; i < fetched; ++i) {
            if (tbuf[i].state == 0) ++run_cnt;
            else if (tbuf[i].state == 1) ++wait_t_cnt;
            else if (tbuf[i].state == 2) {
                ++wait_ev_cnt;
                if (tbuf[i].wait_age_ms >= 1000) ++stuck_cnt;
                if (snap && tbuf[i].wait_id && snap->wait_id_count < 512)
                    snap->wait_ids[snap->wait_id_count++] = tbuf[i].wait_id;
            }
        }
        if (snap) snap->thread_count = total_threads;
        gsc_runtime_inspect_notifies(g->runtime, filter_ent, 1, NULL, 0, &total_unmatched_ev);
    }
    active_notifies = sp_diag_count_notifies(g, filter_ent);
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        const CodActor* a = &g->actors[i];
        float pos[3] = {0, 0, 0}, dist = -1.f;
        const char* ast;
        if (!a->active || a->dead) continue;
        if (filter_ent != INT_MIN && a->entity != filter_ent) continue;
        ++actor_cnt;
        if (g->imp->entity_transform)
            g->imp->entity_transform(g->eng, a->entity, NULL, NULL, pos, NULL);
        if (a->has_goal) {
            float dx = a->goal_pos[0] - pos[0], dy = a->goal_pos[1] - pos[1];
            dist = sqrtf(dx*dx + dy*dy);
            ++goal_cnt;
        }
        ast = sp_diag_actor_state(g, a, pos, dist);
        if (sp_diag_state_is_abnormal(ast)) ++stalled_cnt;
        if (!strcmp(ast, "SCRIPTED_ANIM")) ++scripted_cnt;
        if (snap && snap->actor_count < COD_MAX_ACTORS) {
            CodDiagActorSnap* as = &snap->actors[snap->actor_count++];
            float fdist = dist;
            if (a->has_goal && a->has_final_goal) {
                float fdx = a->final_goal_pos[0] - pos[0], fdy = a->final_goal_pos[1] - pos[1];
                fdist = sqrtf(fdx*fdx + fdy*fdy);
            }
            as->entity = a->entity;
            as->has_goal = a->has_goal;
            as->goal_node = a->goal_node;
            as->goal_entity = a->goal_entity;
            as->goal_id = a->diag_goal_id;
            as->has_waypoint = a->route_waypoint;
            memcpy(as->pos, pos, sizeof(pos));
            memcpy(as->wp_pos, a->goal_pos, sizeof(as->wp_pos));
            as->final_dist = fdist;
            as->state = ast;
        }
    }
    if (snap) {
        for (i = 0; i < g->trigger_count && snap->trigger_count < 512; ++i) {
            CodDiagTrigSnap* ts = &snap->triggers[snap->trigger_count++];
            ts->entity = g->triggers[i].id;
            ts->fires = g->triggers[i].diag_fires;
            ts->rejects = g->triggers[i].diag_rejects;
        }
    }

    if (show_summary) {
        int es_active = 0, es_anim = 0, es_attach = 0, es_fake_ai = 0;
        for (i = 0; i < g->ent_state_cap; ++i) {
            const CodEntState* es = &g->ent_states[i];
            if (!es->active) continue;
            es_active++;
            if (es->body_clip[0] || es->face_clip[0]) es_anim++;
            if (es->attach_count > 0) es_attach++;
            if (es->fake_ai) es_fake_ai++;
        }
        snprintf(line, sizeof(line),
                 "GSC_DIAG SUMMARY t=%d frame=%d mode=%s threads=%d(run=%d,wait_t=%d,wait_ev=%d,stuck1s=%d) actors=%d(goal=%d,stalled=%d,scripted=%d) ent_states=%d(anim=%d,attach=%d,fake_ai=%d) notifies=%d/%d unmatched_ev=%d noops=%d(uniq=%d) triggers=%d errors=%d",
                 g->scene_now, g->diag_frames,
                 g->linked_mode ? "linked" : "legacy",
                 total_threads, run_cnt, wait_t_cnt, wait_ev_cnt, stuck_cnt,
                 actor_cnt, goal_cnt, stalled_cnt, scripted_cnt,
                 es_active, es_anim, es_attach, es_fake_ai,
                 active_notifies, g->pending_notify_cap,
                 total_unmatched_ev, g->diag_noop_total, g->diag_noop_count,
                 g->trigger_count,
                 g->runtime ? gsc_runtime_errors(g->runtime) : 0);
        g->imp->print(g->eng, line);
    }
    if (show_delta && snap && g->diag_prev.valid)
        sp_diag_emit_delta(g, snap);
    if (show_actors) {
        for (i = 0; i < COD_MAX_ACTORS; ++i) {
            CodActor* a = &g->actors[i];
            float pos[3] = {0, 0, 0}, dist = -1.f, delta_d = 0.f;
            int stall_ms, scr_rem, pnot, link_parent = -1;
            const CodEntLink* el;
            const char* tn;
            const char* hcls = (g->imp && g->imp->api_version >= 4 && g->imp->entity_key)
                                   ? g->imp->entity_key(g->eng, a->entity, "classname") : "";
            const char* scls = (g->imp && g->imp->api_version >= 4 && g->imp->entity_key)
                                   ? g->imp->entity_key(g->eng, a->entity, "source_classname") : "";
            const char* ast;
            if (!a->active || a->dead) continue;
            if (filter_ent != INT_MIN && a->entity != filter_ent) continue;
            if (g->imp->entity_transform)
                g->imp->entity_transform(g->eng, a->entity, NULL, NULL, pos, NULL);
            if (a->has_goal) {
                float dx = a->goal_pos[0] - pos[0], dy = a->goal_pos[1] - pos[1];
                dist = sqrtf(dx*dx + dy*dy);
                delta_d = dist - a->diag_goal_init_dist;
            }
            ast = sp_diag_actor_state(g, a, pos, dist);
            stall_ms = a->diag_pos_valid ? (g->scene_now - a->diag_last_move_ms) : 0;
            if (stall_ms < 0) stall_ms = 0;
            scr_rem = (a->scripted_anim && a->scripted_anim_end_ms > g->scene_now)
                          ? (a->scripted_anim_end_ms - g->scene_now) : 0;
            el = sp_ent_link_find(g, a->entity);
            if (el) link_parent = el->parent;
            pnot = sp_diag_count_notifies(g, a->entity);
            tn = host_key(g, a->entity, "targetname");
            {
                const CodEntState* es = ent_state_find(g, a->entity);
                snprintf(line, sizeof(line),
                         "GSC_DIAG ACTOR ent=%d cls=%s host_cls=%s src_cls=%s tn=%s team=%d state=%s pos=(%.1f,%.1f,%.1f) stance=%d goal=%d(node=%d,ent=%d,dist=%.1f,delta=%.1f) stall=%dms scripted=%d(rem=%d) mode=%d/trav=%d link=%d body=%s face=%s pnot=%d",
                         a->entity, a->classname[0] ? a->classname : "?",
                         (hcls && hcls[0]) ? hcls : "-", (scls && scls[0]) ? scls : "-",
                         (tn && tn[0]) ? tn : "-", a->team,
                         ast, pos[0], pos[1], pos[2], a->stance, a->has_goal, a->goal_node, a->goal_entity, dist, delta_d,
                         stall_ms, a->scripted_anim, scr_rem, a->anim_mode, a->traverse_mode, link_parent,
                         (es && es->body_clip[0]) ? es->body_clip : "-",
                         (es && es->face_clip[0]) ? es->face_clip : "-", pnot);
            }
            g->imp->print(g->eng, line);
        }
    }
    if (show_threads && tbuf) {
        int limit = (filter_ent == INT_MIN && fetched > 128) ? 128 : fetched;
        for (i = 0; i < limit; ++i) {
            const GscThreadDiag* d = &tbuf[i];
            char self_tag[96], ev_tag[96], wait_desc[192];
            const char* st = d->state == 0 ? "RUN" : d->state == 1 ? "WAIT_T" : "WAIT_EV";
            sp_diag_entity_tag(g, d->self_entity, self_tag, sizeof(self_tag));
            if (d->state == 1) {
                int rem = d->wait_until_ms - g->scene_now;
                snprintf(wait_desc, sizeof(wait_desc), "rem=%dms", rem > 0 ? rem : 0);
            } else if (d->state == 2) {
                sp_diag_entity_tag(g, d->event_entity, ev_tag, sizeof(ev_tag));
                if (d->wait_match[0])
                    snprintf(wait_desc, sizeof(wait_desc), "%s[match=%s]@%s(wid=%u)", d->wait_event, d->wait_match, ev_tag, d->wait_id);
                else
                    snprintf(wait_desc, sizeof(wait_desc), "%s@%s(wid=%u)", d->wait_event, ev_tag, d->wait_id);
            } else {
                snprintf(wait_desc, sizeof(wait_desc), "-");
            }
            snprintf(line, sizeof(line),
                     "GSC_DIAG THREAD tid=%d self=%s state=%s age=%dms wait=%s endon=[%s] loc=%s:%s:%d",
                     d->index, self_tag, st, d->wait_age_ms, wait_desc,
                     d->endon_events[0] ? d->endon_events : "-",
                     d->file, d->function, d->line);
            g->imp->print(g->eng, line);
        }
        if (total_threads > limit) {
            snprintf(line, sizeof(line),
                     "GSC_DIAG THREADS_TRUNCATED shown=%d total=%d (use 'gsc_diag threads <entity_id>' to filter)",
                     limit, total_threads);
            g->imp->print(g->eng, line);
        }
    }
    if ((show_events || show_missed) && g->runtime) {
        GscNotifyDiag nbuf[64];
        int ntotal = 0;
        int ncount = gsc_runtime_inspect_notifies(g->runtime, filter_ent, show_missed && !show_events,
                                                  nbuf, 64, &ntotal);
        int nlimit = (!strcmp(mode, "all") && ncount > 32) ? 32 : ncount;
        for (i = 0; i < nlimit; ++i) {
            const GscNotifyDiag* nd = &nbuf[i];
            char etag[96];
            const char* nkind = "DELIVERED";
            if (nd->woken == 0) {
                if (nd->mismatched > 0) nkind = "MISMATCHED_ARG";
                else if (nd->ended > 0) nkind = "ENDED_THREAD";
                else {
                    int k;
                    nkind = "NO_LISTENER";
                    if (tbuf) {
                        for (k = 0; k < fetched; ++k) {
                            int mr;
                            if (nd->seq > tbuf[k].wait_since_seq) continue;
                            mr = sp_diag_notify_matches_wait(g, nd, &tbuf[k]);
                            if (mr == GSC_NOTIFY_MATCH_YES) {
                                nkind = "TOO_EARLY";
                                break;
                            }
                            if (mr == GSC_NOTIFY_MATCH_UNKNOWN)
                                nkind = "TOO_EARLY_UNCERTAIN";
                        }
                    }
                }
            }
            sp_diag_entity_tag(g, nd->entity, etag, sizeof(etag));
            snprintf(line, sizeof(line),
                     "GSC_DIAG %s seq=%u t=%d ent=%s ev=%s%s%s%s kind=%s woken=%d ended=%d mismatch=%d",
                     show_events ? "NOTIFY" : "MISSED_NOTIFY",
                     nd->seq, nd->time_ms, etag, nd->event,
                     nd->arg0[0] ? "(" : "", nd->arg0, nd->arg0[0] ? ")" : "",
                     nkind, nd->woken, nd->ended, nd->mismatched);
            g->imp->print(g->eng, line);
        }
        if (show_missed && tbuf) {
            int printed = 0;
            for (i = 0; i < fetched && printed < 32; ++i) {
                const GscThreadDiag* d = &tbuf[i];
                char stag[96], etag[96];
                if (d->state != 2) continue;
                if (d->wait_mismatch_count > 0) {
                    sp_diag_entity_tag(g, d->self_entity, stag, sizeof(stag));
                    sp_diag_entity_tag(g, d->event_entity, etag, sizeof(etag));
                    snprintf(line, sizeof(line),
                             "GSC_DIAG UNSATISFIED_WAIT wid=%u tid=%d self=%s wait=%s[match=%s]@%s since=%dms age=%dms reason=MISMATCHED_ARG(got=%s,cnt=%d) loc=%s:%s:%d",
                             d->wait_id, d->index, stag, d->wait_event, d->wait_match, etag,
                             d->wait_since_ms, d->wait_age_ms,
                             d->wait_last_mismatch_arg[0] ? d->wait_last_mismatch_arg : "-",
                             d->wait_mismatch_count, d->file, d->function, d->line);
                    g->imp->print(g->eng, line);
                    printed++;
                } else {
                    int k, early_t = -1, early_uncertain_t = -1;
                    for (k = 0; k < ncount; ++k) {
                        int mr;
                        if (nbuf[k].woken != 0 || nbuf[k].ended != 0 || nbuf[k].mismatched != 0) continue;
                        if (nbuf[k].seq > d->wait_since_seq) continue;
                        mr = sp_diag_notify_matches_wait(g, &nbuf[k], d);
                        if (mr == GSC_NOTIFY_MATCH_YES) {
                            early_t = nbuf[k].time_ms;
                            break;
                        }
                        if (mr == GSC_NOTIFY_MATCH_UNKNOWN && early_uncertain_t < 0)
                            early_uncertain_t = nbuf[k].time_ms;
                    }
                    if (early_t >= 0 || early_uncertain_t >= 0) {
                        sp_diag_entity_tag(g, d->self_entity, stag, sizeof(stag));
                        sp_diag_entity_tag(g, d->event_entity, etag, sizeof(etag));
                        snprintf(line, sizeof(line),
                                 "GSC_DIAG UNSATISFIED_WAIT wid=%u tid=%d self=%s wait=%s@%s since=%dms age=%dms reason=%s(at=%dms) loc=%s:%s:%d",
                                 d->wait_id, d->index, stag, d->wait_event, etag,
                                 d->wait_since_ms, d->wait_age_ms,
                                 early_t >= 0 ? "TOO_EARLY_NOTIFY" : "TOO_EARLY_UNCERTAIN",
                                 early_t >= 0 ? early_t : early_uncertain_t,
                                 d->file, d->function, d->line);
                        g->imp->print(g->eng, line);
                        printed++;
                    }
                }
            }
        }
    }
    if (show_triggers) {
        int printed = 0;
        for (i = 0; i < g->trigger_count; ++i) {
            int tid = g->triggers[i].id;
            const char* cls;
            const char* tn;
            int sf;
            char act_tag[96];
            if (filter_ent != INT_MIN && tid != filter_ent) continue;
            cls = host_key(g, tid, "classname");
            tn = host_key(g, tid, "targetname");
            sf = atoi(host_key(g, tid, "spawnflags"));
            sp_diag_entity_tag(g, g->triggers[i].diag_fires > 0 ? g->triggers[i].diag_last_act : INT_MIN,
                               act_tag, sizeof(act_tag));
            snprintf(line, sizeof(line),
                     "GSC_DIAG TRIGGER ent=%d cls=%s tn=%s sf=%d fires=%d last_act=%s last_t=%d rejects=%d last_rej=%s",
                     tid, (cls && cls[0]) ? cls : "?", (tn && tn[0]) ? tn : "-",
                     sf, g->triggers[i].diag_fires, act_tag, g->triggers[i].diag_last_fire_ms,
                     g->triggers[i].diag_rejects,
                     g->triggers[i].diag_last_rej ? g->triggers[i].diag_last_rej : "NONE");
            g->imp->print(g->eng, line);
            if (++printed >= 128 && filter_ent == INT_MIN) break;
        }
    }
    if (show_noops) {
        for (i = 0; i < g->diag_noop_count; ++i) {
            const CodDiagNoop* n = &g->diag_noops[i];
            char etag[96];
            if (filter_ent != INT_MIN && n->last_entity != filter_ent) continue;
            sp_diag_entity_tag(g, n->last_entity, etag, sizeof(etag));
            snprintf(line, sizeof(line),
                     "GSC_DIAG NOOP native=%s reason=%s count=%d last_ent=%s last_t=%d",
                     n->name, n->reason, n->count, etag, n->last_ms);
            g->imp->print(g->eng, line);
        }
    }
    if (snap) {
        g->diag_prev = *snap;
        free(snap);
    }
    free(tbuf);
}

static int sp_diag_console_command(CodGame* g, const char* cmd) {
    char verb[32], sub[32];
    int filter_ent = INT_MIN, n;
    if (!g || !cmd) return 0;
    sub[0] = '\0';
    n = sscanf(cmd, "%31s %31s %d", verb, sub, &filter_ent);
    if (n < 1 || strcmp(verb, "gsc_diag") != 0) return 0;
    if (n == 1) { sp_diag_dump(g, "summary", INT_MIN); return 1; }
    if (n == 2 && (sub[0] == '-' || isdigit((unsigned char)sub[0]))) {
        sp_diag_dump(g, "all", atoi(sub));
        return 1;
    }
    sp_diag_dump(g, sub, n >= 3 ? filter_ent : INT_MIN);
    return 1;
}

static int sg_console(hxServerGame* self, const char* cmd) {
    CodGame* g = (CodGame*)self;
    if (sp_diag_console_command(g, cmd)) return 1;
    if (g->singleplayer && sp_save_console_command(g, cmd)) return 1;
    if (g->singleplayer && g->imp && g->imp->request_map) {
        if (!strcmp(cmd, "sp_nextlevel") && g->sp_next_map[0]) {
            g->imp->request_map(g->eng, g->sp_next_map);
            return 1;
        }
        if (!strcmp(cmd, "sp_restartlevel") && g->map[0]) {
            g->imp->request_map(g->eng, g->map);
            return 1;
        }
    }
    if(!strcmp(cmd,"bot_status") && g->imp && g->imp->print){
        int client;for(client=0;client<COD_CLIENTS;++client)if(zbot_is_bot(&g->zbot,client)){
            char message[512];GscArgument value={0};const char* weapon="";
            if(gsc_runtime_get_entity_value(g->runtime,-3-client,"pers","weapon",&value) && value.kind==3)weapon=value.text;
            snprintf(message,sizeof(message),"BOT_SCRIPT client=%d menu=%s pers_weapon=%s waiting=%d pending=%d joined=%d\n",client,g->players[client].current_menu,weapon?weapon:"",gsc_runtime_is_waiting(g->runtime,-3-client,"menuresponse"),g->response_count[client],g->zbot.bots[client].joined);
            g->imp->print(g->eng,message);
            {hxSGBotState state;ZBotAgent* b=&g->zbot.bots[client];memset(&state,0,sizeof(state));g->imp->bot_state(g->eng,client,&state);
            snprintf(message,sizeof(message),"BOT_OBJECTIVE client=%d kind=%d entity=%d model=%d anchor=%d pos=%g,%g,%g target=%g,%g,%g radius=%g\n",client,b->objective.kind,b->objective.entity,b->objective.model,b->objective_wp,state.origin[0],state.origin[1],state.origin[2],b->objective.origin[0],b->objective.origin[1],b->objective.origin[2],b->objective.radius);g->imp->print(g->eng,message);}
        }
    }
    if (zbot_console_command(&g->zbot, cmd)) return 1;
    return handle_cmd(g, 0, cmd);
}
static void sg_destroy(hxServerGame* self) {
    CodGame* g = (CodGame*)self;
    if (g) {
        sp_roots_reset(g);
        sp_pairs_free(&g->sp_loc, &g->sp_loc_count);
        sp_pairs_free(&g->sp_subs, &g->sp_sub_count);
        free(g->pending_notifies);
        g->pending_notifies = NULL;
        g->pending_notify_cap = 0;
        free(g->ent_states);
        g->ent_states = NULL;
        g->ent_state_cap = 0;
        zbot_shutdown(&g->zbot);
        cod_animation_free(g->animations);
        gsc_runtime_destroy(g->runtime);
        free(g);
    }
}


static void sg_world_impact(hxServerGame* self, const hxSGWorldImpact* impact) {
    CodGame* g = (CodGame*)self;
    int i;
    GscArgument actor;
    if (!g || !impact || !g->runtime || !g->imp || g->imp->api_version < 8 || !g->imp->trace_query) return;
    memset(&actor, 0, sizeof(actor));
    if (impact->attacker >= 0 && impact->attacker < COD_CLIENTS) {
        actor.kind = 4;
        actor.integer = -3 - impact->attacker;
    }
    if (impact->radius > 0.f) {
        /* Authoritative explosion/grenade blast against trigger_damage brush volumes. */
        float r = impact->radius;
        float mins[3] = {-r, -r, -r}, maxs[3] = {r, r, r}, zero[3] = {0, 0, 0};
        for (i = 0; i < g->trigger_count; ++i) {
            hxSGTrace hit, inside, wall;
            const char* linked;
            const char* center_s;
            float center[3];
            if (g->triggers[i].is_use != 3 || g->triggers[i].model <= 0) continue;
            linked = host_key(g, g->triggers[i].id, "linked");
            if (atoi(host_key(g, g->triggers[i].id, "_hx_deleted"))) { trigger_diag_reject(g, i, "DELETED"); continue; }
            if (linked && *linked && !atoi(linked)) { trigger_diag_reject(g, i, "UNLINKED"); continue; }
            memset(&hit, 0, sizeof(hit));
            if (!g->imp->trace_query(g->eng, impact->origin, impact->origin, mins, maxs, 4|1, -1024 - g->triggers[i].model, &hit))
                continue;
            if (!hit.startsolid && !hit.allsolid && hit.fraction >= 1.f) continue;
            /* Confirm the blast is inside the trigger or has unobstructed line-of-sight to its center. */
            memset(&inside, 0, sizeof(inside));
            g->imp->trace_query(g->eng, impact->origin, impact->origin, zero, zero, 4|1, -1024 - g->triggers[i].model, &inside);
            if (!inside.startsolid && !inside.allsolid) {
                center_s = host_key(g, g->triggers[i].id, "trigger_center");
                if (center_s && sscanf(center_s, "%f %f %f", &center[0], &center[1], &center[2]) == 3) {
                    memset(&wall, 0, sizeof(wall));
                    if (g->imp->trace_query(g->eng, impact->origin, center, zero, zero, 1, -1, &wall) &&
                        !wall.startsolid && wall.fraction < 0.98f) {
                        trigger_diag_reject(g, i, "OCCLUDED");
                        continue;
                    }
                }
            }
            trigger_diag_fire(g, i, actor.kind ? actor.integer : INT_MIN);
            gsc_runtime_notify(g->runtime, g->triggers[i].id, "trigger", actor.kind ? &actor : NULL, actor.kind ? 1 : 0);
            gsc_runtime_notify(g->runtime, g->triggers[i].id, "damage", actor.kind ? &actor : NULL, actor.kind ? 1 : 0);
        }
        /* SP blast damage against axis actors + friendly-fire check against allied actors. */
        if (g->singleplayer && impact->attacker == 0 && g->imp->entity_transform) {
            int ai;
            for (ai = 0; ai < COD_MAX_ACTORS; ++ai) {
                float apos[3] = {0, 0, 0};
                float dx, dy, dz;
                if (!g->actors[ai].active || g->actors[ai].dead) continue;
                if (!g->imp->entity_transform(g->eng, g->actors[ai].entity, NULL, NULL, apos, NULL)) continue;
                dx = impact->origin[0] - apos[0];
                dy = impact->origin[1] - apos[1];
                dz = impact->origin[2] - (apos[2] + 36.f);
                if (dx*dx + dy*dy + dz*dz > r*r) continue;
                if (g->actors[ai].team == 2) {
                    sp_actor_damage(g, &g->actors[ai], impact->amount > 0 ? impact->amount : 100);
                } else if (!g->sp_mission_fail_ms && g->actors[ai].team == 1) {
                    /* Solid wall check so grenades thrown inside a room do not harm allies behind walls. */
                    if (g->imp->trace) {
                        float bf = 1.f, bnx = 0, bny = 0, bnz = 0;
                        g->imp->trace(g->eng, impact->origin[0], impact->origin[1], impact->origin[2] + 8.f,
                                      apos[0], apos[1], apos[2] + 36.f, 0, 0, 0, 0, 0, 0, 1, &bf, &bnx, &bny, &bnz);
                        if (bf < 0.92f) continue;
                    }
                    if (!native_name(g->map, "training")) {
                        float dist = sqrtf(dx*dx + dy*dy + dz*dz);
                        int dmg = (int)((impact->amount > 0 ? impact->amount : 100) * (1.f - dist / (r + 1.f)));
                        if (dmg <= 0) continue;
                        g->actors[ai].health -= dmg;
                        if (g->actors[ai].health > 0) continue;
                    }
                    {
                        char msg[256];
                        sp_loc_format(g, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN", NULL, 0, msg, sizeof(msg));
                        if (!msg[0] || !strcmp(msg, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN"))
                            snprintf(msg, sizeof(msg), "Friendly fire will not be tolerated!");
                        if (g->imp->cvar_set) g->imp->cvar_set(g->eng, "ui_deadquote_text", msg);
                        if (g->imp->api_version >= 12 && g->imp->player_ui && g->players[0].active)
                            g->imp->player_ui(g->eng, 0, 1, "deadscreen", "");
                        break;
                    }
                }
            }
        }
    } else {
        /* Authoritative single-shot bullet impact along the real shot segment (1 shot = 1 hit). */
        float start[3], end[3], zero[3] = {0, 0, 0};
        hxSGPlayerView pv;
        if (impact->attacker >= 0 && impact->attacker < COD_CLIENTS &&
            g->imp->api_version >= 6 && g->imp->player_view &&
            g->imp->player_view(g->eng, impact->attacker, &pv)) {
            memcpy(start, pv.eye, sizeof(start));
        } else {
            start[0] = impact->origin[0] - impact->direction[0] * 1024.f;
            start[1] = impact->origin[1] - impact->direction[1] * 1024.f;
            start[2] = impact->origin[2] - impact->direction[2] * 1024.f;
        }
        end[0] = impact->origin[0] + impact->direction[0] * 8.f;
        end[1] = impact->origin[1] + impact->direction[1] * 8.f;
        end[2] = impact->origin[2] + impact->direction[2] * 8.f;
        for (i = 0; i < g->trigger_count; ++i) {
            hxSGTrace hit;
            const char* linked;
            int sf;
            if (g->triggers[i].is_use != 3 || g->triggers[i].model <= 0) continue;
            /* CoD1 trigger_damage spawnflags bit 0/1 exclude bullet/pistol damage (e.g. grenade_target spawnflags=3). */
            sf = atoi(host_key(g, g->triggers[i].id, "spawnflags"));
            if ((sf & 3) == 3 && impact->cause == 1) { trigger_diag_reject(g, i, "SPAWNFLAGS_MASK"); continue; }
            linked = host_key(g, g->triggers[i].id, "linked");
            if (atoi(host_key(g, g->triggers[i].id, "_hx_deleted"))) { trigger_diag_reject(g, i, "DELETED"); continue; }
            if (linked && *linked && !atoi(linked)) { trigger_diag_reject(g, i, "UNLINKED"); continue; }
            memset(&hit, 0, sizeof(hit));
            if (g->imp->trace_query(g->eng, start, end, zero, zero, 4|1, -1024 - g->triggers[i].model, &hit) &&
                (hit.startsolid || hit.fraction < 1.f)) {
                trigger_diag_fire(g, i, actor.kind ? actor.integer : INT_MIN);
                gsc_runtime_notify(g->runtime, g->triggers[i].id, "trigger", actor.kind ? &actor : NULL, actor.kind ? 1 : 0);
                gsc_runtime_notify(g->runtime, g->triggers[i].id, "damage", actor.kind ? &actor : NULL, actor.kind ? 1 : 0);
                break;
            }
        }
        /* SP bullet damage against axis actors + friendly-fire check against allied actors. */
        if (g->singleplayer && impact->attacker == 0 && g->imp->entity_transform) {
            /* Extend past the ±14u CONTENTS_BODY clip face so bullets stopping on the actor's
             * own clip box still reach the actor center along the shot segment. */
            float bend[3] = {
                impact->origin[0] + impact->direction[0] * 28.f,
                impact->origin[1] + impact->direction[1] * 28.f,
                impact->origin[2] + impact->direction[2] * 28.f
            };
            float sx = bend[0] - start[0], sy = bend[1] - start[1], sz = bend[2] - start[2];
            float slen2 = sx*sx + sy*sy + sz*sz;
            if (slen2 > 1.f) {
                int ai;
                for (ai = 0; ai < COD_MAX_ACTORS; ++ai) {
                    float apos[3] = {0, 0, 0};
                    float t, px, py, pz, dx, dy;
                    if (!g->actors[ai].active || g->actors[ai].dead) continue;
                    if (!g->imp->entity_transform(g->eng, g->actors[ai].entity, NULL, NULL, apos, NULL)) continue;
                    t = ((apos[0] - start[0]) * sx + (apos[1] - start[1]) * sy + ((apos[2] + 36.f) - start[2]) * sz) / slen2;
                    if (t < 0.f || t > 1.f) continue;
                    px = start[0] + t * sx; py = start[1] + t * sy; pz = start[2] + t * sz;
                    dx = px - apos[0]; dy = py - apos[1];
                    if (dx*dx + dy*dy > 20.f*20.f || pz < apos[2] - 2.f || pz > apos[2] + 72.f) continue;
                    if (g->actors[ai].team == 2) {
                        sp_actor_damage(g, &g->actors[ai], impact->amount > 0 ? impact->amount : 50);
                        break;
                    } else if (!g->sp_mission_fail_ms && g->actors[ai].team == 1) {
                        char msg[256];
                        sp_loc_format(g, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN", NULL, 0, msg, sizeof(msg));
                        if (!msg[0] || !strcmp(msg, "SCRIPT_MISSIONFAIL_KILLTEAM_AMERICAN"))
                            snprintf(msg, sizeof(msg), "Friendly fire will not be tolerated!");
                        if (g->imp->cvar_set) g->imp->cvar_set(g->eng, "ui_deadquote_text", msg);
                        if (g->imp->api_version >= 12 && g->imp->player_ui && g->players[0].active)
                            g->imp->player_ui(g->eng, 0, 1, "deadscreen", "");
                        break;
                    }
                }
            }
        }
    }
}

SG_EXPORT hxServerGame* helix_sgame_create(void) {
    CodGame* g = (CodGame*)calloc(1, sizeof(CodGame));
    if (!g) return NULL;
#ifdef COD_SINGLEPLAYER
    g->singleplayer = 1;
#endif
    {int i;for(i=0;i<COD_CLIENTS;i++)g->turrets.clients[i].mounted=-1;}
    g->api.api_version = HELIX_SGAME_API_VERSION;
    g->api.init = sg_init;
    g->api.shutdown = sg_shutdown;
    g->api.drain_disconnects = sg_drain_disconnects;
    g->api.world_impact = sg_world_impact;
    g->api.run_frame = sg_frame;
    g->api.player_killed_detail=sg_killed_detail;g->api.player_damage_detail=sg_damage_detail;g->api.player_damage=sg_damage;g->api.player_killed=sg_killed;
    g->api.client_connect = sg_connect;
    g->api.client_begin = sg_begin;
    g->api.client_disconnect = sg_disconnect;
    g->api.client_command = sg_command;
    g->api.client_think = sg_think;
    g->api.console_command = sg_console;
    g->api.destroy = sg_destroy;
    return &g->api;
}
