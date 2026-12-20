/*
 * CoD1 IBSP header. Version 59 and 33 lumps.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "bsp/read.h"

static const IwBspRules* cod_bsp_rules(void) {
    static const IwBspRules rules = {59u, BSP_LUMP_COUNT};
    return &rules;
}

int bsp_read_valid(const void* data, size_t size) {
    return iw_bsp_valid(data, size, cod_bsp_rules());
}

int bsp_read_lumps(const void* data, size_t size, BspLump out[BSP_LUMP_COUNT]) {
    return iw_bsp_read_lumps(data, size, cod_bsp_rules(), out, BSP_LUMP_COUNT);
}
