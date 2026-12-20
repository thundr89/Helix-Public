/*
 * CoD1 names for the shared animation identifier.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "xanim/read.h"

XanimKind xanim_identify(const void* data, size_t size) {
    return iw_xanim_identify(data, size);
}

int xanim_binary_version(const void* data, size_t size) {
    return iw_xanim_binary_version(data, size);
}
