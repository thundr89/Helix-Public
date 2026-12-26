/*
 * Shared tamper-resistant subgame asset cache for Helix-Public plugins.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "hxfs_cache.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <direct.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#define HXFS_CACHE_MAX_SIZE (64u * 1024u * 1024u)

typedef struct {
    char path[1024];
    unsigned int tag_rev;
    unsigned int source_crc;
    unsigned int payload_crc;
    unsigned int size;
    long long mtime;
} TrustedEntry;

static TrustedEntry* g_trusted = NULL;
static size_t g_trusted_count = 0;
static size_t g_trusted_cap = 0;

void hxfs_cache_reset_session(void) {
    free(g_trusted);
    g_trusted = NULL;
    g_trusted_count = 0;
    g_trusted_cap = 0;
}

static unsigned int crc32_update(unsigned int crc, const unsigned char* p, size_t n) {
    size_t i;
    int b;
    crc = ~crc;
    for (i = 0; i < n; i++) {
        crc ^= (unsigned int)p[i];
        for (b = 0; b < 8; b++) {
            unsigned int mask = (unsigned int)(-(int)(crc & 1u));
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

unsigned int hxfs_cache_crc32(const void* data, size_t size) {
    if (!data || size == 0) return 0u;
    return crc32_update(0u, (const unsigned char*)data, size);
}

static int file_stat_meta(const char* path, unsigned int* out_size, long long* out_mtime) {
#ifdef _WIN32
    struct _stat64 st;
    if (_stat64(path, &st) != 0) return 0;
    if (st.st_size < 0 || st.st_size > (long long)HXFS_CACHE_MAX_SIZE) return 0;
    if (out_size) *out_size = (unsigned int)st.st_size;
    if (out_mtime) *out_mtime = (long long)st.st_mtime;
    return 1;
#else
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    if (st.st_size < 0 || st.st_size > (long long)HXFS_CACHE_MAX_SIZE) return 0;
    if (out_size) *out_size = (unsigned int)st.st_size;
    if (out_mtime) *out_mtime = (long long)st.st_mtime;
    return 1;
#endif
}

int hxfs_cache_file_fingerprint(const char* os_path, unsigned int* out_crc) {
    FILE* f;
    unsigned char buf[4096];
    long long fsize = 0;
    unsigned int crc = 0u;
    size_t got;
    if (!os_path || !os_path[0] || !out_crc) return 0;
    f = fopen(os_path, "rb");
    if (!f) return 0;
#ifdef _WIN32
    if (_fseeki64(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    fsize = _ftelli64(f);
    if (fsize < 0 || _fseeki64(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
#else
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return 0; }
    fsize = (long long)ftell(f);
    if (fsize < 0 || fseek(f, 0, SEEK_SET) != 0) { fclose(f); return 0; }
#endif
    {
        unsigned char sz_bytes[8];
        int i;
        for (i = 0; i < 8; i++) sz_bytes[i] = (unsigned char)(((unsigned long long)fsize >> (i * 8)) & 0xFFu);
        crc = crc32_update(crc, sz_bytes, 8);
    }
    got = fread(buf, 1, sizeof(buf), f);
    if (got > 0) crc = crc32_update(crc, buf, got);
    if (fsize > (long long)sizeof(buf) * 2) {
        long long mid = fsize / 2;
#ifdef _WIN32
        if (_fseeki64(f, mid, SEEK_SET) == 0) {
#else
        if (fseek(f, (long)mid, SEEK_SET) == 0) {
#endif
            got = fread(buf, 1, sizeof(buf), f);
            if (got > 0) crc = crc32_update(crc, buf, got);
        }
    }
    if (fsize > (long long)sizeof(buf)) {
        long long tail = fsize - (long long)sizeof(buf);
#ifdef _WIN32
        if (_fseeki64(f, tail, SEEK_SET) == 0) {
#else
        if (fseek(f, (long)tail, SEEK_SET) == 0) {
#endif
            got = fread(buf, 1, sizeof(buf), f);
            if (got > 0) crc = crc32_update(crc, buf, got);
        }
    }
    fclose(f);
    *out_crc = crc;
    return 1;
}

static void mkdir_p(const char* dir) {
    char tmp[1024];
    size_t len, i;
    if (!dir || !dir[0]) return;
    snprintf(tmp, sizeof(tmp), "%s", dir);
    len = strlen(tmp);
    while (len > 1 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) {
        tmp[--len] = '\0';
    }
    for (i = 1; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (i == 2 && tmp[1] == ':') continue;
            tmp[i] = '\0';
#ifdef _WIN32
            _mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
            tmp[i] = saved;
        }
    }
#ifdef _WIN32
    _mkdir(tmp);
#else
    mkdir(tmp, 0755);
#endif
}

static int legacy_prefix(const unsigned char* p, unsigned int n) {
    return n >= 4 && p[0] == 'H' && p[1] == 'X' && p[2] == 'C' && p[3] == 'A';
}

void hxfs_cache_path(const char* dir, const char* key, char* out, size_t cap) {
    char safe[240];
    size_t i, n = 0;
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!dir || !dir[0] || !key || !key[0]) return;
    for (i = 0; key[i] && n + 1 < sizeof(safe); i++) {
        unsigned char c = (unsigned char)key[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
        safe[n++] = ok ? (char)c : '_';
    }
    safe[n] = '\0';
    snprintf(out, cap, "%s/%s.cache", dir, safe);
}

static void crc_sidecar_path(const char* cache_path, char* out, size_t cap) {
    snprintf(out, cap, "%s.crc", cache_path);
}

static int parse_sidecar(const char* side_path, unsigned int* out_tag,
                         unsigned int* out_src, unsigned int* out_payload,
                         unsigned int* out_size) {
    FILE* f = fopen(side_path, "rb");
    char line[128];
    unsigned int tag = 0, src = 0, pay = 0, sz = 0;
    if (!f) return 0;
    if (!fgets(line, sizeof(line), f)) {
        fclose(f);
        return 0;
    }
    fclose(f);
    if (sscanf(line, "v2 %x %x %x %u", &tag, &src, &pay, &sz) != 4) return 0;
    if (sz == 0 || sz > HXFS_CACHE_MAX_SIZE) return 0;
    *out_tag = tag;
    *out_src = src;
    *out_payload = pay;
    *out_size = sz;
    return 1;
}

static TrustedEntry* find_trusted(const char* path) {
    size_t i;
    for (i = 0; i < g_trusted_count; i++) {
        if (strcmp(g_trusted[i].path, path) == 0) return &g_trusted[i];
    }
    return NULL;
}

static void record_trusted(const char* path, unsigned int tag_rev,
                           unsigned int source_crc, unsigned int payload_crc,
                           unsigned int size, long long mtime) {
    TrustedEntry* e = find_trusted(path);
    if (!e) {
        if (g_trusted_count == g_trusted_cap) {
            size_t ncap = g_trusted_cap ? g_trusted_cap * 2 : 64;
            TrustedEntry* grown = (TrustedEntry*)realloc(g_trusted, ncap * sizeof(TrustedEntry));
            if (!grown) return;
            g_trusted = grown;
            g_trusted_cap = ncap;
        }
        e = &g_trusted[g_trusted_count++];
        snprintf(e->path, sizeof(e->path), "%s", path);
    }
    e->tag_rev = tag_rev;
    e->source_crc = source_crc;
    e->payload_crc = payload_crc;
    e->size = size;
    e->mtime = mtime;
}

static void remove_trusted(const char* path) {
    size_t i;
    for (i = 0; i < g_trusted_count; i++) {
        if (strcmp(g_trusted[i].path, path) == 0) {
            g_trusted[i] = g_trusted[g_trusted_count - 1];
            g_trusted_count--;
            return;
        }
    }
}

static int atomic_replace(const char* tmp_path, const char* dst_path) {
#ifdef _WIN32
    if (MoveFileExA(tmp_path, dst_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        return 1;
    }
    remove(dst_path);
    return rename(tmp_path, dst_path) == 0;
#else
    return rename(tmp_path, dst_path) == 0;
#endif
}

int hxfs_cache_load(const char* dir, const char* key, unsigned int tag_rev,
                    unsigned int source_crc, unsigned char** out_buf,
                    unsigned int* out_size) {
    char path[1024];
    char side[1100];
    unsigned int s_tag = 0, s_src = 0, s_pay = 0, s_sz = 0;
    unsigned int stat_sz = 0;
    long long stat_mtime = 0;
    unsigned char* buf = NULL;
    FILE* f;
    TrustedEntry* trusted;
    int skip_crc = 0;

    if (!dir || !dir[0] || !key || !key[0] || !out_buf || !out_size) return 0;
    *out_buf = NULL;
    *out_size = 0;

    hxfs_cache_path(dir, key, path, sizeof(path));
    crc_sidecar_path(path, side, sizeof(side));
    if (!parse_sidecar(side, &s_tag, &s_src, &s_pay, &s_sz)) return 0;
    if (s_tag != tag_rev || s_src != source_crc) return 0;
    if (!file_stat_meta(path, &stat_sz, &stat_mtime) || stat_sz != s_sz) {
        remove_trusted(path);
        return 0;
    }

    trusted = find_trusted(path);
    if (trusted && trusted->tag_rev == tag_rev && trusted->source_crc == source_crc &&
        trusted->payload_crc == s_pay && trusted->size == stat_sz &&
        trusted->mtime == stat_mtime) {
        skip_crc = 1;
    }

    f = fopen(path, "rb");
    if (!f) return 0;
    buf = (unsigned char*)malloc(s_sz);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (fread(buf, 1, s_sz, f) != s_sz) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);

    if (legacy_prefix(buf, s_sz)) {
        free(buf);
        remove_trusted(path);
        return 0;
    }
    if (!skip_crc) {
        unsigned int actual_crc = hxfs_cache_crc32(buf, s_sz);
        if (actual_crc != s_pay) {
            free(buf);
            remove_trusted(path);
            return 0;
        }
        record_trusted(path, tag_rev, source_crc, s_pay, stat_sz, stat_mtime);
    }

    *out_buf = buf;
    *out_size = s_sz;
    return 1;
}

int hxfs_cache_store(const char* dir, const char* key, unsigned int tag_rev,
                     unsigned int source_crc, const void* data,
                     unsigned int size) {
    char path[1024];
    char tmp_path[1100];
    char side[1100];
    char side_tmp[1120];
    unsigned int payload_crc;
    unsigned int stat_sz = 0;
    long long stat_mtime = 0;
    FILE* f;

    if (!dir || !dir[0] || !key || !key[0] || !data || size == 0 || size > HXFS_CACHE_MAX_SIZE) {
        return 0;
    }
    if (legacy_prefix((const unsigned char*)data, size)) return 0;

    mkdir_p(dir);
    hxfs_cache_path(dir, key, path, sizeof(path));
    crc_sidecar_path(path, side, sizeof(side));
    snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    snprintf(side_tmp, sizeof(side_tmp), "%s.tmp", side);

    payload_crc = hxfs_cache_crc32(data, size);

    f = fopen(tmp_path, "wb");
    if (!f) return 0;
    if (fwrite(data, 1, size, f) != size) {
        fclose(f);
        remove(tmp_path);
        return 0;
    }
    if (fclose(f) != 0) {
        remove(tmp_path);
        return 0;
    }
    if (!atomic_replace(tmp_path, path)) {
        remove(tmp_path);
        return 0;
    }

    f = fopen(side_tmp, "wb");
    if (!f) {
        remove(path);
        return 0;
    }
    fprintf(f, "v2 %08x %08x %08x %u\n", tag_rev, source_crc, payload_crc, size);
    if (fclose(f) != 0 || !atomic_replace(side_tmp, side)) {
        remove(side_tmp);
        remove(path);
        return 0;
    }

    if (file_stat_meta(path, &stat_sz, &stat_mtime) && stat_sz == size) {
        record_trusted(path, tag_rev, source_crc, payload_crc, stat_sz, stat_mtime);
    }
    return 1;
}

static int verify_one_pair(const char* cache_path) {
    char side[1100];
    unsigned int s_tag = 0, s_src = 0, s_pay = 0, s_sz = 0;
    unsigned int stat_sz = 0;
    long long stat_mtime = 0;
    unsigned char* buf;
    FILE* f;
    unsigned int actual_crc;

    crc_sidecar_path(cache_path, side, sizeof(side));
    if (!parse_sidecar(side, &s_tag, &s_src, &s_pay, &s_sz) ||
        !file_stat_meta(cache_path, &stat_sz, &stat_mtime) ||
        stat_sz != s_sz) {
        remove(cache_path);
        remove(side);
        remove_trusted(cache_path);
        return 0;
    }

    f = fopen(cache_path, "rb");
    if (!f) {
        remove(cache_path);
        remove(side);
        remove_trusted(cache_path);
        return 0;
    }
    buf = (unsigned char*)malloc(s_sz);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (fread(buf, 1, s_sz, f) != s_sz) {
        free(buf);
        fclose(f);
        remove(cache_path);
        remove(side);
        remove_trusted(cache_path);
        return 0;
    }
    fclose(f);

    actual_crc = hxfs_cache_crc32(buf, s_sz);
    free(buf);
    if (actual_crc != s_pay) {
        remove(cache_path);
        remove(side);
        remove_trusted(cache_path);
        return 0;
    }
    record_trusted(cache_path, s_tag, s_src, s_pay, stat_sz, stat_mtime);
    return 1;
}

int hxfs_cache_verify_dir(const char* dir, unsigned int* out_valid,
                          unsigned int* out_purged) {
    unsigned int valid = 0, purged = 0;
    if (out_valid) *out_valid = 0;
    if (out_purged) *out_purged = 0;
    if (!dir || !dir[0]) return 0;

#ifdef _WIN32
    {
        char pattern[1050];
        WIN32_FIND_DATAA fd;
        HANDLE h;
        snprintf(pattern, sizeof(pattern), "%s/*.cache", dir);
        h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 1;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                size_t len = strlen(fd.cFileName);
                if (len > 6 && strcmp(fd.cFileName + len - 6, ".cache") == 0) {
                    char full[1024];
                    snprintf(full, sizeof(full), "%s/%s", dir, fd.cFileName);
                    if (verify_one_pair(full)) valid++;
                    else purged++;
                }
            }
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
#else
    {
        DIR* d = opendir(dir);
        struct dirent* ent;
        if (!d) return 1;
        while ((ent = readdir(d)) != NULL) {
            size_t len = strlen(ent->d_name);
            if (len > 6 && strcmp(ent->d_name + len - 6, ".cache") == 0) {
                char full[1024];
                snprintf(full, sizeof(full), "%s/%s", dir, ent->d_name);
                if (verify_one_pair(full)) valid++;
                else purged++;
            }
        }
        closedir(d);
    }
#endif
    if (out_valid) *out_valid = valid;
    if (out_purged) *out_purged = purged;
    return 1;
}

void* hxfs_cache_session_lock(const char* dir) {
    char lock_path[1050];
    if (!dir || !dir[0]) return NULL;
    mkdir_p(dir);
    snprintf(lock_path, sizeof(lock_path), "%s/.helix_session.lock", dir);
#ifdef _WIN32
    {
        HANDLE h = CreateFileA(lock_path, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ,
                               NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        return (h == INVALID_HANDLE_VALUE) ? NULL : (void*)h;
    }
#else
    {
        int fd = open(lock_path, O_CREAT | O_RDWR, 0644);
        if (fd < 0) return NULL;
        if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
            close(fd);
            return NULL;
        }
        return (void*)(intptr_t)(fd + 1);
    }
#endif
}

void hxfs_cache_session_unlock(void* handle) {
    if (!handle) return;
#ifdef _WIN32
    CloseHandle((HANDLE)handle);
#else
    {
        int fd = (int)((intptr_t)handle - 1);
        if (fd >= 0) {
            flock(fd, LOCK_UN);
            close(fd);
        }
    }
#endif
}

void* hxfs_cache_lock_readonly(const char* file_path) {
    if (!file_path || !file_path[0]) return NULL;
#ifdef _WIN32
    {
        HANDLE h = CreateFileA(file_path, GENERIC_READ, FILE_SHARE_READ,
                               NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        return (h == INVALID_HANDLE_VALUE) ? NULL : (void*)h;
    }
#else
    {
        int fd = open(file_path, O_RDONLY);
        if (fd < 0) return NULL;
        flock(fd, LOCK_SH | LOCK_NB);
        return (void*)(intptr_t)(fd + 1);
    }
#endif
}

void hxfs_cache_unlock_readonly(void* handle) {
    if (!handle) return;
#ifdef _WIN32
    CloseHandle((HANDLE)handle);
#else
    {
        int fd = (int)((intptr_t)handle - 1);
        if (fd >= 0) {
            flock(fd, LOCK_UN);
            close(fd);
        }
    }
#endif
}
