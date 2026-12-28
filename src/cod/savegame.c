/*
 * CoD1 Singleplayer savegame container, header, and directory storage.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#include "savegame.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

/* Fixed little-endian on-disk header size:
 * 4+4+8+4+4+4+4 + 64 + 96 + 160 = 352 bytes. */
#define COD_SAVE_HEADER_DISK_SIZE 352u

static void put_u32(unsigned char* p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xFFu);
    p[1] = (unsigned char)((v >> 8) & 0xFFu);
    p[2] = (unsigned char)((v >> 16) & 0xFFu);
    p[3] = (unsigned char)((v >> 24) & 0xFFu);
}

static uint32_t get_u32(const unsigned char* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_i64(unsigned char* p, int64_t v) {
    uint64_t u = (uint64_t)v;
    put_u32(p, (uint32_t)(u & 0xFFFFFFFFu));
    put_u32(p + 4, (uint32_t)((u >> 32) & 0xFFFFFFFFu));
}

static int64_t get_i64(const unsigned char* p) {
    uint64_t lo = get_u32(p);
    uint64_t hi = get_u32(p + 4);
    return (int64_t)(lo | (hi << 32));
}

static void encode_header(const CodSaveHeader* h, unsigned char out[COD_SAVE_HEADER_DISK_SIZE]) {
    memset(out, 0, COD_SAVE_HEADER_DISK_SIZE);
    put_u32(out + 0,  COD_SAVE_MAGIC);
    put_u32(out + 4,  COD_SAVE_VERSION);
    put_i64(out + 8,  h->timestamp);
    put_u32(out + 16, (uint32_t)h->kind);
    put_u32(out + 20, (uint32_t)h->saved_time_ms);
    put_u32(out + 24, h->payload_size);
    put_u32(out + 28, h->payload_crc32);
    memcpy(out + 32,  h->map,         sizeof(h->map) - 1);
    memcpy(out + 96,  h->title,       sizeof(h->title) - 1);
    memcpy(out + 192, h->description, sizeof(h->description) - 1);
}

static int decode_header(const unsigned char raw[COD_SAVE_HEADER_DISK_SIZE], CodSaveHeader* h) {
    memset(h, 0, sizeof(*h));
    h->magic = get_u32(raw + 0);
    h->version = get_u32(raw + 4);
    if (h->magic != COD_SAVE_MAGIC || h->version != COD_SAVE_VERSION) return 0;
    h->timestamp = get_i64(raw + 8);
    h->kind = (int32_t)get_u32(raw + 16);
    h->saved_time_ms = (int32_t)get_u32(raw + 20);
    h->payload_size = get_u32(raw + 24);
    h->payload_crc32 = get_u32(raw + 28);
    if (h->payload_size > COD_SAVE_MAX_BYTES) return 0;
    memcpy(h->map,         raw + 32,  sizeof(h->map) - 1);
    memcpy(h->title,       raw + 96,  sizeof(h->title) - 1);
    memcpy(h->description, raw + 192, sizeof(h->description) - 1);
    h->map[sizeof(h->map) - 1] = '\0';
    h->title[sizeof(h->title) - 1] = '\0';
    h->description[sizeof(h->description) - 1] = '\0';
    return h->map[0] != '\0';
}

uint32_t cod_save_crc32(const unsigned char* data, size_t size) {
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;
    int bit;
    if (!data && size) return 0;
    for (i = 0; i < size; ++i) {
        crc ^= (uint32_t)data[i];
        for (bit = 0; bit < 8; ++bit) {
            if (crc & 1u) crc = (crc >> 1) ^ 0xEDB88320u;
            else crc >>= 1;
        }
    }
    return ~crc;
}

static int is_reserved_dos_name(const char* name) {
    static const char* const kReserved[] = {
        "CON", "PRN", "AUX", "NUL",
        "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"
    };
    size_t i;
    for (i = 0; i < sizeof(kReserved) / sizeof(kReserved[0]); ++i) {
        const char* a = name;
        const char* b = kReserved[i];
        while (*a && *b && toupper((unsigned char)*a) == (unsigned char)*b) { ++a; ++b; }
        if (!*a && !*b) return 1;
    }
    return 0;
}

int cod_save_sanitize_name(const char* raw, char* out, size_t cap) {
    size_t len = 0;
    const char* p;
    if (!raw || !out || cap < 2) return 0;
    out[0] = '\0';
    while (*raw && isspace((unsigned char)*raw)) ++raw;
    for (p = raw; *p && len < 48 && len + 1 < cap; ++p) {
        unsigned char c = (unsigned char)*p;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-') {
            out[len++] = (char)c;
        } else if (c == ' ') {
            if (len > 0 && out[len - 1] != '_') out[len++] = '_';
        }
    }
    while (len > 0 && out[len - 1] == '_') --len;
    out[len] = '\0';
    if (len == 0 || is_reserved_dos_name(out)) {
        out[0] = '\0';
        return 0;
    }
    return 1;
}

void cod_save_dir_resolve(const char* save_dir_hint, const char* cache_dir_hint,
                          char* out, size_t cap) {
    if (!out || cap < 2) return;
    if (save_dir_hint && save_dir_hint[0]) {
        snprintf(out, cap, "%s", save_dir_hint);
        return;
    }
    if (cache_dir_hint && cache_dir_hint[0]) {
        size_t n = strlen(cache_dir_hint);
        while (n > 0 && (cache_dir_hint[n - 1] == '/' || cache_dir_hint[n - 1] == '\\')) --n;
        if (n >= 6 &&
            (cache_dir_hint[n - 6] == '/' || cache_dir_hint[n - 6] == '\\') &&
            tolower((unsigned char)cache_dir_hint[n - 5]) == 'c' &&
            tolower((unsigned char)cache_dir_hint[n - 4]) == 'a' &&
            tolower((unsigned char)cache_dir_hint[n - 3]) == 'c' &&
            tolower((unsigned char)cache_dir_hint[n - 2]) == 'h' &&
            tolower((unsigned char)cache_dir_hint[n - 1]) == 'e') {
            snprintf(out, cap, "%.*s/save", (int)(n - 6), cache_dir_hint);
            return;
        }
        snprintf(out, cap, "%.*s/save", (int)n, cache_dir_hint);
        return;
    }
    snprintf(out, cap, "hxcod_sp/save");
}

static void make_dirs(const char* path) {
    char tmp[1024];
    size_t len, i;
    if (!path || !path[0]) return;
    snprintf(tmp, sizeof(tmp), "%s", path);
    len = strlen(tmp);
    while (len > 0 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\')) tmp[--len] = '\0';
    for (i = 1; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            if (i == 2 && tmp[1] == ':') continue; /* Windows drive root e.g. C:/ */
            tmp[i] = '\0';
#if defined(_WIN32)
            _mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
            tmp[i] = saved;
        }
    }
#if defined(_WIN32)
    _mkdir(tmp);
#else
    mkdir(tmp, 0755);
#endif
}

static int build_save_path(const char* dir, const char* slot, char* out, size_t cap) {
    char clean[64];
    if (!dir || !dir[0] || !cod_save_sanitize_name(slot, clean, sizeof(clean))) return 0;
    if (snprintf(out, cap, "%s/%s.hxs", dir, clean) >= (int)cap) return 0;
    return 1;
}

int cod_save_write_file(const char* dir, const char* slot,
                        const CodSaveHeader* header,
                        const unsigned char* payload, size_t payload_size) {
    char final_path[1024], tmp_path[1040];
    unsigned char hdr_disk[COD_SAVE_HEADER_DISK_SIZE];
    CodSaveHeader copy;
    FILE* fp;

    if (!header || !header->map[0] || payload_size > COD_SAVE_MAX_BYTES) return 0;
    if (payload_size > 0 && !payload) return 0;
    if (!build_save_path(dir, slot, final_path, sizeof(final_path))) return 0;
    if (snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", final_path) >= (int)sizeof(tmp_path)) return 0;

    make_dirs(dir);

    copy = *header;
    copy.magic = COD_SAVE_MAGIC;
    copy.version = COD_SAVE_VERSION;
    if (!copy.timestamp) copy.timestamp = (int64_t)time(NULL);
    copy.payload_size = (uint32_t)payload_size;
    copy.payload_crc32 = cod_save_crc32(payload, payload_size);
    encode_header(&copy, hdr_disk);

    fp = fopen(tmp_path, "wb");
    if (!fp) return 0;
    if (fwrite(hdr_disk, 1, COD_SAVE_HEADER_DISK_SIZE, fp) != COD_SAVE_HEADER_DISK_SIZE) {
        fclose(fp);
        remove(tmp_path);
        return 0;
    }
    if (payload_size > 0 && fwrite(payload, 1, payload_size, fp) != payload_size) {
        fclose(fp);
        remove(tmp_path);
        return 0;
    }
    if (fclose(fp) != 0) {
        remove(tmp_path);
        return 0;
    }

#if defined(_WIN32)
    if (!MoveFileExA(tmp_path, final_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        remove(final_path);
        if (rename(tmp_path, final_path) != 0) {
            remove(tmp_path);
            return 0;
        }
    }
#else
    if (rename(tmp_path, final_path) != 0) {
        remove(tmp_path);
        return 0;
    }
#endif
    return 1;
}

int cod_save_read_header(const char* dir, const char* slot, CodSaveHeader* out_header) {
    char path[1024];
    unsigned char hdr_disk[COD_SAVE_HEADER_DISK_SIZE];
    FILE* fp;
    size_t got;

    if (!out_header) return 0;
    if (!build_save_path(dir, slot, path, sizeof(path))) return 0;
    fp = fopen(path, "rb");
    if (!fp) return 0;
    got = fread(hdr_disk, 1, COD_SAVE_HEADER_DISK_SIZE, fp);
    fclose(fp);
    if (got != COD_SAVE_HEADER_DISK_SIZE) return 0;
    return decode_header(hdr_disk, out_header);
}

int cod_save_read_file(const char* dir, const char* slot,
                       CodSaveHeader* out_header,
                       unsigned char** out_payload, size_t* out_size) {
    char path[1024];
    unsigned char hdr_disk[COD_SAVE_HEADER_DISK_SIZE];
    CodSaveHeader hdr;
    unsigned char* buf = NULL;
    FILE* fp;

    if (!out_header || !out_payload || !out_size) return 0;
    *out_payload = NULL;
    *out_size = 0;
    if (!build_save_path(dir, slot, path, sizeof(path))) return 0;

    fp = fopen(path, "rb");
    if (!fp) return 0;
    if (fread(hdr_disk, 1, COD_SAVE_HEADER_DISK_SIZE, fp) != COD_SAVE_HEADER_DISK_SIZE ||
        !decode_header(hdr_disk, &hdr)) {
        fclose(fp);
        return 0;
    }
    if (hdr.payload_size > 0) {
        buf = (unsigned char*)malloc(hdr.payload_size);
        if (!buf) {
            fclose(fp);
            return 0;
        }
        if (fread(buf, 1, hdr.payload_size, fp) != hdr.payload_size) {
            free(buf);
            fclose(fp);
            return 0;
        }
    }
    fclose(fp);

    if (cod_save_crc32(buf, hdr.payload_size) != hdr.payload_crc32) {
        free(buf);
        return 0;
    }
    *out_header = hdr;
    *out_payload = buf;
    *out_size = hdr.payload_size;
    return 1;
}

int cod_save_delete_file(const char* dir, const char* slot) {
    char path[1024];
    if (!build_save_path(dir, slot, path, sizeof(path))) return 0;
    return remove(path) == 0 ? 1 : 0;
}

static int cmp_entry_name(const void* a, const void* b) {
    const CodSaveEntry* ea = (const CodSaveEntry*)a;
    const CodSaveEntry* eb = (const CodSaveEntry*)b;
    const char* sa = ea->slot;
    const char* sb = eb->slot;
    while (*sa && *sb) {
        int ca = tolower((unsigned char)*sa++);
        int cb = tolower((unsigned char)*sb++);
        if (ca != cb) return ca - cb;
    }
    return (unsigned char)*sa - (unsigned char)*sb;
}

static int cmp_entry_date(const void* a, const void* b) {
    const CodSaveEntry* ea = (const CodSaveEntry*)a;
    const CodSaveEntry* eb = (const CodSaveEntry*)b;
    if (eb->header.timestamp > ea->header.timestamp) return 1;
    if (eb->header.timestamp < ea->header.timestamp) return -1;
    return cmp_entry_name(a, b);
}

static void try_add_entry(const char* dir, const char* filename,
                          CodSaveEntry* out_entries, int max_entries, int* count) {
    size_t n;
    char stem[64];
    CodSaveHeader hdr;
    if (*count >= max_entries || !filename) return;
    n = strlen(filename);
    if (n <= 4 || n - 4 >= sizeof(stem)) return;
    if (tolower((unsigned char)filename[n - 4]) != '.' ||
        tolower((unsigned char)filename[n - 3]) != 'h' ||
        tolower((unsigned char)filename[n - 2]) != 'x' ||
        tolower((unsigned char)filename[n - 1]) != 's')
        return;
    memcpy(stem, filename, n - 4);
    stem[n - 4] = '\0';
    if (!cod_save_sanitize_name(stem, out_entries[*count].slot, sizeof(out_entries[*count].slot)))
        return;
    if (!cod_save_read_header(dir, out_entries[*count].slot, &hdr)) return;
    out_entries[*count].header = hdr;
    (*count)++;
}

int cod_save_list(const char* dir, int sort_mode, CodSaveEntry* out_entries, int max_entries) {
    int count = 0;
    if (!dir || !dir[0] || !out_entries || max_entries <= 0) return 0;

#if defined(_WIN32)
    {
        char pattern[1040];
        WIN32_FIND_DATAA fd;
        HANDLE h;
        if (snprintf(pattern, sizeof(pattern), "%s/*.hxs", dir) >= (int)sizeof(pattern)) return 0;
        h = FindFirstFileA(pattern, &fd);
        if (h == INVALID_HANDLE_VALUE) return 0;
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                try_add_entry(dir, fd.cFileName, out_entries, max_entries, &count);
            }
        } while (FindNextFileA(h, &fd) && count < max_entries);
        FindClose(h);
    }
#else
    {
        DIR* d = opendir(dir);
        struct dirent* de;
        if (!d) return 0;
        while ((de = readdir(d)) != NULL && count < max_entries) {
            try_add_entry(dir, de->d_name, out_entries, max_entries, &count);
        }
        closedir(d);
    }
#endif

    if (count > 1) {
        qsort(out_entries, (size_t)count, sizeof(CodSaveEntry),
              sort_mode == COD_SAVE_SORT_NAME ? cmp_entry_name : cmp_entry_date);
    }
    return count;
}

void cod_save_format_label(const CodSaveEntry* entry, char* out, size_t cap) {
    time_t ts;
    struct tm tm_val;
    char date_buf[32];
    const char* name;
    if (!entry || !out || cap < 2) return;
    ts = (time_t)entry->header.timestamp;
    date_buf[0] = '\0';
#if defined(_WIN32)
    if (localtime_s(&tm_val, &ts) == 0) {
        strftime(date_buf, sizeof(date_buf), "%Y-%m-%d %H:%M", &tm_val);
    }
#else
    if (localtime_r(&ts, &tm_val) != NULL) {
        strftime(date_buf, sizeof(date_buf), "%Y-%m-%d %H:%M", &tm_val);
    }
#endif
    name = entry->header.title[0] ? entry->header.title : entry->slot;
    if (date_buf[0]) snprintf(out, cap, "%-24.24s %s", name, date_buf);
    else snprintf(out, cap, "%s", name);
}

int cod_save_find_latest(const char* dir, char* out_slot, size_t cap) {
    CodSaveEntry entries[64];
    int n;
    if (!out_slot || cap < 2) return 0;
    out_slot[0] = '\0';
    n = cod_save_list(dir, COD_SAVE_SORT_DATE, entries, 64);
    if (n <= 0) return 0;
    snprintf(out_slot, cap, "%s", entries[0].slot);
    return 1;
}
