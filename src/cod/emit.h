/*
 * CoD names for the shared text buffer in src/iw.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef COD_EMIT_H
#define COD_EMIT_H

#include "../iw/emit.h"

typedef IwEmit CodEmit;
#define cod_emit_init iw_emit_init
#define cod_emit_add iw_emit_add
#define cod_emit_fmt iw_emit_fmt
#define cod_emit_take iw_emit_take
#define cod_emit_free iw_emit_free

#endif /* COD_EMIT_H */
