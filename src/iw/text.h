/*
 * ASCII text helpers shared by format readers.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef IW_TEXT_H
#define IW_TEXT_H

#include <string.h>

#if defined(_MSC_VER)
#define iw_strcasecmp _stricmp
#define iw_strdup _strdup
#else
#include <strings.h>
#define iw_strcasecmp strcasecmp
#define iw_strdup strdup
#endif

#endif /* IW_TEXT_H */
