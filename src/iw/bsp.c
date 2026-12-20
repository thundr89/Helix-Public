/*
 * IW IBSP lump directory. Length then offset, little-endian.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "iw/bsp.h"

#define IW_BSP_IDENT 0x50534249u /* "IBSP" */

static unsigned int u32le(const unsigned char* p) {
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) |
           ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

int iw_bsp_valid(const void* data, size_t size, const IwBspRules* rules) {
    const unsigned char* p = (const unsigned char*)data;
    if (!data || size < 8) return 0;
    if (u32le(p) != IW_BSP_IDENT) return 0;
    if (!rules) return 1;
    if (rules->lump_count < 1 || size < 8u + (size_t)rules->lump_count * 8u) return 0;
    return u32le(p + 4) == rules->version;
}

int iw_bsp_read_lumps(const void* data, size_t size, const IwBspRules* rules,
                      IwBspLump* out, int out_cap) {
    const unsigned char* bytes = (const unsigned char*)data;
    int i;
    if (!rules || !out || out_cap < rules->lump_count || !iw_bsp_valid(data, size, rules)) return 0;
    for (i = 0; i < rules->lump_count; i++) {
        const unsigned char* p = bytes + 8 + i * 8;
        out[i].length = u32le(p);
        out[i].offset = u32le(p + 4);
    }
    return 1;
}
