/*
 * CoD1 Singleplayer savegame container, header, and directory storage.
 * Shared by hxfs_cod_sp (UI feeder / delete) and cod_sgame_sp (save / load).
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#ifndef COD_SAVEGAME_H
#define COD_SAVEGAME_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COD_SAVE_MAGIC   0x53435848u /* "HXCS" */
#define COD_SAVE_VERSION 1u
#define COD_SAVE_MAX_BYTES (16u * 1024u * 1024u)

enum {
    COD_SAVE_KIND_MANUAL    = 0,
    COD_SAVE_KIND_QUICKSAVE = 1,
    COD_SAVE_KIND_AUTOSAVE  = 2
};

enum {
    COD_SAVE_SORT_NAME = 0,
    COD_SAVE_SORT_DATE = 1
};

typedef struct CodSaveHeader {
    uint32_t magic;
    uint32_t version;
    int64_t  timestamp;       /* Unix epoch seconds */
    int32_t  kind;            /* COD_SAVE_KIND_* */
    int32_t  saved_time_ms;   /* Level simulation clock at save time */
    uint32_t payload_size;
    uint32_t payload_crc32;
    char     map[64];
    char     title[96];
    char     description[160];
} CodSaveHeader;

typedef struct CodSaveEntry {
    char          slot[64];   /* Sanitized file stem without .hxs */
    CodSaveHeader header;
} CodSaveEntry;

uint32_t cod_save_crc32(const unsigned char* data, size_t size);

/* Sanitizes a user or script save slot name into [A-Za-z0-9_-], max 48 chars.
 * Returns 1 on valid non-empty result, 0 if invalid/empty. */
int cod_save_sanitize_name(const char* raw, char* out, size_t cap);

/* Resolves the writable save directory from a direct save_dir hint or a host
 * cache_dir (replacing trailing "/cache" with "/save"). Fallback: "hxcod_sp/save". */
void cod_save_dir_resolve(const char* save_dir_hint, const char* cache_dir_hint,
                          char* out, size_t cap);

/* Atomically writes <dir>/<slot>.hxs (header + payload). Creates <dir> if needed. */
int cod_save_write_file(const char* dir, const char* slot,
                        const CodSaveHeader* header,
                        const unsigned char* payload, size_t payload_size);

/* Reads and validates only the fixed header of <dir>/<slot>.hxs. */
int cod_save_read_header(const char* dir, const char* slot, CodSaveHeader* out_header);

/* Reads and CRC-verifies <dir>/<slot>.hxs. Caller frees *out_payload with free(). */
int cod_save_read_file(const char* dir, const char* slot,
                       CodSaveHeader* out_header,
                       unsigned char** out_payload, size_t* out_size);

/* Deletes <dir>/<slot>.hxs. Returns 1 if removed, 0 otherwise. */
int cod_save_delete_file(const char* dir, const char* slot);

/* Lists valid .hxs saves in <dir>, sorted by COD_SAVE_SORT_NAME or COD_SAVE_SORT_DATE.
 * Returns entry count written (0..max_entries). */
int cod_save_list(const char* dir, int sort_mode, CodSaveEntry* out_entries, int max_entries);

/* Formats a compact human-readable label "Name   YYYY-MM-DD HH:MM" for UI listboxes. */
void cod_save_format_label(const CodSaveEntry* entry, char* out, size_t cap);

/* Finds the most recent save slot in <dir>. Returns 1 if found, 0 if none. */
int cod_save_find_latest(const char* dir, char* out_slot, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* COD_SAVEGAME_H */
