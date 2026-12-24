/*
 * Multi-zip plus loose-file storage for the modular hxfs_cod plugin.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "archive/archive.h"
#include "cod_util.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct CodBlob {
    char* name;
    unsigned char* data;
    unsigned int size;
} CodBlob;

struct CodArchive {
    const hxVfsArchiveService* service;
    void** zips;
    int zcount;
    int zcap;
    CodBlob* blobs;
    int bcount;
    int bcap;
};

CodArchive* cod_archive_create(void) {
    CodArchive* archive = (CodArchive*)calloc(1, sizeof(CodArchive));
#ifdef HXFS_COD_TEST_ARCHIVES
    extern const hxVfsArchiveService cod_test_archives;
    if (archive) archive->service = &cod_test_archives;
#endif
    return archive;
}

void cod_archive_clear(CodArchive* a) {
    int i;
    if (!a) return;
    for (i = 0; i < a->zcount; i++) {
        if (a->zips[i]) a->service->close(a->zips[i]);
    }
    free(a->zips);
    a->zips = NULL;
    a->zcount = 0;
    a->zcap = 0;

    for (i = 0; i < a->bcount; i++) {
        free(a->blobs[i].name);
        free(a->blobs[i].data);
    }
    free(a->blobs);
    a->blobs = NULL;
    a->bcount = 0;
    a->bcap = 0;
}

void cod_archive_destroy(CodArchive* a) {
    if (!a) return;
    cod_archive_clear(a);
    free(a);
}

void cod_archive_set_service(CodArchive* a, const hxVfsArchiveService* service) {
    cod_archive_clear(a);
    a->service = service;
}

int cod_archive_add_zip(CodArchive* a, const char* path) {
    void* next;
    if (!a || !a->service || !path || !path[0]) return 0;
    next = a->service->open(path);
    if (!next) return 0;
    if (a->zcount == a->zcap) {
        int ncap = a->zcap ? a->zcap * 2 : 4;
        void** n = (void**)realloc(a->zips, (size_t)ncap * sizeof(*n));
        if (!n) {
            a->service->close(next);
            return 0;
        }
        a->zips = n;
        a->zcap = ncap;
    }
    a->zips[a->zcount++] = next;
    return 1;
}

static int HELIX_HOST_CALL add_directory_member(void* context, const char* path) {
    cod_archive_add_zip((CodArchive*)context, path);
    return 1;
}

int cod_archive_add_directory(CodArchive* a, const char* path) {
    if (!a || !a->service || !a->service->list_directory) return 0;
    if (!a->service->list_directory(path, ".pk3", add_directory_member, a)) {
        cod_archive_clear(a);
        return 0;
    }
    return a->zcount;
}

int cod_archive_add_blob(CodArchive* a, const char* vpath, const void* data, unsigned int size) {
    unsigned char* copy;
    int i;
    if (!a || !vpath || !vpath[0] || (!data && size)) return 0;
    copy = (unsigned char*)malloc(size ? size : 1);
    if (!copy) return 0;
    if (size) memcpy(copy, data, size);

    for (i = 0; i < a->bcount; i++) {
        if (cod_strcasecmp(a->blobs[i].name, vpath) == 0) {
            free(a->blobs[i].data);
            a->blobs[i].data = copy;
            a->blobs[i].size = size;
            return 1;
        }
    }

    if (a->bcount == a->bcap) {
        int ncap = a->bcap ? a->bcap * 2 : 4;
        CodBlob* n = (CodBlob*)realloc(a->blobs, (size_t)ncap * sizeof(CodBlob));
        if (!n) {
            free(copy);
            return 0;
        }
        a->blobs = n;
        a->bcap = ncap;
    }
    a->blobs[a->bcount].name = cod_strdup(vpath);
    if (!a->blobs[a->bcount].name) {
        free(copy);
        return 0;
    }
    a->blobs[a->bcount].data = copy;
    a->blobs[a->bcount].size = size;
    a->bcount++;
    return 1;
}

static int blob_index(const CodArchive* a, const char* name) {
    int i;
    for (i = a->bcount - 1; i >= 0; i--) {
        if (cod_strcasecmp(a->blobs[i].name, name) == 0) return i;
    }
    return -1;
}

int cod_archive_contains(const CodArchive* a, const char* name) {
    uint32_t crc;
    int i;
    if (!a || !name) return 0;
    if (blob_index(a, name) >= 0) return 1;
    for (i = a->zcount - 1; i >= 0; i--) {
        int result = a->service->checksum(a->zips[i], name, &crc);
        if (result != 0) return result == 1;
    }
    return 0;
}

int cod_archive_checksum(const CodArchive* a, const char* name, unsigned int* crc) {
    int bi, i;
    if (!a || !name || !crc) return 0;
    bi = blob_index(a, name);
    if (bi >= 0) {
        const unsigned char* data = a->blobs[bi].size ? a->blobs[bi].data : (const unsigned char*)"";
        *crc = (unsigned int)crc32(0L, data, a->blobs[bi].size);
        return 1;
    }
    for (i = a->zcount - 1; i >= 0; i--) {
        uint32_t value;
        int result = a->service->checksum(a->zips[i], name, &value);
        if (result == 1) *crc = value;
        if (result != 0) return result == 1;
    }
    return 0;
}

int cod_archive_read(const CodArchive* a, const char* name,
                     unsigned char** out_buf, unsigned int* out_size) {
    int bi, i;
    if (!a || !name || !out_buf || !out_size) return 0;
    bi = blob_index(a, name);
    if (bi >= 0) {
        unsigned char* copy = (unsigned char*)malloc(a->blobs[bi].size ? a->blobs[bi].size : 1);
        if (!copy) return 0;
        if (a->blobs[bi].size) memcpy(copy, a->blobs[bi].data, a->blobs[bi].size);
        *out_buf = copy;
        *out_size = a->blobs[bi].size;
        return 1;
    }
    for (i = a->zcount - 1; i >= 0; i--) {
        unsigned char* bytes = NULL;
        unsigned char* copy;
        uint32_t size = 0;
        int result = a->service->read(a->zips[i], name, &bytes, &size);
        if (result == 0) continue;
        if (result != 1) return 0;
        copy = (unsigned char*)malloc(size ? size : 1);
        if (copy && size) memcpy(copy, bytes, size);
        a->service->free_buffer(a->zips[i], bytes);
        if (!copy) return 0;
        *out_buf = copy;
        *out_size = size;
        return 1;
    }
    return 0;
}

static int cmp_strptr(const void* a, const void* b) {
    return strcmp(*(const char* const*)a, *(const char* const*)b);
}

typedef struct CodNameList {
    char** items;
    unsigned int total, capacity;
} CodNameList;

static int HELIX_HOST_CALL collect_name(void* context, const char* name) {
    CodNameList* list = (CodNameList*)context;
    char* copy;
    if (list->total == list->capacity) {
        unsigned int capacity = list->capacity ? list->capacity * 2 : 16;
        char** items = (char**)realloc(list->items, capacity * sizeof(*items));
        if (!items) return 0;
        list->items = items;
        list->capacity = capacity;
    }
    copy = cod_strdup(name);
    if (!copy) return 0;
    list->items[list->total++] = copy;
    return 1;
}

void cod_archive_list(const CodArchive* a, char*** names, unsigned int* count) {
    CodNameList list = {0};
    unsigned int unique = 0, j;
    int i;
    if (!names || !count) return;
    *names = NULL;
    *count = 0;
    if (!a) return;

    for (i = 0; i < a->bcount; i++)
        if (!collect_name(&list, a->blobs[i].name)) goto fail;
    for (i = a->zcount - 1; i >= 0; i--)
        if (!a->service->enumerate(a->zips[i], collect_name, &list)) goto fail;

    if (!list.total) return;
    qsort(list.items, list.total, sizeof(*list.items), cmp_strptr);
    for (j = 0; j < list.total; j++) {
        if (unique && strcmp(list.items[j], list.items[unique - 1]) == 0)
            free(list.items[j]);
        else
            list.items[unique++] = list.items[j];
    }
    *names = list.items;
    *count = unique;
    return;

fail:
    for (j = 0; j < list.total; j++) free(list.items[j]);
    free(list.items);
}
