#ifndef COD4_SETTINGS_H
#define COD4_SETTINGS_H

#include "helix/game/ihost_facade.h"

/* Copy one CoD4 setting name onto a host cvar. Values stay values. */
int cod4_apply_dvar(const hxPackService* pack, const char* destination, const char* source);

#endif
