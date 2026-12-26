/*
 * Parsed-asset cache for hxfs_cod, backed by shared dual-CRC hxfs_cache.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "cache.h"
#include "../common/hxfs_cache.h"

/* 70: migrated to shared v2 dual-CRC tamper-resistant hxfs_cache in <subgame>/cache. */
#define COD_CACHE_REV 70u
#define COD_CACHE_TAG (0xC0D00000u + COD_CACHE_REV)

void cod_cache_path(const char* dir, const char* key, char* out, size_t cap) {
    hxfs_cache_path(dir, key, out, cap);
}

int cod_cache_load(const char* dir, const char* key, unsigned int checksum,
                   unsigned char** out, unsigned int* size) {
    return hxfs_cache_load(dir, key, COD_CACHE_TAG, checksum, out, size);
}

void cod_cache_store(const char* dir, const char* key, unsigned int checksum,
                     const void* data, unsigned int size) {
    (void)hxfs_cache_store(dir, key, COD_CACHE_TAG, checksum, data, size);
}
