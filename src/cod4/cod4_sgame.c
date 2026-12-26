/*
 * cod4_sgame — Call of Duty 4: Modern Warfare server game module for Helix.
 *
 * Strictly consumes the public Helix SDK (iserver_game.h) and runs stock CoD4
 * GSC scripts via the shared GPL GSC VM when present in VFS.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "helix/game/iserver_game.h"
#include "gsc/compile.h"
#include "gsc/vm.h"
#define COD4_PERKS_IMPLEMENTATION
#include "cod4_perks.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define COD4_SG_EXPORT __declspec(dllexport)
#define cod4_strcasecmp _stricmp
#else
#define COD4_SG_EXPORT __attribute__((visibility("default")))
#include <strings.h>
#define cod4_strcasecmp strcasecmp
#endif

#define COD4_MAX_CLIENTS 64

typedef enum Cod4Team {
    COD4_TEAM_NONE = 0,
    COD4_TEAM_AXIS = 1,
    COD4_TEAM_ALLIES = 2,
    COD4_TEAM_SPECTATOR = -1
} Cod4Team;

typedef struct Cod4ClassLoadout {
    const char* id;
    const char* primary;
    const char* secondary;
    const char* grenade;
    int max_health;
} Cod4ClassLoadout;

static const Cod4ClassLoadout kCod4Classes[] = {
    {"assault",     "cod4.m16_mp",   "cod4.beretta_mp",     "cod4.frag_grenade_mp", 100},
    {"specops",     "cod4.mp5_mp",   "cod4.usp_mp",         "cod4.frag_grenade_mp", 100},
    {"heavygunner", "cod4.saw_mp",   "cod4.usp_mp",         "cod4.frag_grenade_mp", 100},
    {"demolitions", "cod4.m1014_mp", "cod4.beretta_mp",     "cod4.frag_grenade_mp", 100},
    {"sniper",      "cod4.m40a3_mp", "cod4.deserteagle_mp", "cod4.frag_grenade_mp", 100},
};

typedef struct Cod4Player {
    int connected;
    int began;
    int connecting;
    int begin_pending;
    Cod4Team team;
    int class_index;
    int score;
    int deaths;
    int killstreak;
    int health;
    char name[64];
    char sessionteam[16];
    char sessionstate[16];
    int stats[3500];
} Cod4Player;

/* LiveStorage_StatsInit defaults. `_globallogic` kicks a client whose
   getStat(205+10*i) is 0 while level.onlineGame is true. */
static const int kCod4DefaultStats[][2] = {
    {101, 1}, {102, 1}, {103, 1}, {154, 1}, {156, 1}, {160, 1}, {161, 1}, {162, 1},
    {167, 1}, {176, 1}, {184, 1}, {186, 1}, {190, 1}, {201, 25}, {202, 5}, {205, 191},
    {206, 160}, {207, 154}, {208, 103}, {211, 10}, {213, 2}, {214, 3}, {215, 184},
    {216, 156}, {217, 162}, {218, 101}, {221, 81}, {223, 2}, {225, 176}, {226, 167},
    {227, 161}, {228, 103}, {231, 71}, {235, 186}, {236, 156}, {237, 154}, {238, 102},
    {241, 61}, {244, 3}, {245, 176}, {246, 160}, {247, 161}, {248, 101}, {299, 10},
    {3000, 9}, {3002, 9}, {3010, 769}, {3011, 769}, {3020, 801}, {3025, 801},
    {3061, 769}, {3071, 769}, {3080, 769}, {3081, 769}
};

static void cod4_stats_fresh(Cod4Player* p) {
    size_t i;
    if (!p) return;
    memset(p->stats, 0, sizeof(p->stats));
    for (i = 0; i < sizeof(kCod4DefaultStats) / sizeof(kCod4DefaultStats[0]); ++i) {
        int index = kCod4DefaultStats[i][0];
        if (index >= 0 && index < 3500) p->stats[index] = kCod4DefaultStats[i][1];
    }
}

#define COD4_HUD_BASE 1073741824
#define COD4_HUD_MAX 128
#define COD4_OBJ_MAX 32

typedef struct Cod4Objective {
    int active;
    hxSGObjective value;
    char icon[128];
} Cod4Objective;

typedef struct Cod4Hud {
    int active;
    int handle;
    int horz_align;
    int vert_align;
    float raw_x;
    float raw_y;
    float raw_scale;
    int expire_ms;
    hxSGHud value;
    char text[1024];
    char shader[256];
} Cod4Hud;

typedef struct Cod4SGame {
    hxServerGame api;
    hxSGEngine* eng;
    hxSGImports* imp;
    GscRuntime* gsc;
    int gsc_loaded;
    int gsc_errors;
    int gsc_owned;
    char map_name[64];
    char gametype[32];
    int is_team_mode;
    int team_scores[3]; /* [1]=axis, [2]=allies */
    int match_ended;
    int start_time_ms;
    int last_time_ms;
    int hud_next;
    Cod4PerkState perks;
    Cod4Player players[COD4_MAX_CLIENTS];
    Cod4Hud hud[COD4_HUD_MAX];
    Cod4Objective objectives[COD4_OBJ_MAX];
    char precached_weapons[128][64];
    int precached_weapon_count;
    char origin_text[96];
} Cod4SGame;

static const char* sg_cvar_str(Cod4SGame* g, const char* name, const char* fallback) {
    const char* v;
    if (!g || !g->imp || !g->imp->cvar_string) return fallback;
    v = g->imp->cvar_string(g->eng, name);
    return (v && *v) ? v : fallback;
}

static int sg_cvar_int(Cod4SGame* g, const char* name, int fallback) {
    if (!g || !g->imp || !g->imp->cvar_int) return fallback;
    return g->imp->cvar_int(g->eng, name);
}

static void sg_cvar_set(Cod4SGame* g, const char* name, const char* value) {
    if (g && g->imp && g->imp->cvar_set && name && value) {
        g->imp->cvar_set(g->eng, name, value);
    }
}

static void sg_print(Cod4SGame* g, const char* msg) {
    if (g && g->imp && g->imp->print && msg) g->imp->print(g->eng, msg);
}

static int gsc_read_file_cb(void* user, const char* path, char** text, size_t* size) {
    Cod4SGame* g = (Cod4SGame*)user;
    unsigned char* raw = NULL;
    unsigned int n = 0;
    char* copy;
    *text = NULL;
    *size = 0;
    if (!g || !g->imp || !g->imp->fs_read || !path) return 0;
    if (!g->imp->fs_read(g->eng, path, &raw, &n)) return 0;
    if (n > 1024u * 1024u) {
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
        return 0;
    }
    copy = (char*)malloc((size_t)n + 1u);
    if (!copy) {
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
        return 0;
    }
    if (n > 0) memcpy(copy, raw, n);
    copy[n] = '\0';
    if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    *text = copy;
    *size = (size_t)n;
    return 1;
}

static const char* gsc_get_cvar_cb(void* user, const char* name) {
    Cod4SGame* g = (Cod4SGame*)user;
    const char* v;
    if (name && g && !cod4_strcasecmp(name, "g_gametype") && g->gametype[0])
        return g->gametype;
    v = sg_cvar_str(g, name, "");
    if (v && v[0]) return v;
    if (name && !cod4_strcasecmp(name, "mapname")) return g->map_name;
    return "";
}

static void gsc_set_cvar_cb(void* user, const char* name, const char* value) {
    sg_cvar_set((Cod4SGame*)user, name, value);
}

static void gsc_error_cb(void* user, const char* msg) {
    Cod4SGame* g = (Cod4SGame*)user;
    if (g->gsc_errors++ < 16) sg_print(g, msg);
}

static double gsc_arg_num(const GscNativeValue* v) {
    if (!v) return 0.0;
    if (v->kind == GSC_NATIVE_FLOAT) return v->number;
    if (v->kind == GSC_NATIVE_INT) return (double)v->integer;
    return 0.0;
}

static int gsc_client(int entity) {
    return entity <= -3 ? -3 - entity : -1;
}

static int gsc_hud_slot(Cod4SGame* g, int entity) {
    int i;
    if (!g || entity < COD4_HUD_BASE) return -1;
    for (i = 0; i < COD4_HUD_MAX; ++i)
        if (g->hud[i].active && g->hud[i].handle == entity - COD4_HUD_BASE) return i;
    return -1;
}

static int gsc_hud_sync(Cod4SGame* g, int slot) {
    Cod4Hud* h;
    int visible;
    if (!g || slot < 0 || slot >= COD4_HUD_MAX) return 0;
    h = &g->hud[slot];
    h->value.x = h->raw_x + (h->horz_align == 1 ? 320.f : h->horz_align == 2 ? 640.f : 0.f);
    h->value.y = h->raw_y + (h->vert_align == 1 ? 240.f : h->vert_align == 2 ? 480.f : 0.f);
    h->value.scale = (h->raw_scale > 0.f) ? (h->raw_scale * 0.45f) : 0.55f;
    if (h->value.scale > 1.25f) h->value.scale = 1.25f;
    h->value.text = h->text;
    h->value.shader = h->shader;
    visible = h->active && h->value.color[3] > 0.01f && (h->text[0] || h->shader[0]);
    if (g->imp && g->imp->api_version >= 8 && g->imp->hud_update)
        return g->imp->hud_update(g->eng, slot, visible ? &h->value : NULL);
    return 1;
}

static const char* gsc_arg_text(const GscNativeValue* v, char* buf, size_t cap) {
    if (!v) return "";
    if (v->kind == GSC_NATIVE_STRING) return v->text ? v->text : "";
    if (v->kind == GSC_NATIVE_INT) {
        snprintf(buf, cap, "%d", v->integer);
        return buf;
    }
    if (v->kind == GSC_NATIVE_FLOAT) {
        snprintf(buf, cap, "%.9g", v->number);
        return buf;
    }
    return "";
}

static int gsc_ui(Cod4SGame* g, int client, int op, const char* key, const char* value) {
    if (!g->imp || g->imp->api_version < 12 || !g->imp->player_ui) return 0;
    return g->imp->player_ui(g->eng, client, op, key ? key : "", value ? value : "");
}

static int gsc_precache_ok(Cod4SGame* g, int kind, const char* name) {
    if (!name || !name[0]) return 0;
    if (g->imp && g->imp->api_version >= 3 && g->imp->precache_asset)
        return g->imp->precache_asset(g->eng, kind, name);
    return 1;
}

static int csv_cell(const char* csv, int row, int col, char* out, size_t cap) {
    int r = 0, c = 0;
    const char* p = csv;
    size_t n = 0;
    if (!csv || !out || cap == 0) return 0;
    out[0] = 0;
    while (*p) {
        if (r == row && c == col) {
            if (*p == '"') {
                p++;
                while (*p && n + 1 < cap) {
                    if (*p == '"' && p[1] == '"') { out[n++] = '"'; p += 2; continue; }
                    if (*p == '"') break;
                    out[n++] = *p++;
                }
            } else {
                while (*p && *p != ',' && *p != '\n' && *p != '\r' && n + 1 < cap) out[n++] = *p++;
            }
            out[n] = 0;
            return 1;
        }
        if (*p == '"') {
            p++;
            while (*p) {
                if (*p == '"' && p[1] == '"') { p += 2; continue; }
                if (*p == '"') { p++; break; }
                p++;
            }
        } else {
            while (*p && *p != ',' && *p != '\n' && *p != '\r') p++;
        }
        if (*p == ',') { c++; p++; continue; }
        if (*p == '\r') p++;
        if (*p == '\n') { r++; c = 0; p++; continue; }
        if (!*p) break;
        p++;
    }
    return 0;
}

static int gsc_table_lookup(Cod4SGame* g, const GscNativeValue* args, int argc, GscNativeValue* result) {
    char* text = NULL;
    size_t size = 0;
    char cell[256], needle_buf[64];
    int search_col, result_col, row;
    const char* path;
    const char* needle;
    static char held[256];
    held[0] = 0;
    if (result) { result->kind = GSC_NATIVE_STRING; result->text = held; }
    if (argc < 4 || args[0].kind != GSC_NATIVE_STRING) return 1;
    path = args[0].text;
    search_col = (int)gsc_arg_num(&args[1]);
    needle = gsc_arg_text(&args[2], needle_buf, sizeof(needle_buf));
    result_col = (int)gsc_arg_num(&args[3]);
    if (!gsc_read_file_cb(g, path, &text, &size)) return 1;
    for (row = 0; row < 4096; ++row) {
        if (!csv_cell(text, row, search_col, cell, sizeof(cell))) break;
        if (!cod4_strcasecmp(cell, needle) && csv_cell(text, row, result_col, cell, sizeof(cell))) {
            snprintf(held, sizeof(held), "%s", cell);
            break;
        }
    }
    free(text);
    return 1;
}

static int gsc_native_field_cb(void* user, int entity, const char* name,
                               const GscNativeValue* value, GscNativeValue* result) {
    Cod4SGame* g = (Cod4SGame*)user;
    int slot, client, i;
    if (!g || !name) return 0;
    slot = gsc_hud_slot(g, entity);
    if (slot >= 0) {
        Cod4Hud* h = &g->hud[slot];
        float* num = NULL;
        if (!cod4_strcasecmp(name, "x")) num = &h->raw_x;
        else if (!cod4_strcasecmp(name, "y")) num = &h->raw_y;
        else if (!cod4_strcasecmp(name, "alpha")) num = &h->value.color[3];
        else if (!cod4_strcasecmp(name, "fontscale")) num = &h->raw_scale;
        else if (!cod4_strcasecmp(name, "width")) num = &h->value.width;
        else if (!cod4_strcasecmp(name, "height")) num = &h->value.height;
        if (num) {
            if (value) {
                *num = (float)gsc_arg_num(value);
                return gsc_hud_sync(g, slot) ? 1 : -1;
            }
            if (result) { result->kind = GSC_NATIVE_FLOAT; result->number = *num; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "color") && value && value->kind == GSC_NATIVE_VECTOR) {
            for (i = 0; i < 3; ++i) h->value.color[i] = (float)value->vector[i];
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        if ((!cod4_strcasecmp(name, "alignx") || !cod4_strcasecmp(name, "aligny")) && value &&
            value->kind == GSC_NATIVE_STRING) {
            int* align = !cod4_strcasecmp(name, "alignx") ? &h->value.align_x : &h->value.align_y;
            if (!cod4_strcasecmp(value->text, "left") || !cod4_strcasecmp(value->text, "top")) *align = 0;
            else if (!cod4_strcasecmp(value->text, "center") || !cod4_strcasecmp(value->text, "middle")) *align = 1;
            else if (!cod4_strcasecmp(value->text, "right") || !cod4_strcasecmp(value->text, "bottom")) *align = 2;
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        if ((!cod4_strcasecmp(name, "horzalign") || !cod4_strcasecmp(name, "vertalign")) && value &&
            value->kind == GSC_NATIVE_STRING) {
            int* align = !cod4_strcasecmp(name, "horzalign") ? &h->horz_align : &h->vert_align;
            if (strstr(value->text, "center") || strstr(value->text, "middle") || !cod4_strcasecmp(value->text, "fullscreen"))
                *align = 1;
            else if (strstr(value->text, "right") || strstr(value->text, "bottom"))
                *align = 2;
            else
                *align = 0;
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        return 0;
    }
    client = gsc_client(entity);
    if (!cod4_strcasecmp(name, "origin") || !cod4_strcasecmp(name, "angles")) {
        float v[3];
        int rotation = !cod4_strcasecmp(name, "angles");
        if (client >= 0 && client < COD4_MAX_CLIENTS) {
            hxSGPlayerView view;
            if (value || !g->imp || !g->imp->player_view || !g->imp->player_view(g->eng, client, &view))
                return value ? 0 : -1;
            if (result) {
                result->kind = GSC_NATIVE_VECTOR;
                if (rotation) {
                    result->vector[0] = view.pitch;
                    result->vector[1] = view.yaw;
                    result->vector[2] = 0;
                } else {
                    result->vector[0] = view.origin[0];
                    result->vector[1] = view.origin[1];
                    result->vector[2] = view.origin[2] - 24.f;
                }
            }
            return 1;
        }
        if (entity < 0) return 0;
        if (value) return 0;
        if (!rotation && g->imp && g->imp->spawn_anchor_origin && g->imp->entity_key &&
            atoi(g->imp->entity_key(g->eng, entity, "spawn_anchor"))) {
            if (!g->imp->spawn_anchor_origin(g->eng, entity, NULL, v)) return -1;
        } else if (g->imp && g->imp->api_version >= 8 && g->imp->entity_transform) {
            float origin[3], angles[3];
            if (!g->imp->entity_transform(g->eng, entity, NULL, NULL, origin, angles)) return -1;
            for (i = 0; i < 3; ++i) v[i] = rotation ? angles[i] : origin[i];
        } else {
            const char* raw = g->imp && g->imp->entity_key ? g->imp->entity_key(g->eng, entity, name) : "";
            /* IW entities omit origin/angles when they are zero. */
            if (!raw || sscanf(raw, "%f %f %f", &v[0], &v[1], &v[2]) != 3)
                v[0] = v[1] = v[2] = 0;
        }
        if (result) {
            result->kind = GSC_NATIVE_VECTOR;
            result->vector[0] = v[0];
            result->vector[1] = v[1];
            result->vector[2] = v[2];
        }
        return 1;
    }
    if (client < 0 || client >= COD4_MAX_CLIENTS) return 0;
    if (!cod4_strcasecmp(name, "name")) {
        const char* live = (g->imp && g->imp->player_name) ? g->imp->player_name(g->eng, client) : NULL;
        if (value) return 0;
        if (result) {
            result->kind = GSC_NATIVE_STRING;
            result->text = (live && live[0]) ? live : g->players[client].name;
        }
        return 1;
    }
    if (!cod4_strcasecmp(name, "sessionteam") || !cod4_strcasecmp(name, "sessionstate")) {
        char* field = !cod4_strcasecmp(name, "sessionteam") ? g->players[client].sessionteam
                                                           : g->players[client].sessionstate;
        if (value) {
            if (value->kind != GSC_NATIVE_STRING || !value->text) return -1;
            snprintf(field, 16, "%s", value->text);
            if (!cod4_strcasecmp(name, "sessionteam") && g->imp && g->imp->player_set_team) {
                int team = !cod4_strcasecmp(value->text, "axis") ? 1 :
                           !cod4_strcasecmp(value->text, "allies") ? 0 : -1;
                g->imp->player_set_team(g->eng, client, team);
            }
            if (!cod4_strcasecmp(name, "sessionstate") && g->imp && g->imp->player_state) {
                hxSGPlayerState st;
                memset(&st, 0, sizeof(st));
                st.mask = HX_PLAYER_STATE;
                st.state = !cod4_strcasecmp(value->text, "playing") ? 1 :
                           !cod4_strcasecmp(value->text, "dead") ? 2 :
                           !cod4_strcasecmp(value->text, "intermission") ? 3 : 0;
                g->imp->player_state(g->eng, client, &st, NULL);
            }
            return 1;
        }
        if (result) { result->kind = GSC_NATIVE_STRING; result->text = field[0] ? field : "spectator"; }
        return 1;
    }
    if (!cod4_strcasecmp(name, "health") || !cod4_strcasecmp(name, "maxhealth") ||
        !cod4_strcasecmp(name, "score") || !cod4_strcasecmp(name, "deaths")) {
        if (value) {
            if (!cod4_strcasecmp(name, "health")) g->players[client].health = (int)gsc_arg_num(value);
            if (!cod4_strcasecmp(name, "score")) g->players[client].score = (int)gsc_arg_num(value);
            if (!cod4_strcasecmp(name, "deaths")) g->players[client].deaths = (int)gsc_arg_num(value);
            return 1;
        }
        if (result) {
            result->kind = GSC_NATIVE_INT;
            result->integer = !cod4_strcasecmp(name, "score") ? g->players[client].score :
                              !cod4_strcasecmp(name, "deaths") ? g->players[client].deaths :
                              !cod4_strcasecmp(name, "maxhealth") ? 100 : g->players[client].health;
        }
        return 1;
    }
    return 0;
}

static int gsc_find_cb(void* user, const char* key, const char* value, int* ids, int cap) {
    Cod4SGame* g = (Cod4SGame*)user;
    int count = 0, n, i, tmp[4096];
    if (!g || !key || !value || cap < 0 || (cap && !ids)) return 0;
    if (!cod4_strcasecmp(key, "classname") && !cod4_strcasecmp(value, "player")) {
        for (i = 0; i < COD4_MAX_CLIENTS && count < cap; ++i)
            if (g->players[i].connected) ids[count++] = -3 - i;
        return count;
    }
    if (!g->imp || g->imp->api_version < 4 || !g->imp->entity_find) return 0;
    if (cod4_strcasecmp(key, "classname") != 0)
        return g->imp->entity_find(g->eng, key, value, ids, cap);
    /* CoD4 maps keep mp_dm_spawn as classname and put the Helix spawn class in
       source_classname. Match either key and drop duplicates by id. */
    n = g->imp->entity_find(g->eng, "source_classname", value, tmp, 4096);
    for (i = 0; i < n && count < cap; ++i) ids[count++] = tmp[i];
    n = g->imp->entity_find(g->eng, "classname", value, tmp, 4096);
    for (i = 0; i < n && count < cap; ++i) {
        int seen = 0, j;
        for (j = 0; j < count; ++j) if (ids[j] == tmp[i]) seen = 1;
        if (!seen) ids[count++] = tmp[i];
    }
    return count;
}

static const char* gsc_key_cb(void* user, int id, const char* key) {
    Cod4SGame* g = (Cod4SGame*)user;
    float feet[3];
    if (!g || !key) return "";
    if (id <= -3 && -3 - id < COD4_MAX_CLIENTS && g->players[-3 - id].connected &&
        !cod4_strcasecmp(key, "classname"))
        return "player";
    if (!g->imp || !g->imp->entity_key) return "";
    if (!cod4_strcasecmp(key, "origin")) {
        const char* placed = g->imp->entity_key(g->eng, id, "spawn_placed");
        if (placed && atoi(placed) && g->imp->spawn_anchor_origin &&
            g->imp->spawn_anchor_origin(g->eng, id, NULL, feet)) {
            snprintf(g->origin_text, sizeof(g->origin_text), "%.9g %.9g %.9g", feet[0], feet[1], feet[2]);
            return g->origin_text;
        }
        if (g->imp->spawn_anchor_origin && atoi(g->imp->entity_key(g->eng, id, "spawn_anchor")) &&
            g->imp->spawn_anchor_origin(g->eng, id, NULL, feet)) {
            snprintf(g->origin_text, sizeof(g->origin_text), "%.9g %.9g %.9g", feet[0], feet[1], feet[2]);
            return g->origin_text;
        }
    }
    return g->imp->entity_key(g->eng, id, key);
}

static int gsc_place_spawnpoint(void* user, int id) {
    Cod4SGame* g = (Cod4SGame*)user;
    float start[3], end[3], feet[3], f = 1, nx = 0, ny = 0, nz = 0;
    const char* raw;
    int i, solid;
    if (!g || !g->imp || !g->imp->spawn_anchor_origin || !g->imp->trace) return 1;
    raw = gsc_key_cb(g, id, "origin");
    if (!raw || sscanf(raw, "%f %f %f", &start[0], &start[1], &start[2]) != 3) return 1;
    for (i = 0; i < 3; i++) if (!isfinite(start[i])) return 1;
    for (i = 0; i < 3; i++) end[i] = start[i];
    end[2] += 128.f;
    g->imp->trace(g->eng, start[0], start[1], start[2], end[0], end[1], end[2],
                  -15, -15, 0, 15, 15, 70, 19, &f, &nx, &ny, &nz);
    if (!isfinite(f) || f < 0 || f > 1) return 1;
    for (i = 0; i < 3; i++) start[i] += (end[i] - start[i]) * f;
    for (i = 0; i < 3; i++) end[i] = start[i];
    end[2] -= 262144.f;
    g->imp->trace(g->eng, start[0], start[1], start[2], end[0], end[1], end[2],
                  -15, -15, 0, 15, 15, 70, 19, &f, &nx, &ny, &nz);
    if (!isfinite(f) || f < 0 || f >= 1 || nz < 0.55f) return 1;
    for (i = 0; i < 3; i++) feet[i] = start[i] + (end[i] - start[i]) * f;
    solid = g->imp->trace(g->eng, feet[0], feet[1], feet[2], feet[0], feet[1], feet[2],
                          -15, -15, 0, 15, 15, 70, 19, &f, &nx, &ny, &nz);
    if (solid) return 1;
    /* Non-fatal if entity is a non-anchor spawn (e.g. TDM/SD/DOM/SAB spawn in map). */
    (void)g->imp->spawn_anchor_origin(g->eng, id, feet, NULL);
    return 1;
}

static int gsc_state_cb(void* user, int id, int visible, int linked) {
    Cod4SGame* g = (Cod4SGame*)user;
    if (g && g->imp && g->imp->entity_state) return g->imp->entity_state(g->eng, id, visible, linked);
    return 1;
}

static void cod4_precache_weapon_viewhands(Cod4SGame* g, const char* raw_weapon) {
    const char* base = raw_weapon ? raw_weapon : "";
    int i;
    char vp[192];
    if (!g || !g->imp || g->imp->api_version < 3 || !g->imp->precache_asset) return;
    if (strncmp(base, "cod4.", 5) == 0) base += 5;
    if (!base[0]) return;
    for (i = 0; i < g->precached_weapon_count; ++i) {
        if (cod4_strcasecmp(g->precached_weapons[i], base) == 0) return;
    }
    if (g->precached_weapon_count < 128) {
        snprintf(g->precached_weapons[g->precached_weapon_count++], 64, "%s", base);
    }
    snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/hands.obj", base);
    g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, vp);
    snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/gun.obj", base);
    g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, vp);
    snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/profile.txt", base);
    g->imp->precache_asset(g->eng, HX_PRECACHE_DATA, vp);
    snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/motion.bin", base);
    g->imp->precache_asset(g->eng, HX_PRECACHE_DATA, vp);
}

static void cod4_gsc_weapon_name(const char* raw, char* out, size_t cap, int* out_slot) {
    const char* base = raw ? raw : "";
    if (strncmp(base, "cod4.", 5) == 0) base += 5;
    if (!base[0]) {
        out[0] = 0;
        if (out_slot) *out_slot = 0;
        return;
    }
    snprintf(out, cap, "cod4.%s", base);
    if (out_slot) {
        if (strstr(base, "beretta") || strstr(base, "usp") || strstr(base, "deserteagle") || strstr(base, "colt45"))
            *out_slot = 2;
        else if (strstr(base, "grenade") || strstr(base, "flash") || strstr(base, "smoke") || strstr(base, "concussion") ||
                 strstr(base, "c4_") || strstr(base, "claymore"))
            *out_slot = 3;
        else
            *out_slot = 0;
    }
}

static void assign_auto_team(Cod4SGame* g, int client_num);
static void apply_player_state(Cod4SGame* g, int client_num);
static void equip_player_loadout(Cod4SGame* g, int client_num);

static int gsc_native_call_cb(void* user, const char* name, int has_receiver, int receiver,
                              const GscNativeValue* args, int argc, GscNativeValue* result) {
    Cod4SGame* g = (Cod4SGame*)user;
    int client = gsc_client(receiver);
    int slot, i;
    char num[64], num2[64];
    if (!g || !name) return 0;
    if (result) memset(result, 0, sizeof(*result));

    if (!cod4_strcasecmp(name, "assert") || !cod4_strcasecmp(name, "assertex") ||
        !cod4_strcasecmp(name, "assertmsg"))
        return 1;
    if (!has_receiver && !cod4_strcasecmp(name, "weaponclass")) {
        const char* cls = "rifle";
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text) {
            const char* w = args[0].text;
            if (strstr(w, "beretta") || strstr(w, "usp") || strstr(w, "colt45") || strstr(w, "deserteagle")) cls = "pistol";
            else if (strstr(w, "mp5") || strstr(w, "skorpion") || strstr(w, "uzi") || strstr(w, "ak74u") || strstr(w, "p90")) cls = "smg";
            else if (strstr(w, "saw") || strstr(w, "rpd") || strstr(w, "m60e4")) cls = "mg";
            else if (strstr(w, "m1014") || strstr(w, "winchester")) cls = "spread";
            else if (strstr(w, "m40a3") || strstr(w, "remington700") || strstr(w, "dragunov") || strstr(w, "m21") || strstr(w, "barrett")) cls = "sniper";
            else if (strstr(w, "grenade") || strstr(w, "c4_") || strstr(w, "claymore")) cls = "grenade";
            else if (strstr(w, "rpg")) cls = "rocketlauncher";
            else if (!w[0] || !cod4_strcasecmp(w, "none")) cls = "none";
        }
        if (result) { result->kind = GSC_NATIVE_STRING; result->text = cls; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "weaponinventorytype")) {
        const char* inv = "primary";
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text) {
            const char* w = args[0].text;
            if (strstr(w, "grenade") || strstr(w, "flash") || strstr(w, "smoke") || strstr(w, "concussion")) inv = "offhand";
            else if (strstr(w, "c4_") || strstr(w, "claymore") || strstr(w, "rpg") || strstr(w, "radar") || strstr(w, "airstrike") || strstr(w, "helicopter")) inv = "item";
        }
        if (result) { result->kind = GSC_NATIVE_STRING; result->text = inv; }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "weaponclipsize") ||
                          !cod4_strcasecmp(name, "weaponmaxammo") ||
                          !cod4_strcasecmp(name, "weaponstartammo") ||
                          !cod4_strcasecmp(name, "isweaponcliponly") ||
                          !cod4_strcasecmp(name, "weaponissemiauto") ||
                          !cod4_strcasecmp(name, "weaponisboltaction"))) {
        int val = !cod4_strcasecmp(name, "weaponclipsize") ? 30 :
                  !cod4_strcasecmp(name, "weaponmaxammo") ? 180 :
                  !cod4_strcasecmp(name, "weaponstartammo") ? 90 : 0;
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = val; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "weaponfiretime")) {
        if (result) { result->kind = GSC_NATIVE_FLOAT; result->number = 0.1; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "bullettracepassed")) {
        int passed = 1;
        if (argc >= 2 && args[0].kind == GSC_NATIVE_VECTOR && args[1].kind == GSC_NATIVE_VECTOR &&
            g->imp && g->imp->trace) {
            float f = 1.f, nx = 0.f, ny = 0.f, nz = 0.f;
            g->imp->trace(g->eng,
                          (float)args[0].vector[0], (float)args[0].vector[1], (float)args[0].vector[2],
                          (float)args[1].vector[0], (float)args[1].vector[1], (float)args[1].vector[2],
                          0.f, 0.f, 0.f, 0.f, 0.f, 0.f, 1, &f, &nx, &ny, &nz);
            passed = (f >= 0.999f) ? 1 : 0;
        }
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = passed; }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "print3d") ||
                          !cod4_strcasecmp(name, "line") ||
                          !cod4_strcasecmp(name, "setplayerteamrank") ||
                          !cod4_strcasecmp(name, "setwinningteam") ||
                          !cod4_strcasecmp(name, "setwinningplayer")))
        return 1;
    if (!has_receiver && !cod4_strcasecmp(name, "getteamscore")) {
        int team = -1, val = 0;
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
            team = !cod4_strcasecmp(args[0].text, "allies") ? 0 : !cod4_strcasecmp(args[0].text, "axis") ? 1 : -1;
        }
        if (team >= 0 && g->imp && g->imp->team_score)
            g->imp->team_score(g->eng, team, NULL, &val);
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = val; }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "objective_add") ||
                          !cod4_strcasecmp(name, "objective_delete") ||
                          !cod4_strcasecmp(name, "objective_state") ||
                          !cod4_strcasecmp(name, "objective_position") ||
                          !cod4_strcasecmp(name, "objective_icon") ||
                          !cod4_strcasecmp(name, "objective_team") ||
                          !cod4_strcasecmp(name, "objective_onentity") ||
                          !cod4_strcasecmp(name, "objective_current"))) {
        int id = argc >= 1 ? (int)gsc_arg_num(&args[0]) : -1;
        if (id >= 0 && id < COD4_OBJ_MAX) {
            Cod4Objective* ob = &g->objectives[id];
            if (!cod4_strcasecmp(name, "objective_delete")) {
                ob->active = 0;
                if (g->imp && g->imp->api_version >= 8 && g->imp->objective_update)
                    g->imp->objective_update(g->eng, id, NULL);
            } else {
                if (!ob->active) {
                    memset(ob, 0, sizeof(*ob));
                    ob->active = 1;
                    ob->value.team = -1;
                    ob->value.entity = -1;
                }
                if (!cod4_strcasecmp(name, "objective_add")) {
                    if (argc >= 2 && args[1].kind == GSC_NATIVE_STRING)
                        ob->value.state = !cod4_strcasecmp(args[1].text, "active") || !cod4_strcasecmp(args[1].text, "current") ? 1 :
                                          !cod4_strcasecmp(args[1].text, "done") ? 2 : 0;
                    if (argc >= 3 && args[2].kind == GSC_NATIVE_VECTOR) {
                        ob->value.position[0] = (float)args[2].vector[0];
                        ob->value.position[1] = (float)args[2].vector[1];
                        ob->value.position[2] = (float)args[2].vector[2];
                    }
                    if (argc >= 4 && args[3].kind == GSC_NATIVE_STRING && args[3].text)
                        snprintf(ob->icon, sizeof(ob->icon), "%s", args[3].text);
                } else if (!cod4_strcasecmp(name, "objective_state") && argc >= 2 && args[1].kind == GSC_NATIVE_STRING) {
                    ob->value.state = !cod4_strcasecmp(args[1].text, "active") || !cod4_strcasecmp(args[1].text, "current") ? 1 :
                                      !cod4_strcasecmp(args[1].text, "done") ? 2 : 0;
                } else if (!cod4_strcasecmp(name, "objective_position") && argc >= 2 && args[1].kind == GSC_NATIVE_VECTOR) {
                    ob->value.position[0] = (float)args[1].vector[0];
                    ob->value.position[1] = (float)args[1].vector[1];
                    ob->value.position[2] = (float)args[1].vector[2];
                    ob->value.entity = -1;
                } else if (!cod4_strcasecmp(name, "objective_icon") && argc >= 2 && args[1].kind == GSC_NATIVE_STRING && args[1].text) {
                    snprintf(ob->icon, sizeof(ob->icon), "%s", args[1].text);
                } else if (!cod4_strcasecmp(name, "objective_team") && argc >= 2 && args[1].kind == GSC_NATIVE_STRING) {
                    ob->value.team = !cod4_strcasecmp(args[1].text, "allies") ? 0 :
                                     !cod4_strcasecmp(args[1].text, "axis") ? 1 : -1;
                } else if (!cod4_strcasecmp(name, "objective_onentity") && argc >= 2 && args[1].kind == GSC_NATIVE_ENTITY) {
                    ob->value.entity = args[1].integer >= 0 ? args[1].integer : -1;
                } else if (!cod4_strcasecmp(name, "objective_current")) {
                    ob->value.state = 1;
                }
                ob->value.icon = ob->icon;
                if (g->imp && g->imp->api_version >= 8 && g->imp->objective_update)
                    g->imp->objective_update(g->eng, id, &ob->value);
            }
        }
        return 1;
    }
    if (has_receiver && (!cod4_strcasecmp(name, "detachall") ||
                         !cod4_strcasecmp(name, "detach") ||
                         !cod4_strcasecmp(name, "attach") ||
                         !cod4_strcasecmp(name, "delete") ||
                         !cod4_strcasecmp(name, "hide") ||
                         !cod4_strcasecmp(name, "show") ||
                         !cod4_strcasecmp(name, "solid") ||
                         !cod4_strcasecmp(name, "notsolid") ||
                         !cod4_strcasecmp(name, "setcontents") ||
                         !cod4_strcasecmp(name, "triggerenable") ||
                         !cod4_strcasecmp(name, "enablelinkto") ||
                         !cod4_strcasecmp(name, "linkto") ||
                         !cod4_strcasecmp(name, "unlink") ||
                         !cod4_strcasecmp(name, "setcursorhint") ||
                         !cod4_strcasecmp(name, "sethintstring") ||
                         !cod4_strcasecmp(name, "makeusable") ||
                         !cod4_strcasecmp(name, "makeunusable") ||
                         !cod4_strcasecmp(name, "setmodel") ||
                         !cod4_strcasecmp(name, "switchtooffhand") ||
                         !cod4_strcasecmp(name, "setoffhandsecondaryclass") ||
                         !cod4_strcasecmp(name, "logstring")))
        return 1;
    if (has_receiver && !cod4_strcasecmp(name, "getentitynumber")) {
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = client >= 0 ? client : receiver; }
        return 1;
    }
    if (has_receiver && !cod4_strcasecmp(name, "getattachsize")) {
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = 0; }
        return 1;
    }
    if (has_receiver && (!cod4_strcasecmp(name, "getattachmodelname") || !cod4_strcasecmp(name, "getattachtagname"))) {
        if (result) { result->kind = GSC_NATIVE_STRING; result->text = ""; }
        return 1;
    }
    if (has_receiver && !cod4_strcasecmp(name, "istouching")) {
        int touching = 0;
        if (argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY) {
            float a[3] = {0, 0, 0}, b[3] = {0, 0, 0};
            int ok_a = 0, ok_b = 0;
            int ent_a = receiver, ent_b = args[0].integer;
            int ca = gsc_client(ent_a), cb = gsc_client(ent_b);
            hxSGPlayerView va, vb;
            if (ca >= 0 && ca < COD4_MAX_CLIENTS && g->imp && g->imp->player_view && g->imp->player_view(g->eng, ca, &va)) {
                a[0] = va.origin[0]; a[1] = va.origin[1]; a[2] = va.origin[2]; ok_a = 1;
            } else if (ent_a >= 0 && g->imp && g->imp->entity_transform && g->imp->entity_transform(g->eng, ent_a, NULL, NULL, a, NULL)) {
                ok_a = 1;
            }
            if (cb >= 0 && cb < COD4_MAX_CLIENTS && g->imp && g->imp->player_view && g->imp->player_view(g->eng, cb, &vb)) {
                b[0] = vb.origin[0]; b[1] = vb.origin[1]; b[2] = vb.origin[2]; ok_b = 1;
            } else if (ent_b >= 0 && g->imp && g->imp->entity_transform && g->imp->entity_transform(g->eng, ent_b, NULL, NULL, b, NULL)) {
                ok_b = 1;
            }
            if (ok_a && ok_b) {
                float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
                if (dx * dx + dy * dy + dz * dz <= 96.f * 96.f) touching = 1;
            }
        }
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = touching; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "issplitscreen")) {
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = 0; }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "println") || !cod4_strcasecmp(name, "logprint"))) {
        if (argc >= 1) sg_print(g, gsc_arg_text(&args[0], num, sizeof(num)));
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "makedvarserverinfo")) {
        const char* def = argc >= 2 ? gsc_arg_text(&args[1], num, sizeof(num)) : "";
        if (argc < 1 || args[0].kind != GSC_NATIVE_STRING) return -1;
        if (g->imp && g->imp->api_version >= 9 && g->imp->cvar_serverinfo)
            return g->imp->cvar_serverinfo(g->eng, args[0].text, def) ? 1 : -1;
        sg_cvar_set(g, args[0].text, def);
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "precachestring") ||
                          !cod4_strcasecmp(name, "precachestatusicon") ||
                          !cod4_strcasecmp(name, "precacheheadicon") ||
                          !cod4_strcasecmp(name, "precacherumble") ||
                          !cod4_strcasecmp(name, "precacheshellshock") ||
                          !cod4_strcasecmp(name, "precachelocationselector") ||
                          !cod4_strcasecmp(name, "precachemodel") ||
                          !cod4_strcasecmp(name, "precachesound") ||
                          !cod4_strcasecmp(name, "precacheshader") ||
                          !cod4_strcasecmp(name, "precacheitem"))) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
            if (!cod4_strcasecmp(name, "precachestring") && g->imp && g->imp->precache_text)
                g->imp->precache_text(g->eng, args[0].text);
            else if (!cod4_strcasecmp(name, "precachemodel"))
                gsc_precache_ok(g, HX_PRECACHE_MODEL, args[0].text);
            else if (!cod4_strcasecmp(name, "precacheitem"))
                gsc_precache_ok(g, HX_PRECACHE_WEAPON, args[0].text);
            else if (!cod4_strcasecmp(name, "precacherumble") ||
                     !cod4_strcasecmp(name, "precacheshellshock") ||
                     !cod4_strcasecmp(name, "precachestatusicon") ||
                     !cod4_strcasecmp(name, "precacheheadicon") ||
                     !cod4_strcasecmp(name, "precachelocationselector"))
                return 1;
            else
                gsc_precache_ok(g, HX_PRECACHE_SHADER, args[0].text);
        }
        return 1;
    }
    if (has_receiver && (!cod4_strcasecmp(name, "playlocalsound") || !cod4_strcasecmp(name, "playsound"))) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text[0] &&
            g->imp && g->imp->fx_sound) {
            g->imp->fx_sound(g->eng, args[0].text, 0.f, 0.f, 0.f);
        }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "spawn")) {
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = 0; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "obituary")) {
        int vic = (argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY && args[0].integer <= -3) ? (-3 - args[0].integer) : -1;
        int att = (argc >= 2 && args[1].kind == GSC_NATIVE_ENTITY && args[1].integer <= -3) ? (-3 - args[1].integer) : -1;
        const char* w = (argc >= 3 && args[2].kind == GSC_NATIVE_STRING && args[2].text) ? args[2].text : "none";
        if (vic >= 0 && g->imp && g->imp->api_version >= 12 && g->imp->player_obituary)
            g->imp->player_obituary(g->eng, vic, att, w);
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "precachemenu")) {
        int menu_ok;
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING) {
            sg_print(g, "sgame diag: precachemenu rejected: argc/kind mismatch");
            return -1;
        }
        menu_ok = g->imp && g->imp->api_version >= 9 && g->imp->precache_menu
                      ? g->imp->precache_menu(g->eng, args[0].text) : 1;
        if (!menu_ok) {
            char msg[256];
            snprintf(msg, sizeof(msg), "sgame diag: precachemenu rejected by engine: '%s'",
                     args[0].text);
            sg_print(g, msg);
        }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "tablelookup") ||
                          !cod4_strcasecmp(name, "tablelookupistring")))
        return gsc_table_lookup(g, args, argc, result);
    if (!has_receiver && !cod4_strcasecmp(name, "setteamscore")) {
        int team, value;
        if (argc < 2 || args[0].kind != GSC_NATIVE_STRING) return -1;
        team = !cod4_strcasecmp(args[0].text, "allies") ? 0 : !cod4_strcasecmp(args[0].text, "axis") ? 1 : -1;
        value = (int)gsc_arg_num(&args[1]);
        if (team < 0) return -1;
        if (g->imp && g->imp->team_score) g->imp->team_score(g->eng, team, &value, NULL);
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "setclientnamemode")) {
        if (g->imp && g->imp->client_name_mode) g->imp->client_name_mode(g->eng, 0);
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "setarchive")) {
        if (argc >= 1 && g->imp && g->imp->snapshot_archive)
            g->imp->snapshot_archive(g->eng, args[0].kind == GSC_NATIVE_INT ? args[0].integer : 0);
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "exitlevel")) {
        if (g->imp && g->imp->request_map) g->imp->request_map(g->eng, NULL);
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "resettimeout"))
        return argc == 0 ? 1 : -1;
    if (!has_receiver && !cod4_strcasecmp(name, "setmapcenter"))
        return argc >= 1 && args[0].kind == GSC_NATIVE_VECTOR ? 1 : -1;
    if (!has_receiver && !cod4_strcasecmp(name, "setgameendtime"))
        return argc >= 1 ? 1 : -1;
    if (!has_receiver && !cod4_strcasecmp(name, "getnorthyaw")) {
        if (result) { result->kind = GSC_NATIVE_FLOAT; result->number = 0; }
        return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "setminimap"))
        return argc >= 5 ? 1 : -1;
    if (!has_receiver && !cod4_strcasecmp(name, "positionwouldtelefrag")) {
        double point[3];
        int i, j;
        if (argc != 1) return -1;
        if (args[0].kind == GSC_NATIVE_VECTOR) {
            for (i = 0; i < 3; ++i) point[i] = args[0].vector[i];
        } else if (args[0].kind == GSC_NATIVE_STRING && args[0].text) {
            if (sscanf(args[0].text, "%lf %lf %lf", &point[0], &point[1], &point[2]) != 3) return -1;
        } else return -1;
        if (result) { result->kind = GSC_NATIVE_INT; result->integer = 0; }
        for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
            hxSGPlayerView view;
            if (!g->players[i].connected || g->players[i].health <= 0) continue;
            if (!g->imp || !g->imp->player_view || !g->imp->player_view(g->eng, i, &view)) continue;
            for (j = 0; j < 3; ++j)
                if (fabs(point[j] - view.origin[j]) >= (j == 2 ? 70.0 : 30.0)) break;
            if (j == 3) {
                if (result) result->integer = 1;
                break;
            }
        }
        return 1;
    }
    if (!has_receiver && (!cod4_strcasecmp(name, "prof_begin") || !cod4_strcasecmp(name, "prof_end")))
        return 1;
    if (!has_receiver && !cod4_strcasecmp(name, "kick"))
        return argc >= 1 ? 1 : -1;
    if (!has_receiver && !cod4_strcasecmp(name, "isplayer")) {
        int who = (argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY) ? gsc_client(args[0].integer) : -1;
        if (result) {
            result->kind = GSC_NATIVE_INT;
            result->integer = (who >= 0 && who < COD4_MAX_CLIENTS && g->players[who].connected) ? 1 : 0;
        }
        return 1;
    }
    if (has_receiver && !cod4_strcasecmp(name, "stopshellshock"))
        return argc == 0 ? 1 : -1;
    if (has_receiver && !cod4_strcasecmp(name, "stoprumble"))
        return argc <= 1 ? 1 : -1;
    /* Host ABI has no model part-bit service. Accept the stock method so
       destructible threads keep running; a missing tag is a no-op on retail. */
    if (has_receiver && (!cod4_strcasecmp(name, "hidepart") || !cod4_strcasecmp(name, "showpart")))
        return argc >= 1 && args[0].kind == GSC_NATIVE_STRING ? 1 : -1;
    if (has_receiver && !cod4_strcasecmp(name, "setcandamage"))
        return argc >= 1 ? 1 : -1;
    if (!has_receiver && (!cod4_strcasecmp(name, "newhudelem") ||
                          !cod4_strcasecmp(name, "newclienthudelem") ||
                          !cod4_strcasecmp(name, "newteamhudelem"))) {
        for (slot = 0; slot < COD4_HUD_MAX; ++slot) if (!g->hud[slot].active) break;
        if (slot == COD4_HUD_MAX || g->hud_next >= INT_MAX - COD4_HUD_BASE) return -1;
        memset(&g->hud[slot], 0, sizeof(g->hud[slot]));
        g->hud[slot].active = 1;
        g->hud[slot].handle = ++g->hud_next;
        g->hud[slot].raw_scale = 1.f;
        g->hud[slot].value.client = -1;
        g->hud[slot].value.team = -1;
        g->hud[slot].value.scale = 0.55f;
        for (i = 0; i < 4; ++i) g->hud[slot].value.color[i] = 1;
        if (!cod4_strcasecmp(name, "newclienthudelem") && argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY)
            g->hud[slot].value.client = gsc_client(args[0].integer);
        gsc_hud_sync(g, slot);
        if (result) { result->kind = GSC_NATIVE_ENTITY; result->integer = COD4_HUD_BASE + g->hud[slot].handle; }
        return 1;
    }
    slot = gsc_hud_slot(g, receiver);
    if (has_receiver && slot >= 0) {
        Cod4Hud* h = &g->hud[slot];
        if (!cod4_strcasecmp(name, "destroy")) {
            h->active = 0;
            gsc_hud_sync(g, slot);
            return 1;
        }
        if (!cod4_strcasecmp(name, "settext") && argc >= 1) {
            snprintf(h->text, sizeof(h->text), "%s", gsc_arg_text(&args[0], num, sizeof(num)));
            h->shader[0] = 0;
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        if (!cod4_strcasecmp(name, "setshader") && argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
            snprintf(h->shader, sizeof(h->shader), "%s", args[0].text);
            if (argc >= 3) { h->value.width = (float)gsc_arg_num(&args[1]); h->value.height = (float)gsc_arg_num(&args[2]); }
            h->text[0] = 0;
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        if (!cod4_strcasecmp(name, "settimer") || !cod4_strcasecmp(name, "setvalue")) {
            snprintf(h->text, sizeof(h->text), "%s", argc ? gsc_arg_text(&args[0], num, sizeof(num)) : "0");
            return gsc_hud_sync(g, slot) ? 1 : -1;
        }
        if (!cod4_strcasecmp(name, "setpulsefx")) {
            int decay_start = (argc >= 2) ? (int)gsc_arg_num(&args[1]) : 2500;
            int decay_dur = (argc >= 3) ? (int)gsc_arg_num(&args[2]) : 1000;
            int life = decay_start + decay_dur;
            if (life < 1000) life = 1000;
            if (life > 8000) life = 8000;
            h->expire_ms = g->last_time_ms + life;
            return 1;
        }
        if (!cod4_strcasecmp(name, "fadeovertime") || !cod4_strcasecmp(name, "moveovertime") ||
            !cod4_strcasecmp(name, "scaleovertime"))
            return 1;
        return 0;
    }

    if (cod4_strcasecmp(name, "setexpfog") == 0) {
        if (argc >= 5) {
            g->perks.fog_start = (float)gsc_arg_num(&args[0]);
            g->perks.fog_halfway = (float)gsc_arg_num(&args[1]);
            g->perks.fog_color[0] = (float)gsc_arg_num(&args[2]);
            g->perks.fog_color[1] = (float)gsc_arg_num(&args[3]);
            g->perks.fog_color[2] = (float)gsc_arg_num(&args[4]);
            g->perks.fog_transition = (argc >= 6) ? (float)gsc_arg_num(&args[5]) : 0.f;
        }
        return 1;
    }
    if (cod4_strcasecmp(name, "visionsetnaked") == 0 || cod4_strcasecmp(name, "visionsetnight") == 0) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text &&
            !cod4_strcasecmp(name, "visionsetnaked")) {
            snprintf(g->perks.vision_naked, sizeof(g->perks.vision_naked), "%s", args[0].text);
        }
        return argc >= 1 ? 1 : -1;
    }
    if (cod4_strcasecmp(name, "setperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        cod4_perks_set_client(&g->perks, client >= 0 ? client : receiver, args[0].text);
        return 1;
    }
    if (cod4_strcasecmp(name, "unsetperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        cod4_perks_unset_client(&g->perks, client >= 0 ? client : receiver, args[0].text);
        return 1;
    }
    if (cod4_strcasecmp(name, "clearperks") == 0 && has_receiver) {
        cod4_perks_clear_client(&g->perks, client >= 0 ? client : receiver);
        return 1;
    }
    if (cod4_strcasecmp(name, "hasperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        if (result) {
            result->kind = GSC_NATIVE_INT;
            result->integer = cod4_perks_has_client(&g->perks, client >= 0 ? client : receiver, args[0].text);
        }
        return 1;
    }
    if (cod4_strcasecmp(name, "iprintln") == 0 || cod4_strcasecmp(name, "iprintlnbold") == 0) {
        int first = has_receiver ? client : 0, last = has_receiver ? client : COD4_MAX_CLIENTS - 1;
        if (argc < 1) return -1;
        for (i = first; i <= last; ++i)
            if (g->players[i].connected)
                gsc_ui(g, i, !cod4_strcasecmp(name, "iprintlnbold") ? 5 : 4,
                       gsc_arg_text(&args[0], num, sizeof(num)),
                       argc > 1 ? gsc_arg_text(&args[1], num2, sizeof(num2)) : "");
        return 1;
    }
    if (has_receiver && client >= 0 && client < COD4_MAX_CLIENTS) {
        if (!cod4_strcasecmp(name, "getentitynumber")) {
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = client; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "getguid")) {
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = 0; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "setrank"))
            return argc >= 1 ? 1 : -1;
        if (!cod4_strcasecmp(name, "updatedmscores") || !cod4_strcasecmp(name, "updatescores"))
            return 1;
        if (!cod4_strcasecmp(name, "isalive") || (!has_receiver && !cod4_strcasecmp(name, "isalive"))) {
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = g->players[client].health > 0; }
            return 1;
        }
        if ((!cod4_strcasecmp(name, "setclientcvar") || !cod4_strcasecmp(name, "setclientdvar")) && argc >= 2) {
            const char* key = args[0].kind == GSC_NATIVE_STRING ? args[0].text : "";
            const char* value = gsc_arg_text(&args[1], num, sizeof(num));
            int ui_ok;
            if (!cod4_strcasecmp(key, "g_scriptMainMenu")) {
                key = "ui_menu_session";
                value = "pause";
            }
            ui_ok = gsc_ui(g, client, 0, key, value);
            if (!ui_ok) { (void)name; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "setclientdvars")) {
            for (i = 0; i + 1 < argc; i += 2) {
                const char* key = args[i].kind == GSC_NATIVE_STRING ? args[i].text : "";
                const char* value;
                int ui_ok;
                if (args[i].kind != GSC_NATIVE_STRING) {
                    sg_print(g, "sgame diag: setclientdvars rejected: non-string key");
                    return -1;
                }
                if (!cod4_strcasecmp(key, "g_scriptMainMenu")) {
                key = "ui_menu_session";
                value = "pause";
            }
                value = gsc_arg_text(&args[i + 1], num, sizeof(num));
                ui_ok = gsc_ui(g, client, 0, key, value);
                (void)ui_ok;
            }
            return 1;
        }
        if (!cod4_strcasecmp(name, "openmenu") && argc >= 1 && args[0].kind == GSC_NATIVE_STRING)
            return gsc_ui(g, client, 1, args[0].text, "") ? 1 : -1;
        if (!cod4_strcasecmp(name, "closemenu") || !cod4_strcasecmp(name, "closeingamemenu"))
            return gsc_ui(g, client, argc ? 2 : 3, argc && args[0].kind == GSC_NATIVE_STRING ? args[0].text : "", "") ? 1 : -1;
        if (!cod4_strcasecmp(name, "closemenus"))
            return gsc_ui(g, client, 3, "", "") ? 1 : -1;
        if (!cod4_strcasecmp(name, "spawn") && argc >= 2) {
            float origin[3], angles[3];
            hxSGPlayerState st;
            if (args[0].kind == GSC_NATIVE_VECTOR) {
                for (i = 0; i < 3; ++i) origin[i] = (float)args[0].vector[i];
            } else if (args[0].kind == GSC_NATIVE_STRING && args[0].text &&
                       sscanf(args[0].text, "%f %f %f", &origin[0], &origin[1], &origin[2]) == 3) {
            } else return -1;
            if (args[1].kind == GSC_NATIVE_VECTOR) {
                for (i = 0; i < 3; ++i) angles[i] = (float)args[1].vector[i];
            } else if (args[1].kind == GSC_NATIVE_STRING && args[1].text &&
                       sscanf(args[1].text, "%f %f %f", &angles[0], &angles[1], &angles[2]) == 3) {
            } else {
                angles[0] = angles[1] = angles[2] = 0;
            }
            if (g->imp && g->imp->api_version >= 12 && g->imp->player_state) {
                memset(&st, 0, sizeof(st));
                st.mask = HX_PLAYER_STATE | HX_PLAYER_HEALTH;
                st.state = 1;
                st.health = 100;
                g->imp->player_state(g->eng, client, &st, NULL);
            }
            if (g->imp && g->imp->player_spawn) g->imp->player_spawn(g->eng, client, origin, angles);
            g->players[client].health = 100;
            if (g->players[client].team != COD4_TEAM_SPECTATOR)
                equip_player_loadout(g, client);
            return 1;
        }
        if ((!cod4_strcasecmp(name, "giveweapon") || !cod4_strcasecmp(name, "givemaxammo") ||
             !cod4_strcasecmp(name, "switchtoweapon") || !cod4_strcasecmp(name, "setspawnweapon")) &&
            argc >= 1 && args[0].kind == GSC_NATIVE_STRING && g->imp && g->imp->player_weapon) {
            char wname[96];
            int slot = 0;
            int op = !cod4_strcasecmp(name, "givemaxammo") ? HX_WEAPON_MAX_AMMO :
                     (!cod4_strcasecmp(name, "switchtoweapon") || !cod4_strcasecmp(name, "setspawnweapon")) ?
                     HX_WEAPON_SWITCH : HX_WEAPON_SLOT_SET;
            cod4_gsc_weapon_name(args[0].text, wname, sizeof(wname), &slot);
            if (wname[0]) {
                int rc = g->imp->player_weapon(g->eng, client, op, slot, wname, 0);
                if (rc < 0 && (op == HX_WEAPON_SLOT_SET || op == HX_WEAPON_SWITCH)) {
                    const Cod4ClassLoadout* cls = &kCod4Classes[g->players[client].class_index];
                    const char* fb = (slot == 2) ? cls->secondary : (slot == 3) ? cls->grenade : cls->primary;
                    if (fb) {
                        snprintf(wname, sizeof(wname), "%s", fb);
                        g->imp->player_weapon(g->eng, client, op, slot, wname, 0);
                    }
                }
                if (op == HX_WEAPON_SLOT_SET)
                    g->imp->player_weapon(g->eng, client, HX_WEAPON_MAX_AMMO, slot, wname, 0);
            }
            return 1;
        }
        if (!cod4_strcasecmp(name, "takeallweapons")) {
            if (g->imp && g->imp->player_take_weapons)
                g->imp->player_take_weapons(g->eng, client);
            return 1;
        }
        if (!cod4_strcasecmp(name, "getcurrentweapon")) {
            const char* cur = (g->imp && g->imp->player_weapon_name) ? g->imp->player_weapon_name(g->eng, client, -1) : "";
            if (cur && strncmp(cur, "cod4.", 5) == 0) cur += 5;
            if (result) { result->kind = GSC_NATIVE_STRING; result->text = cur ? cur : "none"; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "hasweapon") && argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
            char wname[96];
            int slot = 0, has = 0;
            cod4_gsc_weapon_name(args[0].text, wname, sizeof(wname), &slot);
            if (wname[0] && g->imp && g->imp->player_weapon)
                has = g->imp->player_weapon(g->eng, client, HX_WEAPON_HAS, slot, wname, 0) > 0;
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = has; }
            return 1;
        }
        if ((!cod4_strcasecmp(name, "setweaponammoclip") || !cod4_strcasecmp(name, "setweaponammostock")) &&
            argc >= 2 && args[0].kind == GSC_NATIVE_STRING && g->imp && g->imp->player_weapon) {
            char wname[96];
            int slot = 0;
            int op = !cod4_strcasecmp(name, "setweaponammoclip") ? HX_WEAPON_SET_CLIP : HX_WEAPON_SET_STOCK;
            cod4_gsc_weapon_name(args[0].text, wname, sizeof(wname), &slot);
            if (wname[0]) g->imp->player_weapon(g->eng, client, op, slot, wname, (int)gsc_arg_num(&args[1]));
            return 1;
        }
        if ((!cod4_strcasecmp(name, "getweaponammoclip") || !cod4_strcasecmp(name, "getweaponammostock")) &&
            argc >= 1 && args[0].kind == GSC_NATIVE_STRING) {
            char wname[96];
            int slot = 0, val = 0;
            int op = !cod4_strcasecmp(name, "getweaponammoclip") ? HX_WEAPON_GET_CLIP : HX_WEAPON_GET_STOCK;
            cod4_gsc_weapon_name(args[0].text, wname, sizeof(wname), &slot);
            if (wname[0] && g->imp && g->imp->player_weapon)
                val = g->imp->player_weapon(g->eng, client, op, slot, wname, 0);
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = val > 0 ? val : 0; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "finishplayerdamage")) {
            int att = (argc >= 2 && args[1].kind == GSC_NATIVE_ENTITY && args[1].integer <= -3) ? (-3 - args[1].integer) : -1;
            int dmg_amt = argc >= 3 ? (int)gsc_arg_num(&args[2]) : 0;
            if (dmg_amt > 0 && g->imp && g->imp->api_version >= 12 && g->imp->player_finish_damage)
                g->imp->player_finish_damage(g->eng, client, att, dmg_amt);
            return 1;
        }
        if (!cod4_strcasecmp(name, "cloneplayer")) {
            int clone_id = (g->imp && g->imp->api_version >= 12 && g->imp->player_clone)
                ? g->imp->player_clone(g->eng, client) : -1;
            if (result) { result->kind = GSC_NATIVE_ENTITY; result->integer = clone_id; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "suicide")) {
            if (g->imp && g->imp->api_version >= 12 && g->imp->player_finish_damage)
                g->imp->player_finish_damage(g->eng, client, client, 10000);
            return 1;
        }
        if (!cod4_strcasecmp(name, "setactionslot") || !cod4_strcasecmp(name, "allowads") ||
            !cod4_strcasecmp(name, "setorigin") || !cod4_strcasecmp(name, "setplayerangles") ||
            !cod4_strcasecmp(name, "setplayerteamrank"))
            return 1;
        if (!cod4_strcasecmp(name, "getstance")) {
            if (result) { result->kind = GSC_NATIVE_STRING; result->text = "stand"; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "isonground")) {
            if (result) { result->kind = GSC_NATIVE_INT; result->integer = 1; }
            return 1;
        }
        if (!cod4_strcasecmp(name, "getstat")) {
            int index = argc >= 1 ? (int)gsc_arg_num(&args[0]) : -1;
            if (result) {
                result->kind = GSC_NATIVE_INT;
                result->integer = (index >= 0 && index < 3500) ? g->players[client].stats[index] : 0;
            }
            return argc >= 1 ? 1 : -1;
        }
        if (!cod4_strcasecmp(name, "setstat")) {
            int index = argc >= 1 ? (int)gsc_arg_num(&args[0]) : -1;
            int value = argc >= 2 ? (int)gsc_arg_num(&args[1]) : 0;
            if (index < 0 || index >= 3500 || argc < 2) return -1;
            g->players[client].stats[index] = value;
            return 1;
        }
        if (!cod4_strcasecmp(name, "allowspectateteam") && argc == 2 &&
            args[0].kind == GSC_NATIVE_STRING) {
            int category = !cod4_strcasecmp(args[0].text, "allies") ? 0 :
                           !cod4_strcasecmp(args[0].text, "axis") ? 1 :
                           !cod4_strcasecmp(args[0].text, "freelook") ? 2 :
                           !cod4_strcasecmp(args[0].text, "none") ? 3 : -1;
            int allowed = args[1].kind == GSC_NATIVE_INT ? args[1].integer != 0 :
                          args[1].kind == GSC_NATIVE_FLOAT ? args[1].number != 0.0 : 0;
            if (category < 0) return -1;
            if (g->imp && g->imp->api_version >= 12 && g->imp->player_spectate_permission)
                return g->imp->player_spectate_permission(g->eng, client, category, allowed) ? 1 : -1;
            return 1;
        }
        if (!cod4_strcasecmp(name, "freezecontrols") || !cod4_strcasecmp(name, "disableweapons") ||
            !cod4_strcasecmp(name, "enableweapons") || !cod4_strcasecmp(name, "allowjump") ||
            !cod4_strcasecmp(name, "allowcrouch") || !cod4_strcasecmp(name, "allowprone") ||
            !cod4_strcasecmp(name, "allowsprint") || !cod4_strcasecmp(name, "setmovespeedscale") ||
            !cod4_strcasecmp(name, "setdepthoffield") || !cod4_strcasecmp(name, "setviewmodel") ||
            !cod4_strcasecmp(name, "setmodel"))
            return 1;
    }
    if (!has_receiver && !cod4_strcasecmp(name, "isalive") && argc >= 1 && args[0].kind == GSC_NATIVE_ENTITY) {
        int who = gsc_client(args[0].integer);
        if (result) {
            result->kind = GSC_NATIVE_INT;
            result->integer = (who >= 0 && who < COD4_MAX_CLIENTS) ? g->players[who].health > 0 : 0;
        }
        return 1;
    }
    return 0;
}

static int find_class_index(const char* name) {
    size_t i, nlen;
    if (!name || !*name) return -1;
    nlen = strlen(name);
    for (i = 0; i < sizeof(kCod4Classes) / sizeof(kCod4Classes[0]); ++i) {
        if (cod4_strcasecmp(kCod4Classes[i].id, name) == 0) return (int)i;
        if (strncmp(name, kCod4Classes[i].id, strlen(kCod4Classes[i].id)) == 0) return (int)i;
        if (nlen >= 3 && strncmp(kCod4Classes[i].id, name, nlen) == 0) return (int)i;
    }
    return -1;
}

static void equip_player_loadout(Cod4SGame* g, int client_num) {
    Cod4Player* p;
    const Cod4ClassLoadout* cls;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    p = &g->players[client_num];
    if (p->team == COD4_TEAM_SPECTATOR) return;
    g->perks.client_perks[client_num] = cod4_perk_defaults_for_class(p->class_index);
    if (!g->imp || g->imp->api_version < 12 || !g->imp->player_weapon) return;
    cls = &kCod4Classes[p->class_index];
    if (g->imp->player_take_weapons)
        g->imp->player_take_weapons(g->eng, client_num);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 0, cls->primary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 2, cls->secondary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 3, cls->grenade, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 0, cls->primary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 2, cls->secondary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 3, cls->grenade, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SWITCH, 0, cls->primary, 0);
}

static void apply_player_state(Cod4SGame* g, int client_num) {
    Cod4Player* p;
    hxSGPlayerState st;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    p = &g->players[client_num];
    if (!g->imp || g->imp->api_version < 12 || !g->imp->player_state) return;
    memset(&st, 0, sizeof(st));
    st.mask = HX_PLAYER_TEAM | HX_PLAYER_STATE | HX_PLAYER_SCORE | HX_PLAYER_DEATHS | HX_PLAYER_HEALTH | HX_PLAYER_SPECTATE;
    st.team = (int)p->team;
    st.state = (p->team == COD4_TEAM_SPECTATOR) ? 0 : 1;
    st.score = p->score;
    st.deaths = p->deaths;
    st.health = (p->team == COD4_TEAM_SPECTATOR) ? 0 : kCod4Classes[p->class_index].max_health;
    st.spectator = (p->team == COD4_TEAM_SPECTATOR) ? -1 : -1;
    g->imp->player_state(g->eng, client_num, &st, NULL);
    if (p->team != COD4_TEAM_SPECTATOR) {
        equip_player_loadout(g, client_num);
        gsc_ui(g, client_num, 0, "ui_menu_session", "pause");
    }
}

static void cod4_pick_spawn(Cod4SGame* g, float pos[3], float ang[3]) {
    static const char* const kClasses[] = { "mp_tdm_spawn", "mp_dm_spawn", "info_player_deathmatch", "info_player_start" };
    pos[0] = 0.f; pos[1] = 0.f; pos[2] = 64.f;
    ang[0] = ang[1] = ang[2] = 0.f;
    if (!g || !g->imp || g->imp->api_version < 4 || !g->imp->entity_find || !g->imp->entity_transform) return;
    for (int k = 0; k < 4; ++k) {
        int ids[64];
        int n = g->imp->entity_find(g->eng, "classname", kClasses[k], ids, 64);
        if (n > 0) {
            g->imp->entity_transform(g->eng, ids[0], NULL, NULL, pos, ang);
            pos[2] += 8.f;
            return;
        }
    }
}

static void assign_auto_team(Cod4SGame* g, int client_num) {
    int allies = 0, axis = 0, i;
    if (!g->is_team_mode) {
        g->players[client_num].team = COD4_TEAM_ALLIES;
        return;
    }
    for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
        if (!g->players[i].connected || i == client_num) continue;
        if (g->players[i].team == COD4_TEAM_ALLIES) allies++;
        else if (g->players[i].team == COD4_TEAM_AXIS) axis++;
    }
    g->players[client_num].team = (allies <= axis) ? COD4_TEAM_ALLIES : COD4_TEAM_AXIS;
}

static void try_start_gsc(Cod4SGame* g, const char* path) {
    char* src = NULL;
    size_t sz = 0;
    if (!g->gsc || !path) return;
    if (!gsc_read_file_cb(g, path, &src, &sz)) return;
    if (gsc_runtime_start(g->gsc, path, src, sz, "main", -1)) {
        g->gsc_loaded = 1;
    }
    free(src);
}

static void cod4_sg_init(hxServerGame* self, hxSGEngine* eng, hxSGImports* imp,
                         const char* map_name, int restart) {
    Cod4SGame* g = (Cod4SGame*)self;
    GscHost host;
    const char* gt;
    char path[160];

    (void)restart;
    g->eng = eng;
    g->imp = imp;
    g->match_ended = 0;
    g->team_scores[0] = g->team_scores[1] = g->team_scores[2] = 0;
    g->start_time_ms = 0;
    g->last_time_ms = 0;
    g->gsc_loaded = 0;
    g->gsc_errors = 0;
    cod4_perks_init(&g->perks);
    snprintf(g->map_name, sizeof(g->map_name), "%s", map_name ? map_name : "mp_killhouse");

    gt = sg_cvar_str(g, "g_gametype", "dm");
    /* Helix configs may say ffa/tdm; CoD4 uses dm/war. */
    if (!gt[0] || !cod4_strcasecmp(gt, "ffa")) gt = "dm";
    else if (!cod4_strcasecmp(gt, "tdm")) gt = "war";
    snprintf(g->gametype, sizeof(g->gametype), "%s", gt);
    if (cod4_strcasecmp(sg_cvar_str(g, "g_gametype", ""), g->gametype))
        sg_cvar_set(g, "g_gametype", g->gametype);
    g->is_team_mode = (cod4_strcasecmp(g->gametype, "dm") != 0);

    if (g->gsc) {
        gsc_runtime_destroy(g->gsc);
        g->gsc = NULL;
    }
    memset(&host, 0, sizeof(host));
    host.user = g;
    host.read_file = gsc_read_file_cb;
    host.get_cvar = gsc_get_cvar_cb;
    host.set_cvar = gsc_set_cvar_cb;
    host.error = gsc_error_cb;
    host.native_call = gsc_native_call_cb;
    host.native_field = gsc_native_field_cb;
    host.entity_find = gsc_find_cb;
    host.entity_key = gsc_key_cb;
    host.entity_state = gsc_state_cb;
    host.place_spawnpoint = gsc_place_spawnpoint;
    g->gsc = gsc_runtime_create(&host);
    g->gsc_owned = 0;
    memset(g->hud, 0, sizeof(g->hud));
    memset(g->objectives, 0, sizeof(g->objectives));
    g->hud_next = 0;
    g->precached_weapon_count = 0;

    if (g->gsc) {
        int pass;
        snprintf(path, sizeof(path), "maps/mp/gametypes/%s.gsc", g->gametype);
        try_start_gsc(g, path);
        if (!g->gsc_loaded && cod4_strcasecmp(g->gametype, "dm")) {
            char requested[32];
            snprintf(requested, sizeof(requested), "%s", g->gametype);
            snprintf(g->gametype, sizeof(g->gametype), "dm");
            try_start_gsc(g, "maps/mp/gametypes/dm.gsc");
            if (g->gsc_loaded) {
                sg_cvar_set(g, "g_gametype", g->gametype);
                g->is_team_mode = 0;
            } else {
                snprintf(g->gametype, sizeof(g->gametype), "%s", requested);
            }
        }
        snprintf(path, sizeof(path), "maps/mp/%s.gsc", g->map_name);
        try_start_gsc(g, path);
        if (g->gsc_loaded) {
            gsc_runtime_start_gametype(g->gsc);
            for (pass = 0; pass < 32; ++pass) {
                int used = gsc_runtime_tick(g->gsc, 0, 200000);
                if (!gsc_runtime_loading_pending(g->gsc) || !used) break;
            }
            g->gsc_owned = gsc_runtime_level_function(g->gsc, "callbackPlayerConnect")[0] != 0;
            if (g->gsc_owned && g->imp && g->imp->api_version >= 12 && g->imp->script_player_rules)
                g->imp->script_player_rules(g->eng, 1);
        }
    }

    if (g->precached_weapon_count == 0) {
        static const char* const kExtraDefaultWeapons[] = {
            "m16_gl_mp", "winchester1200_mp", "colt45_mp"
        };
        size_t ci;
        for (ci = 0; ci < sizeof(kCod4Classes) / sizeof(kCod4Classes[0]); ++ci) {
            cod4_precache_weapon_viewhands(g, kCod4Classes[ci].primary);
            cod4_precache_weapon_viewhands(g, kCod4Classes[ci].secondary);
            cod4_precache_weapon_viewhands(g, kCod4Classes[ci].grenade);
        }
        for (ci = 0; ci < sizeof(kExtraDefaultWeapons) / sizeof(kExtraDefaultWeapons[0]); ++ci) {
            cod4_precache_weapon_viewhands(g, kExtraDefaultWeapons[ci]);
        }
    }

    sg_cvar_set(g, "ui_cod4_gametype", g->gametype);
    sg_print(g, "CoD4 server game initialized");
}

static void cod4_sg_shutdown(hxServerGame* self, int restart) {
    Cod4SGame* g = (Cod4SGame*)self;
    (void)restart;
    if (g->gsc) {
        gsc_runtime_destroy(g->gsc);
        g->gsc = NULL;
    }
    g->gsc_owned = 0;
    if (g->imp && g->imp->api_version >= 12 && g->imp->script_player_rules)
        g->imp->script_player_rules(g->eng, 0);
}

static void cod4_sg_player_killed(hxServerGame* self, int victim, int attacker, int damage);

static void cod4_sg_run_frame(hxServerGame* self, int level_time_ms) {
    Cod4SGame* g = (Cod4SGame*)self;
    int timelimit_min;
    if (g->start_time_ms == 0) g->start_time_ms = level_time_ms;
    g->last_time_ms = level_time_ms;
    {
        int hi;
        for (hi = 0; hi < COD4_HUD_MAX; ++hi) {
            if (g->hud[hi].active && g->hud[hi].expire_ms > 0 && level_time_ms >= g->hud[hi].expire_ms) {
                g->hud[hi].value.color[3] = 0.f;
                g->hud[hi].expire_ms = 0;
                gsc_hud_sync(g, hi);
            }
        }
    }
    if (g->imp && g->imp->api_version >= 12 && g->imp->player_state) {
        int i;
        for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
            hxSGPlayerState cur;
            if (!g->players[i].connected ||
                g->players[i].team == COD4_TEAM_NONE ||
                g->players[i].team == COD4_TEAM_SPECTATOR ||
                g->players[i].health <= 0)
                continue;
            memset(&cur, 0, sizeof(cur));
            if (g->imp->player_state(g->eng, i, NULL, &cur) && cur.state == 1 && cur.health <= 0) {
                g->players[i].health = 0;
                cod4_sg_player_killed(self, i, -1, 100);
            }
        }
    }
    if (g->gsc && g->gsc_loaded && gsc_runtime_threads(g->gsc) > 0) {
        int i;
        for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
            if (!g->players[i].begin_pending) continue;
            if (!gsc_runtime_is_waiting(g->gsc, -3 - i, "begin")) continue;
            g->players[i].begin_pending = 0;
            gsc_runtime_notify(g->gsc, -3 - i, "begin", NULL, 0);
        }
        /* One script thread error stops that thread. Other threads keep running. */
        gsc_runtime_tick(g->gsc, level_time_ms, 50000);
    }
    if (g->imp && g->imp->api_version >= 12 && g->imp->player_weapon_name && g->imp->player_state) {
        int i;
        for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
            hxSGPlayerState cur;
            const char* cur_w;
            if (!g->players[i].connected ||
                g->players[i].team == COD4_TEAM_NONE ||
                g->players[i].team == COD4_TEAM_SPECTATOR)
                continue;
            memset(&cur, 0, sizeof(cur));
            if (!g->imp->player_state(g->eng, i, NULL, &cur) || cur.state != 1 || cur.health <= 0)
                continue;
            cur_w = g->imp->player_weapon_name(g->eng, i, -1);
            if (!cur_w || !cur_w[0] || cod4_strcasecmp(cur_w, "none") == 0) {
                equip_player_loadout(g, i);
            }
        }
    }
    if (!g->gsc_owned && !g->match_ended) {
        const char* tl_var = g->is_team_mode ? "scr_tdm_timelimit" : "scr_dm_timelimit";
        timelimit_min = sg_cvar_int(g, tl_var, 10);
        if (timelimit_min > 0 && (level_time_ms - g->start_time_ms) >= timelimit_min * 60000) {
            g->match_ended = 1;
            sg_print(g, "CoD4 match time limit reached");
        }
    }
}

static int cod4_sg_client_connect(hxServerGame* self, int client_num, const char* user_info) {
    Cod4SGame* g = (Cod4SGame*)self;
    (void)user_info;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return 1;
    memset(&g->players[client_num], 0, sizeof(g->players[client_num]));
    g->players[client_num].connected = 1;
    g->players[client_num].class_index = 0;
    cod4_stats_fresh(&g->players[client_num]);
    snprintf(g->players[client_num].name, sizeof(g->players[client_num].name), "Player%d", client_num);
    snprintf(g->players[client_num].sessionteam, sizeof(g->players[client_num].sessionteam), "spectator");
    snprintf(g->players[client_num].sessionstate, sizeof(g->players[client_num].sessionstate), "dead");
    if (g->gsc_owned && g->gsc) {
        if (g->imp && g->imp->script_player_rules) g->imp->script_player_rules(g->eng, 1);
        if (g->imp && g->imp->player_set_team) g->imp->player_set_team(g->eng, client_num, -1);
        g->players[client_num].connecting = 1;
        gsc_runtime_call_level(g->gsc, "callbackPlayerConnect", -3 - client_num, NULL, 0);
        gsc_runtime_tick(g->gsc, g->last_time_ms, 200000);
        g->players[client_num].connecting = 0;
    }
    return 0;
}

static void cod4_sg_client_begin(hxServerGame* self, int client_num) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    g->players[client_num].began = 1;
    if (g->gsc_owned && g->gsc) {
        g->players[client_num].begin_pending = 1;
        if (gsc_runtime_is_waiting(g->gsc, -3 - client_num, "begin")) {
            g->players[client_num].begin_pending = 0;
            gsc_runtime_notify(g->gsc, -3 - client_num, "begin", NULL, 0);
            gsc_runtime_tick(g->gsc, g->last_time_ms, 200000);
        }
        return;
    }
    if (g->players[client_num].team == COD4_TEAM_NONE) {
        assign_auto_team(g, client_num);
    }
    apply_player_state(g, client_num);
    equip_player_loadout(g, client_num);
}

static void cod4_sg_client_disconnect(hxServerGame* self, int client_num) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    if (g->gsc_owned && g->gsc && gsc_runtime_level_function(g->gsc, "callbackPlayerDisconnect")[0]) {
        gsc_runtime_call_level(g->gsc, "callbackPlayerDisconnect", -3 - client_num, NULL, 0);
        gsc_runtime_tick(g->gsc, g->last_time_ms, 50000);
        gsc_runtime_forget_entity(g->gsc, -3 - client_num);
    }
    memset(&g->players[client_num], 0, sizeof(g->players[client_num]));
}

/* CoD4 MP rank XP table (1-based level 1..55 -> min XP). */
static const int kCod4RankXp[55] = {
    0, 30, 120, 270, 480, 750, 1080, 1470, 1920, 2430,
    3000, 3650, 4380, 5190, 6080, 7050, 8100, 9230, 10440, 11730,
    13100, 14550, 16080, 17690, 19380, 21150, 23000, 24930, 26940, 29030,
    31240, 33570, 36020, 38590, 41280, 44090, 47020, 50070, 53240, 56530,
    59940, 63470, 67120, 70890, 74780, 78790, 82920, 87170, 91540, 96030,
    100640, 105370, 110220, 115190, 120280
};

static int cod4_class_required_level(int idx) {
    if (idx == 3) return 2; /* demolitions */
    if (idx == 4) return 3; /* sniper */
    return 1;               /* assault, specops, heavygunner */
}

static int cod4_player_level(const Cod4Player* p) {
    int lvl = p ? (p->stats[252] + 1) : 1;
    if (lvl < 1) lvl = 1;
    if (lvl > 55) lvl = 55;
    return lvl;
}

static int cod4_class_is_unlocked(const Cod4Player* p, int idx) {
    int req = cod4_class_required_level(idx);
    if (!p || idx < 0) return 0;
    if (cod4_player_level(p) >= req) return 1;
    if (idx == 3 && p->stats[259] >= 2) return 1;
    if (idx == 4 && p->stats[258] >= 2) return 1;
    return 0;
}

static void cod4_apply_level_unlocks(Cod4Player* p, int level) {
    int i;
    if (!p) return;
    if (level >= 2) p->stats[259] = 2; /* demolitions */
    if (level >= 3) p->stats[258] = 2; /* sniper */
    if (level >= 4) p->stats[260] = 2; /* feature_cac */
    if (level >= 5) p->stats[261] = 2; /* feature_challenges */
    if (level >= 12) p->stats[262] = 2; /* feature_clantag */
    if (level >= 3) {
        for (i = 3000; i <= 3081; ++i) p->stats[i] |= 1;
    }
}

static void cod4_award_xp(Cod4SGame* g, int client_num, int xp_gain) {
    Cod4Player* p;
    int old_lvl, new_lvl, xp, r;
    if (!g || client_num < 0 || client_num >= COD4_MAX_CLIENTS || xp_gain <= 0) return;
    p = &g->players[client_num];
    old_lvl = cod4_player_level(p);
    xp = p->stats[2301] + xp_gain;
    if (xp > kCod4RankXp[54]) xp = kCod4RankXp[54];
    p->stats[2301] = xp;
    new_lvl = 1;
    for (r = 54; r >= 0; --r) {
        if (xp >= kCod4RankXp[r]) { new_lvl = r + 1; break; }
    }
    p->stats[252] = new_lvl - 1;
    if (new_lvl > old_lvl) {
        char msg[128];
        cod4_apply_level_unlocks(p, new_lvl);
        snprintf(msg, sizeof(msg), "PROMOTED! Level %d", new_lvl);
        gsc_ui(g, client_num, 5, msg, "");
        sg_print(g, msg);
    }
}

static int cod4_sg_client_command(hxServerGame* self, int client_num, const char* cmd) {
    Cod4SGame* g = (Cod4SGame*)self;
    Cod4Player* p;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS || !cmd) return 0;
    p = &g->players[client_num];
    if (!p->connected) return 0;

    if (strncmp(cmd, "team ", 5) == 0 || strncmp(cmd, "cod4_team ", 10) == 0) {
        const char* arg = (cmd[0] == 't') ? (cmd + 5) : (cmd + 10);
        if (cod4_strcasecmp(arg, "allies") == 0) p->team = COD4_TEAM_ALLIES;
        else if (cod4_strcasecmp(arg, "axis") == 0) p->team = COD4_TEAM_AXIS;
        else if (cod4_strcasecmp(arg, "spectator") == 0) p->team = COD4_TEAM_SPECTATOR;
        else assign_auto_team(g, client_num);
        if (p->team != COD4_TEAM_SPECTATOR && g->imp && g->imp->api_version >= 12 && g->imp->player_spawn) {
            float pos[3], ang[3];
            cod4_pick_spawn(g, pos, ang);
            g->imp->player_spawn(g->eng, client_num, pos, ang);
        }
        apply_player_state(g, client_num);
        gsc_ui(g, client_num, 2, "", "");
        return 1;
    }
    if (strncmp(cmd, "cod4_class ", 11) == 0) {
        int idx = find_class_index(cmd + 11);
        if (idx >= 0) {
            if (!cod4_class_is_unlocked(p, idx)) {
                char msg[128];
                snprintf(msg, sizeof(msg), "[COD4] Class '%s' locked (requires Level %d, current Level %d)",
                         kCod4Classes[idx].id, cod4_class_required_level(idx), cod4_player_level(p));
                gsc_ui(g, client_num, 5, msg, "");
                sg_print(g, msg);
                return 1;
            }
            p->class_index = idx;
            if (p->team == COD4_TEAM_NONE || p->team == COD4_TEAM_SPECTATOR)
                assign_auto_team(g, client_num);
            apply_player_state(g, client_num);
            if (g->imp && g->imp->api_version >= 12 && g->imp->player_spawn) {
                float pos[3], ang[3];
                cod4_pick_spawn(g, pos, ang);
                g->imp->player_spawn(g->eng, client_num, pos, ang);
            }
            equip_player_loadout(g, client_num);
            gsc_ui(g, client_num, 2, "", "");
            {
                char msg[96];
                snprintf(msg, sizeof(msg), "[COD4] Class set to %s (%s)",
                         kCod4Classes[idx].id, kCod4Classes[idx].primary);
                sg_print(g, msg);
            }
        }
        return 1;
    }
    if (strncmp(cmd, "class ", 6) == 0) {
        int idx = find_class_index(cmd + 6);
        if (idx >= 0) {
            if (!cod4_class_is_unlocked(p, idx)) {
                char msg[128];
                snprintf(msg, sizeof(msg), "[COD4] Class '%s' locked (requires Level %d, current Level %d)",
                         kCod4Classes[idx].id, cod4_class_required_level(idx), cod4_player_level(p));
                gsc_ui(g, client_num, 5, msg, "");
                sg_print(g, msg);
                return 1;
            }
            p->class_index = idx;
            apply_player_state(g, client_num);
            equip_player_loadout(g, client_num);
            return 1;
        }
        return 0;
    }
    if (strncmp(cmd, "perk ", 5) == 0) {
        const char* arg = cmd + 5;
        if (cod4_strcasecmp(arg, "clear") == 0) {
            cod4_perks_clear_client(&g->perks, client_num);
            return 1;
        }
        if (arg[0] == '-' && arg[1]) return cod4_perks_unset_client(&g->perks, client_num, arg + 1);
        return cod4_perks_set_client(&g->perks, client_num, arg);
    }
    if (cod4_strcasecmp(cmd, "perks") == 0) {
        char buf[300], list[256];
        cod4_perks_format_client(&g->perks, client_num, list, sizeof(list));
        snprintf(buf, sizeof(buf), "Perks[%d]: %s", client_num, list);
        sg_print(g, buf);
        return 1;
    }
    if (strncmp(cmd, "mr ", 3) == 0 || strncmp(cmd, "menuresponse ", 13) == 0) {
        /* CoD4 menu response: "mr <menu_id> <response>" or "menuresponse <menu> <response>" */
        const char* after = (cmd[1] == 'r') ? (cmd + 3) : (cmd + 13);
        const char* sp = strchr(after, ' ');
        if (sp && sp[1]) {
            char clean_resp[64];
            const char* raw = sp + 1;
            size_t rn = 0;
            int idx;
            while (*raw == ' ' || *raw == '"') raw++;
            while (raw[rn] && raw[rn] != '"' && raw[rn] != '\r' && raw[rn] != '\n' && rn + 1 < sizeof(clean_resp)) {
                clean_resp[rn] = raw[rn];
                rn++;
            }
            while (rn > 0 && clean_resp[rn - 1] == ' ') rn--;
            clean_resp[rn] = 0;
            idx = find_class_index(clean_resp);
            if (idx >= 0 && !cod4_class_is_unlocked(p, idx)) {
                char msg[128];
                snprintf(msg, sizeof(msg), "[COD4] Class '%s' locked (requires Level %d, current Level %d)",
                         kCod4Classes[idx].id, cod4_class_required_level(idx), cod4_player_level(p));
                gsc_ui(g, client_num, 5, msg, "");
                sg_print(g, msg);
                gsc_ui(g, client_num, 1, "pause", "");
                return 1;
            }
        }
        if (g->gsc_owned && g->gsc && sp && sp[1]) {
            char menu_name[64];
            size_t mlen = (size_t)(sp - after);
            if (mlen >= sizeof(menu_name)) mlen = sizeof(menu_name) - 1;
            memcpy(menu_name, after, mlen);
            menu_name[mlen] = 0;
            GscArgument event[2];
            memset(event, 0, sizeof(event));
            event[0].kind = event[1].kind = 3;
            event[0].text = menu_name[0] ? menu_name : "team_marinesopfor";
            event[1].text = sp + 1;
            gsc_runtime_notify(g->gsc, -3 - client_num, "menuresponse", event, 2);
            gsc_runtime_tick(g->gsc, g->last_time_ms, 20000);
        }
        if (sp && sp[1]) {
            char clean_resp[64];
            const char* raw = sp + 1;
            size_t rn = 0;
            while (*raw == ' ' || *raw == '"') raw++;
            while (raw[rn] && raw[rn] != '"' && raw[rn] != '\r' && raw[rn] != '\n' && rn + 1 < sizeof(clean_resp)) {
                clean_resp[rn] = raw[rn];
                rn++;
            }
            while (rn > 0 && clean_resp[rn - 1] == ' ') rn--;
            clean_resp[rn] = 0;
            const char* resp = clean_resp;
            int idx;
            if (cod4_strcasecmp(resp, "allies") == 0 ||
                cod4_strcasecmp(resp, "axis") == 0 ||
                cod4_strcasecmp(resp, "autoassign") == 0) {
                if (cod4_strcasecmp(resp, "allies") == 0) p->team = COD4_TEAM_ALLIES;
                else if (cod4_strcasecmp(resp, "axis") == 0) p->team = COD4_TEAM_AXIS;
                else assign_auto_team(g, client_num);
                gsc_ui(g, client_num, 2, "", "");
                gsc_ui(g, client_num, 1, "pause", "");
                return 1;
            }
            if (cod4_strcasecmp(resp, "spectator") == 0) {
                p->team = COD4_TEAM_SPECTATOR;
                apply_player_state(g, client_num);
                return 1;
            }
            idx = find_class_index(resp);
            if (idx >= 0) {
                p->class_index = idx;
                if (p->team == COD4_TEAM_NONE || p->team == COD4_TEAM_SPECTATOR)
                    assign_auto_team(g, client_num);
                apply_player_state(g, client_num);
                if (g->imp && g->imp->api_version >= 12 && g->imp->player_spawn) {
                    float pos[3], ang[3];
                    cod4_pick_spawn(g, pos, ang);
                    g->imp->player_spawn(g->eng, client_num, pos, ang);
                }
                equip_player_loadout(g, client_num);
                gsc_ui(g, client_num, 2, "", "");
                return 1;
            }
        }
        return 1;
    }
    return 0;
}

static void cod4_sg_client_think(hxServerGame* self, int client_num, int cmd_msec,
                                 int forward, int right, int up,
                                 int angle_pitch, int angle_yaw, int angle_roll,
                                 int buttons, int weapon) {
    (void)self; (void)client_num; (void)cmd_msec;
    (void)forward; (void)right; (void)up;
    (void)angle_pitch; (void)angle_yaw; (void)angle_roll;
    (void)buttons; (void)weapon;
}

static void cod4_set_player_level(Cod4SGame* g, int client_num, int level) {
    Cod4Player* p;
    int rank, xp;
    char msg[128];
    if (!g || client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    if (level < 1) level = 1;
    if (level > 55) level = 55;
    p = &g->players[client_num];
    rank = level - 1;
    xp = kCod4RankXp[rank];
    p->stats[252] = rank;
    p->stats[2301] = xp;
    cod4_apply_level_unlocks(p, level);
    snprintf(msg, sizeof(msg), "[COD4] Level set to %d (rank=%d xp=%d)", level, rank, xp);
    sg_print(g, msg);
}

static int cod4_sg_console_command(hxServerGame* self, const char* cmd) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (!cmd) return 0;
    if (strncmp(cmd, "lvl ", 4) == 0 || strcmp(cmd, "lvl") == 0) {
        if (!sg_cvar_int(g, "sv_cheats", 0)) {
            sg_print(g, "[COD4] lvl requires devmap (sv_cheats 1)");
            return 1;
        }
        if (cmd[3] != ' ' || !cmd[4]) {
            sg_print(g, "Usage: lvl <1-55>");
            return 1;
        }
        cod4_set_player_level(g, 0, atoi(cmd + 4));
        return 1;
    }
    if (strncmp(cmd, "cod4_class ", 11) == 0 || strncmp(cmd, "cod4_team ", 10) == 0) {
        return cod4_sg_client_command(self, 0, cmd);
    }
    if (strcmp(cmd, "cod4_status") == 0) {
        char buf[192];
        snprintf(buf, sizeof(buf), "CoD4 map=%s gametype=%s gsc=%d allies=%d axis=%d",
                 g->map_name, g->gametype, g->gsc_loaded, g->team_scores[2], g->team_scores[1]);
        sg_print(g, buf);
        return 1;
    }
    if (strcmp(cmd, "fast_restart") == 0) {
        g->team_scores[1] = g->team_scores[2] = 0;
        g->match_ended = 0;
        g->start_time_ms = g->last_time_ms;
        if (g->imp && g->imp->api_version >= 15 && g->imp->request_transition) {
            g->imp->request_transition(g->eng, g->map_name, 0);
        }
        return 1;
    }
    return 0;
}

static int cod4_sg_player_damage_detail(hxServerGame* self, const hxSGDamage* dmg) {
    Cod4SGame* g = (Cod4SGame*)self;
    int amount;
    if (!dmg || dmg->victim < 0 || dmg->victim >= COD4_MAX_CLIENTS) return 0;
    if (g->match_ended) return 1; /* block damage after match end */
    if (g->is_team_mode && dmg->attacker >= 0 && dmg->attacker < COD4_MAX_CLIENTS &&
        dmg->attacker != dmg->victim &&
        g->players[dmg->attacker].team == g->players[dmg->victim].team &&
        sg_cvar_int(g, "scr_team_fftype", 0) == 0) {
        return 1; /* friendly fire off */
    }
    amount = cod4_perks_apply_damage(&g->perks, dmg->victim, dmg->attacker,
                                     dmg->amount, dmg->cause, dmg->hit_group,
                                     dmg->means, dmg->weapon);
    if (g->gsc_owned && g->gsc && gsc_runtime_level_function(g->gsc, "callbackPlayerDamage")[0]) {
        GscArgument args[10];
        const char* weap = (dmg->weapon && strncmp(dmg->weapon, "cod4.", 5) == 0) ? (dmg->weapon + 5) : (dmg->weapon ? dmg->weapon : "none");
        memset(args, 0, sizeof(args));
        args[0].kind = GSC_NATIVE_ENTITY; args[0].integer = dmg->inflictor;
        args[1].kind = GSC_NATIVE_ENTITY; args[1].integer = (dmg->attacker >= 0) ? (-3 - dmg->attacker) : -1;
        args[2].kind = GSC_NATIVE_INT;    args[2].integer = amount;
        args[3].kind = GSC_NATIVE_INT;    args[3].integer = dmg->flags;
        args[4].kind = GSC_NATIVE_STRING; args[4].text = (dmg->means && dmg->means[0]) ? dmg->means : "MOD_RIFLE_BULLET";
        args[5].kind = GSC_NATIVE_STRING; args[5].text = weap;
        args[6].kind = GSC_NATIVE_VECTOR; args[6].vector[0] = dmg->point[0]; args[6].vector[1] = dmg->point[1]; args[6].vector[2] = dmg->point[2];
        args[7].kind = GSC_NATIVE_VECTOR; args[7].vector[0] = dmg->direction[0]; args[7].vector[1] = dmg->direction[1]; args[7].vector[2] = dmg->direction[2];
        args[8].kind = GSC_NATIVE_STRING; args[8].text = (dmg->hit_location && dmg->hit_location[0]) ? dmg->hit_location : "torso_upper";
        args[9].kind = GSC_NATIVE_INT;    args[9].integer = 0;
        gsc_runtime_call_level(g->gsc, "callbackPlayerDamage", -3 - dmg->victim, args, 10);
        gsc_runtime_tick(g->gsc, g->last_time_ms, 50000);
        return 1;
    }
    if (g->imp && g->imp->api_version >= 15 && g->imp->player_damage_event) {
        hxSGDamage final_dmg = *dmg;
        final_dmg.amount = amount;
        g->imp->player_damage_event(g->eng, &final_dmg, 1);
        return 1;
    }
    return 0;
}

static int cod4_sg_player_damage(hxServerGame* self, int victim, int attacker, int damage) {
    hxSGDamage d;
    memset(&d, 0, sizeof(d));
    d.victim = victim;
    d.attacker = attacker;
    d.inflictor = attacker;
    d.amount = damage;
    return cod4_sg_player_damage_detail(self, &d);
}

static void cod4_sg_player_killed(hxServerGame* self, int victim, int attacker, int damage) {
    Cod4SGame* g = (Cod4SGame*)self;
    int scorelimit;
    (void)damage;
    if (victim >= 0 && victim < COD4_MAX_CLIENTS) {
        g->players[victim].deaths++;
        g->players[victim].killstreak = 0;
        if (g->imp && g->imp->api_version >= 12 && g->imp->player_obituary) {
            const char* w = (attacker >= 0 && attacker < COD4_MAX_CLIENTS && g->imp->player_weapon_name)
                ? g->imp->player_weapon_name(g->eng, attacker, -1) : "none";
            g->imp->player_obituary(g->eng, victim, attacker, w ? w : "none");
        }
        if (g->players[victim].team != COD4_TEAM_SPECTATOR &&
            g->imp && g->imp->api_version >= 12 && g->imp->player_spawn) {
            float pos[3], ang[3];
            cod4_pick_spawn(g, pos, ang);
            g->imp->player_spawn(g->eng, victim, pos, ang);
        }
        apply_player_state(g, victim);
    }
    if (attacker >= 0 && attacker < COD4_MAX_CLIENTS && attacker != victim) {
        Cod4Player* a = &g->players[attacker];
        int kill_xp = !cod4_strcasecmp(g->gametype, "sd") ? 50 : 10;
        a->score += g->is_team_mode ? 10 : 5;
        a->killstreak++;
        cod4_award_xp(g, attacker, kill_xp);
        if (g->is_team_mode && (a->team == COD4_TEAM_AXIS || a->team == COD4_TEAM_ALLIES)) {
            g->team_scores[a->team] += 10;
        }
        apply_player_state(g, attacker);
        if (a->killstreak == 3 || a->killstreak == 5 || a->killstreak == 7) {
            const char* reward = (a->killstreak == 3) ? "UAV" :
                                 (a->killstreak == 5) ? "Airstrike" : "Helicopter";
            char msg[128];
            snprintf(msg, sizeof(msg), "CoD4 killstreak %d: %s ready", a->killstreak, reward);
            sg_print(g, msg);
        }
        scorelimit = sg_cvar_int(g, g->is_team_mode ? "scr_tdm_scorelimit" : "scr_dm_scorelimit",
                                 g->is_team_mode ? 750 : 150);
        if (scorelimit > 0) {
            int top = g->is_team_mode ?
                (g->team_scores[2] > g->team_scores[1] ? g->team_scores[2] : g->team_scores[1]) :
                a->score;
            if (top >= scorelimit) {
                g->match_ended = 1;
                sg_print(g, "CoD4 match score limit reached");
            }
        }
    }
}

static void cod4_sg_player_killed_detail(hxServerGame* self, const hxSGDamage* dmg) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (!dmg) return;
    if (g->gsc_owned && g->gsc && dmg->victim >= 0 && dmg->victim < COD4_MAX_CLIENTS &&
        gsc_runtime_level_function(g->gsc, "callbackPlayerKilled")[0]) {
        GscArgument args[9];
        const char* weap = (dmg->weapon && strncmp(dmg->weapon, "cod4.", 5) == 0) ? (dmg->weapon + 5) : (dmg->weapon ? dmg->weapon : "none");
        memset(args, 0, sizeof(args));
        args[0].kind = GSC_NATIVE_ENTITY; args[0].integer = dmg->inflictor;
        args[1].kind = GSC_NATIVE_ENTITY; args[1].integer = (dmg->attacker >= 0) ? (-3 - dmg->attacker) : -1;
        args[2].kind = GSC_NATIVE_INT;    args[2].integer = dmg->amount;
        args[3].kind = GSC_NATIVE_STRING; args[3].text = (dmg->means && dmg->means[0]) ? dmg->means : "MOD_SUICIDE";
        args[4].kind = GSC_NATIVE_STRING; args[4].text = weap;
        args[5].kind = GSC_NATIVE_VECTOR; args[5].vector[0] = dmg->direction[0]; args[5].vector[1] = dmg->direction[1]; args[5].vector[2] = dmg->direction[2];
        args[6].kind = GSC_NATIVE_STRING; args[6].text = (dmg->hit_location && dmg->hit_location[0]) ? dmg->hit_location : "none";
        args[7].kind = GSC_NATIVE_INT;    args[7].integer = 0;
        args[8].kind = GSC_NATIVE_INT;    args[8].integer = 0;
        gsc_runtime_call_level(g->gsc, "callbackPlayerKilled", -3 - dmg->victim, args, 9);
        gsc_runtime_tick(g->gsc, g->last_time_ms, 50000);
    }
    cod4_sg_player_killed(self, dmg->victim, dmg->attacker, dmg->amount);
}

static int cod4_sg_drain_disconnects(hxServerGame* self, int max_virtual_ms) {
    (void)self;
    (void)max_virtual_ms;
    return 0;
}

static void cod4_sg_destroy(hxServerGame* self) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (!g) return;
    if (g->gsc) gsc_runtime_destroy(g->gsc);
    free(g);
}

COD4_SG_EXPORT hxServerGame* helix_sgame_create(void) {
    Cod4SGame* g = (Cod4SGame*)calloc(1, sizeof(Cod4SGame));
    if (!g) return NULL;
    g->api.api_version = HELIX_SGAME_API_VERSION;
    g->api.init = cod4_sg_init;
    g->api.shutdown = cod4_sg_shutdown;
    g->api.run_frame = cod4_sg_run_frame;
    g->api.client_connect = cod4_sg_client_connect;
    g->api.client_begin = cod4_sg_client_begin;
    g->api.client_disconnect = cod4_sg_client_disconnect;
    g->api.client_command = cod4_sg_client_command;
    g->api.client_think = cod4_sg_client_think;
    g->api.console_command = cod4_sg_console_command;
    g->api.destroy = cod4_sg_destroy;
    g->api.player_damage = cod4_sg_player_damage;
    g->api.player_killed = cod4_sg_player_killed;
    g->api.player_damage_detail = cod4_sg_player_damage_detail;
    g->api.player_killed_detail = cod4_sg_player_killed_detail;
    g->api.drain_disconnects = cod4_sg_drain_disconnects;
    return &g->api;
}
