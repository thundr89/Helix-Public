/*
 * IW .shader text reader. One file holds many definitions.
 * Invisible surfaceparm names come from the game. NULL marks none.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#ifndef IW_SHADER_H
#define IW_SHADER_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IwShaderRules {
    const char* const* invisible_parms;
    int invisible_count;
} IwShaderRules;

typedef struct IwShader {
    char name[128];
    char skybox[128];
    char sunfile[128];
    char image[128];
    float alpha_test;
    float const_alpha;
    int env_map;
    int blend;
    int two_sided;
    int polygon_offset;
    int invisible;
    int has_uv_xform;
    float uv_xform[6];
    float uv_scroll[2];
    float uv_rotate;
    float uv_turb[4];
} IwShader;

typedef struct IwShaderFile {
    IwShader* shaders;
    int count;
} IwShaderFile;

int iw_shader_read(const void* data, size_t size, const IwShaderRules* rules, IwShaderFile* out);
void iw_shader_free(IwShaderFile* file);

#ifdef __cplusplus
}
#endif

#endif /* IW_SHADER_H */
