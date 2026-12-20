#include "cs16_weapon.h"
#include <ctype.h>
#include <stddef.h>

static int same_name(const char* a, const char* b) {
    if (!a || !b) return 0;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static const Cs16Weapon kWeapons[] = {
    { "glock",        400,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,   20 },
    { "usp",          500,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,   12 },
    { "p228",         600,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,   13 },
    { "deagle",       650,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,    7 },
    { "elite",        800,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,   30 },
    { "fiveseven",    750,  1, CS16_CLASS_PISTOL,  CS16_NADE_NONE,   20 },
    { "m3",          1700,  0, CS16_CLASS_SHOTGUN, CS16_NADE_NONE,    8 },
    { "xm1014",      3000,  0, CS16_CLASS_SHOTGUN, CS16_NADE_NONE,    7 },
    { "tmp",         1250,  0, CS16_CLASS_SMG,     CS16_NADE_NONE,   30 },
    { "mac10",       1400,  0, CS16_CLASS_SMG,     CS16_NADE_NONE,   30 },
    { "mp5",         1500,  0, CS16_CLASS_SMG,     CS16_NADE_NONE,   30 },
    { "ump45",       1700,  0, CS16_CLASS_SMG,     CS16_NADE_NONE,   25 },
    { "p90",         2350,  0, CS16_CLASS_SMG,     CS16_NADE_NONE,   50 },
    { "galil",       2000,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   35 },
    { "famas",       2250,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   25 },
    { "ak47",        2500,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   30 },
    { "m4a1",        3100,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   30 },
    { "sg552",       3500,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   30 },
    { "aug",         3500,  0, CS16_CLASS_RIFLE,   CS16_NADE_NONE,   30 },
    { "scout",       2750,  0, CS16_CLASS_SNIPER,  CS16_NADE_NONE,   10 },
    { "sg550",       4200,  0, CS16_CLASS_SNIPER,  CS16_NADE_NONE,   30 },
    { "awp",         4750,  0, CS16_CLASS_SNIPER,  CS16_NADE_NONE,   10 },
    { "g3sg1",       5000,  0, CS16_CLASS_SNIPER,  CS16_NADE_NONE,   20 },
    { "m249",        5750,  0, CS16_CLASS_HEAVY,   CS16_NADE_NONE,  100 },
    { "flashbang",    200,  3, CS16_CLASS_GRENADE, CS16_NADE_FLASH,   1 },
    { "smokegrenade", 300,  3, CS16_CLASS_GRENADE, CS16_NADE_SMOKE,   1 },
    { "hegrenade",    300,  3, CS16_CLASS_GRENADE, CS16_NADE_HE,      1 }
};

static const char* alias_of(const Cs16Weapon* weapon, const char* name) {
    if (same_name(name, weapon->id)) return weapon->id;
    if (same_name(weapon->id, "glock") && same_name(name, "glock18")) return weapon->id;
    if (same_name(weapon->id, "elite") && same_name(name, "elites")) return weapon->id;
    if (same_name(weapon->id, "fiveseven") && (same_name(name, "fn57") || same_name(name, "fiveseven"))) return weapon->id;
    if (same_name(weapon->id, "g3sg1") && (same_name(name, "d3au1") || same_name(name, "g3") || same_name(name, "d3au-1"))) return weapon->id;
    if (same_name(weapon->id, "sg550") && (same_name(name, "krieg550") || same_name(name, "krieg550commando") || same_name(name, "sg-550"))) return weapon->id;
    if (same_name(weapon->id, "sg552") && (same_name(name, "krieg552") || same_name(name, "krieg552commando") || same_name(name, "sg-552"))) return weapon->id;
    if (same_name(weapon->id, "ak47") && (same_name(name, "cv47") || same_name(name, "cv-47"))) return weapon->id;
    if (same_name(weapon->id, "aug") && same_name(name, "bullpup")) return weapon->id;
    if (same_name(weapon->id, "galil") && (same_name(name, "defender") || same_name(name, "idf"))) return weapon->id;
    if (same_name(weapon->id, "famas") && same_name(name, "clarion")) return weapon->id;
    if (same_name(weapon->id, "flashbang") && same_name(name, "flash")) return weapon->id;
    if (same_name(weapon->id, "smokegrenade") && same_name(name, "sgren")) return weapon->id;
    if (same_name(weapon->id, "hegrenade") && same_name(name, "hegren")) return weapon->id;
    return NULL;
}

const Cs16Weapon* cs16_weapon_find(const char* name) {
    if (!name || !name[0]) return NULL;
    for (int i = 0; i < (int)(sizeof(kWeapons) / sizeof(kWeapons[0])); ++i) {
        if (alias_of(&kWeapons[i], name)) return &kWeapons[i];
    }
    return NULL;
}

int cs16_weapon_max_reserve(const Cs16Weapon* weapon) {
    if (!weapon || weapon->nade != CS16_NADE_NONE || weapon->mag <= 0) return 0;
    return weapon->mag * 3;
}

const char* cs16_weapon_alias(const char* name, int team) {
    static const struct { const char* alias; const char* t; const char* ct; } kAlias[] = {
        { "slot1_5", "elites", "fiveseven" },
        { "slot3_1", "mac10",  "tmp" },
        { "slot4_1", "galil",  "famas" },
        { "slot4_2", "ak47",   "scout" },
        { "slot4_3", "scout",  "m4a1" },
        { "slot4_4", "sg552",  "aug" },
        { "slot4_5", "awp",    "sg550" },
        { "slot4_6", "g3sg1",  "awp" }
    };
    if (!name) return NULL;
    for (int i = 0; i < (int)(sizeof(kAlias) / sizeof(kAlias[0])); ++i) {
        if (!same_name(name, kAlias[i].alias)) continue;
        return team == 1 ? kAlias[i].t : kAlias[i].ct;
    }
    return NULL;
}
