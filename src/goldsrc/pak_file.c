#include "pak_file.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define PAK_NAME_BYTES 56
#define PAK_ENTRY_BYTES 64

typedef struct {
    char name[80];
    unsigned int offset;
    unsigned int size;
} PakEntry;

struct GoldSrcPak {
    unsigned char* bytes;
    size_t length;
    PakEntry* entries;
    unsigned int count;
};

static unsigned int rd_u32(const unsigned char* p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

static void normalize_name(char* dst, size_t cap, const char* src, size_t src_len) {
    size_t o = 0;
    size_t i = 0;
    while (i < src_len && (src[i] == '/' || src[i] == '\\')) i++;
    for (; i < src_len && src[i] && o + 1 < cap; ++i) {
        char c = src[i] == '\\' ? '/' : src[i];
        dst[o++] = (char)tolower((unsigned char)c);
    }
    dst[o] = '\0';
}

static int same_name(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

GoldSrcPak* goldsrc_pak_open_mem(const void* bytes, size_t length) {
    if (!bytes || length < 12) return NULL;
    const unsigned char* src = (const unsigned char*)bytes;
    if (memcmp(src, "PACK", 4) != 0) return NULL;
    unsigned int dir_ofs = rd_u32(src + 4);
    unsigned int dir_len = rd_u32(src + 8);
    if (dir_len % PAK_ENTRY_BYTES != 0) return NULL;
    if ((size_t)dir_ofs + dir_len > length) return NULL;
    unsigned int count = dir_len / PAK_ENTRY_BYTES;

    GoldSrcPak* pak = (GoldSrcPak*)calloc(1, sizeof(*pak));
    if (!pak) return NULL;
    pak->bytes = (unsigned char*)malloc(length);
    pak->entries = count ? (PakEntry*)calloc(count, sizeof(PakEntry)) : NULL;
    if (!pak->bytes || (count && !pak->entries)) {
        goldsrc_pak_close(pak);
        return NULL;
    }
    memcpy(pak->bytes, src, length);
    pak->length = length;
    for (unsigned int i = 0; i < count; ++i) {
        const unsigned char* ent = src + dir_ofs + (size_t)i * PAK_ENTRY_BYTES;
        unsigned int offset = rd_u32(ent + PAK_NAME_BYTES);
        unsigned int size = rd_u32(ent + PAK_NAME_BYTES + 4);
        if ((size_t)offset + size > length) continue;
        normalize_name(pak->entries[pak->count].name, sizeof(pak->entries[pak->count].name), (const char*)ent, PAK_NAME_BYTES);
        if (!pak->entries[pak->count].name[0]) continue;
        pak->entries[pak->count].offset = offset;
        pak->entries[pak->count].size = size;
        pak->count++;
    }
    return pak;
}

void goldsrc_pak_close(GoldSrcPak* pak) {
    if (!pak) return;
    free(pak->bytes);
    free(pak->entries);
    free(pak);
}

static const PakEntry* find_entry(const GoldSrcPak* pak, const char* name) {
    const PakEntry* found = NULL;
    if (!pak || !name) return NULL;
    for (unsigned int i = 0; i < pak->count; ++i) {
        if (same_name(pak->entries[i].name, name)) found = &pak->entries[i];
    }
    return found;
}

int goldsrc_pak_contains(const GoldSrcPak* pak, const char* name) {
    return find_entry(pak, name) != NULL;
}

int goldsrc_pak_read(const GoldSrcPak* pak, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    const PakEntry* ent = find_entry(pak, name);
    if (!ent || !out_buf || !out_size) return 0;
    unsigned char* copy = (unsigned char*)malloc(ent->size ? ent->size : 1);
    if (!copy) return 0;
    if (ent->size) memcpy(copy, pak->bytes + ent->offset, ent->size);
    *out_buf = copy;
    *out_size = ent->size;
    return 1;
}

void goldsrc_pak_list(const GoldSrcPak* pak, char*** names, unsigned int* count) {
    if (!names || !count) return;
    *names = NULL;
    *count = 0;
    if (!pak || !pak->count) return;
    char** out = (char**)calloc(pak->count, sizeof(char*));
    if (!out) return;
    unsigned int n = 0;
    for (unsigned int i = 0; i < pak->count; ++i) {
        int seen = 0;
        for (unsigned int j = i + 1; j < pak->count; ++j) {
            if (same_name(pak->entries[i].name, pak->entries[j].name)) {
                seen = 1;
                break;
            }
        }
        if (seen) continue;
        out[n] = (char*)malloc(strlen(pak->entries[i].name) + 1);
        if (!out[n]) break;
        memcpy(out[n], pak->entries[i].name, strlen(pak->entries[i].name) + 1);
        n++;
    }
    *names = out;
    *count = n;
}

void goldsrc_pak_free_list(char** names, unsigned int count) {
    if (!names) return;
    for (unsigned int i = 0; i < count; ++i) free(names[i]);
    free(names);
}
