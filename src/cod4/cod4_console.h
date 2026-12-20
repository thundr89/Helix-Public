#ifndef COD4_CONSOLE_H
#define COD4_CONSOLE_H

#include "helix/game/ihost_facade.h"

/* Registers setfromdvar and, when the host profile calls are present, the
 * CoD4 profile commands. An older host keeps setup successful. */
int cod4_register_console(const hxHostFacade* host);

#endif
