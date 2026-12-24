#include "helix/game/ihost_facade.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#define CS16_PACK_EXPORT __declspec(dllexport)
#else
#define CS16_PACK_EXPORT __attribute__((visibility("default")))
#endif

typedef struct Cs16SimState {
    const hxSimulationService* service;
    uint32_t ticks;
    uint64_t round_start_time;
    int phase; /* 0: freeze (5s), 1: active (105s), 2: round over (5s) */
    int round_number;
    int t_score;
    int ct_score;
    int bomb_planted;
    uint32_t bomb_timer_ms;
} Cs16SimState;

static void HELIX_HOST_CALL cs16_sim_frame(void* userdata, const hxHostFacade* host,
                                           uint64_t simulation_time_ms, uint32_t delta_ms) {
    Cs16SimState* sim = (Cs16SimState*)userdata;
    (void)host;
    (void)delta_ms;
    if (!sim) return;

    ++sim->ticks;

    /* Maintain CS 1.6 round flow and update team scores */
    if (sim->round_start_time == 0) {
        sim->round_start_time = simulation_time_ms;
        sim->phase = 0; /* Freeze period */
    }

    uint64_t elapsed_in_round = simulation_time_ms - sim->round_start_time;
    if (sim->phase == 0 && elapsed_in_round >= 5000) {
        sim->phase = 1; /* Round active */
    } else if (sim->phase == 1 && elapsed_in_round >= 110000) {
        sim->phase = 2; /* Round time expired -> CTs win */
        ++sim->ct_score;
        if (sim->service && sim->service->struct_size >= offsetof(hxSimulationService, set_team_score) + sizeof(sim->service->set_team_score) &&
            sim->service->set_team_score) {
            sim->service->set_team_score(sim->service->context, 0, sim->t_score);
            sim->service->set_team_score(sim->service->context, 1, sim->ct_score);
        }
    } else if (sim->phase == 2 && elapsed_in_round >= 115000) {
        /* New round */
        ++sim->round_number;
        sim->round_start_time = simulation_time_ms;
        sim->phase = 0;
        sim->bomb_planted = 0;
    }
}

static void HELIX_HOST_CALL cs16_sim_stop(void* userdata) {
    free(userdata);
}

static int pack_field_ready(const hxPackService* pack, size_t field_end) {
    return pack && pack->struct_size >= field_end;
}

static const char* cs16_raise_sound(const char* name, const char* category) {
    if (!name) return NULL;
    if (strstr(name, "knife")) return "weapons/knife_deploy1";
    if (strstr(name, "ak47")) return "weapons/ak47_boltpull";
    if (strstr(name, "m4a1")) return "weapons/m4a1_deploy";
    if (strstr(name, "awp")) return "weapons/awp_deploy";
    if (strstr(name, "deagle")) return "weapons/de_deploy";
    if (strstr(name, "elite")) return "weapons/elite_deploy";
    if (strstr(name, "aug")) return "weapons/aug_boltpull";
    if (strstr(name, "famas")) return "weapons/famas_boltpull";
    if (strstr(name, "galil")) return "weapons/galil_boltpull";
    if (strstr(name, "mac10")) return "weapons/mac10_boltpull";
    if (strstr(name, "p90")) return "weapons/p90_boltpull";
    if (strstr(name, "sg550")) return "weapons/sg550_boltpull";
    if (strstr(name, "sg552")) return "weapons/sg552_boltpull";
    if (strstr(name, "scout")) return "weapons/scout_bolt";
    if (strstr(name, "mp5")) return "weapons/mp5_slideback";
    if (strstr(name, "usp")) return "weapons/usp_slideback";
    if (strstr(name, "p228")) return "weapons/p228_slidepull";
    if (strstr(name, "fiveseven")) return "weapons/fiveseven_slidepull";
    if (strstr(name, "g3sg1")) return "weapons/g3sg1_slide";
    if (strstr(name, "hegrenade") || strstr(name, "flash") || strstr(name, "smoke") || strstr(name, "c4"))
        return NULL;
    if (category && !strcmp(category, "pistol")) return "weapons/slideback1";
    return "weapons/boltpull1";
}

static const char* cs16_bounce_sound(const char* name) {
    if (!name) return NULL;
    if (strstr(name, "hegrenade")) return "weapons/he_bounce-1";
    if (strstr(name, "flash") || strstr(name, "smoke")) return "weapons/grenade_hit1";
    return NULL;
}

static void cs16_fill_recoil(hxWeaponDesc* w, const char* category, int pellets) {
    float pitch = 0.f, yaw = 0.f, recover = 0.f;
    if (!w || !category || w->damage <= 0) return;
    if (!strcmp(category, "pistol")) { pitch = 1.4f; yaw = 0.45f; recover = 14.f; }
    else if (!strcmp(category, "shotgun") || pellets > 1) { pitch = 3.2f; yaw = 0.8f; recover = 10.f; }
    else if (!strcmp(category, "smg")) { pitch = 1.1f; yaw = 0.55f; recover = 12.f; }
    else if (!strcmp(category, "rifle")) { pitch = 1.8f; yaw = 0.7f; recover = 11.f; }
    else if (!strcmp(category, "sniper")) { pitch = 4.5f; yaw = 0.9f; recover = 8.f; }
    else if (!strcmp(category, "heavy")) { pitch = 1.6f; yaw = 0.85f; recover = 10.f; }
    else return;
    /* Helix positive pitch looks down, so upward kick is negative. */
    w->kick_pitch_min = -pitch * 1.15f;
    w->kick_pitch_max = -pitch * 0.85f;
    w->kick_yaw_min = -yaw;
    w->kick_yaw_max = yaw;
    w->ads_kick_pitch_min = w->kick_pitch_min * 0.7f;
    w->ads_kick_pitch_max = w->kick_pitch_max * 0.7f;
    w->ads_kick_yaw_min = w->kick_yaw_min * 0.7f;
    w->ads_kick_yaw_max = w->kick_yaw_max * 0.7f;
    w->kick_recover = recover;
    w->ads_kick_recover = recover * 1.15f;
}

static int cs16_define_weapons(const hxHostFacade* host) {
    if (!pack_field_ready(host->pack, offsetof(hxPackService, define_weapon) + sizeof(host->pack->define_weapon)) ||
        !host->pack->define_weapon)
        return 0;

    static const struct {
        int id;
        const char* name;
        const char* display;
        int damage;
        int fire_delay;
        int mag_size;
        int start_ammo;
        int slot;
        int reload_ms;
        int max_ammo;
        int automatic;
        int pellets;
        int spread_deg;
        int ads;
        int ads_fov;
        int proj_type;
        int proj_speed;
        int fuse_ms;
        int expl_radius;
        int expl_damage;
        int disposable;
        int melee_dmg;
        int melee_range;
        int clip_only;
        const char* category;
        const char* world_model;
        const char* proj_model;
        const char* scope;
        const char* reticle;
        const char* fire_sound;
        const char* reload_sound;
        const char* explosion_sound;
        int channel_ms;
        int flip_viewmodel;
        const char* lookup;
    } kWeapons[] = {
        /* Melee (Slot 2 -> key 3) */
        { 16, "cs16.knife", "Knife", 0, 400, 0, 0, 2, 500, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 65, 64, 1, "pistol", "models/p_knife.obj", NULL, NULL, NULL, "weapons/knife_slash1", NULL, NULL, 0, 1 },

        /* Pistols (Slot 1 -> key 2) */
        { 17, "cs16.glock18", "Glock-18", 28, 120, 20, 40, 1, 2200, 120, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_glock.obj", NULL, NULL, NULL, "weapons/glock18-1", "weapons/clipout1", NULL, 0, 0, "glock" },
        { 18, "cs16.usp", "USP .45", 34, 140, 12, 24, 1, 2400, 100, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_usp.obj", NULL, NULL, NULL, "weapons/usp_unsil-1", "weapons/usp_clipout", NULL, 0, 0 },
        { 19, "cs16.p228", "P228", 32, 130, 13, 26, 1, 2400, 52, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_p228.obj", NULL, NULL, NULL, "weapons/p228-1", "weapons/p228_clipout", NULL, 0, 0 },
        { 20, "cs16.deagle", "Desert Eagle", 54, 220, 7, 14, 1, 2500, 35, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_deagle.obj", NULL, NULL, NULL, "weapons/deagle-1", "weapons/de_clipout", NULL, 0, 0 },
        { 21, "cs16.fiveseven", "Five-Seven", 30, 120, 20, 40, 1, 2400, 100, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_fiveseven.obj", NULL, NULL, NULL, "weapons/fiveseven-1", "weapons/fiveseven_clipout", NULL, 0, 0, "fn57" },
        { 22, "cs16.elites", "Dual Elites", 28, 120, 30, 60, 1, 3500, 120, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "pistol", "models/p_fiveseven.obj", NULL, NULL, NULL, "weapons/elite_fire", "weapons/elite_clipout", NULL, 0, 0, "elite" },

        /* Shotguns (Slot 0 -> key 1) */
        { 23, "cs16.m3", "M3 Super 90", 26, 850, 8, 16, 0, 2800, 32, 0, 6, 3, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "shotgun", "models/p_m3.obj", NULL, NULL, NULL, "weapons/m3-1", "weapons/generic_shot_reload", NULL, 0, 0 },
        { 24, "cs16.xm1014", "XM1014", 22, 250, 7, 14, 0, 2600, 32, 1, 6, 3, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "shotgun", "models/p_xm1014.obj", NULL, NULL, NULL, "weapons/xm1014-1", "weapons/generic_shot_reload", NULL, 0, 0 },

        /* SMGs (Slot 0 -> key 1) */
        { 25, "cs16.mp5", "MP5 Navy", 26, 80, 30, 60, 0, 2600, 120, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "smg", "models/p_mp5.obj", NULL, NULL, NULL, "weapons/mp5-1", "weapons/mp5_clipout", NULL, 0, 0 },
        { 26, "cs16.tmp", "TMP", 22, 75, 30, 60, 0, 2100, 120, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "smg", "models/p_mp5.obj", NULL, NULL, NULL, "weapons/tmp-1", "weapons/generic_reload", NULL, 0, 0 },
        { 27, "cs16.mac10", "MAC-10", 29, 75, 30, 60, 0, 3100, 100, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "smg", "models/p_mp5.obj", NULL, NULL, NULL, "weapons/mac10-1", "weapons/mac10_clipout", NULL, 0, 0 },
        { 28, "cs16.ump45", "UMP45", 30, 105, 25, 50, 0, 3400, 100, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "smg", "models/p_mp5.obj", NULL, NULL, NULL, "weapons/ump45-1", "weapons/ump45_clipout", NULL, 0, 0 },
        { 29, "cs16.p90", "ES P90", 24, 70, 50, 100, 0, 3000, 100, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 35, 64, 0, "smg", "models/p_p90.obj", NULL, NULL, NULL, "weapons/p90-1", "weapons/p90_clipout", NULL, 0, 0 },

        /* Rifles & Snipers (Slot 0 -> key 1) */
        { 30, "cs16.galil", "IDF Defender", 30, 90, 35, 70, 0, 2600, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_galil.obj", NULL, NULL, NULL, "weapons/galil-1", "weapons/galil_clipout", NULL, 0, 0, "defender,idf" },
        { 31, "cs16.famas", "Clarion 5.56", 30, 85, 25, 50, 0, 2600, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_famas.obj", NULL, NULL, NULL, "weapons/famas-1", "weapons/famas_clipout", NULL, 0, 0, "clarion" },
        { 32, "cs16.ak47", "AK-47", 36, 100, 30, 60, 0, 2500, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_ak47.obj", NULL, NULL, NULL, "weapons/ak47-1", "weapons/ak47_clipout", NULL, 0, 0, "cv47,cv-47" },
        { 33, "cs16.m4a1", "M4A1 Carbine", 33, 90, 30, 60, 0, 3100, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_m4a1.obj", NULL, NULL, NULL, "weapons/m4a1_unsil-1", "weapons/m4a1_clipout", NULL, 0, 0 },
        { 34, "cs16.aug", "Bullpup", 32, 95, 30, 60, 0, 3300, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_m4a1.obj", NULL, NULL, NULL, "weapons/aug-1", "weapons/aug_clipout", NULL, 0, 0, "bullpup" },
        { 35, "cs16.sg552", "Krieg 552", 33, 95, 30, 60, 0, 3000, 90, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "rifle", "models/p_ak47.obj", NULL, NULL, NULL, "weapons/sg552-1", "weapons/sg552_clipout", NULL, 0, 0, "krieg552,sg-552" },
        { 36, "cs16.scout", "Schmidt Scout", 75, 1250, 10, 30, 0, 2000, 90, 0, 1, 0, 1, 30, 0, 0, 0, 0, 0, 0, 40, 64, 0, "sniper", "models/p_scout.obj", NULL, "sprites/scope_arc.tga", "cs16", "weapons/scout_fire-1.wav", "weapons/scout_clipout", NULL, 0, 0 },
        { 37, "cs16.awp", "AWP", 115, 1450, 10, 20, 0, 2800, 30, 0, 1, 0, 1, 20, 0, 0, 0, 0, 0, 0, 40, 64, 0, "sniper", "models/p_awp.obj", NULL, "sprites/scope_arc.tga", "cs16", "weapons/awp1", "weapons/awp_clipout", NULL, 0, 0 },
        { 38, "cs16.m249", "M249 Para", 32, 85, 100, 200, 0, 4600, 200, 1, 1, 2, 0, 0, 0, 0, 0, 0, 0, 0, 40, 64, 0, "heavy", "models/p_m4a1.obj", NULL, NULL, NULL, "weapons/m249-1", "weapons/m249_boxout.wav", NULL, 0, 0 },
        { 44, "cs16.g3sg1", "D3/AU-1", 80, 250, 20, 60, 0, 4600, 90, 1, 1, 0, 1, 30, 0, 0, 0, 0, 0, 0, 40, 64, 0, "sniper", "models/p_g3sg1.obj", NULL, "sprites/scope_arc.tga", "cs16", "weapons/g3sg1-1", "weapons/g3sg1_clipout", NULL, 0, 0, "d3au1,g3,d3au-1" },
        { 45, "cs16.sg550", "Krieg 550 Commando", 70, 240, 30, 90, 0, 3300, 90, 1, 1, 0, 1, 30, 0, 0, 0, 0, 0, 0, 40, 64, 0, "sniper", "models/p_sg550.obj", NULL, "sprites/scope_arc.tga", "cs16", "weapons/sg550-1", "weapons/sg550_clipout", NULL, 0, 0, "krieg550,sg-550" },

        /* Equipment (Slot 3 -> key 4/5) */
        { 39, "cs16.c4", "C4 Explosive", 0, 500, 1, 1, 3, 0, 1, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 64, 1, "grenade", "models/p_c4.obj", NULL, NULL, NULL, "weapons/c4_plant", NULL, "weapons/c4_explode1.wav", 3500, 0 },
        { 41, "cs16.hegrenade", "HE Grenade", 98, 800, 1, 1, 3, 0, 1, 0, 1, 0, 0, 0, 2, 720, 2000, 260, 98, 1, 0, 64, 0, "grenade", "models/p_hegrenade.obj", "models/w_hegrenade.obj", NULL, NULL, "weapons/pinpull", NULL, "weapons/explode3", 0, 0 },
        { 42, "cs16.flashbang", "Flashbang", 0, 800, 1, 1, 3, 0, 1, 0, 1, 0, 0, 0, 2, 720, 2200, 0, 0, 1, 0, 64, 0, "grenade", "models/p_flashbang.obj", "models/w_flashbang.obj", NULL, NULL, "weapons/pinpull", NULL, "weapons/flashbang-1", 0, 0 },
        { 43, "cs16.smokegrenade", "Smoke Grenade", 0, 800, 1, 1, 3, 0, 1, 0, 1, 0, 0, 0, 2, 720, 3000, 0, 0, 1, 0, 64, 0, "grenade", "models/p_smokegrenade.obj", "models/w_smokegrenade.obj", NULL, NULL, "weapons/pinpull", NULL, "weapons/sg_explode", 0, 0 }
    };

    static const struct {
        int base_id;
        int id;
        const char* name;
        const char* display;
        int damage;
        int fire_delay_ms;
        int automatic;
        int switch_ms;
        int burst_interval_ms;
        const char* fire_sound;
    } kModes[] = {
        { 17, 46, "cs16.glock18_burst", "Glock-18 (Burst)", 28, 400, 0, 100, 65, NULL },
        { 18, 47, "cs16.usp_silenced", "USP .45 (Silenced)", 30, 140, 0, 3108, 0, "weapons/usp1" },
        { 31, 48, "cs16.famas_burst", "Clarion 5.56 (Burst)", 34, 450, 0, 100, 55, NULL },
        { 33, 49, "cs16.m4a1_silenced", "M4A1 Carbine (Silenced)", 32, 90, 1, 2000, 0, "weapons/m4a1-1" },
    };

    const size_t num_weapons = sizeof(kWeapons) / sizeof(kWeapons[0]);
    for (size_t i = 0; i < num_weapons; ++i) {
        hxWeaponDesc w;
        memset(&w, 0, sizeof(w));
        w.version = HELIX_WEAPON_DESC_VERSION;
        w.struct_size = sizeof(hxWeaponDesc);
        w.id = kWeapons[i].id;
        w.name = kWeapons[i].name;
        w.display_name = kWeapons[i].display;
        w.damage = kWeapons[i].damage;
        w.fire_delay_ms = kWeapons[i].fire_delay;
        w.mag_size = kWeapons[i].mag_size;
        w.start_ammo = kWeapons[i].start_ammo;
        w.slot = kWeapons[i].slot;
        w.reload_ms = kWeapons[i].reload_ms;
        w.max_ammo = kWeapons[i].max_ammo;
        w.automatic = kWeapons[i].automatic;
        w.pellets = kWeapons[i].pellets;
        w.spread_deg = kWeapons[i].spread_deg;
        w.ammo_per_shot = 1;
        w.melee_damage = kWeapons[i].melee_dmg;
        w.melee_range = kWeapons[i].melee_range ? kWeapons[i].melee_range : 64;
        w.melee_delay_ms = 400;
        w.clip_only = kWeapons[i].clip_only;
        w.ads = kWeapons[i].ads;
        w.ads_fov = kWeapons[i].ads_fov ? kWeapons[i].ads_fov : 55;
        w.ads_in_ms = 1;
        w.ads_out_ms = 1;
        w.projectile_type = kWeapons[i].proj_type;
        w.projectile_speed = kWeapons[i].proj_speed;
        w.fuse_ms = kWeapons[i].fuse_ms;
        w.explosion_radius = kWeapons[i].expl_radius;
        w.explosion_damage = kWeapons[i].expl_damage;
        w.disposable = kWeapons[i].disposable;
        w.category = kWeapons[i].category;
        w.world_model = kWeapons[i].world_model;
        w.projectile_model = kWeapons[i].proj_model;
        w.scope = kWeapons[i].scope;
        w.reticle = kWeapons[i].reticle;
        w.fire_sound = kWeapons[i].fire_sound;
        w.reload_sound = kWeapons[i].reload_sound;
        w.explosion_sound = kWeapons[i].explosion_sound;
        w.pickup_sound = "items/gunpickup2";
        w.raise_sound = cs16_raise_sound(kWeapons[i].name, kWeapons[i].category);
        w.bounce_sound = cs16_bounce_sound(kWeapons[i].name);
        w.channel_ms = kWeapons[i].channel_ms;
        w.flip_viewmodel = kWeapons[i].flip_viewmodel;
        w.lookup = kWeapons[i].lookup;
        cs16_fill_recoil(&w, kWeapons[i].category, kWeapons[i].pellets);
        if (kWeapons[i].id == 16) {
            w.melee_slash = 25;
            w.melee_slash_back = 40;
            w.melee_stab = 65;
            w.melee_stab_back = 195;
            w.melee_stab_ms = 1000;
            w.melee_slash_sound = "weapons/knife_slash1";
            w.melee_slash2_sound = "weapons/knife_slash2";
            w.melee_stab_sound = "weapons/knife_stab";
        }

        hxWeaponDesc alternate = {0};
        for (size_t j = 0; j < sizeof(kModes) / sizeof(kModes[0]); ++j) {
            if (kModes[j].base_id != w.id) continue;
            w.alternate = kModes[j].name;
            w.alt_raise_ms = kModes[j].switch_ms;
            alternate = w;
            alternate.id = kModes[j].id;
            alternate.name = kModes[j].name;
            alternate.alternate = w.name;
            alternate.display_name = kModes[j].display;
            alternate.damage = kModes[j].damage;
            alternate.fire_delay_ms = kModes[j].fire_delay_ms;
            alternate.automatic = kModes[j].automatic;
            alternate.burst_interval_ms = kModes[j].burst_interval_ms;
            alternate.burst_count = alternate.burst_interval_ms ? 3 : 0;
            if (kModes[j].fire_sound) alternate.fire_sound = kModes[j].fire_sound;
            alternate.lookup = NULL;
            break;
        }
        if (!host->pack->define_weapon(host->pack->context, &w)) return 0;
        if (alternate.id && !host->pack->define_weapon(host->pack->context, &alternate)) return 0;
        if (w.id >= 17 && w.id <= 21) {
            static const char* const down[] = {"cs16.shield_glock18","cs16.shield_usp",
                "cs16.shield_p228","cs16.shield_deagle","cs16.shield_fiveseven"};
            static const char* const up[] = {"cs16.shield_glock18_up","cs16.shield_usp_up",
                "cs16.shield_p228_up","cs16.shield_deagle_up","cs16.shield_fiveseven_up"};
            static const char* const world[] = {"models/shield/p_shield_glock18.obj",
                "models/shield/p_shield_usp.obj","models/shield/p_shield_p228.obj",
                "models/shield/p_shield_deagle.obj","models/shield/p_shield_fiveseven.obj"};
            const int j = w.id - 17;
            w.lookup = NULL;
            w.id = 50 + 2 * j;
            w.name = down[j];
            w.alternate = up[j];
            w.world_model = world[j];
            w.alt_raise_ms = 480;
            if (!host->pack->define_weapon(host->pack->context, &w)) return 0;
            w.id++;
            w.name = up[j];
            w.alternate = down[j];
            w.damage = w.melee_damage = 0;
            if (!host->pack->define_weapon(host->pack->context, &w)) return 0;
        }
    }
    return 1;
}

static int cs16_define_items(const hxHostFacade* host) {
    /* define_item is optional. A short or empty table skips items. */
    if (!pack_field_ready(host->pack, offsetof(hxPackService, define_item) + sizeof(host->pack->define_item)) ||
        !host->pack->define_item)
        return 1;

    static const struct {
        const char* name;
        int kind; /* 1: health, 2: armor, 3: ammo */
        int amount;
        const char* weapon;
    } kItems[] = {
        { "cs16.item_kevlar", 2, 100, NULL },
        { "cs16.item_assaultsuit", 2, 100, NULL },
        { "cs16.ammo_9mm", 3, 30, "cs16.glock18" },
        { "cs16.ammo_45acp", 3, 12, "cs16.usp" },
        { "cs16.ammo_50ae", 3, 7, "cs16.deagle" },
        { "cs16.ammo_556nato", 3, 30, "cs16.m4a1" },
        { "cs16.ammo_762nato", 3, 30, "cs16.ak47" },
        { "cs16.ammo_buckshot", 3, 8, "cs16.m3" },
        { "cs16.ammo_338mag", 3, 10, "cs16.awp" }
    };

    const size_t num_items = sizeof(kItems) / sizeof(kItems[0]);
    for (size_t i = 0; i < num_items; ++i) {
        hxItemDesc it;
        memset(&it, 0, sizeof(it));
        it.version = HELIX_ITEM_DESC_VERSION;
        it.struct_size = sizeof(hxItemDesc);
        it.name = kItems[i].name;
        it.kind = kItems[i].kind;
        it.amount = kItems[i].amount;
        it.weapon = kItems[i].weapon;

        if (!host->pack->define_item(host->pack->context, &it)) return 0;
    }
    return 1;
}

static int cs16_setup_simulation(const hxHostFacade* host) {
    if (host->struct_size < offsetof(hxHostFacade, simulation) + sizeof(host->simulation))
        return 1;
    if (!host->simulation ||
        host->simulation->struct_size < offsetof(hxSimulationService, register_controller) + sizeof(host->simulation->register_controller) ||
        !host->simulation->register_controller)
        return 1;

    Cs16SimState* state = (Cs16SimState*)calloc(1, sizeof(Cs16SimState));
    if (!state) return 0;
    state->service = host->simulation;

    hxSimulationController ctrl;
    memset(&ctrl, 0, sizeof(ctrl));
    ctrl.version = HELIX_SIMULATION_CONTROLLER_VERSION;
    ctrl.struct_size = sizeof(hxSimulationController);
    ctrl.id = "cs16.simulation";
    ctrl.userdata = state;
    ctrl.frame = cs16_sim_frame;
    ctrl.shutdown = cs16_sim_stop;

    if (!host->simulation->register_controller(host->simulation->context, &ctrl)) {
        free(state);
        return 0;
    }
    return 1;
}

static int cs16_setup(const hxHostFacade* host, int is_server) {
    if (!host || host->version != HELIX_HOST_FACADE_VERSION ||
        host->struct_size < offsetof(hxHostFacade, pack) + sizeof(host->pack)) {
        return 0;
    }

    /* 0. VFS layers & discard */
    if (host->vfs && host->vfs->struct_size >= offsetof(hxVfsService, discard_name) + sizeof(host->vfs->discard_name)) {
        if (host->vfs->add_game_layer) host->vfs->add_game_layer(host->vfs->context, "valve");
        if (host->vfs->discard_prefix_on) {
            host->vfs->discard_prefix_on(host->vfs->context, "valve", "maps");
            host->vfs->discard_prefix_on(host->vfs->context, "valve", "cl_dlls");
            host->vfs->discard_prefix_on(host->vfs->context, "basehelix", "maps");
        }
        if (host->vfs->discard_name) {
            host->vfs->discard_name(host->vfs->context, "config.cfg");
        }
    }

    /* 1. Rules */
    if (pack_field_ready(host->pack, offsetof(hxPackService, set_rules) + sizeof(host->pack->set_rules)) &&
        host->pack->set_rules) {
        static const char kCs16Rules[] =
            "gametype=de\n"
            "teamplay=1\n"
            "voiceffa=dm\n"
            "sound2d=radio/\n"
            "timelimit=25\n"
            "fraglimit=0\n"
            "maxhealth=100\n"
            "maxarmor=100\n"
            "speed=250\n"
            "mapprefixes=de_:de,cs_:cs,as_:as\n"
            "viewfx=he_sprite:cs16.hegrenade,flash:flash,smoke:cs16.smokegrenade,nightvision:ui_cs16_nvg,bomb_led:particle/cs16_c4_led,flashlight:ui_cs16_flashlight,lighting:classic\n"
            "stance=noprone\n"
            "plant=1\n"
            "breakflags=triggeronly\n"
            "spawnclass=class1:info_player_deathmatch,class2:info_player_start\n"
            "playercmd=buy,buymenu,drop,buyammo1,buyammo2,autobuy,rebuy,jointeam,joinclass,chooseteam,spectate,spec_mode,spec_menu,votemap,listmaps,team_auto,team_t,team_ct,slot4,slot5,weap3,weap5,cycle_grenade,invnextnade,nightvision,flashlight,weapon_hegrenade,weapon_flashbang,weapon_smokegrenade,weapon_c4\n"
            "quickmessage=radio1,radio2,radio3\n"
            "keycmd=F:flashlight,N:nightvision,V:quickmessage,Z:quickmessage radio1,X:quickmessage radio2,C:quickmessage radio3,B:buymenu,M:chooseteam,Q:lastinv,G:drop,comma:buy primammo,period:buy secammo\n"
            "controls=ads,aim:mouse2,weap3:4,pistol:3\n"
            "mapcvar=ui_voice_allies,ui_voice_axis\n"
            "voicecvar=team:1:ui_voice_axis,default:ui_voice_allies,menu:weapon_\n"
            "gametypename=de:Bomb Defusal,cs:Hostage Rescue,as:VIP Assassination\n"
            "reticle=cs16:full\n"
            "scopearc=sprites/scope_arc_nw.tga:sprites/scope_arc_ne.tga:sprites/scope_arc_sw.tga:sprites/scope_arc.tga\n"
            "spectator=ui_cs16_spectator_target\n"
            "hudreset=ui_cs16_armor:0,ui_cs16_motd:,ui_cs16_flashlight_charge:100,ui_cs16_carrier:0,ui_cs16_slot1:,ui_cs16_slot2:,ui_cs16_slot3:,ui_cs16_slot4:,ui_cs16_flash:,ui_cs16_smoke:,ui_cs16_flash2:,ui_cs16_kit:0\n"
            "weaponroll=cs16.\n"
            "weaponswitch=cs16.\n"
            "botpenetration=1\n"
            "penetration=prefix:cs16.,name:cs16.awp:52,category:sniper:42,category:rifle:32,category:heavy:32,name:cs16.deagle:24\n"
            "viewmodel=prefix:cs16.,suffix:_burst,suffix:_silenced,rename:elites:elite,fallback:glock18:v_glock,fallback:glock18_burst:v_glock,breathe:1\n"
            "viewclip=prefix:cs16.,suffix:_silenced,idle:cs16.glock18,idle:cs16.glock18_burst,idle:cs16.famas,idle:cs16.famas_burst\n";
        if (!host->pack->set_rules(host->pack->context, kCs16Rules)) return 0;
    }

    /* 2. Weapons */
    if (!cs16_define_weapons(host)) return 0;

    /* 3. Items */
    if (!cs16_define_items(host)) return 0;

    /* 4. Server-only simulation controller */
    if (is_server) {
        if (!cs16_setup_simulation(host)) return 0;
    }

    /* 5. Request default map if request_map is available */
    if (host->pack && host->pack->struct_size >= offsetof(hxPackService, request_map) + sizeof(host->pack->request_map) &&
        host->pack->request_map) {
        static const hxMapRequest req = {
            HELIX_MAP_REQUEST_VERSION,
            sizeof(hxMapRequest),
            "hxmap",
            "maps/de_dust2.hxmap",
            NULL,
            0,
            NULL,
            0
        };
        host->pack->request_map(host->pack->context, &req);
    }

    return 1;
}

CS16_PACK_EXPORT int HELIX_HOST_CALL helix_game_server(const hxHostFacade* host) {
    return cs16_setup(host, 1);
}

CS16_PACK_EXPORT int HELIX_HOST_CALL helix_game_client(const hxHostFacade* host) {
    return cs16_setup(host, 0);
}
