/*
 * cod4_cgame — Call of Duty 4: Modern Warfare client game module for Helix.
 *
 * Strictly consumes the public Helix SDK (iclient_game.h + icgame_controls.h)
 * to own CoD4 HUD presentation, class/team menu responses, and client commands.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "helix/game/iclient_game.h"
#include "helix/game/icgame_controls.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define COD4_CG_EXPORT __declspec(dllexport)
#else
#define COD4_CG_EXPORT __attribute__((visibility("default")))
#endif

typedef struct Cod4CGame {
    hxClientGame base;
    hxCGEngine* eng;
    hxCGImports* imp;
    int last_server_time_ms;
    char banner_text[128];
    int banner_until_ms;
} Cod4CGame;

static const hxCGControlImports* g_cod4_controls = NULL;

static void exec_host_cmd(Cod4CGame* g, const char* cmd) {
    if (!g || !g->eng || !cmd || !*cmd) return;
    if (g_cod4_controls && g_cod4_controls->execute_command) {
        g_cod4_controls->execute_command(g->eng, cmd);
    }
}

static void cod4_cg_init(hxClientGame* self, hxCGEngine* eng, hxCGImports* imp, int server_time_ms) {
    Cod4CGame* g = (Cod4CGame*)self;
    g->eng = eng;
    g->imp = imp;
    g->last_server_time_ms = server_time_ms;
    g->banner_text[0] = '\0';
    g->banner_until_ms = 0;
    if (imp && imp->cvar_set) {
        imp->cvar_set(eng, "ui_cod4_class", "assault");
    }
}

static void cod4_cg_shutdown(hxClientGame* self) {
    Cod4CGame* g = (Cod4CGame*)self;
    if (!g) return;
    g->banner_text[0] = '\0';
    g->banner_until_ms = 0;
}

static void cod4_cg_frame(hxClientGame* self, int server_time_ms) {
    Cod4CGame* g = (Cod4CGame*)self;
    if (!g || !g->imp) return;
    g->last_server_time_ms = server_time_ms;
    if (g->banner_text[0] && server_time_ms <= g->banner_until_ms && g->imp->add_hud_text) {
        g->imp->add_hud_text(g->eng, 220.0f, 84.0f, 1.1f, 0.95f, 0.92f, 0.72f, 1.0f, g->banner_text);
    }
}

static int cod4_cg_console_command(hxClientGame* self, const char* cmd) {
    Cod4CGame* g = (Cod4CGame*)self;
    if (!g || !cmd) return 0;

    if (strncmp(cmd, "cod4_class ", 11) == 0) {
        const char* cls = cmd + 11;
        char line[128];
        if (!*cls) return 0;
        if (g->imp && g->imp->cvar_set) g->imp->cvar_set(g->eng, "ui_cod4_class", cls);
        snprintf(line, sizeof(line), "class %s", cls);
        exec_host_cmd(g, line);
        snprintf(g->banner_text, sizeof(g->banner_text), "Class: %s", cls);
        g->banner_until_ms = g->last_server_time_ms + 2500;
        return 1;
    }
    if (strncmp(cmd, "cod4_team ", 10) == 0) {
        const char* team = cmd + 10;
        char line[128];
        if (!*team) return 0;
        snprintf(line, sizeof(line), "team %s", team);
        exec_host_cmd(g, line);
        snprintf(g->banner_text, sizeof(g->banner_text), "Team: %s", team);
        g->banner_until_ms = g->last_server_time_ms + 2500;
        return 1;
    }
    if (strncmp(cmd, "openscriptmenu ", 15) == 0) {
        /* Forward CoD4 openscriptmenu <menu> <response> to server as mr */
        const char* rest = cmd + 15;
        char line[160];
        if (!*rest) return 0;
        snprintf(line, sizeof(line), "mr %s", rest);
        exec_host_cmd(g, line);
        return 1;
    }
    return 0;
}

static void cod4_cg_key_event(hxClientGame* self, int key, int down) {
    (void)self; (void)key; (void)down;
}

static void cod4_cg_mouse_event(hxClientGame* self, int dx, int dy) {
    (void)self; (void)dx; (void)dy;
}

static void cod4_cg_destroy(hxClientGame* self) {
    free(self);
}

static void cod4_controls_init(void* cgame, const hxCGControlImports* imports) {
    (void)cgame;
    if (imports &&
        imports->struct_size >= offsetof(hxCGControlImports, execute_command) + sizeof(imports->execute_command)) {
        g_cod4_controls = imports;
    }
}

COD4_CG_EXPORT hxClientGame* helix_cgame_create(void) {
    Cod4CGame* g = (Cod4CGame*)calloc(1, sizeof(Cod4CGame));
    if (!g) return NULL;
    g->base.api_version = HELIX_CGAME_API_VERSION;
    g->base.init = cod4_cg_init;
    g->base.shutdown = cod4_cg_shutdown;
    g->base.frame = cod4_cg_frame;
    g->base.console_command = cod4_cg_console_command;
    g->base.key_event = cod4_cg_key_event;
    g->base.mouse_event = cod4_cg_mouse_event;
    g->base.destroy = cod4_cg_destroy;
    return &g->base;
}

COD4_CG_EXPORT const hxCGControls* helix_cgame_get_controls(unsigned int host_version,
                                                            unsigned int host_struct_size) {
    static const hxCGControls kControls = {
        HELIX_CGAME_CONTROLS_VERSION,
        (unsigned int)HELIX_CGAME_CONTROLS_V1_PREFIX_SIZE,
        0u,
        cod4_controls_init,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL,
        NULL
    };
    (void)host_version;
    (void)host_struct_size;
    return &kControls;
}
