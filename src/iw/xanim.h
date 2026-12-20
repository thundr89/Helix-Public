/*
 * IW animation identifier. Text export or a binary clip header.
 * No frames are decoded here.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef IW_XANIM_H
#define IW_XANIM_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum IwXanimKind {
    IW_XANIM_NONE = 0,
    IW_XANIM_TEXT = 1,
    IW_XANIM_BINARY = 2
} IwXanimKind;

IwXanimKind iw_xanim_identify(const void* data, size_t size);
int iw_xanim_binary_version(const void* data, size_t size);

#ifdef __cplusplus
}
#endif

#endif /* IW_XANIM_H */
