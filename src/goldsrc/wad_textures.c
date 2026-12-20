#include "wad_textures.h"
#include "miptex.h"
#include "../wad/wad_file.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char key[64];
    const char* original;
    unsigned order;
    int priority;
} WadTextureKey;

struct GoldSrcWad {
    WadFile* file;
    char** names;
    unsigned count;
    WadTextureKey* keys;
};

static const char* texture_name(const char* name) {
    return strncmp(name, "textures/", 9) == 0 ? name + 9 : name;
}

static int key_matches_exact(const char* original, const char* key) {
    while (*original && *key) {
        if (tolower((unsigned char)*original) != (unsigned char)*key) return 0;
        ++original;
        ++key;
    }
    return *original == *key;
}

static int compare_wad_texture_key(const void* lhs, const void* rhs) {
    const WadTextureKey* a = (const WadTextureKey*)lhs;
    const WadTextureKey* b = (const WadTextureKey*)rhs;
    const int key_order = strcmp(a->key, b->key);
    if (key_order) return key_order;
    if (a->priority != b->priority) return a->priority - b->priority;
    return (a->order > b->order) - (a->order < b->order);
}

void goldsrc_wad_close(GoldSrcWad* wad) {
    if (!wad) return;
    free(wad->keys);
    wad_free_list(wad->names, wad->count);
    wad_close(wad->file);
    free(wad);
}

GoldSrcWad* goldsrc_wad_open(const char* path) {
    WadFile* file = wad_open_file(path);
    if (!file) return NULL;
    GoldSrcWad* wad = (GoldSrcWad*)calloc(1, sizeof(*wad));
    if (!wad) { wad_close(file); return NULL; }
    wad->file = file;
    wad_list(file, &wad->names, &wad->count);
    unsigned textures = 0;
    for (unsigned i = 0; i < wad->count; ++i) {
        char* name = wad->names[i];
        if (texture_name(name) == name) free(name);
        else wad->names[textures++] = name;
    }
    wad->count = textures;
    if (wad->count) wad->keys = (WadTextureKey*)calloc(wad->count, sizeof(*wad->keys));
    if (!wad->names || (wad->count && !wad->keys)) {
        goldsrc_wad_close(wad);
        return NULL;
    }
    for (unsigned i = 0; i < wad->count; ++i) {
        WadTextureKey* entry = &wad->keys[i];
        const char* name = wad->names[i];
        const char* lump = texture_name(name);
        const int prefixed = lump != name;
        goldsrc_miptex_key(lump, entry->key, sizeof(entry->key));
        entry->original = name;
        entry->order = i;
        /* Match legacy exact, prefixed, then first sanitized precedence. */
        entry->priority = key_matches_exact(lump, entry->key) ? prefixed : 2;
    }
    if (wad->count > 1) qsort(wad->keys, wad->count, sizeof(*wad->keys), compare_wad_texture_key);
    return wad;
}

unsigned goldsrc_wad_texture_count(const GoldSrcWad* wad) {
    return wad->count;
}

const char* goldsrc_wad_texture_name(const GoldSrcWad* wad, unsigned index) {
    return index < wad->count ? texture_name(wad->names[index]) : NULL;
}

static int find_wad_lump(const GoldSrcWad* wad, const char* name, char* original, size_t capacity) {
    char key[64];
    goldsrc_miptex_key(name, key, sizeof(key));
    if (!key_matches_exact(name, key)) {
        /* Direct callers may still request the original punctuation. */
        if (wad_contains(wad->file, name)) {
            snprintf(original, capacity, "%s", name);
            return 1;
        }
        snprintf(original, capacity, "textures/%s", name);
        return wad_contains(wad->file, original);
    }
    unsigned first = 0, last = wad->count;
    while (first < last) {
        unsigned middle = first + (last - first) / 2;
        if (strcmp(wad->keys[middle].key, key) < 0) first = middle + 1;
        else last = middle;
    }
    if (first == wad->count || strcmp(wad->keys[first].key, key) != 0) return 0;
    /* Sanitized aliases were case-sensitive. Exact original names remain case-insensitive. */
    if (wad->keys[first].priority == 2 && strcmp(name, key) != 0) return 0;
    snprintf(original, capacity, "%s", wad->keys[first].original);
    return 1;
}

int goldsrc_wad_has_texture(const GoldSrcWad* wad, const char* name) {
    char original[96];
    return find_wad_lump(wad, name, original, sizeof(original));
}

int goldsrc_wad_read_texture(const GoldSrcWad* wad, const char* name,
                            unsigned char** output, unsigned int* size) {
    char original[96];
    unsigned char* lump = NULL;
    unsigned int length = 0;
    if (!find_wad_lump(wad, name, original, sizeof(original)) ||
        !wad_read(wad->file, original, &lump, &length)) return 0;
    int ok = goldsrc_miptex_to_dds(lump, length, texture_name(original), output, size);
    free(lump);
    return ok;
}
