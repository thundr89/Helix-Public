/*
 * cod4_sgame — Call of Duty 4: Modern Warfare server game module for Helix.
 *
 * Strictly consumes the public Helix SDK (iserver_game.h) and runs stock CoD4
 * GSC scripts via the shared GPL GSC VM when present in VFS.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "helix/game/iserver_game.h"
#include "gsc/compile.h"
#include "gsc/vm.h"
#define COD4_PERKS_IMPLEMENTATION
#include "cod4_perks.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define COD4_SG_EXPORT __declspec(dllexport)
#define cod4_strcasecmp _stricmp
#else
#define COD4_SG_EXPORT __attribute__((visibility("default")))
#include <strings.h>
#define cod4_strcasecmp strcasecmp
#endif

#define COD4_MAX_CLIENTS 64

typedef enum Cod4Team {
    COD4_TEAM_NONE = 0,
    COD4_TEAM_AXIS = 1,
    COD4_TEAM_ALLIES = 2,
    COD4_TEAM_SPECTATOR = -1
} Cod4Team;

typedef struct Cod4ClassLoadout {
    const char* id;
    const char* primary;
    const char* secondary;
    const char* grenade;
    int max_health;
} Cod4ClassLoadout;

static const Cod4ClassLoadout kCod4Classes[] = {
    {"assault",     "m16_mp",   "beretta_mp",     "frag_grenade_mp", 100},
    {"specops",     "mp5_mp",   "usp_mp",         "frag_grenade_mp", 100},
    {"heavygunner", "saw_mp",   "usp_mp",         "frag_grenade_mp", 100},
    {"demolitions", "m1014_mp", "beretta_mp",     "frag_grenade_mp", 100},
    {"sniper",      "m40a3_mp", "deserteagle_mp", "frag_grenade_mp", 100},
};

typedef struct Cod4Player {
    int connected;
    int began;
    Cod4Team team;
    int class_index;
    int score;
    int deaths;
    int killstreak;
    char name[64];
} Cod4Player;

typedef struct Cod4SGame {
    hxServerGame api;
    hxSGEngine* eng;
    hxSGImports* imp;
    GscRuntime* gsc;
    int gsc_loaded;
    int gsc_errors;
    char map_name[64];
    char gametype[32];
    int is_team_mode;
    int team_scores[3]; /* [1]=axis, [2]=allies */
    int match_ended;
    int start_time_ms;
    int last_time_ms;
    Cod4PerkState perks;
    Cod4Player players[COD4_MAX_CLIENTS];
} Cod4SGame;

static const char* sg_cvar_str(Cod4SGame* g, const char* name, const char* fallback) {
    const char* v;
    if (!g || !g->imp || !g->imp->cvar_string) return fallback;
    v = g->imp->cvar_string(g->eng, name);
    return (v && *v) ? v : fallback;
}

static int sg_cvar_int(Cod4SGame* g, const char* name, int fallback) {
    if (!g || !g->imp || !g->imp->cvar_int) return fallback;
    return g->imp->cvar_int(g->eng, name);
}

static void sg_cvar_set(Cod4SGame* g, const char* name, const char* value) {
    if (g && g->imp && g->imp->cvar_set && name && value) {
        g->imp->cvar_set(g->eng, name, value);
    }
}

static void sg_print(Cod4SGame* g, const char* msg) {
    if (g && g->imp && g->imp->print && msg) g->imp->print(g->eng, msg);
}

static int gsc_read_file_cb(void* user, const char* path, char** text, size_t* size) {
    Cod4SGame* g = (Cod4SGame*)user;
    unsigned char* raw = NULL;
    unsigned int n = 0;
    char* copy;
    *text = NULL;
    *size = 0;
    if (!g || !g->imp || !g->imp->fs_read || !path) return 0;
    if (!g->imp->fs_read(g->eng, path, &raw, &n)) return 0;
    if (n > 1024u * 1024u) {
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
        return 0;
    }
    copy = (char*)malloc((size_t)n + 1u);
    if (!copy) {
        if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
        return 0;
    }
    if (n > 0) memcpy(copy, raw, n);
    copy[n] = '\0';
    if (g->imp->fs_free) g->imp->fs_free(g->eng, raw);
    *text = copy;
    *size = (size_t)n;
    return 1;
}

static const char* gsc_get_cvar_cb(void* user, const char* name) {
    return sg_cvar_str((Cod4SGame*)user, name, "");
}

static void gsc_set_cvar_cb(void* user, const char* name, const char* value) {
    sg_cvar_set((Cod4SGame*)user, name, value);
}

static void gsc_error_cb(void* user, const char* msg) {
    Cod4SGame* g = (Cod4SGame*)user;
    if (g->gsc_errors++ < 8) sg_print(g, msg);
}

static double gsc_arg_num(const GscNativeValue* v) {
    if (!v) return 0.0;
    if (v->kind == GSC_NATIVE_FLOAT) return v->number;
    if (v->kind == GSC_NATIVE_INT) return (double)v->integer;
    return 0.0;
}

static int gsc_native_call_cb(void* user, const char* name, int has_receiver, int receiver,
                              const GscNativeValue* args, int argc, GscNativeValue* result) {
    Cod4SGame* g = (Cod4SGame*)user;
    if (!g || !name) return 0;
    if (result) memset(result, 0, sizeof(*result));
    if (cod4_strcasecmp(name, "setexpfog") == 0) {
        if (argc >= 5) {
            g->perks.fog_start = (float)gsc_arg_num(&args[0]);
            g->perks.fog_halfway = (float)gsc_arg_num(&args[1]);
            g->perks.fog_color[0] = (float)gsc_arg_num(&args[2]);
            g->perks.fog_color[1] = (float)gsc_arg_num(&args[3]);
            g->perks.fog_color[2] = (float)gsc_arg_num(&args[4]);
            g->perks.fog_transition = (argc >= 6) ? (float)gsc_arg_num(&args[5]) : 0.f;
        }
        return 1;
    }
    if (cod4_strcasecmp(name, "visionsetnaked") == 0) {
        if (argc >= 1 && args[0].kind == GSC_NATIVE_STRING && args[0].text) {
            snprintf(g->perks.vision_naked, sizeof(g->perks.vision_naked), "%s", args[0].text);
        }
        return 1;
    }
    if (cod4_strcasecmp(name, "setperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        cod4_perks_set_client(&g->perks, receiver, args[0].text);
        return 1;
    }
    if (cod4_strcasecmp(name, "unsetperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        cod4_perks_unset_client(&g->perks, receiver, args[0].text);
        return 1;
    }
    if (cod4_strcasecmp(name, "clearperks") == 0 && has_receiver) {
        cod4_perks_clear_client(&g->perks, receiver);
        return 1;
    }
    if (cod4_strcasecmp(name, "hasperk") == 0 && has_receiver && argc >= 1 &&
        args[0].kind == GSC_NATIVE_STRING && args[0].text) {
        if (result) {
            result->kind = GSC_NATIVE_INT;
            result->integer = cod4_perks_has_client(&g->perks, receiver, args[0].text);
        }
        return 1;
    }
    if (cod4_strcasecmp(name, "precacheshellshock") == 0 ||
        cod4_strcasecmp(name, "precacherumble") == 0 ||
        cod4_strcasecmp(name, "precachestatusicon") == 0 ||
        cod4_strcasecmp(name, "precacheheadicon") == 0 ||
        cod4_strcasecmp(name, "precachestring") == 0 ||
        cod4_strcasecmp(name, "iprintln") == 0 ||
        cod4_strcasecmp(name, "iprintlnbold") == 0) {
        return 1;
    }
    return 0;
}

static int find_class_index(const char* name) {
    size_t i;
    if (!name || !*name) return -1;
    for (i = 0; i < sizeof(kCod4Classes) / sizeof(kCod4Classes[0]); ++i) {
        if (cod4_strcasecmp(kCod4Classes[i].id, name) == 0) return (int)i;
        if (strncmp(name, kCod4Classes[i].id, strlen(kCod4Classes[i].id)) == 0) return (int)i;
    }
    return -1;
}

static void equip_player_loadout(Cod4SGame* g, int client_num) {
    Cod4Player* p;
    const Cod4ClassLoadout* cls;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    p = &g->players[client_num];
    if (p->team == COD4_TEAM_SPECTATOR) return;
    g->perks.client_perks[client_num] = cod4_perk_defaults_for_class(p->class_index);
    if (!g->imp || g->imp->api_version < 12 || !g->imp->player_weapon) return;
    cls = &kCod4Classes[p->class_index];
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_TAKE, -1, NULL, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 0, cls->primary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 2, cls->secondary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SLOT_SET, 3, cls->grenade, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 0, cls->primary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 2, cls->secondary, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_MAX_AMMO, 3, cls->grenade, 0);
    g->imp->player_weapon(g->eng, client_num, HX_WEAPON_SWITCH, 0, cls->primary, 0);
}

static void apply_player_state(Cod4SGame* g, int client_num) {
    Cod4Player* p;
    hxSGPlayerState st;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    p = &g->players[client_num];
    if (!g->imp || g->imp->api_version < 12 || !g->imp->player_state) return;
    memset(&st, 0, sizeof(st));
    st.mask = HX_PLAYER_TEAM | HX_PLAYER_SCORE | HX_PLAYER_DEATHS | HX_PLAYER_HEALTH | HX_PLAYER_SPECTATE;
    st.team = (int)p->team;
    st.score = p->score;
    st.deaths = p->deaths;
    st.health = (p->team == COD4_TEAM_SPECTATOR) ? 0 : kCod4Classes[p->class_index].max_health;
    st.spectator = (p->team == COD4_TEAM_SPECTATOR) ? 1 : 0;
    g->imp->player_state(g->eng, client_num, &st, NULL);
}

static void assign_auto_team(Cod4SGame* g, int client_num) {
    int allies = 0, axis = 0, i;
    if (!g->is_team_mode) {
        g->players[client_num].team = COD4_TEAM_ALLIES;
        return;
    }
    for (i = 0; i < COD4_MAX_CLIENTS; ++i) {
        if (!g->players[i].connected || i == client_num) continue;
        if (g->players[i].team == COD4_TEAM_ALLIES) allies++;
        else if (g->players[i].team == COD4_TEAM_AXIS) axis++;
    }
    g->players[client_num].team = (allies <= axis) ? COD4_TEAM_ALLIES : COD4_TEAM_AXIS;
}

static void try_start_gsc(Cod4SGame* g, const char* path) {
    char* src = NULL;
    size_t sz = 0;
    if (!g->gsc || !path) return;
    if (!gsc_read_file_cb(g, path, &src, &sz)) return;
    if (gsc_runtime_start(g->gsc, path, src, sz, "main", -1)) {
        g->gsc_loaded = 1;
    }
    free(src);
}

static void cod4_sg_init(hxServerGame* self, hxSGEngine* eng, hxSGImports* imp,
                         const char* map_name, int restart) {
    Cod4SGame* g = (Cod4SGame*)self;
    GscHost host;
    const char* gt;
    char path[160];

    (void)restart;
    g->eng = eng;
    g->imp = imp;
    g->match_ended = 0;
    g->team_scores[0] = g->team_scores[1] = g->team_scores[2] = 0;
    g->start_time_ms = 0;
    g->last_time_ms = 0;
    g->gsc_loaded = 0;
    g->gsc_errors = 0;
    cod4_perks_init(&g->perks);
    snprintf(g->map_name, sizeof(g->map_name), "%s", map_name ? map_name : "mp_killhouse");

    gt = sg_cvar_str(g, "g_gametype", "dm");
    snprintf(g->gametype, sizeof(g->gametype), "%s", gt);
    g->is_team_mode = (cod4_strcasecmp(g->gametype, "dm") != 0);

    if (g->gsc) {
        gsc_runtime_destroy(g->gsc);
        g->gsc = NULL;
    }
    memset(&host, 0, sizeof(host));
    host.user = g;
    host.read_file = gsc_read_file_cb;
    host.get_cvar = gsc_get_cvar_cb;
    host.set_cvar = gsc_set_cvar_cb;
    host.error = gsc_error_cb;
    host.native_call = gsc_native_call_cb;
    g->gsc = gsc_runtime_create(&host);

    if (g->gsc) {
        snprintf(path, sizeof(path), "maps/mp/gametypes/%s.gsc", g->gametype);
        try_start_gsc(g, path);
        snprintf(path, sizeof(path), "maps/mp/%s.gsc", g->map_name);
        try_start_gsc(g, path);
    }

    if (g->imp && g->imp->api_version >= 3 && g->imp->precache_asset) {
        static const char* const kViewWeapons[] = {
            "m16_mp", "ak47_mp", "m4_mp", "mp5_mp", "saw_mp", "m1014_mp",
            "m40a3_mp", "beretta_mp", "usp_mp", "deserteagle_mp", "frag_grenade_mp"
        };
        size_t wi;
        for (wi = 0; wi < sizeof(kViewWeapons) / sizeof(kViewWeapons[0]); ++wi) {
            char vp[192];
            snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/hands.obj", kViewWeapons[wi]);
            g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, vp);
            snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/gun.obj", kViewWeapons[wi]);
            g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, vp);
            snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/profile.txt", kViewWeapons[wi]);
            g->imp->precache_asset(g->eng, HX_PRECACHE_DATA, vp);
            snprintf(vp, sizeof(vp), "cod4/viewhands/%s/0/motion.bin", kViewWeapons[wi]);
            g->imp->precache_asset(g->eng, HX_PRECACHE_DATA, vp);
        }
    }

    sg_cvar_set(g, "ui_cod4_gametype", g->gametype);
    sg_print(g, "CoD4 server game initialized");
}

static void cod4_sg_shutdown(hxServerGame* self, int restart) {
    Cod4SGame* g = (Cod4SGame*)self;
    (void)restart;
    if (g->gsc) {
        gsc_runtime_destroy(g->gsc);
        g->gsc = NULL;
    }
}

static void cod4_sg_run_frame(hxServerGame* self, int level_time_ms) {
    Cod4SGame* g = (Cod4SGame*)self;
    int timelimit_min;
    if (g->start_time_ms == 0) g->start_time_ms = level_time_ms;
    g->last_time_ms = level_time_ms;
    if (g->gsc && g->gsc_loaded && gsc_runtime_threads(g->gsc) > 0 && !gsc_runtime_errors(g->gsc)) {
        gsc_runtime_tick(g->gsc, level_time_ms, 50000);
    }
    if (!g->match_ended) {
        const char* tl_var = g->is_team_mode ? "scr_tdm_timelimit" : "scr_dm_timelimit";
        timelimit_min = sg_cvar_int(g, tl_var, 10);
        if (timelimit_min > 0 && (level_time_ms - g->start_time_ms) >= timelimit_min * 60000) {
            g->match_ended = 1;
            sg_print(g, "CoD4 match time limit reached");
        }
    }
}

static int cod4_sg_client_connect(hxServerGame* self, int client_num, const char* user_info) {
    Cod4SGame* g = (Cod4SGame*)self;
    (void)user_info;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return 1;
    memset(&g->players[client_num], 0, sizeof(g->players[client_num]));
    g->players[client_num].connected = 1;
    g->players[client_num].class_index = 0;
    snprintf(g->players[client_num].name, sizeof(g->players[client_num].name), "Player%d", client_num);
    return 0;
}

static void cod4_sg_client_begin(hxServerGame* self, int client_num) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    g->players[client_num].began = 1;
    if (g->players[client_num].team == COD4_TEAM_NONE) {
        assign_auto_team(g, client_num);
    }
    apply_player_state(g, client_num);
    equip_player_loadout(g, client_num);
}

static void cod4_sg_client_disconnect(hxServerGame* self, int client_num) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS) return;
    memset(&g->players[client_num], 0, sizeof(g->players[client_num]));
}

static int cod4_sg_client_command(hxServerGame* self, int client_num, const char* cmd) {
    Cod4SGame* g = (Cod4SGame*)self;
    Cod4Player* p;
    if (client_num < 0 || client_num >= COD4_MAX_CLIENTS || !cmd) return 0;
    p = &g->players[client_num];
    if (!p->connected) return 0;

    if (strncmp(cmd, "team ", 5) == 0) {
        const char* arg = cmd + 5;
        if (cod4_strcasecmp(arg, "allies") == 0) p->team = COD4_TEAM_ALLIES;
        else if (cod4_strcasecmp(arg, "axis") == 0) p->team = COD4_TEAM_AXIS;
        else if (cod4_strcasecmp(arg, "spectator") == 0) p->team = COD4_TEAM_SPECTATOR;
        else assign_auto_team(g, client_num);
        apply_player_state(g, client_num);
        return 1;
    }
    if (strncmp(cmd, "class ", 6) == 0) {
        int idx = find_class_index(cmd + 6);
        if (idx >= 0) {
            p->class_index = idx;
            apply_player_state(g, client_num);
            equip_player_loadout(g, client_num);
            return 1;
        }
        return 0;
    }
    if (strncmp(cmd, "perk ", 5) == 0) {
        const char* arg = cmd + 5;
        if (cod4_strcasecmp(arg, "clear") == 0) {
            cod4_perks_clear_client(&g->perks, client_num);
            return 1;
        }
        if (arg[0] == '-' && arg[1]) return cod4_perks_unset_client(&g->perks, client_num, arg + 1);
        return cod4_perks_set_client(&g->perks, client_num, arg);
    }
    if (cod4_strcasecmp(cmd, "perks") == 0) {
        char buf[300], list[256];
        cod4_perks_format_client(&g->perks, client_num, list, sizeof(list));
        snprintf(buf, sizeof(buf), "Perks[%d]: %s", client_num, list);
        sg_print(g, buf);
        return 1;
    }
    if (strncmp(cmd, "mr ", 3) == 0) {
        /* CoD4 menu response: "mr <menu_id> <response>" */
        const char* sp = strchr(cmd + 3, ' ');
        if (sp && sp[1]) {
            const char* resp = sp + 1;
            int idx;
            if (cod4_strcasecmp(resp, "allies") == 0) {
                p->team = COD4_TEAM_ALLIES;
                apply_player_state(g, client_num);
                return 1;
            }
            if (cod4_strcasecmp(resp, "axis") == 0) {
                p->team = COD4_TEAM_AXIS;
                apply_player_state(g, client_num);
                return 1;
            }
            if (cod4_strcasecmp(resp, "autoassign") == 0) {
                assign_auto_team(g, client_num);
                apply_player_state(g, client_num);
                return 1;
            }
            if (cod4_strcasecmp(resp, "spectator") == 0) {
                p->team = COD4_TEAM_SPECTATOR;
                apply_player_state(g, client_num);
                return 1;
            }
            idx = find_class_index(resp);
            if (idx >= 0) {
                p->class_index = idx;
                apply_player_state(g, client_num);
                return 1;
            }
        }
        return 1;
    }
    return 0;
}

static void cod4_sg_client_think(hxServerGame* self, int client_num, int cmd_msec,
                                 int forward, int right, int up,
                                 int angle_pitch, int angle_yaw, int angle_roll,
                                 int buttons, int weapon) {
    (void)self; (void)client_num; (void)cmd_msec;
    (void)forward; (void)right; (void)up;
    (void)angle_pitch; (void)angle_yaw; (void)angle_roll;
    (void)buttons; (void)weapon;
}

static int cod4_sg_console_command(hxServerGame* self, const char* cmd) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (!cmd) return 0;
    if (strcmp(cmd, "cod4_status") == 0) {
        char buf[192];
        snprintf(buf, sizeof(buf), "CoD4 map=%s gametype=%s gsc=%d allies=%d axis=%d",
                 g->map_name, g->gametype, g->gsc_loaded, g->team_scores[2], g->team_scores[1]);
        sg_print(g, buf);
        return 1;
    }
    if (strcmp(cmd, "fast_restart") == 0) {
        g->team_scores[1] = g->team_scores[2] = 0;
        g->match_ended = 0;
        g->start_time_ms = g->last_time_ms;
        if (g->imp && g->imp->api_version >= 15 && g->imp->request_transition) {
            g->imp->request_transition(g->eng, g->map_name, 0);
        }
        return 1;
    }
    return 0;
}

static int cod4_sg_player_damage_detail(hxServerGame* self, const hxSGDamage* dmg) {
    Cod4SGame* g = (Cod4SGame*)self;
    int amount;
    if (!dmg || dmg->victim < 0 || dmg->victim >= COD4_MAX_CLIENTS) return 0;
    if (g->match_ended) return 1; /* block damage after match end */
    if (g->is_team_mode && dmg->attacker >= 0 && dmg->attacker < COD4_MAX_CLIENTS &&
        dmg->attacker != dmg->victim &&
        g->players[dmg->attacker].team == g->players[dmg->victim].team &&
        sg_cvar_int(g, "scr_team_fftype", 0) == 0) {
        return 1; /* friendly fire off */
    }
    amount = cod4_perks_apply_damage(&g->perks, dmg->victim, dmg->attacker,
                                     dmg->amount, dmg->cause, dmg->hit_group,
                                     dmg->means, dmg->weapon);
    if (g->imp && g->imp->api_version >= 15 && g->imp->player_damage_event) {
        hxSGDamage final_dmg = *dmg;
        final_dmg.amount = amount;
        g->imp->player_damage_event(g->eng, &final_dmg, 1);
        return 1;
    }
    return 0;
}

static int cod4_sg_player_damage(hxServerGame* self, int victim, int attacker, int damage) {
    hxSGDamage d;
    memset(&d, 0, sizeof(d));
    d.victim = victim;
    d.attacker = attacker;
    d.inflictor = attacker;
    d.amount = damage;
    return cod4_sg_player_damage_detail(self, &d);
}

static void cod4_sg_player_killed(hxServerGame* self, int victim, int attacker, int damage) {
    Cod4SGame* g = (Cod4SGame*)self;
    int scorelimit;
    (void)damage;
    if (victim >= 0 && victim < COD4_MAX_CLIENTS) {
        g->players[victim].deaths++;
        g->players[victim].killstreak = 0;
        apply_player_state(g, victim);
    }
    if (attacker >= 0 && attacker < COD4_MAX_CLIENTS && attacker != victim) {
        Cod4Player* a = &g->players[attacker];
        a->score += g->is_team_mode ? 10 : 5;
        a->killstreak++;
        if (g->is_team_mode && (a->team == COD4_TEAM_AXIS || a->team == COD4_TEAM_ALLIES)) {
            g->team_scores[a->team] += 10;
        }
        apply_player_state(g, attacker);
        if (a->killstreak == 3 || a->killstreak == 5 || a->killstreak == 7) {
            const char* reward = (a->killstreak == 3) ? "UAV" :
                                 (a->killstreak == 5) ? "Airstrike" : "Helicopter";
            char msg[128];
            snprintf(msg, sizeof(msg), "CoD4 killstreak %d: %s ready", a->killstreak, reward);
            sg_print(g, msg);
        }
        scorelimit = sg_cvar_int(g, g->is_team_mode ? "scr_tdm_scorelimit" : "scr_dm_scorelimit",
                                 g->is_team_mode ? 750 : 150);
        if (scorelimit > 0) {
            int top = g->is_team_mode ?
                (g->team_scores[2] > g->team_scores[1] ? g->team_scores[2] : g->team_scores[1]) :
                a->score;
            if (top >= scorelimit) {
                g->match_ended = 1;
                sg_print(g, "CoD4 match score limit reached");
            }
        }
    }
}

static void cod4_sg_player_killed_detail(hxServerGame* self, const hxSGDamage* dmg) {
    if (!dmg) return;
    cod4_sg_player_killed(self, dmg->victim, dmg->attacker, dmg->amount);
}

static int cod4_sg_drain_disconnects(hxServerGame* self, int max_virtual_ms) {
    (void)self;
    (void)max_virtual_ms;
    return 0;
}

static void cod4_sg_destroy(hxServerGame* self) {
    Cod4SGame* g = (Cod4SGame*)self;
    if (!g) return;
    if (g->gsc) gsc_runtime_destroy(g->gsc);
    free(g);
}

COD4_SG_EXPORT hxServerGame* helix_sgame_create(void) {
    Cod4SGame* g = (Cod4SGame*)calloc(1, sizeof(Cod4SGame));
    if (!g) return NULL;
    g->api.api_version = HELIX_SGAME_API_VERSION;
    g->api.init = cod4_sg_init;
    g->api.shutdown = cod4_sg_shutdown;
    g->api.run_frame = cod4_sg_run_frame;
    g->api.client_connect = cod4_sg_client_connect;
    g->api.client_begin = cod4_sg_client_begin;
    g->api.client_disconnect = cod4_sg_client_disconnect;
    g->api.client_command = cod4_sg_client_command;
    g->api.client_think = cod4_sg_client_think;
    g->api.console_command = cod4_sg_console_command;
    g->api.destroy = cod4_sg_destroy;
    g->api.player_damage = cod4_sg_player_damage;
    g->api.player_killed = cod4_sg_player_killed;
    g->api.player_damage_detail = cod4_sg_player_damage_detail;
    g->api.player_killed_detail = cod4_sg_player_killed_detail;
    g->api.drain_disconnects = cod4_sg_drain_disconnects;
    return &g->api;
}
