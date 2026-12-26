/*
 * Shared tamper-resistant subgame asset cache for Helix-Public plugins.
 * Stores translated Helix payloads in <subgame>/cache/<safe_key>.cache
 * with a sibling <safe_key>.cache.crc sidecar:
 *   v2 <tag_rev_hex> <source_crc_hex> <payload_crc_hex> <payload_size_u32>
 *
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef HXFS_CACHE_H
#define HXFS_CACHE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Build safe normalized path "<dir>/<safe_key>.cache". */
void hxfs_cache_path(const char* dir, const char* key, char* out, size_t cap);

/* Standard IEEE 802.3 CRC32 over memory buffer. */
unsigned int hxfs_cache_crc32(const void* data, size_t size);

/* Fast deterministic source fingerprint for an OS file (size + header/tail/stride CRC32).
 * Returns 1 on success, 0 on failure. */
int hxfs_cache_file_fingerprint(const char* os_path, unsigned int* out_crc);

/* Load a verified cache entry. Checks v2 sidecar (tag_rev, source_crc, payload_size)
 * and payload CRC32 (fast-pathing via session-verified table when size+mtime match,
 * or full CRC32 verification on first load / drift). Returns 1 on hit, 0 on miss/reject. */
int hxfs_cache_load(const char* dir, const char* key, unsigned int tag_rev,
                    unsigned int source_crc, unsigned char** out_buf,
                    unsigned int* out_size);

/* Atomically write a cache entry (.tmp -> rename) with dual-CRC sidecar.
 * Returns 1 on success, 0 on failure. */
int hxfs_cache_store(const char* dir, const char* key, unsigned int tag_rev,
                     unsigned int source_crc, const void* data,
                     unsigned int size);

/* Startup verification scan over <dir>: validates every .cache + .cache.crc pair,
 * records valid entries in the session-trusted table (path + size + mtime), and
 * purges corrupted or tampered pairs. Returns 1 if directory was scanned. */
int hxfs_cache_verify_dir(const char* dir, unsigned int* out_valid,
                          unsigned int* out_purged);

/* Acquire/release session lock file (<dir>/.helix_session.lock). */
void* hxfs_cache_session_lock(const char* dir);
void hxfs_cache_session_unlock(void* handle);

/* Open a read-only OS lock on an existing file (e.g., packed .iwd cache archive)
 * preventing external writes/deletes while held. */
void* hxfs_cache_lock_readonly(const char* file_path);
void hxfs_cache_unlock_readonly(void* handle);

/* Clear in-memory session-trusted table (used by tests). */
void hxfs_cache_reset_session(void);

#ifdef __cplusplus
}
#endif

#endif /* HXFS_CACHE_H */
