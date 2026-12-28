/*
 * hxfs_cod — modular IAssetPlugin (archive, bsp, xmodel, xanim).
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Separate from src/cod2003, which is not developed further. format_name is
 * "cod" and the DLL is hxfs_cod. The game's gameinfo loads this plugin.
 */

#include "helix/fs/iasset_plugin.h"
#include "helix/game/ihost_facade.h"
#include "archive/archive.h"
#include "bsp/names.h"
#include "bsp/read.h"
#include "bsp/helix.h"
#include "xmodel/helix.h"
#include "xmodel/read.h"
#include "xanim/helix.h"
#include "sound/helix.h"
#include "ui/helix.h"
#include "gsc/helix.h"
#include "shader/helix.h"
#include "shader/read.h"
#include "bot/cod_nav.h"
#include "cache.h"
#include "emit.h"
#include "cod_util.h"
#include "savegame.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#if defined(_WIN32)
#define HXFS_EXPORT __declspec(dllexport)
#else
#define HXFS_EXPORT __attribute__((visibility("default")))
#endif

#ifdef _WIN32
#include <windows.h>
#ifndef GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
#define GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS 0x00000004
#define GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT 0x00000002
#endif
#else
#include <dlfcn.h>
#endif

typedef struct CodPlugin {
    hxAssetPlugin api;
    CodArchive* archive;
    unsigned loc_crc;
    int loc_loaded;
    CodLocTable* loc;
    CodShaderNotes* shaders;
    char player_body[160];
} CodPlugin;

static void reset_mount_state(CodPlugin* p) {
    if (!p) return;
    p->loc_crc = 0;
    p->loc_loaded = 0;
    ui_loc_table_clear(p->loc);
    shader_notes_clear(p->shaders);
    p->player_body[0] = '\0';
}

static void set_player_body(CodPlugin* p, const char* body) {
    if (!p) return;
    p->player_body[0] = '\0';
    if (!body || !body[0]) return;
    snprintf(p->player_body, sizeof(p->player_body), "%s", body);
}

/* models/player.obj follows this mount. Other gameplay names stay the shared lookup. */
static const char* gameplay_model(const CodPlugin* p, const char* name) {
    if (p && name && cod_strcasecmp(name, "models/player.obj") == 0 && p->player_body[0])
        return p->player_body;
    return cod_gameplay_xmodel(name);
}

static int cmp_str(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

static int read_file(const char* path, unsigned char** out, unsigned int* out_size) {
    FILE* f;
    long sz;
    unsigned char* data;
    if (!path || !out || !out_size) return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    sz = ftell(f);
    if (sz < 0) {
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    data = (unsigned char*)malloc((size_t)sz ? (size_t)sz : 1);
    if (!data) {
        fclose(f);
        return 0;
    }
    if (sz && fread(data, 1, (size_t)sz, f) != (size_t)sz) {
        free(data);
        fclose(f);
        return 0;
    }
    fclose(f);
    *out = data;
    *out_size = (unsigned int)sz;
    return 1;
}

static int add_path(CodPlugin* p, const char* path) {
    size_t len;
    if (!p || !p->archive || !path || !path[0]) return 0;
    len = strlen(path);
    if (len >= 4 && cod_strcasecmp(path + len - 4, ".bsp") == 0) {
        unsigned char* data = NULL;
        unsigned int sz = 0;
        const char* base;
        char vpath[256];
        int ok;
        if (!read_file(path, &data, &sz) || !bsp_read_valid(data, sz)) {
            free(data);
            return 0;
        }
        base = strrchr(path, '/');
        if (!base) base = strrchr(path, '\\');
        base = base ? base + 1 : path;
        /* mp_*.bsp is a multiplayer map. Other loose bsp files stay under maps/ and are not listed. */
        if (strncmp(base, "mp_", 3) == 0)
            snprintf(vpath, sizeof(vpath), "maps/mp/%s", base);
        else
            snprintf(vpath, sizeof(vpath), "maps/%s", base);
        ok = cod_archive_add_blob(p->archive, vpath, data, sz);
        free(data);
        return ok;
    }
    return cod_archive_add_zip(p->archive, path);
}

static int cod_open(hxAssetPlugin* self, const char* path) {
    CodPlugin* p = (CodPlugin*)self;
    if (!p || !p->archive) return 0;
    cod_archive_clear(p->archive);
    reset_mount_state(p);
    return add_path(p, path);
}

static int cod_open_many(hxAssetPlugin* self, const char** paths, int count) {
    CodPlugin* p = (CodPlugin*)self;
    int i, opened = 0;
    if (!p || !p->archive) return 0;
    cod_archive_clear(p->archive);
    reset_mount_state(p);
    if (!paths) return 0;
    for (i = 0; i < count; i++) {
        if (add_path(p, paths[i])) opened++;
    }
    return opened;
}

static int cod_open_dir(hxAssetPlugin* self, const char* dir_path) {
    CodPlugin* p = (CodPlugin*)self;
    if (!p || !p->archive || !dir_path || !dir_path[0]) return 0;
    cod_archive_clear(p->archive);
    reset_mount_state(p);
    return cod_archive_add_directory(p->archive, dir_path);
}

static int starts_ci(const char* s, const char* prefix);

static int ends_ci(const char* s, const char* ext) {
    size_t n, e;
    if (!s || !ext) return 0;
    n = strlen(s);
    e = strlen(ext);
    if (n < e) return 0;
    return cod_strcasecmp(s + n - e, ext) == 0;
}

/* Replaces the extension. Returns 0 when `name` already ends with `ext`. */
static int with_ext(const char* name, const char* ext, char* out, size_t cap) {
    const char* slash;
    const char* base;
    const char* dot;
    size_t stem, elen;
    if (!name || !ext || !out || cap == 0) return 0;
    slash = strrchr(name, '/');
    base = slash ? slash + 1 : name;
    dot = strrchr(base, '.');
    stem = dot ? (size_t)(dot - name) : strlen(name);
    elen = strlen(ext);
    if (stem + elen + 1 > cap) return 0;
    memcpy(out, name, stem);
    memcpy(out + stem, ext, elen + 1);
    return strcmp(out, name) != 0;
}

static const char* retail_skin_path(const char* name) {
    if (starts_ci(name, "textures/models/skins/")) return name + sizeof("textures/models/") - 1;
    if (starts_ci(name, "textures/skins/")) return name + sizeof("textures/") - 1;
    return name;
}

static int texture_alt_exists(const CodArchive* ar, const char* name) {
    char alt[512];
    const char* retail = retail_skin_path(name);
    if (retail != name && cod_archive_contains(ar, retail)) return 1;
    if (retail != name && texture_alt_exists(ar, retail)) return 1;
    if (with_ext(name, ".tga", alt, sizeof(alt)) && cod_archive_contains(ar, alt)) return 1;
    if (with_ext(name, ".dds", alt, sizeof(alt)) && cod_archive_contains(ar, alt)) return 1;
    if (with_ext(name, ".jpg", alt, sizeof(alt)) && cod_archive_contains(ar, alt)) return 1;
    return 0;
}

static int texture_source(const CodArchive* ar, const char* name, unsigned char** raw, unsigned int* rsz) {
    char alt[512];
    /* Exact names stay as stored. A renamed request prefers DDS: the engine decodes it. */
    if (cod_archive_read(ar, name, raw, rsz)) return 1;
    if (with_ext(name, ".dds", alt, sizeof(alt)) && cod_archive_read(ar, alt, raw, rsz)) return 1;
    if (with_ext(name, ".tga", alt, sizeof(alt)) && cod_archive_read(ar, alt, raw, rsz)) return 1;
    if (with_ext(name, ".jpg", alt, sizeof(alt)) && cod_archive_read(ar, alt, raw, rsz)) return 1;
    const char* retail = retail_skin_path(name);
    return retail != name && texture_source(ar, retail, raw, rsz);
}

static int map_token_ok(const char* map) {
    size_t i, n;
    if (!map || !map[0]) return 0;
    n = strlen(map);
    if (n > 64) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)map[i];
        if (c != '_' && !isalnum(c)) return 0;
    }
    return 1;
}

/* Copies the arena longname. A quote, backslash or control character is rejected. */
static int copy_arena_longname(const unsigned char* raw, unsigned int size, char* out, size_t cap) {
    unsigned int i;
    if (!raw || !out || cap < 2) return 0;
    for (i = 0; i + 8 < size; i++) {
        unsigned int j, n = 0;
        int quoted;
        if (memcmp(raw + i, "longname", 8) != 0) continue;
        if (i && (isalnum((unsigned char)raw[i - 1]) || raw[i - 1] == '_')) continue;
        j = i + 8;
        if (j < size && (isalnum((unsigned char)raw[j]) || raw[j] == '_')) continue;
        while (j < size && isspace((unsigned char)raw[j])) j++;
        if (j >= size) return 0;
        quoted = raw[j] == '"';
        if (quoted) j++;
        while (j < size && n + 1 < cap) {
            unsigned char c = raw[j];
            if (quoted) {
                if (c == '"') break;
            } else if (isspace(c) || c == '}') {
                break;
            }
            if (c < 32 || c == '\\' || c == '"') return 0;
            out[n++] = (char)c;
            j++;
        }
        if (quoted && (j >= size || raw[j] != '"')) return 0;
        if (!n || n > 96) return 0;
        out[n] = '\0';
        return 1;
    }
    return 0;
}

static void note_arena_longname(const CodArchive* ar, const char* map, unsigned* crc,
                                char* out, size_t cap) {
    static const char* prefixes[] = { "maps/mp/", "mp/" };
    unsigned int p;
    if (out && cap) out[0] = '\0';
    if (!ar || !map_token_ok(map)) return;
    for (p = 0; p < 2; p++) {
        char path[160];
        unsigned char* raw = NULL;
        unsigned int size = 0;
        unsigned dependency = 0;
        int n = snprintf(path, sizeof(path), "%s%s.arena", prefixes[p], map);
        if (n <= 0 || n >= (int)sizeof(path)) continue;
        if (!cod_archive_read(ar, path, &raw, &size)) continue;
        if (crc && cod_archive_checksum(ar, path, &dependency)) *crc ^= dependency;
        if (out && cap && !copy_arena_longname(raw, size, out, cap)) out[0] = '\0';
        free(raw);
        return;
    }
}

static int replace_hxmap_title(unsigned char** buf, unsigned int* size, const char* title) {
    static const char key[] = "\n  title \"";
    const unsigned int keylen = (unsigned int)(sizeof(key) - 1);
    const unsigned char* text;
    unsigned int i, start, end, ntitle, nsize;
    unsigned char* next;
    if (!buf || !*buf || !size || !title || !title[0]) return 0;
    text = *buf;
    if (*size < keylen + 2) return 0;
    for (i = 0; i + keylen < *size; i++)
        if (memcmp(text + i, key, keylen) == 0) break;
    if (i + keylen >= *size) return 0;
    start = i + keylen;
    for (end = start; end < *size && text[end] != '"'; end++) {}
    if (end >= *size) return 0;
    ntitle = (unsigned int)strlen(title);
    nsize = *size - (end - start) + ntitle;
    next = (unsigned char*)malloc(nsize ? nsize : 1);
    if (!next) return 0;
    memcpy(next, text, start);
    memcpy(next + start, title, ntitle);
    memcpy(next + start + ntitle, text + end, *size - end);
    free(*buf);
    *buf = next;
    *size = nsize;
    return 1;
}

static char g_cod_host_cache_dir[512] = "";

static void cod_set_cache_dir(hxAssetPlugin* self, const char* dir) {
    (void)self;
    if (dir && dir[0]) {
        snprintf(g_cod_host_cache_dir, sizeof(g_cod_host_cache_dir), "%s", dir);
    } else {
        g_cod_host_cache_dir[0] = '\0';
    }
}

static int cache_dir(char* out, size_t cap) {
    const char* env;
    if (g_cod_host_cache_dir[0]) {
        snprintf(out, cap, "%s", g_cod_host_cache_dir);
        return 1;
    }
    env = getenv("HXFS_CACHE_DIR");
    if (env && env[0]) {
        snprintf(out, cap, "%s", env);
        return 1;
    }
    (void)out;
    (void)cap;
    return 0;
}

static int cache_try(const char* key, unsigned crc, unsigned char** out, unsigned* sz) {
    char dir[512];
    if (!key || !out || !sz || !cache_dir(dir, sizeof(dir))) return 0;
    return cod_cache_load(dir, key, crc, out, sz);
}

static void cache_save(const char* key, unsigned crc, const unsigned char* data, unsigned sz) {
    char dir[512];
    if (!key || !data || sz == 0 || !cache_dir(dir, sizeof(dir))) return;
    cod_cache_store(dir, key, crc, data, sz);
}

static int shared_popup_menu(const char* name);

static int menus_txt_to_helix(const CodArchive* ar, const void* data, size_t size,
                              unsigned char** out_buf, unsigned int* out_size) {
    const char* text = (const char*)data;
    CodEmit e;
    size_t i = 0;
    if (!data || !cod_emit_init(&e)) return 0;
    if (!cod_emit_add(&e, "{\n")) {
        cod_emit_free(&e);
        return 0;
    }
    while (i < size) {
        if (text[i] == '"') {
            char path[256];
            size_t k = 0;
            i++;
            while (i < size && text[i] != '"' && k + 1 < sizeof(path)) path[k++] = text[i++];
            path[k] = '\0';
            if (i < size && text[i] == '"') i++;
            if (ends_ci(path, ".menu")) {
#ifdef COD_SINGLEPLAYER
                /* Singleplayer menus live under ui/. Exclude ui_mp/. */
                if (strncmp(path, "ui/", 3) != 0)
                    continue;
#else
                /* MP menus, shared options, and the popups menus.txt names. */
                if (strncmp(path, "ui_mp/", 6) != 0 && strncmp(path, "ui/options_", 11) != 0 &&
                    !shared_popup_menu(path))
                    continue;
#endif
                if (ar && !cod_archive_contains(ar, path)) continue;
                if (!cod_emit_fmt(&e, "    loadMenu { \"%s\" }\n", path)) {
                    cod_emit_free(&e);
                    return 0;
                }
            }
        } else {
            i++;
        }
    }
    if (!cod_emit_add(&e, "}\n") || !cod_emit_take(&e, out_buf, out_size)) {
        cod_emit_free(&e);
        return 0;
    }
    return 1;
}

/* maps/mp/<map>.gsc names the allied body. SP maps/<map>.gsc is not a fallback. */
static void note_map_body(CodPlugin* p, const char* mname) {
    char path[256];
    unsigned char* raw = NULL;
    unsigned int rsz = 0;
    GscFile file;
    char body[160];
    if (!p || !p->archive || !mname || !mname[0]) {
        set_player_body(p, NULL);
        return;
    }
    snprintf(path, sizeof(path), "maps/mp/%s.gsc", mname);
    if (!cod_archive_read(p->archive, path, &raw, &rsz)) {
        set_player_body(p, NULL);
        return;
    }
    if (!gsc_read(raw, rsz, &file)) {
        free(raw);
        set_player_body(p, NULL);
        return;
    }
    free(raw);
    body[0] = '\0';
    if (gsc_allied_body(&file, body, sizeof(body)) && cod_archive_contains(p->archive, body)) {
        gsc_read_free(&file);
        set_player_body(p, body);
        return;
    }
    gsc_read_free(&file);
    set_player_body(p, NULL);
}

static int sp_sound_table(const char* name) {
    if (!name || !starts_ci(name, "soundaliases/")) return 0;
    return strstr(name, "campaign") != NULL || strstr(name, "singleplayer") != NULL ||
           strstr(name, "/sp_") != NULL || strstr(name, "\\sp_") != NULL ||
           strstr(name, "soundaliases/sp") != NULL;
}

/* Popups the multiplayer menus.txt loads from ui/. Not campaign menus. */
static int shared_popup_menu(const char* name) {
    return name && (strcmp(name, "ui/quit.menu") == 0 || strcmp(name, "ui/error.menu") == 0 ||
                    strcmp(name, "ui/snd_restart.menu") == 0 ||
                    strcmp(name, "ui/language_restart.menu") == 0 ||
                    strcmp(name, "ui/rec_restart.menu") == 0);
}

static int sp_menu(const char* name) {
    size_t n;
    if (!name) return 0;
    n = strlen(name);
    if (n < 5 || !ends_ci(name, ".menu")) return 0;
#ifdef COD_SINGLEPLAYER
    /* In SP mode, exclude MP menus (ui_mp/) and retail test stubs; allow ui/*.menu. */
    if (strncmp(name, "ui_mp/", 6) == 0) return 1;
    if (strncmp(name, "ui/scriptmenus/", 15) == 0) return 1;
    return 0;
#else
    if (strncmp(name, "ui_mp/", 6) == 0) return 0;
    if (strncmp(name, "ui/options_", 11) == 0) return 0;
    if (shared_popup_menu(name)) return 0;
    return 1;
#endif
}

static int sp_gsc(const char* name) {
    size_t n;
    if (!name) return 0;
    n = strlen(name);
    if (n < 4 || !ends_ci(name, ".gsc")) return 0;
    if (starts_ci(name, "rawgsc/")) return 0;
#ifdef COD_SINGLEPLAYER
    /* In SP mode, exclude maps/mp/*.gsc and allow SP maps, aitype, character, animscripts. */
    return strncmp(name, "maps/mp/", 8) == 0;
#else
    return strncmp(name, "maps/mp/", 8) != 0;
#endif
}

static int menu_music_alias(const char* name) {
    return name && (strcmp(name, "music/bgm.mp3") == 0 || strcmp(name, "sound/music/bgm.mp3") == 0 ||
                    strcmp(name, "sound/bgm.mp3") == 0);
}

/* MP menu music. Prefer a sound/music file whose name says menu. SP campaign tracks are skipped. */
static int pick_menu_music(const CodArchive* ar, char* out, size_t cap) {
    char** names = NULL;
    unsigned int count = 0, i;
    const char* fallback = NULL;
    if (!ar || !out || cap < 8) return 0;
    out[0] = '\0';
    cod_archive_list(ar, &names, &count);
    for (i = 0; i < count; i++) {
        const char* n = names[i];
        int music;
        int sample;
        if (!n) continue;
        music = starts_ci(n, "sound/music/");
        sample = ends_ci(n, ".mp3") || ends_ci(n, ".wav");
        if (!music || !sample) continue;
        if (strstr(n, "campaign") || strstr(n, "singleplayer") || strstr(n, "/sp_")) continue;
        if (strstr(n, "menu")) {
            snprintf(out, cap, "%s", n);
            fallback = out;
            break;
        }
        if (!fallback) fallback = n;
    }
    if (out[0] == '\0' && fallback) snprintf(out, cap, "%s", fallback);
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
    return out[0] != '\0';
}

static const char* k_weapon_rows[] = {
    "m1garand_mp xmodel/viewmodel_m1garand xmodel/weapon_m1garand weap_m1garand_fire 40 400 0 1 0 8 2200",
    "thompson_mp xmodel/viewmodel_thompson xmodel/weapon_thompson weap_thompson_fire 20 80 1 1 0.4 30 1800",
    "bar_mp xmodel/viewmodel_BAR xmodel/weapon_bar weap_bar_fire 25 100 1 1 0.2 20 2000",
    "springfield_mp xmodel/viewmodel_springfield xmodel/weapon_springfield weap_springfield_fire 80 1200 0 1 0 5 2500",
    "colt_mp xmodel/viewmodel_colt xmodel/weapon_colt weap_colt_fire 18 300 0 1 0.5 7 1600",
    "kar98k_mp xmodel/viewmodel_kar98k xmodel/weapon_kar98k weap_kar98k_fire 80 1200 0 1 0 5 2500",
    "mp40_mp xmodel/viewmodel_mp40 xmodel/weapon_mp40 weap_mp40_fire 20 90 1 1 0.5 32 1800",
    "mp44_mp xmodel/viewmodel_mp44 xmodel/weapon_mp44 weap_mp44_fire 22 100 1 1 0.3 30 2000",
    "luger_mp xmodel/viewmodel_luger xmodel/weapon_luger weap_luger_fire 18 300 0 1 0.5 8 1600",
};

static int weapons_text(const CodArchive* ar, unsigned char** out_buf, unsigned int* out_size) {
    CodEmit e;
    int i;
    if (!ar || !cod_emit_init(&e)) return 0;
    for (i = 0; i < (int)(sizeof(k_weapon_rows) / sizeof(k_weapon_rows[0])); i++) {
        char view[96];
        char world[96];
        if (sscanf(k_weapon_rows[i], "%*s %95s %95s", view, world) != 2) continue;
        if (!cod_archive_contains(ar, view) && !cod_archive_contains(ar, world)) continue;
        if (!cod_emit_fmt(&e, "%s\n", k_weapon_rows[i])) {
            cod_emit_free(&e);
            return 0;
        }
    }
    if (!cod_emit_take(&e, out_buf, out_size)) {
        cod_emit_free(&e);
        return 0;
    }
    return 1;
}


/* Virtual generic dependency lists. Native WEAPONFILE/EFX parsing stays here. */
static int dependency_source(const char* name, char* source, size_t cap) {
    size_t n;
    if (!name || !ends_ci(name, ".hxprecache")) return 0;
    n = strlen(name) - strlen(".hxprecache");
    if (!n || n >= cap) return 0;
    memcpy(source, name, n); source[n] = '\0';
#ifdef COD_SINGLEPLAYER
    return starts_ci(source, "weapons/sp/") || (starts_ci(source, "fx/") && ends_ci(source, ".efx"));
#else
    return starts_ci(source, "weapons/mp/") || (starts_ci(source, "fx/") && ends_ci(source, ".efx"));
#endif
}
static int dependency_emit(CodEmit* out, const char* kind, const char* name) {
    const char* c; char piece[3];
    if (!name || !name[0] || strcmp(name, "none") == 0) return 1;
    if (!cod_emit_fmt(out, "%s \"", kind)) return 0;
    for (c = name; *c; ++c) {
        if ((unsigned char)*c < 32) return 0;
        if (*c == '"' || *c == '\\') { piece[0] = '\\'; piece[1] = *c; piece[2] = 0; }
        else { piece[0] = *c; piece[1] = 0; }
        if (!cod_emit_add(out, piece)) return 0;
    }
    return cod_emit_add(out, "\"\n");
}
static int dependency_asset(CodEmit* out, const char* kind, const char* value) {
    char path[512];
    if (!value || !value[0] || strcmp(value, "none") == 0) return 1;
    if (strcmp(kind, "model") == 0 && !starts_ci(value,"xmodel/") && !starts_ci(value,"models/"))
        snprintf(path,sizeof(path),"xmodel/%s",value);
    else if (strcmp(kind, "weapon") == 0 && !starts_ci(value,"weapons/")) {
#ifdef COD_SINGLEPLAYER
        snprintf(path,sizeof(path),"weapons/sp/%s",value);
#else
        snprintf(path,sizeof(path),"weapons/mp/%s",value);
#endif
    }
    else if (strcmp(kind, "fx") == 0)
        snprintf(path,sizeof(path),"%s%s%s",starts_ci(value,"fx/")?"":"fx/",value,ends_ci(value,".efx")?"":".efx");
    else snprintf(path,sizeof(path),"%s",value);
    return dependency_emit(out,kind,path);
}
static char* dependency_token(char* cursor, char* token, size_t cap) {
    size_t n=0; int quote;
    while (*cursor && isspace((unsigned char)*cursor)) ++cursor;
    if (!*cursor) { token[0]=0;return cursor; }
    quote=*cursor=='"'; if (quote) ++cursor;
    if (!quote && (*cursor=='[' || *cursor==']' || *cursor=='{' || *cursor=='}')) {
        token[0]=*cursor++;token[1]=0;return cursor;
    }
    while (*cursor && (quote ? *cursor!='"' : !isspace((unsigned char)*cursor) && *cursor!='[' && *cursor!=']' && *cursor!='{' && *cursor!='}')) {
        if (n+1<cap) token[n++]=*cursor;
        ++cursor;
    }
    if (quote && *cursor=='"') ++cursor;
    token[n]=0;return cursor;
}
static int dependency_text(const CodArchive* archive, const char* name, unsigned char** output, unsigned* size) {
    char source[512], *text, *cursor; unsigned char* raw=NULL; unsigned length=0; CodEmit out; int ok=1;
    if (!dependency_source(name,source,sizeof(source)) || !cod_archive_read(archive,source,&raw,&length)) return 0;
    text=(char*)malloc((size_t)length+1);
    if (!text) { free(raw);return 0; }
    memcpy(text,raw,length);text[length]=0;free(raw);
    if (!cod_emit_init(&out)) { free(text);return 0; }
    ok=dependency_emit(&out,"source",source);
    if (starts_ci(source,"weapons/")) {
        cursor=strchr(text,'\\'); if (cursor) ++cursor;
        while (ok && cursor && *cursor) {
            char* key=cursor; char* split=strchr(key,'\\'); char* value; char* next; char path[512];
            if (!split) break; *split=0;value=split+1;next=strchr(value,'\\');if (next) *next=0;
            cursor=next?next+1:NULL;
            if (ends_ci(key,"Model")) ok=dependency_asset(&out,"model",value);
            else if (ends_ci(key,"Sound")) ok=dependency_asset(&out,"sound",value);
            else if (ends_ci(key,"Shader") || strcmp(key,"hudIcon")==0 || strcmp(key,"killIcon")==0 || strcmp(key,"modeIcon")==0 || strcmp(key,"ammoCounterIcon")==0) ok=dependency_asset(&out,"shader",value);
            else if (ends_ci(key,"Effect")) ok=dependency_asset(&out,"fx",value);
            else if (ends_ci(key,"Anim") && value[0]) { snprintf(path,sizeof(path),"xanim/%s",value);ok=dependency_asset(&out,"data",path); }
            else if (strcmp(key,"altWeapon")==0) ok=dependency_asset(&out,"weapon",value);
        }
    } else {
        char token[512];cursor=text;
        while (ok && *cursor) {
            const char* kind=NULL;
            cursor=dependency_token(cursor,token,sizeof(token));
            if (strcmp(token,"shaders")==0) kind="shader";
            else if (strcmp(token,"models")==0) kind="model";
            else if (strcmp(token,"sounds")==0) kind="sound";
            else if (strcmp(token,"effects")==0) kind="fx";
            if (!kind) continue;
            cursor=dependency_token(cursor,token,sizeof(token));if (strcmp(token,"[")!=0) continue;
            while (ok && *cursor) {
                cursor=dependency_token(cursor,token,sizeof(token));if (strcmp(token,"]")==0) break;
                ok=dependency_asset(&out,kind,token);
            }
        }
    }
    free(text);
    if (ok) ok=cod_emit_take(&out,output,size);
    if (!ok) cod_emit_free(&out);
    return ok;
}

/* Virtual lossless lightmap images. Only requested during map preparation. */
static int lightmap_read(CodPlugin* p,const char* name,unsigned char** output,unsigned int* output_size) {
    char map[128],path[256],cands[3][256];int index,n,i;const char* slash;
    if(!starts_ci(name,"codlightmaps/"))return 0;
    slash=strchr(name+13,'/');if(!slash || slash==name+13 || slash-(name+13)>=sizeof(map))return 0;
    memcpy(map,name+13,slash-(name+13));map[slash-(name+13)]=0;
    {char* end;long value=strtol(slash+1,&end,10);if(value<0 || value>32767 || strcmp(end,".tga"))return 0;index=(int)value;}
    snprintf(path,sizeof(path),"maps/%s.hxmap",map);n=bsp_candidate_paths(path,cands,3,NULL,0);
    for(i=0;i<n;i++){
        unsigned char* bsp=NULL;unsigned int size=0,length,offset;size_t bytes=512u*512u*3u,k;
        if(!cod_archive_read(p->archive,cands[i],&bsp,&size))continue;
        if(!bsp_read_valid(bsp,size)){free(bsp);continue;}
        memcpy(&length,bsp+16,4);memcpy(&offset,bsp+20,4);
        if(offset>size || length>size-offset || length%bytes || (size_t)index>=length/bytes){free(bsp);return 0;}
        if(!output){free(bsp);return 1;}
        *output=(unsigned char*)calloc(1,18+bytes);if(!*output){free(bsp);return 0;}*output_size=(unsigned int)(18+bytes);
        (*output)[2]=2;(*output)[13]=2;(*output)[15]=2;(*output)[16]=24;(*output)[17]=32;
        for(k=0;k<bytes;k+=3){const unsigned char* s=bsp+offset+(size_t)index*bytes+k;int r=s[0]*2,g=s[1]*2,b=s[2]*2,max=r>g?r:g;if(b>max)max=b;
            if(max>255){r=r*255/max;g=g*255/max;b=b*255/max;}
            (*output)[18+k]=(unsigned char)b;(*output)[19+k]=(unsigned char)g;(*output)[20+k]=(unsigned char)r;}
        free(bsp);return 1;
    }
    return 0;
}

static void append_sun_profile(CodPlugin* p,unsigned char** bytes,unsigned int* size) {
    const char* marker=strstr((const char*)*bytes,"\"sun_profile\" \"");char profile[128],path[256];size_t n=0;
    unsigned char* raw=NULL;unsigned int length=0;CodEmit extra;char* text;char* cursor;
    if(!marker)return;marker+=strlen("\"sun_profile\" \"");while(*marker && *marker!='"' && n+1<sizeof(profile))profile[n++]=*marker++;profile[n]=0;
    if(!n || strstr(profile,".."))return;snprintf(path,sizeof(path),"scripts/%s.sun",profile);
    if(!cod_archive_read(p->archive,path,&raw,&length))return;
    text=(char*)malloc(length+1);if(!text){free(raw);return;}memcpy(text,raw,length);text[length]=0;free(raw);
    if(!cod_emit_init(&extra)){free(text);return;}
    cod_emit_add(&extra,"\nentity {\n \"classname\" \"environment_sun\"\n \"runtime_only\" \"1\"\n");cursor=text;
    while(*cursor){char key[128],value[256];cursor=dependency_token(cursor,key,sizeof(key));cursor=dependency_token(cursor,value,sizeof(value));
        if(!strncmp(key,"r_",2))cod_emit_fmt(&extra," \"%s\" \"%s\"\n",key+2,value);}
    cod_emit_add(&extra,"}\n");free(text);
    {unsigned char* grown=(unsigned char*)realloc(*bytes,*size+extra.len+1);if(grown){memcpy(grown+*size,extra.data,extra.len+1);*bytes=grown;*size+=(unsigned int)extra.len;}}
    cod_emit_free(&extra);
}

static const char world_decal_shader[] = "materials/cod-world-decal-types.shader";

static int cod_contains(hxAssetPlugin* self, const char* name) {
    CodPlugin* p = (CodPlugin*)self;
    char cands[3][256];
    int n, i;
    if (!p || !p->archive || !name) return 0;
    if (!strcmp(name, world_decal_shader)) return 1;
    {size_t len=strlen(name);if(starts_ci(name,"xmodel/") && len>7 && len<300 && !strncmp(name+len-7,".hxlod",6) && name[len-1]>='1' && name[len-1]<='3'){
        char model[300];unsigned crc;memcpy(model,name,len-7);model[len-7]=0;return cod_archive_checksum(p->archive,model,&crc);
    }}
    if(cod_bot_virtual_exists(name))return 1;
    if (!strcmp(name,"ui/cvars.hxdefaults")) return 1;
    if(!strncmp(name,"cod/animation_roots/",20)){
        char path[256];
        const char* clip = name + 20;
        if (!*clip || strlen(clip) > 160 || strspn(clip, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(clip)) return 0;
        snprintf(path, sizeof(path), "xanim/%s", clip);
        return cod_archive_contains(p->archive, path);
    }
    if(!strncmp(name,"cod/animations/",15)){
        char path[256];size_t n=strlen(name+15);if(n<5 || n>180 || strcmp(name+strlen(name)-4,".hxa"))return 0;
        snprintf(path,sizeof(path),"xanim/%.*s",(int)n-4,name+15);return cod_archive_contains(p->archive,path);
    }
    if (!strcmp(name,"cod/arsenal.txt") || !strcmp(name,"scripts/weapons.txt")) return 1;
    if (starts_ci(name,"cod/viewhands/")) return cod_weapon_view_exists(p->archive,name);
    if(starts_ci(name,"codlightmaps/"))return lightmap_read(p,name,NULL,NULL);
    if(starts_ci(name,"xmodel/") && ends_ci(name,".hxtags")) {
        char model[256];size_t n=strlen(name)-7;if(n>=sizeof(model))return 0;memcpy(model,name,n);model[n]=0;return cod_archive_contains(p->archive,model);
    }
    if (ends_ci(name,".hxprecache")) {
        char source[512];return dependency_source(name,source,sizeof(source)) && cod_archive_contains(p->archive,source);
    }
    if (sp_sound_table(name) || sp_menu(name) || sp_gsc(name)) return 0;
    if (strcmp(name, "ui/gameplay.hxmenu") == 0 || strcmp(name, "ui/voices.hxvoice") == 0 ||
        strcmp(name, "ui/strings.hxloc") == 0 || strcmp(name, "ui/subtitles.hxsub") == 0) return 1;
    if (strcmp(name, "cod/weapons.txt") == 0) return 1;
#ifdef COD_SINGLEPLAYER
    if (cod_strcasecmp(name, "ui/menus.txt") == 0) return cod_archive_contains(p->archive, "ui/menus.txt");
#else
    if (cod_strcasecmp(name, "ui/menus.txt") == 0) return cod_archive_contains(p->archive, "ui_mp/menus.txt");
#endif
    if (strcmp(name, "cod/viewhand.txt") == 0) {
        unsigned char* buf = NULL;
        unsigned sz = 0;
        int ok = cod_viewhand_file(p->archive, &buf, &sz);
        free(buf);
        return ok;
    }
    if (menu_music_alias(name)) {
        char picked[256];
        if (cod_archive_contains(p->archive, name)) return 1;
        return pick_menu_music(p->archive, picked, sizeof(picked));
    }
    if (starts_ci(name, "rawgsc/")) return cod_archive_contains(p->archive, name + 7);
    {
        const char* xm = gameplay_model(p, name);
        if (xm && cod_archive_contains(p->archive, xm)) return 1;
    }
    n = bsp_candidate_paths(name, cands, 3, NULL, 0);
    for (i = 0; i < n; i++) {
        if (cod_archive_contains(p->archive, cands[i])) return 1;
    }
    if (texture_alt_exists(p->archive, name)) return 1;
    return cod_archive_contains(p->archive, name);
}

static int starts_ci(const char* s, const char* prefix) {
    while (*prefix) {
        unsigned char a = (unsigned char)*s++;
        unsigned char b = (unsigned char)*prefix++;
        if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32);
        if (a != b) return 0;
    }
    return 1;
}

static int menu_include(void* user, const char* path,
                         unsigned char** data, unsigned int* size) {
    const CodArchive* ar = (const CodArchive*)user;
    if (!ar || !path || !data || !size) return 0;
    return cod_archive_read(ar, path, data, size);
}

static void detect_loc_language(const CodArchive* ar) {
    unsigned char* raw = NULL;
    unsigned int rsz = 0;
    char lang[48];
    size_t i = 0, j = 0;
    lang[0] = '\0';
    if (ar && cod_archive_read(ar, "localization.txt", &raw, &rsz) && raw && rsz) {
        while (i < rsz && (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\r' || raw[i] == '\n')) ++i;
        while (i < rsz && j + 1 < sizeof(lang) && (isalnum(raw[i]) || raw[i] == '_')) lang[j++] = (char)raw[i++];
        lang[j] = '\0';
        free(raw);
    }
    if (!lang[0]) {
        /* Fallback: check loose localization.txt in current/parent directory. */
        static const char* paths[] = { "localization.txt", "../localization.txt", "hxcod/localization.txt", "../hxcod/localization.txt" };
        int k;
        for (k = 0; k < 4 && !lang[0]; ++k) {
            FILE* f = fopen(paths[k], "rb");
            if (!f) continue;
            if (fgets(lang, (int)sizeof(lang), f)) {
                size_t n = 0;
                while (lang[n] && (isalnum((unsigned char)lang[n]) || lang[n] == '_')) ++n;
                lang[n] = '\0';
            }
            fclose(f);
        }
    }
    ui_loc_set_language(lang[0] ? lang : "english");
}

static void ensure_menu_loc(CodPlugin* p) {
    char** names = NULL;
    unsigned int count = 0, i;
    const CodArchive* ar;
    if (!p || !p->archive || p->loc_loaded) return;
    ar = p->archive;
    p->loc_loaded = 1;
    detect_loc_language(ar);
    cod_archive_list(ar, &names, &count);
    for (i = 0; i < count; i++) {
        const char* n = names[i];
        const char* base;
        const char* dot;
        char pkg[64];
        size_t plen;
        unsigned char* raw = NULL;
        unsigned int rsz = 0;
        unsigned crc = 0;
        if(n && starts_ci(n,"maps/mp/gametypes/") && (ends_ci(n,".gsc") || ends_ci(n,".txt"))) {
            const unsigned char* ch=(const unsigned char*)n;unsigned fingerprint=2166136261u;
            while(*ch){fingerprint^=(unsigned char)tolower(*ch++);fingerprint*=16777619u;}
            if(cod_archive_checksum(ar,n,&crc))fingerprint^=crc;
            p->loc_crc^=fingerprint;
        }
        if (!n || !strstr(n, "localizedstrings/") || !ends_ci(n, ".str")) continue;
        base = strrchr(n, '/');
        if (!base) base = strrchr(n, '\\');
        base = base ? base + 1 : n;
        dot = strrchr(base, '.');
        plen = dot ? (size_t)(dot - base) : strlen(base);
        if (plen == 0 || plen >= sizeof(pkg)) continue;
        memcpy(pkg, base, plen);
        pkg[plen] = '\0';
        if (cod_archive_checksum(ar, n, &crc)) p->loc_crc ^= crc;
        if (cod_archive_read(ar, n, &raw, &rsz)) ui_loc_add_str(pkg, raw, rsz);
        free(raw);
    }
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
}

static int voice_definitions(unsigned char** out_buf, unsigned int* out_size) {
    CodEmit e;
    if (!cod_emit_init(&e)) return 0;
    { const char* text = ui_loc_find("QUICKMESSAGE_1_FOLLOW_ME"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 1 follow_me \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_2_MOVE_IN"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 2 move_in \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_3_FALL_BACK"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 3 fall_back \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_4_SUPPRESSING_FIRE"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 4 suppressing_fire \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_5_SQUAD_ATTACK_LEFT_FLANK"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 5 attack_left_flank \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_6_SQUAD_ATTACK_RIGHT_FLANK"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 6 attack_right_flank \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_7_SQUAD_HOLD_THIS_POSITION"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 7 hold_position \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_8_SQUAD_REGROUP"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickcommands 8 regroup \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_1_ENEMY_SPOTTED"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 1 enemy_spotted \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_2_ENEMY_DOWN"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 2 enemy_down \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_3_IM_IN_POSITION"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 3 in_position \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_4_AREA_SECURE"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 4 area_secure \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_5_GRENADE"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 5 grenade \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_6_SNIPER"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 6 sniper \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_7_NEED_REINFORCEMENTS"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 7 need_reinforcements \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_8_HOLD_YOUR_FIRE"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickstatements 8 hold_fire \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_1_YES_SIR"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 1 yes_sir \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_2_NO_SIR"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 2 no_sir \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_3_ON_MY_WAY"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 3 on_my_way \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_4_SORRY"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 4 sorry \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_5_GREAT_SHOT"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 5 great_shot \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_6_TOOK_LONG_ENOUGH"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 6 took_long_enough \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    { const char* text = ui_loc_find("QUICKMESSAGE_7_ARE_YOU_CRAZY"); if (text) { while (*text && (*text == ' ' || *text == '.' || (*text >= '0' && *text <= '9'))) text++; if (!cod_emit_fmt(&e, "voice quickresponses 7 youre_crazy \"%s\"\n", text)) { cod_emit_free(&e); return 0; } } }
    return cod_emit_take(&e, out_buf, out_size);
}

static int emit_world_decal_shader(const CodArchive* archive, unsigned char** out, unsigned int* size) {
    char** names = NULL;
    unsigned int count = 0;
    CodEmit emit;
    if (!cod_emit_init(&emit)) return 0;
    cod_archive_list(archive, &names, &count);
    int ok = 1;
    for (unsigned int i = 0; i < count; ++i) {
        const char* path = names[i];
        const char* base = strrchr(path, '/');
        if (ok && base && starts_ci(path, "textures/") &&
            (starts_ci(base + 1, "decal_clamp@") || starts_ci(base + 1, "decal_clampx@") ||
             starts_ci(base + 1, "decal_clampy@")) &&
            (ends_ci(path, ".dds") || ends_ci(path, ".tga") || ends_ci(path, ".png") || ends_ci(path, ".jpg")) &&
            path[strspn(path, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@/.-")] == '\0') {
            const int length = (int)(strlen(path) - 4);
            // The retail world .stype variants use source-over and polygonOffset.
            ok = cod_emit_fmt(&emit, "material %.*s {\n  albedo_map %.*s\n  blend alpha\n  polygonOffset\n}\n",
                              length, path, length, path);
        } else if (ok && base && starts_ci(path, "skins/") &&
            (starts_ci(base + 1, "objective@") || starts_ci(base + 1, "objective_masked@") ||
             starts_ci(base + 1, "objective_incomplete@") || starts_ci(base + 1, "objective_incomplete_masked@")) &&
            (ends_ci(path, ".dds") || ends_ci(path, ".tga") || ends_ci(path, ".png") || ends_ci(path, ".jpg")) &&
            path[strspn(path, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_@/.-")] == '\0') {
            /* Retail shadertypes/model/objective*.stype: golden-yellow emissive highlight
             * (objective = diffuse + warm yellow glow; objective_incomplete = translucent yellow hologram). */
            const int incomplete = starts_ci(base + 1, "objective_incomplete");
            const int masked = strstr(base + 1, "_masked@") != NULL;
            if (incomplete) {
                ok = cod_emit_fmt(&emit,
                    "material %s {\n  albedo_map %s\n  albedo 1.0 0.80 0.25\n  emissive 0.90 0.70 0.22\n  blend additive\n  unlit\n  twoSided\n%s}\n",
                    path, path, masked ? "  alphaTest 0.5\n" : "");
            } else {
                ok = cod_emit_fmt(&emit,
                    "material %s {\n  albedo_map %s\n  albedo 1.0 0.88 0.45\n  emissive 0.72 0.56 0.16\n%s}\n",
                    path, path, masked ? "  alphaTest 0.5\n" : "");
            }
        }
        free(names[i]);
    }
    free(names);
    if (ok) ok = cod_emit_take(&emit, out, size);
    if (!ok) cod_emit_free(&emit);
    return ok;
}

static int subtitle_definitions(const CodArchive* ar, unsigned char** out_buf, unsigned int* out_size) {
    static const char* csvs[] = { "soundaliases/iw_voiceovers.csv", "soundaliases/dialog_generic.csv" };
    CodEmit e;
    int f;
    if (!ar || !cod_emit_init(&e)) return 0;
    for (f = 0; f < 2; ++f) {
        unsigned char* raw = NULL;
        unsigned int rsz = 0;
        const char* p;
        const char* end;
        if (!cod_archive_read(ar, csvs[f], &raw, &rsz) || !raw) continue;
        p = (const char*)raw;
        end = p + rsz;
        while (p < end) {
            const char* line = p;
            const char* nl = p;
            char alias[128], sub[128];
            int col = 0;
            while (nl < end && *nl != '\n') ++nl;
            p = (nl < end) ? nl + 1 : end;
            while (line < nl && (*line == ' ' || *line == '\t' || *line == '\r')) ++line;
            if (line >= nl || *line == '#' || *line == '"') continue;
            alias[0] = sub[0] = '\0';
            {
                const char* cur = line;
                while (cur <= nl && col <= 20) {
                    const char* comma = cur;
                    const char* s;
                    const char* se;
                    while (comma < nl && *comma != ',') ++comma;
                    s = cur; se = comma;
                    while (s < se && (*s == ' ' || *s == '\t' || *s == '\r')) ++s;
                    while (se > s && (se[-1] == ' ' || se[-1] == '\t' || se[-1] == '\r')) --se;
                    if (col == 0 && se > s) {
                        size_t len = (size_t)(se - s);
                        if (len >= sizeof(alias)) len = sizeof(alias) - 1;
                        memcpy(alias, s, len); alias[len] = '\0';
                    } else if (col >= 14 && se > s && !sub[0] &&
                               (size_t)(se - s) > 9 && strncmp(s, "SUBTITLE_", 9) == 0) {
                        size_t len = (size_t)(se - s);
                        if (len >= sizeof(sub)) len = sizeof(sub) - 1;
                        memcpy(sub, s, len); sub[len] = '\0';
                    }
                    if (comma >= nl) break;
                    cur = comma + 1;
                    ++col;
                }
            }
            if (alias[0] && sub[0] && strcmp(alias, "name") != 0) {
                if (!cod_emit_fmt(&e, "%s %s\n", alias, sub)) {
                    free(raw); cod_emit_free(&e); return 0;
                }
            }
        }
        free(raw);
    }
    return cod_emit_take(&e, out_buf, out_size);
}

static int cod_read_mounted(hxAssetPlugin* self, const char* name,
                    unsigned char** out_buf, unsigned int* out_size) {
    CodPlugin* p = (CodPlugin*)self;
    size_t len;
    unsigned char* raw = NULL;
    unsigned int rsz = 0;
    if (!p || !p->archive || !name || !out_buf || !out_size) return 0;
    if (!strcmp(name, world_decal_shader)) return emit_world_decal_shader(p->archive, out_buf, out_size);
    if(cod_bot_virtual_exists(name))return cod_bot_virtual_read(name,out_buf,out_size);
    if (!strcmp(name,"ui/cvars.hxdefaults")) {
        int ok;
#ifdef COD_SINGLEPLAYER
        if (!cod_archive_read(p->archive,"default.cfg",&raw,&rsz))
            cod_archive_read(p->archive,"default_mp.cfg",&raw,&rsz);
#else
        cod_archive_read(p->archive,"default_mp.cfg",&raw,&rsz);
#endif
        ok=ui_cvar_defaults_from_cfg(raw,rsz,out_buf,out_size);free(raw);return ok;
    }
    if(!strncmp(name,"cod/animation_roots/",20)){
        char source[256];
        unsigned char* raw = NULL;
        unsigned bytes = 0;
        int ok;
        const char* clip = name + 20;
        if (!*clip || strlen(clip) > 160 || strspn(clip, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(clip)) return 0;
        snprintf(source, sizeof(source), "xanim/%s", clip);
        if (!cod_archive_read(p->archive, source, &raw, &bytes)) return 0;
        ok = cod_xanim_scene_root(raw, bytes, out_buf, out_size);
        free(raw);
        return ok;
    }
    if(!strncmp(name,"cod/animations/",15)){
        char source[256];size_t n=strlen(name+15);unsigned char* raw=NULL;unsigned bytes=0,crc=0;int ok;
        if(n<5 || n>180 || strcmp(name+strlen(name)-4,".hxa") || strchr(name+15,'/') || strchr(name+15,'\\') || strstr(name+15,".."))return 0;
        snprintf(source,sizeof(source),"xanim/%.*s",(int)n-4,name+15);
        if(!cod_archive_checksum(p->archive,source,&crc))return 0;crc^=0x414E4D35u;
        if(cache_try(name,crc,out_buf,out_size))return 1;
        if(!cod_archive_read(p->archive,source,&raw,&bytes))return 0;
        ok=cod_xanim_generic(raw,bytes,out_buf,out_size);free(raw);
        if(ok)cache_save(name,crc,*out_buf,*out_size);return ok;
    }
    if (!strcmp(name,"cod/arsenal.txt") || !strcmp(name,"scripts/weapons.txt"))
        return cod_weapon_catalog(p->archive,out_buf,out_size);
    if (starts_ci(name,"cod/viewhands/")) {
        unsigned crc=0;int have=cod_weapon_view_checksum(p->archive,name,&crc);
        if(have && cache_try(name,crc,out_buf,out_size))return 1;
        if(!cod_weapon_view_file(p->archive,name,out_buf,out_size))return 0;
        if(have)cache_save(name,crc,*out_buf,*out_size);return 1;
    }
    if(starts_ci(name,"codlightmaps/"))return lightmap_read(p,name,out_buf,out_size);
    if (starts_ci(name,"xmodel/") && ends_ci(name,".hxtags")) {
        char model[256];size_t n=strlen(name)-7;
        if(n>=sizeof(model))return 0;memcpy(model,name,n);model[n]=0;
        return cod_model_tags(p->archive,model,out_buf,out_size);
    }
    if (ends_ci(name,".hxprecache")) return dependency_text(p->archive,name,out_buf,out_size);
    if (sp_sound_table(name) || sp_menu(name) || sp_gsc(name)) return 0;
    if (strcmp(name,"ui/strings.hxloc")==0) {ensure_menu_loc(p);return ui_loc_export(out_buf,out_size);}
    if (strcmp(name,"ui/subtitles.hxsub")==0) {return subtitle_definitions(p->archive,out_buf,out_size);}
    if (strcmp(name, "ui/voices.hxvoice") == 0) { ensure_menu_loc(p); return voice_definitions(out_buf, out_size); }
    if (strcmp(name, "ui/gameplay.hxmenu") == 0) {
        static const char text[] =
            "menuDef { name \"matchtimer\" hud 1 visible 1 itemDef { type label rect 270 450 100 25 cvar \"ui_match_timer\" textalign center textHeight 18 } }\n"
            "menuDef { name \"vote_hud\" hud 1 visible 1 spectatorMode 1 itemDef {type label rect 129 18 382 26 cvar \"ui_vote_text\" textHeight 11 textWrap 1} itemDef {type label rect 129 44 382 16 cvar \"ui_vote_status\" textHeight 11} }\n"
#ifdef COD_SINGLEPLAYER
            "menuDef { name \"aiming\" hud 1 visible 1\n"
            " itemDef { name \"crosshair\" type crosshair rect 320 240 0 0 cvar \"ui_crosshair_spread\" cvarTest \"ui_health\" hideCvar \"0\" cvarTest2 \"ui_friendly_aim\" hideCvar2 \"1\" }\n"
            " itemDef { name \"friendly_crosshair\" type image rect 304 224 32 32 background \"gfx/hud/friendlyfire.dds\" cvarTest \"ui_health\" hideCvar \"0\" cvarTest2 \"ui_friendly_aim\" showCvar2 \"1\" }\n"
            " itemDef { name \"friendly_name\" type label rect 190 264 260 20 cvar \"ui_friendly_name\" textHeight 13 textalign center forecolor .35 .95 .35 1 cvarTest \"ui_health\" hideCvar \"0\" cvarTest2 \"ui_friendly_aim\" showCvar2 \"1\" }\n"
            "}\n"
#else
            "menuDef { name \"aiming\" hud 1 visible 1 itemDef { name \"crosshair\" type crosshair rect 320 240 0 0 cvar \"ui_crosshair_spread\" cvarTest \"ui_health\" hideCvar \"0\" } }\n"
#endif
            "menuDef { name \"spectator\" hud 1 visible 1 spectatorMode 2 rect 0 0 640 480\n"
            " itemDef { type image rect 64 375 512 32 background \"gfx/hud/hud@mpflag_spectator.dds\" cvarTest \"ui_spectator_hud\" showCvar \"1\" }\n"
            " itemDef { type label rect 120 382 400 20 text \"@CGAME_SPECTATOR\" textHeight 16 textalign center forecolor 1 1 1 1 cvarTest \"ui_spectator_hud\" showCvar \"1\" }\n"
            " itemDef { type label rect 120 405 400 18 cvar \"ui_spectator_name\" prefix \"@CGAME_FOLLOWING \" textHeight 13 textalign center cvarTest \"ui_spectator_hud\" showCvar \"1\" cvarTest2 \"ui_spectator_following\" showCvar2 \"1\" }\n"
            " itemDef { type label rect 16 430 608 14 cvar \"ui_spectator_next_text\" textHeight 11 textalign center forecolor .8 .8 .75 1 cvarTest \"ui_spectator_hud\" showCvar \"1\" cvarTest2 \"ui_spectator_follow_allowed\" showCvar2 \"1\" }\n"
            " itemDef { type label rect 16 445 608 14 cvar \"ui_spectator_previous_text\" textHeight 11 textalign center forecolor .8 .8 .75 1 cvarTest \"ui_spectator_hud\" showCvar \"1\" cvarTest2 \"ui_spectator_follow_allowed\" showCvar2 \"1\" }\n"
            " itemDef { type label rect 16 460 608 14 cvar \"ui_spectator_stop_text\" textHeight 11 textalign center forecolor .8 .8 .75 1 cvarTest \"ui_spectator_hud\" showCvar \"1\" cvarTest2 \"ui_spectator_free_allowed\" showCvar2 \"1\" }\n"
            "}\n"
#ifdef COD_SINGLEPLAYER
            "menuDef { name \"victoryscreen\" fullScreen 1 rect 0 0 640 480\n"
            " itemDef { type image rect 0 0 640 480 background \"black\" }\n"
            " itemDef { type image rect 0 0 640 160 background \"levelshots/victoryscreen/victory_american.dds\" }\n"
            " itemDef { type label rect 20 18 420 40 cvar \"ui_victory_title\" textHeight 32 forecolor .15 .15 .15 .85 }\n"
            " itemDef { type label rect 72 228 496 96 cvar \"ui_victoryquote_text\" textHeight 16 textalign center textWrap 1 forecolor 1 1 1 1 }\n"
            " itemDef { type button rect 216 432 160 28 text \"Next Level\" textHeight 18 textalign center forecolor .9 .9 .9 1 action { exec \"sp_nextlevel\"; close victoryscreen; } }\n"
            " itemDef { type button rect 456 432 150 28 text \"Main Menu\" textHeight 18 textalign center forecolor .9 .9 .9 1 action { exec \"disconnect\"; close victoryscreen; } }\n"
            "}\n"
            "menuDef { name \"deadscreen\" fullScreen 1 rect 0 0 640 480\n"
            " itemDef { type image rect 0 0 640 480 background \"black\" }\n"
            " itemDef { type label rect 72 200 496 110 cvar \"ui_deadquote_text\" textHeight 16 textalign center textWrap 1 forecolor 1 1 1 1 }\n"
            " itemDef { type button rect 80 432 150 28 text \"Continue\" textHeight 18 textalign center forecolor .9 .9 .9 1 action { exec \"loadgame_continue\"; close deadscreen; } }\n"
            " itemDef { type button rect 250 432 164 28 text \"Restart Level\" textHeight 18 textalign center forecolor .9 .9 .9 1 action { exec \"sp_restartlevel\"; close deadscreen; } }\n"
            " itemDef { type button rect 440 432 150 28 text \"Main Menu\" textHeight 18 textalign center forecolor .9 .9 .9 1 action { exec \"disconnect\"; close deadscreen; } }\n"
            "}\n"
#endif
            ;
        *out_size = sizeof(text) - 1; *out_buf = (unsigned char*)malloc(sizeof(text));
        if (!*out_buf) return 0; memcpy(*out_buf, text, sizeof(text)); return 1;
    }
    if (strcmp(name, "cod/weapons.txt") == 0) return weapons_text(p->archive, out_buf, out_size);
    if (cod_strcasecmp(name, "ui/menus.txt") == 0) {
        int ok = 0;
#ifdef COD_SINGLEPLAYER
        if (!cod_archive_read(p->archive, "ui/menus.txt", &raw, &rsz)) return 0;
#else
        if (!cod_archive_read(p->archive, "ui_mp/menus.txt", &raw, &rsz)) return 0;
#endif
        ok = menus_txt_to_helix(p->archive, raw, rsz, out_buf, out_size);
        free(raw);
        return ok;
    }
    if (strcmp(name, "cod/viewhand.txt") == 0)
        return cod_viewhand_file(p->archive, out_buf, out_size);
    if (menu_music_alias(name) && !cod_archive_contains(p->archive, name)) {
        char picked[256];
        if (!pick_menu_music(p->archive, picked, sizeof(picked))) return 0;
        return cod_archive_read(p->archive, picked, out_buf, out_size);
    }
    if (starts_ci(name, "rawgsc/")) return cod_archive_read(p->archive, name + 7, out_buf, out_size);
    {
        const char* xm = gameplay_model(p, name);
        if (xm) name = xm;
    }
    len = strlen(name);

    if(starts_ci(name,"xmodel/") && len>7 && len<300 && len>=7 && !strncmp(name+len-7,".hxlod",6) && name[len-1]>='1' && name[len-1]<='3'){
        char model[300];size_t base=len-7;
        memcpy(model,name,base);model[base]=0;
        return xmodel_lod_to_helix(p->archive,model,name[len-1]-'0',out_buf,out_size);
    }

    if (strncmp(name, "xmodel/", 7) == 0 && name[7] &&
        !strchr(name + 7, '/') && !strchr(name + 7, '\\')) {
        unsigned crc = 0;
        int have = cod_archive_checksum(p->archive, name, &crc);
        crc^=0x52494735u; /* Character LODs require bind-pose data. */
        if (strstr(name, "viewmodel")) crc ^= 0x4D415431u; /* Preserve source skin order. */
        if (have && cache_try(name, crc, out_buf, out_size)) return 1;
        if (!xmodel_to_helix(p->archive, name, out_buf, out_size)) return 0;
        if (have) cache_save(name, crc, *out_buf, *out_size);
        return 1;
    }
    if (strncmp(name, "xanim/", 6) == 0 && name[6] &&
        !strchr(name + 6, '/') && !strchr(name + 6, '\\')) {
        unsigned crc = 0;
        int have = cod_archive_checksum(p->archive, name, &crc);
        if (have && cache_try(name, crc, out_buf, out_size)) return 1;
        if (!xanim_to_helix(p->archive, name, out_buf, out_size)) return 0;
        if (have) cache_save(name, crc, *out_buf, *out_size);
        return 1;
    }
    if (len >= 6 && cod_strcasecmp(name + len - 6, ".hxmap") == 0) {
        char cands[3][256];
        char mname[128];
        int n, i;
        mname[0] = '\0';
        n = bsp_candidate_paths(name, cands, 3, mname, sizeof(mname));
        for (i = 0; i < n; i++) {
            unsigned crc = 0;
            unsigned char* bsp = NULL;
            unsigned int bsz = 0;
            char longname[97];
            if (!cod_archive_checksum(p->archive, cands[i], &crc)) continue;
            {unsigned int sky_crc=0;if(cod_archive_checksum(p->archive,"scripts/sky.shader",&sky_crc))crc^=(sky_crc<<1)|(sky_crc>>31);}
            {char** paths=NULL;unsigned int count=0,k;cod_archive_list(p->archive,&paths,&count);
             for(k=0;k<count;k++){unsigned int dependency=0;if(ends_ci(paths[k],".sun") && cod_archive_checksum(p->archive,paths[k],&dependency))crc^=dependency;free(paths[k]);}free(paths);}
#ifdef COD_SINGLEPLAYER
            crc ^= 0x2026122Cu; /* SP script_vehicle render instances. */
#else
            crc ^= 0x20261226u; /* Entity metadata uses source_classname. */
#endif
            note_arena_longname(p->archive, mname, &crc, longname, sizeof(longname));
            if (cache_try(name, crc, out_buf, out_size)) {
                note_map_body(p, mname);
                return 1;
            }
            {unsigned char* sky=NULL;unsigned int size=0;
             if(cod_archive_read(p->archive,"scripts/sky.shader",&sky,&size)){CodShaderFile file;if(shader_read(sky,size,&file)){shader_note_invisible(&file);shader_read_free(&file);}free(sky);}}
            if (!cod_archive_read(p->archive, cands[i], &bsp, &bsz)) continue;
            if (bsp_to_helix(bsp, bsz, mname, out_buf, out_size)) {
                free(bsp);
                if (longname[0]) replace_hxmap_title(out_buf, out_size, longname);
                append_sun_profile(p,out_buf,out_size);
                cache_save(name, crc, *out_buf, *out_size);
                note_map_body(p, mname);
                return 1;
            }
            free(bsp);
        }
    }
    if (len >= 5 && cod_strcasecmp(name + len - 5, ".menu") == 0) {
        /* This retail include contains itemDefs without a standalone menuDef. */
        if (cod_strcasecmp(name, "ui_mp/menu_background.menu") == 0 ||
            cod_strcasecmp(name, "ui/menu_background.menu") == 0)
            return cod_archive_read(p->archive, name, out_buf, out_size);
        unsigned crc = 0;
        int ok = 0;
        int have;
        ensure_menu_loc(p);
        have = cod_archive_checksum(p->archive, name, &crc);
        if (have) crc ^= p->loc_crc;
        crc ^= 0x55494e5Bu; /* Fullscreen rect normalization, sound music controls, vote/session menus. */
#ifdef COD_SINGLEPLAYER
        crc ^= 0x53504D51u; /* SP cl_paused->cl_ingame, save_load_menu feeder/actions, Resume Game. */
#endif
        if (have && cache_try(name, crc, out_buf, out_size)) return 1;
        if (!cod_archive_read(p->archive, name, &raw, &rsz)) return 0;
        {
            CodMenuContext* menu = ui_menu_context_create();
            if (menu && ui_menu_context_push(menu)) {
                ui_menu_set_gametype_archive(p->archive);
                ui_menu_set_include(menu_include, (void*)p->archive);
                ok = ui_menu_to_helix(raw, rsz, out_buf, out_size);
                ui_menu_context_pop();
            }
            ui_menu_context_destroy(menu);
        }
        free(raw);
        if (ok && have) cache_save(name, crc, *out_buf, *out_size);
        return ok;
    }
    if (starts_ci(name, "soundaliases/") && len >= 4 && cod_strcasecmp(name + len - 4, ".csv") == 0) {
        int ok = 0;
        if (!cod_archive_read(p->archive, name, &raw, &rsz)) return 0;
        ok = sound_csv_to_helix(raw, rsz, out_buf, out_size);
        free(raw);
        if (ok && strstr(name, "iw_sound")) sound_append_gameplay(p->archive, out_buf, out_size);
        return ok;
    }
    if (len >= 4 && cod_strcasecmp(name + len - 4, ".gsc") == 0) {
        int ok = 0;
        if (!cod_archive_read(p->archive, name, &raw, &rsz)) return 0;
        ok = gsc_source_to_helix(raw, rsz, out_buf, out_size);
        free(raw);
        return ok;
    }
    if (cod_strcasecmp(name, "ui_mp/menus.txt") == 0) {
        int ok = 0;
        if (!cod_archive_read(p->archive, name, &raw, &rsz)) return 0;
        ok = menus_txt_to_helix(p->archive, raw, rsz, out_buf, out_size);
        free(raw);
        return ok;
    }
    if (ends_ci(name, ".shader")) {
        unsigned crc = 0;
        int ok = 0;
        int have = cod_archive_checksum(p->archive, name, &crc);
        crc ^= 0x55564132u; /* Animated UV conversion and archive-relative images. */
        if (have && cache_try(name, crc, out_buf, out_size)) return 1;
        if (!cod_archive_read(p->archive, name, &raw, &rsz)) return 0;
        if (rsz == 0) {
            *out_buf = raw;
            *out_size = 0;
            return 1;
        }
        ok = shader_source_to_helix(raw, rsz, out_buf, out_size);
        free(raw);
        if (ok && have) cache_save(name, crc, *out_buf, *out_size);
        return ok;
    }
    if (ends_ci(name, ".png") || ends_ci(name, ".tga") || ends_ci(name, ".dds") || ends_ci(name, ".jpg") ||
        texture_alt_exists(p->archive, name)) {
        /* PNG, TGA, JPG and DDS stay compressed or raw. The host decodes them. */
        if (!texture_source(p->archive, name, &raw, &rsz)) return 0;
        *out_buf = raw;
        *out_size = rsz;
        return 1;
    }
    return cod_archive_read(p->archive, name, out_buf, out_size);
}

static int cod_read(hxAssetPlugin* self, const char* name,
                    unsigned char** out_buf, unsigned int* out_size) {
    CodPlugin* p = (CodPlugin*)self;
    int result;
    if (!p || !p->loc || !p->shaders || !ui_loc_table_push(p->loc)) return 0;
    if (!shader_notes_push(p->shaders)) {
        ui_loc_table_pop();
        return 0;
    }
    result = cod_read_mounted(self, name, out_buf, out_size);
    shader_notes_pop();
    ui_loc_table_pop();
    return result;
}

static void cod_free_buf(hxAssetPlugin* self, unsigned char* buf) {
    (void)self;
    free(buf);
}

static int cod_collect_names(hxAssetPlugin* self, char*** names, unsigned int* count) {
    CodPlugin* p = (CodPlugin*)self;
    char** items = NULL;
    unsigned int total = 0, cap = 0, unique = 0, j;
    char** src = NULL;
    unsigned int scount = 0;

    *names = NULL;
    *count = 0;
    if (!p || !p->archive) return 0;

    cod_archive_list(p->archive, &src, &scount);
    if (scount) {
        cap = 32;
        items = (char**)malloc(cap * sizeof(char*));
        if (!items) goto fail;
        items[0] = cod_strdup(world_decal_shader);
        if (!items[0]) goto fail;
        total = 1;
    }
    for (j = 0; j < scount; j++) {
        char alias[256];
        char* s;
        if (total + 2 >= cap) {
            unsigned int ncap = cap ? cap * 2 : 32;
            char** grown = (char**)realloc(items, ncap * sizeof(char*));
            if (!grown) goto fail;
            items = grown;
            cap = ncap;
        }
        s = cod_strdup(src[j]);
        if (!s) goto fail;
        items[total++] = s;
        if (bsp_hxmap_alias(src[j], alias, sizeof(alias))) {
            s = cod_strdup(alias);
            if (!s) goto fail;
            items[total++] = s;
        }
    }
    for (j = 0; j < scount; j++) free(src[j]);
    free(src);
    src = NULL;

    if (total == 0) return 1;
    qsort(items, total, sizeof(char*), cmp_str);
    for (j = 0; j < total; j++) {
        if (j > 0 && strcmp(items[j], items[unique - 1]) == 0) {
            free(items[j]);
        } else {
            items[unique++] = items[j];
        }
    }
    *names = items;
    *count = unique;
    return 1;

fail:
    for (j = 0; j < total; j++) free(items[j]);
    free(items);
    if (src) {
        for (j = 0; j < scount; j++) free(src[j]);
        free(src);
    }
    return 0;
}

static void cod_list(hxAssetPlugin* self, char*** names, unsigned int* count) {
    if (names && count) cod_collect_names(self, names, count);
}

static void cod_free_list(hxAssetPlugin* self, char** names, unsigned int count) {
    unsigned int i;
    (void)self;
    if (!names) return;
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
}

static void cod_close(hxAssetPlugin* self) {
    CodPlugin* p = (CodPlugin*)self;
    if (!p) return;
    if (p->archive) cod_archive_clear(p->archive);
    reset_mount_state(p);
}

static void cod_destroy(hxAssetPlugin* self) {
    CodPlugin* p = (CodPlugin*)self;
    if (!p) return;
    cod_archive_destroy(p->archive);
    ui_loc_table_destroy(p->loc);
    shader_notes_destroy(p->shaders);
    free(p);
}

HXFS_EXPORT hxAssetPlugin* helix_asset_plugin_create(void) {
    CodPlugin* p = (CodPlugin*)calloc(1, sizeof(CodPlugin));
    if (!p) return NULL;
    p->archive = cod_archive_create();
    p->loc = ui_loc_table_create();
    p->shaders = shader_notes_create();
    if (!p->archive || !p->loc || !p->shaders) {
        cod_archive_destroy(p->archive);
        ui_loc_table_destroy(p->loc);
        shader_notes_destroy(p->shaders);
        free(p);
        return NULL;
    }
    p->api.api_version = HELIX_ASSET_PLUGIN_API_CACHE;
    p->api.format_name = "cod";
    p->api.open = cod_open;
    p->api.contains = cod_contains;
    p->api.read = cod_read;
    p->api.free_buf = cod_free_buf;
    p->api.list = cod_list;
    p->api.free_list = cod_free_list;
    p->api.close = cod_close;
    p->api.open_many = cod_open_many;
    p->api.open_dir = cod_open_dir;
    p->api.destroy = cod_destroy;
    p->api.set_cache_dir = cod_set_cache_dir;
    return &p->api;
}

HXFS_EXPORT hxAssetPlugin* helix_asset_plugin_create_with_archives(const hxVfsArchiveService* archives) {
    if (!archives || archives->version != HELIX_VFS_ARCHIVE_VERSION ||
        archives->struct_size < sizeof(*archives) || !archives->open || !archives->close ||
        !archives->read || !archives->free_buffer || !archives->enumerate ||
        !archives->checksum || !archives->list_directory) return NULL;
    CodPlugin* p = (CodPlugin*)helix_asset_plugin_create();
    if (!p) return NULL;
    cod_archive_set_service(p->archive, archives);
    return &p->api;
}

static int HELIX_HOST_CALL cod_vfs_create(void* userdata, void** instance) {
    *instance = helix_asset_plugin_create_with_archives((const hxVfsArchiveService*)userdata);
    return *instance != NULL;
}

static void HELIX_HOST_CALL cod_vfs_destroy(void* userdata, void* instance) {
    (void)userdata;
    cod_destroy(instance);
}

static int HELIX_HOST_CALL cod_vfs_open(void* instance, const char* path) {
    return cod_open_dir(instance, path) > 0;
}

static void HELIX_HOST_CALL cod_vfs_close(void* instance) {
    cod_close(instance);
}

static int HELIX_HOST_CALL cod_vfs_verify(void* instance, const char* path, uint64_t* bytes) {
    CodPlugin* p = (CodPlugin*)instance;
    char candidates[3][256];
    unsigned char* raw = NULL;
    unsigned int length = 0;
    const char* source = path;
    if (!cod_archive_contains(p->archive, path)) {
        int count = bsp_candidate_paths(path, candidates, 3, NULL, 0);
        int i;
        for (i = 0; i < count; ++i)
            if (cod_archive_contains(p->archive, candidates[i])) break;
        if (i == count) return 0;
        source = candidates[i];
    }
    if (!cod_archive_read(p->archive, source, &raw, &length)) return -1;
    free(raw);
    *bytes = length;
    return 1;
}

static int HELIX_HOST_CALL cod_vfs_read(void* instance, const char* path,
                                      unsigned char** bytes, uint32_t* size) {
    unsigned int length = 0;
    if (!cod_read(instance, path, bytes, &length)) {
        return cod_contains(instance, path) ? -1 : 0;
    }
    *size = length;
    return 1;
}

static void HELIX_HOST_CALL cod_vfs_free(void* instance, unsigned char* bytes) {
    cod_free_buf(instance, bytes);
}

static int HELIX_HOST_CALL cod_vfs_enumerate(void* instance, hxVfsEmitFn emit, void* context) {
    char** names = NULL;
    unsigned int count = 0;
    int ok = 1;
    if (!cod_collect_names(instance, &names, &count)) return 0;
    for (unsigned int i = 0; i < count; ++i) {
        if (!emit(context, names[i])) {
            ok = 0;
            break;
        }
    }
    cod_free_list(instance, names, count);
    return ok;
}

static int mount_install(const hxVfsService* vfs, const char* type,
                         const hxTypeProvider* provider, const hxVfsOps* ops,
                         const char* path) {
    /* The listen server and client roles share the same mount. */
    if (vfs->mount(vfs->context, type, path)) return 1;
    return vfs->register_provider(vfs->context, type, provider, ops) &&
           vfs->mount(vfs->context, type, path) != 0;
}

#ifdef COD_SINGLEPLAYER
static int sibling_hxcod_main(char* out, size_t cap) {
    char self_path[4096];
    char* slash;
    if (!out || cap < 32) return 0;
    self_path[0] = '\0';
#ifdef _WIN32
    {
        HMODULE mod = NULL;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                                (LPCSTR)(void*)&sibling_hxcod_main, &mod) || !mod)
            return 0;
        if (!GetModuleFileNameA(mod, self_path, (DWORD)sizeof(self_path))) return 0;
    }
#else
    {
        Dl_info info;
        if (!dladdr((const void*)&sibling_hxcod_main, &info) || !info.dli_fname) return 0;
        snprintf(self_path, sizeof(self_path), "%s", info.dli_fname);
    }
#endif
    /* Strip filename -> .../hxcod_sp */
    slash = strrchr(self_path, '/');
    {
        char* bslash = strrchr(self_path, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
    }
    if (!slash) return 0;
    *slash = '\0';
    /* Strip hxcod_sp -> parent dir */
    slash = strrchr(self_path, '/');
    {
        char* bslash = strrchr(self_path, '\\');
        if (bslash && (!slash || bslash > slash)) slash = bslash;
    }
    if (!slash) return 0;
    *slash = '\0';
    return snprintf(out, cap, "%s/hxcod/Main", self_path) > 0;
}
#endif

#ifdef COD_SINGLEPLAYER
typedef struct CodSpSavePackCtx {
    const hxPackService* pack;
    char save_dir[1024];
    int sort_mode;
} CodSpSavePackCtx;

static CodSpSavePackCtx g_sp_save_pack;

static void sp_pack_refresh_saves(CodSpSavePackCtx* ctx) {
    CodSaveEntry entries[128];
    const char* values[128];
    const char* labels[128];
    char label_bufs[128][128];
    char selected[64];
    int n, i, sel_idx = 0;

    if (!ctx || !ctx->pack || !ctx->pack->set_feeder) return;
    n = cod_save_list(ctx->save_dir, ctx->sort_mode, entries, 128);
    selected[0] = '\0';
    if (ctx->pack->get_cvar) {
        ctx->pack->get_cvar(ctx->pack->context, "ui_savegame", selected, sizeof(selected));
    }
    for (i = 0; i < n; ++i) {
        values[i] = entries[i].slot;
        cod_save_format_label(&entries[i], label_bufs[i], sizeof(label_bufs[i]));
        labels[i] = label_bufs[i];
        if (selected[0] && cod_strcasecmp(selected, entries[i].slot) == 0) sel_idx = i;
    }
    ctx->pack->set_feeder(ctx->pack->context, "savegames", values, labels, (uint32_t)n);
    if (ctx->pack->set_cvar) {
        if (n > 0) {
            if (!selected[0]) ctx->pack->set_cvar(ctx->pack->context, "ui_savegame", entries[sel_idx].slot);
            ctx->pack->set_cvar(ctx->pack->context, "ui_savegame_title",
                                entries[sel_idx].header.title[0] ? entries[sel_idx].header.title : entries[sel_idx].slot);
            ctx->pack->set_cvar(ctx->pack->context, "ui_savegame_desc",
                                entries[sel_idx].header.description[0] ? entries[sel_idx].header.description : entries[sel_idx].header.map);
        } else {
            ctx->pack->set_cvar(ctx->pack->context, "ui_savegame_title", "");
            ctx->pack->set_cvar(ctx->pack->context, "ui_savegame_desc", "No saved games.");
        }
    }
}

static void HELIX_HOST_CALL sp_cmd_savegames_refresh(void* userdata, uint32_t argc, const char* const* argv) {
    (void)argc; (void)argv;
    sp_pack_refresh_saves((CodSpSavePackCtx*)userdata);
}

static void HELIX_HOST_CALL sp_cmd_savegames_sort(void* userdata, uint32_t argc, const char* const* argv) {
    CodSpSavePackCtx* ctx = (CodSpSavePackCtx*)userdata;
    if (!ctx) return;
    if (argc >= 2 && argv && argv[1]) {
        ctx->sort_mode = atoi(argv[1]) == 0 ? COD_SAVE_SORT_NAME : COD_SAVE_SORT_DATE;
    } else {
        ctx->sort_mode = (ctx->sort_mode == COD_SAVE_SORT_DATE) ? COD_SAVE_SORT_NAME : COD_SAVE_SORT_DATE;
    }
    sp_pack_refresh_saves(ctx);
}

static void HELIX_HOST_CALL sp_cmd_delsavegame(void* userdata, uint32_t argc, const char* const* argv) {
    CodSpSavePackCtx* ctx = (CodSpSavePackCtx*)userdata;
    char slot[64];
    if (!ctx || !ctx->pack) return;
    slot[0] = '\0';
    if (argc >= 2 && argv && argv[1] && argv[1][0]) {
        snprintf(slot, sizeof(slot), "%s", argv[1]);
    } else if (ctx->pack->get_cvar) {
        ctx->pack->get_cvar(ctx->pack->context, "ui_savegame", slot, sizeof(slot));
    }
    if (slot[0]) {
        cod_save_delete_file(ctx->save_dir, slot);
        if (ctx->pack->set_cvar) ctx->pack->set_cvar(ctx->pack->context, "ui_savegame", "");
    }
    sp_pack_refresh_saves(ctx);
}

static void HELIX_HOST_CALL sp_cmd_prepare_load(void* userdata, uint32_t argc, const char* const* argv) {
    CodSpSavePackCtx* ctx = (CodSpSavePackCtx*)userdata;
    char raw[64], slot[64];
    CodSaveHeader hdr;
    unsigned char* payload = NULL;
    size_t payload_size = 0;

    if (!ctx || !ctx->pack || !ctx->pack->set_cvar) return;
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_load_ready", "0");
    raw[0] = '\0';
    if (argc >= 2 && argv && argv[1] && argv[1][0]) {
        snprintf(raw, sizeof(raw), "%s", argv[1]);
    } else if (ctx->pack->get_cvar) {
        ctx->pack->get_cvar(ctx->pack->context, "ui_savegame", raw, sizeof(raw));
    }
    if (!raw[0] || !cod_save_sanitize_name(raw, slot, sizeof(slot))) return;
    if (!cod_save_read_file(ctx->save_dir, slot, &hdr, &payload, &payload_size)) return;
    free(payload);

    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_pending_load", slot);
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_last_save", slot);
    ctx->pack->set_cvar(ctx->pack->context, "ui_map", hdr.map);
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_load_ready", "1");
}

static void HELIX_HOST_CALL sp_cmd_prepare_continue(void* userdata, uint32_t argc, const char* const* argv) {
    CodSpSavePackCtx* ctx = (CodSpSavePackCtx*)userdata;
    char raw[64], slot[64];
    CodSaveHeader hdr;
    unsigned char* payload = NULL;
    size_t payload_size = 0;

    (void)argc; (void)argv;
    if (!ctx || !ctx->pack || !ctx->pack->set_cvar) return;
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_load_ready", "0");
    raw[0] = '\0';
    if (ctx->pack->get_cvar) {
        ctx->pack->get_cvar(ctx->pack->context, "ui_sp_last_save", raw, sizeof(raw));
    }
    if (!raw[0] || !cod_save_sanitize_name(raw, slot, sizeof(slot)) ||
        !cod_save_read_file(ctx->save_dir, slot, &hdr, &payload, &payload_size)) {
        if (!cod_save_find_latest(ctx->save_dir, slot, sizeof(slot)) ||
            !cod_save_read_file(ctx->save_dir, slot, &hdr, &payload, &payload_size)) {
            return;
        }
    }
    free(payload);

    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_pending_load", slot);
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_last_save", slot);
    ctx->pack->set_cvar(ctx->pack->context, "ui_map", hdr.map);
    ctx->pack->set_cvar(ctx->pack->context, "ui_sp_load_ready", "1");
}
#endif

static int cod_pack_setup(const hxHostFacade* host) {
#ifdef COD_SINGLEPLAYER
    static const char type[] = "codsp.install";
#else
    static const char type[] = "cod.install";
#endif
    static const hxVfsOps ops = {
        HELIX_VFS_OPS_VERSION, sizeof(hxVfsOps), cod_vfs_open, cod_vfs_close,
        cod_vfs_read, cod_vfs_free, cod_vfs_enumerate, cod_vfs_verify
    };
    if (!host || host->version != HELIX_HOST_FACADE_VERSION ||
        host->struct_size < offsetof(hxHostFacade, vfs) + sizeof(host->vfs)) return 0;
    if (host->struct_size >= offsetof(hxHostFacade, pack) + sizeof(host->pack)) {
        const hxPackService* pack = host->pack;
        if (pack && pack->struct_size >= offsetof(hxPackService, set_rules) + sizeof(pack->set_rules) && pack->set_rules) {
#ifdef COD_SINGLEPLAYER
            static const char kCodCommandAliases[] =
                "commandalias=activate:use\n"
                "commandalias=gostand:jump\n"
                "commandalias=gocrouch:crouch\n"
                "commandalias=goprone:prone\n"
                "commandalias=toggleads_throw:ads\n"
                "loadingkey=CGAME_LOADING\n"
                "controls=pose,ads,aim:mouse2,weap3:4,pistol:3,weapalt:M,leanleft:Q,leanright:E\n"
                "keycmd=F5:quicksave,F9:quickload\n"
                "menu=ui/scoreboard.menu,ui/weapon_switch.menu\n"
                "menus=ui/menus.txt\n"
                "nation=cvar:g_allies,team:1:4,british:2,russian:3,default:1\n"
                "viewhand=cod/viewhands\n"
                "viewhandfit=1\n"
                "reticle=Springfield:full,FG42:post\n"
                "healthmodel=xmodel/health_medium\n"
                "menu_roots=options_menu,save_load_menu,briefing\n";
#else
            static const char kCodCommandAliases[] =
                "commandalias=activate:use\n"
                "commandalias=gostand:jump\n"
                "commandalias=gocrouch:crouch\n"
                "commandalias=goprone:prone\n"
                "commandalias=toggleads_throw:ads\n"
                "gametypename=dm:Deathmatch,tdm:Team Deathmatch,sd:Search & Destroy,re:Retrieval,hq:Headquarters,bel:Behind Enemy Lines\n"
                "gametypefile=maps/mp/gametypes\n"
                "loadingkey=CGAME_LOADING\n"
                "controls=pose,ads,aim:mouse2,weap3:4,pistol:3,weapalt:M,leanleft:Q,leanright:E\n"
                "quickmessage=quickmessage\n"
                "keycmd=V:quickmessage\n"
                "playercmd=team,weapon\n"
                "menu=ui_mp/wm_quickmessage.menu,ui/scoreboard.menu,ui/weapon_switch.menu\n"
                "menus=ui_mp/menus.txt\n"
                "nation=cvar:g_allies,team:1:4,british:2,russian:3,default:1\n"
                "teamhud=cvar:g_team,negative:spectator,1:axis,default:allies\n"
                "nationhud=menu:ui_menu_weapon,voice:ui_voice_prefix,prefix:weapon_,1:american,2:british,3:russian,4:german\n"
                "mapcvar=g_allies,g_axis,ui_voice_allies,ui_voice_axis,scr_layoutimage\n"
                "voicecvar=team:1:ui_voice_axis,default:ui_voice_allies,menu:weapon_\n"
                "voiceffa=dm\n"
                "viewhand=cod/viewhands\n"
                "viewhandfit=1\n"
                "reticle=Springfield:full,FG42:post\n"
                "healthmodel=xmodel/health_medium\n"
                /* Create Server opens both of its panels simultaneously. */
                "menu_roots=joinserver,options_multi,options_menu,mods_menu\n"
                "modfeeder=codmods:stock:Call of Duty\n"
                "spawnclass=dm:mp_deathmatch_spawn,tdm:mp_teamdeathmatch_spawn,1:axis,2:allied\n"
                "intermission=any:mp_global_intermission,dm:deathmatch_intermission,tdm:teamdeathmatch_intermission\n";
#endif
            /* Both roles call this with the same text, so the second call succeeds.
             * A rejected string must not block the CoD content mount. */
            (void)pack->set_rules(pack->context, kCodCommandAliases);
        }
    }
    const hxVfsService* vfs = host->vfs;
    if (!vfs || vfs->version != HELIX_VFS_SERVICE_VERSION ||
        vfs->struct_size < offsetof(hxVfsService, archives) + sizeof(vfs->archives) ||
        !vfs->mount || !vfs->register_provider) return 0;
    if (vfs->struct_size >= offsetof(hxVfsService, cache_dir) + sizeof(vfs->cache_dir) &&
        vfs->cache_dir && vfs->cache_dir[0]) {
        snprintf(g_cod_host_cache_dir, sizeof(g_cod_host_cache_dir), "%s", vfs->cache_dir);
    }
#ifdef COD_SINGLEPLAYER
    if (host->struct_size >= offsetof(hxHostFacade, pack) + sizeof(host->pack) && host->pack) {
        const hxPackService* pack = host->pack;
        cod_save_dir_resolve(NULL, g_cod_host_cache_dir, g_sp_save_pack.save_dir, sizeof(g_sp_save_pack.save_dir));
        g_sp_save_pack.pack = pack;
        g_sp_save_pack.sort_mode = COD_SAVE_SORT_DATE;
        if (pack->struct_size >= offsetof(hxPackService, set_cvar) + sizeof(pack->set_cvar) && pack->set_cvar) {
            pack->set_cvar(pack->context, "ui_sp_save_dir", g_sp_save_pack.save_dir);
            pack->set_cvar(pack->context, "ui_multiplayer", "0");
        }
        if (pack->struct_size >= offsetof(hxPackService, set_feeder) + sizeof(pack->set_feeder) &&
            pack->add_command && pack->set_feeder) {
            pack->add_command(pack->context, "sp_savegames_refresh", &g_sp_save_pack, sp_cmd_savegames_refresh);
            pack->add_command(pack->context, "sp_savegames_sort", &g_sp_save_pack, sp_cmd_savegames_sort);
            pack->add_command(pack->context, "sp_prepare_load", &g_sp_save_pack, sp_cmd_prepare_load);
            pack->add_command(pack->context, "sp_prepare_continue", &g_sp_save_pack, sp_cmd_prepare_continue);
            pack->add_command(pack->context, "delsavegame", &g_sp_save_pack, sp_cmd_delsavegame);
            sp_pack_refresh_saves(&g_sp_save_pack);
        }
    }
#endif
    const hxVfsArchiveService* archives = vfs->archives;
    if (!archives) return 0;
    const hxTypeProvider provider = {
        HELIX_TYPE_PROVIDER_VERSION, sizeof(hxTypeProvider), (void*)archives,
        cod_vfs_create, cod_vfs_destroy
    };
    const char* root = getenv("HELIX_COD_ROOT");
    if (root && *root) {
        if (mount_install(vfs, type, &provider, &ops, root)) return 1;
        fprintf(stderr, "hxfs_cod: no readable CoD PK3 packages in HELIX_COD_ROOT (%s).\n", root);
        return 0;
    }

    /* The host resolves relative mount paths beside the pack library. */
    if (mount_install(vfs, type, &provider, &ops, "Main")) return 1;
#ifdef COD_SINGLEPLAYER
    /* Share the retail PK3 install under sibling hxcod/Main without duplicating files. */
    {
        char sibling_main[4096];
        if (sibling_hxcod_main(sibling_main, sizeof(sibling_main)) &&
            mount_install(vfs, type, &provider, &ops, sibling_main))
            return 1;
    }
#endif
#ifdef _WIN32
    const char* steam_base = getenv("ProgramFiles(x86)");
    const char* steam_suffix = "/Steam/steamapps/common/Call of Duty/Main";
#else
    const char* steam_base = getenv("HOME");
    const char* steam_suffix = "/.local/share/Steam/steamapps/common/Call of Duty/Main";
#endif
    if (steam_base && *steam_base) {
        char steam_path[4096];
        int length = snprintf(steam_path, sizeof(steam_path), "%s%s", steam_base, steam_suffix);
        if (length > 0 && (size_t)length < sizeof(steam_path) &&
            mount_install(vfs, type, &provider, &ops, steam_path)) return 1;
    }
    fprintf(stderr, "hxfs_cod: no readable CoD PK3 packages in Main beside the module or the default Steam installation. Set HELIX_COD_ROOT to the retail Main directory.\n");
    return 0;
}

HXFS_EXPORT int HELIX_HOST_CALL helix_game_server(const hxHostFacade* host) {
    return cod_pack_setup(host);
}

HXFS_EXPORT int HELIX_HOST_CALL helix_game_client(const hxHostFacade* host) {
    return cod_pack_setup(host);
}
