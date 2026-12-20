/*
 * CoD1 names for the shared menuDef reader in src/iw.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef UI_READ_H
#define UI_READ_H

#include "../iw/menu.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef IwMenuAction CodUiAction;
typedef IwMenuChoice CodUiChoice;
typedef IwMenuItem CodUiItem;
typedef IwMenuKey CodUiKey;
typedef IwMenu CodUiMenu;
typedef IwMenuFile CodUiFile;

/* Returns 0 when the text has no menuDef. */
int ui_read(const void* data, size_t size, CodUiFile* out);
void ui_read_free(CodUiFile* file);

#ifdef __cplusplus
}
#endif

#endif /* UI_READ_H */
