#include <limits.h>
#include "helix/game/ispectator.h"
#include "bot/zbot.h"
#include "cs16_weapon.h"
#include "cs16_armoury_types.h"
#include "gametype.h"
#include "helix/game/iserver_game.h"
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define CS16_SG_EXPORT __declspec(dllexport)
#else
#define CS16_SG_EXPORT __attribute__((visibility("default")))
#endif

#define MAX_CLIENTS 32
#define MAX_BOTS 31
#define MAX_OBJS 16
#define MAX_DROPPED_ITEMS 128

typedef enum { MODE_TDM = 0, MODE_DE, MODE_CS, MODE_AS, MODE_ES } CsMode;

typedef enum {
  ROUND_FREEZE = 0,
  ROUND_ACTIVE = 1,
  ROUND_OVER = 2
} CsRoundPhase;

typedef struct {
  char primary[32], secondary[32];
  int armor, defuser, nvg;
  int grenades[4];
  int ammo[2];
} CsRebuy;

enum { CS_FLASH_CHARGE_MS = 30000 };

typedef struct {
  int active;
  int team;     /* 0 = Spectator, 1 = T, 2 = CT */
  int class_id; /* 1..4 */
  int money;
  int is_bot;
  int is_vip;
  int has_bomb;
  int has_defuser;
  int has_shield;
  int has_nvg;
  int nvg_on;
  int flashlight_on;
  int flashlight_charge_ms;
  int has_awp;
  int has_helmet;
  int has_hegrenade;
  int flashbang_count;
  int hegrenade_count;
  int smokegrenade_count;
  int primary_clip;
  int primary_stock;
  int secondary_clip;
  int secondary_stock;
  int armor;
  int frags;
  int deaths;
  int survived_round;
  char retained_mode[2][32];
  int following_hostage;
  int plant_ticks;
  int defuse_ticks;
  int plant_ms;
  int plant_locked;
  int defuse_ms;
  int last_buttons;
  int is_dead;
  int was_can_buy;
  char map_vote[64];
  int escaped, escape_eligible;
  char last_grenade[32];
  float stride;
  unsigned footstep;
  char hud_values[31][160];
  char last_active_weap[32];
  int weapon_switch_until_ms;
  char buy_feed[5][64];
  int buy_feed_until_ms[5];
  CsRebuy rebuy;
  char name[64];
  char primary_weap[32];
  char secondary_weap[32];
} CsClient;

typedef struct {
  float origin[3];
  float mins[3];
  float maxs[3];
  int has_bounds;
  int active;
  int rescued;
  int leader_client;
  int entity_handle;
  float yaw;
} CsObjective;

typedef struct {
  int route[ZBOT_MAX_PATH];
  int length, next, recompute_ms, leader;
} CsHostageRoute;

typedef struct {
  float origin[3];
  float mins[3];
  float maxs[3];
  int has_bounds;
  int active;
  int team; /* 0 = any, 1 = T, 2 = CT */
} CsBuyZone;

typedef struct {
  int active;
  int entity;
  char weapon_name[32];
  int slot; /* -1 = defuser kit, 0 = primary, 1 = secondary */
  int clip;
  int stock;
  float origin[3];
  int dropped_ms;
  int dropper_client;
} CsDroppedItem;

typedef struct Cs16SGame {
  hxServerGame base;
  hxSGEngine *eng;
  hxSGImports *imp;

  char map_name[64];
  goldsrc_gametype_t gt;
  CsMode mode;
  CsRoundPhase round_phase;
  int server_time_ms;
  int last_server_time_ms;
  int last_bot_tick_ms;
  int bot_defuser;
  int round_start_ms;
  int match_start_ms;
  int freeze_end_ms;
  int round_over_end_ms;
  int round_number;
  int score_t;
  int score_ct;
  int round_ended;
  int round_had_both_teams;
  int loss_streak_t;
  int loss_streak_ct;
  char banner_text[128];
  int banner_until_ms;

  /* Map spawn origins and angles */
  float t_spawns[MAX_OBJS][3];
  float t_spawn_angles[MAX_OBJS];
  int num_t_spawns;
  float ct_spawns[MAX_OBJS][3];
  float ct_spawn_angles[MAX_OBJS];
  int num_ct_spawns;

  /* Bomb state (de_) */
  int bomb_planted;
  int bomb_plant_ms;
  int last_beep_ms;
  int next_bomb_blink_ms;
  float bomb_pos[3];
  float bomb_led_pos[3];
  int bomb_carrier_client;
  int bomb_entity_handle;
  int bomb_dropped;
  int bomb_dropped_ms;
  int bomb_dropper_client;
  int bomb_dropped_on_death;
  float bomb_dropped_pos[3];
  int bomb_dropped_entity;
  int t_target_site;

  /* VIP state (as_) */
  int vip_client;

  /* Objectives */
  CsObjective bomb_sites[MAX_OBJS];
  int num_bomb_sites;
  CsObjective rescue_zones[MAX_OBJS];
  int num_rescue_zones;
  CsObjective hostages[MAX_OBJS];
  float hostage_home[MAX_OBJS][3];
  CsHostageRoute hostage_routes[MAX_OBJS];
  int num_hostages;
  CsObjective vip_zones[MAX_OBJS];
  int num_vip_zones;
  CsObjective escape_zones[MAX_OBJS];
  int num_escape_zones;
  int escape_roster, escaped_count, escape_rounds_completed;
  CsBuyZone buy_zones[MAX_OBJS];
  int num_buy_zones;

  CsClient clients[MAX_CLIENTS];
  int num_bots;
  int bot_quota;

  CsDroppedItem dropped_items[MAX_DROPPED_ITEMS];
  CsArmoury armoury[MAX_ARMOURY];
  int num_armoury;
  int corpse_entity[MAX_CLIENTS];

  ZBotManager zbot;
} Cs16SGame;

static void cs16_retire_corpse(Cs16SGame *g, int client) {
  if (!g || client < 0 || client >= MAX_CLIENTS)
    return;
  if (g->corpse_entity[client] < 0)
    return;
  if (g->imp && g->imp->entity_remove)
    g->imp->entity_remove(g->eng, g->corpse_entity[client]);
  g->corpse_entity[client] = -1;
}

static void cs16_retire_all_corpses(Cs16SGame *g) {
  for (int i = 0; i < MAX_CLIENTS; ++i)
    cs16_retire_corpse(g, i);
}

static void cs16_leave_corpse(Cs16SGame *g, int client) {
  if (!g || client < 0 || client >= MAX_CLIENTS)
    return;
  if (g->corpse_entity[client] >= 0)
    return;
  if (!g->imp || !g->imp->player_clone)
    return;
  const int entity = g->imp->player_clone(g->eng, client);
  if (entity < 0)
    return;
  g->corpse_entity[client] = entity;
  /* The clone is a static copy of the player's pose: play the death clip
   * once on it so the body falls and stays down until the round ends. */
  if (g->imp->entity_animation) {
    hxSGAnimation cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.clips[0] = "cs16/animations/death.hxac";
    cmd.rates[0] = 1.0f;
    cmd.fade_seconds = 0.05f;
    cmd.once_mask = 1u;
    cmd.restart_mask = 1u;
    cmd.held_tag = "";
    g->imp->entity_animation(g->eng, entity, &cmd);
  }
}

static int cs_strcasecmp(const char *a, const char *b) {
  if (!a || !b)
    return (a == b) ? 0 : (a ? 1 : -1);
  while (*a && *b) {
    int ca = tolower((unsigned char)*a);
    int cb = tolower((unsigned char)*b);
    if (ca != cb)
      return ca - cb;
    a++;
    b++;
  }
  return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static const char *cs_short_weapon(const char *name) {
  if (!name)
    return "";
  if (strncmp(name, "cs16.", 5) == 0)
    name += 5;
  if (strncmp(name, "shield_", 7) == 0) {
    name += 7;
    if (strcmp(name, "glock18") == 0 || strcmp(name, "glock18_up") == 0) return "glock";
    if (strcmp(name, "usp_up") == 0) return "usp";
    if (strcmp(name, "p228_up") == 0) return "p228";
    if (strcmp(name, "deagle_up") == 0) return "deagle";
    if (strcmp(name, "fiveseven_up") == 0) return "fiveseven";
  }
  if (strcmp(name, "glock18") == 0 || strcmp(name, "glock18_burst") == 0)
    return "glock";
  if (strcmp(name, "usp_silenced") == 0)
    return "usp";
  if (strcmp(name, "famas_burst") == 0)
    return "famas";
  if (strcmp(name, "m4a1_silenced") == 0)
    return "m4a1";
  return name;
}

static float dist3(const float a[3], const float b[3]) {
  float dx = a[0] - b[0];
  float dy = a[1] - b[1];
  float dz = a[2] - b[2];
  return sqrtf(dx * dx + dy * dy + dz * dz);
}

static float dist2d(const float a[3], const float b[3]) {
  float dx = a[0] - b[0];
  float dy = a[1] - b[1];
  return sqrtf(dx * dx + dy * dy);
}

static int point_near_objective(const float pt[3], const CsObjective *obj,
                                float fallback_radius) {
  if (obj->has_bounds) {
    float pad = 48.0f;
    if (pt[0] >= obj->mins[0] - pad && pt[0] <= obj->maxs[0] + pad &&
        pt[1] >= obj->mins[1] - pad && pt[1] <= obj->maxs[1] + pad &&
        pt[2] >= obj->mins[2] - 64.0f && pt[2] <= obj->maxs[2] + 96.0f) {
      return 1;
    }
  }
  return dist3(pt, obj->origin) <= fallback_radius;
}

static void snap_to_floor(Cs16SGame *g, float feet[3], int ignore_cid,
                          float normal[3]) {
  if (!g || !g->imp) {
    return;
  }
  float start[3] = {feet[0], feet[1], feet[2] + 10.0f};
  float end[3] = {feet[0], feet[1], feet[2] - 300.0f};
  float mins[3] = {-3.0f, -3.0f, 0.0f};
  float maxs[3] = {3.0f, 3.0f, 4.0f};

  if (g->imp->trace_query) {
    hxSGTrace tr;
    memset(&tr, 0, sizeof(tr));
    int ignore_handle = (ignore_cid >= 0) ? (-3 - ignore_cid) : -1;
    if (g->imp->trace_query(g->eng, start, end, mins, maxs, 1 /* MASK_SOLID */,
                            ignore_handle, &tr)) {
      if (!tr.startsolid && tr.fraction < 1.0f) {
        feet[2] = tr.position[2] + 1.0f;
        if (normal)
          memcpy(normal, tr.normal, sizeof(tr.normal));
        return;
      }
    }
  }

  if (g->imp->trace) {
    float hit_frac = 1.0f;
    float norm[3] = {0};
    g->imp->trace(g->eng, start[0], start[1], start[2], end[0], end[1], end[2],
                  mins[0], mins[1], mins[2], maxs[0], maxs[1], maxs[2],
                  1 /* MASK_SOLID */, &hit_frac, &norm[0], &norm[1], &norm[2]);
    if (hit_frac < 1.0f) {
      feet[2] = start[2] + (end[2] - start[2]) * hit_frac + 1.0f;
      if (normal)
        memcpy(normal, norm, sizeof(norm));
      return;
    }
  }
  feet[2] -= 24.0f;
}

static void snap_feet_to_floor_ex(Cs16SGame *g, float feet[3], int ignore_cid) {
  snap_to_floor(g, feet, ignore_cid, NULL);
}

static void snap_feet_to_floor(Cs16SGame *g, float feet[3]) {
  snap_feet_to_floor_ex(g, feet, -1);
}

static void parse_obj_entity(Cs16SGame *g, int ent_id, CsObjective *out) {
  memset(out, 0, sizeof(*out));
  out->leader_client = -1;
  out->entity_handle = -1;
  const char *org = g->imp->entity_key(g->eng, ent_id, "origin");
  const char *mins_s = g->imp->entity_key(g->eng, ent_id, "mins");
  const char *maxs_s = g->imp->entity_key(g->eng, ent_id, "maxs");
  if (mins_s && maxs_s && *mins_s && *maxs_s) {
    if (sscanf(mins_s, "%f %f %f", &out->mins[0], &out->mins[1],
               &out->mins[2]) == 3 &&
        sscanf(maxs_s, "%f %f %f", &out->maxs[0], &out->maxs[1],
               &out->maxs[2]) == 3) {
      out->has_bounds = 1;
      out->origin[0] = 0.5f * (out->mins[0] + out->maxs[0]);
      out->origin[1] = 0.5f * (out->mins[1] + out->maxs[1]);
      out->origin[2] = 0.5f * (out->mins[2] + out->maxs[2]);
      out->active = 1;
    }
  }
  if (org && *org) {
    float x = 0, y = 0, z = 0;
    if (sscanf(org, "%f %f %f", &x, &y, &z) == 3) {
      out->origin[0] = x;
      out->origin[1] = y;
      out->origin[2] = z;
      out->active = 1;
    }
  }
}

static void cs16_player_killed_detail(hxServerGame *self,
                                      const hxSGDamage *dmg);

static int cs16_get_ammo_info(const char *name, int *out_mag, int *out_cost,
                              int *out_slot) {
  if (name && (strcmp(name, "c4") == 0 || strstr(name, "c4") != NULL)) {
    if (out_mag)
      *out_mag = 1;
    if (out_cost)
      *out_cost = 0;
    if (out_slot)
      *out_slot = 3;
    return 1;
  }
  if (name && (strcmp(name, "knife") == 0)) {
    if (out_mag)
      *out_mag = 1;
    if (out_cost)
      *out_cost = 0;
    if (out_slot)
      *out_slot = 2;
    return 1;
  }
  const Cs16Weapon *w = cs16_weapon_find(name);
  if (!w)
    return 0;
  if (out_mag)
    *out_mag = w->mag;
  if (out_cost)
    *out_cost = w->cost;
  if (out_slot)
    *out_slot = w->slot;
  return 1;
}

static void cs16_give_weapon(Cs16SGame *g, int cid, int slot, const char *name,
                             int is_new_buy) {
  if (!g || !g->imp || !g->imp->player_weapon || !name || !*name)
    return;
  int mag = 0;
  int known = cs16_get_ammo_info(name, &mag, NULL, NULL);
  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, slot, name, 1);
  if (strcmp(name, "c4") == 0) {
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, slot, name, 1);
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, slot, name, 1);
  } else if (known) {
    if (mag > 0) {
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, slot, name, mag);
    }
    if (is_new_buy && slot != 3) {
      /* In CS 1.6 purchasing a weapon gives 1 full clip loaded + 0 reserve */
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, slot, name, 0);
    }
  } else {
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, slot, name, 1);
  }
}

static const char *cs16_shield_sidearm(const char *weapon) {
  const char *base = cs_short_weapon(weapon);
  if (!strcmp(base, "glock")) return "cs16.shield_glock18";
  if (!strcmp(base, "usp")) return "cs16.shield_usp";
  if (!strcmp(base, "p228")) return "cs16.shield_p228";
  if (!strcmp(base, "deagle")) return "cs16.shield_deagle";
  if (!strcmp(base, "fiveseven")) return "cs16.shield_fiveseven";
  return NULL;
}

static int cs16_set_shield(Cs16SGame *g, int cid, int enabled) {
  if (!g->imp || !g->imp->player_weapon || !g->imp->player_weapon_name) return 0;
  const char *current = g->imp->player_weapon_name(g->eng, cid, 1);
  const char *name = enabled ? cs16_shield_sidearm(current) : cs_short_weapon(current);
  if (!name || !*name || !strcmp(name, "none")) return 0;
  if (g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 1, name, 1) <= 0) return 0;
  g->clients[cid].has_shield = enabled;
  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1, NULL, 0);
  return 1;
}

static void cs16_cycle_grenade(Cs16SGame *g, int cid) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS || !g->clients[cid].active)
    return;
  if (!g->imp || !g->imp->player_weapon || !g->imp->player_weapon_name)
    return;

  const char *order[3];
  int order_cnt = 0;
  if (g->clients[cid].hegrenade_count > 0)
    order[order_cnt++] = "hegrenade";
  if (g->clients[cid].flashbang_count > 0)
    order[order_cnt++] = "flashbang";
  if (g->clients[cid].smokegrenade_count > 0)
    order[order_cnt++] = "smokegrenade";

  if (order_cnt == 0)
    return;

  const char *cur = cs_short_weapon(g->imp->player_weapon_name(g->eng, cid, 3));
  int cur_idx = -1;
  for (int i = 0; i < order_cnt; ++i) {
    if (strcmp(cur, order[i]) == 0) {
      cur_idx = i;
      break;
    }
  }

  int next_idx = (cur_idx + 1) % order_cnt;
  const char *next_wep = order[next_idx];
  cs16_give_weapon(g, cid, 3, next_wep, 1);
  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 3, next_wep, 0);
  snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
           "%s", next_wep);
}

static void cs16_equip_best_grenade(Cs16SGame *g, int cid) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS || !g->clients[cid].active)
    return;
  const char *best = NULL;
  if (g->clients[cid].hegrenade_count > 0)
    best = "hegrenade";
  else if (g->clients[cid].flashbang_count > 0)
    best = "flashbang";
  else if (g->clients[cid].smokegrenade_count > 0)
    best = "smokegrenade";

  if (best) {
    cs16_give_weapon(g, cid, 3, best, 1);
    snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
             "%s", best);
  } else {
    g->clients[cid].last_grenade[0] = '\0';
    if (g->imp && g->imp->player_weapon) {
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 3, "", 0);
    }
  }
}

static void cs16_spawn_dropped_item(Cs16SGame *g, int slot, const char *name,
                                    int clip, int stock, const float pos[3],
                                    int dropper) {
  if (!g || !name || !*name)
    return;
  int idx = -1;
  for (int i = 0; i < MAX_DROPPED_ITEMS; ++i) {
    if (!g->dropped_items[i].active) {
      idx = i;
      break;
    }
  }
  if (idx < 0)
    return;

  float drop_pos[3];
  memcpy(drop_pos, pos, sizeof(drop_pos));
  float normal[3] = {0.0f, 0.0f, 1.0f};
  snap_to_floor(g, drop_pos, dropper, normal);

  char model_path[64];
  const char *stem = cs_short_weapon(name);
  if (slot == -1)
    stem = "thighpack";
  else if (strcmp(stem, "glock") == 0)
    stem = "glock18";
  else if (strcmp(stem, "elites") == 0)
    stem = "elite";
  snprintf(model_path, sizeof(model_path), "models/w_%s.obj", stem);

  int ent = -1;
  if (g->imp && g->imp->entity_spawn && g->imp->entity_model) {
    ent = g->imp->entity_spawn(g->eng, "script_model", drop_pos);
    if (ent >= 0) {
      if (!g->imp->entity_model(g->eng, ent, model_path) && (slot == 0 || slot == 1))
        g->imp->entity_model(g->eng, ent, slot == 1 ? "models/w_glock18.obj" : "models/w_ak47.obj");
      if (g->imp->entity_transform) {
        /* GoldSrc w_ firearms already lie on their side. Align their up axis with the floor. */
        float drop_angles[3] = {0.0f, (float)(rand() % 360), 0.0f};
        if ((slot == 0 || slot == 1) && normal[2] > 0.5f) {
          const float degrees = 180.0f / 3.14159265f;
          const float yaw = drop_angles[1] / degrees;
          const float along = normal[0] * cosf(yaw) + normal[1] * sinf(yaw);
          const float across = -normal[0] * sinf(yaw) + normal[1] * cosf(yaw);
          drop_angles[0] = atan2f(along, normal[2]) * degrees;
          drop_angles[2] = atan2f(-across, sqrtf(along * along + normal[2] * normal[2])) * degrees;
        }
        g->imp->entity_transform(g->eng, ent, drop_pos, drop_angles, NULL,
                                 NULL);
      }
    }
  }

  CsDroppedItem *item = &g->dropped_items[idx];
  memset(item, 0, sizeof(*item));
  item->active = 1;
  item->entity = ent;
  snprintf(item->weapon_name, sizeof(item->weapon_name), "%s", name);
  item->slot = slot;
  item->clip = clip;
  item->stock = stock;
  memcpy(item->origin, drop_pos, sizeof(item->origin));
  item->dropped_ms = g->server_time_ms;
  item->dropper_client = dropper;
}

static void cs16_cleanup_dropped_items(Cs16SGame *g) {
  if (!g)
    return;
  for (int i = 0; i < MAX_DROPPED_ITEMS; ++i) {
    if (g->dropped_items[i].active) {
      if (g->dropped_items[i].entity >= 0 && g->imp && g->imp->entity_remove) {
        g->imp->entity_remove(g->eng, g->dropped_items[i].entity);
      }
      g->dropped_items[i].active = 0;
      g->dropped_items[i].entity = -1;
    }
  }
}

#include "cs16_armoury.inc"

static void cs16_update_ambient(Cs16SGame *g) {
  if (!g || !g->imp || !g->imp->cvar_set)
    return;

  /* Check for map-placed ambient_generic entities */
  if (g->imp->entity_find && g->imp->entity_key) {
    int amb_ids[16];
    int count = g->imp->entity_find(g->eng, "classname", "ambient_generic",
                                    amb_ids, 16);
    for (int i = 0; i < count; ++i) {
      const char *msg = g->imp->entity_key(g->eng, amb_ids[i], "message");
      if (msg && *msg) {
        char clean_sound[128];
        snprintf(clean_sound, sizeof(clean_sound), "%s", msg);
        size_t l = strlen(clean_sound);
        if (l > 4 && cs_strcasecmp(clean_sound + l - 4, ".wav") == 0)
          clean_sound[l - 4] = '\0';
        else if (l > 4 && cs_strcasecmp(clean_sound + l - 4, ".mp3") == 0)
          clean_sound[l - 4] = '\0';
        for (char *p = clean_sound; *p; ++p)
          *p = (char)tolower((unsigned char)*p);
        g->imp->cvar_set(g->eng, "g_ambient", clean_sound);
        return;
      }
    }
  }

  if (g->imp && g->imp->cvar_string) {
    const char *existing = g->imp->cvar_string(g->eng, "g_ambient");
    if (existing && *existing) return;
  }
  /* Fallback by map name using authentic GoldSrc ambient sound filenames */
  //Shortened version, saved a line of code (dry)
  if (strstr(g->map_name, "dust") != NULL
  || strstr(g->map_name, "office") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind2");
  else if (strstr(g->map_name, "aztec") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/rain");
  else if (strstr(g->map_name, "italy") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/opera");
  else if (strstr(g->map_name, "inferno") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind1");
  else
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind2");
  /*
  if (strstr(g->map_name, "dust") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind2");
  else if (strstr(g->map_name, "aztec") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/rain");
  else if (strstr(g->map_name, "italy") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/opera");
  else if (strstr(g->map_name, "office") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind2");
  else if (strstr(g->map_name, "inferno") != NULL)
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind1");
  else
    g->imp->cvar_set(g->eng, "g_ambient", "ambience/wind2");*/
}

static int cs16_buytime_ms(Cs16SGame *g) {
  if (!g)
    return 90000;
  if (g->imp && g->imp->cvar_float) {
    float bt = g->imp->cvar_float(g->eng, "mp_buytime");
    if (bt > 0.0f)
      return (int)(bt * 60.0f * 1000.0f);
  }
  return 90000;
}

static int client_buytime_remaining_ms(Cs16SGame *g) {
  if (!g || g->round_phase == ROUND_OVER)
    return 0;
  int rem = cs16_buytime_ms(g) - (g->server_time_ms - g->round_start_ms);
  return rem > 0 ? rem : 0;
}

static int point_in_buyzone(const float pt[3], const CsBuyZone *bz) {
  if (!bz || !bz->active)
    return 0;
  if (bz->has_bounds) {
    return pt[0] >= bz->mins[0] - 16.0f && pt[0] <= bz->maxs[0] + 16.0f &&
           pt[1] >= bz->mins[1] - 16.0f && pt[1] <= bz->maxs[1] + 16.0f &&
           pt[2] >= bz->mins[2] - 24.0f && pt[2] <= bz->maxs[2] + 32.0f;
  }
  return dist3(pt, bz->origin) <= 160.0f;
}

static int client_in_buyzone_area(Cs16SGame *g, int cid) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS)
    return 0;
  int team = g->clients[cid].team;
  if (team != 1 && team != 2)
    return 0;

  if (!g->imp || !g->imp->bot_state)
    return 1;
  hxSGBotState st;
  if (!g->imp->bot_state(g->eng, cid, &st) || st.health <= 0)
    return 0;

  if (g->num_buy_zones > 0) {
    for (int i = 0; i < g->num_buy_zones; ++i) {
      const CsBuyZone *bz = &g->buy_zones[i];
      if (bz->team != 0 && bz->team != team)
        continue;
      if (point_in_buyzone(st.origin, bz))
        return 1;
    }
    return 0;
  }

  int num_sp = (team == 1) ? g->num_t_spawns : g->num_ct_spawns;
  for (int i = 0; i < num_sp; ++i) {
    const float *sp = (team == 1) ? g->t_spawns[i] : g->ct_spawns[i];
    if (dist3(st.origin, sp) <= 320.0f)
      return 1;
  }
  return 0;
}

static int client_in_buyzone(Cs16SGame *g, int cid) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS)
    return 0;
  if (g->clients[cid].is_vip || (g->mode == MODE_ES && g->clients[cid].team == 1))
    return 0;
  if (client_buytime_remaining_ms(g) <= 0)
    return 0;
  return client_in_buyzone_area(g, cid);
}

static void close_buy_menus(Cs16SGame *g, int cid) {
  if (!g || !g->imp || !g->imp->player_ui)
    return;
  static const char *kBuyMenus[] = {
      "buymenu",    "buy_pistols",     "buy_shotguns", "buy_smgs",
      "buy_rifles", "buy_machineguns", "buy_equip"};
  for (size_t i = 0; i < sizeof(kBuyMenus) / sizeof(kBuyMenus[0]); ++i) {
    g->imp->player_ui(g->eng, cid, 2, kBuyMenus[i], NULL);
  }
}

static void query_objectives_from_bsp(Cs16SGame *g) {
  g->num_bomb_sites = 0;
  g->num_hostages = 0;
  g->num_rescue_zones = 0;
  g->num_vip_zones = 0;
  g->num_escape_zones = 0;
  g->num_buy_zones = 0;
  if (!g->imp || !g->imp->entity_find || !g->imp->entity_key)
    return;
  int ids[MAX_OBJS];

  /* Buy zones (func_buyzone): team 1 = T, team 2 = CT, 0/absent = both */
  int bzcount =
      g->imp->entity_find(g->eng, "classname", "func_buyzone", ids, MAX_OBJS);
  for (int i = 0; i < bzcount && g->num_buy_zones < MAX_OBJS; ++i) {
    CsObjective obj;
    parse_obj_entity(g, ids[i], &obj);
    if (!obj.active)
      continue;
    CsBuyZone bz;
    memset(&bz, 0, sizeof(bz));
    memcpy(bz.origin, obj.origin, sizeof(bz.origin));
    memcpy(bz.mins, obj.mins, sizeof(bz.mins));
    memcpy(bz.maxs, obj.maxs, sizeof(bz.maxs));
    bz.has_bounds = obj.has_bounds;
    bz.active = 1;
    const char *tstr = g->imp->entity_key(g->eng, ids[i], "team");
    if (tstr && *tstr)
      bz.team = atoi(tstr);
    g->buy_zones[g->num_buy_zones++] = bz;
  }

  /* DE: Bomb targets (func_bomb_target & info_bomb_target) */
  const char *bclasses[] = {"func_bomb_target", "info_bomb_target"};
  for (int c = 0; c < 2; ++c) {
    int bcount =
        g->imp->entity_find(g->eng, "classname", bclasses[c], ids, MAX_OBJS);
    for (int i = 0; i < bcount && g->num_bomb_sites < MAX_OBJS; ++i) {
      CsObjective obj;
      parse_obj_entity(g, ids[i], &obj);
      if (obj.active)
        g->bomb_sites[g->num_bomb_sites++] = obj;
    }
  }

  /* CS: Hostages */
  const char *hclasses[] = {"hostage_entity", "monster_hostage"};
  for (int c = 0; c < 2; ++c) {
    int hcount =
        g->imp->entity_find(g->eng, "classname", hclasses[c], ids, MAX_OBJS);
    for (int i = 0; i < hcount && g->num_hostages < MAX_OBJS; ++i) {
      CsObjective obj;
      parse_obj_entity(g, ids[i], &obj);
      if (obj.active) {
        snap_feet_to_floor(g, obj.origin);
        memcpy(g->hostage_home[g->num_hostages], obj.origin, sizeof(obj.origin));
        g->hostages[g->num_hostages++] = obj;
      }
    }
  }

  /* CS: Rescue zones */
  const char *rclasses[] = {"func_hostage_rescue", "info_hostage_rescue"};
  for (int c = 0; c < 2; ++c) {
    int rcount =
        g->imp->entity_find(g->eng, "classname", rclasses[c], ids, MAX_OBJS);
    for (int i = 0; i < rcount && g->num_rescue_zones < MAX_OBJS; ++i) {
      CsObjective obj;
      parse_obj_entity(g, ids[i], &obj);
      if (obj.active)
        g->rescue_zones[g->num_rescue_zones++] = obj;
    }
  }
  /* Fallback rescue zone at CT spawn 0 if map uses implicit CT-spawn rescue */
  if (g->mode == MODE_CS && g->num_rescue_zones == 0 && g->num_ct_spawns > 0) {
    memset(&g->rescue_zones[0], 0, sizeof(CsObjective));
    memcpy(g->rescue_zones[0].origin, g->ct_spawns[0], sizeof(float) * 3);
    g->rescue_zones[0].active = 1;
    g->num_rescue_zones = 1;
  }

  /* AS: VIP escape zones */
  const char *vclasses[] = {"func_vip_safetyzone", "info_vip_safetyzone"};
  for (int c = 0; c < 2; ++c) {
    int vcount =
        g->imp->entity_find(g->eng, "classname", vclasses[c], ids, MAX_OBJS);
    for (int i = 0; i < vcount && g->num_vip_zones < MAX_OBJS; ++i) {
      CsObjective obj;
      parse_obj_entity(g, ids[i], &obj);
      if (obj.active)
        g->vip_zones[g->num_vip_zones++] = obj;
    }
  }
  const int escapes = g->imp->entity_find(g->eng, "classname", "func_escapezone", ids, MAX_OBJS);
  for (int i = 0; i < escapes && i < MAX_OBJS; ++i) {
    CsObjective obj;
    parse_obj_entity(g, ids[i], &obj);
    if (obj.active) g->escape_zones[g->num_escape_zones++] = obj;
  }
}

static void query_map_spawns(Cs16SGame *g) {
  g->num_t_spawns = 0;
  g->num_ct_spawns = 0;
  if (!g->imp || !g->imp->entity_find || !g->imp->entity_key)
    return;

  int ids[MAX_OBJS];
  int count = g->imp->entity_find(g->eng, "classname", "info_player_deathmatch",
                                  ids, MAX_OBJS);
  for (int i = 0; i < count && g->num_t_spawns < MAX_OBJS; ++i) {
    const char *org = g->imp->entity_key(g->eng, ids[i], "origin");
    const char *ang = g->imp->entity_key(g->eng, ids[i], "angle");
    const char *angs = g->imp->entity_key(g->eng, ids[i], "angles");
    if (org && *org) {
      float feet[3] = {0, 0, 0}, a = 0;
      if (sscanf(org, "%f %f %f", &feet[0], &feet[1], &feet[2]) == 3) {
        if (ang && *ang)
          sscanf(ang, "%f", &a);
        else if (angs && *angs) {
          float p = 0, y = 0;
          if (sscanf(angs, "%f %f", &p, &y) == 2)
            a = y;
        }
        snap_feet_to_floor(g, feet);
        memcpy(g->t_spawns[g->num_t_spawns], feet, sizeof(feet));
        g->t_spawn_angles[g->num_t_spawns] = a;
        g->num_t_spawns++;
      }
    }
  }

  count = g->imp->entity_find(g->eng, "classname", "info_player_start", ids,
                              MAX_OBJS);
  for (int i = 0; i < count && g->num_ct_spawns < MAX_OBJS; ++i) {
    const char *org = g->imp->entity_key(g->eng, ids[i], "origin");
    const char *ang = g->imp->entity_key(g->eng, ids[i], "angle");
    const char *angs = g->imp->entity_key(g->eng, ids[i], "angles");
    if (org && *org) {
      float feet[3] = {0, 0, 0}, a = 0;
      if (sscanf(org, "%f %f %f", &feet[0], &feet[1], &feet[2]) == 3) {
        if (ang && *ang)
          sscanf(ang, "%f", &a);
        else if (angs && *angs) {
          float p = 0, y = 0;
          if (sscanf(angs, "%f %f", &p, &y) == 2)
            a = y;
        }
        snap_feet_to_floor(g, feet);
        memcpy(g->ct_spawns[g->num_ct_spawns], feet, sizeof(feet));
        g->ct_spawn_angles[g->num_ct_spawns] = a;
        g->num_ct_spawns++;
      }
    }
  }
}

/* client_in_buyzone defined above */

static void sync_team_scores(Cs16SGame *g) {
  if (!g->imp)
    return;
  if (g->imp->team_score) {
    /* Engine team 0 = CT (Allies), team 1 = T (Axis) */
    g->imp->team_score(g->eng, 0, &g->score_ct, NULL);
    g->imp->team_score(g->eng, 1, &g->score_t, NULL);
  }
  if (g->imp->cvar_set) {
    g->imp->cvar_set(g->eng, "ui_scoreboard_teamplay", "1");
    g->imp->cvar_set(g->eng, "ui_scoreboard_team_0_label",
                     "Counter-Terrorists");
    g->imp->cvar_set(g->eng, "ui_scoreboard_team_1_label", "Terrorists");
    g->imp->cvar_set(g->eng, "ui_scoreboard_sort_team_score", "1");
  }
}

static void apply_player_model(Cs16SGame *g, int cid) {
  if (!g->imp || !g->imp->player_model)
    return;
  char model_name[64];
  if (g->clients[cid].is_vip) {
    snprintf(model_name, sizeof(model_name), "models/player_vip.obj");
  } else if (g->clients[cid].team == 1) {
    int cls = g->clients[cid].class_id;
    if (cls < 1 || cls > 4)
      cls = (cid % 4) + 1;
    if (g->clients[cid].has_bomb) {
      snprintf(model_name, sizeof(model_name), "models/player_t%d_bomb.obj",
               cls);
    } else {
      snprintf(model_name, sizeof(model_name), "models/player_t%d.obj", cls);
    }
  } else {
    int cls = g->clients[cid].class_id;
    if (cls < 1 || cls > 4)
      cls = (cid % 4) + 1;
    snprintf(model_name, sizeof(model_name), "models/player_ct%d.obj", cls);
  }
  if (!g->imp->player_model(g->eng, cid, 0, model_name, NULL)) {
    g->imp->player_model(g->eng, cid, 0, "models/player.obj", NULL);
  }
  g->imp->player_model(g->eng, cid, 2, NULL, NULL);
}

static void cs16_bot_buy_decision(Cs16SGame *g, int cid) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS || !g->clients[cid].active ||
      !g->clients[cid].is_bot || g->clients[cid].is_vip)
    return;
  if (!g->imp || !g->imp->player_weapon)
    return;

  int team = g->clients[cid].team;
  int money = g->clients[cid].money;

  /* If bot already survived with a primary weapon, just buy armor & grenades */
  if (g->clients[cid].primary_weap[0]) {
    if (g->clients[cid].armor < 50 && g->clients[cid].money >= 1000) {
      g->clients[cid].money -= 1000;
      g->clients[cid].armor = 100;
      g->clients[cid].has_helmet = 1;
    }
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 0,
                          g->clients[cid].primary_weap, 1);
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0,
                          g->clients[cid].primary_weap, 0);
    return;
  }

  int team_awps = 0;
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (g->clients[i].active && g->clients[i].team == team &&
        g->clients[i].has_awp) {
      team_awps++;
    }
  }
  g->clients[cid].has_awp = 0;

  /* 1. Pistol Round (Round 1 or money < $1500) */
  if (g->round_number <= 1 || money < 1500) {
    int r = (cid * 17 + g->round_number * 31) % 100;
    if (r < 55 && money >= 650) {
      g->clients[cid].money -= 650;
      g->clients[cid].armor = 100;
    } else if (money >= 650) {
      g->clients[cid].money -= 650;
      snprintf(g->clients[cid].secondary_weap,
               sizeof(g->clients[cid].secondary_weap), "deagle");
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 1, "deagle", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 1, "deagle", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1, "deagle", 0);
    }
    return;
  }

  /* 2. Force/Eco Buy ($1500 <= money < $3200) */
  if (money < 3200) {
    if (g->clients[cid].money >= 650) {
      g->clients[cid].money -= 650;
      g->clients[cid].armor = 100;
    }
    const char *wep = (team == 1) ? "galil" : "famas";
    int price = (team == 1) ? 2000 : 2250;
    if (g->clients[cid].money < price) {
      wep = ((cid % 3) == 0) ? "m3" : "mp5";
      price = (strcmp(wep, "m3") == 0) ? 1700 : 1500;
    }
    if (g->clients[cid].money >= price) {
      g->clients[cid].money -= price;
      snprintf(g->clients[cid].primary_weap,
               sizeof(g->clients[cid].primary_weap), "%s", wep);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 0, wep, 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 0, wep, 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0, wep, 0);
    }
    return;
  }

  /* 3. Full Buy (money >= $3200) */
  if (g->clients[cid].money >= 1000) {
    g->clients[cid].money -= 1000;
    g->clients[cid].armor = 100;
    g->clients[cid].has_helmet = 1;
  } else if (g->clients[cid].money >= 650) {
    g->clients[cid].money -= 650;
    g->clients[cid].armor = 100;
  }

  if (team == 2 && g->mode == MODE_DE && g->clients[cid].money >= 200) {
    g->clients[cid].money -= 200;
    g->clients[cid].has_defuser = 1;
  }

  int want_awp =
      (team_awps == 0 && g->clients[cid].money >= 4750 && ((cid % 5) == 0));
  if (want_awp) {
    g->clients[cid].money -= 4750;
    g->clients[cid].has_awp = 1;
    snprintf(g->clients[cid].primary_weap, sizeof(g->clients[cid].primary_weap),
             "awp");
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 0, "awp", 1);
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 0, "awp", 1);
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0, "awp", 0);
  } else {
    const char *rifle = (team == 1) ? "ak47" : "m4a1";
    int rifle_cost = (team == 1) ? 2500 : 3100;
    if (g->clients[cid].money < rifle_cost) {
      rifle = (team == 1) ? "galil" : "famas";
      rifle_cost = (team == 1) ? 2000 : 2250;
    }
    if (g->clients[cid].money >= rifle_cost) {
      g->clients[cid].money -= rifle_cost;
      snprintf(g->clients[cid].primary_weap,
               sizeof(g->clients[cid].primary_weap), "%s", rifle);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 0, rifle, 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 0, rifle, 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0, rifle, 0);
    }
  }

  if (!g->clients[cid].has_bomb && g->clients[cid].money >= 300) {
    g->clients[cid].money -= 300;
    g->clients[cid].has_hegrenade = 1;
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 3, "hegrenade", 1);
    g->imp->player_weapon(g->eng, cid, HX_WEAPON_MAX_AMMO, 3, "hegrenade", 1);
  }
}

static void stop_planting(Cs16SGame *g, int cid) {
  CsClient *cl = &g->clients[cid];
  cl->plant_ms = cl->plant_ticks = 0;
  if (cl->plant_locked && g->imp && g->imp->player_script_control)
    g->imp->player_script_control(g->eng, cid, 0, -1);
  cl->plant_locked = 0;
}

static void update_radar_objectives(Cs16SGame *g);

static void cs16_release_carried_bomb(Cs16SGame *g, int cid, const float *position, int died) {
  g->clients[cid].has_bomb = 0;
  if (g->bomb_carrier_client == cid) g->bomb_carrier_client = -1;
  if (!position || g->mode != MODE_DE || g->bomb_planted || g->bomb_dropped) return;
  g->bomb_dropped = 1;
  g->bomb_dropped_ms = g->server_time_ms;
  g->bomb_dropper_client = cid;
  g->bomb_dropped_on_death = died;
  memcpy(g->bomb_dropped_pos, position, sizeof(g->bomb_dropped_pos));
  snap_feet_to_floor_ex(g, g->bomb_dropped_pos, cid);

  if (g->imp && g->imp->entity_spawn && g->imp->entity_model) {
    int ent =
        g->imp->entity_spawn(g->eng, "script_model", g->bomb_dropped_pos);
    if (ent >= 0) {
      g->imp->entity_model(g->eng, ent, "models/w_c4.obj");
      g->bomb_dropped_entity = ent;
      if (g->imp->entity_transform) {
        float angles[3] = {0.0f, (float)(rand() % 360), 0.0f};
        g->imp->entity_transform(g->eng, ent, g->bomb_dropped_pos, angles,
                                 NULL, NULL);
      }
    }
  }
  update_radar_objectives(g);
}

static void spawn_client_on_team(Cs16SGame *g, int cid) {
  stop_planting(g, cid);
  int team = g->clients[cid].team;
  if (team != 1) {
    if (g->clients[cid].has_bomb) {
      hxSGBotState carrier;
      const int found = g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, cid, &carrier);
      cs16_release_carried_bomb(g, cid, found ? carrier.origin : NULL, 0);
    }
    if (g->imp && g->imp->player_weapon) {
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_TAKE, 4, "c4", 0);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 4, "", 0);
    }
  }
  if (team <= 0) {
    /* Spectator mode */
    if (g->imp && g->imp->player_set_team)
      g->imp->player_set_team(g->eng, cid, -1);
    if (g->imp && g->imp->player_state) {
      hxSGPlayerState ps;
      memset(&ps, 0, sizeof(ps));
      ps.mask = HX_PLAYER_TEAM | HX_PLAYER_STATE | HX_PLAYER_SPECTATE;
      ps.team = -1;
      ps.state = 0; /* 0 = PMF_SPECTATOR in Helix engine */
      ps.spectator = -1;
      for (int i = 1; i < MAX_CLIENTS; ++i) {
        if (g->clients[i].active && g->clients[i].team > 0) {
          ps.spectator = i;
          break;
        }
      }
      g->imp->player_state(g->eng, cid, &ps, NULL);
    }
    return;
  }

  float feet[3] = {0, 0, 0};
  float angles[3] = {0, 0, 0};
  int found = 0;

  /* Collision-free spawn selection across team spawn points */
  int num_sp = (team == 1) ? g->num_t_spawns : g->num_ct_spawns;
  if (num_sp > 0) {
    int base_idx = (cid + g->round_number * 3) % num_sp;
    int chosen = base_idx;
    for (int attempt = 0; attempt < num_sp; ++attempt) {
      int idx = (base_idx + attempt) % num_sp;
      const float *cand = (team == 1) ? g->t_spawns[idx] : g->ct_spawns[idx];
      int occupied = 0;
      if (g->imp && g->imp->bot_state) {
        for (int other = 0; other < MAX_CLIENTS; ++other) {
          if (other == cid || !g->clients[other].active ||
              g->clients[other].team != team)
            continue;
          hxSGBotState ost;
          if (g->imp->bot_state(g->eng, other, &ost) && ost.health > 0) {
            if (dist2d(cand, ost.origin) < 52.0f) {
              occupied = 1;
              break;
            }
          }
        }
      }
      if (!occupied) {
        chosen = idx;
        break;
      }
    }
    if (team == 1) {
      memcpy(feet, g->t_spawns[chosen], sizeof(feet));
      angles[1] = g->t_spawn_angles[chosen];
    } else {
      memcpy(feet, g->ct_spawns[chosen], sizeof(feet));
      angles[1] = g->ct_spawn_angles[chosen];
    }
    found = 1;
  }

  int eng_team = (team == 1) ? 1 : 0;
  if (g->imp && g->imp->player_set_team) {
    g->imp->player_set_team(g->eng, cid, eng_team);
  }

  if (found && g->imp && g->imp->player_spawn) {
    g->imp->player_spawn(g->eng, cid, feet, angles);
  }

  if (g->imp && g->imp->player_state) {
    hxSGPlayerState ps;
    memset(&ps, 0, sizeof(ps));
    ps.mask = HX_PLAYER_HEALTH | HX_PLAYER_TEAM | HX_PLAYER_STATE |
              HX_PLAYER_ORIGIN | HX_PLAYER_ANGLES | HX_PLAYER_SCORE |
              HX_PLAYER_DEATHS | HX_PLAYER_VIEW_VARIANT;
    ps.health = 100;
    ps.team = eng_team;
    ps.state = 1; /* 1 = Active Playing (clears PMF_SPECTATOR so player/bot mesh
                     is visible) */
    ps.score = g->clients[cid].frags;
    ps.deaths = g->clients[cid].deaths;
    ps.view_variant = 1;
    ps.origin[0] = feet[0];
    ps.origin[1] = feet[1];
    ps.origin[2] = feet[2];
    ps.angles[0] = angles[0];
    ps.angles[1] = angles[1];
    ps.angles[2] = angles[2];
    g->imp->player_state(g->eng, cid, &ps, NULL);
  }

  /* Strip existing weapons so ps.weapon starts at 0 before immediate switch */
  if (g->imp && g->imp->player_take_weapons) {
    g->imp->player_take_weapons(g->eng, cid);
  }

  if (!g->clients[cid].survived_round) {
    g->clients[cid].has_shield = 0;
    g->clients[cid].primary_weap[0] = '\0';
    g->clients[cid].secondary_weap[0] = '\0';
    g->clients[cid].has_hegrenade = 0;
    g->clients[cid].has_defuser = 0;
    g->clients[cid].has_helmet = 0;
    g->clients[cid].armor = 0;
  }

  /* Assign C4 to connecting/spawning Terrorist if team has no bomb carrier yet
   * in DE mode */
  if (g->mode == MODE_DE && team == 1 && !g->bomb_planted && !g->bomb_dropped) {
    int any_has_bomb = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (i != cid && g->clients[i].active && g->clients[i].team == 1 &&
          g->clients[i].has_bomb) {
        any_has_bomb = 1;
        break;
      }
    }
    if (!any_has_bomb) {
      g->clients[cid].has_bomb = 1;
      g->bomb_carrier_client = cid;
    }
  }

  if (g->imp && g->imp->player_weapon) {
    /* Slot 2 (3 key / pistol_weapon): Knife is ALWAYS equipped by every player
     */
    cs16_give_weapon(g, cid, 2, "knife", 1);

    if (g->clients[cid].is_vip) {
      /* VIP in AS mode: 200 Armor + Helmet, USP + Knife only */
      g->clients[cid].armor = 200;
      g->clients[cid].has_helmet = 1;
      g->clients[cid].primary_weap[0] = '\0';
      snprintf(g->clients[cid].secondary_weap,
               sizeof(g->clients[cid].secondary_weap), "usp");
      cs16_give_weapon(g, cid, 1, "usp", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1, "usp", 0);
    } else {
      const char *default_pistol = (team == 1) ? "glock" : "usp";
      const char *sidearm = g->clients[cid].secondary_weap[0]
                                ? g->clients[cid].secondary_weap
                                : default_pistol;
      if (!g->clients[cid].secondary_weap[0])
        snprintf(g->clients[cid].secondary_weap,
                 sizeof(g->clients[cid].secondary_weap), "%s", default_pistol);
      const char *primary = g->clients[cid].primary_weap;
      if (g->clients[cid].survived_round) {
        const char *mode = g->clients[cid].retained_mode[0];
        if (*primary && *mode && strcmp(cs_short_weapon(mode), primary) == 0)
          primary = mode;
        mode = g->clients[cid].retained_mode[1];
        if (*mode && strcmp(cs_short_weapon(mode), sidearm) == 0)
          sidearm = mode;
        if (g->clients[cid].has_shield) {
          const char *shield = cs16_shield_sidearm(sidearm);
          if (shield) sidearm = shield;
        }
        cs16_give_weapon(g, cid, 1, sidearm, 0);
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, 1, sidearm,
                              g->clients[cid].secondary_clip);
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, 1, sidearm,
                              g->clients[cid].secondary_stock);
        if (*primary) {
          cs16_give_weapon(g, cid, 0, primary, 0);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, 0, primary,
                                g->clients[cid].primary_clip);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, 0, primary,
                                g->clients[cid].primary_stock);
        }
        cs16_equip_best_grenade(g, cid);
        if (g->clients[cid].has_bomb) {
          cs16_give_weapon(g, cid, 4, "c4", 1);
        }
      } else {
        /* Fresh loadout: knife on 2, sidearm with 1 mag clip and 0 stock on 1
         */
        cs16_give_weapon(g, cid, 1, sidearm, 1);
        /* Slot 4 (C4 for assigned planter) */
        if (g->clients[cid].has_bomb) {
          cs16_give_weapon(g, cid, 4, "c4", 1);
        }
      }

      /* Switch immediately to primary if owned, else sidearm pistol */
      if (*primary) {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0,
                              primary, 0);
      } else {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1, sidearm, 0);
      }

      if (g->clients[cid].is_bot) {
        cs16_bot_buy_decision(g, cid);
      }
    }
  }

  /* Apply freeze time lock if round is in freeze phase */
  if (g->imp && g->imp->player_script_control) {
    int locked = (g->round_phase == ROUND_FREEZE) ? 1 : 0;
    g->imp->player_script_control(g->eng, cid, locked, locked);
  }
}

static void cleanup_round_entities(Cs16SGame *g) {
  cs16_retire_all_corpses(g);
  if (!g->imp || !g->imp->entity_remove)
    return;
  if (g->bomb_entity_handle >= 0) {
    g->imp->entity_remove(g->eng, g->bomb_entity_handle);
    g->bomb_entity_handle = -1;
  }
  if (g->bomb_dropped_entity >= 0) {
    g->imp->entity_remove(g->eng, g->bomb_dropped_entity);
    g->bomb_dropped_entity = -1;
  }
  g->bomb_dropped = 0;
  cs16_cleanup_dropped_items(g);
  for (int h = 0; h < g->num_hostages; ++h) {
    if (g->hostages[h].entity_handle >= 0) {
      g->imp->entity_remove(g->eng, g->hostages[h].entity_handle);
      g->hostages[h].entity_handle = -1;
    }
  }
}

static void spawn_round_entities(Cs16SGame *g) {
  memset(g->hostage_routes, 0, sizeof(g->hostage_routes));
  if (!g->imp || !g->imp->entity_spawn || !g->imp->entity_model)
    return;
  if (g->mode == MODE_CS) {
    for (int h = 0; h < g->num_hostages; ++h) {
      g->hostages[h].rescued = 0;
      g->hostages[h].leader_client = -1;
      g->hostages[h].yaw = 0.f;
      memcpy(g->hostages[h].origin, g->hostage_home[h], sizeof(g->hostages[h].origin));
      int ent =
          g->imp->entity_spawn(g->eng, "script_model", g->hostages[h].origin);
      if (ent >= 0) {
        g->imp->entity_model(g->eng, ent, "models/hostage.obj");
        g->hostages[h].entity_handle = ent;
      }
    }
  }
}

static void update_radar_objectives(Cs16SGame *g) {
  if (!g->imp || !g->imp->objective_update)
    return;
  /* Clear slots 0..7 first */
  for (int i = 0; i < 8; ++i)
    g->imp->objective_update(g->eng, i, NULL);

  if (g->mode == MODE_DE) {
    if (g->bomb_planted) {
      hxSGObjective obj;
      memset(&obj, 0, sizeof(obj));
      obj.state = 1;
      obj.team = -1;
      obj.entity = -1;
      memcpy(obj.position, g->bomb_pos, sizeof(float) * 3);
      obj.icon = "textures/ui/radar_c4";
      g->imp->objective_update(g->eng, 0, &obj);
    } else if (g->bomb_dropped) {
      hxSGObjective obj;
      memset(&obj, 0, sizeof(obj));
      obj.state = 1;
      obj.team = -1;
      obj.entity = -1;
      memcpy(obj.position, g->bomb_dropped_pos, sizeof(float) * 3);
      obj.icon = "textures/ui/radar_c4";
      g->imp->objective_update(g->eng, 0, &obj);
    } else {
      for (int s = 0; s < g->num_bomb_sites && s < 4; ++s) {
        hxSGObjective obj;
        memset(&obj, 0, sizeof(obj));
        obj.state = 1;
        obj.team = -1;
        obj.entity = -1;
        memcpy(obj.position, g->bomb_sites[s].origin, sizeof(float) * 3);
        g->imp->objective_update(g->eng, s, &obj);
      }
    }
  } else if (g->mode == MODE_CS) {
    int slot = 0;
    for (int h = 0; h < g->num_hostages && slot < 4; ++h) {
      if (g->hostages[h].rescued)
        continue;
      hxSGObjective obj;
      memset(&obj, 0, sizeof(obj));
      obj.state = 1;
      obj.team = -1;
      obj.entity = -1;
      memcpy(obj.position, g->hostages[h].origin, sizeof(float) * 3);
      g->imp->objective_update(g->eng, slot++, &obj);
    }
    if (g->num_rescue_zones > 0 && slot < 6) {
      hxSGObjective obj;
      memset(&obj, 0, sizeof(obj));
      obj.state = 1;
      obj.team = -1;
      obj.entity = -1;
      memcpy(obj.position, g->rescue_zones[0].origin, sizeof(float) * 3);
      g->imp->objective_update(g->eng, slot++, &obj);
    }
  } else if (g->mode == MODE_AS) {
    if (g->num_vip_zones > 0) {
      hxSGObjective obj;
      memset(&obj, 0, sizeof(obj));
      obj.state = 1;
      obj.team = -1;
      obj.entity = -1;
      memcpy(obj.position, g->vip_zones[0].origin, sizeof(float) * 3);
      g->imp->objective_update(g->eng, 0, &obj);
    }
  }
}

static void cs16_team_counts(const Cs16SGame *g, int counts[2]) {
  counts[0] = counts[1] = 0;
  for (int i = 0; i < MAX_CLIENTS; ++i)
    if (g->clients[i].active && g->clients[i].team >= 1 && g->clients[i].team <= 2)
      ++counts[g->clients[i].team - 1];
}

static void cs16_transfer_round_player(CsClient *client) {
  client->team = 3 - client->team;
  client->survived_round = 0;
  client->is_dead = 1;
  client->flashbang_count = 0;
  client->hegrenade_count = 0;
  client->smokegrenade_count = 0;
}

static void cs16_balance_teams(Cs16SGame *g) {
  if (!g->imp || !g->imp->cvar_int || g->imp->cvar_int(g->eng, "mp_autoteambalance") <= 0) return;
  int counts[2];
  cs16_team_counts(g, counts);
  for (int team; (team = goldsrc_team_excess(counts, 1)) != 0;) {
    int selected = -1;
    for (int i = MAX_CLIENTS - 1; i >= 0; --i) {
      if (!g->clients[i].active || g->clients[i].team != team) continue;
      if (selected < 0 || g->clients[i].is_bot) selected = i;
      if (g->clients[i].is_bot) break;
    }
    if (selected < 0) break;
    cs16_transfer_round_player(&g->clients[selected]);
    --counts[team - 1];
    ++counts[2 - team];
  }
}

static void start_round(Cs16SGame *g) {
  const hxSGHostServices *services = g->imp ? g->imp->services : NULL;
  if (services && services->query) {
    const hxSGMapMovers *movers = services->query(services->context, HELIX_MAP_MOVERS_SERVICE,
                                                 HELIX_MAP_MOVERS_VERSION, sizeof(hxSGMapMovers));
    if (movers && movers->reset) movers->reset(movers->context);
  }
  cleanup_round_entities(g);
  cs16_cleanup_dropped_items(g);
  cs16_armoury_reset(g);
  cs16_update_ambient(g);

  if (!g->round_number) g->match_start_ms = g->server_time_ms;
  g->round_number++;
  g->gt.round_number = g->round_number;
  g->round_start_ms = g->server_time_ms;
  int freezetime_s = 3;
  if (g->imp && g->imp->cvar_int) {
    int ft = g->imp->cvar_int(g->eng, "mp_freezetime");
    if (ft >= 0 && ft <= 15)
      freezetime_s = ft;
  }
  g->freeze_end_ms = g->server_time_ms + freezetime_s * 1000;
  g->round_phase = (freezetime_s > 0) ? ROUND_FREEZE : ROUND_ACTIVE;
  if (g->imp && g->imp->cvar_set) {
    g->imp->cvar_set(g->eng, "g_weather_active", "1");
  }
  g->round_ended = 0;
  g->round_had_both_teams = 0;
  g->bomb_planted = 0;
  g->bomb_plant_ms = 0;
  g->last_beep_ms = 0;
  g->bomb_carrier_client = -1;
  g->bot_defuser = -1;
  g->last_bot_tick_ms = g->server_time_ms;
  g->vip_client = -1;

  g->bomb_dropped = 0;
  g->bomb_dropped_ms = 0;
  g->bomb_dropper_client = -1;
  g->bomb_dropped_on_death = 0;
  g->bomb_dropped_entity = -1;
  for (int cid = 0; cid < MAX_CLIENTS; ++cid)
    g->clients[cid].last_grenade[0] = '\0';
  if (g->num_bomb_sites > 0) {
    g->t_target_site = g->round_number % g->num_bomb_sites;
  }

  for (int i = 0; i < MAX_CLIENTS; ++i) {
    g->clients[i].has_bomb = 0;
    g->clients[i].is_vip = 0;
    g->clients[i].following_hostage = 0;
    g->clients[i].plant_ticks = 0;
    g->clients[i].defuse_ticks = 0;
    g->clients[i].is_dead = 0;
    g->clients[i].nvg_on = 0;
    g->clients[i].flashlight_on = 0;
    g->clients[i].flashlight_charge_ms = CS_FLASH_CHARGE_MS;
    if (g->round_number <= 1) {
      g->clients[i].survived_round = 0;
      g->clients[i].flashbang_count = 0;
      g->clients[i].hegrenade_count = 0;
      g->clients[i].smokegrenade_count = 0;
    } else if (g->clients[i].active && g->clients[i].team > 0) {
      hxSGBotState st;
      if (g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, i, &st) &&
          st.health > 0) {
        g->clients[i].survived_round = 1;
        for (int slot = 0; slot < 2; ++slot) {
          const char *name = g->imp->player_weapon_name
                                 ? g->imp->player_weapon_name(g->eng, i, slot)
                                 : NULL;
          snprintf(g->clients[i].retained_mode[slot],
                   sizeof(g->clients[i].retained_mode[slot]), "%s", name ? name : "");
        }
        /* Capture live ammo remaining after ROUND_OVER period */
        if (g->imp->player_weapon) {
          g->clients[i].primary_clip =
              g->imp->player_weapon(g->eng, i, HX_WEAPON_GET_CLIP, 0, NULL, 0);
          g->clients[i].primary_stock =
              g->imp->player_weapon(g->eng, i, HX_WEAPON_GET_STOCK, 0, NULL, 0);
          g->clients[i].secondary_clip =
              g->imp->player_weapon(g->eng, i, HX_WEAPON_GET_CLIP, 1, NULL, 0);
          g->clients[i].secondary_stock =
              g->imp->player_weapon(g->eng, i, HX_WEAPON_GET_STOCK, 1, NULL, 0);
        }
      } else {
        g->clients[i].survived_round = 0;
        g->clients[i].flashbang_count = 0;
        g->clients[i].hegrenade_count = 0;
        g->clients[i].smokegrenade_count = 0;
      }
    } else {
      g->clients[i].survived_round = 0;
    }
  }

  if (g->mode == MODE_ES && goldsrc_should_swap_sides(g->escape_rounds_completed, 3)) {
    for (int i = 0; i < MAX_CLIENTS; ++i)
      if (g->clients[i].active && g->clients[i].team > 0)
        cs16_transfer_round_player(&g->clients[i]);
    g->escape_rounds_completed = 0;
    const int score = g->score_t;
    g->score_t = g->score_ct;
    g->score_ct = score;
    g->gt.t_score = g->score_t;
    g->gt.ct_score = g->score_ct;
  }
  cs16_balance_teams(g);
  int counts[2];
  cs16_team_counts(g, counts);
  g->escape_roster = counts[0];
  g->escaped_count = 0;
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    g->clients[i].escaped = 0;
    g->clients[i].escape_eligible = g->clients[i].active && g->clients[i].team == 1;
  }

  /* DE mode: assign C4 bomb to ONE randomly selected Terrorist */
  if (g->mode == MODE_DE) {
    int t_candidates[MAX_CLIENTS];
    int num_t = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (g->clients[i].active && g->clients[i].team == 1) {
        t_candidates[num_t++] = i;
      }
    }
    if (num_t > 0) {
      int chosen = t_candidates[rand() % num_t];
      g->clients[chosen].has_bomb = 1;
      g->bomb_carrier_client = chosen;
      if (g->imp && g->imp->player_weapon) {
        cs16_give_weapon(g, chosen, 4, "c4", 1);
      }
    }
  }

  /* AS mode: assign VIP to ONE randomly selected Counter-Terrorist */
  if (g->mode == MODE_AS) {
    int ct_candidates[MAX_CLIENTS];
    int num_ct = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (g->clients[i].active && g->clients[i].team == 2) {
        ct_candidates[num_ct++] = i;
      }
    }
    if (num_ct > 0) {
      int chosen_vip = ct_candidates[rand() % num_ct];
      g->clients[chosen_vip].is_vip = 1;
      g->vip_client = chosen_vip;
    }
  }

  if (g->zbot.initialized) {
    zbot_restart_round(&g->zbot);
    g->zbot.attacking_team = 1;
    g->zbot.planter = g->bomb_carrier_client;
  }

  spawn_round_entities(g);

  /* Reset all func_breakable entities for the new round */
  if (g->imp && g->imp->entity_find && g->imp->entity_state) {
    int b_ids[64];
    int n_break =
        g->imp->entity_find(g->eng, "classname", "func_breakable", b_ids, 64);
    for (int b = 0; b < n_break; ++b) {
      g->imp->entity_state(g->eng, b_ids[b], 1, 1);
    }
  }

  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (g->clients[i].active && g->clients[i].team > 0) {
      spawn_client_on_team(g, i);
      apply_player_model(g, i);
    }
  }

  update_radar_objectives(g);
  sync_team_scores(g);

  snprintf(g->banner_text, sizeof(g->banner_text),
           "Round %d - Prepare to Fight!", g->round_number);
  g->banner_until_ms = g->server_time_ms + 2500;

  if (g->imp && g->imp->print) {
    char msg[128];
    snprintf(msg, sizeof(msg), "[CS16] Round %d started (Mode: %s)\n",
             g->round_number,
             g->mode == MODE_DE   ? "Bomb Defusal"
             : g->mode == MODE_CS ? "Hostage Rescue"
             : g->mode == MODE_AS ? "VIP Assassination"
                                  : "Team Deathmatch");
    g->imp->print(g->eng, msg);
  }
}

static void end_round(Cs16SGame *g, int winner_team, const char *reason) {
  for (int i = 0; i < MAX_CLIENTS; ++i)
    stop_planting(g, i);
  if (g->round_ended)
    return;
  g->round_ended = 1;
  if (g->mode == MODE_ES) ++g->escape_rounds_completed;
  g->round_phase = ROUND_OVER;
  if (g->imp && g->imp->cvar_set) {
    g->imp->cvar_set(g->eng, "g_weather_active", "0");
  }
  g->round_over_end_ms = g->server_time_ms + 4000;
  g->gt.last_winner = winner_team;
  goldsrc_gametype_set_state(&g->gt, GS_ROUND_OVER);
  if (g->imp && g->imp->fx_sound) {
    if (winner_team == 1) {
      g->imp->fx_sound(g->eng, "radio/terwin.wav", 0.0f, 0.0f, 0.0f);
    } else if (winner_team == 2) {
      g->imp->fx_sound(g->eng, "radio/ctwin.wav", 0.0f, 0.0f, 0.0f);
    }
  }

  int win_reward = 3250;
  int lose_reward = 1400;
  if (winner_team == 1) {
    g->score_t++;
    g->loss_streak_t = 0;
    g->loss_streak_ct++;
    lose_reward =
        1400 + (g->loss_streak_ct > 4 ? 4 : g->loss_streak_ct - 1) * 500;
  } else if (winner_team == 2) {
    g->score_ct++;
    g->loss_streak_ct = 0;
    g->loss_streak_t++;
    lose_reward =
        1400 + (g->loss_streak_t > 4 ? 4 : g->loss_streak_t - 1) * 500;
  }

  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (!g->clients[i].active || g->clients[i].team <= 0)
      continue;
    g->clients[i].money +=
        (g->clients[i].team == winner_team) ? win_reward : lose_reward;
    if (g->clients[i].money > 16000)
      g->clients[i].money = 16000;
  }

  sync_team_scores(g);

  snprintf(g->banner_text, sizeof(g->banner_text), "%s",
           reason && *reason ? reason
                             : (winner_team == 1   ? "Terrorists Win!"
                                : winner_team == 2 ? "Counter-Terrorists Win!"
                                                   : "Round Draw!"));
  g->banner_until_ms = g->server_time_ms + 4000;

  /* update_client_hud delivers the timed banner once to every player. */
  if (g->imp && g->imp->print) {
    char msg[160];
    snprintf(msg, sizeof(msg),
             "[CS16] Round %d won by %s: %s (T: %d, CT: %d)\n", g->round_number,
             winner_team == 1
                 ? "TERRORISTS"
                 : (winner_team == 2 ? "COUNTER-TERRORISTS" : "DRAW"),
             reason ? reason : "", g->score_t, g->score_ct);
    g->imp->print(g->eng, msg);
  }
}

static int cs16_bot_client_cmd(void *host_game, int client_num,
                               const char *cmd) {
  Cs16SGame *g = (Cs16SGame *)host_game;
  if (!g || !cmd || client_num < 0 || client_num >= MAX_CLIENTS)
    return 0;

  if (strncmp(cmd, "botmenu", 7) == 0) {
    ZBotAgent *b = &g->zbot.bots[client_num];
    int team = 0;
    if (b->desired_team == 0)
      team = 2; /* CT */
    else if (b->desired_team == 1)
      team = 1; /* T */
    else {
      int count_t = 0, count_ct = 0;
      for (int k = 0; k < MAX_CLIENTS; ++k) {
        if (g->clients[k].active) {
          if (g->clients[k].team == 1)
            count_t++;
          else if (g->clients[k].team == 2)
            count_ct++;
        }
      }
      team = (count_t <= count_ct) ? 1 : 2;
    }
    int start_money = 800;
    if (g->imp && g->imp->cvar_int) {
      int sm = g->imp->cvar_int(g->eng, "mp_startmoney");
      if (sm >= 800 && sm <= 16000)
        start_money = sm;
    }
    g->clients[client_num].active = 1;
    g->clients[client_num].is_bot = 1;
    g->clients[client_num].team = team;
    g->clients[client_num].class_id = (b->profile_idx % 4) + 1;
    g->clients[client_num].money = start_money;
    g->clients[client_num].survived_round = 0;

    spawn_client_on_team(g, client_num);
    apply_player_model(g, client_num);
    return 2;
  }
  return 1;
}

static int add_bot(Cs16SGame *g, int team) {
  if (g && team >= 1 && team <= 2 && g->imp && g->imp->cvar_int) {
    int counts[2];
    cs16_team_counts(g, counts);
    if (!goldsrc_team_join_allowed(counts, 0, team, g->imp->cvar_int(g->eng, "mp_limitteams")))
      return 0;
  }
  if (!g->zbot.initialized)
    return 0;
  const char *team_str = (team == 1)   ? "terrorist"
                         : (team == 2) ? "counterterrorist"
                                       : NULL;
  int cid = zbot_add_bot(&g->zbot, NULL, team_str, NULL);
  if (cid >= 0 && cid < MAX_CLIENTS) {
    g->num_bots++;
    g->zbot.bots[cid].joined = 1;
    g->zbot.bots[cid].next_join_ms = 0;
    cs16_bot_client_cmd(g, cid, "botmenu");
    return 1;
  }
  return 0;
}

static void kick_all_bots(Cs16SGame *g) {
  if (!g->zbot.initialized)
    return;
  zbot_kick_bot(&g->zbot, "all");
  g->num_bots = 0;
}

static void update_player_animations(Cs16SGame *g) {
  if (!g->imp || !g->imp->animation_input || !g->imp->entity_animation)
    return;
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (!g->clients[i].active || g->clients[i].team <= 0)
      continue;
    hxSGAnimationInput in;
    if (!g->imp->animation_input(g->eng, i, &in) || in.health <= 0 ||
        in.state != 1)
      continue;

    float speed2d = sqrtf(in.velocity[0] * in.velocity[0] +
                          in.velocity[1] * in.velocity[1]);
    const char *lower_clip = "cs16/animations/idle.hxac";
    unsigned once_mask = 0;

    if (!in.grounded) {
      lower_clip = "cs16/animations/jump.hxac";
      once_mask |= (1u << 1);
    } else if (in.stance == 1 || g->clients[i].plant_ticks > 0 || g->clients[i].plant_ms > 0) {
      lower_clip = (speed2d > 18.0f) ? "cs16/animations/crouch_walk.hxac"
                                     : "cs16/animations/crouch_idle.hxac";
    } else {
      if (speed2d > 135.0f)
        lower_clip = "cs16/animations/run.hxac";
      else if (speed2d > 15.0f)
        lower_clip = "cs16/animations/walk.hxac";
      else
        lower_clip = "cs16/animations/idle.hxac";
    }

    const char *wname = cs_short_weapon(in.weapon_name);
    int is_knife_or_c4 =
        (strcmp(wname, "knife") == 0 || strcmp(wname, "c4") == 0 ||
         strcmp(wname, "hegrenade") == 0);
    int is_pistol =
        (!is_knife_or_c4 &&
         (strcmp(wname, "glock") == 0 || strcmp(wname, "usp") == 0 ||
          strcmp(wname, "deagle") == 0 || strcmp(wname, "p228") == 0 ||
          strcmp(wname, "fiveseven") == 0 || strcmp(wname, "elites") == 0));

    const char *upper_clip = "cs16/animations/aim_rifle.hxac";
    if (g->clients[i].plant_ticks > 0 || g->clients[i].plant_ms > 0) {
      upper_clip = "cs16/animations/crouch_plant.hxac";
    } else if (is_knife_or_c4) {
      if (in.firing) {
        upper_clip = "cs16/animations/shoot_knife.hxac";
        once_mask |= (1u << 2);
      } else
        upper_clip = "cs16/animations/aim_knife.hxac";
    } else if (is_pistol) {
      if (in.reloading) {
        upper_clip = "cs16/animations/reload_pistol.hxac";
        once_mask |= (1u << 2);
      } else if (in.firing) {
        upper_clip = "cs16/animations/shoot_pistol.hxac";
        once_mask |= (1u << 2);
      } else
        upper_clip = "cs16/animations/aim_pistol.hxac";
    } else {
      if (in.reloading) {
        upper_clip = "cs16/animations/reload_rifle.hxac";
        once_mask |= (1u << 2);
      } else if (in.firing) {
        upper_clip = "cs16/animations/shoot_rifle.hxac";
        once_mask |= (1u << 2);
      } else
        upper_clip = "cs16/animations/aim_rifle.hxac";
    }

    hxSGAnimation cmd;
    memset(&cmd, 0, sizeof(cmd));
    cmd.clips[0] = NULL;
    cmd.clips[1] = lower_clip;
    cmd.clips[2] = upper_clip;
    cmd.rates[0] = 1.0f;
    cmd.rates[1] = 1.0f;
    cmd.rates[2] = 1.0f;
    cmd.fade_seconds = 0.12f;
    cmd.once_mask = once_mask;
    cmd.restart_mask = 0;
    cmd.held_tag = "Bip01 R Hand";
    g->imp->entity_animation(g->eng, -3 - i, &cmd);
  }
}

static void cs16_push_buy_feed(Cs16SGame *g, int cid, const char *sprite_path) {
  if (!g || cid < 0 || cid >= MAX_CLIENTS || !sprite_path || !*sprite_path)
    return;
  CsClient *cl = &g->clients[cid];
  for (int i = 4; i > 0; --i) {
    memcpy(cl->buy_feed[i], cl->buy_feed[i - 1], sizeof(cl->buy_feed[i]));
    cl->buy_feed_until_ms[i] = cl->buy_feed_until_ms[i - 1];
  }
  snprintf(cl->buy_feed[0], sizeof(cl->buy_feed[0]), "%s", sprite_path);
  cl->buy_feed_until_ms[0] = g->server_time_ms + 4000;
}

static void update_client_hud(Cs16SGame *g, int cid) {
  if (!g->imp || !g->imp->player_ui)
    return;
  const char *mode_str = "TDM"; //no tdm in cs1.6 by default
  if (g->mode == MODE_DE)
    mode_str = "DE";
  else if (g->mode == MODE_CS)
    mode_str = "CS";
  else if (g->mode == MODE_AS)
    mode_str = "AS";
  else if (g->mode == MODE_ES)
    mode_str = "ES";

  int round_limit_s = 120;
  if (g->imp->cvar_float) {
    float rt = g->imp->cvar_float(g->eng, "mp_roundtime");
    if (rt >= 1.0f && rt <= 9.0f)
      round_limit_s = (int)(rt * 60.0f);
  }

  char timer_buf[48];
  if (g->round_phase == ROUND_FREEZE) {
    int freeze_rem = (g->freeze_end_ms - g->server_time_ms + 999) / 1000;
    if (freeze_rem < 0)
      freeze_rem = 0;
    snprintf(timer_buf, sizeof(timer_buf), "FREEZE 00:%02d", freeze_rem);
  } else if (g->mode == MODE_DE && g->bomb_planted) {
    int c4_timer_s = 45;
    if (g->imp && g->imp->cvar_int) {
      int ct = g->imp->cvar_int(g->eng, "mp_c4timer");
      if (ct >= 10 && ct <= 90)
        c4_timer_s = ct;
    }
    int bomb_rem = c4_timer_s - (g->server_time_ms - g->bomb_plant_ms) / 1000;
    if (bomb_rem < 0)
      bomb_rem = 0;
    snprintf(timer_buf, sizeof(timer_buf), "*C4 00:%02d*", bomb_rem);
  } else {
    int elapsed_s = (g->server_time_ms - g->freeze_end_ms) / 1000;
    if (elapsed_s < 0)
      elapsed_s = 0;
    int rem = round_limit_s - elapsed_s;
    if (rem < 0)
      rem = 0;
    snprintf(timer_buf, sizeof(timer_buf), "%02d:%02d", rem / 60, rem % 60);
  }

  int hp = 100;
  if (g->imp->bot_state) {
    hxSGBotState pst;
    if (g->imp->bot_state(g->eng, cid, &pst)) {
      hp = pst.health;
      if (hp < 0)
        hp = 0;
    }
  }

  char hp_buf[16];
  snprintf(hp_buf, sizeof(hp_buf), "%d", hp);

  char arm_buf[24];
  snprintf(arm_buf, sizeof(arm_buf), "%d", g->clients[cid].armor);

  char money_buf[16];
  snprintf(money_buf, sizeof(money_buf), "$%d", g->clients[cid].money);

  char ammo_buf[48];
  const char *active_weap = cs_short_weapon(
      g->imp->player_weapon_name ? g->imp->player_weapon_name(g->eng, cid, -1)
                                 : "");
  if (strcmp(active_weap, "knife") == 0) {
    snprintf(ammo_buf, sizeof(ammo_buf), "KNIFE");
  } else if (strcmp(active_weap, "c4") == 0) {
    snprintf(ammo_buf, sizeof(ammo_buf), "C4 BOMB");
  } else {
    int slot = 0;
    if (strcmp(active_weap, "glock") == 0 || strcmp(active_weap, "usp") == 0 ||
        strcmp(active_weap, "deagle") == 0 ||
        strcmp(active_weap, "p228") == 0 ||
        strcmp(active_weap, "fiveseven") == 0 ||
        strcmp(active_weap, "elites") == 0) {
      slot = 1;
    } else if (strcmp(active_weap, "hegrenade") == 0) {
      slot = 3;
    }
    int clip = g->imp->player_weapon
                   ? g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_CLIP, slot,
                                           NULL, 0)
                   : -1;
    int stock = g->imp->player_weapon
                    ? g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK,
                                            slot, NULL, 0)
                    : -1;
    if (clip >= 0 && stock >= 0) {
      snprintf(ammo_buf, sizeof(ammo_buf), "%d | %d", clip, stock);
    } else {
      snprintf(ammo_buf, sizeof(ammo_buf), "-- | --");
    }
  }

  char score_buf[64];
  snprintf(score_buf, sizeof(score_buf), "[%s]  T: %d   CT: %d", mode_str,
           g->score_t, g->score_ct);

  char status_buf[96];
  status_buf[0] = '\0';
  CsClient *owner = &g->clients[cid];
  const int alive = !owner->is_dead && owner->team > 0;
  if (alive && strcmp(active_weap, owner->last_active_weap) != 0) {
    if (owner->last_active_weap[0] != '\0')
      owner->weapon_switch_until_ms = g->server_time_ms + 2500;
    snprintf(owner->last_active_weap, sizeof(owner->last_active_weap), "%s", active_weap);
  }
  const int inv_show = alive && g->server_time_ms < owner->weapon_switch_until_ms;
  char inventory[7][64] = {{0}};
  if (alive) {
    const char *grenades[] = {owner->hegrenade_count ? "hegrenade" : "",
                              owner->flashbang_count ? "flashbang" : "",
                              owner->smokegrenade_count ? "smokegrenade" : "",
                              owner->flashbang_count > 1 ? "flashbang" : ""};
    for (int slot = 0; slot < 7; ++slot) {
      const char *name = "";
      if (slot >= 3)
        name = grenades[slot - 3];
      else if (slot == 0 && owner->has_shield)
        name = "shield";
      else if (g->imp->player_weapon_name)
        name = cs_short_weapon(g->imp->player_weapon_name(g->eng, cid, slot));
      if (*name && strcmp(name, "none") && strcmp(name, "c4"))
        snprintf(inventory[slot], sizeof(inventory[slot]), "sprites/hud/%s_%.40s.dds",
                 !strcmp(name, active_weap) && slot != 6 ? "sel" : "inv", name);
    }
  }
  if (g->clients[cid].is_vip)
    strncat(status_buf, "[VIP] ", sizeof(status_buf) - strlen(status_buf) - 1);

  char progress_buf[96];
  progress_buf[0] = '\0';
  char pct_buf[16] = "0";
  if (g->clients[cid].plant_ms > 0) {
    int pct = (g->clients[cid].plant_ms * 100) / 3500;
    if (pct > 100)
      pct = 100;
    snprintf(progress_buf, sizeof(progress_buf), "PLANTING C4... %d%%", pct);
    snprintf(pct_buf, sizeof(pct_buf), "%d", pct);
  } else if (g->clients[cid].defuse_ms > 0) {
    int needed_ms = g->clients[cid].has_defuser ? 5000 : 10000;
    int pct = (g->clients[cid].defuse_ms * 100) / needed_ms;
    if (pct > 100)
      pct = 100;
    snprintf(progress_buf, sizeof(progress_buf), "DEFUSING BOMB... %d%%", pct);
    snprintf(pct_buf, sizeof(pct_buf), "%d", pct);
  } else if (g->server_time_ms < g->banner_until_ms && g->banner_text[0]) {
    snprintf(progress_buf, sizeof(progress_buf), "%s", g->banner_text);
  }

  char flashlight_charge[8];
  snprintf(flashlight_charge, sizeof(flashlight_charge), "%d",
           (g->clients[cid].flashlight_charge_ms * 100 + CS_FLASH_CHARGE_MS - 1) / CS_FLASH_CHARGE_MS);
  const char *armor_icon =
      owner->has_helmet ? "sprites/hud/suithelmet_full.dds" : "sprites/hud/suit_full.dds";
  const char *buy_slots[5];
  for (int b = 0; b < 5; ++b)
    buy_slots[b] = (alive && g->server_time_ms < owner->buy_feed_until_ms[b])
                       ? owner->buy_feed[b]
                       : "";
  static const char *const keys[] = {
      "ui_health", "ui_cs16_armor", "ui_timer", "ui_money", "ui_ammo", "ui_score",
      "ui_status", "ui_progress", "ui_progress_pct", "ui_cs16_nvg", "ui_team",
      "ui_cs16_flashlight", "ui_cs16_flashlight_charge", "ui_cs16_mode",
      "ui_cs16_carrier", "ui_cs16_slot1", "ui_cs16_slot2", "ui_cs16_slot3", "ui_cs16_slot4",
      "ui_cs16_flash", "ui_cs16_smoke", "ui_cs16_flash2", "ui_cs16_kit",
      "ui_cs16_buyzone", "ui_cs16_armor_icon", "ui_cs16_inv_show",
      "ui_cs16_buy1", "ui_cs16_buy2", "ui_cs16_buy3", "ui_cs16_buy4", "ui_cs16_buy5"};
  const char *values[] = {
      hp_buf, arm_buf, timer_buf, money_buf, ammo_buf, score_buf, status_buf,
      progress_buf, pct_buf, g->clients[cid].nvg_on ? "1" : "0",
      g->clients[cid].team == 1 ? "1" : g->clients[cid].team == 2 ? "2" : "0",
      g->clients[cid].flashlight_on ? "1" : "0", flashlight_charge, mode_str,
      owner->has_bomb && !owner->is_dead ? "1" : "0",
      inventory[0], inventory[1], inventory[2], inventory[3], inventory[4],
      inventory[5], inventory[6], alive && owner->has_defuser ? "1" : "0",
      alive && client_in_buyzone(g, cid) ? "1" : "0",
      armor_icon, inv_show ? "1" : "0",
      buy_slots[0], buy_slots[1], buy_slots[2], buy_slots[3], buy_slots[4]};
  _Static_assert(sizeof(keys) / sizeof(keys[0]) == sizeof(values) / sizeof(values[0]) &&
                 sizeof(keys) / sizeof(keys[0]) == sizeof(owner->hud_values) / sizeof(owner->hud_values[0]),
                 "CS16 HUD fields must match the per-client cache");
  for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
    char *previous = g->clients[cid].hud_values[i];
    if (strcmp(previous, values[i]) != 0 &&
        g->imp->player_ui(g->eng, cid, 0, keys[i], values[i]))
      snprintf(previous, sizeof(g->clients[cid].hud_values[i]), "%s", values[i]);
  }
}

static void update_hud(Cs16SGame *g) {
  for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
    if (g->clients[cid].active && !g->clients[cid].is_bot)
      update_client_hud(g, cid);
  }
}

static void plant_bomb_at(Cs16SGame *g, int planter_cid, const float pos[3]) {
  if (g->bomb_planted || g->round_ended)
    return;
  g->bomb_planted = 1;
  int c4_timer_s = 45;
  if (g->imp && g->imp->cvar_int) {
    int ct = g->imp->cvar_int(g->eng, "mp_c4timer");
    if (ct >= 10 && ct <= 90)
      c4_timer_s = ct;
  }
  goldsrc_gametype_set_timers(&g->gt, -1, -1, -1, c4_timer_s * 1000);
  goldsrc_gametype_plant_bomb(&g->gt);
  g->bomb_plant_ms = g->server_time_ms;
  g->last_beep_ms = g->server_time_ms;
  g->next_bomb_blink_ms = g->server_time_ms + 2000;
  memcpy(g->bomb_pos, pos, sizeof(g->bomb_pos));
  snap_feet_to_floor_ex(g, g->bomb_pos, planter_cid);
  if (g->imp && g->imp->fx_sound) {
    g->imp->fx_sound(g->eng, "radio/bombpl.wav", pos[0], pos[1], pos[2]);
  }
  if (g->bomb_dropped_entity >= 0 && g->imp && g->imp->entity_remove) {
    g->imp->entity_remove(g->eng, g->bomb_dropped_entity);
    g->bomb_dropped_entity = -1;
  }
  g->bomb_dropped = 0;
  g->clients[planter_cid].has_bomb = 0;
  stop_planting(g, planter_cid);
  apply_player_model(g, planter_cid);
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    g->clients[i].defuse_ticks = 0;
    g->clients[i].defuse_ms = 0;
  }
  g->clients[planter_cid].money += 300;
  if (g->clients[planter_cid].money > 16000)
    g->clients[planter_cid].money = 16000;

  if (g->imp && g->imp->player_weapon) {
    g->imp->player_weapon(g->eng, planter_cid, HX_WEAPON_TAKE, 3, "c4", 0);
    if (g->clients[planter_cid].primary_weap[0])
      g->imp->player_weapon(g->eng, planter_cid, HX_WEAPON_SWITCH, 0,
                            g->clients[planter_cid].primary_weap, 0);
    else
      g->imp->player_weapon(g->eng, planter_cid, HX_WEAPON_SWITCH, 1,
                            g->clients[planter_cid].secondary_weap, 0);
  }

  if (g->imp && g->imp->entity_spawn && g->imp->entity_model) {
    int ent = g->imp->entity_spawn(g->eng, "script_model", g->bomb_pos);
    if (ent >= 0) {
      g->imp->entity_model(g->eng, ent, "models/w_c4.obj");
      g->bomb_entity_handle = ent;
      float yaw = 0.0f;
      if (g->imp->entity_transform) {
        float angles[3] = {0.0f, (float)(rand() % 360), 0.0f};
        if (g->imp->entity_transform(g->eng, ent, g->bomb_pos, angles, NULL, NULL))
          yaw = angles[1] * (3.14159265f / 180.0f);
      }
      /* Center of the red display on w_c4, lifted slightly above its surface. */
      const float x = -0.42f, y = -0.46f;
      g->bomb_led_pos[0] = g->bomb_pos[0] + x * cosf(yaw) - y * sinf(yaw);
      g->bomb_led_pos[1] = g->bomb_pos[1] + x * sinf(yaw) + y * cosf(yaw);
      g->bomb_led_pos[2] = g->bomb_pos[2] + 6.65f;
    }
  }
  if (g->imp && g->imp->fx_sound) {
    g->imp->fx_sound(g->eng, "weapons/c4_plant.wav", g->bomb_pos[0],
                     g->bomb_pos[1], g->bomb_pos[2]);
  }

  update_radar_objectives(g);
  snprintf(g->banner_text, sizeof(g->banner_text),
           "The bomb has been planted!");
  g->banner_until_ms = g->server_time_ms + 3500;
  if (g->imp && g->imp->print)
    g->imp->print(g->eng, "[CS16] The bomb has been planted!\n");
}

static void cs16_bot_objectives(Cs16SGame *g, int delta_ms) {
  if (!g || !g->zbot.initialized || !g->imp || !g->imp->bot_state ||
      g->round_phase != ROUND_ACTIVE)
    return;

  if (g->mode == MODE_DE) {
    hxSGBotState st;
    if (g->bomb_planted &&
        (g->bot_defuser < 0 || !g->imp->bot_state(g->eng, g->bot_defuser, &st) ||
         st.health <= 0 || g->clients[g->bot_defuser].team != 2)) {
      float best = 1e9f;
      g->bot_defuser = -1;
      for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!zbot_is_bot(&g->zbot, i) || g->clients[i].team != 2 ||
            !g->imp->bot_state(g->eng, i, &st) || st.health <= 0)
          continue;
        const float score = dist3(st.origin, g->bomb_pos) -
                            (g->clients[i].has_defuser ? 120.f : 0.f);
        if (score < best) {
          best = score;
          g->bot_defuser = i;
        }
      }
    }

    g->zbot.defuser = g->bot_defuser;
    int defenders_assigned = 0;
    int attackers_assigned = 0;
    for (int i = 0; i < MAX_CLIENTS && !g->round_ended; ++i) {
      if (!zbot_is_bot(&g->zbot, i))
        continue;
      CsClient *cl = &g->clients[i];
      ZBotObjectiveTask task = {0};
      if (!g->imp->bot_state(g->eng, i, &st) || st.health <= 0 || cl->team <= 0) {
        stop_planting(g, i);
        zbot_set_objective(&g->zbot, i, NULL);
        continue;
      }

      if (g->bomb_planted) {
        const int defusing = i == g->bot_defuser;
        task.kind = defusing ? ZBOT_OBJECTIVE_HQ :
                    cl->team == 2 ? ZBOT_OBJECTIVE_C4_SUPPORT : ZBOT_OBJECTIVE_GUARD;
        task.radius = defusing ? 64.f : cl->team == 2 ? 135.f : 210.f;
        memcpy(task.origin, g->bomb_pos, sizeof(task.origin));
        int can_defuse = defusing && st.grounded &&
                         dist2d(st.origin, g->bomb_pos) <= task.radius &&
                         fabsf(st.origin[2] - g->bomb_pos[2]) <= 40.f;
        if (can_defuse && g->imp->trace_query) {
          const float end[3] = {g->bomb_pos[0], g->bomb_pos[1], g->bomb_pos[2] + 4.f};
          const float zero[3] = {0};
          hxSGTrace hit;
          can_defuse = g->imp->trace_query(g->eng, st.eye, end, zero, zero, 1, -3 - i, &hit) &&
                       !hit.startsolid && hit.fraction >= 0.99f;
        }
        cl->defuse_ms = can_defuse ? cl->defuse_ms + delta_ms : 0;
        if (cl->defuse_ms >= (cl->has_defuser ? 5000 : 10000)) {
          end_round(g, 2, "The bomb has been defused! Counter-Terrorists Win!");
          break;
        }
      } else if (g->bomb_dropped && cl->team == 1) {
        task.kind = ZBOT_OBJECTIVE_HQ;
        task.radius = 36.f;
        memcpy(task.origin, g->bomb_dropped_pos, sizeof(task.origin));
      } else if (g->num_bomb_sites > 0) {
        const int target_site = g->t_target_site % g->num_bomb_sites;
        /* Assign by team order, independent of how the host allocated slots. */
        int site_idx = target_site;
        if (cl->team == 2) {
          site_idx = (g->round_number + defenders_assigned++) % g->num_bomb_sites;
        } else if (!cl->has_bomb && ++attackers_assigned % 3 == 0) {
          site_idx = (target_site + 1) % g->num_bomb_sites;
        }
        const CsObjective *site = &g->bomb_sites[site_idx];
        task.kind = cl->has_bomb ? ZBOT_OBJECTIVE_HQ : ZBOT_OBJECTIVE_GUARD;
        task.radius = cl->has_bomb ? 65.f : 220.f;
        memcpy(task.origin, site->origin, sizeof(task.origin));
        if (cl->has_bomb && st.grounded && point_near_objective(st.origin, site, 100.0f)) {
          if (!cl->plant_ms && g->imp->player_weapon) {
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SWITCH, 4, "c4", 0);
            if (g->imp->player_script_control)
              cl->plant_locked = g->imp->player_script_control(g->eng, i, 2, -1);
          }
          const int last_click = cl->plant_ms / 450;
          cl->plant_ms += delta_ms;
          if (g->imp->fx_sound && cl->plant_ms / 450 > last_click && cl->plant_ms < 3500)
            g->imp->fx_sound(g->eng, "weapons/c4_click.wav", st.origin[0], st.origin[1], st.origin[2]);
          if (cl->plant_ms >= 3500) {
            plant_bomb_at(g, i, st.origin);
            continue;
          }
        } else if (cl->plant_ms) {
          stop_planting(g, i);
        }
      }
      zbot_set_objective(&g->zbot, i, &task);
    }
  } else if (g->mode == MODE_CS) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!zbot_is_bot(&g->zbot, i))
        continue;
      hxSGBotState st;
      if (!g->imp->bot_state || !g->imp->bot_state(g->eng, i, &st) ||
          st.health <= 0) {
        zbot_set_objective(&g->zbot, i, NULL);
        continue;
      }
      int team = g->clients[i].team;
      if (team == 2) { /* CT rescues hostages */
        if (g->clients[i].following_hostage && g->num_rescue_zones > 0) {
          ZBotObjectiveTask task;
          memset(&task, 0, sizeof(task));
          task.kind = ZBOT_OBJECTIVE_RE_DELIVER;
          memcpy(task.origin, g->rescue_zones[0].origin, sizeof(task.origin));
          task.radius = 120.0f;
          zbot_set_objective(&g->zbot, i, &task);
        } else {
          int best_h = -1;
          float min_hd = 1e9f;
          const ZBotObjectiveTask *previous = &g->zbot.bots[i].objective;
          const int previous_hostage = previous->kind == ZBOT_OBJECTIVE_RE_PICKUP
                                           ? previous->entity - 1 : -1;
          for (int h = 0; h < g->num_hostages; ++h) {
            if (!g->hostages[h].rescued && g->hostages[h].leader_client < 0) {
              float d = dist3(st.origin, g->hostages[h].origin);
              if (h == previous_hostage) {
                best_h = h;
                min_hd = d;
                break;
              }
              if (d < min_hd) {
                min_hd = d;
                best_h = h;
              }
            }
          }
          if (best_h >= 0) {
            ZBotObjectiveTask task;
            memset(&task, 0, sizeof(task));
            task.kind = ZBOT_OBJECTIVE_RE_PICKUP;
            task.entity = best_h + 1;
            memcpy(task.origin, g->hostages[best_h].origin,
                   sizeof(task.origin));
            task.radius = 80.0f;
            zbot_set_objective(&g->zbot, i, &task);
            if (min_hd < 110.0f) {
              g->hostages[best_h].leader_client = i;
              g->clients[i].following_hostage = 1;
            }
          } else if (g->num_rescue_zones > 0) {
            ZBotObjectiveTask task = {0};
            task.kind = ZBOT_OBJECTIVE_GUARD;
            task.radius = 170.f;
            memcpy(task.origin, g->rescue_zones[0].origin, sizeof(task.origin));
            zbot_set_objective(&g->zbot, i, &task);
          }
        }
      } else if (team == 1 && g->num_hostages > 0) {
        int h_idx = i % g->num_hostages;
        for (int h = 0; h < g->num_hostages && g->hostages[h_idx].rescued; ++h)
          h_idx = (h_idx + 1) % g->num_hostages;
        ZBotObjectiveTask task;
        memset(&task, 0, sizeof(task));
        task.kind = ZBOT_OBJECTIVE_GUARD;
        memcpy(task.origin, g->hostages[h_idx].origin, sizeof(task.origin));
        task.radius = 250.0f;
        zbot_set_objective(&g->zbot, i, &task);
      }
    }
  } else if (g->mode == MODE_ES && g->num_escape_zones > 0) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!zbot_is_bot(&g->zbot, i)) continue;
      ZBotObjectiveTask task = {0};
      if (g->clients[i].team > 0 && !g->clients[i].escaped) {
        task.kind = g->clients[i].team == 1 ? ZBOT_OBJECTIVE_HQ : ZBOT_OBJECTIVE_GUARD;
        task.radius = g->clients[i].team == 1 ? 24.f : 160.f;
        memcpy(task.origin, g->escape_zones[i % g->num_escape_zones].origin, sizeof(task.origin));
      }
      zbot_set_objective(&g->zbot, i, &task);
    }
  } else if (g->mode == MODE_AS) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!zbot_is_bot(&g->zbot, i))
        continue;
      hxSGBotState st;
      if (!g->imp->bot_state || !g->imp->bot_state(g->eng, i, &st) ||
          st.health <= 0) {
        zbot_set_objective(&g->zbot, i, NULL);
        continue;
      }
      if (g->clients[i].is_vip && g->num_vip_zones > 0) {
        ZBotObjectiveTask task;
        memset(&task, 0, sizeof(task));
        task.kind = ZBOT_OBJECTIVE_RE_DELIVER;
        memcpy(task.origin, g->vip_zones[0].origin, sizeof(task.origin));
        task.radius = 110.0f;
        zbot_set_objective(&g->zbot, i, &task);
        if (point_near_objective(st.origin, &g->vip_zones[0], 150.0f)) {
          end_round(g, 2, "The VIP has escaped! Counter-Terrorists Win!");
        }
      } else if (g->vip_client >= 0) {
        hxSGBotState vst;
        if (g->imp->bot_state(g->eng, g->vip_client, &vst) && vst.health > 0) {
          const ZBotObjectiveTask *previous = &g->zbot.bots[i].objective;
          if (previous->kind == ZBOT_OBJECTIVE_GUARD &&
              dist3(previous->origin, vst.origin) < 120.f)
            continue;
          ZBotObjectiveTask task;
          memset(&task, 0, sizeof(task));
          task.kind = ZBOT_OBJECTIVE_GUARD;
          memcpy(task.origin, vst.origin, sizeof(task.origin));
          task.radius = (g->clients[i].team == 2) ? 180.0f : 260.0f;
          zbot_set_objective(&g->zbot, i, &task);
        }
      }
    }
  }
}

static int cs16_hostage_segment_clear(Cs16SGame *g, int leader,
                                       const float *from, const float *to) {
  if (!g->imp->trace_query)
    return 1;
  const float start[3] = {from[0], from[1], from[2] + 19.f};
  const float end[3] = {to[0], to[1], to[2] + 19.f};
  const float mins[3] = {-11.f, -11.f, -4.f}, maxs[3] = {11.f, 11.f, 25.f};
  hxSGTrace tr = {0};
  return g->imp->trace_query(g->eng, start, end, mins, maxs, 1,
                            -3 - leader, &tr) &&
         !tr.startsolid && tr.fraction >= 0.999f;
}

static int cs16_hostage_waypoint(Cs16SGame *g, int leader, const float *feet) {
  int nearest = -1;
  float best = 400.f;
  for (int i = 0; i < g->zbot.wp_count; ++i) {
    const ZBotWaypoint *wp = &g->zbot.waypoints[i];
    if (wp->flags & (ZBOT_WP_LADDER | ZBOT_WP_CROUCH | ZBOT_WP_HAZARD))
      continue;
    const float point[3] = {wp->origin[0], wp->origin[1], wp->origin[2] - 24.f};
    const float distance = dist3(feet, point);
    if (distance < best && cs16_hostage_segment_clear(g, leader, feet, point)) {
      best = distance;
      nearest = i;
    }
  }
  return nearest;
}

static int cs16_hostage_target(Cs16SGame *g, int index, int leader,
                               const float *goal, float target[3]) {
  CsObjective *hostage = &g->hostages[index];
  CsHostageRoute *path = &g->hostage_routes[index];
  if (cs16_hostage_segment_clear(g, leader, hostage->origin, goal)) {
    path->length = path->next = path->recompute_ms = 0;
    memcpy(target, goal, 3 * sizeof(float));
    return dist2d(hostage->origin, goal) > 64.f;
  }
  if (path->leader != leader || g->server_time_ms >= path->recompute_ms) {
    const int begin = cs16_hostage_waypoint(g, leader, hostage->origin);
    const int end = cs16_hostage_waypoint(g, leader, goal);
    const int team = g->zbot.path_team;
    g->zbot.path_team = -1;
    path->length = zbot_find_path(&g->zbot, begin, end, path->route, ZBOT_MAX_PATH);
    g->zbot.path_team = team;
    path->next = 0;
    path->leader = leader;
    path->recompute_ms = g->server_time_ms + 450;
  }
  while (path->next < path->length) {
    const ZBotWaypoint *wp = &g->zbot.waypoints[path->route[path->next]];
    if (wp->flags & (ZBOT_WP_LADDER | ZBOT_WP_CROUCH | ZBOT_WP_HAZARD)) {
      path->length = 0;
      return 0;
    }
    target[0] = wp->origin[0];
    target[1] = wp->origin[1];
    target[2] = wp->origin[2] - 24.f;
    if (dist2d(hostage->origin, target) > 18.f)
      return 1;
    ++path->next;
  }
  return 0;
}

static void cs16_move_hostage(Cs16SGame *g, int index, int leader,
                              const float *leader_origin, float dt_s) {
  CsObjective *hostage = &g->hostages[index];
  const float goal[3] = {leader_origin[0], leader_origin[1], leader_origin[2] - 24.f};
  const int is_direct = cs16_hostage_segment_clear(g, leader, hostage->origin, goal);
  float target[3];
  if (!cs16_hostage_target(g, index, leader, goal, target))
    return;
  const float dx = target[0] - hostage->origin[0];
  const float dy = target[1] - hostage->origin[1];
  const float distance = sqrtf(dx * dx + dy * dy);
  if (distance <= 0.001f)
    return;
  const float step = fminf(195.f * dt_s, distance - (is_direct ? 56.f : 0.f));
  if (step <= 0.f)
    return;
  float next[3] = {hostage->origin[0] + dx * step / distance,
                   hostage->origin[1] + dy * step / distance, hostage->origin[2]};
  if (g->imp->trace_query) {
    const float start[3] = {next[0], next[1], next[2] + 19.f};
    const float end[3] = {next[0], next[1], next[2] - 32.f};
    const float mins[3] = {-4.f, -4.f, 0.f}, maxs[3] = {4.f, 4.f, 4.f};
    hxSGTrace floor = {0};
    if (!g->imp->trace_query(g->eng, start, end, mins, maxs, 1,
                             -3 - leader, &floor) ||
        floor.startsolid || floor.fraction >= 1.f)
      return;
    next[2] = floor.position[2] + 1.f;
  }
  if (!cs16_hostage_segment_clear(g, leader, hostage->origin, next))
    return;
  memcpy(hostage->origin, next, sizeof(next));
  hostage->yaw = atan2f(dy, dx) * (180.0f / 3.14159265f);
  if (hostage->entity_handle >= 0 && g->imp->entity_transform) {
    const float angles[3] = {0.f, hostage->yaw, 0.f};
    g->imp->entity_transform(g->eng, hostage->entity_handle, hostage->origin,
                             angles, NULL, NULL);
  }
}

static void update_hostages_and_objectives(Cs16SGame *g, float dt_s) {
  if (g->mode != MODE_CS || g->round_ended)
    return;
  for (int h = 0; h < g->num_hostages; ++h) {
    if (g->hostages[h].rescued)
      continue;
    int leader = g->hostages[h].leader_client;
    if (leader >= 0 && leader < MAX_CLIENTS && g->clients[leader].active) {
      hxSGBotState lst;
      if (!g->imp->bot_state || !g->imp->bot_state(g->eng, leader, &lst) ||
          lst.health <= 0) {
        g->hostages[h].leader_client = -1;
        g->clients[leader].following_hostage = 0;
        continue;
      }
      cs16_move_hostage(g, h, leader, lst.origin, dt_s);
      /* Check if hostage reached any rescue zone */
      for (int r = 0; r < g->num_rescue_zones; ++r) {
        if (point_near_objective(g->hostages[h].origin, &g->rescue_zones[r], 96.f)) {
          g->hostages[h].rescued = 1;
          g->hostages[h].leader_client = -1;
          if (g->hostages[h].entity_handle >= 0 && g->imp->entity_remove) {
            g->imp->entity_remove(g->eng, g->hostages[h].entity_handle);
            g->hostages[h].entity_handle = -1;
          }
          g->clients[leader].money += 1000;
          if (g->clients[leader].money > 16000)
            g->clients[leader].money = 16000;
          if (g->imp->print)
            g->imp->print(g->eng,
                          "[CS16] A hostage has been rescued! (+$1000)\n");
          update_radar_objectives(g);
          break;
        }
      }
    }
  }
  if (g->num_hostages > 0) {
    int all_rescued = 1;
    for (int h = 0; h < g->num_hostages; ++h) {
      if (!g->hostages[h].rescued) {
        all_rescued = 0;
        break;
      }
    }
    if (all_rescued) {
      end_round(g, 2, "All Hostages Rescued! Counter-Terrorists Win!");
    }
  }
}

static void check_team_elimination(Cs16SGame *g) {
  if (g->round_ended || g->round_phase != ROUND_ACTIVE || !g->imp ||
      !g->imp->bot_state)
    return;
  if ((g->server_time_ms - g->round_start_ms) < 2000)
    return;

  int total_t = 0, total_ct = 0;
  int alive_t = 0, alive_ct = 0;
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (!g->clients[i].active)
      continue;
    if (g->clients[i].team == 1) {
      total_t++;
      hxSGBotState st;
      if (g->imp->bot_state(g->eng, i, &st) && st.health > 0)
        alive_t++;
    } else if (g->clients[i].team == 2) {
      total_ct++;
      hxSGBotState st;
      if (g->imp->bot_state(g->eng, i, &st) && st.health > 0)
        alive_ct++;
    }
  }

  if (alive_t > 0 && alive_ct > 0) {
    g->round_had_both_teams = 1;
  }
  if (!g->round_had_both_teams)
    return;

  if (total_t > 0 && total_ct > 0) {
    if (alive_ct == 0) {
      end_round(g, 1, "Terrorists Win! (All Counter-Terrorists Eliminated)");
    } else if (alive_t == 0 && !(g->mode == MODE_DE && g->bomb_planted)) {
      end_round(g, 2, "Counter-Terrorists Win! (All Terrorists Eliminated)");
    }
  }
}

static int cs16_gt_check_start(goldsrc_gametype_t *gt, void *userdata) {
  (void)gt;
  Cs16SGame *g = (Cs16SGame *)userdata;
  if (!g)
    return 0;
  int t_count = 0, ct_count = 0;
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (g->clients[i].active) {
      if (g->clients[i].team == 1)
        t_count++;
      else if (g->clients[i].team == 2)
        ct_count++;
    }
  }
  return (t_count + ct_count > 0);
}

static void cs16_gt_on_round_start(goldsrc_gametype_t *gt, void *userdata) {
  (void)gt;
  Cs16SGame *g = (Cs16SGame *)userdata;
  if (!g)
    return;
  start_round(g);
}

static void cs16_gt_on_round_think(goldsrc_gametype_t *gt, int delta_ms,
                                   void *userdata) {
  (void)gt;
  (void)delta_ms;
  (void)userdata;
}

static int cs16_gt_check_win(goldsrc_gametype_t *gt, void *userdata,
                             int *out_winner, const char **out_reason) {
  (void)gt;
  Cs16SGame *g = (Cs16SGame *)userdata;
  if (!g)
    return 0;
  if (g->round_ended) {
    *out_winner = (g->score_t > g->gt.t_score) ? 1 : 2;
    *out_reason = g->banner_text;
    return 1;
  }
  return 0;
}

static void cs16_detonate_c4(Cs16SGame *g) {
  if (!g || !g->bomb_planted)
    return;
  float boom_pos[3] = {g->bomb_pos[0], g->bomb_pos[1], g->bomb_pos[2] + 24.0f};
  if (g->imp && g->imp->radius_damage) {
    g->imp->radius_damage(g->eng, boom_pos, 850.0f, 500, 40, -1, -1, 0);
  }
  /* Huge C4 explosion audio and particle FX */
  if (g->imp && g->imp->fx_sound) {
    g->imp->fx_sound(g->eng, "weapons/c4_explode1.wav", boom_pos[0],
                     boom_pos[1], boom_pos[2]);
    g->imp->fx_sound(g->eng, "weapons/explode3.wav", boom_pos[0], boom_pos[1],
                     boom_pos[2]);
  }
  if (g->imp && g->imp->particle_emit) {
    hxSGParticle fx_parts[3];
    memset(fx_parts, 0, sizeof(fx_parts));
    /* Fireball core */
    fx_parts[0].material = "particle/fire";
    fx_parts[0].count = 28;
    fx_parts[0].lifetime = 0.55f;
    fx_parts[0].start_size = 90.0f;
    fx_parts[0].end_size = 280.0f;
    fx_parts[0].speed = 550.0f;
    fx_parts[0].gravity = 20.0f;
    /* Massive smoke plume */
    fx_parts[1].material = "particle/smoke";
    fx_parts[1].count = 32;
    fx_parts[1].lifetime = 2.4f;
    fx_parts[1].start_size = 120.0f;
    fx_parts[1].end_size = 480.0f;
    fx_parts[1].speed = 320.0f;
    fx_parts[1].gravity = -35.0f;
    /* Sparks / shrapnel */
    fx_parts[2].material = "particle/spark";
    fx_parts[2].count = 24;
    fx_parts[2].lifetime = 0.85f;
    fx_parts[2].start_size = 22.0f;
    fx_parts[2].end_size = 4.0f;
    fx_parts[2].speed = 750.0f;
    fx_parts[2].gravity = 360.0f;
    float up[3] = {0.0f, 0.0f, 1.0f};
    g->imp->particle_emit(g->eng, boom_pos, up, fx_parts, 3);
  }
  /* Remove planted bomb model upon detonation */
  if (g->bomb_entity_handle >= 0 && g->imp && g->imp->entity_remove) {
    g->imp->entity_remove(g->eng, g->bomb_entity_handle);
    g->bomb_entity_handle = -1;
  }
  /* Trigger and shatter all func_breakable entities in blast zone */
  if (g->imp && g->imp->entity_find) {
    int b_ids[64];
    int nb =
        g->imp->entity_find(g->eng, "classname", "func_breakable", b_ids, 64);
    for (int b = 0; b < nb; ++b) {
      int ent_id = b_ids[b];
      const char *org_str = (g->imp->entity_key)
                                ? g->imp->entity_key(g->eng, ent_id, "origin")
                                : NULL;
      float b_origin[3] = {0};
      int has_org = 0;
      if (org_str && *org_str &&
          sscanf(org_str, "%f %f %f", &b_origin[0], &b_origin[1],
                 &b_origin[2]) == 3) {
        has_org = 1;
      }
      float dist = 0.0f;
      if (has_org) {
        float dx = b_origin[0] - g->bomb_pos[0];
        float dy = b_origin[1] - g->bomb_pos[1];
        float dz = b_origin[2] - g->bomb_pos[2];
        dist = sqrtf(dx * dx + dy * dy + dz * dz);
      }
      if (!has_org || dist <= 1200.0f) {
        if (g->imp->entity_state) {
          g->imp->entity_state(g->eng, ent_id, 0, 0);
        }
        const char *dmg_str = (g->imp->entity_key)
                                  ? g->imp->entity_key(g->eng, ent_id, "dmg")
                                  : NULL;
        const char *mag_str =
            (g->imp->entity_key)
                ? g->imp->entity_key(g->eng, ent_id, "explodemagnitude")
                : NULL;
        int splash = 0;
        if (dmg_str && *dmg_str)
          splash = atoi(dmg_str);
        if (splash <= 0 && mag_str && *mag_str)
          splash = atoi(mag_str);
        if (splash > 0 && g->imp->radius_damage) {
          float sp_pos[3] = {b_origin[0], b_origin[1], b_origin[2] + 16.0f};
          if (!has_org)
            memcpy(sp_pos, g->bomb_pos, sizeof(sp_pos));
          float sp_radius = (float)splash * 2.5f;
          if (sp_radius < 160.0f)
            sp_radius = 160.0f;
          g->imp->radius_damage(g->eng, sp_pos, sp_radius, splash, splash / 4,
                                -1, ent_id, 0);
        }
      }
    }
  }
}

static void cs16_gt_on_round_end(goldsrc_gametype_t *gt, int winner,
                                 const char *reason, void *userdata) {
  (void)gt;
  Cs16SGame *g = (Cs16SGame *)userdata;
  if (!g)
    return;
  if (!g->round_ended) {
    if (winner == 1 && reason && strstr(reason, "Bombed")) {
      int c4_timer_s = 45;
      if (g->imp && g->imp->cvar_int) {
        int ct = g->imp->cvar_int(g->eng, "mp_c4timer");
        if (ct >= 10 && ct <= 90)
          c4_timer_s = ct;
      }
      int total_bomb_ms = c4_timer_s * 1000;
      int elapsed_bomb = g->server_time_ms - g->bomb_plant_ms;
      if (elapsed_bomb < total_bomb_ms) {
        return; /* Wait for exact server-side bomb timer expiration */
      }
      cs16_detonate_c4(g);
    }
    end_round(g, winner, reason);
  }
}

static void cs16_init(hxServerGame *self, hxSGEngine *eng, hxSGImports *imp,
                      const char *map_name, int restart) {
  (void)restart;
  Cs16SGame *g = (Cs16SGame *)self;
  g->eng = eng;
  g->imp = imp;
  g->bomb_entity_handle = -1;
  snprintf(g->map_name, sizeof(g->map_name), "%s",
           map_name ? map_name : "de_dust2");

  if (g->imp && g->imp->script_player_rules) {
    g->imp->script_player_rules(g->eng, 1);
  }
  if (g->imp && g->imp->cvar_set) {
    int hd_avail = 0;
    if (g->imp->fs_read) {
      unsigned char *buf = NULL;
      unsigned int sz = 0;
      if (g->imp->fs_read(g->eng, "cs16/hd_available", &buf, &sz) && sz > 0) {
        hd_avail = 1;
        if (buf && g->imp->fs_free) g->imp->fs_free(g->eng, buf);
      }
    }
    g->imp->cvar_set(g->eng, "ui_gs_hd_available", hd_avail ? "1" : "0");
  }
  if (g->imp && g->imp->cvar_set) {
    g->imp->cvar_set(g->eng, "ui_menu_session", "ingame");
    g->imp->cvar_set(g->eng, "ui_start_menu", "motd");
    g->imp->cvar_set(g->eng, "ui_voice_axis", "cs16");
    g->imp->cvar_set(g->eng, "ui_voice_allies", "cs16");
    g->imp->cvar_set(g->eng, "ui_voice_teamtext", "1");
    const char *allow_teamchange = g->imp->cvar_string
        ? g->imp->cvar_string(g->eng, "mp_allow_teamchange") : NULL;
    if (!allow_teamchange || !*allow_teamchange)
      g->imp->cvar_set(g->eng, "mp_allow_teamchange", "1");
    const char *flashlight = g->imp->cvar_string
        ? g->imp->cvar_string(g->eng, "mp_flashlight") : NULL;
    if (!flashlight || !*flashlight)
      g->imp->cvar_set(g->eng, "mp_flashlight", "1");
  }

  if (g->imp && g->imp->precache_asset) {
    g->imp->precache_asset(g->eng, HX_PRECACHE_SHADER, "particle/cs16_c4_led");
    g->imp->precache_asset(g->eng, HX_PRECACHE_ANIMATION, "models/v_c4.plant.hxac");
    static const char *models_to_precache[] = {"models/player.obj",
                                               "models/player_t1.obj",
                                               "models/player_t2.obj",
                                               "models/player_t3.obj",
                                               "models/player_t4.obj",
                                               "models/player_t1_bomb.obj",
                                               "models/player_t2_bomb.obj",
                                               "models/player_t3_bomb.obj",
                                               "models/player_t4_bomb.obj",
                                               "models/player_ct.obj",
                                               "models/player_ct1.obj",
                                               "models/player_ct2.obj",
                                               "models/player_ct3.obj",
                                               "models/player_ct4.obj",
                                               "models/player_vip.obj",
                                               "models/hostage.obj",
                                               "models/view_mg.obj",
                                               "models/weapon_mg.obj",
                                               "models/view_sg.obj",
                                               "models/weapon_sg.obj",
                                               "models/v_knife.obj",
                                               "models/p_knife.obj",
                                               "models/v_glock.obj",
                                               "models/p_glock.obj",
                                               "models/v_usp.obj",
                                               "models/p_usp.obj",
                                               "models/v_deagle.obj",
                                               "models/p_deagle.obj",
                                               "models/v_p228.obj",
                                               "models/p_p228.obj",
                                               "models/v_fiveseven.obj",
                                               "models/p_fiveseven.obj",
                                               "models/v_m3.obj",
                                               "models/p_m3.obj",
                                               "models/v_xm1014.obj",
                                               "models/p_xm1014.obj",
                                               "models/v_mp5.obj",
                                               "models/p_mp5.obj",
                                               "models/v_p90.obj",
                                               "models/p_p90.obj",
                                               "models/v_galil.obj",
                                               "models/p_galil.obj",
                                               "models/v_famas.obj",
                                               "models/p_famas.obj",
                                               "models/v_ak47.obj",
                                               "models/p_ak47.obj",
                                               "models/v_m4a1.obj",
                                               "models/p_m4a1.obj",
                                               "models/v_scout.obj",
                                               "models/p_scout.obj",
                                               "models/v_awp.obj",
                                               "models/p_awp.obj",
                                               "models/v_g3sg1.obj",
                                               "models/p_g3sg1.obj",
                                               "models/w_g3sg1.obj",
                                               "models/v_sg550.obj",
                                               "models/p_sg550.obj",
                                               "models/w_sg550.obj",
                                               "models/v_hegrenade.obj",
                                               "models/p_hegrenade.obj",
                                               "models/w_hegrenade.obj",
                                               "models/w_flashbang.obj",
                                               "models/w_smokegrenade.obj",
                                               "models/w_thighpack.obj",
                                               "models/w_knife.obj",
                                               "models/w_glock18.obj",
                                               "models/w_usp.obj",
                                               "models/w_deagle.obj",
                                               "models/w_p228.obj",
                                               "models/w_fiveseven.obj",
                                               "models/w_elite.obj",
                                               "models/w_m3.obj",
                                               "models/w_xm1014.obj",
                                               "models/w_tmp.obj",
                                               "models/w_mac10.obj",
                                               "models/w_ump45.obj",
                                               "models/w_p90.obj",
                                               "models/w_galil.obj",
                                               "models/w_famas.obj",
                                               "models/w_ak47.obj",
                                               "models/w_m4a1.obj",
                                               "models/w_mp5.obj",
                                               "models/w_sg552.obj",
                                               "models/w_aug.obj",
                                               "models/w_scout.obj",
                                               "models/w_awp.obj",
                                               "models/w_m249.obj",
                                               "models/v_c4.obj",
                                               "models/p_c4.obj",
                                               "models/w_c4.obj"};
    for (size_t i = 0;
         i < sizeof(models_to_precache) / sizeof(models_to_precache[0]); ++i) {
      g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, models_to_precache[i]);
    }

    static const char *anims_to_precache[] = {
        "cs16/animations/idle.hxac",
        "cs16/animations/walk.hxac",
        "cs16/animations/run.hxac",
        "cs16/animations/crouch_idle.hxac",
        "cs16/animations/crouch_walk.hxac",
        "cs16/animations/jump.hxac",
        "cs16/animations/aim_rifle.hxac",
        "cs16/animations/shoot_rifle.hxac",
        "cs16/animations/reload_rifle.hxac",
        "cs16/animations/aim_pistol.hxac",
        "cs16/animations/shoot_pistol.hxac",
        "cs16/animations/reload_pistol.hxac",
        "cs16/animations/aim_knife.hxac",
        "cs16/animations/shoot_knife.hxac",
        "cs16/animations/crouch_plant.hxac",
        "cs16/animations/death.hxac"};
    for (size_t i = 0;
         i < sizeof(anims_to_precache) / sizeof(anims_to_precache[0]); ++i) {
      g->imp->precache_asset(g->eng, HX_PRECACHE_ANIMATION,
                             anims_to_precache[i]);
    }

    static const char *sounds_to_precache[] = {
        "player/pl_step1.wav", "player/pl_step2.wav",
        "player/pl_step3.wav", "player/pl_step4.wav",
        "radio/ct_fireinhole.wav", "weapons/scout_fire-1.wav",
        "weapons/m249_boxout.wav",
        "weapons/c4_click.wav", "weapons/c4_plant.wav",
        "weapons/c4_beep1.wav", "weapons/c4_beep2.wav",
        "weapons/c4_beep3.wav", "weapons/c4_beep4.wav",
        "weapons/c4_beep5.wav", "weapons/c4_explode1.wav",
        "weapons/g3sg1-1.wav", "weapons/g3sg1_clipout.wav",
        "weapons/sg550-1.wav", "weapons/sg550_clipout.wav",
        "weapons/explode3.wav", "weapons/explode4.wav",
        "weapons/explode5.wav"};
    for (size_t i = 0;
         i < sizeof(sounds_to_precache) / sizeof(sounds_to_precache[0]); ++i) {
      g->imp->precache_asset(g->eng, HX_PRECACHE_SOUND, sounds_to_precache[i]);
    }
  }

  if (strncmp(g->map_name, "de_", 3) == 0)
    g->mode = MODE_DE;
  else if (strncmp(g->map_name, "cs_", 3) == 0)
    g->mode = MODE_CS;
  else if (strncmp(g->map_name, "as_", 3) == 0)
    g->mode = MODE_AS;
  else if (strncmp(g->map_name, "es_", 3) == 0)
    g->mode = MODE_ES;
  else
    g->mode = MODE_DE;

  g->score_t = 0;
  g->score_ct = 0;
  g->round_number = 0;
  g->num_bots = 0;
  g->bot_quota = 9;
  if (g->imp && g->imp->cvar_int) {
    int q = g->imp->cvar_int(g->eng, "bot_quota");
    if (q >= 0)
      g->bot_quota = q;
  }
  cs16_update_ambient(g);

  query_map_spawns(g);
  query_objectives_from_bsp(g);
  cs16_armoury_load(g);

  if (restart) {
    g->round_number = 0;
    g->gt.round_number = 0;
    g->score_t = 0;
    g->score_ct = 0;
    cleanup_round_entities(g);
  }

  const char *gt_str = (g->mode == MODE_DE)   ? "de"
                       : (g->mode == MODE_CS) ? "cs"
                       : (g->mode == MODE_AS) ? "as"
                       : (g->mode == MODE_ES) ? "es"
                                              : "tdm";
  zbot_init(&g->zbot, g->eng, g->imp, g, cs16_bot_client_cmd, g->map_name,
            gt_str, "counterterrorist", "terrorist");
  g->zbot.attacking_team = 1;
  g->zbot.external_objectives = 1;

  while (g->bot_quota > 0 && g->num_bots < g->bot_quota &&
         g->num_bots < MAX_BOTS) {
    if (!add_bot(g, 0))
      break;
  }

  goldsrc_gametype_ops_t gt_ops = {cs16_gt_check_start, cs16_gt_on_round_start,
                                   cs16_gt_on_round_think, cs16_gt_check_win,
                                   cs16_gt_on_round_end};
  goldsrc_gametype_init(&g->gt, &gt_ops, g);

  int freezetime_ms = 3000;
  if (g->imp && g->imp->cvar_int) {
    int ft = g->imp->cvar_int(g->eng, "mp_freezetime");
    if (ft >= 0 && ft <= 15)
      freezetime_ms = ft * 1000;
  }
  int round_limit_ms = 105000;
  if (g->imp && g->imp->cvar_float) {
    float rt = g->imp->cvar_float(g->eng, "mp_roundtime");
    if (rt >= 1.0f && rt <= 9.0f)
      round_limit_ms = (int)(rt * 60000.0f);
  }
  int c4_timer_s = 45;
  if (g->imp && g->imp->cvar_int) {
    int ct = g->imp->cvar_int(g->eng, "mp_c4timer");
    if (ct >= 10 && ct <= 90)
      c4_timer_s = ct;
  }
  goldsrc_gametype_set_timers(&g->gt, freezetime_ms, round_limit_ms, 5000,
                              c4_timer_s * 1000);

  start_round(g);
  if (!cs16_gt_check_start(&g->gt, g)) {
    g->gt.state = GS_ROUND_WAITING;
    g->round_phase = ROUND_FREEZE;
    g->round_number = 0;
    g->gt.round_number = 0;
    snprintf(g->banner_text, sizeof(g->banner_text), "Waiting for players...");
  }
}

static void cs16_shutdown(hxServerGame *self, int restart) {
  (void)restart;
  Cs16SGame *g = (Cs16SGame *)self;
  cleanup_round_entities(g);
  if (g->zbot.initialized)
    zbot_shutdown(&g->zbot);
}

static int cs16_match_finished(Cs16SGame *g) {
  if (g->round_phase != ROUND_OVER || g->server_time_ms < g->round_over_end_ms ||
      !g->imp || !g->imp->request_map || !g->imp->cvar_int) return 0;
  const int rounds = g->imp->cvar_int(g->eng, "mp_maxrounds");
  const int wins = g->imp->cvar_int(g->eng, "mp_winlimit");
  const float minutes = g->imp->cvar_float ? g->imp->cvar_float(g->eng, "mp_timelimit") : 0.f;
  if (!goldsrc_match_limit_reached(g->round_number, g->score_t, g->score_ct,
                                   g->server_time_ms - g->match_start_ms,
                                   rounds, wins, minutes)) return 0;
  const char *path = g->imp->cvar_string ? g->imp->cvar_string(g->eng, "mapcyclefile") : NULL;
  unsigned char *data = NULL;
  unsigned size = 0;
  char current[64], next[64] = {0};
  if (g->imp->fs_read && g->imp->fs_free &&
      g->imp->fs_read(g->eng, path && *path ? path : "mapcycle.txt", &data, &size)) {
    const int count = goldsrc_mapcycle_count(data, size, 1, next, sizeof(next));
    for (int i = 1; i <= count; ++i) {
      goldsrc_mapcycle_count(data, size, (unsigned)i, current, sizeof(current));
      if (cs_strcasecmp(g->map_name, current) != 0) continue;
      goldsrc_mapcycle_count(data, size, (unsigned)(i % count + 1), next, sizeof(next));
      break;
    }
    g->imp->fs_free(g->eng, data);
  }
  return g->imp->request_map(g->eng, *next ? next : NULL);
}

static void cs16_run_frame(hxServerGame *self, int server_time_ms) {
  Cs16SGame *g = (Cs16SGame *)self;
  int delta_ms = (g->last_server_time_ms > 0)
                     ? (server_time_ms - g->last_server_time_ms)
                     : 0;
  if (delta_ms < 0)
    delta_ms = 0;
  if (delta_ms > 100)
    delta_ms = 100;
  g->last_server_time_ms = server_time_ms;
  g->server_time_ms = server_time_ms;

  if (delta_ms && g->imp && g->imp->bot_state && g->imp->fx_sound) {
    for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
      CsClient *cl = &g->clients[cid];
      hxSGBotState st = {0};
      if (!cl->active || cl->is_dead || cl->team <= 0 ||
          !g->imp->bot_state(g->eng, cid, &st) || st.health <= 0 ||
          !st.grounded || st.ducked || st.locked || st.on_ladder) {
        cl->stride = 0;
        continue;
      }
      float speed = hypotf(st.velocity[0], st.velocity[1]);
      if (speed < 140.f) {
        cl->stride = 0;
        continue;
      }
      cl->stride += speed * delta_ms * .001f;
      if (cl->stride >= 75.f) {
        static const char *const steps[] = {"player/pl_step1.wav", "player/pl_step3.wav",
                                           "player/pl_step2.wav", "player/pl_step4.wav"};
        cl->stride = fmodf(cl->stride, 75.f);
        g->imp->fx_sound(g->eng, steps[cl->footstep++ % 4],
                         st.origin[0], st.origin[1], st.origin[2]);
        if (g->zbot.hxbot)
          zbot_hear_sound(&g->zbot, cid, st.origin, 700.f);
      }
    }
  }

  const int flash_allowed = !g->imp || !g->imp->cvar_int ||
      g->imp->cvar_int(g->eng, "mp_flashlight") != 0;
  for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
    CsClient *cl = &g->clients[cid];
    if (!cl->active || cl->is_bot)
      continue;
    if (!flash_allowed || cl->is_dead || cl->team <= 0)
      cl->flashlight_on = 0;
    if (cl->flashlight_on) {
      cl->flashlight_charge_ms -= delta_ms;
      if (cl->flashlight_charge_ms <= 0) {
        cl->flashlight_on = 0;
        cl->flashlight_charge_ms = 0;
      }
    } else if (cl->flashlight_charge_ms < CS_FLASH_CHARGE_MS) {
      cl->flashlight_charge_ms += delta_ms * 2;
      if (cl->flashlight_charge_ms > CS_FLASH_CHARGE_MS)
        cl->flashlight_charge_ms = CS_FLASH_CHARGE_MS;
    }
  }

  if (cs16_match_finished(g)) return;

  /* CS owns restart timing in server milliseconds. Do not also advance the
   * shared round-over timer, which would call start_round a second time. */
  if (g->round_phase != ROUND_OVER)
    goldsrc_gametype_think(&g->gt, delta_ms);

  /* Keep filling the roster while the match is waiting for players. */
  if (g->imp && g->imp->cvar_int) {
    int en = g->imp->cvar_int(g->eng, "bot_enable");
    int q = g->imp->cvar_int(g->eng, "bot_quota");
    if (en == 0)
      q = 0;
    if (q >= 0 && q != g->bot_quota) {
      g->bot_quota = q;
      if (q == 0)
        kick_all_bots(g);
    }
  }
  if (g->bot_quota > 0 && g->num_bots < g->bot_quota &&
      g->num_bots < MAX_BOTS) {
    add_bot(g, 0);
  }

  if (g->gt.state == GS_ROUND_WAITING && !g->bomb_planted) {
    g->round_phase = ROUND_FREEZE;
    g->round_start_ms = server_time_ms;
    g->freeze_end_ms = server_time_ms + g->gt.freeze_time_ms;
    snprintf(g->banner_text, sizeof(g->banner_text), "Waiting for players...");
    g->banner_until_ms = server_time_ms + 1000;
    update_hud(g);
    return;
  }

  /* Check buymenu auto-close when leaving buyzone or buytime expires */
  for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
    if (!g->clients[cid].was_can_buy || client_in_buyzone(g, cid))
      continue;
    close_buy_menus(g, cid);
    g->clients[cid].was_can_buy = 0;
  }

  cs16_armoury_touch(g);

  /* Check dropped items (weapons, defuser kits) pickup by nearby players */
  for (int it = 0; it < MAX_DROPPED_ITEMS; ++it) {
    CsDroppedItem *item = &g->dropped_items[it];
    if (!item->active)
      continue;

    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!g->clients[i].active || g->clients[i].team <= 0)
        continue;
      if (i == item->dropper_client && server_time_ms - item->dropped_ms < 1000)
        continue;

      hxSGBotState st;
      if (!g->imp || !g->imp->bot_state || !g->imp->bot_state(g->eng, i, &st) ||
          st.health <= 0)
        continue;

      float dz = fabsf(st.origin[2] - item->origin[2]);
      if (dist2d(st.origin, item->origin) <= 48.0f && dz <= 64.0f) {
        if (item->slot == -1) {
          /* Defuser kit pickup: CT only, if not carrying one */
          if (g->clients[i].team == 2 && !g->clients[i].has_defuser) {
            g->clients[i].has_defuser = 1;
            if (item->entity >= 0 && g->imp && g->imp->entity_remove) {
              g->imp->entity_remove(g->eng, item->entity);
            }
            item->active = 0;
            if (i == 0 && g->imp && g->imp->print) {
              g->imp->print(g->eng, "[CS16] You picked up a Defusal Kit\n");
            }
            break;
          }
        } else if (item->slot == -2) {
          if (!g->clients[i].has_shield && !g->clients[i].primary_weap[0] &&
              cs16_set_shield(g, i, 1)) {
            if (item->entity >= 0 && g->imp->entity_remove) g->imp->entity_remove(g->eng, item->entity);
            item->active = 0;
            break;
          }
        } else if (item->slot == 0) {
          if (g->clients[i].has_shield) continue;
          /* Primary weapon pickup */
          if (g->imp && g->imp->player_weapon) {
            if (g->clients[i].primary_weap[0]) {
              /* If already holding a different primary, drop it first */
              if (strcmp(g->clients[i].primary_weap, item->weapon_name) == 0)
                continue;
              cs16_spawn_dropped_item(
                  g, 0, g->clients[i].primary_weap, g->clients[i].primary_clip,
                  g->clients[i].primary_stock, st.origin, i);
              g->imp->player_weapon(g->eng, i, HX_WEAPON_TAKE, 0,
                                    g->clients[i].primary_weap, 0);
            }
            snprintf(g->clients[i].primary_weap,
                     sizeof(g->clients[i].primary_weap), "%s",
                     item->weapon_name);
            cs16_give_weapon(g, i, 0, item->weapon_name, 0);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SET_CLIP, 0,
                                  item->weapon_name, item->clip);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SET_STOCK, 0,
                                  item->weapon_name, item->stock);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SWITCH, 0,
                                  item->weapon_name, 0);
            g->clients[i].primary_clip = item->clip;
            g->clients[i].primary_stock = item->stock;
            if (item->entity >= 0 && g->imp && g->imp->entity_remove) {
              g->imp->entity_remove(g->eng, item->entity);
            }
            item->active = 0;
            if (g->imp && g->imp->fx_sound)
              g->imp->fx_sound(g->eng, "items/gunpickup2", st.origin[0],
                               st.origin[1], st.origin[2]);
            break;
          }
        } else if (item->slot == 1) {
          /* Secondary weapon pickup */
          if (g->clients[i].has_shield && !cs16_shield_sidearm(item->weapon_name)) continue;
          if (g->imp && g->imp->player_weapon) {
            if (g->clients[i].secondary_weap[0]) {
              /* If already holding a different secondary, drop it first */
              if (strcmp(g->clients[i].secondary_weap, item->weapon_name) == 0)
                continue;
              cs16_spawn_dropped_item(g, 1, g->clients[i].secondary_weap,
                                      g->clients[i].secondary_clip,
                                      g->clients[i].secondary_stock, st.origin,
                                      i);
              g->imp->player_weapon(g->eng, i, HX_WEAPON_TAKE, 1,
                                    g->clients[i].secondary_weap, 0);
            }
            snprintf(g->clients[i].secondary_weap,
                     sizeof(g->clients[i].secondary_weap), "%s",
                     item->weapon_name);
            cs16_give_weapon(g, i, 1, item->weapon_name, 0);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SET_CLIP, 1,
                                  item->weapon_name, item->clip);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SET_STOCK, 1,
                                  item->weapon_name, item->stock);
            g->imp->player_weapon(g->eng, i, HX_WEAPON_SWITCH, 1,
                                  item->weapon_name, 0);
            g->clients[i].secondary_clip = item->clip;
            g->clients[i].secondary_stock = item->stock;
            if (g->clients[i].has_shield) cs16_set_shield(g, i, 1);
            if (item->entity >= 0 && g->imp && g->imp->entity_remove) {
              g->imp->entity_remove(g->eng, item->entity);
            }
            item->active = 0;
            if (g->imp && g->imp->fx_sound)
              g->imp->fx_sound(g->eng, "items/gunpickup2", st.origin[0],
                               st.origin[1], st.origin[2]);
            break;
          }
        } else if (item->slot == 3) {
          /* Grenade pickup: only if under max for that specific grenade type */
          int total_nades = g->clients[i].flashbang_count +
                            g->clients[i].hegrenade_count +
                            g->clients[i].smokegrenade_count;
          int picked = 0;
          if (total_nades < 3) {
            if (strcmp(item->weapon_name, "flashbang") == 0 &&
                g->clients[i].flashbang_count < 2) {
              g->clients[i].flashbang_count++;
              picked = 1;
            } else if (strcmp(item->weapon_name, "hegrenade") == 0 &&
                       g->clients[i].hegrenade_count < 1) {
              g->clients[i].hegrenade_count = 1;
              picked = 1;
            } else if (strcmp(item->weapon_name, "smokegrenade") == 0 &&
                       g->clients[i].smokegrenade_count < 1) {
              g->clients[i].smokegrenade_count = 1;
              picked = 1;
            }
          }
          if (picked) {
            cs16_equip_best_grenade(g, i);
            if (item->entity >= 0 && g->imp && g->imp->entity_remove) {
              g->imp->entity_remove(g->eng, item->entity);
            }
            item->active = 0;
            if (g->imp && g->imp->fx_sound)
              g->imp->fx_sound(g->eng, "items/gunpickup2", st.origin[0],
                               st.origin[1], st.origin[2]);
            break;
          }
        }
      }
    }
  }

  /* Check dropped C4 pickup by alive Terrorists */
  if (g->bomb_dropped && !g->bomb_planted) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!g->clients[i].active || g->clients[i].team != 1)
        continue;
      if (g->bomb_dropped_on_death &&
          server_time_ms - g->bomb_dropped_ms < 2000)
        continue;
      hxSGBotState st;
      if (!g->imp || !g->imp->bot_state || !g->imp->bot_state(g->eng, i, &st) ||
          st.health <= 0)
        continue;
      float dz = fabsf(st.origin[2] - g->bomb_dropped_pos[2]);
      if (dist2d(st.origin, g->bomb_dropped_pos) <= 60.0f && dz <= 64.0f) {
        g->bomb_dropped = 0;
        if (g->bomb_dropped_entity >= 0 && g->imp && g->imp->entity_remove) {
          g->imp->entity_remove(g->eng, g->bomb_dropped_entity);
          g->bomb_dropped_entity = -1;
        }
        if (g->imp && g->imp->objective_update) {
          g->imp->objective_update(g->eng, 0, NULL);
        }
        g->clients[i].has_bomb = 1;
        g->bomb_carrier_client = i;
        apply_player_model(g, i);
        cs16_give_weapon(g, i, 4, "c4", 1);
        g->imp->player_weapon(g->eng, i, HX_WEAPON_MAX_AMMO, 4, "c4", 1);
        break;
      }
    }
  }

  /* Check grenade throw (slot 3 clip drops to 0 or consumed) -> auto switch to
   * next owned */
  if (g->imp && g->imp->player_weapon && g->imp->player_weapon_name) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (!g->clients[i].active || g->clients[i].team <= 0)
        continue;
      const char *w3 = cs_short_weapon(g->imp->player_weapon_name(g->eng, i, 3));
      if (*w3 && strcmp(w3, "none") != 0 && strcmp(w3, "c4") != 0) {
        int c3 =
            g->imp->player_weapon(g->eng, i, HX_WEAPON_GET_CLIP, 3, NULL, 0);
        if (c3 <= 0) {
          /* A grenade was thrown */
          if (strcmp(w3, "flashbang") == 0 && g->clients[i].flashbang_count > 0)
            g->clients[i].flashbang_count--;
          else if (strcmp(w3, "hegrenade") == 0 &&
                   g->clients[i].hegrenade_count > 0)
            g->clients[i].hegrenade_count--;
          else if (strcmp(w3, "smokegrenade") == 0 &&
                   g->clients[i].smokegrenade_count > 0)
            g->clients[i].smokegrenade_count--;
          if (g->imp && g->imp->fx_sound) {
            hxSGBotState pst;
            if (g->imp->bot_state && g->imp->bot_state(g->eng, i, &pst)) {
              g->imp->fx_sound(g->eng, "radio/ct_fireinhole.wav", pst.origin[0],
                               pst.origin[1], pst.origin[2]);
            }
          }
          cs16_equip_best_grenade(g, i);
        }
      } else if ((!*w3 || strcmp(w3, "none") == 0) &&
                 g->clients[i].last_grenade[0]) {
        /* Grenade was thrown and engine cleared slot 3 */
        if (strcmp(g->clients[i].last_grenade, "flashbang") == 0 &&
            g->clients[i].flashbang_count > 0)
          g->clients[i].flashbang_count--;
        else if (strcmp(g->clients[i].last_grenade, "hegrenade") == 0 &&
                 g->clients[i].hegrenade_count > 0)
          g->clients[i].hegrenade_count--;
        else if (strcmp(g->clients[i].last_grenade, "smokegrenade") == 0 &&
                 g->clients[i].smokegrenade_count > 0)
          g->clients[i].smokegrenade_count--;
        if (g->imp && g->imp->fx_sound) {
          hxSGBotState pst;
          if (g->imp->bot_state && g->imp->bot_state(g->eng, i, &pst)) {
            g->imp->fx_sound(g->eng, "radio/ct_fireinhole.wav", pst.origin[0],
                             pst.origin[1], pst.origin[2]);
          }
        }
        cs16_equip_best_grenade(g, i);
      }
    }
  }

  /* Check health to trigger death handling */
  for (int i = 0; i < MAX_CLIENTS; ++i) {
    if (g->clients[i].active && g->clients[i].team > 0) {
      hxSGBotState st;
      if (g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, i, &st)) {
        if (st.health <= 0 && !g->clients[i].is_dead) {
          g->clients[i].is_dead = 1;
          g->clients[i].has_nvg = 0;
          g->clients[i].nvg_on = 0;
          g->clients[i].flashlight_on = 0;
          hxSGDamage dmg;
          memset(&dmg, 0, sizeof(dmg));
          dmg.victim = i;
          dmg.attacker = -1;
          dmg.amount = 100;
          cs16_player_killed_detail(self, &dmg);
        } else if (st.health > 0) {
          g->clients[i].is_dead = 0;
        }
      }
    }
  }

  /* 0. If round started at server_time_ms == 0, sync round timers on first real
   * frame */
  if (g->round_start_ms == 0 && server_time_ms > 0 &&
      g->round_phase == ROUND_FREEZE) {
    int freezetime_s = 3;
    if (g->imp && g->imp->cvar_int) {
      int ft = g->imp->cvar_int(g->eng, "mp_freezetime");
      if (ft >= 0 && ft <= 15)
        freezetime_s = ft;
    }
    g->round_start_ms = server_time_ms;
    g->freeze_end_ms = server_time_ms + freezetime_s * 1000;
  }

  /* 1. Freeze time transition -> Active round */
  if (g->round_phase == ROUND_FREEZE && server_time_ms >= g->freeze_end_ms) {
    g->round_phase = ROUND_ACTIVE;
    if (g->imp && g->imp->player_script_control) {
      for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (g->clients[i].active)
          g->imp->player_script_control(g->eng, i, 0, 0);
      }
    }
    snprintf(g->banner_text, sizeof(g->banner_text), "GO! GO! GO!");
    g->banner_until_ms = server_time_ms + 1500;
    if (g->imp && g->imp->fx_sound) {
      static const char *const go_sounds[] = {
          "radio/com_go.wav", "radio/letsgo.wav",
          "radio/locknload.wav", "radio/moveout.wav"};
      const char *snd = go_sounds[g->round_number % 4];
      for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!g->clients[i].active || g->clients[i].is_bot) continue;
        hxSGBotState st;
        if (g->imp->bot_state && g->imp->bot_state(g->eng, i, &st))
          g->imp->fx_sound(g->eng, snd, st.origin[0], st.origin[1], st.origin[2]);
        else
          g->imp->fx_sound(g->eng, snd, 0, 0, 0);
      }
    }
  }

  /* 2. Round over transition -> Next round */
  if (g->round_phase == ROUND_OVER && server_time_ms >= g->round_over_end_ms) {
    const int ready = cs16_gt_check_start(&g->gt, g);
    if (!ready) g->round_phase = ROUND_FREEZE;
    goldsrc_gametype_set_state(&g->gt, ready ? GS_ROUND_FREEZE : GS_ROUND_WAITING);
    return;
  }

  /* 3. C4 Bomb countdown & explosion */
  if (g->mode == MODE_DE && g->bomb_planted && !g->round_ended) {
    int c4_timer_s = 45;
    if (g->imp && g->imp->cvar_int) {
      int ct = g->imp->cvar_int(g->eng, "mp_c4timer");
      if (ct >= 10 && ct <= 90)
        c4_timer_s = ct;
    }
    int total_bomb_ms = c4_timer_s * 1000;
    int elapsed_bomb = server_time_ms - g->bomb_plant_ms;
    int remain_ms = total_bomb_ms - elapsed_bomb;
    if (remain_ms < 0)
      remain_ms = 0;

    /* Progressive beep interval curve:
     * > 30s: 1500ms
     * > 20s: 1000ms
     * > 10s: 650ms
     * > 5s:  380ms
     * > 2.5s: 220ms
     * <= 2.5s: 110ms
     */
    int beep_interval;
    const char *beep_sound;
    if (remain_ms > 30000) {
      beep_interval = 1500;
      beep_sound = "weapons/c4_beep1.wav";
    } else if (remain_ms > 20000) {
      beep_interval = 1000;
      beep_sound = "weapons/c4_beep1.wav";
    } else if (remain_ms > 10000) {
      beep_interval = 650;
      beep_sound = "weapons/c4_beep2.wav";
    } else if (remain_ms > 5000) {
      beep_interval = 380;
      beep_sound = "weapons/c4_beep3.wav";
    } else if (remain_ms > 2500) {
      beep_interval = 220;
      beep_sound = "weapons/c4_beep4.wav";
    } else {
      beep_interval = 110;
      beep_sound = "weapons/c4_beep5.wav";
    }

    if (server_time_ms - g->last_beep_ms >= beep_interval) {
      g->last_beep_ms = server_time_ms;
      if (g->imp && g->imp->fx_sound) {
        g->imp->fx_sound(g->eng, beep_sound, g->bomb_pos[0], g->bomb_pos[1],
                         g->bomb_pos[2]);
      }
    }
    if (server_time_ms >= g->next_bomb_blink_ms && elapsed_bomb < total_bomb_ms) {
      g->next_bomb_blink_ms = server_time_ms + 2000;
      if (g->bomb_entity_handle >= 0 && g->imp && g->imp->particle_emit) {
        const hxSGParticle led = {"particle/cs16_c4_led", 1, 0.1f, 9.6f, 9.6f, 0, 0};
        const float up[3] = {0, 0, 1};
        g->imp->particle_emit(g->eng, g->bomb_led_pos, up, &led, 1);
      }
    }
    if (elapsed_bomb >= total_bomb_ms) {
      cs16_detonate_c4(g);
      end_round(g, 1, "Target Bombed! Terrorists Win!");
    }
  }

  /* 4. Round timer expiration */
  int round_limit_ms = 120000;
  if (g->imp && g->imp->cvar_float) {
    float rt = g->imp->cvar_float(g->eng, "mp_roundtime");
    if (rt >= 1.0f && rt <= 9.0f)
      round_limit_ms = (int)(rt * 60000.0f);
  }
  if (g->round_phase == ROUND_ACTIVE &&
      (server_time_ms - g->freeze_end_ms) >= round_limit_ms &&
      !g->bomb_planted && !g->round_ended) {
    if (g->mode == MODE_DE)
      end_round(g, 2, "Target Saved! Counter-Terrorists Win!");
    else if (g->mode == MODE_CS)
      end_round(g, 1, "Hostages Not Rescued! Terrorists Win!");
    else if (g->mode == MODE_AS)
      end_round(g, 1, "VIP Did Not Escape! Terrorists Win!");
    else
      end_round(g, 0, "Round Draw!");
  }

  /* 5. VIP death check in AS mode */
  if (g->mode == MODE_AS && g->vip_client >= 0 && !g->round_ended &&
      g->round_phase == ROUND_ACTIVE) {
    hxSGBotState vst;
    if (g->imp->bot_state && g->imp->bot_state(g->eng, g->vip_client, &vst) &&
        vst.health <= 0) {
      end_round(g, 1, "The VIP has been assassinated! Terrorists Win!");
    }
  }

  /* Human objective interactions are evaluated for each connected player. */
  for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
    if (!g->clients[cid].active || g->clients[cid].is_bot || g->clients[cid].team <= 0)
      continue;
    hxSGBotState pst;
    if (g->round_phase == ROUND_ACTIVE && !g->round_ended &&
        g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, cid, &pst) &&
        pst.health > 0) {
      /* Determine if player is holding plant or defuse action */
      int btn = g->clients[cid].last_buttons;
      const char *held_wep = (g->imp && g->imp->player_weapon_name)
                                 ? g->imp->player_weapon_name(g->eng, cid, -1)
                                 : "";
      int holding_c4 = strcmp(cs_short_weapon(held_wep), "c4") == 0;
      int plant_held =
          (btn & 1) && holding_c4; /* In CS 1.6: ONLY Attack button (left-click)
                                      while holding C4 plants! */
      int defuse_held =
          (btn & 8) || (btn & 1); /* CT defuses with USE ('E') or Attack */

      /* DE mode: Bomb planting at bombsite */
      if (g->mode == MODE_DE && g->clients[cid].has_bomb && !g->bomb_planted &&
          g->clients[cid].team == 1) {
        int near_site = 0;
        for (int s = 0; s < g->num_bomb_sites; ++s) {
          if (point_near_objective(pst.origin, &g->bomb_sites[s], 180.0f)) {
            near_site = 1;
            break;
          }
        }
        if (near_site && plant_held && pst.grounded) {
          if (!g->clients[cid].plant_ms && g->imp->player_script_control)
            g->clients[cid].plant_locked =
                g->imp->player_script_control(g->eng, cid, 2, -1);
          int old_click = g->clients[cid].plant_ms / 450;
          g->clients[cid].plant_ms += delta_ms;
          g->clients[cid].plant_ticks = (g->clients[cid].plant_ms * 45) / 3500;
          int new_click = g->clients[cid].plant_ms / 450;
          if (new_click > old_click && g->clients[cid].plant_ms < 3500) {
            if (g->imp && g->imp->fx_sound) {
              g->imp->fx_sound(g->eng, "weapons/c4_click.wav", pst.origin[0],
                               pst.origin[1], pst.origin[2]);
            }
          }
          if (g->clients[cid].plant_ms >= 3500) {
            plant_bomb_at(g, cid, pst.origin);
          }
        } else {
          stop_planting(g, cid);
        }
        continue;
      }
      /* DE mode: Bomb defusal by CT */
      else if (g->mode == MODE_DE && g->bomb_planted &&
               g->clients[cid].team == 2) {
        if (dist3(pst.origin, g->bomb_pos) < 115.0f && defuse_held) {
          g->clients[cid].defuse_ms += delta_ms;
          int needed_ms = g->clients[cid].has_defuser ? 5000 : 10000;
          int needed_ticks = g->clients[cid].has_defuser ? 45 : 90;
          g->clients[cid].defuse_ticks =
              (g->clients[cid].defuse_ms * needed_ticks) / needed_ms;
          if (g->clients[cid].defuse_ms >= needed_ms) {
            g->clients[cid].defuse_ms = 0;
            g->clients[cid].defuse_ticks = 0;
            end_round(g, 2,
                      "The bomb has been defused! Counter-Terrorists Win!");
          }
        } else {
          g->clients[cid].defuse_ms = 0;
          g->clients[cid].defuse_ticks = 0;
        }
      }
      /* AS mode: VIP escape */
      else if (g->mode == MODE_AS && g->clients[cid].is_vip) {
        for (int v = 0; v < g->num_vip_zones; ++v) {
          if (point_near_objective(pst.origin, &g->vip_zones[v], 160.0f)) {
            end_round(g, 2, "The VIP has escaped! Counter-Terrorists Win!");
            break;
          }
        }
      }

    }
    if (g->clients[cid].plant_locked)
      stop_planting(g, cid);
  }

  if (g->mode == MODE_ES && g->round_phase == ROUND_ACTIVE && !g->round_ended &&
      g->imp && g->imp->bot_state && g->imp->player_state) {
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      CsClient *cl = &g->clients[i];
      hxSGBotState st;
      if (!cl->active || cl->team != 1 || !cl->escape_eligible || cl->escaped ||
          !g->imp->bot_state(g->eng, i, &st) || st.health <= 0) continue;
      for (int j = 0; j < g->num_escape_zones; ++j) {
        if (!point_near_objective(st.origin, &g->escape_zones[j], 48.f)) continue;
        hxSGPlayerState state = {0};
        state.mask = HX_PLAYER_STATE | HX_PLAYER_SPECTATE;
        state.spectator = -1;
        if (!g->imp->player_state(g->eng, i, &state, NULL)) break;
        cl->escaped = 1;
        if (++g->escaped_count >= (g->escape_roster + 1) / 2)
          end_round(g, 1, "Terrorists escaped!");
        break;
      }
    }
  }
  update_hostages_and_objectives(g, (float)delta_ms * 0.001f);
  check_team_elimination(g);
  const int bot_delta_ms = server_time_ms - g->last_bot_tick_ms;
  if (g->zbot.initialized && g->round_phase == ROUND_ACTIVE && bot_delta_ms >= 50) {
    g->last_bot_tick_ms = server_time_ms;
    cs16_bot_objectives(g, bot_delta_ms > 100 ? 100 : bot_delta_ms);
    zbot_set_bomb_state(&g->zbot, g->bomb_planted, g->bomb_pos);
    if (!g->round_ended)
      zbot_run_cs16_frame(&g->zbot, server_time_ms, delta_ms, 1);
  } else if (g->zbot.initialized && g->round_phase == ROUND_ACTIVE && !g->round_ended) {
    zbot_run_cs16_frame(&g->zbot, server_time_ms, delta_ms, 0);
  }
  update_player_animations(g);
  update_hud(g);
}

static void cs16_client_think(hxServerGame *self, int client_num, int cmd_msec,
                              int forward, int right, int up, int angle_pitch,
                              int angle_yaw, int angle_roll, int buttons,
                              int weapon) {
  (void)cmd_msec;
  (void)forward;
  (void)right;
  (void)up;
  (void)angle_pitch;
  (void)angle_yaw;
  (void)angle_roll;
  (void)weapon;
  Cs16SGame *g = (Cs16SGame *)self;
  if (!g || client_num < 0 || client_num >= MAX_CLIENTS)
    return;
  const int prev_buttons = g->clients[client_num].last_buttons;
  g->clients[client_num].last_buttons = buttons;
  const int pressed_buttons = buttons & ~prev_buttons;

  /* Button bit 11 (1 << 11 = 2048) is BUTTON_WEAP3 ('4' key: Grenades) */
  if (pressed_buttons & 2048) {
    const unsigned selected = ((unsigned)buttons >> 24) & 3u;
    CsClient *cl = &g->clients[client_num];
    if (!selected) {
      cs16_cycle_grenade(g, client_num);
    } else if (cl->active && !cl->is_dead && !g->round_ended && g->imp && g->imp->player_weapon) {
      const int count[] = {0,cl->hegrenade_count,cl->flashbang_count,cl->smokegrenade_count};
      const char *names[] = {"","hegrenade","flashbang","smokegrenade"};
      if (count[selected] > 0) {
        cs16_give_weapon(g,client_num,3,names[selected],1);
        g->imp->player_weapon(g->eng,client_num,HX_WEAPON_SWITCH,3,names[selected],0);
        snprintf(cl->last_grenade,sizeof(cl->last_grenade),"%s",names[selected]);
      }
    }
  }

  if (!g->clients[client_num].active || g->clients[client_num].is_bot || g->round_ended)
    return;

  /* Button bit 3 (1 << 3 = 8) is BUTTON_USE ('E' key) */
  if ((pressed_buttons & 8) && g->round_phase == ROUND_ACTIVE && g->imp &&
      g->imp->bot_state) {
    hxSGBotState pst;
    if (g->imp->bot_state(g->eng, client_num, &pst) && pst.health > 0) {
      if (g->mode == MODE_CS && g->clients[client_num].team == 2) {
        int nearest = -1;
        float best = 110.f;
        for (int h = 0; h < g->num_hostages; ++h) {
          if (g->hostages[h].rescued ||
              (g->hostages[h].leader_client >= 0 && g->hostages[h].leader_client != client_num))
            continue;
          const float distance = dist3(pst.origin, g->hostages[h].origin);
          if (distance < best) {
            best = distance;
            nearest = h;
          }
        }
        if (nearest >= 0) {
          CsObjective *hostage = &g->hostages[nearest];
          hostage->leader_client = hostage->leader_client < 0 ? client_num : -1;
          g->hostage_routes[nearest].recompute_ms = 0;
          g->clients[client_num].following_hostage = 0;
          for (int h = 0; h < g->num_hostages; ++h) {
            if (!g->hostages[h].rescued && g->hostages[h].leader_client == client_num)
              g->clients[client_num].following_hostage = 1;
          }
        }
      }
    }
  }
}

static int cs16_player_damage_detail(hxServerGame *self,
                                     const hxSGDamage *dmg) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (!g || !dmg || dmg->victim < 0 || dmg->victim >= MAX_CLIENTS)
    return 0;

  /* Freeze time or round over: no damage */
  if (g->round_phase == ROUND_FREEZE)
    return 1;

  int vic = dmg->victim;
  if (dmg->cause == 1 && dmg->has_direction && g->clients[vic].has_shield &&
      g->imp && g->imp->bot_state) {
    hxSGBotState owner;
    if (g->imp->bot_state(g->eng, vic, &owner) && owner.weapon_name &&
        strncmp(owner.weapon_name, "cs16.shield_", 12) == 0 &&
        strstr(owner.weapon_name, "_up") &&
        goldsrc_direction_is_frontal(owner.yaw, dmg->direction)) return 1;
  }

  int att = dmg->attacker;
  /* Friendly fire check */
  if (att >= 0 && att < MAX_CLIENTS && att != vic) {
    int ff = (g->imp && g->imp->cvar_int)
                 ? g->imp->cvar_int(g->eng, "mp_friendlyfire")
                 : 0;
    if (!ff && g->clients[att].team > 0 &&
        g->clients[att].team == g->clients[vic].team) {
      return 1; /* Absorb friendly fire */
    }
  }

  int amount = dmg->amount;

  /* Knife range & backstab check */
  if (dmg->weapon && strcmp(cs_short_weapon(dmg->weapon), "knife") == 0 &&
      att >= 0 && att < MAX_CLIENTS) {
    if (g->imp && g->imp->bot_state) {
      hxSGBotState ast, vst;
      if (g->imp->bot_state(g->eng, att, &ast) &&
          g->imp->bot_state(g->eng, vic, &vst)) {
        float d = dist3(ast.origin, vst.origin);
        if (d > 84.0f) {
          return 1; /* Out of knife melee reach */
        }
        /* Backstab bonus if attacker and victim face the same direction */
        float diff = fabsf(ast.yaw - vst.yaw);
        while (diff > 360.0f)
          diff -= 360.0f;
        if (diff > 180.0f)
          diff = 360.0f - diff;
        if (diff < 65.0f)
          amount = 135;
      }
    }
  }

  /* Kevlar & Helmet armor absorption */
  if (g->clients[vic].armor > 0 && amount > 1) {
    int absorbed = (amount * 35) / 100;
    if (dmg->hit_group == 1 && !g->clients[vic].has_helmet) {
      absorbed = 0; /* Unhelmeted headshot bypasses vest */
    }
    if (absorbed > g->clients[vic].armor)
      absorbed = g->clients[vic].armor;
    g->clients[vic].armor -= absorbed;
    amount -= absorbed;
  }

  if (amount > 0 && g->imp && g->imp->player_finish_damage) {
    g->imp->player_finish_damage(g->eng, vic, att, amount);
  }
  return 1;
}

static void cs16_player_killed_detail(hxServerGame *self,
                                      const hxSGDamage *dmg) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (!g || !dmg || dmg->victim < 0 || dmg->victim >= MAX_CLIENTS)
    return;

  int vic = dmg->victim;
  int att = dmg->attacker;
  cs16_leave_corpse(g, vic);
  g->clients[vic].deaths++;
  g->clients[vic].survived_round = 0;
  g->clients[vic].is_dead = 1;
  stop_planting(g, vic);
  g->clients[vic].has_nvg = 0;
  g->clients[vic].nvg_on = 0;
  g->clients[vic].flashlight_on = 0;

  float vic_pos[3] = {0};
  hxSGBotState vst;
  if (g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, vic, &vst)) {
    memcpy(vic_pos, vst.origin, sizeof(vic_pos));
  }

  if (g->clients[vic].has_bomb) {
    cs16_release_carried_bomb(g, vic, vic_pos, 1);
    apply_player_model(g, vic);
  }

  CsClient *victim = &g->clients[vic];
  if (victim->has_shield) {
    cs16_spawn_dropped_item(g, -2, "shield", 0, 0, vic_pos, vic);
    victim->has_shield = 0;
  }
  const int gun_slot = victim->primary_weap[0] ? 0 : 1;
  const char *gun = gun_slot == 0 ? victim->primary_weap : victim->secondary_weap;
  if (*gun) {
    int clip = 0, stock = 0;
    if (g->imp && g->imp->player_weapon) {
      clip = g->imp->player_weapon(g->eng, vic, HX_WEAPON_GET_CLIP, gun_slot, NULL, 0);
      stock =
          g->imp->player_weapon(g->eng, vic, HX_WEAPON_GET_STOCK, gun_slot, NULL, 0);
    }
    cs16_spawn_dropped_item(g, gun_slot, gun, clip, stock,
                            vic_pos, vic);
    g->clients[vic].primary_weap[0] = '\0';
    g->clients[vic].primary_clip = 0;
    g->clients[vic].primary_stock = 0;
  }
  const struct { const char *name; int count; } grenades[] = {
      {"hegrenade", victim->hegrenade_count}, {"flashbang", victim->flashbang_count},
      {"smokegrenade", victim->smokegrenade_count}
  };
  for (int type = 0, index = 0; type < 3; ++type)
    for (int n = 0; n < grenades[type].count; ++n, ++index) {
      const float angle = (float)index * 1.57f;
      float pos[3] = {vic_pos[0] + 12.f * cosf(angle),
                      vic_pos[1] + 12.f * sinf(angle), vic_pos[2]};
      cs16_spawn_dropped_item(g, 3, grenades[type].name, 1, 0, pos, vic);
    }
  victim->hegrenade_count = victim->flashbang_count = victim->smokegrenade_count = 0;

  /* If victim was CT carrying defuser kit, drop it */
  if (g->clients[vic].team == 2 && g->clients[vic].has_defuser) {
    cs16_spawn_dropped_item(g, -1, "defuser", 0, 0, vic_pos, vic);
    g->clients[vic].has_defuser = 0;
  }

  if (att >= 0 && att < MAX_CLIENTS && att != vic) {
    if (g->clients[att].team != g->clients[vic].team) {
      g->clients[att].frags++;
      g->clients[att].money += 300;
      if (g->clients[att].money > 16000)
        g->clients[att].money = 16000;
    } else {
      g->clients[att].frags--;
    }
    if (g->imp && g->imp->player_state) {
      hxSGPlayerState aps;
      memset(&aps, 0, sizeof(aps));
      aps.mask = HX_PLAYER_SCORE;
      aps.score = g->clients[att].frags;
      g->imp->player_state(g->eng, att, &aps, NULL);
    }
  }

  if (g->imp && g->imp->player_state) {
    hxSGPlayerState vps;
    memset(&vps, 0, sizeof(vps));
    vps.mask = HX_PLAYER_DEATHS;
    vps.deaths = g->clients[vic].deaths;
    if (!g->clients[vic].is_bot) {
      vps.mask |= HX_PLAYER_STATE | HX_PLAYER_SPECTATE;
      vps.state = 0; /* PMF_SPECTATOR */
      vps.spectator = -1;
    }
    g->imp->player_state(g->eng, vic, &vps, NULL);
  }

  if (g->imp && g->imp->player_obituary) {
    const char *w =
        (dmg->weapon && *dmg->weapon) ? cs_short_weapon(dmg->weapon) : "glock";
    g->imp->player_obituary(g->eng, vic,
                            (att >= 0 && att < MAX_CLIENTS) ? att : vic, w);
  }
}

static int cs16_client_connect(hxServerGame *self, int client,
                               const char *name) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (client < 0 || client >= MAX_CLIENTS)
    return -1;
  /* Bots created during init already have a team when the host replays
     connection callbacks after map precache. */
  if (g->clients[client].is_bot && zbot_is_bot(&g->zbot, client))
    return 0;
  memset(&g->clients[client], 0, sizeof(CsClient));
  g->clients[client].active = 1;
  g->clients[client].is_bot = 0;
  g->clients[client].flashlight_charge_ms = CS_FLASH_CHARGE_MS;
  for (size_t i = 0; i < sizeof(g->clients[client].hud_values) / sizeof(g->clients[client].hud_values[0]); ++i)
    g->clients[client].hud_values[i][0] = '\1';
  snprintf(g->clients[client].name, sizeof(g->clients[client].name), "%s",
           name ? name : "Player");
  int start_money = 800;
  if (g->imp && g->imp->cvar_int) {
    int sm = g->imp->cvar_int(g->eng, "mp_startmoney");
    if (sm >= 800 && sm <= 16000)
      start_money = sm;
  }
  g->clients[client].class_id = 1;
  g->clients[client].money = start_money;
  g->clients[client].frags = 0;
  g->clients[client].deaths = 0;
  g->clients[client].survived_round = 0;
  if (g->imp && g->imp->player_set_team) {
    g->imp->player_set_team(g->eng, client, -1);
  }
  if (g->imp && g->imp->player_state) {
    hxSGPlayerState ps;
    memset(&ps, 0, sizeof(ps));
    ps.mask = HX_PLAYER_TEAM | HX_PLAYER_STATE | HX_PLAYER_SPECTATE |
              HX_PLAYER_HEALTH;
    ps.team = -1;
    ps.state = 0; /* PMF_SPECTATOR */
    ps.spectator = -1;
    ps.health = 0;
    g->imp->player_state(g->eng, client, &ps, NULL);
  }
  if (client == 0 && g->imp && g->imp->player_take_weapons) {
    g->imp->player_take_weapons(g->eng, client);
  }
  return 0;
}

static void cs16_client_disconnect(hxServerGame *self, int client) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (client < 0 || client >= MAX_CLIENTS)
    return;
  g->clients[client].active = 0;
  cs16_retire_corpse(g, client);
  if (g->zbot.initialized)
    zbot_client_disconnect(&g->zbot, client);
}

static void cs16_send_motd(Cs16SGame *g, int client) {
  const char *path = g->imp->cvar_string ? g->imp->cvar_string(g->eng, "motdfile") : NULL;
  if (!path || !*path)
    path = "motd.txt";
  char text[470] = "";
  unsigned char *raw = NULL;
  unsigned int size = 0;
  if (g->imp->fs_read && g->imp->fs_free &&
      g->imp->fs_read(g->eng, path, &raw, &size) && raw) {
    const unsigned char *c = raw, *end = raw + size;
    for (const unsigned char *p = raw; end - p > 5; ++p) {
      if (memcmp(p, "<body", 5) == 0) {
        const unsigned char *body = memchr(p, '>', (size_t)(end - p));
        if (body)
          c = body + 1;
        break;
      }
    }
    size_t used = 0;
    while (c < end && used + 1 < sizeof(text)) {
      if (*c == '<') {
        const unsigned char *tag_end = memchr(c, '>', (size_t)(end - c));
        if (tag_end && end - c > 2 &&
            (isalpha(c[1]) || c[1] == '/' || c[1] == '!')) {
          if (tag_end - c >= 6 && memcmp(c, "</body", 6) == 0)
            break;
          if (used && !isspace((unsigned char)text[used - 1]))
            text[used++] = ' ';
          c = tag_end + 1;
          continue;
        }
      }
      const unsigned char ch = *c++;
      if (ch == '\r' || (ch < 32 && ch != '\n' && ch != '\t'))
        continue;
      if (!used && isspace(ch))
        continue;
      text[used++] = (char)ch;
    }
    while (used && isspace((unsigned char)text[used - 1]))
      --used;
    text[used] = '\0';
    g->imp->fs_free(g->eng, raw);
  }
  g->imp->player_ui(g->eng, client, 0, "ui_cs16_motd", text);
}

static void cs16_client_spawn(hxServerGame *self, int client) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (client < 0 || client >= MAX_CLIENTS)
    return;
  g->clients[client].active = 1;
  if (g->clients[client].team <= 0) {
    if (g->imp && g->imp->player_set_team)
      g->imp->player_set_team(g->eng, client, -1);
    if (g->imp && g->imp->player_state) {
      hxSGPlayerState ps;
      memset(&ps, 0, sizeof(ps));
      ps.mask = HX_PLAYER_TEAM | HX_PLAYER_STATE | HX_PLAYER_SPECTATE |
                HX_PLAYER_HEALTH;
      ps.team = -1;
      ps.state = 0; /* PMF_SPECTATOR */
      ps.spectator = -1;
      ps.health = 0;
      g->imp->player_state(g->eng, client, &ps, NULL);
    }
    if (g->imp && g->imp->player_take_weapons) {
      g->imp->player_take_weapons(g->eng, client);
    }
    if (g->imp && g->imp->player_ui) {
      cs16_send_motd(g, client);
      g->imp->player_ui(g->eng, client, 1, "motd", NULL);
    }
    return;
  }
  spawn_client_on_team(g, client);
  apply_player_model(g, client);
}

static int cs16_player_command(hxServerGame *self, int cid, const char *cmd, int admin);

static int cs16_handle_menu_cmd(hxServerGame *self, int cid, const char *m,
                                const char *r) {
  if (!self || !m || !*m || !r || !*r)
    return 0;
  Cs16SGame *g = (Cs16SGame *)self;
  const int is_t = (g->clients[cid].team == 1);

  if (cs_strcasecmp(m, "buymenu") == 0) {
    if (strcmp(r, "1") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_pistols", NULL);
      }
      return 1;
    } else if (strcmp(r, "2") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_shotguns", NULL);
      }
      return 1;
    } else if (strcmp(r, "3") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_smgs", NULL);
      }
      return 1;
    } else if (strcmp(r, "4") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_rifles", NULL);
      }
      return 1;
    } else if (strcmp(r, "5") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_machineguns", NULL);
      }
      return 1;
    } else if (strcmp(r, "6") == 0 || strcmp(r, ",") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
      return cs16_player_command(self, cid, "buy primammo", 0);
    } else if (strcmp(r, "7") == 0 || strcmp(r, ".") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
      return cs16_player_command(self, cid, "buy secammo", 0);
    } else if (strcmp(r, "8") == 0) {
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
        g->imp->player_ui(g->eng, cid, 1, "buy_equip", NULL);
      }
      return 1;
    } else if (cs_strcasecmp(r, "a") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
      return cs16_player_command(self, cid, "buy autobuy", 0);
    } else if (cs_strcasecmp(r, "r") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
      return cs16_player_command(self, cid, "buy rebuy", 0);
    } else if (strcmp(r, "0") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 2, "buymenu", NULL);
      return 1;
    } else {
      char sub[80];
      snprintf(sub, sizeof(sub), "buy %s", r);
      return cs16_player_command(self, cid, sub, 0);
    }
  }

  if (cs_strcasecmp(m, "buy_pistols") == 0) {
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_pistols", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, "buy glock", 0);
    if (strcmp(r, "2") == 0)
      return cs16_player_command(self, cid, "buy usp", 0);
    if (strcmp(r, "3") == 0)
      return cs16_player_command(self, cid, "buy p228", 0);
    if (strcmp(r, "4") == 0)
      return cs16_player_command(self, cid, "buy deagle", 0);
    if (strcmp(r, "5") == 0)
      return cs16_player_command(self, cid, is_t ? "buy elites" : "buy fiveseven", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  if (cs_strcasecmp(m, "buy_shotguns") == 0) {
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_shotguns", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, "buy m3", 0);
    if (strcmp(r, "2") == 0)
      return cs16_player_command(self, cid, "buy xm1014", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  if (cs_strcasecmp(m, "buy_smgs") == 0) {
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_smgs", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, is_t ? "buy mac10" : "buy tmp", 0);
    if (strcmp(r, "2") == 0)
      return cs16_player_command(self, cid, "buy mp5", 0);
    if (strcmp(r, "3") == 0)
      return cs16_player_command(self, cid, "buy ump45", 0);
    if (strcmp(r, "4") == 0)
      return cs16_player_command(self, cid, "buy p90", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  if (cs_strcasecmp(m, "buy_rifles") == 0) {
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_rifles", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, is_t ? "buy galil" : "buy famas", 0);
    if (strcmp(r, "2") == 0)
      return cs16_player_command(self, cid, is_t ? "buy ak47" : "buy scout", 0);
    if (strcmp(r, "3") == 0)
      return cs16_player_command(self, cid, is_t ? "buy scout" : "buy m4a1", 0);
    if (strcmp(r, "4") == 0)
      return cs16_player_command(self, cid, is_t ? "buy sg552" : "buy aug", 0);
    if (strcmp(r, "5") == 0)
      return cs16_player_command(self, cid, is_t ? "buy awp" : "buy sg550", 0);
    if (strcmp(r, "6") == 0)
      return cs16_player_command(self, cid, is_t ? "buy g3sg1" : "buy awp", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  if (cs_strcasecmp(m, "buy_machineguns") == 0) {
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_machineguns", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, "buy m249", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  if (cs_strcasecmp(m, "buy_equip") == 0) {
    if (strcmp(r, "8") == 0) return cs16_player_command(self, cid, "buy shield", 0);
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 2, "buy_equip", NULL);
    if (strcmp(r, "1") == 0)
      return cs16_player_command(self, cid, "buy vest", 0);
    if (strcmp(r, "2") == 0)
      return cs16_player_command(self, cid, "buy vesthelm", 0);
    if (strcmp(r, "3") == 0)
      return cs16_player_command(self, cid, "buy flash", 0);
    if (strcmp(r, "4") == 0)
      return cs16_player_command(self, cid, "buy hegren", 0);
    if (strcmp(r, "5") == 0)
      return cs16_player_command(self, cid, "buy sgren", 0);
    if (strcmp(r, "6") == 0)
      return cs16_player_command(self, cid, !is_t ? "buy defuser" : "buy nvgs", 0);
    if (strcmp(r, "9") == 0) {
      if (g->imp && g->imp->player_ui)
        g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
      return 1;
    }
    if (strcmp(r, ",") == 0)
      return cs16_player_command(self, cid, "buy primammo", 0);
    if (strcmp(r, ".") == 0)
      return cs16_player_command(self, cid, "buy secammo", 0);
    if (strcmp(r, "0") == 0)
      return 1;
    char sub[80];
    snprintf(sub, sizeof(sub), "buy %s", r);
    return cs16_player_command(self, cid, sub, 0);
  }

  return 0;
}

static int cs16_spectator_mode(Cs16SGame *g, int cid, const char *argument) {
  const hxSGHostServices *services = g->imp ? g->imp->services : NULL;
  if (!services || !services->query) return 1;
  char *end;
  const long mode = strtol(argument, &end, 10);
  if (end == argument || *end || mode < 1 || mode > 6) return 1;
  const hxSGSpectator *spectator = services->query(services->context, HELIX_SPECTATOR_SERVICE,
                                                   HELIX_SPECTATOR_VERSION, sizeof(hxSGSpectator));
  if (!spectator || !spectator->set_view) return 1;
  hxSGSpectatorView view = {0};
  view.struct_size = sizeof(view);
  view.target = -1;
  view.mode = mode == 3 ? HX_SPECTATOR_FREE : mode == 4 ? HX_SPECTATOR_EYE :
              mode == 5 ? HX_SPECTATOR_MAP_FREE : mode == 6 ? HX_SPECTATOR_MAP_FOLLOW : HX_SPECTATOR_CHASE;
  view.distance = 64.f;
  view.height = 16.f;
  if (view.mode != HX_SPECTATOR_FREE && view.mode != HX_SPECTATOR_MAP_FREE) {
    if (!g->imp->bot_state) return 1;
    hxSGBotState target;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (i != cid && g->clients[i].active && g->clients[i].team > 0 &&
          g->imp->bot_state(g->eng, i, &target) && target.health > 0) {
        view.target = i;
        break;
      }
    }
    if (view.target < 0) return 1;
  }
  spectator->set_view(spectator->context, cid, 0, &view);
  return 1;
}

static int cs16_map_vote(Cs16SGame *g, int cid, const char *cmd) {
  if (!g->imp || !g->imp->fs_read || !g->imp->fs_free) return 1;
  const char *path = g->imp->cvar_string ? g->imp->cvar_string(g->eng, "mapcyclefile") : NULL;
  unsigned char *data = NULL;
  unsigned size = 0;
  if (!g->imp->fs_read(g->eng, path && *path ? path : "mapcycle.txt", &data, &size)) return 1;
  char map[64];
  if (cs_strcasecmp(cmd, "listmaps") == 0) {
    if (g->imp->print) {
      const int total = goldsrc_mapcycle_count(data, size, 0, NULL, 0);
      for (int i = 1; i <= total; ++i) {
        char line[96];
        goldsrc_mapcycle_count(data, size, (unsigned)i, map, sizeof(map));
        snprintf(line, sizeof(line), "%d. %s\n", i, map);
        g->imp->print(g->eng, line);
      }
    }
  } else if (g->clients[cid].active && g->clients[cid].team > 0 && !g->clients[cid].is_bot &&
             g->imp->request_map) {
    char *end;
    const long vote = strtol(cmd + 8, &end, 10);
    if (*end == 0 && end != cmd + 8 && vote > 0 && vote <= INT_MAX) {
      goldsrc_mapcycle_count(data, size, (unsigned)vote, map, sizeof(map));
      if (*map) {
        snprintf(g->clients[cid].map_vote, sizeof(g->clients[cid].map_vote), "%s", map);
        int eligible = 0, votes = 0;
        for (int i = 0; i < MAX_CLIENTS; ++i) {
          if (!g->clients[i].active || g->clients[i].team <= 0 || g->clients[i].is_bot) continue;
          ++eligible;
          votes += strcmp(g->clients[i].map_vote, map) == 0;
        }
        if (votes >= 2 && votes > eligible / 2 && g->imp->request_map(g->eng, map))
          for (int i = 0; i < MAX_CLIENTS; ++i) g->clients[i].map_vote[0] = 0;
      }
    }
  }
  g->imp->fs_free(g->eng, data);
  return 1;
}

static int cs16_player_command(hxServerGame *self, int cid, const char *cmd, int admin) {
  Cs16SGame *g = (Cs16SGame *)self;
  if (!g || !cmd || cid < 0 || cid >= MAX_CLIENTS || (!admin && !g->clients[cid].active))
    return 0;
  if (cs_strcasecmp(cmd, "spec_menu") == 0) {
    hxSGPlayerState state = {0};
    if (g->imp && g->imp->player_state && g->imp->player_ui &&
        g->imp->player_state(g->eng, cid, NULL, &state) && state.state == 0)
      g->imp->player_ui(g->eng, cid, 1, "cs16_spectator_modes", NULL);
    return 1;
  }
  if (strncmp(cmd, "spec_mode ", 10) == 0)
    return cs16_spectator_mode(g, cid, cmd + 10);
  if (cs_strcasecmp(cmd, "listmaps") == 0 || strncmp(cmd, "votemap ", 8) == 0)
    return cs16_map_vote(g, cid, cmd);
  if (admin && g->zbot.initialized) {
    if (g->mode == MODE_DE && cs_strcasecmp(cmd, "bot_status") == 0 && g->imp->print) {
      char line[160];
      snprintf(line, sizeof(line), "CS16_BOT_PLAN round=%d sites=%d attack=%d defuser=%d\n",
               g->round_number, g->num_bomb_sites, g->t_target_site, g->bot_defuser);
      g->imp->print(g->eng, line);
      for (int i = 0; i < MAX_CLIENTS; ++i) {
        if (!zbot_is_bot(&g->zbot, i)) continue;
        const ZBotObjectiveTask *task = &g->zbot.bots[i].objective;
        snprintf(line, sizeof(line), "CS16_BOT_OBJECTIVE client=%d team=%d kind=%d target=%.0f %.0f %.0f\n",
                 i, g->clients[i].team, task->kind, task->origin[0], task->origin[1], task->origin[2]);
        g->imp->print(g->eng, line);
      }
    }
    if (zbot_console_command(&g->zbot, cmd)) return 1;
  }
  static const struct { const char *legacy, *command; } aliases[] = {
      {"buyammo1", "buy primammo"}, {"buyammo2", "buy secammo"},
      {"autobuy", "buy autobuy"}, {"rebuy", "buy rebuy"}
  };
  for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); ++i)
    if (cs_strcasecmp(cmd, aliases[i].legacy) == 0)
      return cs16_player_command(self, cid, aliases[i].command, admin);
  if (strncmp(cmd, "vsay ", 5) == 0 && g->zbot.initialized)
    return zbot_voice_order(&g->zbot, cid, cmd + 5);

  if (admin && cs_strcasecmp(cmd, "impulse 101") == 0) {
    g->clients[cid].money = 16000;
    return 1;
  }

  /* Drop command (G key): drops C4, secondary pistol, or primary weapon */
  if (cs_strcasecmp(cmd, "drop") == 0) {
    if (g->clients[cid].has_shield && g->imp && g->imp->bot_state) {
      hxSGBotState owner;
      if (g->imp->bot_state(g->eng, cid, &owner) && owner.health > 0 &&
          cs16_set_shield(g, cid, 0))
        cs16_spawn_dropped_item(g, -2, "shield", 0, 0, owner.origin, cid);
      return 1;
    }
    if (g->clients[cid].team <= 0 || g->clients[cid].is_dead)
      return 1;
    hxSGBotState st;
    float ppos[3] = {0};
    int hit_teammate = -1;
    if (g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, cid, &st)) {
      /* Aim-based toss: compute view ray from pitch and yaw */
      float yrad = st.yaw * (3.14159265f / 180.0f);
      float prad = -st.pitch * (3.14159265f / 180.0f);
      float fwd[3] = {cosf(prad) * cosf(yrad), cosf(prad) * sinf(yrad),
                      sinf(prad)};

      /* Eye position is origin + 20 units */
      float eye[3] = {st.origin[0], st.origin[1], st.origin[2] + 20.0f};
      float toss_dist = 240.0f;
      float end[3] = {eye[0] + fwd[0] * toss_dist, eye[1] + fwd[1] * toss_dist,
                      eye[2] + fwd[2] * toss_dist};
      float mins[3] = {-6.0f, -6.0f, -6.0f};
      float maxs[3] = {6.0f, 6.0f, 6.0f};

      memcpy(ppos, end, sizeof(ppos));
      if (g->imp->trace_query) {
        hxSGTrace tr;
        memset(&tr, 0, sizeof(tr));
        if (g->imp->trace_query(g->eng, eye, end, mins, maxs,
                                1 /* MASK_SOLID */, -3 - cid, &tr)) {
          if (tr.entity <= -3) {
            int cand = -3 - tr.entity;
            if (cand >= 0 && cand < MAX_CLIENTS && g->clients[cand].active &&
                g->clients[cand].team == g->clients[cid].team &&
                !g->clients[cand].is_dead) {
              hit_teammate = cand;
            }
          }
          if (!tr.startsolid && tr.fraction < 1.0f) {
            ppos[0] = tr.position[0] + tr.normal[0] * 8.0f;
            ppos[1] = tr.position[1] + tr.normal[1] * 8.0f;
            ppos[2] = tr.position[2] + tr.normal[2] * 8.0f;
          }
        }
      }

      /* If trace didn't directly hit a teammate, check if aiming towards a
       * nearby teammate */
      if (hit_teammate < 0) {
        for (int i = 0; i < MAX_CLIENTS; ++i) {
          if (i == cid || !g->clients[i].active ||
              g->clients[i].team != g->clients[cid].team || g->clients[i].is_dead)
            continue;
          hxSGBotState bst;
          if (g->imp->bot_state(g->eng, i, &bst) && bst.health > 0) {
            float to_bot[3] = {bst.origin[0] - eye[0], bst.origin[1] - eye[1],
                               bst.origin[2] + 20.0f - eye[2]};
            float bdist = sqrtf(to_bot[0] * to_bot[0] + to_bot[1] * to_bot[1] +
                                to_bot[2] * to_bot[2]);
            if (bdist > 15.0f && bdist <= 260.0f) {
              float dot = (to_bot[0] * fwd[0] + to_bot[1] * fwd[1] +
                           to_bot[2] * fwd[2]) /
                          bdist;
              if (dot > 0.88f) {
                hit_teammate = i;
                break;
              }
            }
          }
        }
      }

      /* If no teammate aimed at, drop right in front of the player (24 units
       * forward) */
      if (hit_teammate < 0) {
        ppos[0] = st.origin[0] + fwd[0] * 24.0f;
        ppos[1] = st.origin[1] + fwd[1] * 24.0f;
        ppos[2] = st.origin[2];
      }
    }

    const char *held = g->imp && g->imp->player_weapon_name
                           ? g->imp->player_weapon_name(g->eng, cid, -1)
                           : "";

    /* 1. Dropping / passing C4 */
    if (held && (strstr(held, "c4") != NULL ||
                 (g->clients[cid].has_bomb && strcmp(held, "c4") == 0))) {
      if (g->clients[cid].has_bomb && !g->bomb_planted) {
        g->clients[cid].has_bomb = 0;
        g->bomb_carrier_client = -1;
        apply_player_model(g, cid);

        if (g->imp && g->imp->player_weapon) {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_TAKE, 4, "c4", 0);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 4, "", 0);
          if (g->clients[cid].primary_weap[0]) {
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0,
                                  g->clients[cid].primary_weap, 0);
          } else if (g->clients[cid].secondary_weap[0]) {
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1,
                                  g->clients[cid].secondary_weap, 0);
          } else {
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 2, "knife", 0);
          }
        }

        /* Pass directly to teammate if aimed at one */
        if (hit_teammate >= 0 && g->clients[hit_teammate].team == 1 &&
            !g->clients[hit_teammate].has_bomb) {
          g->clients[hit_teammate].has_bomb = 1;
          g->bomb_carrier_client = hit_teammate;
          apply_player_model(g, hit_teammate);
          cs16_give_weapon(g, hit_teammate, 4, "c4", 1);
          if (g->imp && g->imp->player_weapon) {
            g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_MAX_AMMO, 4,
                                  "c4", 1);
            g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SWITCH, 4,
                                  "c4", 0);
          }
          if (g->imp && g->imp->print) {
            g->imp->print(g->eng,
                          "[CS16] You tossed the C4 bomb to your teammate!\n");
          }
        } else {
          /* Drop C4 on the ground in aim direction */
          g->bomb_dropped = 1;
          g->bomb_dropped_ms = g->server_time_ms;
          g->bomb_dropper_client = cid;
          g->bomb_dropped_on_death = 0;
          memcpy(g->bomb_dropped_pos, ppos, sizeof(g->bomb_dropped_pos));
          snap_feet_to_floor_ex(g, g->bomb_dropped_pos, 0);
          if (g->imp && g->imp->entity_spawn && g->imp->entity_model) {
            int ent = g->imp->entity_spawn(g->eng, "script_model",
                                           g->bomb_dropped_pos);
            if (ent >= 0) {
              g->imp->entity_model(g->eng, ent, "models/w_c4.obj");
              g->bomb_dropped_entity = ent;
              if (g->imp->entity_transform) {
                float angles[3] = {0.0f, (float)(rand() % 360), 0.0f};
                g->imp->entity_transform(g->eng, ent, g->bomb_dropped_pos,
                                         angles, NULL, NULL);
              }
            }
          }
          if (g->imp && g->imp->objective_update) {
            hxSGObjective obj;
            memset(&obj, 0, sizeof(obj));
            obj.state = 1;
            obj.team = -1;
            memcpy(obj.position, g->bomb_dropped_pos, sizeof(obj.position));
            obj.icon = "textures/ui/radar_c4";
            g->imp->objective_update(g->eng, cid, &obj);
          }
        }
      }
      return 1;
    }

    /* 2. Grenade drop check */
    int holding_nade = 0;
    const char *nade_name = NULL;
    if (held) {
      if (strstr(held, "hegrenade") != NULL || strcmp(held, "hegrenade") == 0) {
        if (g->clients[cid].hegrenade_count > 0) {
          holding_nade = 1;
          nade_name = "hegrenade";
        }
      } else if (strstr(held, "flashbang") != NULL ||
                 strcmp(held, "flashbang") == 0) {
        if (g->clients[cid].flashbang_count > 0) {
          holding_nade = 1;
          nade_name = "flashbang";
        }
      } else if (strstr(held, "smokegrenade") != NULL ||
                 strcmp(held, "smokegrenade") == 0) {
        if (g->clients[cid].smokegrenade_count > 0) {
          holding_nade = 1;
          nade_name = "smokegrenade";
        }
      }
    }

    if (holding_nade && nade_name) {
      if (strcmp(nade_name, "hegrenade") == 0)
        g->clients[cid].hegrenade_count = 0;
      else if (strcmp(nade_name, "flashbang") == 0)
        g->clients[cid].flashbang_count = 0;
      else if (strcmp(nade_name, "smokegrenade") == 0)
        g->clients[cid].smokegrenade_count = 0;

      if (g->imp && g->imp->player_weapon) {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_TAKE, 3, nade_name, 0);
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 3, "", 0);
      }

      /* Pass directly to teammate if aimed at one and teammate has room */
      int passed = 0;
      if (hit_teammate >= 0) {
        int tot = g->clients[hit_teammate].flashbang_count +
                  g->clients[hit_teammate].hegrenade_count +
                  g->clients[hit_teammate].smokegrenade_count;
        if (tot < 3) {
          if (strcmp(nade_name, "flashbang") == 0 &&
              g->clients[hit_teammate].flashbang_count < 1) {
            g->clients[hit_teammate].flashbang_count = 1;
            passed = 1;
          } else if (strcmp(nade_name, "hegrenade") == 0 &&
                     g->clients[hit_teammate].hegrenade_count < 1) {
            g->clients[hit_teammate].hegrenade_count = 1;
            passed = 1;
          } else if (strcmp(nade_name, "smokegrenade") == 0 &&
                     g->clients[hit_teammate].smokegrenade_count < 1) {
            g->clients[hit_teammate].smokegrenade_count = 1;
            passed = 1;
          }
          if (passed) {
            cs16_equip_best_grenade(g, hit_teammate);
            if (g->imp && g->imp->print) {
              g->imp->print(g->eng,
                            "[CS16] You tossed a grenade to your teammate!\n");
            }
          }
        }
      }

      if (!passed) {
        cs16_spawn_dropped_item(g, 3, nade_name, 1, 0, ppos, cid);
      }

      cs16_equip_best_grenade(g, cid);
      const char *w3_after = (g->imp && g->imp->player_weapon_name)
                                 ? g->imp->player_weapon_name(g->eng, cid, 3)
                                 : "";
      if (!w3_after || !*w3_after || strcmp(w3_after, "none") == 0) {
        if (g->clients[cid].primary_weap[0]) {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0,
                                g->clients[cid].primary_weap, 0);
        } else if (g->clients[cid].secondary_weap[0]) {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1,
                                g->clients[cid].secondary_weap, 0);
        } else {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 2, "knife", 0);
        }
      }
      return 1;
    }

    /* 3. Secondary weapon drop / pass */
    int holding_sec = 0;
    if (held && g->clients[cid].secondary_weap[0] &&
        strstr(held, g->clients[cid].secondary_weap) != NULL) {
      holding_sec = 1;
    } else if (!g->clients[cid].primary_weap[0] &&
               g->clients[cid].secondary_weap[0]) {
      holding_sec = 1;
    }

    if (holding_sec && g->clients[cid].secondary_weap[0]) {
      char dropped_sec[64];
      snprintf(dropped_sec, sizeof(dropped_sec), "%s",
               g->clients[cid].secondary_weap);
      int clip = g->clients[cid].secondary_clip,
          stock = g->clients[cid].secondary_stock;
      if (g->imp && g->imp->player_weapon) {
        int c =
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_CLIP, 1, NULL, 0);
        int s =
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK, 1, NULL, 0);
        if (c > 0)
          clip = c;
        if (s > 0)
          stock = s;
      }
      g->clients[cid].secondary_weap[0] = '\0';
      g->clients[cid].secondary_clip = 0;
      g->clients[cid].secondary_stock = 0;
      if (g->imp && g->imp->player_weapon) {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_TAKE, 1, dropped_sec, 0);
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 1, "", 0);
        if (g->clients[cid].primary_weap[0]) {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 0,
                                g->clients[cid].primary_weap, 0);
        } else {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 2, "knife", 0);
        }
      }

      /* Pass directly to teammate if aimed at one and teammate has no secondary
       */
      if (hit_teammate >= 0 && !g->clients[hit_teammate].secondary_weap[0]) {
        snprintf(g->clients[hit_teammate].secondary_weap,
                 sizeof(g->clients[hit_teammate].secondary_weap), "%s",
                 dropped_sec);
        cs16_give_weapon(g, hit_teammate, 1, dropped_sec, 0);
        if (g->imp && g->imp->player_weapon) {
          g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SET_CLIP, 1,
                                dropped_sec, clip);
          g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SET_STOCK, 1,
                                dropped_sec, stock);
        }
        g->clients[hit_teammate].secondary_clip = clip;
        g->clients[hit_teammate].secondary_stock = stock;
        if (g->imp && g->imp->print) {
          g->imp->print(g->eng,
                        "[CS16] You tossed your sidearm to your teammate!\n");
        }
      } else {
        cs16_spawn_dropped_item(g, 1, dropped_sec, clip, stock, ppos, cid);
      }
      return 1;
    } else if (g->clients[cid].primary_weap[0]) {
      /* 4. Primary weapon drop / pass */
      char dropped_prim[64];
      snprintf(dropped_prim, sizeof(dropped_prim), "%s",
               g->clients[cid].primary_weap);
      int clip = g->clients[cid].primary_clip,
          stock = g->clients[cid].primary_stock;
      if (g->imp && g->imp->player_weapon) {
        int c =
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_CLIP, 0, NULL, 0);
        int s =
            g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK, 0, NULL, 0);
        if (c > 0)
          clip = c;
        if (s > 0)
          stock = s;
      }
      g->clients[cid].primary_weap[0] = '\0';
      g->clients[cid].primary_clip = 0;
      g->clients[cid].primary_stock = 0;
      if (g->imp && g->imp->player_weapon) {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_TAKE, 0, dropped_prim, 0);
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, 0, "", 0);
        if (g->clients[cid].secondary_weap[0]) {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 1,
                                g->clients[cid].secondary_weap, 0);
        } else {
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 2, "knife", 0);
        }
      }

      /* Pass directly to teammate if aimed at one and teammate has no primary
       */
      if (hit_teammate >= 0 && !g->clients[hit_teammate].primary_weap[0]) {
        snprintf(g->clients[hit_teammate].primary_weap,
                 sizeof(g->clients[hit_teammate].primary_weap), "%s",
                 dropped_prim);
        cs16_give_weapon(g, hit_teammate, 0, dropped_prim, 0);
        if (g->imp && g->imp->player_weapon) {
          g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SET_CLIP, 0,
                                dropped_prim, clip);
          g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SET_STOCK, 0,
                                dropped_prim, stock);
          g->imp->player_weapon(g->eng, hit_teammate, HX_WEAPON_SWITCH, 0,
                                dropped_prim, 0);
        }
        g->clients[hit_teammate].primary_clip = clip;
        g->clients[hit_teammate].primary_stock = stock;
        if (g->imp && g->imp->print) {
          g->imp->print(
              g->eng,
              "[CS16] You tossed your primary weapon to your teammate!\n");
        }
      } else {
        cs16_spawn_dropped_item(g, 0, dropped_prim, clip, stock, ppos, cid);
      }
      return 1;
    }
    return 1;
  }

  /* Grenade selection / cycling commands */
  if (cs_strcasecmp(cmd, "slot4") == 0 || cs_strcasecmp(cmd, "weap3") == 0 ||
      cs_strcasecmp(cmd, "cycle_grenade") == 0 ||
      cs_strcasecmp(cmd, "invnextnade") == 0) {
    cs16_cycle_grenade(g, cid);
    return 1;
  }
  if (cs_strcasecmp(cmd, "slot5") == 0 || cs_strcasecmp(cmd, "weap5") == 0 ||
      cs_strcasecmp(cmd, "weapon_c4") == 0) {
    if (g->mode == MODE_DE && g->clients[cid].team == 1 &&
        g->clients[cid].has_bomb && !g->bomb_planted) {
      cs16_give_weapon(g, cid, 4, "c4", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 4, "c4", 0);
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "weapon_hegrenade") == 0) {
    if (g->clients[cid].hegrenade_count > 0) {
      cs16_give_weapon(g, cid, 3, "hegrenade", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 3, "hegrenade", 0);
      snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
               "hegrenade");
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "weapon_flashbang") == 0) {
    if (g->clients[cid].flashbang_count > 0) {
      cs16_give_weapon(g, cid, 3, "flashbang", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 3, "flashbang", 0);
      snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
               "flashbang");
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "weapon_smokegrenade") == 0) {
    if (g->clients[cid].smokegrenade_count > 0) {
      cs16_give_weapon(g, cid, 3, "smokegrenade", 1);
      g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, 3, "smokegrenade", 0);
      snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
               "smokegrenade");
    }
    return 1;
  }

  if (strncmp(cmd, "menuresponse ", 13) == 0 ||
      strncmp(cmd, "cs16_menu ", 10) == 0) {
    const char *args = (cmd[0] == 'm') ? (cmd + 13) : (cmd + 10);
    char menu[64] = {0}, resp[64] = {0};
    if (sscanf(args, "%63s %63s", menu, resp) == 2) {
      /* Strip optional quotes */
      char *m = menu;
      if (*m == '"') {
        m++;
        size_t l = strlen(m);
        if (l > 0 && m[l - 1] == '"')
          m[l - 1] = '\0';
      }
      char *r = resp;
      if (*r == '"') {
        r++;
        size_t l = strlen(r);
        if (l > 0 && r[l - 1] == '"')
          r[l - 1] = '\0';
      }
      if (cs_strcasecmp(m, "teamselect") == 0) {
        if (strcmp(r, "1") == 0 || cs_strcasecmp(r, "t") == 0 ||
            cs_strcasecmp(r, "terrorist") == 0 || cs_strcasecmp(r, "axis") == 0)
          return cs16_player_command(self, cid, "jointeam 1", 0);
        if (strcmp(r, "2") == 0 || cs_strcasecmp(r, "ct") == 0 ||
            cs_strcasecmp(r, "counterterrorist") == 0 ||
            cs_strcasecmp(r, "allies") == 0)
          return cs16_player_command(self, cid, "jointeam 2", 0);
        if (strcmp(r, "5") == 0 || cs_strcasecmp(r, "auto") == 0 ||
            cs_strcasecmp(r, "autoassign") == 0)
          return cs16_player_command(self, cid, "jointeam 5", 0);
        if (strcmp(r, "6") == 0 || cs_strcasecmp(r, "spectator") == 0)
          return cs16_player_command(self, cid, "jointeam 6", 0);
      } else if (cs_strcasecmp(m, "classselect_t") == 0 ||
                 cs_strcasecmp(m, "classselect_ct") == 0) {
        char sub[80];
        snprintf(sub, sizeof(sub), "joinclass %s", r);
        return cs16_player_command(self, cid, sub, 0);
      } else if (cs_strcasecmp(m, "buymenu") == 0 ||
                 strncmp(m, "buy_", 4) == 0) {
        return cs16_handle_menu_cmd(self, cid, m, r);
      }
    }
  }

  if (admin) {
    if (cs_strcasecmp(cmd, "map_restart") == 0 ||
        cs_strcasecmp(cmd, "restart") == 0 ||
        cs_strcasecmp(cmd, "sv_restart") == 0 ||
        cs_strcasecmp(cmd, "sv_restartround 1") == 0) {
      g->round_number = 0;
      g->escape_rounds_completed = 0;
      g->gt.round_number = 0;
      g->score_t = 0;
      g->score_ct = 0;
      cleanup_round_entities(g);
      for (int i = 0; i < MAX_CLIENTS; ++i) {
        g->clients[i].survived_round = 0;
        g->clients[i].flashbang_count = 0;
        g->clients[i].hegrenade_count = 0;
        g->clients[i].smokegrenade_count = 0;
      }
      start_round(g);
      if (!cs16_gt_check_start(&g->gt, g)) {
        g->gt.state = GS_ROUND_WAITING;
        g->round_phase = ROUND_FREEZE;
        g->round_number = 0;
        g->gt.round_number = 0;
        snprintf(g->banner_text, sizeof(g->banner_text),
                 "Waiting for players...");
      } else {
        goldsrc_gametype_set_state(&g->gt, GS_ROUND_FREEZE);
      }
      return 1;
    }

    if (strncmp(cmd, "g_gametype ", 11) == 0 ||
        strncmp(cmd, "gametype ", 9) == 0) {
      const char *mode_str = strchr(cmd, ' ') + 1;
      if (cs_strcasecmp(mode_str, "de") == 0)
        g->mode = MODE_DE;
      else if (cs_strcasecmp(mode_str, "cs") == 0)
        g->mode = MODE_CS;
      else if (cs_strcasecmp(mode_str, "as") == 0)
        g->mode = MODE_AS;
      else if (cs_strcasecmp(mode_str, "es") == 0)
        g->mode = MODE_ES;
      query_objectives_from_bsp(g);
      goldsrc_gametype_set_state(&g->gt, GS_ROUND_FREEZE);
      return 1;
    }

    if (cs_strcasecmp(cmd, "bot_add") == 0) {
      add_bot(g, 0);
      return 1;
    }
    if (cs_strcasecmp(cmd, "bot_add_t") == 0) {
      add_bot(g, 1);
      return 1;
    }
    if (cs_strcasecmp(cmd, "bot_add_ct") == 0) {
      add_bot(g, 2);
      return 1;
    }
    if (cs_strcasecmp(cmd, "bot_kick") == 0) {
      kick_all_bots(g);
      return 1;
    }
    if (strncmp(cmd, "bot_quota ", 10) == 0) {
      int q = atoi(cmd + 10);
      if (q < 0)
        q = 0;
      if (q > MAX_BOTS)
        q = MAX_BOTS;
      g->bot_quota = q;
      if (q == 0)
        kick_all_bots(g);
      while (g->num_bots < q) {
        if (!add_bot(g, 0))
          break;
      }
      return 1;
    }

  }

  /* Team selection commands */
  if (cs_strcasecmp(cmd, "chooseteam") == 0) {
    if (g->imp && g->imp->player_ui) {
      g->imp->player_ui(g->eng, cid, 1, "teamselect", NULL);
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "jointeam 5") == 0 ||
      cs_strcasecmp(cmd, "team_auto") == 0) {
    int count_t = 0, count_ct = 0;
    for (int i = 0; i < MAX_CLIENTS; ++i) {
      if (g->clients[i].active) {
        if (g->clients[i].team == 1)
          count_t++;
        else if (g->clients[i].team == 2)
          count_ct++;
      }
    }
    int pick = (count_t <= count_ct) ? 1 : 2; /* Equal count -> Terrorist */
    if (pick == 1)
      return cs16_player_command(self, cid, "jointeam 1", 0);
    else
      return cs16_player_command(self, cid, "jointeam 2", 0);
  }
  if (cs_strcasecmp(cmd, "jointeam 1") == 0 ||
      cs_strcasecmp(cmd, "team_t") == 0) {
    int counts[2];
    cs16_team_counts(g, counts);
    const int limit = g->imp && g->imp->cvar_int ? g->imp->cvar_int(g->eng, "mp_limitteams") : 0;
    if (!goldsrc_team_join_allowed(counts, g->clients[cid].team, 1, limit)) {
      if (g->imp && g->imp->print) g->imp->print(g->eng, "[CS16] That team is full.\n");
      return 1;
    }
    if (g->clients[cid].team > 0 && g->clients[cid].team != 1 && g->imp &&
        g->imp->cvar_int &&
        g->imp->cvar_int(g->eng, "mp_allow_teamchange") == 0 &&
        g->round_number > 1) {
      if (g->imp->print)
        g->imp->print(
            g->eng,
            "[CS16] Team switching is disabled by mp_allow_teamchange.\n");
      return 1;
    }
    g->clients[cid].team = 1;
    g->clients[cid].survived_round = 0;
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 0, "ui_team", "1");
    if (g->gt.state == GS_ROUND_WAITING) {
      goldsrc_gametype_set_state(&g->gt, GS_ROUND_FREEZE);
    }
    spawn_client_on_team(g, cid);
    apply_player_model(g, cid);
    if (g->imp && g->imp->player_ui) {
      g->imp->player_ui(g->eng, cid, 2, "teamselect", NULL);
      g->imp->player_ui(g->eng, cid, 2, "ingame", NULL);
      g->imp->player_ui(g->eng, cid, 1, "classselect_t", NULL);
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "jointeam 2") == 0 ||
      cs_strcasecmp(cmd, "team_ct") == 0) {
    int counts[2];
    cs16_team_counts(g, counts);
    const int limit = g->imp && g->imp->cvar_int ? g->imp->cvar_int(g->eng, "mp_limitteams") : 0;
    if (!goldsrc_team_join_allowed(counts, g->clients[cid].team, 2, limit)) {
      if (g->imp && g->imp->print) g->imp->print(g->eng, "[CS16] That team is full.\n");
      return 1;
    }
    if (g->clients[cid].team > 0 && g->clients[cid].team != 2 && g->imp &&
        g->imp->cvar_int &&
        g->imp->cvar_int(g->eng, "mp_allow_teamchange") == 0 &&
        g->round_number > 1) {
      if (g->imp->print)
        g->imp->print(
            g->eng,
            "[CS16] Team switching is disabled by mp_allow_teamchange.\n");
      return 1;
    }
    g->clients[cid].team = 2;
    g->clients[cid].survived_round = 0;
    if (g->imp && g->imp->player_ui)
      g->imp->player_ui(g->eng, cid, 0, "ui_team", "2");
    if (g->gt.state == GS_ROUND_WAITING) {
      goldsrc_gametype_set_state(&g->gt, GS_ROUND_FREEZE);
    }
    spawn_client_on_team(g, cid);
    apply_player_model(g, cid);
    if (g->imp && g->imp->player_ui) {
      g->imp->player_ui(g->eng, cid, 2, "teamselect", NULL);
      g->imp->player_ui(g->eng, cid, 2, "ingame", NULL);
      g->imp->player_ui(g->eng, cid, 1, "classselect_ct", NULL);
    }
    return 1;
  }
  if (cs_strcasecmp(cmd, "jointeam 6") == 0 ||
      cs_strcasecmp(cmd, "spectate") == 0) {
    g->clients[cid].team = 0;
    g->clients[cid].flashlight_on = 0;
    g->clients[cid].nvg_on = 0;
    g->clients[cid].has_nvg = 0;
    g->clients[cid].survived_round = 0;
    spawn_client_on_team(g, cid);
    if (g->imp && g->imp->player_ui) {
      g->imp->player_ui(g->eng, cid, 2, "teamselect", NULL);
      g->imp->player_ui(g->eng, cid, 2, "ingame", NULL);
      g->imp->player_ui(g->eng, cid, 2, "classselect_t", NULL);
      g->imp->player_ui(g->eng, cid, 2, "classselect_ct", NULL);
    }
    if (g->imp && g->imp->print)
      g->imp->print(g->eng, "[CS16] Entered Spectator Mode\n");
    return 1;
  }

  /* Class / Skin selection commands */
  if (strncmp(cmd, "joinclass ", 10) == 0) {
    if (g->clients[cid].team <= 0)
      return 1;
    int cls = atoi(cmd + 10);
    if (cls == 5)
      cls = (rand() % 4) + 1;
    if (cls >= 1 && cls <= 4) {
      g->clients[cid].class_id = cls;
      spawn_client_on_team(g, cid);
      apply_player_model(g, cid);
      if (g->imp && g->imp->player_ui) {
        g->imp->player_ui(g->eng, cid, 2, "teamselect", NULL);
        g->imp->player_ui(g->eng, cid, 2, "classselect_t", NULL);
        g->imp->player_ui(g->eng, cid, 2, "classselect_ct", NULL);
      }
      return 1;
    }
  }

  if (cs_strcasecmp(cmd, "flashlight") == 0 || cs_strcasecmp(cmd, "impulse 100") == 0) {
    CsClient *cl = &g->clients[cid];
    if (cl->team > 0 && !cl->is_dead && cl->flashlight_charge_ms > 0 &&
        (!g->imp || !g->imp->cvar_int || g->imp->cvar_int(g->eng, "mp_flashlight"))) {
      cl->flashlight_on = !cl->flashlight_on;
      update_client_hud(g, cid);
    }
    return 1;
  }

  if (cs_strcasecmp(cmd, "nightvision") == 0) {
    if (g->clients[cid].has_nvg && !g->clients[cid].is_dead && g->clients[cid].team > 0) {
      g->clients[cid].nvg_on = !g->clients[cid].nvg_on;
      update_client_hud(g, cid);
    }
    return 1;
  }

  /* Open Buy Menu */
  if (cs_strcasecmp(cmd, "buy") == 0 || cs_strcasecmp(cmd, "buymenu") == 0) {
    if (!client_in_buyzone(g, cid)) {
      if (g->imp && g->imp->print)
        g->imp->print(
            g->eng,
            "[CS16] You are outside the buy zone or buy time expired!\n");
      return 1;
    }
    if (g->imp && g->imp->player_ui) {
      g->clients[cid].was_can_buy = 1;
      g->imp->player_ui(g->eng, cid, 1, "buymenu", NULL);
    }
    return 1;
  }

  if (admin && cs_strcasecmp(cmd, "plant") == 0 && g->mode == MODE_DE &&
      !g->bomb_planted) {
    hxSGBotState pst;
    if (g->imp && g->imp->bot_state && g->imp->bot_state(g->eng, cid, &pst)) {
      hxSGAnimationInput anim;
      if (g->imp->animation_input &&
          g->imp->animation_input(g->eng, cid, &anim) && !anim.grounded) {
        return 1;
      }
      if (fabsf(pst.velocity[2]) > 20.0f) {
        return 1;
      }
      plant_bomb_at(g, cid, pst.origin);
    }
    return 1;
  }
  if (admin && cs_strcasecmp(cmd, "defuse") == 0 && g->mode == MODE_DE &&
      g->bomb_planted) {
    end_round(g, 2, "The bomb has been defused! Counter-Terrorists Win!");
    return 1;
  }

  /* Classic CS 1.6 Buy menu commands */
  if (strncmp(cmd, "buy ", 4) == 0) {
    if (g->clients[cid].is_vip) {
      if (g->imp && g->imp->print)
        g->imp->print(g->eng,
                      "[CS16] You are the VIP - you cannot buy weapons!\n");
      return 1;
    }
    if (!client_in_buyzone(g, cid)) {
      if (g->imp && g->imp->print)
        g->imp->print(
            g->eng,
            "[CS16] You are outside the buy zone or buy time expired!\n");
      return 1;
    }

    const char *w = cmd + 4;
    const int is_t = (g->clients[cid].team == 1);
    const char *alias = cs16_weapon_alias(w, is_t ? 1 : 2);
    if (alias)
      w = alias;

    CsClient *cl = &g->clients[cid];
    if (cs_strcasecmp(w, "autobuy") == 0) {
      const char *const weapons[] = {is_t ? "buy ak47" : "buy m4a1",
          is_t ? "buy galil" : "buy famas", "buy mp5",
          is_t ? "buy mac10" : "buy tmp"};
      for (size_t i = 0; !cl->primary_weap[0] && i < sizeof(weapons) / sizeof(weapons[0]); ++i)
        cs16_player_command(self, cid, weapons[i], 0);
      if (!cl->has_helmet && cl->money >= 1000)
        cs16_player_command(self, cid, "buy vesthelm", 0);
      else if (cl->armor < 100)
        cs16_player_command(self, cid, "buy vest", 0);
      if (cl->primary_weap[0])
        cs16_player_command(self, cid, "buy primammo", 0);
      if (!is_t && !cl->has_defuser && g->mode == MODE_DE)
        cs16_player_command(self, cid, "buy defuser", 0);
      return 1;
    }
    if (cs_strcasecmp(w, "rebuy") == 0) {
      const CsRebuy saved = cl->rebuy;
      char buy[48];
      if (saved.primary[0] && strcmp(saved.primary, cl->primary_weap) != 0) {
        snprintf(buy, sizeof(buy), "buy %s", saved.primary);
        cs16_player_command(self, cid, buy, 0);
      }
      if (saved.secondary[0] && strcmp(saved.secondary, cl->secondary_weap) != 0) {
        snprintf(buy, sizeof(buy), "buy %s", saved.secondary);
        cs16_player_command(self, cid, buy, 0);
      }
      if (saved.armor == 2 && (!cl->has_helmet || cl->armor < 100))
        cs16_player_command(self, cid, "buy vesthelm", 0);
      else if (saved.armor == 1 && cl->armor < 100)
        cs16_player_command(self, cid, "buy vest", 0);
      if (saved.defuser && !cl->has_defuser)
        cs16_player_command(self, cid, "buy defuser", 0);
      if (saved.nvg && !cl->has_nvg)
        cs16_player_command(self, cid, "buy nvgs", 0);
      for (int i = cl->flashbang_count; i < saved.grenades[CS16_NADE_FLASH]; ++i)
        cs16_player_command(self, cid, "buy flash", 0);
      if (saved.grenades[CS16_NADE_HE] && !cl->hegrenade_count)
        cs16_player_command(self, cid, "buy hegren", 0);
      if (saved.grenades[CS16_NADE_SMOKE] && !cl->smokegrenade_count)
        cs16_player_command(self, cid, "buy sgren", 0);
      for (int slot = 0; slot < 2; ++slot) {
        if (!g->imp || !g->imp->player_weapon || saved.ammo[slot] <= 0)
          continue;
        for (int attempt = 0; attempt < 3 &&
             g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK, slot, NULL, 0) < saved.ammo[slot];
             ++attempt)
          cs16_player_command(self, cid, slot == 0 ? "buy primammo" : "buy secammo", 0);
      }
      cl->rebuy = saved;
      return 1;
    }

    if (cs_strcasecmp(w, "shield") == 0) {
      if (!is_t && !cl->has_shield && !cl->primary_weap[0] && cl->money >= 2200 &&
          cs16_set_shield(g, cid, 1)) {
        cl->money -= 2200;
        cs16_push_buy_feed(g, cid, "sprites/hud/inv_shield.dds");
        close_buy_menus(g, cid);
      }
      return 1;
    }
    if (cs_strcasecmp(w, "kevlar") == 0 || cs_strcasecmp(w, "vest") == 0) {
      if (g->clients[cid].money >= 650) {
        g->clients[cid].money -= 650;
        g->clients[cid].armor = 100;
        cl->rebuy.armor = cl->has_helmet ? 2 : 1;
        cs16_push_buy_feed(g, cid, "sprites/hud/suit_full.dds");
        close_buy_menus(g, cid);
      }
      return 1;
    }
    if (cs_strcasecmp(w, "vesthelm") == 0) {
      if (g->clients[cid].money >= 1000) {
        g->clients[cid].money -= 1000;
        g->clients[cid].armor = 100;
        g->clients[cid].has_helmet = 1;
        cl->rebuy.armor = 2;
        cs16_push_buy_feed(g, cid, "sprites/hud/suithelmet_full.dds");
        close_buy_menus(g, cid);
      }
      return 1;
    }
    if (cs_strcasecmp(w, "defuser") == 0) {
      if (g->clients[cid].team == 2 && g->clients[cid].money >= 200) {
        g->clients[cid].money -= 200;
        g->clients[cid].has_defuser = 1;
        cl->rebuy.defuser = 1;
        cs16_push_buy_feed(g, cid, "sprites/hud/defuser.dds");
        close_buy_menus(g, cid);
      }
      return 1;
    }
    if (cs_strcasecmp(w, "nvgs") == 0 || cs_strcasecmp(w, "nightvision") == 0) {
      if (g->clients[cid].money >= 1250) {
        g->clients[cid].money -= 1250;
        g->clients[cid].has_nvg = 1;
        cl->rebuy.nvg = 1;
        close_buy_menus(g, cid);
      }
      return 1;
    }
    if (cs_strcasecmp(w, "primammo") == 0 || cs_strcasecmp(w, "secammo") == 0) {
      const int slot = cs_strcasecmp(w, "primammo") == 0 ? 0 : 1;
      const int price = slot == 0 ? 60 : 50;
      if (!g->imp || !g->imp->player_weapon || !g->imp->player_weapon_name ||
          cl->money < price)
        return 1;
      const Cs16Weapon *wp = cs16_weapon_find(
          cs_short_weapon(g->imp->player_weapon_name(g->eng, cid, slot)));
      if (wp && wp->mag > 0) {
        const int stock = g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK,
                                                slot, NULL, 0);
        const int limit = wp->mag * 3;
        if (stock >= 0 && stock < limit) {
          const int target = stock + wp->mag < limit ? stock + wp->mag : limit;
          if (g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, slot, NULL, target) > 0) {
            const int granted = g->imp->player_weapon(g->eng, cid, HX_WEAPON_GET_STOCK,
                                                       slot, NULL, 0);
            if (granted > stock) {
              cl->money -= price;
              if (slot == 0) cl->primary_stock = granted;
              else cl->secondary_stock = granted;
              cl->rebuy.ammo[slot] = granted;
            }
          }
        }
      }
      return 1;
    }

    const Cs16Weapon *wp = cs16_weapon_find(w);
    if (!wp)
      return 1;
    if (cl->has_shield && (wp->slot == 0 ||
                           (wp->slot == 1 && !cs16_shield_sidearm(wp->id)))) return 1;

    if (wp->slot == 3) {
      /* Grenade */
      int total_nades = g->clients[cid].flashbang_count +
                        g->clients[cid].hegrenade_count +
                        g->clients[cid].smokegrenade_count;
      if (total_nades >= 3)
        return 1;

      if (wp->nade == CS16_NADE_FLASH) {
        if (g->clients[cid].flashbang_count < 1 &&
            g->clients[cid].money >= wp->cost) {
          g->clients[cid].money -= wp->cost;
          g->clients[cid].flashbang_count++;
          cl->rebuy.grenades[CS16_NADE_FLASH] = cl->flashbang_count;
          cs16_give_weapon(g, cid, 3, "flashbang", g->clients[cid].flashbang_count);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, 3, "flashbang",
                                g->clients[cid].flashbang_count);
          snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
                   "flashbang");
          cs16_push_buy_feed(g, cid, "sprites/hud/inv_flashbang.dds");
          close_buy_menus(g, cid);
        }
      } else if (wp->nade == CS16_NADE_HE) {
        if (g->clients[cid].hegrenade_count < 1 &&
            g->clients[cid].money >= wp->cost) {
          g->clients[cid].money -= wp->cost;
          g->clients[cid].hegrenade_count = 1;
          cl->rebuy.grenades[CS16_NADE_HE] = 1;
          cs16_give_weapon(g, cid, 3, "hegrenade", 1);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, 3, "hegrenade",
                                1);
          snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
                   "hegrenade");
          cs16_push_buy_feed(g, cid, "sprites/hud/inv_hegrenade.dds");
          close_buy_menus(g, cid);
        }
      } else if (wp->nade == CS16_NADE_SMOKE) {
        if (g->clients[cid].smokegrenade_count < 1 &&
            g->clients[cid].money >= wp->cost) {
          g->clients[cid].money -= wp->cost;
          g->clients[cid].smokegrenade_count = 1;
          cl->rebuy.grenades[CS16_NADE_SMOKE] = 1;
          cs16_give_weapon(g, cid, 3, "smokegrenade", 1);
          g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, 3,
                                "smokegrenade", 1);
          snprintf(g->clients[cid].last_grenade, sizeof(g->clients[cid].last_grenade),
                   "smokegrenade");
          cs16_push_buy_feed(g, cid, "sprites/hud/inv_smokegrenade.dds");
          close_buy_menus(g, cid);
        }
      }
      return 1;
    }

    /* Firearms (slot 0 or 1) */
    if (g->clients[cid].money >= wp->cost) {
      g->clients[cid].money -= wp->cost;
      {
        char buy_icon[64];
        snprintf(buy_icon, sizeof(buy_icon), "sprites/hud/inv_%.40s.dds", wp->id);
        cs16_push_buy_feed(g, cid, buy_icon);
      }
      if (wp->slot == 0) {
        if (g->clients[cid].primary_weap[0] &&
            strcmp(g->clients[cid].primary_weap, wp->id) != 0) {
          float ppos[3] = {0};
          hxSGBotState pst;
          if (g->imp && g->imp->bot_state &&
              g->imp->bot_state(g->eng, cid, &pst)) {
            memcpy(ppos, pst.origin, sizeof(ppos));
          }
          cs16_spawn_dropped_item(g, 0, g->clients[cid].primary_weap,
                                  g->clients[cid].primary_clip,
                                  g->clients[cid].primary_stock, ppos, cid);
        }
        snprintf(g->clients[cid].primary_weap, sizeof(g->clients[cid].primary_weap),
                 "%s", wp->id);
        g->clients[cid].primary_clip = wp->mag;
        g->clients[cid].primary_stock = 0;
        cl->rebuy.ammo[0] = 0;
        snprintf(cl->rebuy.primary, sizeof(cl->rebuy.primary), "%s", wp->id);
      } else if (wp->slot == 1) {
        if (g->clients[cid].secondary_weap[0] &&
            strcmp(g->clients[cid].secondary_weap, wp->id) != 0) {
          float ppos[3] = {0};
          hxSGBotState pst;
          if (g->imp && g->imp->bot_state &&
              g->imp->bot_state(g->eng, cid, &pst)) {
            memcpy(ppos, pst.origin, sizeof(ppos));
          }
          cs16_spawn_dropped_item(g, 1, g->clients[cid].secondary_weap,
                                  g->clients[cid].secondary_clip,
                                  g->clients[cid].secondary_stock, ppos, cid);
        }
        snprintf(g->clients[cid].secondary_weap,
                 sizeof(g->clients[cid].secondary_weap), "%s", wp->id);
        g->clients[cid].secondary_clip = wp->mag;
        g->clients[cid].secondary_stock = 0;
        cl->rebuy.ammo[1] = 0;
        snprintf(cl->rebuy.secondary, sizeof(cl->rebuy.secondary), "%s", wp->id);
      }
      cs16_give_weapon(g, cid, wp->slot, wp->id, 1);
      if (cl->has_shield && wp->slot == 1) cs16_set_shield(g, cid, 1);
      else if (g->imp && g->imp->player_weapon) {
        g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, wp->slot, wp->id, 0);
      }
      close_buy_menus(g, cid);
    }
    return 1;
  }

  return 0;
}

static int cs16_console_command(hxServerGame *self, const char *cmd) {
  return cs16_player_command(self, 0, cmd, 1);
}

static int cs16_client_command(hxServerGame *self, int client_num,
                               const char *cmd) {
  return cs16_player_command(self, client_num, cmd, 0);
}

static void cs16_destroy(hxServerGame *self) { free(self); }

CS16_SG_EXPORT hxServerGame *helix_sgame_create(void) {
  Cs16SGame *g = (Cs16SGame *)calloc(1, sizeof(Cs16SGame));
  if (!g)
    return NULL;
  for (int i = 0; i < MAX_CLIENTS; ++i)
    g->corpse_entity[i] = -1;
  g->base.api_version = HELIX_SGAME_API_VERSION;
  g->base.init = cs16_init;
  g->base.shutdown = cs16_shutdown;
  g->base.run_frame = cs16_run_frame;
  g->base.client_connect = cs16_client_connect;
  g->base.client_disconnect = cs16_client_disconnect;
  g->base.client_begin = cs16_client_spawn;
  g->base.client_command = cs16_client_command;
  g->base.client_think = cs16_client_think;
  g->base.console_command = cs16_console_command;
  g->base.player_damage_detail = cs16_player_damage_detail;
  g->base.player_killed_detail = cs16_player_killed_detail;
  g->base.destroy = cs16_destroy;
  return &g->base;
}
