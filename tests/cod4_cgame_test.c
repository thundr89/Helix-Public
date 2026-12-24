/*
 * Unit tests for cod4_cgame.
 */
#include "helix/game/iclient_game.h"
#include "helix/game/icgame_controls.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxClientGame* helix_cgame_create(void);
extern const hxCGControls* helix_cgame_get_controls(unsigned int host_version,
                                                    unsigned int host_struct_size);

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_failures++; } } while (0)

typedef struct MockCG {
    char last_cvar[64];
    char last_cvar_val[64];
    char last_hud[128];
    int hud_calls;
    char last_exec[128];
} MockCG;

static void m_cvar_set(hxCGEngine* eng, const char* name, const char* val) {
    MockCG* m = (MockCG*)eng;
    snprintf(m->last_cvar, sizeof(m->last_cvar), "%s", name);
    snprintf(m->last_cvar_val, sizeof(m->last_cvar_val), "%s", val);
}
static void m_add_hud(hxCGEngine* eng, float x, float y, float sc,
                      float r, float g, float b, float a, const char* text) {
    MockCG* m = (MockCG*)eng;
    (void)x; (void)y; (void)sc; (void)r; (void)g; (void)b; (void)a;
    snprintf(m->last_hud, sizeof(m->last_hud), "%s", text ? text : "");
    m->hud_calls++;
}
static void m_exec(void* eng, const char* cmd) {
    MockCG* m = (MockCG*)eng;
    snprintf(m->last_exec, sizeof(m->last_exec), "%s", cmd ? cmd : "");
}

int main(void) {
    MockCG mock;
    hxCGImports imp;
    const hxCGControls* ctrl;
    hxCGControlImports ctrl_imp;
    hxClientGame* cg;

    memset(&mock, 0, sizeof(mock));
    memset(&imp, 0, sizeof(imp));
    imp.api_version = HELIX_CGAME_API_VERSION;
    imp.cvar_set = m_cvar_set;
    imp.add_hud_text = m_add_hud;

    cg = helix_cgame_create();
    CHECK(cg != NULL);
    CHECK(cg->api_version == HELIX_CGAME_API_VERSION);

    ctrl = helix_cgame_get_controls(HELIX_CGAME_CONTROLS_VERSION, (unsigned int)sizeof(hxCGControls));
    CHECK(ctrl != NULL && ctrl->init != NULL);
    memset(&ctrl_imp, 0, sizeof(ctrl_imp));
    ctrl_imp.struct_size = sizeof(ctrl_imp);
    ctrl_imp.execute_command = m_exec;
    if (ctrl && ctrl->init) ctrl->init(cg, &ctrl_imp);

    cg->init(cg, (hxCGEngine*)&mock, &imp, 1000);
    CHECK(strcmp(mock.last_cvar, "ui_cod4_class") == 0);
    CHECK(strcmp(mock.last_cvar_val, "assault") == 0);

    CHECK(cg->console_command(cg, "cod4_class sniper") == 1);
    CHECK(strcmp(mock.last_exec, "class sniper") == 0);
    cg->frame(cg, 1500);
    CHECK(mock.hud_calls == 1);
    CHECK(strcmp(mock.last_hud, "Class: sniper") == 0);

    CHECK(cg->console_command(cg, "openscriptmenu team_marinesopfor allies") == 1);
    CHECK(strcmp(mock.last_exec, "mr team_marinesopfor allies") == 0);

    CHECK(cg->console_command(cg, "unknown_cmd") == 0);

    cg->shutdown(cg);
    cg->destroy(cg);
    if (g_failures == 0) {
        printf("cod4_cgame_test: PASS\n");
        return 0;
    }
    fprintf(stderr, "cod4_cgame_test: %d failures\n", g_failures);
    return 1;
}
