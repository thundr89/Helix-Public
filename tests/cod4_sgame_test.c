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
    int script_rules;
    int ui_ops[8];
    char ui_key[8][64];
    int ui_count;
    int weapon_gives;
    int precache_menus;
    int hidden_ents;
    int placed_spawns;
} MockEngine;

static void m_print(hxSGEngine* eng, const char* msg) {
    MockEngine* m = (MockEngine*)eng;
    (void)msg;
    m->print_count++;
}
static const char* m_cvar_str(hxSGEngine* eng, const char* name) {
    MockEngine* m = (MockEngine*)eng;
    if (strcmp(name, "g_gametype") == 0) return m->gametype[0] ? m->gametype : "dm";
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
    MockEngine* m = (MockEngine*)eng;
    if (name && val && !strcmp(name, "g_gametype"))
        snprintf(m->gametype, sizeof(m->gametype), "%s", val);
}
static int g_gsc_files;
static int m_fs_read(hxSGEngine* eng, const char* path, unsigned char** out, unsigned int* size) {
    static const char kCallback[] =
        "CodeCallback_StartGameType(){if(!isDefined(level.gametypestarted)||!level.gametypestarted){"
        "[[level.callbackStartGameType]]();level.gametypestarted=true;}}\n";
    static const char kDm[] =
        "main(){level.callbackStartGameType=::onStart;level.callbackPlayerConnect=::onConnect;}\n"
        "onStart(){assertEx(isString(\"dm\"),\"need string\");level.splitscreen=isSplitScreen();"
        "precacheMenu(\"team_marinesopfor\");level.rank=tableLookup(\"mp/ranktable.csv\",0,0,1);"
        "pts=getEntArray(\"mp_dm_spawn\",\"classname\");if(!pts.size)return;"
        "sp=pts[0];sp placeSpawnpoint();fwd=anglesToForward(sp.angles);resetTimeout();"
        "e=getEnt(\"script_brushmodel\",\"classname\");if(isDefined(e)){up=anglesToUp(e.angles);if(up[2]<0.5)return;e hide();e hidePart(\"tag_origin\");e setCanDamage(1);}"
        "setMapCenter((0,0,0));setGameEndTime(0);visionSetNight(\"default_night\");"
        "level.north=getNorthYaw();if(positionWouldTelefrag((0,0,0)))level.started=0;else level.started=1;}\n"
        "onConnect(){self stopShellShock();self stopRumble(\"damage_heavy\");self allowSpectateTeam(\"none\",1);"
        "self setRank(1,0);self updateDMScores();prof_begin(\"connect\");prof_end(\"connect\");"
        "if(self getStat(205)==0)return;kick(0);"
        "if(!isPlayer(self))return;self waittill(\"begin\");self openMenu(\"team_marinesopfor\");}\n";
    static const char kMap[] = "main(){level.mapready=1;}\n";
    const char* src = NULL;
    unsigned n;
    (void)eng;
    if (!g_gsc_files || !path || !out || !size) return 0;
    if (!strcmp(path, "maps/mp/gametypes/_callbacksetup.gsc")) src = kCallback;
    else if (!strcmp(path, "maps/mp/gametypes/dm.gsc")) src = kDm;
    else if (!strcmp(path, "maps/mp/mp_killhouse.gsc")) src = kMap;
    if (!src) return 0;
    n = (unsigned)strlen(src);
    *out = (unsigned char*)malloc(n + 1);
    if (!*out) return 0;
    memcpy(*out, src, n + 1);
    *size = n;
    return 1;
}
static void m_fs_free(hxSGEngine* eng, unsigned char* buf) { (void)eng; free(buf); }
static int m_player_state(hxSGEngine* eng, int client, const hxSGPlayerState* st, hxSGPlayerState* out) {
    MockEngine* m = (MockEngine*)eng;
    (void)out;
    if (client >= 0 && client < 8 && st) m->last_ps[client] = *st;
    return 1;
}
static int m_script_player_rules(hxSGEngine* eng, int enabled) {
    MockEngine* m = (MockEngine*)eng;
    m->script_rules = enabled;
    return 1;
}
static int m_player_ui(hxSGEngine* eng, int client, int operation, const char* key, const char* value) {
    MockEngine* m = (MockEngine*)eng;
    (void)client; (void)value;
    if (m->ui_count < 8) {
        m->ui_ops[m->ui_count] = operation;
        snprintf(m->ui_key[m->ui_count], sizeof(m->ui_key[0]), "%s", key ? key : "");
        m->ui_count++;
    }
    return 1;
}
static int m_player_weapon(hxSGEngine* eng, int client, int operation, int slot, const char* name, int value) {
    MockEngine* m = (MockEngine*)eng;
    (void)client; (void)slot; (void)name; (void)value;
    if (operation == HX_WEAPON_SLOT_SET) m->weapon_gives++;
    return 1;
}
static int m_precache_menu(hxSGEngine* eng, const char* name) {
    MockEngine* m = (MockEngine*)eng;
    (void)name;
    m->precache_menus++;
    return 1;
}
static void m_player_set_team(hxSGEngine* eng, int client, int team) {
    (void)eng; (void)client; (void)team;
}
static int m_entity_find(hxSGEngine* eng, const char* key, const char* value, int* ids, int capacity) {
    (void)eng;
    if (capacity > 0 && ids && key && value && !strcmp(key, "classname") && !strcmp(value, "script_brushmodel")) {
        ids[0] = 7;
        return 1;
    }
    /* Converted CoD4 maps keep the IW3 spawn class and store the Helix spawn
       class in source_classname, which is the inverse of the CoD1 remap. */
    if (capacity > 0 && ids && key && value && !strcmp(key, "classname") && !strcmp(value, "mp_dm_spawn")) {
        ids[0] = 11;
        return 1;
    }
    if (capacity > 0 && ids && key && value && !strcmp(key, "source_classname") && !strcmp(value, "mp_deathmatch_spawn")) {
        ids[0] = 11;
        return 1;
    }
    return 0;
}
static const char* m_entity_key(hxSGEngine* eng, int id, const char* key) {
    (void)eng;
    if (id == 11 && key && !strcmp(key, "classname")) return "mp_dm_spawn";
    if (id == 11 && key && !strcmp(key, "source_classname")) return "mp_deathmatch_spawn";
    if (id == 11 && key && !strcmp(key, "origin")) return "0 0 16";
    if (id == 11 && key && !strcmp(key, "angles")) return "0 90 0";
    if (id == 11 && key && !strcmp(key, "spawn_anchor")) return "1";
    if (id == 7 && key && !strcmp(key, "classname")) return "script_brushmodel";
    return "";
}
static int m_trace(hxSGEngine* eng, float sx, float sy, float sz, float ex, float ey, float ez,
                   float mins_x, float mins_y, float mins_z, float maxs_x, float maxs_y, float maxs_z,
                   int mask, float* frac, float* nx, float* ny, float* nz) {
    (void)eng; (void)sx; (void)sy; (void)sz; (void)ex; (void)ey; (void)ez;
    (void)mins_x; (void)mins_y; (void)mins_z; (void)maxs_x; (void)maxs_y; (void)maxs_z; (void)mask;
    if (frac) *frac = (ez < sz) ? 0.01f : 1.f;
    if (nx) *nx = 0;
    if (ny) *ny = 0;
    if (nz) *nz = 1;
    return 0;
}
static int m_spawn_anchor_origin(hxSGEngine* eng, int id, const float* feet, float* out) {
    MockEngine* m = (MockEngine*)eng;
    (void)id;
    if (feet) m->placed_spawns++;
    if (out) { out[0] = 0; out[1] = 0; out[2] = 16; }
    return 1;
}
static int m_entity_state(hxSGEngine* eng, int id, int visible, int linked) {
    MockEngine* m = (MockEngine*)eng;
    (void)id; (void)linked;
    if (visible == 0) m->hidden_ents++;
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

    /* Stock-script ownership: boot natives, start callback, team menu. */
    memset(&eng, 0, sizeof(eng));
    strcpy(eng.gametype, "ffa");
    g_gsc_files = 1;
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
    imp.script_player_rules = m_script_player_rules;
    imp.player_ui = m_player_ui;
    imp.player_weapon = m_player_weapon;
    imp.precache_menu = m_precache_menu;
    imp.player_set_team = m_player_set_team;
    imp.entity_find = m_entity_find;
    imp.entity_key = m_entity_key;
    imp.entity_state = m_entity_state;
    imp.trace = m_trace;
    imp.spawn_anchor_origin = m_spawn_anchor_origin;
    sg = helix_sgame_create();
    CHECK(sg != NULL);
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mp_killhouse", 0);
    CHECK(eng.precache_menus >= 1);
    CHECK(eng.hidden_ents >= 1);
    CHECK(eng.placed_spawns >= 1);
    CHECK(sg->client_connect(sg, 0, "") == 0);
    CHECK(eng.script_rules == 1);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 50);
    CHECK(eng.weapon_gives == 0);
    CHECK(eng.ui_count >= 1);
    CHECK(eng.ui_ops[eng.ui_count - 1] == 1);
    CHECK(strcmp(eng.ui_key[eng.ui_count - 1], "team_marinesopfor") == 0);
    sg->shutdown(sg, 0);
    sg->destroy(sg);
    g_gsc_files = 0;

    if (g_failures == 0) {
        printf("cod4_sgame_test: PASS\n");
        return 0;
    }
    fprintf(stderr, "cod4_sgame_test: %d failures\n", g_failures);
    return 1;
}
