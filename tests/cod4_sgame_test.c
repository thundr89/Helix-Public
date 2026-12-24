/*
 * Unit tests for cod4_sgame.
 */
#include "helix/game/iserver_game.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxServerGame* helix_sgame_create(void);

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); g_failures++; } } while (0)

typedef struct MockEngine {
    char gametype[32];
    int ff_type;
    int last_final_dmg;
    int final_dmg_calls;
    hxSGPlayerState last_ps[8];
    int print_count;
} MockEngine;

static void m_print(hxSGEngine* eng, const char* msg) {
    MockEngine* m = (MockEngine*)eng;
    (void)msg;
    m->print_count++;
}
static const char* m_cvar_str(hxSGEngine* eng, const char* name) {
    MockEngine* m = (MockEngine*)eng;
    if (strcmp(name, "g_gametype") == 0) return m->gametype;
    return "";
}
static int m_cvar_int(hxSGEngine* eng, const char* name) {
    MockEngine* m = (MockEngine*)eng;
    if (strcmp(name, "scr_team_fftype") == 0) return m->ff_type;
    if (strcmp(name, "scr_tdm_scorelimit") == 0) return 30;
    if (strcmp(name, "scr_dm_scorelimit") == 0) return 15;
    if (strcmp(name, "scr_tdm_timelimit") == 0) return 10;
    return 0;
}
static void m_cvar_set(hxSGEngine* eng, const char* name, const char* val) {
    (void)eng; (void)name; (void)val;
}
static int m_fs_read(hxSGEngine* eng, const char* path, unsigned char** out, unsigned int* size) {
    (void)eng; (void)path; (void)out; (void)size;
    return 0;
}
static void m_fs_free(hxSGEngine* eng, unsigned char* buf) { (void)eng; free(buf); }
static int m_player_state(hxSGEngine* eng, int client, const hxSGPlayerState* st, hxSGPlayerState* out) {
    MockEngine* m = (MockEngine*)eng;
    (void)out;
    if (client >= 0 && client < 8 && st) m->last_ps[client] = *st;
    return 1;
}
static int m_player_damage_event(hxSGEngine* eng, const hxSGDamage* d, int is_final) {
    MockEngine* m = (MockEngine*)eng;
    if (is_final && d) {
        m->last_final_dmg = d->amount;
        m->final_dmg_calls++;
    }
    return 1;
}

int main(void) {
    MockEngine eng;
    hxSGImports imp;
    hxServerGame* sg;
    hxSGDamage d;

    memset(&eng, 0, sizeof(eng));
    strcpy(eng.gametype, "tdm");
    memset(&imp, 0, sizeof(imp));
    imp.api_version = HELIX_SGAME_API_VERSION;
    imp.print = m_print;
    imp.cvar_string = m_cvar_str;
    imp.cvar_int = m_cvar_int;
    imp.cvar_set = m_cvar_set;
    imp.fs_read = m_fs_read;
    imp.fs_free = m_fs_free;
    imp.player_state = m_player_state;
    imp.player_damage_event = m_player_damage_event;

    sg = helix_sgame_create();
    CHECK(sg != NULL);
    CHECK(sg->api_version == HELIX_SGAME_API_VERSION);
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mp_killhouse", 0);

    CHECK(sg->client_connect(sg, 0, "") == 0);
    CHECK(sg->client_connect(sg, 1, "") == 0);
    sg->client_begin(sg, 0);
    sg->client_begin(sg, 1);
    /* Auto-balance puts 0 on allies (2) and 1 on axis (1) */
    CHECK(eng.last_ps[0].team == 2);
    CHECK(eng.last_ps[1].team == 1);

    /* Menu response class change */
    CHECK(sg->client_command(sg, 0, "mr 1 sniper_mp,0") == 1);

    /* Friendly fire off: move client 1 to allies, damage blocked */
    CHECK(sg->client_command(sg, 1, "team allies") == 1);
    memset(&d, 0, sizeof(d));
    d.victim = 1; d.attacker = 0; d.amount = 40; d.hit_group = 1;
    CHECK(sg->player_damage_detail(sg, &d) == 1);
    CHECK(eng.final_dmg_calls == 0);

    /* Move client 1 back to axis -> headshot (40 * 1.4 = 56) + Stopping Power (56 * 1.4 = 78) */
    CHECK(sg->client_command(sg, 1, "team axis") == 1);
    CHECK(sg->player_damage_detail(sg, &d) == 1);
    CHECK(eng.final_dmg_calls == 1);
    CHECK(eng.last_final_dmg == 78);

    /* Clear perks on attacker -> pure headshot (40 * 1.4 = 56) */
    CHECK(sg->client_command(sg, 0, "perk clear") == 1);
    CHECK(sg->player_damage_detail(sg, &d) == 1);
    CHECK(eng.last_final_dmg == 56);

    /* Juggernaut on victim -> 56 * 0.75 = 42 */
    CHECK(sg->client_command(sg, 1, "perk juggernaut") == 1);
    CHECK(sg->player_damage_detail(sg, &d) == 1);
    CHECK(eng.last_final_dmg == 42);

    /* Melee knife -> instant kill 135 */
    d.means = "MOD_MELEE";
    CHECK(sg->player_damage_detail(sg, &d) == 1);
    CHECK(eng.last_final_dmg == 135);
    d.means = NULL;

    /* 3 kills -> score 30 -> hits TDM scorelimit 30 + UAV killstreak */
    sg->player_killed_detail(sg, &d);
    sg->player_killed_detail(sg, &d);
    sg->player_killed_detail(sg, &d);
    CHECK(eng.last_ps[0].score == 30);
    CHECK(eng.last_ps[1].deaths == 3);
    CHECK(sg->console_command(sg, "cod4_status") == 1);

    sg->shutdown(sg, 0);
    sg->destroy(sg);
    if (g_failures == 0) {
        printf("cod4_sgame_test: PASS\n");
        return 0;
    }
    fprintf(stderr, "cod4_sgame_test: %d failures\n", g_failures);
    return 1;
}
