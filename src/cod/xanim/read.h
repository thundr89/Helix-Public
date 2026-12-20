/*
 * CoD1 xanim entry. The identifier lives in src/iw.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef XANIM_READ_H
#define XANIM_READ_H

#include "iw/xanim.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef IwXanimKind XanimKind;
#define XANIM_NONE IW_XANIM_NONE
#define XANIM_TEXT IW_XANIM_TEXT
#define XANIM_BINARY IW_XANIM_BINARY

XanimKind xanim_identify(const void* data, size_t size);
int xanim_binary_version(const void* data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* XANIM_READ_H */
