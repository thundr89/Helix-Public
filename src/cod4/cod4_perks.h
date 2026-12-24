/*
 * cod4_perks.h — Call of Duty 4: Modern Warfare (IW3) perk model and damage
 *                modifiers, for use by cod4_sgame.c.
 *
 * Pure C99. Depends only on <stdint.h>, <stddef.h>, <string.h>, <stdio.h>.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#ifndef COD4_PERKS_H
#define COD4_PERKS_H

#include <stdint.h>
#include <stddef.h>

#define COD4_PERK_MAX_CLIENTS 64

typedef enum Cod4PerkBits {
    COD4_PERK_NONE               = 0u,
    /* Tier 1 */
    COD4_PERK_EXTRAAMMO          = 1u << 0,  /* specialty_extraammo (Bandolier) */
    COD4_PERK_SPECIALGRENADE     = 1u << 1,  /* specialty_specialgrenade */
    COD4_PERK_FRAGGRENADE        = 1u << 2,  /* specialty_fraggrenade */
    COD4_PERK_DETECTEXPLOSIVE    = 1u << 3,  /* specialty_detectexplosive (Bomb Squad) */
    /* Tier 2 */
    COD4_PERK_BULLETDAMAGE       = 1u << 4,  /* specialty_bulletdamage (Stopping Power: 1.4x bullet dmg) */
    COD4_PERK_ARMORVEST          = 1u << 5,  /* specialty_armorvest (Juggernaut: 0.75x incoming dmg) */
    COD4_PERK_FASTRELOAD         = 1u << 6,  /* specialty_fastreload (Sleight of Hand) */
    COD4_PERK_ROF                = 1u << 7,  /* specialty_rof (Double Tap) */
    COD4_PERK_GPSJAMMER          = 1u << 8,  /* specialty_gpsjammer (UAV Jammer) */
    COD4_PERK_TWOPRIMARIES       = 1u << 9,  /* specialty_twoprimaries (Overkill) */
    COD4_PERK_EXPLOSIVEDAMAGE    = 1u << 10, /* specialty_explosivedamage (Sonic Boom: 1.25x expl dmg) */
    /* Tier 3 */
    COD4_PERK_LONGERSPRINT       = 1u << 11, /* specialty_longersprint (Extreme Conditioning) */
    COD4_PERK_BULLETACCURACY     = 1u << 12, /* specialty_bulletaccuracy (Steady Aim) */
    COD4_PERK_BULLETPENETRATION  = 1u << 13, /* specialty_bulletpenetration (Deep Impact) */
    COD4_PERK_GRENADEPULLDEATH   = 1u << 14, /* specialty_grenadepulldeath (Martyrdom) */
    COD4_PERK_PISTOLDEATH        = 1u << 15, /* specialty_pistoldeath (Last Stand) */
    COD4_PERK_QUIETER            = 1u << 16, /* specialty_quieter (Dead Silence) */
    COD4_PERK_HOLDBREATH         = 1u << 17, /* specialty_holdbreath (Iron Lungs) */
    COD4_PERK_PARABOLIC          = 1u << 18  /* specialty_parabolic (Eavesdrop) */
} Cod4PerkBits;

typedef struct Cod4PerkState {
    uint32_t client_perks[COD4_PERK_MAX_CLIENTS];
    char vision_naked[64];
    float fog_start;
    float fog_halfway;
    float fog_color[3];
    float fog_transition;
} Cod4PerkState;

uint32_t cod4_perk_bit_from_name(const char* name);
const char* cod4_perk_name_from_bit(uint32_t bit);
uint32_t cod4_perk_defaults_for_class(int class_index);

void cod4_perks_init(Cod4PerkState* st);
void cod4_perks_clear_client(Cod4PerkState* st, int client_num);
int  cod4_perks_set_client(Cod4PerkState* st, int client_num, const char* perk_name);
int  cod4_perks_unset_client(Cod4PerkState* st, int client_num, const char* perk_name);
int  cod4_perks_has_client(const Cod4PerkState* st, int client_num, const char* perk_name);
void cod4_perks_format_client(const Cod4PerkState* st, int client_num, char* out, size_t cap);

int cod4_perks_apply_damage(const Cod4PerkState* st,
                            int victim, int attacker,
                            int base_damage, int cause, int hit_group,
                            const char* means, const char* weapon);

#endif /* COD4_PERKS_H */

#ifdef COD4_PERKS_IMPLEMENTATION
#ifndef COD4_PERKS_IMPLEMENTATION_ONCE
#define COD4_PERKS_IMPLEMENTATION_ONCE

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>

#define COD4_ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

enum {
    COD4_CAUSE_UNKNOWN    = 0,
    COD4_CAUSE_BULLET     = 1,
    COD4_CAUSE_PROJECTILE = 2,
    COD4_CAUSE_SPLASH     = 3,
    COD4_CAUSE_GRENADE    = 4,
    COD4_CAUSE_FALLING    = 5,
    COD4_CAUSE_TRIGGER    = 6
};

#define COD4_MELEE_DAMAGE 135
#define COD4_MULT_HEADSHOT_NUM   14
#define COD4_MULT_HEADSHOT_DEN   10
#define COD4_MULT_STOPPING_NUM   14
#define COD4_MULT_STOPPING_DEN   10
#define COD4_MULT_SONIC_NUM      125
#define COD4_MULT_SONIC_DEN      100
#define COD4_MULT_JUGGER_NUM     75
#define COD4_MULT_JUGGER_DEN     100

static int cod4_ascii_lower(int c) {
    if (c >= 'A' && c <= 'Z') return c - 'A' + 'a';
    return c;
}

static int cod4_ci_equal(const char* a, const char* b) {
    if (a == NULL || b == NULL) return 0;
    for (;;) {
        int ca = cod4_ascii_lower((int)(unsigned char)a[0]);
        int cb = cod4_ascii_lower((int)(unsigned char)b[0]);
        if (ca != cb) return 0;
        if (ca == 0) return 1;
        ++a;
        ++b;
    }
}

static int cod4_ci_contains(const char* haystack, const char* needle) {
    size_t i, j, nlen;
    if (haystack == NULL || needle == NULL) return 0;
    nlen = strlen(needle);
    if (nlen == 0u) return 1;
    for (i = 0; haystack[i] != '\0'; ++i) {
        for (j = 0; j < nlen; ++j) {
            if (haystack[i + j] == '\0') return 0;
            if (cod4_ascii_lower((int)(unsigned char)haystack[i + j]) !=
                cod4_ascii_lower((int)(unsigned char)needle[j])) break;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static void cod4_normalize_name(const char* src, char* dst, size_t cap) {
    size_t i, w = 0, len;
    if (dst == NULL || cap == 0u) return;
    dst[0] = '\0';
    if (src == NULL) return;
    for (i = 0; src[i] != '\0'; ++i) {
        int lo = cod4_ascii_lower((int)(unsigned char)src[i]);
        if (lo >= 'a' && lo <= 'z') {
            if (w + 1u < cap) { dst[w++] = (char)lo; }
        }
    }
    dst[w] = '\0';
    if (strncmp(dst, "specialty", 9) == 0) {
        len = strlen(dst);
        if (len > 9u) memmove(dst, dst + 9, len - 9u + 1u);
        else dst[0] = '\0';
    }
}

static void cod4_copy_string(char* dst, size_t cap, const char* src) {
    size_t len;
    if (dst == NULL || cap == 0u) return;
    if (src == NULL) { dst[0] = '\0'; return; }
    len = strlen(src);
    if (len >= cap) len = cap - 1u;
    memcpy(dst, src, len);
    dst[len] = '\0';
}

static void cod4_append_string(char* dst, size_t cap, size_t* used, const char* src) {
    size_t len;
    if (dst == NULL || src == NULL || used == NULL) return;
    if (*used + 1u >= cap) return;
    len = strlen(src);
    if (len > cap - *used - 1u) len = cap - *used - 1u;
    memcpy(dst + *used, src, len);
    *used += len;
    dst[*used] = '\0';
}

static int cod4_scale_damage(int dmg, int num, int den) {
    int64_t v, q, r;
    if (num <= 0 || den <= 0) return dmg;
    v = (int64_t)dmg * (int64_t)num;
    q = v / (int64_t)den;
    r = v % (int64_t)den;
    if (r * 2 >= (int64_t)den) ++q;
    return (int)q;
}

typedef struct Cod4PerkEntry {
    const char* key;
    uint32_t    bit;
    const char* gsc_name;
} Cod4PerkEntry;

static const Cod4PerkEntry kCod4PerkTable[] = {
    { "extraammo",           COD4_PERK_EXTRAAMMO,         "specialty_extraammo" },
    { "bandolier",           COD4_PERK_EXTRAAMMO,         "specialty_extraammo" },
    { "specialgrenade",      COD4_PERK_SPECIALGRENADE,    "specialty_specialgrenade" },
    { "fraggrenade",         COD4_PERK_FRAGGRENADE,       "specialty_fraggrenade" },
    { "detectexplosive",     COD4_PERK_DETECTEXPLOSIVE,   "specialty_detectexplosive" },
    { "bombsquad",           COD4_PERK_DETECTEXPLOSIVE,   "specialty_detectexplosive" },
    { "bulletdamage",        COD4_PERK_BULLETDAMAGE,      "specialty_bulletdamage" },
    { "stoppingpower",       COD4_PERK_BULLETDAMAGE,      "specialty_bulletdamage" },
    { "armorvest",           COD4_PERK_ARMORVEST,         "specialty_armorvest" },
    { "juggernaut",          COD4_PERK_ARMORVEST,         "specialty_armorvest" },
    { "fastreload",          COD4_PERK_FASTRELOAD,        "specialty_fastreload" },
    { "sleightofhand",       COD4_PERK_FASTRELOAD,        "specialty_fastreload" },
    { "rof",                 COD4_PERK_ROF,               "specialty_rof" },
    { "doubletap",           COD4_PERK_ROF,               "specialty_rof" },
    { "gpsjammer",           COD4_PERK_GPSJAMMER,         "specialty_gpsjammer" },
    { "uavjammer",           COD4_PERK_GPSJAMMER,         "specialty_gpsjammer" },
    { "twoprimaries",        COD4_PERK_TWOPRIMARIES,      "specialty_twoprimaries" },
    { "overkill",            COD4_PERK_TWOPRIMARIES,      "specialty_twoprimaries" },
    { "explosivedamage",     COD4_PERK_EXPLOSIVEDAMAGE,   "specialty_explosivedamage" },
    { "sonicboom",           COD4_PERK_EXPLOSIVEDAMAGE,   "specialty_explosivedamage" },
    { "longersprint",        COD4_PERK_LONGERSPRINT,      "specialty_longersprint" },
    { "extremeconditioning", COD4_PERK_LONGERSPRINT,      "specialty_longersprint" },
    { "bulletaccuracy",      COD4_PERK_BULLETACCURACY,    "specialty_bulletaccuracy" },
    { "steadyaim",           COD4_PERK_BULLETACCURACY,    "specialty_bulletaccuracy" },
    { "bulletpenetration",   COD4_PERK_BULLETPENETRATION, "specialty_bulletpenetration" },
    { "deepimpact",          COD4_PERK_BULLETPENETRATION, "specialty_bulletpenetration" },
    { "grenadepulldeath",    COD4_PERK_GRENADEPULLDEATH,  "specialty_grenadepulldeath" },
    { "martyrdom",           COD4_PERK_GRENADEPULLDEATH,  "specialty_grenadepulldeath" },
    { "pistoldeath",         COD4_PERK_PISTOLDEATH,       "specialty_pistoldeath" },
    { "laststand",           COD4_PERK_PISTOLDEATH,       "specialty_pistoldeath" },
    { "quieter",             COD4_PERK_QUIETER,           "specialty_quieter" },
    { "deadsilence",         COD4_PERK_QUIETER,           "specialty_quieter" },
    { "holdbreath",          COD4_PERK_HOLDBREATH,        "specialty_holdbreath" },
    { "ironlungs",           COD4_PERK_HOLDBREATH,        "specialty_holdbreath" },
    { "parabolic",           COD4_PERK_PARABOLIC,         "specialty_parabolic" },
    { "eavesdrop",           COD4_PERK_PARABOLIC,         "specialty_parabolic" }
};

uint32_t cod4_perk_bit_from_name(const char* name) {
    char norm[64];
    size_t i;
    if (name == NULL || name[0] == '\0') return 0u;
    cod4_normalize_name(name, norm, sizeof(norm));
    if (norm[0] == '\0') return 0u;
    for (i = 0; i < COD4_ARRAY_COUNT(kCod4PerkTable); ++i) {
        if (cod4_ci_equal(norm, kCod4PerkTable[i].key)) return kCod4PerkTable[i].bit;
    }
    return 0u;
}

const char* cod4_perk_name_from_bit(uint32_t bit) {
    size_t i;
    if (bit == 0u || (bit & (bit - 1u)) != 0u) return NULL;
    for (i = 0; i < COD4_ARRAY_COUNT(kCod4PerkTable); ++i) {
        if (kCod4PerkTable[i].bit == bit) return kCod4PerkTable[i].gsc_name;
    }
    return NULL;
}

uint32_t cod4_perk_defaults_for_class(int class_index) {
    static const uint32_t kDefaults[5] = {
        (uint32_t)(COD4_PERK_BULLETDAMAGE | COD4_PERK_BULLETPENETRATION), /* assault */
        (uint32_t)(COD4_PERK_EXTRAAMMO | COD4_PERK_GPSJAMMER | COD4_PERK_BULLETACCURACY), /* specops */
        (uint32_t)(COD4_PERK_ARMORVEST | COD4_PERK_BULLETPENETRATION),    /* heavygunner */
        (uint32_t)(COD4_PERK_EXPLOSIVEDAMAGE | COD4_PERK_LONGERSPRINT),   /* demolitions */
        (uint32_t)(COD4_PERK_BULLETDAMAGE | COD4_PERK_HOLDBREATH)         /* sniper */
    };
    if (class_index < 0 || class_index >= 5) return 0u;
    return kDefaults[class_index];
}

void cod4_perks_init(Cod4PerkState* st) {
    if (st == NULL) return;
    memset(st, 0, sizeof(*st));
}

void cod4_perks_clear_client(Cod4PerkState* st, int client_num) {
    if (st == NULL || client_num < 0 || client_num >= COD4_PERK_MAX_CLIENTS) return;
    st->client_perks[client_num] = 0u;
}

int cod4_perks_set_client(Cod4PerkState* st, int client_num, const char* perk_name) {
    uint32_t bit;
    if (st == NULL || perk_name == NULL || client_num < 0 || client_num >= COD4_PERK_MAX_CLIENTS) return 0;
    bit = cod4_perk_bit_from_name(perk_name);
    if (bit == 0u) return 0;
    st->client_perks[client_num] |= bit;
    return 1;
}

int cod4_perks_unset_client(Cod4PerkState* st, int client_num, const char* perk_name) {
    uint32_t bit;
    if (st == NULL || perk_name == NULL || client_num < 0 || client_num >= COD4_PERK_MAX_CLIENTS) return 0;
    bit = cod4_perk_bit_from_name(perk_name);
    if (bit == 0u) return 0;
    st->client_perks[client_num] &= ~bit;
    return 1;
}

int cod4_perks_has_client(const Cod4PerkState* st, int client_num, const char* perk_name) {
    uint32_t bit;
    if (st == NULL || perk_name == NULL || client_num < 0 || client_num >= COD4_PERK_MAX_CLIENTS) return 0;
    bit = cod4_perk_bit_from_name(perk_name);
    if (bit == 0u) return 0;
    return ((st->client_perks[client_num] & bit) != 0u) ? 1 : 0;
}

void cod4_perks_format_client(const Cod4PerkState* st, int client_num, char* out, size_t cap) {
    char tmp[256];
    size_t used = 0, i;
    int first = 1;
    uint32_t mask;
    if (out == NULL || cap == 0u) return;
    out[0] = '\0';
    if (st == NULL || client_num < 0 || client_num >= COD4_PERK_MAX_CLIENTS) {
        snprintf(out, cap, "invalid");
        return;
    }
    mask = st->client_perks[client_num];
    if (mask == 0u) {
        snprintf(out, cap, "none");
        return;
    }
    tmp[0] = '\0';
    for (i = 0; i < 32u; ++i) {
        uint32_t bit = (uint32_t)1u << i;
        const char* name;
        if ((mask & bit) == 0u) continue;
        name = cod4_perk_name_from_bit(bit);
        if (name == NULL) continue;
        if (!first) cod4_append_string(tmp, sizeof(tmp), &used, " ");
        cod4_append_string(tmp, sizeof(tmp), &used, name);
        first = 0;
    }
    cod4_copy_string(out, cap, tmp);
}

int cod4_perks_apply_damage(const Cod4PerkState* st,
                            int victim, int attacker,
                            int base_damage, int cause, int hit_group,
                            const char* means, const char* weapon) {
    uint32_t victim_perks = 0u, attacker_perks = 0u;
    int dmg = base_damage;
    int is_melee, is_bullet, is_explosive;

    is_melee = cod4_ci_contains(means, "MOD_MELEE") || cod4_ci_contains(weapon, "knife");
    if (is_melee) return COD4_MELEE_DAMAGE;
    if (base_damage <= 0) return base_damage;

    if (st != NULL) {
        if (victim >= 0 && victim < COD4_PERK_MAX_CLIENTS) victim_perks = st->client_perks[victim];
        if (attacker >= 0 && attacker < COD4_PERK_MAX_CLIENTS) attacker_perks = st->client_perks[attacker];
    }

    is_explosive = (cause == COD4_CAUSE_PROJECTILE) || (cause == COD4_CAUSE_SPLASH) ||
                   (cause == COD4_CAUSE_GRENADE) || cod4_ci_contains(means, "SPLASH") ||
                   cod4_ci_contains(means, "GRENADE") || cod4_ci_contains(means, "ROCKET") ||
                   cod4_ci_contains(means, "EXPLOSIVE");
    is_bullet = (cause == COD4_CAUSE_BULLET) || cod4_ci_contains(means, "BULLET") ||
                (cause == COD4_CAUSE_UNKNOWN && !is_explosive && hit_group > 0);

    if (is_bullet && hit_group == 1) {
        dmg = cod4_scale_damage(dmg, COD4_MULT_HEADSHOT_NUM, COD4_MULT_HEADSHOT_DEN);
    }
    if (is_bullet && ((attacker_perks & (uint32_t)COD4_PERK_BULLETDAMAGE) != 0u)) {
        dmg = cod4_scale_damage(dmg, COD4_MULT_STOPPING_NUM, COD4_MULT_STOPPING_DEN);
    }
    if (is_explosive && ((attacker_perks & (uint32_t)COD4_PERK_EXPLOSIVEDAMAGE) != 0u)) {
        dmg = cod4_scale_damage(dmg, COD4_MULT_SONIC_NUM, COD4_MULT_SONIC_DEN);
    }
    if ((is_bullet || is_explosive) && ((victim_perks & (uint32_t)COD4_PERK_ARMORVEST) != 0u)) {
        dmg = cod4_scale_damage(dmg, COD4_MULT_JUGGER_NUM, COD4_MULT_JUGGER_DEN);
    }

    if (dmg < 1) dmg = 1;
    return dmg;
}

#endif /* COD4_PERKS_IMPLEMENTATION_ONCE */
#endif /* COD4_PERKS_IMPLEMENTATION */
