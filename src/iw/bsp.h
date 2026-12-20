/*
 * IW IBSP lump directory. The game supplies the version and the lump count.
 * A NULL rules pointer only recognizes the IBSP ident.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef IW_BSP_H
#define IW_BSP_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IwBspRules {
    unsigned int version;
    int lump_count;
} IwBspRules;

typedef struct IwBspLump {
    unsigned int length;
    unsigned int offset;
} IwBspLump;

int iw_bsp_valid(const void* data, size_t size, const IwBspRules* rules);
int iw_bsp_read_lumps(const void* data, size_t size, const IwBspRules* rules,
                      IwBspLump* out, int out_cap);

#ifdef __cplusplus
}
#endif

#endif /* IW_BSP_H */
