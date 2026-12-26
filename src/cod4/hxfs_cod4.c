/*
 * hxfs_cod4 — stock CoD4 IWD mount for Helix.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * Opens the retail main packs only: iw_NN.iwd, then localized_*_iwNN.iwd.
 * A later pack wins. Mods/ and any other .iwd name are ignored. A loose
 * IBSP 22 .d3dbsp under raw/ is a map. A zone fastfile whose name starts
 * with mp_ is a map too: its clipmap brushes are the geometry. Other
 * fastfiles supply raw files (GSC, cfg, menu). IWI bytes stay in the IWD
 * for the host decoder. Models stay on the host xmodel path.
 */

#include "helix/fs/iasset_plugin.h"
#include "helix/game/ihost_facade.h"
#include "../common/hxfs_cache.h"
#include "cod4_bsp.h"
#include "cod4_console.h"
#include "cod4_ffmap.h"
#include "cod4_iwi_wavelet.h"
#include "ff_file.h"
#include "zip_file.h"

#include <ctype.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define HXFS_EXPORT __declspec(dllexport)
#include <windows.h>
#define hxfs_strcasecmp _stricmp
#else
#define HXFS_EXPORT __attribute__((visibility("default")))
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#define hxfs_strcasecmp strcasecmp
#endif

typedef struct Cod4Pack {
    char* path;
    int group;
    int ver;
    ZipFile* zip;
} Cod4Pack;

typedef struct Cod4Zone {
    char* path;
    char* base;
    FfFile* ff;
    int pin;
    int tick;
} Cod4Zone;

typedef struct Cod4Bsp {
    char* path;
    char* vname;
    int from_ff;
} Cod4Bsp;

typedef struct Cod4Plugin {
    hxAssetPlugin api;
    Cod4Pack* packs;
    int count;
    int cap;
    Cod4Zone* zones;
    int zcount;
    int zcap;
    int tick;
    Cod4Bsp* bsps;
    int bcount;
    int bcap;
    unsigned char* tables;
    unsigned int tables_n;
    int tables_ready;
    unsigned char* sound_aliases;
    unsigned int sound_aliases_n;
    int sound_aliases_ready;
    Cod4LoadedWav* loaded_wavs;
    unsigned int loaded_wav_count;
    /* Absolute mount root captured by cod4_vfs_open; raw/ is resolved
       against it as <root>/raw/<name> (or <root>/main/raw/<name> when the
       pack lives in the main/ subdirectory). */
    char* mount_root;
    unsigned int zones_fp;
    ZipFile* preconv_iwd;
    void* preconv_iwd_lock;
} Cod4Plugin;

#define COD4_CACHE_TAG 0xC0D40001u
#define COD4_MAP_CACHE_TAG 0xC0D40007u
#define COD4_VIEWHAND_CACHE_TAG 0xC0D4000Cu
static char g_cod4_cache_dir[512] = "";

static void cod4_set_cache_dir(hxAssetPlugin* self, const char* dir) {
    (void)self;
    if (dir && dir[0]) snprintf(g_cod4_cache_dir, sizeof(g_cod4_cache_dir), "%s", dir);
    else g_cod4_cache_dir[0] = '\0';
}

static const char* cod4_cache_dir(void) {
    if (g_cod4_cache_dir[0]) return g_cod4_cache_dir;
    const char* env = getenv("HXFS_CACHE_DIR");
    return (env && env[0]) ? env : NULL;
}

static void cod4_close_preconv_iwd(Cod4Plugin* p) {
    if (!p) return;
    if (p->preconv_iwd) {
        zip_close(p->preconv_iwd);
        p->preconv_iwd = NULL;
    }
    if (p->preconv_iwd_lock) {
        hxfs_cache_unlock_readonly(p->preconv_iwd_lock);
        p->preconv_iwd_lock = NULL;
    }
}

static void cod4_try_mount_preconv_iwd(Cod4Plugin* p) {
    const char* cdir = cod4_cache_dir();
    char iwd_path[1024];
    char crc_path[1100];
    char line[128];
    unsigned int tag = 0, src = 0, pay_crc = 0, pay_sz = 0;
    unsigned char* bytes = NULL;
    unsigned int got_sz = 0;
    FILE* f;
    if (!p || !cdir || !p->zones_fp) return;
    snprintf(iwd_path, sizeof(iwd_path), "%s/ff_preconverted.iwd", cdir);
    snprintf(crc_path, sizeof(crc_path), "%s.crc", iwd_path);
    f = fopen(crc_path, "rb");
    if (!f) return;
    if (!fgets(line, sizeof(line), f)) { fclose(f); return; }
    fclose(f);
    if (sscanf(line, "v2 %x %x %x %u", &tag, &src, &pay_crc, &pay_sz) != 4) return;
    if (tag != COD4_CACHE_TAG || src != p->zones_fp || pay_sz == 0) return;

    p->preconv_iwd_lock = hxfs_cache_lock_readonly(iwd_path);
    if (!p->preconv_iwd_lock) return;

    f = fopen(iwd_path, "rb");
    if (!f) { cod4_close_preconv_iwd(p); return; }
    bytes = (unsigned char*)malloc(pay_sz);
    if (!bytes) { fclose(f); cod4_close_preconv_iwd(p); return; }
    got_sz = (unsigned int)fread(bytes, 1, pay_sz, f);
    fclose(f);
    if (got_sz != pay_sz || hxfs_cache_crc32(bytes, pay_sz) != pay_crc) {
        free(bytes);
        cod4_close_preconv_iwd(p);
        return;
    }
    free(bytes);
    p->preconv_iwd = zip_open_file(iwd_path);
    if (!p->preconv_iwd) cod4_close_preconv_iwd(p);
}

static void cod4_close_zones(Cod4Plugin* p) {
    int i;
    if (!p) return;
    for (i = 0; i < p->zcount; i++) {
        ff_close(p->zones[i].ff);
        free(p->zones[i].path);
        free(p->zones[i].base);
    }
    free(p->zones);
    p->zones = NULL;
    p->zcount = 0;
    p->zcap = 0;
    p->tick = 0;
}

static void cod4_close_bsps(Cod4Plugin* p) {
    int i;
    if (!p) return;
    for (i = 0; i < p->bcount; i++) {
        free(p->bsps[i].path);
        free(p->bsps[i].vname);
    }
    free(p->bsps);
    p->bsps = NULL;
    p->bcount = 0;
    p->bcap = 0;
}

static void cod4_close_all(Cod4Plugin* p) {
    int i;
    if (!p) return;
    for (i = 0; i < p->count; i++) {
        zip_close(p->packs[i].zip);
        free(p->packs[i].path);
    }
    free(p->packs);
    p->packs = NULL;
    p->count = 0;
    p->cap = 0;
    free(p->tables);
    p->tables = NULL;
    p->tables_n = 0;
    p->tables_ready = 0;
    free(p->sound_aliases);
    p->sound_aliases = NULL;
    p->sound_aliases_n = 0;
    p->sound_aliases_ready = 0;
    cod4_ff_free_loaded_wavs(p->loaded_wavs, p->loaded_wav_count);
    p->loaded_wavs = NULL;
    p->loaded_wav_count = 0;
    cod4_close_preconv_iwd(p);
    cod4_close_zones(p);
    cod4_close_bsps(p);
    free(p->mount_root);
    p->mount_root = NULL;
    p->zones_fp = 0;
}

/* maps/mp/mp_backlot.gsc and maps/createfx/mp_backlot_fx.gsc -> mp_backlot.ff.
 * Shared scripts (gametypes, ui) return 0 and are resolved from the common zones. */
int cod4_zone_for_name(const char* name, char* out, int cap) {
    const char* base = name;
    const char* dot;
    char stem[128];
    size_t n, i;
    if (!name || !out || cap < 8) return 0;
    for (i = 0; name[i]; i++) if (name[i] == '/' || name[i] == '\\') base = name + i + 1;
    dot = strrchr(base, '.');
    if (!dot || hxfs_strcasecmp(dot, ".gsc") != 0) return 0;
    n = (size_t)(dot - base);
    if (n < 4 || n >= sizeof(stem)) return 0;
    memcpy(stem, base, n);
    stem[n] = 0;
    for (i = 0; i < n; i++) if (stem[i] >= 'A' && stem[i] <= 'Z') stem[i] = (char)(stem[i] - 'A' + 'a');
    if (n > 3 && strcmp(stem + n - 3, "_fx") == 0) {
        n -= 3;
        stem[n] = 0;
    } else if (n > 4 && strcmp(stem + n - 4, "_art") == 0) {
        n -= 4;
        stem[n] = 0;
    }
    if (n < 4 || strncmp(stem, "mp_", 3) != 0) return 0;
    if ((int)n + 4 >= cap) return 0;
    memcpy(out, stem, n);
    memcpy(out + n, ".ff", 4);
    return 1;
}

static const char* base_name(const char* path) {
    const char* s = path;
    const char* b = path;
    if (!path) return "";
    for (s = path; *s; s++) {
        if (*s == '/' || *s == '\\') b = s + 1;
    }
    return b;
}

static int path_has_mods(const char* path) {
    const char* s = path;
    while (s && *s) {
        const char* e = s;
        char tok[16];
        int n = 0;
        while (*e && *e != '/' && *e != '\\') e++;
        while (s < e && n < (int)sizeof(tok) - 1) {
            char c = *s++;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            tok[n++] = c;
        }
        tok[n] = 0;
        if (strcmp(tok, "mods") == 0) return 1;
        s = *e ? e + 1 : e;
    }
    return 0;
}

static int all_digits(const char* s, int n) {
    int i;
    if (n <= 0) return 0;
    for (i = 0; i < n; i++) if (s[i] < '0' || s[i] > '9') return 0;
    return 1;
}

static int parse_stock(const char* base, int* group, int* ver) {
    size_t n;
    char name[260];
    size_t i;
    int v;
    if (!base || !group || !ver) return 0;
    n = strlen(base);
    if (n < 8 || n >= sizeof(name) || hxfs_strcasecmp(base + n - 4, ".iwd") != 0) return 0;
    n -= 4;
    for (i = 0; i < n; i++) {
        char c = base[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        name[i] = c;
    }
    name[n] = 0;
    if (n > 3 && name[0] == 'i' && name[1] == 'w' && name[2] == '_' && all_digits(name + 3, (int)n - 3)) {
        v = 0;
        for (i = 3; i < n; i++) v = v * 10 + (name[i] - '0');
        *group = 0;
        *ver = v;
        return 1;
    }
    if (n > 16 && strncmp(name, "localized_", 10) == 0) {
        const char* iw = NULL;
        const char* p;
        for (p = name; *p; p++) {
            if (p[0] == '_' && p[1] == 'i' && p[2] == 'w') iw = p;
        }
        if (!iw || iw == name + 9) return 0;
        if (!all_digits(iw + 3, (int)strlen(iw + 3))) return 0;
        v = 0;
        for (p = iw + 3; *p; p++) v = v * 10 + (*p - '0');
        *group = 1;
        *ver = v;
        return 1;
    }
    return 0;
}

static int is_dir(const char* path) {
#if defined(_WIN32)
    DWORD a = GetFileAttributesA(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
#else
    struct stat st;
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static int add_pack(Cod4Plugin* p, const char* path, int group, int ver) {
    ZipFile* z;
    Cod4Pack* grown;
    if (p->count == p->cap) {
        int ncap = p->cap ? p->cap * 2 : 8;
        grown = (Cod4Pack*)realloc(p->packs, (size_t)ncap * sizeof(Cod4Pack));
        if (!grown) return 0;
        p->packs = grown;
        p->cap = ncap;
    }
    z = zip_open_file(path);
    if (!z) return 0;
    p->packs[p->count].path = (char*)malloc(strlen(path) + 1);
    if (!p->packs[p->count].path) {
        zip_close(z);
        return 0;
    }
    memcpy(p->packs[p->count].path, path, strlen(path) + 1);
    p->packs[p->count].group = group;
    p->packs[p->count].ver = ver;
    p->packs[p->count].zip = z;
    p->count++;
    return 1;
}

static int cmp_pack(const void* a, const void* b) {
    const Cod4Pack* pa = (const Cod4Pack*)a;
    const Cod4Pack* pb = (const Cod4Pack*)b;
    if (pa->group != pb->group) return pa->group < pb->group ? -1 : 1;
    if (pa->ver != pb->ver) return pa->ver < pb->ver ? -1 : 1;
    return strcmp(pa->path, pb->path);
}

static int collect_dir(const char* dir, Cod4Pack** out, int* count) {
    Cod4Pack* packs = NULL;
    int n = 0, cap = 0;
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE find;
    char search[512];
    snprintf(search, sizeof(search), "%s/*", dir);
    find = FindFirstFileA(search, &fd);
    if (find == INVALID_HANDLE_VALUE) {
        *out = NULL;
        *count = 0;
        return 1;
    }
    do {
        int group = 0, ver = 0;
        char path[512];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        if (!parse_stock(fd.cFileName, &group, &ver)) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, fd.cFileName);
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            packs = (Cod4Pack*)realloc(packs, (size_t)cap * sizeof(Cod4Pack));
            if (!packs) {
                FindClose(find);
                return 0;
            }
        }
        packs[n].path = (char*)malloc(strlen(path) + 1);
        if (!packs[n].path) {
            FindClose(find);
            return 0;
        }
        memcpy(packs[n].path, path, strlen(path) + 1);
        packs[n].group = group;
        packs[n].ver = ver;
        packs[n].zip = NULL;
        n++;
    } while (FindNextFileA(find, &fd));
    FindClose(find);
#else
    DIR* d = opendir(dir);
    struct dirent* ent;
    if (!d) {
        *out = NULL;
        *count = 0;
        return 1;
    }
    while ((ent = readdir(d)) != NULL) {
        int group = 0, ver = 0;
        char path[512];
        if (!parse_stock(ent->d_name, &group, &ver)) continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            packs = (Cod4Pack*)realloc(packs, (size_t)cap * sizeof(Cod4Pack));
            if (!packs) {
                closedir(d);
                return 0;
            }
        }
        packs[n].path = (char*)malloc(strlen(path) + 1);
        if (!packs[n].path) {
            closedir(d);
            return 0;
        }
        memcpy(packs[n].path, path, strlen(path) + 1);
        packs[n].group = group;
        packs[n].ver = ver;
        packs[n].zip = NULL;
        n++;
    }
    closedir(d);
#endif
    *out = packs;
    *count = n;
    return 1;
}

static int add_zone(Cod4Plugin* p, const char* path) {
    const char* base = base_name(path);
    size_t n = strlen(base);
    Cod4Zone* grown;
    char* path_copy;
    char* base_copy;
    int i;
    if (n < 4 || hxfs_strcasecmp(base + n - 3, ".ff") != 0) return 0;
    if (n > 8 && hxfs_strcasecmp(base + n - 8, "_load.ff") == 0) return 0;
    for (i = 0; i < p->zcount; i++) if (hxfs_strcasecmp(p->zones[i].base, base) == 0) return 0;
    if (p->zcount == p->zcap) {
        int ncap = p->zcap ? p->zcap * 2 : 8;
        grown = (Cod4Zone*)realloc(p->zones, (size_t)ncap * sizeof(Cod4Zone));
        if (!grown) return 0;
        p->zones = grown;
        p->zcap = ncap;
    }
    path_copy = (char*)malloc(strlen(path) + 1);
    base_copy = (char*)malloc(n + 1);
    if (!path_copy || !base_copy) {
        free(path_copy);
        free(base_copy);
        return 0;
    }
    memcpy(path_copy, path, strlen(path) + 1);
    memcpy(base_copy, base, n + 1);
    p->zones[p->zcount].path = path_copy;
    p->zones[p->zcount].base = base_copy;
    p->zones[p->zcount].ff = NULL;
    p->zones[p->zcount].pin = 0;
    p->zones[p->zcount].tick = 0;
    p->zcount++;
    return 1;
}

static void scan_ff_dir(Cod4Plugin* p, const char* dir) {
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE find;
    char search[512];
    snprintf(search, sizeof(search), "%s/*", dir);
    find = FindFirstFileA(search, &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        char path[512];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (fd.cFileName[0] == '.') continue;
            snprintf(path, sizeof(path), "%s/%s", dir, fd.cFileName);
            if (!path_has_mods(path)) scan_ff_dir(p, path);
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, fd.cFileName);
        add_zone(p, path);
    } while (FindNextFileA(find, &fd));
    FindClose(find);
#else
    DIR* d = opendir(dir);
    struct dirent* ent;
    if (!d) return;
    while ((ent = readdir(d)) != NULL) {
        char path[512];
        if (ent->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (path_has_mods(path)) continue;
        if (is_dir(path)) scan_ff_dir(p, path);
        else add_zone(p, path);
    }
    closedir(d);
#endif
}

static void parent_dir(const char* path, char* out, size_t cap) {
    size_t n = path ? strlen(path) : 0;
    while (n && (path[n - 1] == '/' || path[n - 1] == '\\')) n--;
    while (n && path[n - 1] != '/' && path[n - 1] != '\\') n--;
    while (n && (path[n - 1] == '/' || path[n - 1] == '\\')) n--;
    if (n >= cap) n = cap ? cap - 1 : 0;
    if (n && path) memcpy(out, path, n);
    if (cap) out[n] = 0;
}

static void attach_zones(Cod4Plugin* p, const char* game_root) {
    char zone[512];
    if (!game_root || !game_root[0]) return;
    snprintf(zone, sizeof(zone), "%s/zone", game_root);
    if (!is_dir(zone) || path_has_mods(zone)) return;
    scan_ff_dir(p, zone);
}

/* raw/maps/mp/mp_test.d3dbsp -> maps/mp/mp_test.hxmap. A bare file name lands in maps/. */
static int bsp_virtual_name(const char* path, char* out, int cap) {
    const char* s = path;
    const char* hit = NULL;
    int n = 0;
    if (!path || cap < 16) return 0;
    for (; *s; s++) {
        char c0 = s[0], c1 = s[1], c2 = s[2], c3 = s[3];
        if (c0 >= 'A' && c0 <= 'Z') c0 = (char)(c0 - 'A' + 'a');
        if (c1 >= 'A' && c1 <= 'Z') c1 = (char)(c1 - 'A' + 'a');
        if (c2 >= 'A' && c2 <= 'Z') c2 = (char)(c2 - 'A' + 'a');
        if (c3 >= 'A' && c3 <= 'Z') c3 = (char)(c3 - 'A' + 'a');
        if ((s == path || s[-1] == '/' || s[-1] == '\\') && c0 == 'm' && c1 == 'a' && c2 == 'p' && c3 == 's' &&
            (s[4] == '/' || s[4] == '\\'))
            hit = s;
    }
    if (!hit) {
        const char* base = base_name(path);
        size_t bl = strlen(base);
        if (bl < 8 || hxfs_strcasecmp(base + bl - 7, ".d3dbsp") != 0) return 0;
        if ((int)bl + 2 >= cap) return 0;
        memcpy(out, "maps/", 5);
        n = 5;
        while (*base && *base != '.' && n + 1 < cap) {
            char c = *base++;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            out[n++] = c;
        }
        if (n + 7 >= cap) return 0;
        memcpy(out + n, ".hxmap", 7);
        return 1;
    }
    for (s = hit; *s && hxfs_strcasecmp(s, ".d3dbsp") != 0 && n + 8 < cap; s++) {
        char c = *s;
        if (c == '\\') c = '/';
        else if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out[n++] = c;
    }
    if (hxfs_strcasecmp(s, ".d3dbsp") != 0 || n + 7 >= cap) return 0;
    memcpy(out + n, ".hxmap", 7);
    return 1;
}

static int add_named(Cod4Plugin* p, const char* path, const char* vname, int from_ff) {
    Cod4Bsp* grown;
    char* path_copy;
    char* name_copy;
    int i;
    size_t n;
    if (!path || !vname || !vname[0]) return 0;
    n = strlen(path);
    for (i = 0; i < p->bcount; i++) if (hxfs_strcasecmp(p->bsps[i].vname, vname) == 0) return 0;
    if (p->bcount == p->bcap) {
        int ncap = p->bcap ? p->bcap * 2 : 8;
        grown = (Cod4Bsp*)realloc(p->bsps, (size_t)ncap * sizeof(Cod4Bsp));
        if (!grown) return 0;
        p->bsps = grown;
        p->bcap = ncap;
    }
    path_copy = (char*)malloc(n + 1);
    name_copy = (char*)malloc(strlen(vname) + 1);
    if (!path_copy || !name_copy) {
        free(path_copy);
        free(name_copy);
        return 0;
    }
    memcpy(path_copy, path, n + 1);
    memcpy(name_copy, vname, strlen(vname) + 1);
    p->bsps[p->bcount].path = path_copy;
    p->bsps[p->bcount].vname = name_copy;
    p->bsps[p->bcount].from_ff = from_ff;
    p->bcount++;
    return 1;
}

static int add_bsp_named(Cod4Plugin* p, const char* path, const char* vname) {
    size_t n = path ? strlen(path) : 0;
    if (n < 8 || hxfs_strcasecmp(path + n - 7, ".d3dbsp") != 0) return 0;
    return add_named(p, path, vname, 0);
}

static int add_bsp(Cod4Plugin* p, const char* path) {
    char vname[256];
    if (!bsp_virtual_name(path, vname, (int)sizeof(vname))) return 0;
    if (!add_bsp_named(p, path, vname)) return 0;
    /* The menu loads "mp_test", which the host resolves as maps/mp_test.hxmap. */
    if (strncmp(vname, "maps/mp/", 8) == 0) {
        char alias[256];
        snprintf(alias, sizeof(alias), "maps/%s", vname + 8);
        add_bsp_named(p, path, alias);
    }
    return 1;
}

static void scan_bsp_dir(Cod4Plugin* p, const char* dir) {
#if defined(_WIN32)
    WIN32_FIND_DATAA fd;
    HANDLE find;
    char search[512];
    snprintf(search, sizeof(search), "%s/*", dir);
    find = FindFirstFileA(search, &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        char path[512];
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (fd.cFileName[0] == '.') continue;
            snprintf(path, sizeof(path), "%s/%s", dir, fd.cFileName);
            if (!path_has_mods(path)) scan_bsp_dir(p, path);
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, fd.cFileName);
        add_bsp(p, path);
    } while (FindNextFileA(find, &fd));
    FindClose(find);
#else
    DIR* d = opendir(dir);
    struct dirent* ent;
    if (!d) return;
    while ((ent = readdir(d)) != NULL) {
        char path[512];
        if (ent->d_name[0] == '.') continue;
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        if (path_has_mods(path)) continue;
        if (is_dir(path)) scan_bsp_dir(p, path);
        else add_bsp(p, path);
    }
    closedir(d);
#endif
}

static void attach_ff_maps(Cod4Plugin* p) {
    int i;
    for (i = 0; i < p->zcount; i++) {
        const char* base = p->zones[i].base;
        size_t n;
        char stem[128];
        char vname[160];
        char alias[160];
        if (!base) continue;
        n = strlen(base);
        if (n < 7 || n >= sizeof(stem) + 3) continue;
        if ((base[0] != 'm' && base[0] != 'M') || (base[1] != 'p' && base[1] != 'P') || base[2] != '_') continue;
        if (hxfs_strcasecmp(base + n - 3, ".ff") != 0) continue;
        memcpy(stem, base, n - 3);
        stem[n - 3] = 0;
        snprintf(vname, sizeof(vname), "maps/mp/%s.hxmap", stem);
        snprintf(alias, sizeof(alias), "maps/%s.hxmap", stem);
        add_named(p, p->zones[i].path, vname, 1);
        add_named(p, p->zones[i].path, alias, 1);
    }
}

static void attach_bsps(Cod4Plugin* p, const char* game_root) {
    char raw[512];
    if (!game_root || !game_root[0]) return;
    snprintf(raw, sizeof(raw), "%s/raw", game_root);
    if (!is_dir(raw) || path_has_mods(raw)) return;
    scan_bsp_dir(p, raw);
}

static Cod4Bsp* find_bsp(Cod4Plugin* p, const char* name) {
    int i;
    if (!name) return NULL;
    for (i = 0; i < p->bcount; i++) if (hxfs_strcasecmp(p->bsps[i].vname, name) == 0) return &p->bsps[i];
    return NULL;
}

static int read_whole(const char* path, unsigned char** out, unsigned int* out_size) {
    FILE* f = fopen(path, "rb");
    long sz;
    unsigned char* buf;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    sz = ftell(f);
    if (sz < 12 || sz > 256L * 1024L * 1024L) {
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    buf = (unsigned char*)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    *out = buf;
    *out_size = (unsigned int)sz;
    return 1;
}

static int raw_hidden(const char* name) {
    return !name || strcmp(name, "zone.bin") == 0 || strcmp(name, "ff.profile") == 0;
}

/* Plain reader for arbitrary loose files. Unlike read_whole it has no
 * minimum-size guard (retail .menu/.inc files can be small) and no
 * artificial cap. Returns 1 on success with *out and *out_size set
 * (caller frees), 0 on failure. */
static int plain_read(const char* path, unsigned char** out, unsigned int* out_size) {
    FILE* f = fopen(path, "rb");
    long sz;
    unsigned char* buf;
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return 0;
    }
    sz = ftell(f);
    if (sz < 0 || sz > 256L * 1024L * 1024L) {
        fclose(f);
        return 0;
    }
    if (fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    buf = (unsigned char*)malloc((size_t)sz + 1u);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    buf[sz] = 0;
    *out = buf;
    *out_size = (unsigned int)sz;
    return 1;
}

static Cod4Zone* zone_by_base(Cod4Plugin* p, const char* base) {
    int i;
    for (i = 0; i < p->zcount; i++) if (hxfs_strcasecmp(p->zones[i].base, base) == 0) return &p->zones[i];
    return NULL;
}

static void zone_evict(Cod4Plugin* p) {
    int i, open_n = 0, oldest = -1;
    for (i = 0; i < p->zcount; i++) if (p->zones[i].ff && !p->zones[i].pin) open_n++;
    while (open_n >= 3) {
        oldest = -1;
        for (i = 0; i < p->zcount; i++) {
            if (!p->zones[i].ff || p->zones[i].pin) continue;
            if (oldest < 0 || p->zones[i].tick < p->zones[oldest].tick) oldest = i;
        }
        if (oldest < 0) return;
        ff_close(p->zones[oldest].ff);
        p->zones[oldest].ff = NULL;
        open_n--;
    }
}

static FfFile* zone_file(Cod4Plugin* p, Cod4Zone* z) {
    if (!z) return NULL;
    if (!z->ff) {
        zone_evict(p);
        z->ff = ff_open_file(z->path);
    }
    if (!z->ff) return NULL;
    z->tick = ++p->tick;
    return z->ff;
}

static FfFile* find_raw(Cod4Plugin* p, const char* name) {
    /* ui_mp.ff contains compiled MenuList assets, not raw .menu text.
       Feeding it to the legacy RawFile scanner can misidentify MenuList headers. */
    static const char* shared[] = {
        "code_post_gfx_mp.ff", "common_mp.ff", "localized_code_post_gfx_mp.ff",
        "localized_common_mp.ff", "code_post_gfx.ff", "common.ff"
    };
    char base[128];
    int i;
    if (raw_hidden(name)) return NULL;
    if (cod4_zone_for_name(name, base, (int)sizeof(base))) {
        FfFile* f = zone_file(p, zone_by_base(p, base));
        if (f && ff_contains(f, name)) return f;
    }
    for (i = 0; i < (int)(sizeof(shared) / sizeof(shared[0])); i++) {
        Cod4Zone* z = zone_by_base(p, shared[i]);
        FfFile* f;
        if (!z) continue;
        /* A miss visits all six shared zones. Cycling four of them through
         * three LRU slots used to reinflate them on every missing path. */
        z->pin = 1;
        f = zone_file(p, z);
        if (f && ff_contains(f, name)) return f;
    }
    return NULL;
}

static int cod4_open_dir(hxAssetPlugin* self, const char* dir_path) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    char main_dir[512];
    const char* scan;
    Cod4Pack* found = NULL;
    int n = 0, i, opened = 0;
    if (!p) return 0;
    cod4_close_all(p);
    if (!dir_path || !dir_path[0] || path_has_mods(dir_path)) return 0;
    /* Contract (Cod4Plugin::mount_root): raw/ loose files live under the
     * mount root; keep NULL for invalid or mods-bearing paths. */
    p->mount_root = (char*)malloc(strlen(dir_path) + 1);
    if (p->mount_root) memcpy(p->mount_root, dir_path, strlen(dir_path) + 1);
    snprintf(main_dir, sizeof(main_dir), "%s/main", dir_path);
    scan = is_dir(main_dir) ? main_dir : dir_path;
    if (path_has_mods(scan) || !collect_dir(scan, &found, &n)) {
        for (i = 0; i < n; i++) free(found[i].path);
        free(found);
        return 0;
    }
    if (n > 1) qsort(found, (size_t)n, sizeof(Cod4Pack), cmp_pack);
    for (i = 0; i < n; i++) {
        if (add_pack(p, found[i].path, found[i].group, found[i].ver)) opened++;
        free(found[i].path);
    }
    free(found);
    {
        char game_root[512];
        if (scan != dir_path) snprintf(game_root, sizeof(game_root), "%s", dir_path);
        else parent_dir(scan, game_root, sizeof(game_root));
        attach_zones(p, game_root);
        attach_ff_maps(p);
        attach_bsps(p, game_root);
        {
            unsigned int zfp = 0xC0D41337u;
            for (i = 0; i < p->zcount; i++) {
                unsigned int fp = 0;
                if (hxfs_cache_file_fingerprint(p->zones[i].path, &fp)) {
                    zfp = (zfp * 16777619u) ^ fp;
                }
            }
            p->zones_fp = p->zcount > 0 ? zfp : 0u;
            cod4_try_mount_preconv_iwd(p);
        }
    }
    if (opened == 0 && p->bcount == 0 && p->zcount == 0) return 0;
    return opened > 0 ? opened : 1;
}

static int cod4_open(hxAssetPlugin* self, const char* path) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    int group = 0, ver = 0;
    if (!p) return 0;
    cod4_close_all(p);
    if (!path || !path[0] || path_has_mods(path)) return 0;
    if (is_dir(path)) return cod4_open_dir(self, path);
    {
        size_t n = strlen(path);
        if (n > 3 && hxfs_strcasecmp(path + n - 3, ".ff") == 0) return add_zone(p, path);
        if (n > 7 && hxfs_strcasecmp(path + n - 7, ".d3dbsp") == 0) return add_bsp(p, path);
    }
    if (!parse_stock(base_name(path), &group, &ver)) return 0;
    return add_pack(p, path, group, ver);
}

static int cod4_open_many(hxAssetPlugin* self, const char** paths, int count) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    Cod4Pack* found = NULL;
    int n = 0, i, opened = 0;
    if (!p) return 0;
    cod4_close_all(p);
    if (!paths || count < 0) return 0;
    found = (Cod4Pack*)calloc((size_t)count, sizeof(Cod4Pack));
    if (!found && count) return 0;
    for (i = 0; i < count; i++) {
        int group = 0, ver = 0;
        if (!paths[i] || path_has_mods(paths[i])) continue;
        if (!parse_stock(base_name(paths[i]), &group, &ver)) continue;
        found[n].path = (char*)malloc(strlen(paths[i]) + 1);
        if (!found[n].path) continue;
        memcpy(found[n].path, paths[i], strlen(paths[i]) + 1);
        found[n].group = group;
        found[n].ver = ver;
        n++;
    }
    if (n > 1) qsort(found, (size_t)n, sizeof(Cod4Pack), cmp_pack);
    for (i = 0; i < n; i++) {
        if (add_pack(p, found[i].path, found[i].group, found[i].ver)) opened++;
        free(found[i].path);
    }
    free(found);
    return opened;
}

static int pack_contains(const Cod4Plugin* p, const char* name) {
    int i;
    for (i = p->count - 1; i >= 0; i--) {
        if (zip_contains(p->packs[i].zip, name)) return 1;
    }
    return 0;
}

static int pack_read(Cod4Plugin* p, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    int i;
    for (i = p->count - 1; i >= 0; i--) {
        if (zip_read(p->packs[i].zip, name, out_buf, out_size)) {
            if(*out_size>=28 && !memcmp(*out_buf,"IWi\6",4) && (*out_buf)[4]>=6 && (*out_buf)[4]<=10) {
                unsigned char* decoded=NULL;unsigned bytes=0;
                int ok=cod4_iwi_wavelet_to_tga(*out_buf,*out_size,&decoded,&bytes);
                free(*out_buf);*out_buf=decoded;*out_size=bytes;return ok;
            }
            return 1;
        }
    }
    return 0;
}

/* World materials ask for images/<name>_col.iwi. Some color maps omit the suffix. */
static int iwi_alias(const char* name, char* out, size_t cap) {
    size_t n, stem;
    if (!name || !out || cap < 16) return 0;
    n = strlen(name);
    if (n < 16 || n + 8 >= cap) return 0;
    if (strncmp(name, "images/", 7) != 0 || strcmp(name + n - 4, ".iwi") != 0) return 0;
    stem = n - 4;
    if (stem >= 5 && name[stem - 4] == '_' && name[stem - 3] == 'c' && name[stem - 2] == 'o' && name[stem - 1] == 'l' &&
        name[stem - 5] != '/') {
        memcpy(out, name, stem - 4);
        memcpy(out + stem - 4, ".iwi", 5);
        return 1;
    }
    memcpy(out, name, stem);
    memcpy(out + stem, "_col.iwi", 9);
    return 1;
}

static int iwi_candidate(const char* name, int which, char* out, size_t cap) {
    size_t n;
    if (which == 0) return iwi_alias(name, out, cap);
    if (!name || !out) return 0;
    n = strlen(name);
    if (n < 5 || n + 3 >= cap || strcmp(name + n - 4, ".iwi") != 0) return 0;
    if (which == 1) {
        memcpy(out, name, n - 4);
        memcpy(out + n - 4, "#0.iwi", 7);
        return 1;
    }
    if (which == 2) {
        char mid[256];
        if (!iwi_alias(name, mid, sizeof(mid))) return 0;
        return iwi_candidate(mid, 1, out, cap);
    }
    return 0;
}

/* Color maps live in the IWDs. A miss must not inflate the shared fastfiles. */
static int cod4_image_name(const char* name) {
    size_t n;
    const char* ext;
    if (!name) return 0;
    if (strncmp(name, "images/", 7) == 0) return 1;
    n = strlen(name);
    if (n < 4) return 0;
    ext = name + n - 4;
    return hxfs_strcasecmp(ext, ".iwi") == 0 || hxfs_strcasecmp(ext, ".dds") == 0 ||
           hxfs_strcasecmp(ext, ".png") == 0 || hxfs_strcasecmp(ext, ".tga") == 0 ||
           hxfs_strcasecmp(ext, ".jpg") == 0;
}

/* Explicit original-UI resource while dynamic IW3 UI support is completed.
 * Never send the compiled MenuList zone through the RawFile scanner. */
static int cod4_original_menu_available(Cod4Plugin* p) {
    return zone_by_base(p,"ui_mp.ff") && zone_by_base(p,"localized_code_post_gfx_mp.ff");
}
static int cod4_original_menu(Cod4Plugin* p,unsigned char** out,unsigned* size) {
    unsigned char *ui=NULL,*loc=NULL,*shared_data[2]={NULL,NULL};unsigned ui_n=0,loc_n=0,i,n=0;int ok=0;
    Cod4UiZone shared[2];
    const char* shared_names[2]={"code_post_gfx_mp.ff","common_mp.ff"};
    Cod4Zone *u=zone_by_base(p,"ui_mp.ff"),*l=zone_by_base(p,"localized_code_post_gfx_mp.ff");
    *out=NULL;*size=0;
    if(!u || !l || !read_whole(u->path,&ui,&ui_n) || !read_whole(l->path,&loc,&loc_n))goto done;
    for(i=0;i<2;i++) {
        Cod4Zone* z=zone_by_base(p,shared_names[i]);unsigned bytes;
        if(!z)continue;
        if(!read_whole(z->path,&shared_data[n],&bytes))goto done;
        shared[n].data=shared_data[n];shared[n].size=bytes;n++;
    }
    ok=cod4_ff_to_menu_bundle(ui,ui_n,loc,loc_n,shared,n,out,size);
done:
    for(i=0;i<2;i++)free(shared_data[i]);free(ui);free(loc);return ok;
}
static int cod4_ingame_menu_available(Cod4Plugin* p) {
    return zone_by_base(p, "common_mp.ff") && zone_by_base(p, "localized_code_post_gfx_mp.ff");
}
static int cod4_ingame_menu(Cod4Plugin* p, unsigned char** out, unsigned* size) {
    unsigned char *cm = NULL, *loc = NULL, *shared_data = NULL;
    unsigned cm_n = 0, loc_n = 0, shared_n = 0;
    Cod4UiZone shared;
    Cod4Zone *c = zone_by_base(p, "common_mp.ff"), *l = zone_by_base(p, "localized_code_post_gfx_mp.ff");
    Cod4Zone *s = zone_by_base(p, "code_post_gfx_mp.ff");
    int ok = 0;
    *out = NULL; *size = 0;
    if (!c || !l || !read_whole(c->path, &cm, &cm_n) || !read_whole(l->path, &loc, &loc_n)) goto done;
    if (s && read_whole(s->path, &shared_data, &shared_n)) {
        shared.data = shared_data;
        shared.size = shared_n;
        ok = cod4_ff_to_ingame_menu_bundle(cm, cm_n, loc, loc_n, &shared, 1, out, size);
    } else {
        ok = cod4_ff_to_ingame_menu_bundle(cm, cm_n, loc, loc_n, NULL, 0, out, size);
    }
done:
    free(shared_data); free(cm); free(loc);
    return ok;
}

static const char* cod4_viewmodel_lookup(const char* path, const char** out_anim) {
    static const struct { const char* vpath; const char* xmodel; const char* anim; } kMap[] = {
        { "models/v_m16_mp.obj",          "viewmodel_m16_mp",        "viewmodel_m16_idle" },
        { "models/v_m16.obj",             "viewmodel_m16_mp",        "viewmodel_m16_idle" },
        { "models/v_ak47_mp.obj",         "viewmodel_ak47",          "viewmodel_ak47_idle" },
        { "models/v_ak47.obj",            "viewmodel_ak47",          "viewmodel_ak47_idle" },
        { "models/v_m4_mp.obj",           "viewmodel_m16m203",       "viewmodel_m16m203_idle" },
        { "models/v_m4.obj",              "viewmodel_m16m203",       "viewmodel_m16m203_idle" },
        { "models/v_mp5_mp.obj",          "viewmodel_mp5_mp",        "viewmodel_mp5_idle" },
        { "models/v_mp5.obj",             "viewmodel_mp5_mp",        "viewmodel_mp5_idle" },
        { "models/v_saw_mp.obj",          "viewmodel_m60_mp",        "viewmodel_m60_idle" },
        { "models/v_saw.obj",             "viewmodel_m60_mp",        "viewmodel_m60_idle" },
        { "models/v_m1014_mp.obj",        "viewmodel_benelli_m4_mp", "viewmodel_benellim4_idle" },
        { "models/v_m1014.obj",           "viewmodel_benelli_m4_mp", "viewmodel_benellim4_idle" },
        { "models/v_m40a3_mp.obj",        "viewmodel_m40a3_mp",      "viewmodel_m40a3_idle" },
        { "models/v_m40a3.obj",           "viewmodel_m40a3_mp",      "viewmodel_m40a3_idle" },
        { "models/v_beretta_mp.obj",      "viewmodel_beretta_mp",    "viewmodel_beretta_idle" },
        { "models/v_beretta.obj",         "viewmodel_beretta_mp",    "viewmodel_beretta_idle" },
        { "models/v_usp_mp.obj",          "viewmodel_usp_mp",        "viewmodel_usp_idle" },
        { "models/v_usp.obj",             "viewmodel_usp_mp",        "viewmodel_usp_idle" },
        { "models/v_deserteagle_mp.obj",  "viewmodel_desert_eagle",  "viewmodel_desert_eagle_idle" },
        { "models/v_deserteagle.obj",     "viewmodel_desert_eagle",  "viewmodel_desert_eagle_idle" },
        { "models/v_frag_grenade_mp.obj", "viewmodel_m67",           "viewmodel_m67_idle" },
        { "models/v_frag_grenade.obj",    "viewmodel_m67",           "viewmodel_m67_idle" },
    };
    size_t i;
    if (out_anim) *out_anim = NULL;
    if (!path) return NULL;
    for (i = 0; i < sizeof(kMap) / sizeof(kMap[0]); ++i) {
        if (hxfs_strcasecmp(path, kMap[i].vpath) == 0) {
            if (out_anim) *out_anim = kMap[i].anim;
            return kMap[i].xmodel;
        }
    }
    return NULL;
}

static const char* cod4_viewmodel_xmodel_name(const char* path) {
    return cod4_viewmodel_lookup(path, NULL);
}

typedef struct Cod4ViewhandSpec {
    const char* weapon;
    const char* xmodel;
    const char* hands;
    float ads_fov;
    const char* anims[9]; /* idle, ads_up, ads_down, fire, adsfire, reload, melee, drop, raise */
} Cod4ViewhandSpec;

static Cod4Plugin* g_cod4_mounted = NULL;
static Cod4WeaponRecord* g_cod4_ff_weapons = NULL;
static unsigned int g_cod4_ff_weapon_count = 0;

static int cod4_viewhand_spec(const char* weapon, Cod4ViewhandSpec* out) {
    static const Cod4ViewhandSpec kSpecs[] = {
        { "m16_mp", "viewmodel_m16_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_m16_idle", "viewmodel_m16_ads_up", "viewmodel_m16_ads_down", "viewmodel_m16_fire", "viewmodel_m16_fire_ads", "viewmodel_m16_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_m16_putaway", "viewmodel_m16_pullout" } },
        { "m16_gl_mp", "viewmodel_m16m203_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_m16m203_idle", "viewmodel_m16m203_ads_up", "viewmodel_m16m203_ads_down", "viewmodel_m16m203_fire", "viewmodel_m16m203_fire_ads", "viewmodel_m16m203_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_m16m203_putaway_quick", "viewmodel_m16m203_pullout" } },
        { "ak47_mp", "viewmodel_ak47_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_ak47_idle", "viewmodel_ak47_ads_up", "viewmodel_ak47_ads_down", "viewmodel_ak47_fire", "viewmodel_ak47_fire_ads", "viewmodel_ak47_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_ak47_putaway", "viewmodel_ak47_pullout" } },
        { "m4_mp", "viewmodel_m16m203_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_m16m203_idle", "viewmodel_m16m203_ads_up", "viewmodel_m16m203_ads_down", "viewmodel_m16m203_fire", "viewmodel_m16m203_fire_ads", "viewmodel_m16m203_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_m16m203_putaway_quick", "viewmodel_m16m203_pullout" } },
        { "mp5_mp", "viewmodel_mp5_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_mp5_idle", "viewmodel_mp5_ads_up", "viewmodel_mp5_ads_down", "viewmodel_mp5_fire", "viewmodel_mp5_ads_fire", "viewmodel_mp5_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_mp5_putaway", "viewmodel_mp5_pullout" } },
        { "saw_mp", "viewmodel_m60_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_m60_idle", "viewmodel_m60_ads_up", "viewmodel_m60_ads_down", "viewmodel_m60_fire", "viewmodel_m60_ads_fire", "viewmodel_m60_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_m60_putaway", "viewmodel_m60_pullout" } },
        { "m1014_mp", "viewmodel_benelli_m4_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_benellim4_idle", "viewmodel_benellim4_ads_up", "viewmodel_benellim4_ads_down", "viewmodel_benellim4_fire", "viewmodel_benellim4_ads_fire", "viewmodel_benellim4_reload_loop", "viewmodel_m4m203_knife_melee_1", "viewmodel_benellim4_putaway", "viewmodel_benellim4_pullout" } },
        { "winchester1200_mp", "viewmodel_benelli_m4_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_benellim4_idle", "viewmodel_benellim4_ads_up", "viewmodel_benellim4_ads_down", "viewmodel_benellim4_fire", "viewmodel_benellim4_ads_fire", "viewmodel_benellim4_reload_loop", "viewmodel_m4m203_knife_melee_1", "viewmodel_benellim4_putaway", "viewmodel_benellim4_pullout" } },
        { "m40a3_mp", "viewmodel_m40a3_mp", "viewmodel_base_viewhands", 20.f, { "viewmodel_m40a3_idle", "viewmodel_m40a3_ads_up", "viewmodel_m40a3_ads_down", "viewmodel_m40a3_fire", "viewmodel_m40a3_fire", "viewmodel_m40a3_reload_loop", "viewmodel_m4m203_knife_melee_1", "viewmodel_m40a3_putaway", "viewmodel_m40a3_pullout" } },
        { "beretta_mp", "viewmodel_beretta_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_beretta_idle", "viewmodel_beretta_ads_up", "viewmodel_beretta_ads_down", "viewmodel_beretta_fire", "viewmodel_beretta_fire_ads", "viewmodel_beretta_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_beretta_putaway", "viewmodel_beretta_pullout" } },
        { "colt45_mp", "viewmodel_beretta_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_beretta_idle", "viewmodel_beretta_ads_up", "viewmodel_beretta_ads_down", "viewmodel_beretta_fire", "viewmodel_beretta_fire_ads", "viewmodel_beretta_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_beretta_putaway", "viewmodel_beretta_pullout" } },
        { "usp_mp", "viewmodel_usp_mp", "viewmodel_base_viewhands", 55.f, { "viewmodel_usp_idle", "viewmodel_usp_ads_up", "viewmodel_usp_ads_down", "viewmodel_usp_fire", "viewmodel_usp_fire_ads", "viewmodel_usp_reload", "viewmodel_usp_melee", "viewmodel_usp_putaway", "viewmodel_usp_pullout" } },
        { "deserteagle_mp", "viewmodel_desert_eagle", "viewmodel_base_viewhands", 55.f, { "viewmodel_desert_eagle_idle", "viewmodel_desert_eagle_ads_up", "viewmodel_desert_eagle_ads_down", "viewmodel_desert_eagle_fire", "viewmodel_desert_eagle_fire_ads", "viewmodel_desert_eagle_reload", "viewmodel_m4m203_knife_melee_1", "viewmodel_desert_eagle_putaway", "viewmodel_desert_eagle_pullout" } },
        { "frag_grenade_mp", "viewmodel_m67", "viewmodel_base_viewhands", 55.f, { "viewmodel_m67_idle", NULL, NULL, "viewmodel_m67_throw", NULL, NULL, "viewmodel_m4m203_knife_melee_1", "viewmodel_m67_putaway", "viewmodel_m67_pullout" } },
    };
    size_t i;
    if (!weapon) return 0;
    if (strncmp(weapon, "cod4.", 5) == 0) weapon += 5;
    for (i = 0; i < sizeof(kSpecs) / sizeof(kSpecs[0]); ++i) {
        if (hxfs_strcasecmp(weapon, kSpecs[i].weapon) == 0) {
            if (out) {
                size_t j;
                *out = kSpecs[i];
                /* Prefer real viewmodel melee anim from FastFile WeaponDef if available. */
                for (j = 0; j < (size_t)g_cod4_ff_weapon_count; ++j) {
                    if (hxfs_strcasecmp(weapon, g_cod4_ff_weapons[j].name) == 0 &&
                        strncmp(g_cod4_ff_weapons[j].anims[6], "viewmodel_", 10) == 0) {
                        out->anims[6] = g_cod4_ff_weapons[j].anims[6];
                        break;
                    }
                }
            }
            return 1;
        }
    }
    for (i = 0; i < (size_t)g_cod4_ff_weapon_count; ++i) {
        const Cod4WeaponRecord* r = &g_cod4_ff_weapons[i];
        if (hxfs_strcasecmp(weapon, r->name) == 0 && r->gun_xmodel[0]) {
            if (out) {
                int k;
                memset(out, 0, sizeof(*out));
                out->weapon = r->name;
                out->xmodel = r->gun_xmodel;
                out->hands = "viewmodel_base_viewhands";
                out->ads_fov = (r->ads_fov >= 10.f && r->ads_fov <= 65.f) ? r->ads_fov : 55.f;
                for (k = 0; k < 9; ++k)
                    out->anims[k] = r->anims[k][0] ? r->anims[k] : NULL;
                if (!out->anims[6]) out->anims[6] = "viewmodel_m4m203_knife_melee_1";
            }
            return 1;
        }
    }
    return 0;
}

static int cod4_parse_viewhand_path(const char* path, Cod4ViewhandSpec* out_spec, int* out_kind) {
    char weap[64], file[32];
    int nation = 0;
    if (!path || strncmp(path, "cod4/viewhands/", 15) != 0) return 0;
    if (sscanf(path + 15, "%63[^/]/%d/%31s", weap, &nation, file) != 3) return 0;
    if (!cod4_viewhand_spec(weap, out_spec)) return 0;
    if (hxfs_strcasecmp(file, "hands.obj") == 0) { if (out_kind) *out_kind = 0; return 1; }
    if (hxfs_strcasecmp(file, "gun.obj") == 0) { if (out_kind) *out_kind = 1; return 1; }
    if (hxfs_strcasecmp(file, "profile.txt") == 0) { if (out_kind) *out_kind = 2; return 1; }
    if (hxfs_strcasecmp(file, "motion.bin") == 0) { if (out_kind) *out_kind = 3; return 1; }
    return 0;
}

static int cod4_read_viewhand_bank(Cod4Plugin* p, const char* path, unsigned char** out_buf, unsigned int* out_size) {
    Cod4ViewhandSpec sp;
    int kind = -1, ok = 0;
    Cod4Zone* cm;
    unsigned char* raw = NULL;
    unsigned raw_n = 0;
    if (!cod4_parse_viewhand_path(path, &sp, &kind)) return 0;
    cm = zone_by_base(p, "common_mp.ff");
    if (!cm || !read_whole(cm->path, &raw, &raw_n)) return 0;
    ok = cod4_ff_viewhand_file(raw, raw_n, sp.weapon, sp.xmodel, sp.hands ? sp.hands : "viewmodel_base_viewhands",
                               sp.anims, sp.ads_fov, kind, out_buf, out_size);
    free(raw);
    return ok;
}

static int cod4_read_viewmodel(Cod4Plugin* p, const char* path, unsigned char** out_buf, unsigned int* out_size) {
    const char* anim = NULL;
    const char* xm = cod4_viewmodel_lookup(path, &anim);
    Cod4Zone* cm;
    unsigned char* raw = NULL;
    unsigned raw_n = 0;
    int ok = 0;
    if (!xm) return 0;
    cm = zone_by_base(p, "common_mp.ff");
    if (!cm || !read_whole(cm->path, &raw, &raw_n)) return 0;
    ok = cod4_ff_viewmodel_to_obj(raw, raw_n, xm, "viewmodel_base_viewhands", anim, out_buf, out_size);
    free(raw);
    return ok;
}

static int cod4_levelshot_iwi(const char* path, char* out, size_t cap) {
    const char* stem;
    const char* dot;
    size_t n;
    if (!path || !out || cap < 32) return 0;
    if (strncmp(path, "levelshots/", 11) != 0) return 0;
    stem = path + 11;
    dot = strrchr(stem, '.');
    n = dot ? (size_t)(dot - stem) : strlen(stem);
    if (n == 0 || n + 24 >= cap) return 0;
    snprintf(out, cap, "images/loadscreen_%.*s.iwi", (int)n, stem);
    return 1;
}

static int csv_path(const char* name) {
    size_t n;
    if (!name) return 0;
    n = strlen(name);
    return n > 4 && hxfs_strcasecmp(name + n - 4, ".csv") == 0;
}

static int quoted_text(const char** pp, char* out, size_t cap) {
    const char* p = *pp;
    size_t n = 0;
    if (!p || *p != '"') return 0;
    p++;
    while (*p && *p != '"') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    if (*p != '"') return 0;
    out[n] = 0;
    *pp = p + 1;
    return 1;
}

static int tables_load(Cod4Plugin* p) {
    static const char* zones[] = {
        "code_post_gfx_mp.ff", "localized_code_post_gfx_mp.ff",
        "common_mp.ff", "localized_common_mp.ff"
    };
    unsigned char* all = NULL;
    unsigned int all_n = 0;
    int i;
    if (!p) return 0;
    if (p->tables_ready) return p->tables != NULL;
    p->tables_ready = 1;
    for (i = 0; i < 2; i++) {
        Cod4Zone* z = zone_by_base(p, zones[i]);
        unsigned char *raw = NULL, *part = NULL;
        unsigned int raw_n = 0, part_n = 0;
        unsigned char* grown;
        if (!z || !read_whole(z->path, &raw, &raw_n)) continue;
        if (!cod4_ff_to_string_tables(raw, raw_n, &part, &part_n) || !part) {
            free(raw);
            continue;
        }
        free(raw);
        grown = (unsigned char*)realloc(all, (size_t)all_n + part_n + 1u);
        if (!grown) {
            free(part);
            free(all);
            return 0;
        }
        all = grown;
        memcpy(all + all_n, part, part_n);
        all_n += part_n;
        all[all_n] = 0;
        free(part);
    }
    p->tables = all;
    p->tables_n = all_n;
    return all != NULL;
}

static int csv_escape(const char* cell, char* out, size_t cap) {
    size_t n = 0;
    int quote = 0;
    const char* p;
    if (!cell || !out || cap < 3) return 0;
    for (p = cell; *p; p++) if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') quote = 1;
    if (!quote) {
        if (strlen(cell) + 1 > cap) return 0;
        memcpy(out, cell, strlen(cell) + 1);
        return 1;
    }
    out[n++] = '"';
    for (p = cell; *p; p++) {
        if (*p == '"') {
            if (n + 2 >= cap) return 0;
            out[n++] = '"';
        }
        if (n + 1 >= cap) return 0;
        out[n++] = *p;
    }
    if (n + 2 > cap) return 0;
    out[n++] = '"';
    out[n] = 0;
    return 1;
}

static int table_csv(Cod4Plugin* p, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    const char* dump;
    const char* hit;
    char found[256], cell[1024], escaped[2048];
    unsigned cols = 0, rows = 0, i, n;
    char* csv;
    size_t used = 0, cap;
    if (!tables_load(p) || !p->tables) return 0;
    dump = (const char*)p->tables;
    hit = dump;
    while ((hit = strstr(hit, "stringTable ")) != NULL) {
        const char* pcur = hit + 12;
        while (*pcur == ' ') pcur++;
        if (!quoted_text(&pcur, found, sizeof(found))) {
            hit += 12;
            continue;
        }
        if (hxfs_strcasecmp(found, name) != 0) {
            hit = pcur;
            continue;
        }
        if (sscanf(pcur, "%u %u", &cols, &rows) != 2 || cols == 0 || rows == 0 || cols > 4096 || rows > 100000)
            return 0;
        pcur = strchr(pcur, '{');
        if (!pcur) return 0;
        pcur++;
        n = cols * rows;
        cap = (size_t)n * 64u + 16u;
        csv = (char*)malloc(cap);
        if (!csv) return 0;
        csv[0] = 0;
        for (i = 0; i < n; i++) {
            while (*pcur == ' ' || *pcur == '\n' || *pcur == '\r' || *pcur == '\t') pcur++;
            if (!quoted_text(&pcur, cell, sizeof(cell)) || !csv_escape(cell, escaped, sizeof(escaped))) {
                free(csv);
                return 0;
            }
            if (used + strlen(escaped) + 3 >= cap) {
                char* grown;
                cap = cap * 2u + strlen(escaped) + 8u;
                grown = (char*)realloc(csv, cap);
                if (!grown) {
                    free(csv);
                    return 0;
                }
                csv = grown;
            }
            if (i && (i % cols) == 0) csv[used++] = '\n';
            else if (i) csv[used++] = ',';
            memcpy(csv + used, escaped, strlen(escaped));
            used += strlen(escaped);
            csv[used] = 0;
        }
        csv[used++] = '\n';
        csv[used] = 0;
        *out_buf = (unsigned char*)csv;
        *out_size = (unsigned int)used;
        return 1;
    }
    return 0;
}

static int sound_aliases_load(Cod4Plugin* p) {
    static const char* const zones[] = { "common_mp.ff", "localized_common_mp.ff" };
    unsigned char* all = NULL;
    unsigned int all_n = 0;
    Cod4LoadedWav* all_wavs = NULL;
    unsigned int all_wav_n = 0;
    int i;
    if (!p) return 0;
    if (p->sound_aliases_ready) return p->sound_aliases != NULL;
    p->sound_aliases_ready = 1;
    for (i = 0; i < 2; i++) {
        Cod4Zone* z = zone_by_base(p, zones[i]);
        unsigned char *raw = NULL, *part = NULL;
        unsigned int raw_n = 0, part_n = 0;
        Cod4LoadedWav* wpart = NULL;
        unsigned int wpart_n = 0;
        unsigned char* grown;
        if (!z || !read_whole(z->path, &raw, &raw_n)) continue;
        if (!cod4_ff_to_sound_aliases(raw, raw_n, &part, &part_n, &wpart, &wpart_n) || !part) {
            free(raw);
            continue;
        }
        free(raw);
        grown = (unsigned char*)realloc(all, (size_t)all_n + part_n + 1u);
        if (!grown) { free(part); cod4_ff_free_loaded_wavs(wpart, wpart_n); free(all); cod4_ff_free_loaded_wavs(all_wavs, all_wav_n); return 0; }
        all = grown;
        memcpy(all + all_n, part, part_n);
        all_n += part_n;
        all[all_n] = 0;
        free(part);
        if (wpart && wpart_n > 0) {
            Cod4LoadedWav* wg = (Cod4LoadedWav*)realloc(all_wavs, (size_t)(all_wav_n + wpart_n) * sizeof(Cod4LoadedWav));
            if (wg) {
                all_wavs = wg;
                memcpy(all_wavs + all_wav_n, wpart, (size_t)wpart_n * sizeof(Cod4LoadedWav));
                all_wav_n += wpart_n;
                free(wpart);
            } else {
                cod4_ff_free_loaded_wavs(wpart, wpart_n);
            }
        }
    }
    p->sound_aliases = all;
    p->sound_aliases_n = all_n;
    p->loaded_wavs = all_wavs;
    p->loaded_wav_count = all_wav_n;
    return all != NULL;
}

static const Cod4LoadedWav* find_loaded_wav(Cod4Plugin* p, const char* name) {
    unsigned int i;
    if (!p || !name || strncmp(name, "sound/", 6) != 0) return NULL;
    if (!p->sound_aliases_ready) sound_aliases_load(p);
    for (i = 0; i < p->loaded_wav_count; ++i) {
        if (hxfs_strcasecmp(p->loaded_wavs[i].name, name) == 0)
            return &p->loaded_wavs[i];
    }
    return NULL;
}

static int cod4_read_loaded_sound(Cod4Plugin* p, const char* name,
                                  unsigned char** out_buf, unsigned int* out_size) {
    const Cod4LoadedWav* w = find_loaded_wav(p, name);
    if (!w || !w->data || !w->size) return 0;
    *out_buf = (unsigned char*)malloc(w->size);
    if (!*out_buf) return 0;
    memcpy(*out_buf, w->data, w->size);
    *out_size = w->size;
    return 1;
}

static int cod4_contains(hxAssetPlugin* self, const char* name) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    char alt[256];
    if (!p || !name) return 0;
    if (!strcmp(name, "soundaliases/cod4_ff.csv"))
        return zone_by_base(p, "common_mp.ff") || zone_by_base(p, "localized_common_mp.ff");
    if (!strcmp(name,"ui_mp/cod4_original.hxmenu")) return cod4_original_menu_available(p);
    if (!strcmp(name,"ui_mp/cod4_ingame.hxmenu")) return cod4_ingame_menu_available(p);
    if (csv_path(name) && (zone_by_base(p, "code_post_gfx_mp.ff") ||
                           zone_by_base(p, "localized_code_post_gfx_mp.ff") ||
                           zone_by_base(p, "common_mp.ff") ||
                           zone_by_base(p, "localized_common_mp.ff"))) {
        unsigned char* csv = NULL;
        unsigned int csv_n = 0;
        if (table_csv(p, name, &csv, &csv_n)) {
            free(csv);
            return 1;
        }
    }
    if (cod4_parse_viewhand_path(name, NULL, NULL) && zone_by_base(p, "common_mp.ff")) return 1;
    if (cod4_viewmodel_xmodel_name(name) && zone_by_base(p, "common_mp.ff")) return 1;
    if (cod4_levelshot_iwi(name, alt, sizeof(alt)) && pack_contains(p, alt)) return 1;
    if (find_bsp(p, name)) return 1;
    if (pack_contains(p, name)) return 1;
    {
        int which;
        for (which = 0; which < 3; which++) {
            if (iwi_candidate(name, which, alt, sizeof(alt)) && pack_contains(p, alt)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/me_metal_rust_03_col") == 0 ||
            hxfs_strcasecmp(name, "images/me_metal_rust_03_col.iwi") == 0) {
            if (pack_contains(p, "images/me_metal_rusty03_col.iwi")) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_whitewall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_whitewall_01_col.iwi") == 0) {
            if (pack_contains(p, "images/me_white_plaster.iwi")) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_tanwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_tanwall_01_col.iwi") == 0) {
            if (pack_contains(p, "images/ch_plaster04_col.iwi")) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_greenwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_greenwall_01_col.iwi") == 0) {
            if (pack_contains(p, "images/plaster01_col.iwi")) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_redwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_redwall_01_col.iwi") == 0) {
            if (pack_contains(p, "images/ch_brickwall07_col.iwi")) return 1;
        }
    }
    if (cod4_image_name(name)) return 0;
    if (find_loaded_wav(p, name)) return 1;
    return find_raw(p, name) != NULL;
}

static int cod4_read(hxAssetPlugin* self, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    const char* cdir;
    if (!p || !name || !out_buf || !out_size) return 0;
    cdir = cod4_cache_dir();

    /* Fast path: verified, OS-locked ff_preconverted.iwd (zero .ff inflate). */
    if (p->preconv_iwd && zip_contains(p->preconv_iwd, name)) {
        if (zip_read(p->preconv_iwd, name, out_buf, out_size)) return 1;
    }

    if (!strcmp(name, "soundaliases/cod4_ff.csv")) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        if (!sound_aliases_load(p) || !p->sound_aliases || !p->sound_aliases_n) return 0;
        *out_buf = (unsigned char*)malloc(p->sound_aliases_n);
        if (!*out_buf) return 0;
        memcpy(*out_buf, p->sound_aliases, p->sound_aliases_n);
        *out_size = p->sound_aliases_n;
        if (cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
        return 1;
    }
    if (!strcmp(name,"ui_mp/cod4_original.hxmenu")) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        int ok = cod4_original_menu(p,out_buf,out_size);
        if (ok && cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
        return ok;
    }
    if (!strcmp(name,"ui_mp/cod4_ingame.hxmenu")) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        int ok = cod4_ingame_menu(p,out_buf,out_size);
        if (ok && cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
        return ok;
    }
    if (csv_path(name)) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        if (table_csv(p, name, out_buf, out_size)) {
            if (cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
            return 1;
        }
    }
    {
        int vh_kind = -1;
        if (cod4_parse_viewhand_path(name, NULL, &vh_kind)) {
            unsigned int vh_tag = COD4_VIEWHAND_CACHE_TAG;
            if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, vh_tag, p->zones_fp, out_buf, out_size)) return 1;
            int ok = cod4_read_viewhand_bank(p, name, out_buf, out_size);
            if (ok && cdir && p->zones_fp) hxfs_cache_store(cdir, name, vh_tag, p->zones_fp, *out_buf, *out_size);
            return ok;
        }
    }
    if (cod4_viewmodel_xmodel_name(name)) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        int ok = cod4_read_viewmodel(p, name, out_buf, out_size);
        if (ok && cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
        return ok;
    }
    {
        char ls[256];
        if (cod4_levelshot_iwi(name, ls, sizeof(ls)) && pack_read(p, ls, out_buf, out_size)) return 1;
    }
    {
        Cod4Bsp* bsp = find_bsp(p, name);
        unsigned char* raw = NULL;
        unsigned int raw_n = 0;
        if (bsp) {
            unsigned int bsp_fp = 0;
            int has_fp = cdir && hxfs_cache_file_fingerprint(bsp->path, &bsp_fp);
            int ok;
            if (has_fp && hxfs_cache_load(cdir, name, COD4_MAP_CACHE_TAG, bsp_fp, out_buf, out_size)) {
                return 1;
            }
            if (!read_whole(bsp->path, &raw, &raw_n)) return 0;
            ok = bsp->from_ff ? cod4_ff_to_hxmap(raw, raw_n, bsp->vname, out_buf, out_size)
                              : cod4_bsp_to_hxmap(raw, raw_n, bsp->vname, out_buf, out_size);
            free(raw);
            if (ok && has_fp) hxfs_cache_store(cdir, name, COD4_MAP_CACHE_TAG, bsp_fp, *out_buf, *out_size);
            return ok;
        }
    }
    if (pack_read(p, name, out_buf, out_size)) return 1;
    {
        char alt[256];
        int which;
        for (which = 0; which < 3; which++) {
            if (iwi_candidate(name, which, alt, sizeof(alt)) && pack_read(p, alt, out_buf, out_size)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/me_metal_rust_03_col") == 0 ||
            hxfs_strcasecmp(name, "images/me_metal_rust_03_col.iwi") == 0) {
            if (pack_read(p, "images/me_metal_rusty03_col.iwi", out_buf, out_size)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_whitewall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_whitewall_01_col.iwi") == 0) {
            if (pack_read(p, "images/me_white_plaster.iwi", out_buf, out_size)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_tanwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_tanwall_01_col.iwi") == 0) {
            if (pack_read(p, "images/ch_plaster04_col.iwi", out_buf, out_size)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_greenwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_greenwall_01_col.iwi") == 0) {
            if (pack_read(p, "images/plaster01_col.iwi", out_buf, out_size)) return 1;
        }
        if (hxfs_strcasecmp(name, "images/office_redwall_01_col") == 0 ||
            hxfs_strcasecmp(name, "images/office_redwall_01_col.iwi") == 0) {
            if (pack_read(p, "images/ch_brickwall07_col.iwi", out_buf, out_size)) return 1;
        }
    }
    if (!cod4_image_name(name)) {
        if (cdir && p->zones_fp && hxfs_cache_load(cdir, name, COD4_CACHE_TAG, p->zones_fp, out_buf, out_size)) return 1;
        FfFile* f = find_raw(p, name);
        if (f && ff_read(f, name, out_buf, out_size)) {
            if (cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
            return 1;
        }
        if (cod4_read_loaded_sound(p, name, out_buf, out_size)) {
            if (cdir && p->zones_fp) hxfs_cache_store(cdir, name, COD4_CACHE_TAG, p->zones_fp, *out_buf, *out_size);
            return 1;
        }
    }
    return 0;
}

static void cod4_free_buf(hxAssetPlugin* self, unsigned char* buf) {
    (void)self;
    free(buf);
}

static void cod4_list(hxAssetPlugin* self, char*** names, unsigned int* count) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    char** all = NULL;
    unsigned int n = 0, cap = 0, j;
    int i;
    if (!names || !count) return;
    *names = NULL;
    *count = 0;
    if (!p) return;
    if (sound_aliases_load(p) && p->sound_aliases && p->sound_aliases_n) {
        char** grown = (char**)realloc(all, (n + 1) * sizeof(char*));
        if (grown) {
            all = grown;
            cap = n + 1;
            all[n] = (char*)malloc(25);
            if (all[n]) { memcpy(all[n], "soundaliases/cod4_ff.csv", 25); n++; }
        }
    }
    for (i = p->count - 1; i >= 0; i--) {
        char** part = NULL;
        unsigned int pn = 0;
        zip_list(p->packs[i].zip, &part, &pn);
        for (j = 0; j < pn; j++) {
            int k;
            int found = 0;
            /* zip_list is unique within one pack. Probe only higher priority indexes. */
            for (k = p->count - 1; k > i; --k) {
                if (zip_contains(p->packs[k].zip, part[j])) {
                    found = 1;
                    break;
                }
            }
            if (!found) {
                size_t len = strlen(part[j]);
                char* copy;
                if (n == cap) {
                    cap = cap ? cap * 2 : 16;
                    char** grown = (char**)realloc(all, cap * sizeof(char*));
                    if (!grown) {
                        zip_free_list(part, pn);
                        goto done;
                    }
                    all = grown;
                }
                copy = (char*)malloc(len + 1);
                if (copy) {
                    memcpy(copy, part[j], len + 1);
                    all[n++] = copy;
                }
            }
        }
        zip_free_list(part, pn);
    }
    for (i = 0; i < p->bcount; i++) {
        size_t len = strlen(p->bsps[i].vname);
        char* copy;
        if (n == cap) {
            char** grown;
            cap = cap ? cap * 2 : 16;
            grown = (char**)realloc(all, cap * sizeof(char*));
            if (!grown) break;
            all = grown;
        }
        copy = (char*)malloc(len + 1);
        if (!copy) break;
        memcpy(copy, p->bsps[i].vname, len + 1);
        all[n++] = copy;
    }
done:
    *names = all;
    *count = n;
}

static void cod4_free_list(hxAssetPlugin* self, char** names, unsigned int count) {
    unsigned int i;
    (void)self;
    if (!names) return;
    for (i = 0; i < count; i++) free(names[i]);
    free(names);
}

static void cod4_close(hxAssetPlugin* self) { cod4_close_all((Cod4Plugin*)self); }

static void cod4_destroy(hxAssetPlugin* self) {
    Cod4Plugin* p = (Cod4Plugin*)self;
    if (!p) return;
    if (g_cod4_mounted == p) g_cod4_mounted = NULL;
    cod4_close_all(p);
    free(p);
}

HXFS_EXPORT hxAssetPlugin* helix_asset_plugin_create(void) {
    Cod4Plugin* p = (Cod4Plugin*)calloc(1, sizeof(Cod4Plugin));
    if (!p) return NULL;
    p->api.api_version = HELIX_ASSET_PLUGIN_API_CACHE;
    p->api.format_name = "cod4";
    p->api.open = cod4_open;
    p->api.contains = cod4_contains;
    p->api.read = cod4_read;
    p->api.free_buf = cod4_free_buf;
    p->api.list = cod4_list;
    p->api.free_list = cod4_free_list;
    p->api.close = cod4_close;
    p->api.open_many = cod4_open_many;
    p->api.open_dir = cod4_open_dir;
    p->api.destroy = cod4_destroy;
    p->api.set_cache_dir = cod4_set_cache_dir;
    return &p->api;
}

static int HELIX_HOST_CALL cod4_vfs_create(void* userdata, void** instance) {
    (void)userdata;
    *instance = helix_asset_plugin_create();
    return *instance != NULL;
}

static void HELIX_HOST_CALL cod4_vfs_destroy(void* userdata, void* instance) {
    (void)userdata;
    cod4_destroy(instance);
}

static int HELIX_HOST_CALL cod4_vfs_open(void* instance, const char* path) {
    int ok = cod4_open_dir(instance, path) > 0;
    if (ok) g_cod4_mounted = (Cod4Plugin*)instance;
    return ok;
}

static void HELIX_HOST_CALL cod4_vfs_close(void* instance) {
    if (g_cod4_mounted == (Cod4Plugin*)instance) g_cod4_mounted = NULL;
    cod4_close(instance);
}

static int HELIX_HOST_CALL cod4_vfs_verify(void* instance, const char* path, uint64_t* bytes) {
    Cod4Plugin* p = (Cod4Plugin*)instance;
    Cod4Bsp* map = find_bsp(p, path);
    unsigned char* raw = NULL;
    unsigned length = 0;
    int i;
    if (map) {
        int ok;
        if (!map->from_ff) return 0;
        if (!read_whole(map->path, &raw, &length)) return -1;
        ok = cod4_ff_verify(raw, length, bytes);
        free(raw);
        return ok ? 1 : -1;
    }
    for (i = p->count - 1; i >= 0; --i) {
        if (!zip_contains(p->packs[i].zip, path)) continue;
        if (!zip_read(p->packs[i].zip, path, &raw, &length)) return -1;
        free(raw);
        *bytes = length;
        return 1;
    }
    return 0;
}

static int HELIX_HOST_CALL cod4_vfs_read(void* instance, const char* path,
                                       unsigned char** bytes, uint32_t* size) {
    unsigned int length = 0;
    if (!cod4_contains(instance, path)) return 0;
    if (!cod4_read(instance, path, bytes, &length)) return -1;
    *size = length;
    return 1;
}

static void HELIX_HOST_CALL cod4_vfs_free(void* instance, unsigned char* bytes) {
    cod4_free_buf(instance, bytes);
}

static int HELIX_HOST_CALL cod4_vfs_enumerate(void* instance, hxVfsEmitFn emit, void* context) {
    char** names = NULL;
    unsigned int count = 0;
    int ok = 1;
    cod4_list(instance, &names, &count);
    for (unsigned int i = 0; i < count; ++i) {
        if (!emit(context, names[i])) {
            ok = 0;
            break;
        }
    }
    cod4_free_list(instance, names, count);
    return ok;
}

static void cod4_define_weapons(const hxPackService* pack, Cod4Plugin* mounted) {
    static const struct {
        int id;
        const char* name;
        const char* display;
        int damage, fire_delay, mag_size, start_ammo, max_ammo, slot, reload_ms;
        int automatic, pellets, spread_deg, ads_fov, proj_type, proj_speed, fuse_ms, expl_rad, expl_dmg;
        const char* category;
        const char* fire_sound;
        const char* reload_sound;
        const char* explosion_sound;
        const char* scope;
    } kCod4Weapons[] = {
        { 16, "cod4.m16_mp",         "M16A4",        40,  90, 30, 90, 180, 0, 2000, 1, 1, 2, 55, 0,   0,    0,   0,   0, "rifle",   "weap_m16_fire_plr",         "weap_m16_reload_plr", NULL, NULL },
        { 17, "cod4.ak47_mp",        "AK-47",        40, 100, 30, 90, 180, 0, 2200, 1, 1, 2, 55, 0,   0,    0,   0,   0, "rifle",   "weap_ak47_fire_plr",        "weap_ak47_reload_plr", NULL, NULL },
        { 18, "cod4.m4_mp",          "M4 Carbine",   30,  75, 30, 90, 180, 0, 2000, 1, 1, 2, 55, 0,   0,    0,   0,   0, "rifle",   "weap_m4_fire_plr",          "weap_m4_reload_plr", NULL, NULL },
        { 19, "cod4.mp5_mp",         "MP5",          35,  75, 30, 90, 180, 0, 1900, 1, 1, 3, 55, 0,   0,    0,   0,   0, "smg",     "weap_mp5_fire_plr",         "weap_mp5_reload_plr", NULL, NULL },
        { 20, "cod4.saw_mp",         "M249 SAW",     30,  70, 100, 200, 300, 0, 3800, 1, 1, 4, 55, 0, 0,    0,   0,   0, "mg",      "weap_m249_fire_plr",        "weap_m249_reload_plr", NULL, NULL },
        { 21, "cod4.m1014_mp",       "M1014",        25, 300,  4, 24,  32, 0, 2200, 0, 6, 5, 55, 0,   0,    0,   0,   0, "shotgun", "weap_m1014_fire_plr",       "weap_m1014_reload_plr", NULL, NULL },
        { 22, "cod4.m40a3_mp",       "M40A3",        70, 950,  5, 20,  40, 0, 2600, 0, 1, 1, 20, 0,   0,    0,   0,   0, "sniper",  "weap_m40a3_fire_plr",       "weap_m40a3_reload_plr", NULL, "full:images/scope_overlay_m40a3_1024#0.iwi" },
        { 23, "cod4.beretta_mp",     "M9",           40, 140, 15, 45,  90, 1, 1600, 0, 1, 2, 55, 0,   0,    0,   0,   0, "pistol",  "weap_m9_fire_plr",          "weap_m9_reload_plr", NULL, NULL },
        { 24, "cod4.usp_mp",         "USP .45",      40, 140, 12, 36,  72, 1, 1600, 0, 1, 2, 55, 0,   0,    0,   0,   0, "pistol",  "weap_usp45_fire_plr",       "weap_usp45_reload_plr", NULL, NULL },
        { 25, "cod4.deserteagle_mp", "Desert Eagle", 50, 200,  7, 21,  42, 1, 1800, 0, 1, 2, 55, 0,   0,    0,   0,   0, "pistol",  "weap_deserteagle_fire_plr", "weap_deserteagle_reload_plr", NULL, NULL },
        { 26, "cod4.frag_grenade_mp","Frag Grenade",  0, 800,  1,  1,   2, 2,  500, 0, 1, 0, 55, 2, 850, 3500, 256, 150, "grenade", "weap_fraggrenade_pin_plr",  NULL, "grenade_explode_default", NULL },
    };
    size_t i;
    int next_id = 16;
    if (!pack || pack->struct_size < offsetof(hxPackService, define_weapon) + sizeof(pack->define_weapon) ||
        !pack->define_weapon) return;

    /* Always register the 11 core weapons first with guaranteed-valid IDs 16..26. */
    for (i = 0; i < sizeof(kCod4Weapons) / sizeof(kCod4Weapons[0]); ++i) {
        hxWeaponDesc w;
        memset(&w, 0, sizeof(w));
        w.version = HELIX_WEAPON_DESC_VERSION;
        w.struct_size = (uint32_t)sizeof(w);
        w.name = kCod4Weapons[i].name;
        w.id = kCod4Weapons[i].id;
        w.damage = kCod4Weapons[i].damage;
        w.fire_delay_ms = kCod4Weapons[i].fire_delay;
        w.mag_size = kCod4Weapons[i].mag_size;
        w.start_ammo = kCod4Weapons[i].start_ammo;
        w.max_ammo = kCod4Weapons[i].max_ammo;
        w.slot = kCod4Weapons[i].slot;
        w.reload_ms = kCod4Weapons[i].reload_ms;
        w.reload_empty_ms = kCod4Weapons[i].reload_ms + 300;
        w.automatic = kCod4Weapons[i].automatic;
        w.melee_damage = 100;
        w.melee_delay_ms = 750;
        w.melee_stab_ms = 750;
        w.melee_range = 64;
        w.pellets = kCod4Weapons[i].pellets;
        w.spread_deg = kCod4Weapons[i].spread_deg;
        w.ammo_per_shot = 1;
        w.ads = (kCod4Weapons[i].slot != 2) ? 1 : 0;
        w.ads_in_ms = 220;
        w.ads_out_ms = 220;
        w.ads_spread_deg = 0;
        w.ads_fov = kCod4Weapons[i].ads_fov;
        w.projectile_type = kCod4Weapons[i].proj_type;
        w.projectile_speed = kCod4Weapons[i].proj_speed;
        w.fuse_ms = kCod4Weapons[i].fuse_ms;
        w.explosion_radius = kCod4Weapons[i].expl_rad;
        w.explosion_damage = kCod4Weapons[i].expl_dmg;
        w.raise_ms = 350;
        w.drop_ms = 250;
        w.display_name = kCod4Weapons[i].display;
        w.category = kCod4Weapons[i].category;
        w.fire_sound = kCod4Weapons[i].fire_sound;
        w.reload_sound = kCod4Weapons[i].reload_sound;
        w.explosion_sound = kCod4Weapons[i].explosion_sound;
        w.melee_slash_sound = "melee_knife_swing";
        w.scope = kCod4Weapons[i].scope;
        (void)pack->define_weapon(pack->context, &w);
        if (kCod4Weapons[i].id >= next_id) next_id = kCod4Weapons[i].id + 1;
    }

    if (mounted && !g_cod4_ff_weapons) {
        Cod4Zone* cm = zone_by_base(mounted, "common_mp.ff");
        unsigned char* raw = NULL;
        unsigned raw_n = 0;
        if (cm && read_whole(cm->path, &raw, &raw_n)) {
            (void)cod4_ff_to_weapons(raw, raw_n, &g_cod4_ff_weapons, &g_cod4_ff_weapon_count);
            free(raw);
        }
    }

    if (g_cod4_ff_weapons && g_cod4_ff_weapon_count > 0) {
        for (i = 0; i < (size_t)g_cod4_ff_weapon_count && next_id < 256; ++i) {
            const Cod4WeaponRecord* r = &g_cod4_ff_weapons[i];
            hxWeaponDesc w;
            char full_name[96];
            int is_sniper, slot, dmg, fire_ms, mag, start_a, max_a, rel_ms, rel_e_ms, pellets, spread, ads_fov;
            size_t ki;
            int already = 0;
            if (!r->name[0]) continue;
            if (!r->gun_xmodel[0] && r->weap_class >= 7) continue;
            snprintf(full_name, sizeof(full_name), "cod4.%s", r->name);
            for (ki = 0; ki < sizeof(kCod4Weapons) / sizeof(kCod4Weapons[0]); ++ki) {
                if (hxfs_strcasecmp(full_name, kCod4Weapons[ki].name) == 0) { already = 1; break; }
            }
            if (already) continue;
            is_sniper = (r->scope_material[0] != 0) ||
                        strstr(r->name, "m40a3") != NULL ||
                        strstr(r->name, "remington700") != NULL ||
                        strstr(r->name, "dragunov") != NULL ||
                        strstr(r->name, "m21") != NULL ||
                        strstr(r->name, "barrett") != NULL;
            slot = (r->weap_class == 4 || strstr(r->name, "beretta") || strstr(r->name, "usp") ||
                    strstr(r->name, "colt45") || strstr(r->name, "deserteagle")) ? 1 :
                   (r->weap_class == 5 || r->inventory_type == 1 || strstr(r->name, "grenade") ||
                    strstr(r->name, "c4_") || strstr(r->name, "claymore")) ? 2 : 0;
            dmg = (r->damage >= 0 && r->damage <= 1000) ? r->damage : 35;
            fire_ms = (r->fire_time_ms >= 40 && r->fire_time_ms <= 3000) ? r->fire_time_ms : 100;
            mag = (r->mag_size >= 0 && r->mag_size <= 500) ? r->mag_size : 30;
            start_a = (r->start_ammo >= 0 && r->start_ammo <= 2000) ? r->start_ammo : (mag * 3);
            max_a = (r->max_ammo >= start_a && r->max_ammo <= 4000) ? r->max_ammo : (start_a * 2);
            rel_ms = (r->reload_ms >= 300 && r->reload_ms <= 8000) ? r->reload_ms : 2000;
            rel_e_ms = (r->reload_empty_ms >= 300 && r->reload_empty_ms <= 8000) ? r->reload_empty_ms : (rel_ms + 300);
            pellets = (r->shot_count >= 1 && r->shot_count <= 7) ? r->shot_count : (r->shot_count > 7 ? 7 : 1);
            spread = (r->spread_deg >= 0.f && r->spread_deg <= 30.f) ? (int)(r->spread_deg + 0.5f) : 2;
            ads_fov = (r->ads_fov >= 10.f && r->ads_fov <= 65.f) ? (int)(r->ads_fov + 0.5f) : (is_sniper ? 20 : 55);

            memset(&w, 0, sizeof(w));
            w.version = HELIX_WEAPON_DESC_VERSION;
            w.struct_size = (uint32_t)sizeof(w);
            w.name = full_name;
            w.id = next_id;
            w.damage = dmg;
            w.fire_delay_ms = fire_ms;
            w.mag_size = mag;
            w.start_ammo = start_a;
            w.max_ammo = max_a;
            w.slot = slot;
            w.reload_ms = rel_ms;
            w.reload_empty_ms = rel_e_ms;
            w.automatic = (r->fire_type == 0 && slot == 0 && !is_sniper && r->weap_class != 3) ? 1 : 0;
            w.melee_damage = (r->melee_damage > 0 && r->melee_damage <= 500) ? r->melee_damage : 100;
            w.melee_delay_ms = 750;
            w.melee_stab_ms = 750;
            w.melee_range = 64;
            w.pellets = pellets;
            w.spread_deg = spread;
            w.ammo_per_shot = 1;
            w.ads = (slot != 2) ? 1 : 0;
            w.ads_in_ms = (r->ads_in_ms >= 50 && r->ads_in_ms <= 1000) ? r->ads_in_ms : 220;
            w.ads_out_ms = (r->ads_out_ms >= 50 && r->ads_out_ms <= 1000) ? r->ads_out_ms : 220;
            w.ads_spread_deg = 0;
            w.ads_fov = ads_fov;
            if (r->weap_type == 1) { /* grenade */
                w.projectile_type = 2;
                w.projectile_speed = (r->proj_speed > 0 && r->proj_speed <= 5000) ? r->proj_speed : 850;
                w.fuse_ms = (r->fuse_ms > 0 && r->fuse_ms <= 10000) ? r->fuse_ms : 3500;
                w.explosion_radius = (r->expl_rad > 0 && r->expl_rad <= 1024) ? r->expl_rad : 256;
                w.explosion_damage = (r->expl_dmg > 0 && r->expl_dmg <= 1000) ? r->expl_dmg : 150;
            } else if (r->weap_type == 2) { /* rocket/projectile */
                w.projectile_type = 1;
                w.projectile_speed = (r->proj_speed > 0 && r->proj_speed <= 5000) ? r->proj_speed : 1200;
                w.explosion_radius = (r->expl_rad > 0 && r->expl_rad <= 1024) ? r->expl_rad : 256;
                w.explosion_damage = (r->expl_dmg > 0 && r->expl_dmg <= 1000) ? r->expl_dmg : 150;
            }
            w.raise_ms = (r->raise_ms >= 100 && r->raise_ms <= 2000) ? r->raise_ms : 350;
            w.drop_ms = (r->drop_ms >= 100 && r->drop_ms <= 2000) ? r->drop_ms : 250;
            w.display_name = r->display[0] ? r->display : r->name;
            w.category = (slot == 1) ? "pistol" :
                         (slot == 2) ? "grenade" :
                         is_sniper ? "sniper" :
                         (r->weap_class == 3) ? "shotgun" :
                         (r->weap_class == 2) ? "smg" :
                         (r->weap_class == 1) ? "mg" :
                         (r->weap_class == 6) ? "rocket" : "rifle";
            w.fire_sound = r->fire_sound[0] ? r->fire_sound : NULL;
            w.reload_sound = r->reload_sound[0] ? r->reload_sound : NULL;
            w.reload_empty_sound = r->reload_empty_sound[0] ? r->reload_empty_sound : NULL;
            w.explosion_sound = r->explosion_sound[0] ? r->explosion_sound : NULL;
            w.melee_slash_sound = r->melee_sound[0] ? r->melee_sound : "melee_knife_swing";
            if (is_sniper && !strstr(r->name, "acog"))
                w.scope = "full:images/scope_overlay_m40a3_1024#0.iwi";
            if (pack->define_weapon(pack->context, &w)) next_id++;
        }
    }
}

static int cod4_pack_setup(const hxHostFacade* host) {
    static const char type[] = "cod4.install";
    static const hxTypeProvider provider = {
        HELIX_TYPE_PROVIDER_VERSION, sizeof(hxTypeProvider), NULL,
        cod4_vfs_create, cod4_vfs_destroy
    };
    static const hxVfsOps ops = {
        HELIX_VFS_OPS_VERSION, sizeof(hxVfsOps), cod4_vfs_open, cod4_vfs_close,
        cod4_vfs_read, cod4_vfs_free, cod4_vfs_enumerate, cod4_vfs_verify
    };
    const hxVfsService* vfs;
    const hxPackService* pack = NULL;
    const char* root;
    int mounted_ok;
    if (!host || host->version != HELIX_HOST_FACADE_VERSION ||
        host->struct_size < offsetof(hxHostFacade, vfs) + sizeof(host->vfs)) return 0;
    vfs = host->vfs;
    if (!vfs || vfs->version != HELIX_VFS_SERVICE_VERSION ||
        vfs->struct_size < offsetof(hxVfsService, mount) + sizeof(vfs->mount) ||
        !vfs->mount || !vfs->register_provider) return 0;
    if (vfs->struct_size >= offsetof(hxVfsService, cache_dir) + sizeof(vfs->cache_dir) &&
        vfs->cache_dir && vfs->cache_dir[0]) {
        snprintf(g_cod4_cache_dir, sizeof(g_cod4_cache_dir), "%s", vfs->cache_dir);
    }
    if (host->struct_size >= offsetof(hxHostFacade, pack) + sizeof(host->pack)) {
        pack = host->pack;
        if (pack && pack->struct_size >= offsetof(hxPackService, set_rules) + sizeof(pack->set_rules) && pack->set_rules) {
            static const char kCod4Rules[] =
                "quickmessage=quickmessage\n"
                "keycmd=B:quickmessage\n"
                "playercmd=team,class,mr,weapon,perk,perks\n"
                "controls=ads,pose,aim:mouse2,leanleft:q,leanright:e,melee:v,sprint:shift,weap3:4,pistol:3\n"
                "menus=ui_mp/menus.txt\n"
                "viewhand=cod4/viewhands\n"
                "viewmodel=fitstock:1,stockmaterial:images/me_metal_grey01_col\n"
                "spawnclass=dm:mp_deathmatch_spawn,tdm:mp_teamdeathmatch_spawn\n"
                "menu_roots=joinserver,createserver,options_multi,options_menu,mods_menu\n"
                "iw3ui=1\n";
            (void)pack->set_rules(pack->context, kCod4Rules);
        }
        if (pack && pack->struct_size >= offsetof(hxPackService, define_cvar) + sizeof(pack->define_cvar) && pack->define_cvar) {
            (void)pack->define_cvar(pack->context, "ui_menu_session", "class", 0);
            (void)pack->define_cvar(pack->context, "ui_default_melee_key", "V", 0);
            (void)pack->define_cvar(pack->context, "ui_default_sprint_key", "Shift", 0);
        } else if (pack && pack->struct_size >= offsetof(hxPackService, set_cvar) + sizeof(pack->set_cvar) && pack->set_cvar) {
            (void)pack->set_cvar(pack->context, "ui_menu_session", "class");
            (void)pack->set_cvar(pack->context, "ui_default_melee_key", "V");
            (void)pack->set_cvar(pack->context, "ui_default_sprint_key", "Shift");
        }
    }

    root = getenv("HELIX_COD4_ROOT");
    if (!root || !*root) root = "retail";
    /* A listen server enters both roles. Reuse the server's existing mount. */
    mounted_ok = vfs->mount(vfs->context, type, root);
    if (!mounted_ok) {
        mounted_ok = vfs->register_provider(vfs->context, type, &provider, &ops) &&
                     vfs->mount(vfs->context, type, root) != 0;
    }
    if (pack) cod4_define_weapons(pack, g_cod4_mounted);
    return mounted_ok;
}

HXFS_EXPORT int HELIX_HOST_CALL helix_game_server(const hxHostFacade* host) {
    return cod4_pack_setup(host);
}

HXFS_EXPORT int HELIX_HOST_CALL helix_game_client(const hxHostFacade* host) {
    if (!cod4_pack_setup(host)) return 0;
    return cod4_register_console(host);
}
