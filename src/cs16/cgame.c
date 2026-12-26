#include "helix/game/iclient_game.h"
#include "helix/game/icgame_controls.h"
#include "cs16_menu.h"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
  #define CS16_CG_EXPORT __declspec(dllexport)
#else
  #define CS16_CG_EXPORT __attribute__((visibility("default")))
#endif

typedef struct Cs16CGame {
    hxClientGame base;
    hxCGEngine* eng;
    hxCGImports* imp;
    uint32_t previous;
    int pending, expires, block_attack;
} Cs16CGame;

static const hxCGControlImports* s_controls;

static void exec_text(Cs16CGame* g, const char* text) {
    if (!g || !g->eng || !text || !s_controls || !s_controls->execute_command) return;
    s_controls->execute_command(g->eng, text);
}

static void cg_init(hxClientGame* self, hxCGEngine* eng, hxCGImports* imp, int server_time_ms) {
    Cs16CGame* g = (Cs16CGame*)self;
    (void)server_time_ms;
    g->eng = eng;
    g->imp = imp;
    g->pending = -1;
    g->previous = 0;
    g->block_attack = 0;
    if (imp && imp->cvar_set) imp->cvar_set(eng,"ui_cs16_pick","");
}

static void cg_shutdown(hxClientGame* self) { (void)self; }

static void cg_frame(hxClientGame* self, int server_time_ms) {
    (void)self;
    (void)server_time_ms;
}

static int cg_console(hxClientGame* self, const char* cmd) {
    Cs16CGame* g = (Cs16CGame*)self;
    const char* prefix = "cs16_menu ";
    if (!cmd || strncmp(cmd, prefix, strlen(prefix)) != 0) return 0;
    const char* page = cmd + strlen(prefix);
    const char* space = strchr(page, ' ');
    if (!space || space == page || !space[1] || strchr(space + 1, ' ')) return 0;
    char page_name[64];
    size_t page_len = (size_t)(space - page);
    if (page_len >= sizeof(page_name)) return 0;
    memcpy(page_name, page, page_len);
    page_name[page_len] = 0;
    Cs16MenuHit hit;
    if (!cs16_menu_key(page_name, space + 1, &hit)) return 0;
    char line[96];
    if (hit.buy) {
        snprintf(line, sizeof(line), "buy %s", hit.buy);
        exec_text(g, line);
    }
    if (hit.close_menu) {
        snprintf(line, sizeof(line), "close %s", hit.close_menu);
        exec_text(g, line);
    }
    if (hit.open_menu) {
        snprintf(line, sizeof(line), "open %s", hit.open_menu);
        exec_text(g, line);
    }
    return 1;
}

static void cg_key(hxClientGame* self, int key, int down) { (void)self; (void)key; (void)down; }
static void cg_mouse(hxClientGame* self, int dx, int dy) { (void)self; (void)dx; (void)dy; }

static void cg_destroy(hxClientGame* self) { free(self); }

static void controls_init(void* cgame, const hxCGControlImports* imports) {
    (void)cgame;
    if (imports && imports->struct_size >= offsetof(hxCGControlImports, execute_command) + sizeof(imports->execute_command))
        s_controls = imports;
}

/* Host button mapping in pmove.hpp. The three grenade variants share
 * key 4. Their ordinal travels only with a confirmed grenade request. */
enum { FIRE=1, PRIMARY=1<<5, SECONDARY=1<<6, GRENADES=1<<11,
       NEXT=1<<12, PREV=1<<13, KNIFE=1<<15, BOMB=1<<18 };
static const char* const inventory_vars[] = {
    "ui_cs16_slot1","ui_cs16_slot2","ui_cs16_slot3","ui_cs16_slot4",
    "ui_cs16_flash","ui_cs16_smoke","ui_cs16_carrier"
};
static const uint32_t slot_buttons[] = {
    PRIMARY,SECONDARY,KNIFE,GRENADES,GRENADES,GRENADES,BOMB
};

static void preview(Cs16CGame* g, int index, int now) {
    g->expires = now + 3000;
    if (g->pending == index) return;
    g->pending = index;
    char value[8] = "";
    if (index >= 0) snprintf(value,sizeof(value),"%d",index+1);
    g->imp->cvar_set(g->eng,"ui_cs16_pick",value);
    g->imp->cvar_set(g->eng,"ui_cs16_inv_show",index >= 0 ? "1" : "0");
}

static uint32_t filter_buttons(void* self, uint32_t buttons, uint32_t pulses,
                               int now, int captured) {
    Cs16CGame* g = (Cs16CGame*)self;
    if (!g || !g->imp || !g->imp->cvar_string || !g->imp->cvar_set) return buttons;
    const uint32_t selection = PRIMARY|SECONDARY|KNIFE|GRENADES|BOMB|NEXT|PREV;
    const uint32_t pressed = (buttons & ~g->previous) | pulses;
    g->previous = buttons;
    if (!(buttons & FIRE)) g->block_attack = 0;
    if (captured) {
        preview(g,-1,now);
        return buttons;
    }
    // Explicit slot commands (including lastinv) already specify the target.
    // Hardware selection keys and wheel input still use the preview.
    const uint32_t direct = pulses & (PRIMARY|SECONDARY|KNIFE|GRENADES|BOMB);
    if (direct) {
        preview(g, -1, now);
        if (buttons & FIRE) g->block_attack = 1;
        return (buttons & ~(selection|FIRE)) | direct;
    }
    buttons &= ~selection;
    if (g->pending < 0 && !(pressed & selection))
        return g->block_attack ? buttons & ~FIRE : buttons;

    int available = 0, current = -1;
    for (int i=0; i<7; ++i) {
        const char* value = g->imp->cvar_string(g->eng,inventory_vars[i]);
        if (!value || !*value || (i==6 && strcmp(value,"1"))) continue;
        available |= 1<<i;
        if (!strncmp(value,"sprites/hud/sel_",16)) current=i;
    }
    if (g->pending >= 0 && (now >= g->expires || !(available & (1<<g->pending))))
        preview(g,-1,now);
    if (pressed & selection) {
        const int wheel = (pressed & (NEXT|PREV)) != 0;
        const int direction = (pressed & PREV) ? -1 : 1;
        int start = g->pending >= 0 ? g->pending : current;
        if (!wheel && (g->pending < 3 || g->pending > 5)) start = -1;
        if (start < 0 && direction < 0) start = 0;
        for (int n=1; n<=7; ++n) {
            const int i = (start + direction*n + 7)%7;
            if ((available & (1<<i)) && (wheel || (pressed & slot_buttons[i]))) {
                preview(g,i,now);
                break;
            }
        }
    }
    if (g->pending >= 0 && (buttons & FIRE)) {
        g->block_attack = 1;
        if (pressed & FIRE) {
            const int i = g->pending;
            buttons |= slot_buttons[i];
            if (i>=3 && i<=5) buttons |= (uint32_t)(i-2)<<24;
            preview(g,-1,now);
        }
    }
    return g->block_attack ? buttons & ~FIRE : buttons;
}

static const hxCGControls kControls = {
    HELIX_CGAME_CONTROLS_VERSION,
    sizeof(hxCGControls),
    0,
    controls_init,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    NULL,
    filter_buttons
};

CS16_CG_EXPORT hxClientGame* helix_cgame_create(void) {
    Cs16CGame* g = (Cs16CGame*)calloc(1, sizeof(*g));
    if (!g) return NULL;
    g->base.api_version = HELIX_CGAME_API_VERSION;
    g->base.init = cg_init;
    g->base.shutdown = cg_shutdown;
    g->base.frame = cg_frame;
    g->base.console_command = cg_console;
    g->base.key_event = cg_key;
    g->base.mouse_event = cg_mouse;
    g->base.destroy = cg_destroy;
    return &g->base;
}

CS16_CG_EXPORT const hxCGControls* helix_cgame_get_controls(unsigned int host_version, unsigned int host_struct_size) {
    if (host_version != HELIX_CGAME_CONTROLS_VERSION || host_struct_size < HELIX_CGAME_CONTROLS_V1_PREFIX_SIZE)
        return NULL;
    return &kControls;
}
