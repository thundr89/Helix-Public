/*
 * Unit & integration tests for hxcod_sp savegame/loadgame/quicksave/quickload
 * and full GSC VM binary serialization.
 */
#include "savegame.h"
#include "gsc/vm.h"
#include "helix/game/iserver_game.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_fails++; \
    } \
} while (0)

static void test_sanitize_and_storage(const char* dir) {
    char clean[64];
    CodSaveHeader hdr, out_hdr;
    unsigned char payload[64];
    unsigned char* loaded = NULL;
    size_t loaded_sz = 0;
    CodSaveEntry entries[8];
    int i, n;

    CHECK(cod_save_sanitize_name("quicksave", clean, sizeof(clean)) && strcmp(clean, "quicksave") == 0);
    CHECK(cod_save_sanitize_name("  My Save 01! ", clean, sizeof(clean)) && strcmp(clean, "My_Save_01") == 0);
    CHECK(!cod_save_sanitize_name("", clean, sizeof(clean)));
    CHECK(!cod_save_sanitize_name("...", clean, sizeof(clean)));
    CHECK(!cod_save_sanitize_name("CON", clean, sizeof(clean)));
    CHECK(!cod_save_sanitize_name("nul", clean, sizeof(clean)));

    for (i = 0; i < (int)sizeof(payload); ++i) payload[i] = (unsigned char)(i * 7 + 3);

    memset(&hdr, 0, sizeof(hdr));
    hdr.timestamp = 1700000100;
    hdr.kind = COD_SAVE_KIND_MANUAL;
    hdr.saved_time_ms = 12345;
    snprintf(hdr.map, sizeof(hdr.map), "pathfinder");
    snprintf(hdr.title, sizeof(hdr.title), "Bunker Entry");
    snprintf(hdr.description, sizeof(hdr.description), "Defend the drop zone");

    CHECK(cod_save_write_file(dir, "slot_a", &hdr, payload, sizeof(payload)));
    CHECK(cod_save_read_header(dir, "slot_a", &out_hdr));
    CHECK(strcmp(out_hdr.map, "pathfinder") == 0);
    CHECK(strcmp(out_hdr.title, "Bunker Entry") == 0);
    CHECK(out_hdr.saved_time_ms == 12345);

    CHECK(cod_save_read_file(dir, "slot_a", &out_hdr, &loaded, &loaded_sz));
    CHECK(loaded_sz == sizeof(payload));
    CHECK(loaded && memcmp(loaded, payload, sizeof(payload)) == 0);
    free(loaded); loaded = NULL;

    /* Second save with newer timestamp */
    hdr.timestamp = 1700000200;
    hdr.kind = COD_SAVE_KIND_QUICKSAVE;
    snprintf(hdr.title, sizeof(hdr.title), "Quicksave (pathfinder)");
    CHECK(cod_save_write_file(dir, "quicksave", &hdr, payload, sizeof(payload)));

    /* Sort by date (newest first) */
    n = cod_save_list(dir, COD_SAVE_SORT_DATE, entries, 8);
    CHECK(n == 2);
    CHECK(strcmp(entries[0].slot, "quicksave") == 0);
    CHECK(strcmp(entries[1].slot, "slot_a") == 0);

    /* Sort by name */
    n = cod_save_list(dir, COD_SAVE_SORT_NAME, entries, 8);
    CHECK(n == 2);
    CHECK(strcmp(entries[0].slot, "quicksave") == 0);
    CHECK(strcmp(entries[1].slot, "slot_a") == 0);

    CHECK(cod_save_find_latest(dir, clean, sizeof(clean)));
    CHECK(strcmp(clean, "quicksave") == 0);

    /* Corrupt a byte in slot_a and ensure CRC32 rejects it */
    {
        char path[512];
        FILE* fp;
        snprintf(path, sizeof(path), "%s/slot_a.hxs", dir);
        fp = fopen(path, "r+b");
        CHECK(fp != NULL);
        if (fp) {
            fseek(fp, 360, SEEK_SET);
            fputc(0xFF, fp);
            fclose(fp);
        }
        CHECK(!cod_save_read_file(dir, "slot_a", &out_hdr, &loaded, &loaded_sz));
        CHECK(loaded == NULL);
    }

    CHECK(cod_save_delete_file(dir, "slot_a"));
    CHECK(cod_save_delete_file(dir, "quicksave"));
    CHECK(cod_save_list(dir, COD_SAVE_SORT_DATE, entries, 8) == 0);
}

static void test_vm_serialization(void) {
    static const char script[] =
        "timer_worker() {\n"
        "    wait(2.0);\n"
        "    level.timer_done = 1;\n"
        "}\n"
        "event_worker() {\n"
        "    level waittill(\"door_open\", code);\n"
        "    level.event_done = code;\n"
        "}\n"
        "main() {\n"
        "    level.score = 77;\n"
        "    level.tag = \"alpha\";\n"
        "    level.arr = [];\n"
        "    level.arr[0] = 10;\n"
        "    level.arr[\"key\"] = 99;\n"
        "    level.timer_done = 0;\n"
        "    level.event_done = 0;\n"
        "    thread timer_worker();\n"
        "    thread event_worker();\n"
        "}\n";

    GscHost host;
    GscRuntime *r1, *r2;
    unsigned char* blob = NULL;
    size_t blob_sz = 0;
    int val = 0;
    GscArgument arg, out_arg;

    memset(&host, 0, sizeof(host));
    r1 = gsc_runtime_create(&host);
    CHECK(r1 != NULL);
    CHECK(gsc_runtime_start(r1, "maps/test.gsc", script, sizeof(script) - 1, "main", -1));
    gsc_runtime_tick(r1, 500, 10000);

    CHECK(gsc_runtime_level_int(r1, "score", &val) && val == 77);
    CHECK(gsc_runtime_level_int(r1, "timer_done", &val) && val == 0);
    CHECK(gsc_runtime_threads(r1) == 2);

    /* Serialize live VM with 2 sleeping/waiting threads */
    CHECK(gsc_runtime_serialize(r1, &blob, &blob_sz));
    CHECK(blob != NULL && blob_sz > 64);

    /* Restore into a brand-new runtime */
    r2 = gsc_runtime_create(&host);
    CHECK(r2 != NULL);
    CHECK(gsc_runtime_deserialize(r2, blob, blob_sz));
    CHECK(gsc_runtime_threads(r2) == 2);
    CHECK(gsc_runtime_level_int(r2, "score", &val) && val == 77);
    CHECK(gsc_runtime_get_entity_value(r2, -1, "arr", "key", &out_arg) && out_arg.kind == 1 && out_arg.integer == 99);

    /* Rebase time from 500ms to 100ms; 2000ms wait started at 500 -> remaining 2000ms -> wakes at 2100ms */
    gsc_runtime_rebase_time(r2, 100);
    gsc_runtime_tick(r2, 1500, 10000);
    CHECK(gsc_runtime_level_int(r2, "timer_done", &val) && val == 0);
    gsc_runtime_tick(r2, 2200, 10000);
    CHECK(gsc_runtime_level_int(r2, "timer_done", &val) && val == 1);

    /* Wake waittill thread with payload */
    memset(&arg, 0, sizeof(arg));
    arg.kind = 1;
    arg.integer = 42;
    gsc_runtime_notify(r2, -1, "door_open", &arg, 1);
    gsc_runtime_tick(r2, 2250, 10000);
    CHECK(gsc_runtime_level_int(r2, "event_done", &val) && val == 42);
    CHECK(gsc_runtime_threads(r2) == 0);

    /* Truncated blob must fail cleanly without corrupting r2 */
    CHECK(!gsc_runtime_deserialize(r2, blob, blob_sz / 2));
    CHECK(gsc_runtime_level_int(r2, "event_done", &val) && val == 42);

    free(blob);
    gsc_runtime_destroy(r1);
    gsc_runtime_destroy(r2);
}

/* ---- End-to-end cod_sgame_sp quicksave / quickload / autosave test ---- */

typedef struct MockCvar { char k[64], v[256]; } MockCvar;

typedef struct MockEng {
    MockCvar cvars[128];
    int ncvars;
    int time_ms;
    char requested_map[64];
    int request_map_calls;
    hxSGPlayerState player;
    char weapons[4][64];
    int clips[4], stocks[4];
    char active_weapon[64];
    int last_ui_op;
    char last_ui_msg[128];
} MockEng;

static const char* m_cvar_get(hxSGEngine* e, const char* name) {
    MockEng* m = (MockEng*)e;
    int i;
    for (i = 0; i < m->ncvars; ++i)
        if (strcmp(m->cvars[i].k, name) == 0) return m->cvars[i].v;
    return "";
}

static void m_cvar_set(hxSGEngine* e, const char* name, const char* val) {
    MockEng* m = (MockEng*)e;
    int i;
    for (i = 0; i < m->ncvars; ++i) {
        if (strcmp(m->cvars[i].k, name) == 0) {
            snprintf(m->cvars[i].v, sizeof(m->cvars[i].v), "%s", val ? val : "");
            return;
        }
    }
    if (m->ncvars < 128) {
        snprintf(m->cvars[m->ncvars].k, sizeof(m->cvars[0].k), "%s", name);
        snprintf(m->cvars[m->ncvars].v, sizeof(m->cvars[0].v), "%s", val ? val : "");
        m->ncvars++;
    }
}

static int m_fs_read(hxSGEngine* e, const char* path, unsigned char** out, unsigned int* size) {
    static const char map_gsc[] =
        "checkpoint_worker() {\n"
        "    wait(1.0);\n"
        "    level.after_wait = 1;\n"
        "}\n"
        "main() {\n"
        "    level.mission_step = 3;\n"
        "    level.after_wait = 0;\n"
        "    saveGame(1, \"Bridge Checkpoint\", \"levelshots/autosave/test1\");\n"
        "    thread checkpoint_worker();\n"
        "}\n";
    (void)e;
    if (strcmp(path, "rawgsc/maps/mock_sp.gsc") == 0 || strcmp(path, "maps/mock_sp.gsc") == 0) {
        unsigned char* copy = (unsigned char*)malloc(sizeof(map_gsc));
        if (!copy) return 0;
        memcpy(copy, map_gsc, sizeof(map_gsc));
        *out = copy;
        *size = (unsigned int)(sizeof(map_gsc) - 1);
        return 1;
    }
    if (strcmp(path, "rawgsc/maps/mock_entstate.gsc") == 0 || strcmp(path, "maps/mock_entstate.gsc") == 0) {
        static const char es_gsc[] =
            "#using_animtree(\"fixture\");\n"
            "main() {\n"
            "    tok = getcvar(\"test_save_token\");\n"
            "    if (tok != \"SAVED_V3_OK\") return;\n"
            "    m = spawn(\"script_model\", (10, 20, 30));\n"
            "    m attach(\"xmodel/head_saved\", \"bip01_head\");\n"
            "    m makeFakeAI();\n"
            "    m setFlaggedAnimKnobRestart(\"body_act\", %probe_burst, 1, 0.1, 1);\n"
            "    m setFlaggedAnimKnobRestart(\"animscript faceanim\", %probe_face, 1, 0.1, 1);\n"
            "    wait(0.5);\n"
            "    t = \"<undef>\";\n"
            "    if (isdefined(m.team)) t = m.team;\n"
            "    setcvar(\"es_after_sz\", m getAttachSize());\n"
            "    setcvar(\"es_after_mdl\", m getAttachModelName(0));\n"
            "    setcvar(\"es_after_tag\", m getAttachTagName(0));\n"
            "    setcvar(\"es_after_ai\", isAI(m));\n"
            "    setcvar(\"es_after_sent\", isSentient(m));\n"
            "    setcvar(\"es_after_alive\", isAlive(m));\n"
            "    setcvar(\"es_after_team\", t);\n"
            "}\n";
        unsigned char* copy = (unsigned char*)malloc(sizeof(es_gsc));
        if (!copy) return 0;
        memcpy(copy, es_gsc, sizeof(es_gsc));
        *out = copy;
        *size = (unsigned int)(sizeof(es_gsc) - 1);
        return 1;
    }
    if (strcmp(path, "rawgsc/maps/mock_notifies.gsc") == 0 || strcmp(path, "maps/mock_notifies.gsc") == 0) {
        static const char nf_gsc[] =
            "#using_animtree(\"fixture\");\n"
            "watch_last(tok) {\n"
            "    self waittillmatch(\"body_act\", \"n63\");\n"
            "    setcvar(\"notifies_reloaded_token\", tok);\n"
            "}\n"
            "main() {\n"
            "    tok = getcvar(\"test_save_token\");\n"
            "    if (tok != \"SAVED_2049_OK\") return;\n"
            "    for (i = 0; i < 33; i++) {\n"
            "        e = spawn(\"script_origin\", (0, 0, 0));\n"
            "        if (i == 32) e thread watch_last(tok);\n"
            "        e setFlaggedAnimKnobRestart(\"body_act\", %probe_burst, 1, 0.1, 1);\n"
            "    }\n"
            "}\n";
        unsigned char* copy = (unsigned char*)malloc(sizeof(nf_gsc));
        if (!copy) return 0;
        memcpy(copy, nf_gsc, sizeof(nf_gsc));
        *out = copy;
        *size = (unsigned int)(sizeof(nf_gsc) - 1);
        return 1;
    }
    if (strcmp(path, "rawgsc/maps/mock_switch.gsc") == 0 || strcmp(path, "maps/mock_switch.gsc") == 0) {
        static const char sw_gsc[] =
            "watch_detour(detour) {\n"
            "    for (;;) {\n"
            "        self waittill(\"reached_node\", n);\n"
            "        if (n == detour) { setcvar(\"detour_reached\", \"1\"); return; }\n"
            "    }\n"
            "}\n"
            "main() {\n"
            "    v = getent(\"veh0\", \"targetname\");\n"
            "    vn0 = getvehiclenode(\"vn0\", \"targetname\");\n"
            "    vn1 = getvehiclenode(\"vn1\", \"targetname\");\n"
            "    vn_detour = getvehiclenode(\"vn_detour\", \"targetname\");\n"
            "    v thread watch_detour(vn_detour);\n"
            "    v attachPath(vn0);\n"
            "    v setSwitchNode(vn1, vn_detour);\n"
            "    v startPath();\n"
            "}\n";
        unsigned char* copy = (unsigned char*)malloc(sizeof(sw_gsc));
        if (!copy) return 0;
        memcpy(copy, sw_gsc, sizeof(sw_gsc));
        *out = copy;
        *size = (unsigned int)(sizeof(sw_gsc) - 1);
        return 1;
    }
    return 0;
}

static void m_fs_free(hxSGEngine* e, unsigned char* buf) { (void)e; free(buf); }
static int m_time(hxSGEngine* e) { return ((MockEng*)e)->time_ms; }

static int m_player_state(hxSGEngine* e, int client, const hxSGPlayerState* in, hxSGPlayerState* out) {
    MockEng* m = (MockEng*)e;
    (void)client;
    if (in) {
        if (in->mask & HX_PLAYER_ORIGIN) memcpy(m->player.origin, in->origin, sizeof(m->player.origin));
        if (in->mask & HX_PLAYER_ANGLES) memcpy(m->player.angles, in->angles, sizeof(m->player.angles));
        if (in->mask & HX_PLAYER_HEALTH) m->player.health = in->health;
        if (in->mask & HX_PLAYER_TEAM) m->player.team = in->team;
        if (in->mask & HX_PLAYER_VIEW_VARIANT) m->player.view_variant = in->view_variant;
    }
    if (out) *out = m->player;
    return 1;
}

static void m_take_weapons(hxSGEngine* e, int client) {
    MockEng* m = (MockEng*)e;
    (void)client;
    memset(m->weapons, 0, sizeof(m->weapons));
    memset(m->clips, 0, sizeof(m->clips));
    memset(m->stocks, 0, sizeof(m->stocks));
    m->active_weapon[0] = '\0';
}

static void m_give_weapon(hxSGEngine* e, int client, const char* name) {
    MockEng* m = (MockEng*)e;
    int i;
    (void)client;
    if (!name || !name[0]) return;
    for (i = 0; i < 4; ++i) {
        if (!m->weapons[i][0]) {
            snprintf(m->weapons[i], sizeof(m->weapons[i]), "%s", name);
            if (!m->active_weapon[0]) snprintf(m->active_weapon, sizeof(m->active_weapon), "%s", name);
            return;
        }
    }
}

static const char* m_weapon_name(hxSGEngine* e, int client, int slot) {
    MockEng* m = (MockEng*)e;
    (void)client;
    if (slot == -1) return m->active_weapon;
    if (slot >= 0 && slot < 4) return m->weapons[slot];
    return "";
}

static int m_weapon_op(hxSGEngine* e, int client, int op, int slot, const char* name, int value) {
    MockEng* m = (MockEng*)e;
    (void)client;
    if (op == HX_WEAPON_GET_CLIP && slot >= 0 && slot < 4) return m->clips[slot];
    if (op == HX_WEAPON_GET_STOCK && slot >= 0 && slot < 4) return m->stocks[slot];
    if (op == HX_WEAPON_SET_CLIP && slot >= 0 && slot < 4) { m->clips[slot] = value; return 1; }
    if (op == HX_WEAPON_SET_STOCK && slot >= 0 && slot < 4) { m->stocks[slot] = value; return 1; }
    if (op == HX_WEAPON_SWITCH && name) { snprintf(m->active_weapon, sizeof(m->active_weapon), "%s", name); return 1; }
    return 0;
}

static int m_request_map(hxSGEngine* e, const char* map) {
    MockEng* m = (MockEng*)e;
    snprintf(m->requested_map, sizeof(m->requested_map), "%s", map ? map : "");
    m->request_map_calls++;
    return 1;
}

static int m_player_ui(hxSGEngine* e, int client, int op, const char* key, const char* val) {
    MockEng* m = (MockEng*)e;
    (void)client; (void)val;
    m->last_ui_op = op;
    snprintf(m->last_ui_msg, sizeof(m->last_ui_msg), "%s", key ? key : "");
    return 1;
}

extern hxServerGame* helix_sgame_create(void);

static void test_sgame_quicksave_quickload(const char* dir) {
    MockEng eng;
    hxSGImports imp;
    hxServerGame* sg;
    CodSaveHeader hdr;

    memset(&eng, 0, sizeof(eng));
    memset(&imp, 0, sizeof(imp));
    imp.api_version = HELIX_SGAME_API_VERSION;
    imp.cvar_string = m_cvar_get;
    imp.cvar_set = m_cvar_set;
    imp.fs_read = m_fs_read;
    imp.fs_free = m_fs_free;
    imp.level_time_ms = m_time;
    imp.player_state = m_player_state;
    imp.player_take_weapons = m_take_weapons;
    imp.player_give_weapon = m_give_weapon;
    imp.player_weapon_name = m_weapon_name;
    imp.player_weapon = m_weapon_op;
    imp.request_map = m_request_map;
    imp.player_ui = m_player_ui;

    m_cvar_set((hxSGEngine*)&eng, "ui_sp_save_dir", dir);

    sg = helix_sgame_create();
    CHECK(sg != NULL);

    /* Init map -> GSC main runs saveGame(1, "Bridge Checkpoint", ...) */
    eng.time_ms = 100;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_sp", 0);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 100);

    /* Verify GSC autosave was written! */
    CHECK(cod_save_read_header(dir, "autosave_mock_sp_1", &hdr));
    CHECK(strcmp(hdr.map, "mock_sp") == 0);
    CHECK(hdr.kind == COD_SAVE_KIND_AUTOSAVE);

    /* Set distinct player position, health, and weapons, then quicksave */
    eng.player.origin[0] = 512.5f; eng.player.origin[1] = -256.25f; eng.player.origin[2] = 64.0f;
    eng.player.angles[0] = 5.0f; eng.player.angles[1] = 135.0f;
    eng.player.health = 73;
    snprintf(eng.weapons[0], sizeof(eng.weapons[0]), "m1carbine");
    eng.clips[0] = 11; eng.stocks[0] = 45;
    snprintf(eng.weapons[1], sizeof(eng.weapons[1]), "colt");
    eng.clips[1] = 5; eng.stocks[1] = 21;
    snprintf(eng.active_weapon, sizeof(eng.active_weapon), "colt");

    eng.time_ms = 300;
    sg->run_frame(sg, 300);
    CHECK(sg->console_command(sg, "quicksave") == 1);
    CHECK(strcmp(eng.last_ui_msg, "Game Saved") == 0);
    CHECK(cod_save_read_header(dir, "quicksave", &hdr));
    CHECK(hdr.kind == COD_SAVE_KIND_QUICKSAVE);

    /* Mutate player state & trigger quickload */
    eng.player.origin[0] = 0.f; eng.player.origin[1] = 0.f; eng.player.origin[2] = 0.f;
    eng.player.health = 10;
    m_take_weapons((hxSGEngine*)&eng, 0);
    CHECK(sg->console_command(sg, "quickload") == 1);
    CHECK(eng.request_map_calls == 1);
    CHECK(strcmp(eng.requested_map, "mock_sp") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "ui_sp_pending_load"), "quicksave") == 0);

    /* Simulate engine map reload -> sg_init + sg_begin + sg_frame applies pending load */
    sg->shutdown(sg, 0);
    eng.time_ms = 50;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_sp", 0);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 50);

    CHECK(strcmp(eng.last_ui_msg, "Game Loaded") == 0);
    CHECK(fabsf(eng.player.origin[0] - 512.5f) < 0.01f);
    CHECK(fabsf(eng.player.origin[1] - (-256.25f)) < 0.01f);
    CHECK(fabsf(eng.player.origin[2] - 64.0f) < 0.01f);
    CHECK(eng.player.health == 73);
    CHECK(strcmp(eng.weapons[0], "m1carbine") == 0 && eng.clips[0] == 11 && eng.stocks[0] == 45);
    CHECK(strcmp(eng.weapons[1], "colt") == 0 && eng.clips[1] == 5 && eng.stocks[1] == 21);
    CHECK(strcmp(eng.active_weapon, "colt") == 0);

    /* loadgame_continue loads last save */
    CHECK(sg->console_command(sg, "loadgame_continue") == 1);
    CHECK(eng.request_map_calls == 2);

    sg->shutdown(sg, 0);
    sg->destroy(sg);
    cod_save_delete_file(dir, "quicksave");
    cod_save_delete_file(dir, "autosave_mock_sp_1");
}

static float g_sw_veh_pos[3];
static int sw_find(hxSGEngine* e, const char* key, const char* val, int* ids, int cap) {
    int n = 0; (void)e;
    if (!key[0]) { int all[5] = {230,231,232,233,234}; for (int i=0;i<5 && n<cap;++i) ids[n++]=all[i]; return n; }
    if (!strcmp(key,"targetname") && !strcmp(val,"veh0")) { if (n<cap) ids[n++]=230; return n; }
    if (!strcmp(key,"targetname") && !strcmp(val,"vn0")) { if (n<cap) ids[n++]=231; return n; }
    if (!strcmp(key,"targetname") && !strcmp(val,"vn1")) { if (n<cap) ids[n++]=232; return n; }
    if (!strcmp(key,"targetname") && !strcmp(val,"vn_orig")) { if (n<cap) ids[n++]=233; return n; }
    if (!strcmp(key,"targetname") && !strcmp(val,"vn_detour")) { if (n<cap) ids[n++]=234; return n; }
    return 0;
}
static const char* sw_key(hxSGEngine* e, int id, const char* key) {
    (void)e;
    if (id==230) { if (!strcmp(key,"classname")) return "script_vehicle"; if (!strcmp(key,"targetname")) return "veh0"; if (!strcmp(key,"origin")) return "0 0 0"; }
    if (id==231) { if (!strcmp(key,"classname")) return "info_vehicle_node"; if (!strcmp(key,"targetname")) return "vn0"; if (!strcmp(key,"target")) return "vn1"; if (!strcmp(key,"speed")) return "10"; if (!strcmp(key,"origin")) return "0 0 0"; }
    if (id==232) { if (!strcmp(key,"classname")) return "info_vehicle_node"; if (!strcmp(key,"targetname")) return "vn1"; if (!strcmp(key,"target")) return "vn_orig"; if (!strcmp(key,"speed")) return "50"; if (!strcmp(key,"origin")) return "100 0 0"; }
    if (id==233) { if (!strcmp(key,"classname")) return "info_vehicle_node"; if (!strcmp(key,"targetname")) return "vn_orig"; if (!strcmp(key,"origin")) return "200 0 0"; }
    if (id==234) { if (!strcmp(key,"classname")) return "info_vehicle_node"; if (!strcmp(key,"targetname")) return "vn_detour"; if (!strcmp(key,"origin")) return "100 200 0"; }
    return "";
}
static int sw_transform(hxSGEngine* e, int id, const float* pos, const float* ang, float* out_pos, float* out_ang) {
    (void)e; (void)ang;
    if (id == 230) {
        if (pos) memcpy(g_sw_veh_pos, pos, sizeof(g_sw_veh_pos));
        if (out_pos) memcpy(out_pos, g_sw_veh_pos, sizeof(g_sw_veh_pos));
        if (out_ang) { out_ang[0]=out_ang[1]=out_ang[2]=0.f; }
        return 1;
    }
    if (id >= 231 && id <= 234) {
        if (out_pos) {
            out_pos[0] = id==231?0.f : id==232?100.f : id==233?200.f : 100.f;
            out_pos[1] = id==234?200.f : 0.f;
            out_pos[2] = 0.f;
        }
        if (out_ang) { out_ang[0]=out_ang[1]=out_ang[2]=0.f; }
        return 1;
    }
    return 0;
}
static void test_sgame_switch_node_save_reload(const char* dir) {
    MockEng eng; hxSGImports imp; hxServerGame* sg;
    memset(&eng, 0, sizeof(eng)); memset(&imp, 0, sizeof(imp));
    memset(g_sw_veh_pos, 0, sizeof(g_sw_veh_pos));
    imp.api_version = HELIX_SGAME_API_VERSION;
    imp.cvar_string = m_cvar_get; imp.cvar_set = m_cvar_set;
    imp.fs_read = m_fs_read; imp.fs_free = m_fs_free;
    imp.level_time_ms = m_time; imp.player_state = m_player_state;
    imp.player_take_weapons = m_take_weapons; imp.player_give_weapon = m_give_weapon;
    imp.player_weapon_name = m_weapon_name; imp.player_weapon = m_weapon_op;
    imp.request_map = m_request_map; imp.player_ui = m_player_ui;
    imp.entity_find = sw_find; imp.entity_key = sw_key; imp.entity_transform = sw_transform;
    m_cvar_set((hxSGEngine*)&eng, "ui_sp_save_dir", dir);

    sg = helix_sgame_create(); CHECK(sg != NULL);
    eng.time_ms = 0;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_switch", 0);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 0);
    /* Vehicle is mid-segment vn0->vn1 at t=100ms; quicksave before reaching switch_from (vn1) */
    eng.time_ms = 100;
    sg->run_frame(sg, 100);
    CHECK(sg->console_command(sg, "quicksave") == 1);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "detour_reached"), "1") != 0);

    /* Reload and run until vehicle reaches detour node (vn_detour at y=200) */
    CHECK(sg->console_command(sg, "quickload") == 1);
    sg->shutdown(sg, 0);
    memset(g_sw_veh_pos, 0, sizeof(g_sw_veh_pos));
    eng.time_ms = 50;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_switch", 0);
    sg->client_begin(sg, 0);
    for (int t = 50; t <= 2000; t += 100) {
        eng.time_ms = t;
        sg->run_frame(sg, t);
    }
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "detour_reached"), "1") == 0);
    CHECK(fabsf(g_sw_veh_pos[1] - 200.f) < 1.f);

    sg->shutdown(sg, 0); sg->destroy(sg);
    cod_save_delete_file(dir, "quicksave");
}

static int g_nf_spawned;
static int nf_spawn(hxSGEngine* e, const char* type, const float* pos) {
    (void)e; (void)pos;
    if (!strcmp(type, "script_origin")) return 500 + (g_nf_spawned++);
    return -1;
}
static int nf_anim_info(hxSGEngine* e, const char* path, float* duration, int* loop, float* speed) {
    (void)e;
    if (!strcmp(path, "cod/animations/probe_burst.hxa") || !strcmp(path, "cod/animations/probe_face.hxa")) {
        *duration = 2.0f; *loop = 0; *speed = 0.0f;
        return 1;
    }
    return 0;
}
static int nf_anim_note(hxSGEngine* e, const char* path, int index, hxSGAnimationNote* note) {
    (void)e;
    if (strcmp(path, "cod/animations/probe_burst.hxa") != 0) return 0;
    if (index == -1) return 64;
    if (index < 0 || index >= 64) return 0;
    note->time = 0.5f + (float)index * 0.005f;
    snprintf(note->name, sizeof(note->name), "n%d", index);
    return 1;
}
static int nf_entity_anim(hxSGEngine* e, int id, const hxSGAnimation* cmd) {
    (void)e; (void)cmd;
    return id >= 500;
}
static void test_sgame_large_notifies_save_reload(const char* dir, const char* mode) {
    MockEng eng; hxSGImports imp; hxServerGame *sg, *sg_neg, *sg2;
    memset(&eng, 0, sizeof(eng)); memset(&imp, 0, sizeof(imp));
    g_nf_spawned = 0;
    imp.api_version = HELIX_SGAME_API_VERSION;
    imp.cvar_string = m_cvar_get; imp.cvar_set = m_cvar_set;
    imp.fs_read = m_fs_read; imp.fs_free = m_fs_free;
    imp.level_time_ms = m_time; imp.player_state = m_player_state;
    imp.player_take_weapons = m_take_weapons; imp.player_give_weapon = m_give_weapon;
    imp.player_weapon_name = m_weapon_name; imp.player_weapon = m_weapon_op;
    imp.request_map = m_request_map; imp.player_ui = m_player_ui;
    imp.entity_spawn = nf_spawn;
    imp.animation_info = nf_anim_info; imp.animation_note = nf_anim_note;
    imp.entity_animation = nf_entity_anim;
    m_cvar_set((hxSGEngine*)&eng, "ui_sp_save_dir", dir);
    m_cvar_set((hxSGEngine*)&eng, "g_gsc_runtime", mode);
    m_cvar_set((hxSGEngine*)&eng, "test_save_token", "SAVED_2049_OK");
    m_cvar_set((hxSGEngine*)&eng, "notifies_reloaded_token", "");

    sg = helix_sgame_create(); CHECK(sg != NULL);
    eng.time_ms = 0;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_notifies", 0);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 0);
    /* 33 entities * 64 notes = 2112 active pending notifies (>= 2049, indices 0..2111) */
    CHECK(g_nf_spawned == 33);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "g_gsc_errors"), "0") == 0);
    eng.time_ms = 100;
    sg->run_frame(sg, 100);
    CHECK(sg->console_command(sg, "quicksave") == 1);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "notifies_reloaded_token"), "SAVED_2049_OK") != 0);
    sg->shutdown(sg, 0); sg->destroy(sg);

    /* Switch token so a fresh map start cannot spawn entities or produce SAVED_2049_OK */
    m_cvar_set((hxSGEngine*)&eng, "test_save_token", "FRESH_RUN");
    m_cvar_set((hxSGEngine*)&eng, "notifies_reloaded_token", "");

    /* Negative control: without quickload, fresh init MUST NOT trigger SAVED_2049_OK */
    sg_neg = helix_sgame_create(); CHECK(sg_neg != NULL);
    g_nf_spawned = 0;
    eng.time_ms = 50;
    sg_neg->init(sg_neg, (hxSGEngine*)&eng, &imp, "mock_notifies", 0);
    sg_neg->client_begin(sg_neg, 0);
    for (int t = 50; t <= 2500; t += 100) {
        eng.time_ms = t;
        sg_neg->run_frame(sg_neg, t);
    }
    CHECK(g_nf_spawned == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "notifies_reloaded_token"), "SAVED_2049_OK") != 0);
    sg_neg->shutdown(sg_neg, 0); sg_neg->destroy(sg_neg);

    /* Positive path: reload into a brand-new sgame instance starting with pending_notify_cap == 0 */
    sg2 = helix_sgame_create(); CHECK(sg2 != NULL);
    g_nf_spawned = 0;
    eng.time_ms = 0;
    sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_switch", 0);
    CHECK(sg2->console_command(sg2, "quickload") == 1);
    sg2->shutdown(sg2, 0);
    g_nf_spawned = 0;
    eng.time_ms = 50;
    sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_notifies", 0);
    sg2->client_begin(sg2, 0);
    for (int t = 50; t <= 2500; t += 100) {
        eng.time_ms = t;
        sg2->run_frame(sg2, t);
    }
    CHECK(g_nf_spawned == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "g_gsc_errors"), "0") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "notifies_reloaded_token"), "SAVED_2049_OK") == 0);

    sg2->shutdown(sg2, 0); sg2->destroy(sg2);
    cod_save_delete_file(dir, "quicksave");
}

static int g_es_attach_calls, g_es_parallel_anim_calls, g_es_bad_idle_on_model;
static char g_es_diag_summary[512];
static void es_print(hxSGEngine* e, const char* text) {
    (void)e;
    if (text && strstr(text, "GSC_DIAG SUMMARY"))
        snprintf(g_es_diag_summary, sizeof(g_es_diag_summary), "%s", text);
}
static int es_spawn(hxSGEngine* e, const char* type, const float* pos) {
    (void)e; (void)pos;
    if (!strcmp(type, "script_model")) return 600;
    return -1;
}
static const char* es_key(hxSGEngine* e, int id, const char* key) {
    (void)e;
    if (id == 600) {
        if (!strcmp(key, "classname")) return "script_model";
        if (!strcmp(key, "origin")) return "10 20 30";
    }
    if (id == 601) {
        if (!strcmp(key, "classname")) return "actor_ally_airborne_garand";
        if (!strcmp(key, "origin")) return "40 0 0";
    }
    return "";
}
static int es_attach(hxSGEngine* e, int id, int op, const char* model, const char* tag) {
    (void)e; (void)tag;
    if (id == 600 && op == 1 && model && strstr(model, "head_saved")) {
        ++g_es_attach_calls;
        return 1;
    }
    return op == 2 ? 1 : 0;
}
static int es_entity_anim(hxSGEngine* e, int id, const hxSGAnimation* cmd) {
    (void)e;
    if (id == 600 && cmd) {
        if (cmd->clips[0] && strstr(cmd->clips[0], "unarmed_standidle_officer"))
            g_es_bad_idle_on_model = 1;
        if (cmd->clips[0] && cmd->clips[2] &&
            !strcmp(cmd->clips[0], "cod/animations/probe_burst.hxa") &&
            !strcmp(cmd->clips[2], "cod/animations/probe_face.hxa"))
            ++g_es_parallel_anim_calls;
        return 1;
    }
    return id == 601;
}
static uint32_t t_rd_u32(const unsigned char* p, size_t len, size_t* pos) {
    uint32_t v;
    if (*pos + 4 > len) return 0;
    v = (uint32_t)p[*pos] | ((uint32_t)p[*pos+1] << 8) | ((uint32_t)p[*pos+2] << 16) | ((uint32_t)p[*pos+3] << 24);
    *pos += 4;
    return v;
}
static void t_skip_str(const unsigned char* p, size_t len, size_t* pos) {
    uint32_t n = t_rd_u32(p, len, pos);
    if (*pos + n <= len) *pos += n;
}
static void t_wr_u32(unsigned char** buf, size_t* len, size_t* cap, uint32_t v) {
    if (*len + 4 > *cap) { *cap = *cap ? *cap * 2 : 4096; *buf = (unsigned char*)realloc(*buf, *cap); }
    (*buf)[(*len)++] = (unsigned char)(v & 0xFFu);
    (*buf)[(*len)++] = (unsigned char)((v >> 8) & 0xFFu);
    (*buf)[(*len)++] = (unsigned char)((v >> 16) & 0xFFu);
    (*buf)[(*len)++] = (unsigned char)((v >> 24) & 0xFFu);
}
static void t_wr_f32(unsigned char** buf, size_t* len, size_t* cap, float f) {
    uint32_t u = 0; memcpy(&u, &f, 4); t_wr_u32(buf, len, cap, u);
}
static void t_wr_str(unsigned char** buf, size_t* len, size_t* cap, const char* s) {
    size_t n = s ? strlen(s) : 0;
    t_wr_u32(buf, len, cap, (uint32_t)n);
    if (n) {
        while (*len + n > *cap) { *cap = *cap ? *cap * 2 : 4096; *buf = (unsigned char*)realloc(*buf, *cap); }
        memcpy(*buf + *len, s, n);
        *len += n;
    }
}
static void t_wr_bytes(unsigned char** buf, size_t* len, size_t* cap, const unsigned char* src, size_t n) {
    if (!n) return;
    while (*len + n > *cap) { *cap = *cap ? *cap * 2 : 4096; *buf = (unsigned char*)realloc(*buf, *cap); }
    memcpy(*buf + *len, src, n);
    *len += n;
}
/* Build an authentic pre-refactor v2 payload (Section 1..13, no Section 14) with a polluted
 * script_model CodActor record (ent=600, team=0, cls="", attach="xmodel/head_saved") plus
 * one real AI CodActor record (ent=601, team=1, cls="actor_ally_airborne_garand"). */
static unsigned char* build_legacy_v2_from_v3(const unsigned char* v3, size_t v3_sz, size_t* out_sz) {
    size_t pos = 0, sec5_start, sec6_start, sec14_start, i, n;
    unsigned char* out = NULL;
    size_t len = 0, cap = 0;
    if (v3_sz < 16) return NULL;
    /* Header: magic, ver, saved_now */
    t_rd_u32(v3, v3_sz, &pos); t_rd_u32(v3, v3_sz, &pos); t_rd_u32(v3, v3_sz, &pos);
    /* Section 1: Player state + weapons */
    pos += 6 * 4 + 7 * 4;
    t_skip_str(v3, v3_sz, &pos); t_skip_str(v3, v3_sz, &pos);
    pos += 6 * 4 + 2 * 4;
    t_skip_str(v3, v3_sz, &pos);
    for (i = 0; i < 4; ++i) { t_skip_str(v3, v3_sz, &pos); pos += 8; }
    /* Section 2: Environment */
    for (i = 0; i < 5; ++i) t_skip_str(v3, v3_sz, &pos);
    pos += 4; /* friendly_chain_node */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n * 4; /* friendly_chain_starts */
    pos += 12 * 4; /* fog */
    /* Section 3: Objectives */
    n = t_rd_u32(v3, v3_sz, &pos);
    for (i = 0; i < n; ++i) { pos += 8 * 4; t_skip_str(v3, v3_sz, &pos); t_skip_str(v3, v3_sz, &pos); }
    /* Section 4: HUD */
    pos += 4; /* hud_next */
    n = t_rd_u32(v3, v3_sz, &pos);
    for (i = 0; i < n; ++i) { pos += 35 * 4; t_skip_str(v3, v3_sz, &pos); t_skip_str(v3, v3_sz, &pos); }
    sec5_start = pos;
    /* Expect 0 actors in the v3 mock_entstate save */
    if (t_rd_u32(v3, v3_sz, &pos) != 0) return NULL;
    sec6_start = pos;
    /* Walk Section 6..13 to find exact end of Section 13 (before Section 14) */
    n = t_rd_u32(v3, v3_sz, &pos); for (i = 0; i < n; ++i) { pos += 8; t_skip_str(v3, v3_sz, &pos); } /* 6. Triggers */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n * 12; /* 7. Placed */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n * 20 * 4; /* 8. Motions */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n * 26 * 4; /* 9. Vehicle paths */
    n = t_rd_u32(v3, v3_sz, &pos); for (i = 0; i < n; ++i) { pos += 12; t_skip_str(v3, v3_sz, &pos); pos += 24; } /* 10. Ent links */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n * 9 * 4; /* 11. Turrets */
    n = t_rd_u32(v3, v3_sz, &pos); for (i = 0; i < n; ++i) { pos += 12; t_skip_str(v3, v3_sz, &pos); t_skip_str(v3, v3_sz, &pos); } /* 12. Pending notifies */
    n = t_rd_u32(v3, v3_sz, &pos); pos += n; /* 13. VM snapshot */
    if (pos > v3_sz) return NULL;
    sec14_start = pos;

    /* Copy Header + Section 1..4 with ver patched to 2u */
    t_wr_bytes(&out, &len, &cap, v3, sec5_start);
    out[4] = 2; out[5] = 0; out[6] = 0; out[7] = 0;
    /* Write legacy Section 5: 2 actor records (polluted script_model 600 + real AI 601) */
    t_wr_u32(&out, &len, &cap, 2u);
    /* Record 0: legacy polluted script_model ent=600 */
    t_wr_u32(&out, &len, &cap, 0u);   /* idx */
    t_wr_u32(&out, &len, &cap, 600u); /* entity */
    t_wr_u32(&out, &len, &cap, 1u);   /* vis */
    t_wr_f32(&out, &len, &cap, 10.f); t_wr_f32(&out, &len, &cap, 20.f); t_wr_f32(&out, &len, &cap, 30.f); /* org */
    t_wr_f32(&out, &len, &cap, 0.f);  t_wr_f32(&out, &len, &cap, 0.f);  t_wr_f32(&out, &len, &cap, 0.f);  /* ang */
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); /* has_goal, has_goal_yaw, stance */
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 100u); t_wr_u32(&out, &len, &cap, 0u); /* team=0, health=100, dead=0 */
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); /* fire, weapon, scripted, end */
    t_wr_u32(&out, &len, &cap, (uint32_t)-1); t_wr_u32(&out, &len, &cap, (uint32_t)-1); /* goal_ent, goal_node */
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); /* traverse_mode, next_traverse */
    for (i = 0; i < 6; ++i) t_wr_f32(&out, &len, &cap, 0.f); /* goal_start, goal_pos */
    t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 135.f); t_wr_u32(&out, &len, &cap, 100u); /* yaw, speed, last_tick */
    t_wr_str(&out, &len, &cap, "fixture"); /* anim_tree */
    t_wr_str(&out, &len, &cap, "");        /* classname (empty in legacy ea35f01!) */
    t_wr_u32(&out, &len, &cap, 1u);        /* attach_count = 1 */
    t_wr_str(&out, &len, &cap, "xmodel/head_saved");
    t_wr_str(&out, &len, &cap, "bip01_head");
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, (uint32_t)-1);
    t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 0.f);
    /* Record 1: real AI ent=601 */
    t_wr_u32(&out, &len, &cap, 1u);   /* idx */
    t_wr_u32(&out, &len, &cap, 601u); /* entity */
    t_wr_u32(&out, &len, &cap, 1u);   /* vis */
    t_wr_f32(&out, &len, &cap, 40.f); t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 0.f);
    t_wr_f32(&out, &len, &cap, 0.f);  t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 0.f);
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u);
    t_wr_u32(&out, &len, &cap, 1u); t_wr_u32(&out, &len, &cap, 100u); t_wr_u32(&out, &len, &cap, 0u); /* team=1 */
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u);
    t_wr_u32(&out, &len, &cap, (uint32_t)-1); t_wr_u32(&out, &len, &cap, (uint32_t)-1);
    t_wr_u32(&out, &len, &cap, 0u); t_wr_u32(&out, &len, &cap, 0u);
    for (i = 0; i < 6; ++i) t_wr_f32(&out, &len, &cap, 0.f);
    t_wr_f32(&out, &len, &cap, 0.f); t_wr_f32(&out, &len, &cap, 135.f); t_wr_u32(&out, &len, &cap, 100u);
    t_wr_str(&out, &len, &cap, "");
    t_wr_str(&out, &len, &cap, "actor_ally_airborne_garand");
    t_wr_u32(&out, &len, &cap, 0u); /* attach_count = 0 */
    /* Copy Section 6..13 verbatim, omitting Section 14 */
    t_wr_bytes(&out, &len, &cap, v3 + sec6_start, sec14_start - sec6_start);
    *out_sz = len;
    return out;
}
static void test_sgame_ent_state_v3_save_reload(const char* dir, const char* mode) {
    MockEng eng; hxSGImports imp; hxServerGame *sg, *sg_neg, *sg2;
    memset(&eng, 0, sizeof(eng)); memset(&imp, 0, sizeof(imp));
    g_es_attach_calls = g_es_parallel_anim_calls = g_es_bad_idle_on_model = 0;
    g_es_diag_summary[0] = '\0';
    imp.api_version = HELIX_SGAME_API_VERSION;
    imp.cvar_string = m_cvar_get; imp.cvar_set = m_cvar_set; imp.print = es_print;
    imp.fs_read = m_fs_read; imp.fs_free = m_fs_free;
    imp.level_time_ms = m_time; imp.player_state = m_player_state;
    imp.player_take_weapons = m_take_weapons; imp.player_give_weapon = m_give_weapon;
    imp.player_weapon_name = m_weapon_name; imp.player_weapon = m_weapon_op;
    imp.request_map = m_request_map; imp.player_ui = m_player_ui;
    imp.entity_spawn = es_spawn; imp.entity_key = es_key;
    imp.entity_attach = es_attach;
    imp.animation_info = nf_anim_info; imp.animation_note = nf_anim_note;
    imp.entity_animation = es_entity_anim;
    m_cvar_set((hxSGEngine*)&eng, "ui_sp_save_dir", dir);
    m_cvar_set((hxSGEngine*)&eng, "g_gsc_runtime", mode);
    m_cvar_set((hxSGEngine*)&eng, "test_save_token", "SAVED_V3_OK");
    m_cvar_set((hxSGEngine*)&eng, "es_after_sz", "");

    sg = helix_sgame_create(); CHECK(sg != NULL);
    eng.time_ms = 0;
    sg->init(sg, (hxSGEngine*)&eng, &imp, "mock_entstate", 0);
    sg->client_begin(sg, 0);
    sg->run_frame(sg, 0);
    eng.time_ms = 100;
    sg->run_frame(sg, 100);
    CHECK(g_es_attach_calls == 1);
    CHECK(g_es_parallel_anim_calls >= 1);
    CHECK(g_es_bad_idle_on_model == 0);
    CHECK(sg->console_command(sg, "quicksave") == 1);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sz"), "1") != 0);
    sg->shutdown(sg, 0); sg->destroy(sg);

    /* Negative control: fresh start without quickload must NOT see saved attachment */
    m_cvar_set((hxSGEngine*)&eng, "test_save_token", "FRESH_RUN");
    m_cvar_set((hxSGEngine*)&eng, "es_after_sz", "");
    g_es_attach_calls = g_es_parallel_anim_calls = g_es_bad_idle_on_model = 0;
    sg_neg = helix_sgame_create(); CHECK(sg_neg != NULL);
    eng.time_ms = 50;
    sg_neg->init(sg_neg, (hxSGEngine*)&eng, &imp, "mock_entstate", 0);
    sg_neg->client_begin(sg_neg, 0);
    for (int t = 50; t <= 1000; t += 100) { eng.time_ms = t; sg_neg->run_frame(sg_neg, t); }
    CHECK(g_es_attach_calls == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sz"), "1") != 0);
    sg_neg->shutdown(sg_neg, 0); sg_neg->destroy(sg_neg);

    /* Positive path: reload v3 save into a brand-new sgame instance (verifying parallel body+face restore) */
    sg2 = helix_sgame_create(); CHECK(sg2 != NULL);
    g_es_attach_calls = g_es_parallel_anim_calls = g_es_bad_idle_on_model = 0;
    g_es_diag_summary[0] = '\0';
    eng.time_ms = 0;
    sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_switch", 0);
    CHECK(sg2->console_command(sg2, "quickload") == 1);
    sg2->shutdown(sg2, 0);
    eng.time_ms = 50;
    sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_entstate", 0);
    sg2->client_begin(sg2, 0);
    for (int t = 50; t <= 1000; t += 100) { eng.time_ms = t; sg2->run_frame(sg2, t); }
    sg2->console_command(sg2, "gsc_diag summary");
    CHECK(g_es_attach_calls >= 1);
    CHECK(g_es_parallel_anim_calls >= 1);
    CHECK(g_es_bad_idle_on_model == 0);
    CHECK(strstr(g_es_diag_summary, "actors=0(") != NULL);
    CHECK(strstr(g_es_diag_summary, "fake_ai=1)") != NULL);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "g_gsc_errors"), "0") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sz"), "1") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_mdl"), "xmodel/head_saved") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_tag"), "bip01_head") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_ai"), "0") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sent"), "0") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_alive"), "0") == 0);
    CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_team"), "<undef>") == 0);
    sg2->shutdown(sg2, 0); sg2->destroy(sg2);

    /* Authentic legacy v2 compatibility: payload with ver=2, no Section 14, and a polluted
     * script_model CodActor record (ent=600) alongside a real AI (ent=601). Verify migration
     * to CodEntState: 0 non-AI actor slots, no soldier idle on script_model, attachments intact,
     * isAI==0, isSentient==0, isAlive==0, team==<undef>, actors=1 (only real AI 601). */
    {
        CodSaveHeader hdr;
        unsigned char* v3_pl = NULL;
        size_t v3_sz = 0, v2_sz = 0;
        unsigned char* v2_pl = NULL;
        CHECK(cod_save_read_file(dir, "quicksave", &hdr, &v3_pl, &v3_sz) && v3_pl && v3_sz > 16);
        v2_pl = v3_pl ? build_legacy_v2_from_v3(v3_pl, v3_sz, &v2_sz) : NULL;
        free(v3_pl);
        CHECK(v2_pl != NULL && v2_sz > 16);
        if (v2_pl) {
            CHECK(cod_save_write_file(dir, "v2legacy", &hdr, v2_pl, v2_sz));
            free(v2_pl);
            m_cvar_set((hxSGEngine*)&eng, "es_after_sz", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_mdl", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_tag", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_ai", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_sent", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_alive", "");
            m_cvar_set((hxSGEngine*)&eng, "es_after_team", "");
            g_es_attach_calls = g_es_parallel_anim_calls = g_es_bad_idle_on_model = 0;
            g_es_diag_summary[0] = '\0';
            sg2 = helix_sgame_create(); CHECK(sg2 != NULL);
            eng.time_ms = 0;
            sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_switch", 0);
            CHECK(sg2->console_command(sg2, "loadgame v2legacy") == 1);
            sg2->shutdown(sg2, 0);
            eng.time_ms = 50;
            sg2->init(sg2, (hxSGEngine*)&eng, &imp, "mock_entstate", 0);
            sg2->client_begin(sg2, 0);
            for (int t = 50; t <= 1000; t += 100) { eng.time_ms = t; sg2->run_frame(sg2, t); }
            sg2->console_command(sg2, "gsc_diag summary");
            CHECK(g_es_attach_calls >= 1);
            CHECK(g_es_bad_idle_on_model == 0);
            CHECK(strstr(g_es_diag_summary, "actors=1(") != NULL);
            CHECK(strstr(g_es_diag_summary, "fake_ai=1)") != NULL);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "g_gsc_errors"), "0") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sz"), "1") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_mdl"), "xmodel/head_saved") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_tag"), "bip01_head") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_ai"), "0") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_sent"), "0") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_alive"), "0") == 0);
            CHECK(strcmp(m_cvar_get((hxSGEngine*)&eng, "es_after_team"), "<undef>") == 0);
            sg2->shutdown(sg2, 0); sg2->destroy(sg2);
            cod_save_delete_file(dir, "v2legacy");
        }
    }
    cod_save_delete_file(dir, "quicksave");
}

int main(void) {
    const char* test_dir = "cod_sp_savegame_test_tmp";
    test_sanitize_and_storage(test_dir);
    test_vm_serialization();
    test_sgame_quicksave_quickload(test_dir);
    test_sgame_switch_node_save_reload(test_dir);
    test_sgame_large_notifies_save_reload(test_dir, "legacy");
    test_sgame_large_notifies_save_reload(test_dir, "linked");
    test_sgame_ent_state_v3_save_reload(test_dir, "legacy");
    test_sgame_ent_state_v3_save_reload(test_dir, "linked");
    printf("cod_sp_savegame_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
