/*
 * CoD1 invisible surfaceparms for the shared shader reader.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "shader/read.h"

static const IwShaderRules* cod_shader_rules(void) {
    static const char* parms[] = {
        "nodraw", "caulk", "hint", "skip", "clusterportal", "areaportal", "portal"
    };
    static const IwShaderRules rules = {parms, 7};
    return &rules;
}

int shader_read(const void* data, size_t size, CodShaderFile* out) {
    return iw_shader_read(data, size, cod_shader_rules(), out);
}

void shader_read_free(CodShaderFile* file) {
    iw_shader_free(file);
}
