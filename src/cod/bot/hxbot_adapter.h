/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef HELIX_PUBLIC_HXBOT_ADAPTER_H
#define HELIX_PUBLIC_HXBOT_ADAPTER_H

#include "helix/ai/ibot_module.h"

typedef struct HxBotAdapter HxBotAdapter;

typedef struct HxBotFrame {
    hxBotObservation movement;
    hxBotCombatObservation combat;
    hxBotCommand move_result;
    hxBotCombatCommand combat_result;
    int forward, right, up, pitch, yaw, buttons;
} HxBotFrame;

HxBotAdapter* hxbot_adapter_open(void);
void hxbot_adapter_close(HxBotAdapter*);
void hxbot_adapter_detach(HxBotAdapter*, unsigned client);
void hxbot_adapter_begin(HxBotAdapter*);
int hxbot_adapter_stage(HxBotAdapter*, unsigned client, const HxBotFrame*);
int hxbot_adapter_tick(HxBotAdapter*, int time_ms);
const HxBotFrame* hxbot_adapter_result(const HxBotAdapter*, unsigned client);

#endif
