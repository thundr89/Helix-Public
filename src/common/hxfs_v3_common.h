/*
 * hxfs_v3_common.h — Shared IAssetPlugin v3 (set_layers / set_discard)
 * and Host Facade VFS provider (hxVfsOps) helpers for Helix-Public
 * standalone archive plugins (pak, pk3, pk4, wad, iwd, ff).
 *
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef HXFS_V3_COMMON_H
#define HXFS_V3_COMMON_H

#include "helix/fs/iasset_plugin.h"
#include "helix/game/ihost_facade.h"

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char* layer;
    char* prefix;
    char* name;
} HxfsDiscardRule;

typedef struct {
    char** layers;
    int layer_count;
    HxfsDiscardRule* discards;
    int discard_count;
    char** file_layers;
    int file_layer_count;
    int file_layer_cap;
} HxfsV3State;

static char* hxfs_v3_strdup_lower(const char* s) {
    size_t len, i;
    char* out;
    if (!s) return NULL;
    len = strlen(s);
    out = (char*)malloc(len + 1);
    if (!out) return NULL;
    for (i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        out[i] = (c == '\\') ? '/' : (char)tolower(c);
    }
    out[len] = '\0';
    return out;
}

static char* hxfs_v3_extract_layer(const char* archive_path) {
    const char* end;
    const char* p;
    const char* start;
    size_t len, i;
    char* out;
    if (!archive_path || !archive_path[0]) return NULL;
    end = archive_path + strlen(archive_path);
    while (end > archive_path && (end[-1] == '/' || end[-1] == '\\')) end--;
    /* Step back over the archive filename to its parent directory. */
    p = end;
    while (p > archive_path && p[-1] != '/' && p[-1] != '\\') p--;
    if (p == archive_path) return NULL;
    while (p > archive_path && (p[-1] == '/' || p[-1] == '\\')) p--;
    if (p == archive_path) return NULL;
    start = p;
    while (start > archive_path && start[-1] != '/' && start[-1] != '\\') start--;
    len = (size_t)(p - start);
    if (len == 0) return NULL;
    out = (char*)malloc(len + 1);
    if (!out) return NULL;
    for (i = 0; i < len; i++) {
        out[i] = (char)tolower((unsigned char)start[i]);
    }
    out[len] = '\0';
    return out;
}

static void hxfs_v3_clear_file_layers(HxfsV3State* st) {
    int i;
    if (!st) return;
    for (i = 0; i < st->file_layer_count; i++) free(st->file_layers[i]);
    free(st->file_layers);
    st->file_layers = NULL;
    st->file_layer_count = 0;
    st->file_layer_cap = 0;
}

static void hxfs_v3_push_file_layer(HxfsV3State* st, const char* archive_path) {
    if (!st) return;
    if (st->file_layer_count == st->file_layer_cap) {
        int ncap = st->file_layer_cap ? st->file_layer_cap * 2 : 4;
        char** n = (char**)realloc(st->file_layers, (size_t)ncap * sizeof(char*));
        if (!n) return;
        st->file_layers = n;
        st->file_layer_cap = ncap;
    }
    st->file_layers[st->file_layer_count++] = hxfs_v3_extract_layer(archive_path);
}

static const char* hxfs_v3_file_layer_at(const HxfsV3State* st, int index) {
    if (!st || index < 0 || index >= st->file_layer_count) return NULL;
    return st->file_layers[index];
}

static void hxfs_v3_clear_layers(HxfsV3State* st) {
    int i;
    if (!st) return;
    for (i = 0; i < st->layer_count; i++) free(st->layers[i]);
    free(st->layers);
    st->layers = NULL;
    st->layer_count = 0;
}

static void hxfs_v3_clear_discards(HxfsV3State* st) {
    int i;
    if (!st) return;
    for (i = 0; i < st->discard_count; i++) {
        free(st->discards[i].layer);
        free(st->discards[i].prefix);
        free(st->discards[i].name);
    }
    free(st->discards);
    st->discards = NULL;
    st->discard_count = 0;
}

static void hxfs_v3_set_layers(HxfsV3State* st, const char** paths, int count) {
    int i;
    if (!st) return;
    hxfs_v3_clear_layers(st);
    if (!paths || count <= 0) return;
    st->layers = (char**)calloc((size_t)count, sizeof(char*));
    if (!st->layers) return;
    for (i = 0; i < count; i++) {
        if (paths[i] && paths[i][0]) {
            st->layers[st->layer_count++] = hxfs_v3_strdup_lower(paths[i]);
        }
    }
}

static void hxfs_v3_set_discard(HxfsV3State* st, const hxAssetDiscard* rules, int count) {
    int i;
    if (!st) return;
    hxfs_v3_clear_discards(st);
    if (!rules || count <= 0) return;
    st->discards = (HxfsDiscardRule*)calloc((size_t)count, sizeof(HxfsDiscardRule));
    if (!st->discards) return;
    for (i = 0; i < count; i++) {
        HxfsDiscardRule* dst = &st->discards[st->discard_count++];
        if (rules[i].layer && rules[i].layer[0]) dst->layer = hxfs_v3_strdup_lower(rules[i].layer);
        if (rules[i].prefix && rules[i].prefix[0]) dst->prefix = hxfs_v3_strdup_lower(rules[i].prefix);
        if (rules[i].name && rules[i].name[0]) dst->name = hxfs_v3_strdup_lower(rules[i].name);
    }
}

static int hxfs_v3_is_discarded(const HxfsV3State* st, const char* vpath, const char* file_layer) {
    char* norm;
    const char* base;
    const char* slash;
    int i;
    int discarded = 0;
    if (!st || st->discard_count <= 0 || !vpath || !vpath[0]) return 0;
    norm = hxfs_v3_strdup_lower(vpath);
    if (!norm) return 0;
    slash = strrchr(norm, '/');
    base = slash ? (slash + 1) : norm;

    for (i = 0; i < st->discard_count; i++) {
        const HxfsDiscardRule* r = &st->discards[i];
        if (r->layer && r->layer[0]) {
            if (!file_layer || strcmp(r->layer, file_layer) != 0) continue;
        }
        if (r->prefix && r->prefix[0]) {
            size_t plen = strlen(r->prefix);
            if (strncmp(norm, r->prefix, plen) == 0) {
                discarded = 1;
                break;
            }
        }
        if (r->name && r->name[0]) {
            if (strcmp(base, r->name) == 0) {
                discarded = 1;
                break;
            }
        }
    }
    free(norm);
    return discarded;
}

static void hxfs_v3_free(HxfsV3State* st) {
    if (!st) return;
    hxfs_v3_clear_file_layers(st);
    hxfs_v3_clear_layers(st);
    hxfs_v3_clear_discards(st);
}

/*
 * Standard Host Facade VFS provider adapter wrapping helix_asset_plugin_create().
 * Exports helix_vfs_register_provider(const hxHostFacade*) registering "archive.<format_tag>".
 */
#define HXFS_DEFINE_HOST_VFS_PROVIDER(format_tag)                                                        \
    static int HELIX_HOST_CALL hxfs_host_create(void* userdata, void** instance) {                       \
        hxAssetPlugin* plug;                                                                             \
        (void)userdata;                                                                                  \
        if (!instance) return 0;                                                                         \
        plug = helix_asset_plugin_create();                                                              \
        if (!plug) return 0;                                                                             \
        *instance = plug;                                                                                \
        return 1;                                                                                        \
    }                                                                                                    \
    static void HELIX_HOST_CALL hxfs_host_destroy(void* userdata, void* instance) {                      \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        (void)userdata;                                                                                  \
        if (plug && plug->destroy) plug->destroy(plug);                                                  \
    }                                                                                                    \
    static int HELIX_HOST_CALL hxfs_host_open(void* instance, const char* os_path) {                     \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        if (!plug || !os_path || !os_path[0]) return 0;                                                  \
        if (plug->open && plug->open(plug, os_path)) return 1;                                           \
        if (plug->open_dir && plug->open_dir(plug, os_path) > 0) return 1;                               \
        return 0;                                                                                        \
    }                                                                                                    \
    static void HELIX_HOST_CALL hxfs_host_close(void* instance) {                                        \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        if (plug && plug->close) plug->close(plug);                                                      \
    }                                                                                                    \
    static int HELIX_HOST_CALL hxfs_host_read(void* instance, const char* path,                          \
                                              unsigned char** bytes, uint32_t* size) {                   \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        unsigned int out_sz = 0;                                                                         \
        if (!plug || !plug->read || !path || !bytes || !size) return -1;                                 \
        if (!plug->read(plug, path, bytes, &out_sz)) return 0;                                           \
        *size = (uint32_t)out_sz;                                                                        \
        return 1;                                                                                        \
    }                                                                                                    \
    static void HELIX_HOST_CALL hxfs_host_free_buffer(void* instance, unsigned char* bytes) {            \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        if (plug && plug->free_buf) plug->free_buf(plug, bytes);                                         \
    }                                                                                                    \
    static int HELIX_HOST_CALL hxfs_host_enumerate(void* instance, hxVfsEmitFn emit, void* context) {    \
        hxAssetPlugin* plug = (hxAssetPlugin*)instance;                                                  \
        char** names = NULL;                                                                             \
        unsigned int count = 0;                                                                          \
        unsigned int i;                                                                                  \
        int ok = 1;                                                                                      \
        if (!plug || !plug->list || !emit) return 0;                                                     \
        plug->list(plug, &names, &count);                                                                \
        for (i = 0; i < count; i++) {                                                                    \
            if (names[i] && !emit(context, names[i])) {                                                  \
                ok = 0;                                                                                  \
                break;                                                                                   \
            }                                                                                            \
        }                                                                                                \
        if (plug->free_list) plug->free_list(plug, names, count);                                        \
        return ok;                                                                                       \
    }                                                                                                    \
    HXFS_EXPORT int HELIX_HOST_CALL helix_vfs_register_provider(const hxHostFacade* host) {              \
        static const char type_id[] = "archive." format_tag;                                             \
        static const hxTypeProvider provider = {                                                         \
            HELIX_TYPE_PROVIDER_VERSION, sizeof(hxTypeProvider), NULL,                                   \
            hxfs_host_create, hxfs_host_destroy                                                          \
        };                                                                                               \
        static const hxVfsOps ops = {                                                                    \
            HELIX_VFS_OPS_VERSION, sizeof(hxVfsOps),                                                     \
            hxfs_host_open, hxfs_host_close, hxfs_host_read,                                             \
            hxfs_host_free_buffer, hxfs_host_enumerate, NULL                                             \
        };                                                                                               \
        const hxVfsService* vfs;                                                                         \
        if (!host || host->version != HELIX_HOST_FACADE_VERSION ||                                       \
            host->struct_size < offsetof(hxHostFacade, vfs) + sizeof(host->vfs)) return 0;               \
        vfs = host->vfs;                                                                                 \
        if (!vfs || vfs->version != HELIX_VFS_SERVICE_VERSION ||                                         \
            vfs->struct_size < offsetof(hxVfsService, register_provider) + sizeof(vfs->register_provider) || \
            !vfs->register_provider) return 0;                                                           \
        return vfs->register_provider(vfs->context, type_id, &provider, &ops);                           \
    }

#endif /* HXFS_V3_COMMON_H */
