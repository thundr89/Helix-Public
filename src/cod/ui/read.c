/*
 * CoD1 names for the shared menu reader.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "ui/read.h"

int ui_read(const void* data, size_t size, CodUiFile* out) {
    return iw_menu_read(data, size, out);
}

void ui_read_free(CodUiFile* file) {
    iw_menu_free(file);
}
