/*
 * CoD1 .shader entry. The reader lives in src/iw. This header keeps the
 * CoD1 names and the seven invisible surfaceparms.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#ifndef SHADER_READ_H
#define SHADER_READ_H

#include "iw/shader.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef IwShader CodShader;
typedef IwShaderFile CodShaderFile;

int shader_read(const void* data, size_t size, CodShaderFile* out);
void shader_read_free(CodShaderFile* file);

#ifdef __cplusplus
}
#endif

#endif /* SHADER_READ_H */
