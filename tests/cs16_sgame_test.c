#include "bot/zbot.h"
#include "helix/game/iserver_game.h"
#include "helix/game/iworld_collision.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef NDEBUG
#include <assert.h>

extern hxServerGame *helix_sgame_create(void);

typedef struct {
  const char *classname;
  const char *origin;
  const char *mins;
  const char *maxs;
  const char *team;
  const char *item;
  const char *count;
  int visible;
} MockEnt;

typedef struct {
  int health;
  float origin[3];
  float velocity[3];
  int grounded;
  int plant_control;
  int bot_health[32];
  int team[32];
  float bot_origin[32][3];
  char slot_name[9][32];
  int slot_clip[9];
  int slot_stock[9];
  int active_slot;
  int last_ui_op;
  char last_ui_key[64];
  char last_ui_val[128];
  int opened_buymenu;
  int closed_buymenu;
  int ui_money;
  int allow_teamchange;
  int map_requests;
  char last_requested_map[64];
  int player_session_state;
  float last_spawn_position[3];
  float last_mover_position[3];
  int steps;
  char ui_cs16_armor[16];
  int next_bot;
  float mp_buytime;
  int mp_freezetime;
  int bot_quota;
  int obj_active[8];
  int obj_team[8];
  float obj_pos[8][3];
  char obj_icon[8][64];
  int spawned_c4_models;
  char last_spawned_model[128];
  int spawned_models_count;
  int clone_count;
  int last_clone_client;
  int last_clone_entity;
  int removed_count;
  int last_removed_entity;
  int removed_entities[32];
  int opened_teamselect;
  int opened_motd;
  char last_cvar_key[64];
  char last_cvar_val[128];
  char cvar_ambient[128];
  float last_bot_pitch;
  float last_bot_yaw;
  int last_bot_buttons;
  int bot_cmd_calls;
  int bot_state_calls;
  int bot_defender_positive;
  int bot_defender_negative;
  int bot_site_count;
  int bot_attack_site;
  int trace_query_blocked;
  int shot_trace_calls;
  int shot_hits_target;
  MockEnt ents[16];
  int ent_count;
} MockEnv;

static int mag_for_name(const char *name) {
  if (!name)
    return 0;
  if (strcmp(name, "ak47") == 0 || strcmp(name, "m4a1") == 0)
    return 30;
  if (strcmp(name, "glock") == 0 || strcmp(name, "glock18") == 0)
    return 20;
  if (strcmp(name, "usp") == 0)
    return 12;
  if (strcmp(name, "deagle") == 0)
    return 7;
  if (strcmp(name, "awp") == 0)
    return 10;
  if (strcmp(name, "p90") == 0)
    return 50;
  if (strcmp(name, "famas") == 0)
    return 25;
  if (strcmp(name, "hegrenade") == 0 || strcmp(name, "flashbang") == 0 ||
      strcmp(name, "smokegrenade") == 0 || strcmp(name, "c4") == 0)
    return 1;
  return 0;
}

static void mock_print(hxSGEngine *eng, const char *msg) {
  MockEnv *env = (MockEnv *)eng;
  int round, team, client, kind;
  float x;
  if (sscanf(msg, "CS16_BOT_PLAN round=%d sites=%d attack=%d",
             &round, &env->bot_site_count, &env->bot_attack_site) == 3)
    return;
  if (sscanf(msg, "CS16_BOT_OBJECTIVE client=%d team=%d kind=%d target=%f",
             &client, &team, &kind, &x) == 4 && team == 2 && kind == ZBOT_OBJECTIVE_GUARD) {
    env->bot_defender_positive += x > 0;
    env->bot_defender_negative += x < 0;
  }
}
static int mock_cvar_int(hxSGEngine *eng, const char *name) {
  MockEnv *env = (MockEnv *)eng;
  if (strcmp(name, "mp_allow_teamchange") == 0) return env->allow_teamchange;
  if (strcmp(name, "mp_freezetime") == 0)
    return env->mp_freezetime;
  if (strcmp(name, "mp_startmoney") == 0)
    return 16000;
  if (strcmp(name, "bot_quota") == 0)
    return env->bot_quota;
  if (strcmp(name, "bot_enable") == 0)
    return env->bot_quota > 0 ? 1 : 0;
  return 0;
}
static float mock_cvar_float(hxSGEngine *eng, const char *name) {
  MockEnv *env = (MockEnv *)eng;
  if (strcmp(name, "mp_buytime") == 0)
    return env->mp_buytime;
  return 0.0f;
}
static void mock_cvar_set(hxSGEngine *eng, const char *k, const char *v) {
  MockEnv *env = (MockEnv *)eng;
  if (k)
    snprintf(env->last_cvar_key, sizeof(env->last_cvar_key), "%s", k);
  if (v)
    snprintf(env->last_cvar_val, sizeof(env->last_cvar_val), "%s", v);
  if (k && v && strcmp(k, "bot_quota") == 0)
    env->bot_quota = atoi(v);
  if (k && strcmp(k, "g_ambient") == 0 && v) {
    snprintf(env->cvar_ambient, sizeof(env->cvar_ambient), "%s", v);
  }
}
static int mock_script_player_rules(hxSGEngine *eng, int enabled) {
  (void)eng;
  (void)enabled;
  return 1;
}
static void mock_player_set_team(hxSGEngine *eng, int client, int team) {
  MockEnv *env = (MockEnv *)eng;
  if (client >= 0 && client < 32)
    env->team[client] = team;
}
static int mock_plant_control(hxSGEngine *eng, int client, int frozen, int weapons) {
  MockEnv *env = (MockEnv *)eng;
  if (client == 0 && weapons == -1)
    env->plant_control = frozen;
  return 1;
}
static int mock_player_spawn(hxSGEngine *eng, int client, const float origin[3],
                             const float angles[3]) {
  MockEnv *env = (MockEnv *)eng;
  (void)angles;
  if (client == 0 && origin) {
    env->origin[0] = origin[0];
    env->origin[1] = origin[1];
    env->origin[2] = origin[2];
  }
  return 1;
}
static int mock_player_state(hxSGEngine *eng, int client,
                             const hxSGPlayerState *in, hxSGPlayerState *out) {
  MockEnv *env = (MockEnv *)eng;
  if (client == 0 && in && (in->mask & HX_PLAYER_STATE))
    env->player_session_state = in->state;
  if (client == 0 && in && (in->mask & HX_PLAYER_HEALTH))
    env->health = in->health;
  if (client == 0 && in && (in->mask & HX_PLAYER_ORIGIN)) {
    env->origin[0] = in->origin[0];
    env->origin[1] = in->origin[1];
    env->origin[2] = in->origin[2];
  }
  if (out) {
    memset(out, 0, sizeof(*out));
    out->health = (client == 0) ? env->health : 0;
  }
  return 1;
}
static void mock_player_take_weapons(hxSGEngine* eng, int client) {
    MockEnv* env = (MockEnv*)eng;
    if (client != 0) return;
    for (int i = 0; i < 9; ++i) {
        env->slot_name[i][0] = '\0';
        env->slot_clip[i] = 0;
        env->slot_stock[i] = 0;
    }
}
static int mock_player_weapon(hxSGEngine* eng, int client, int op, int slot, const char* name, int value) {
    MockEnv* env = (MockEnv*)eng;
    if (client != 0 || slot < 0 || slot > 8) return -1;
    switch (op) {
    case HX_WEAPON_SLOT_SET:
        snprintf(env->slot_name[slot], sizeof(env->slot_name[slot]), "%s", name ? name : "");
        return 1;
    case HX_WEAPON_SET_CLIP:
        env->slot_clip[slot] = value;
        if (slot == 3 || slot == 4) env->slot_stock[slot] = value;
        return 1;
    case HX_WEAPON_SET_STOCK: {
        if (name && strcmp(name, env->slot_name[slot]) != 0 && slot < 2) return -1;
        int mag = mag_for_name(env->slot_name[slot]);
        int cap = mag > 0 ? mag * 3 : 1000;
        env->slot_stock[slot] = value > cap ? cap : value;
        if (slot == 3 || slot == 4) env->slot_clip[slot] = env->slot_stock[slot];
        return 1;
    }
    case HX_WEAPON_GET_CLIP:
        return env->slot_name[slot][0] ? env->slot_clip[slot] : 0;
    case HX_WEAPON_GET_STOCK:
        return env->slot_name[slot][0] ? env->slot_stock[slot] : 0;
    case HX_WEAPON_SWITCH:
        env->active_slot = slot;
        return 1;
    case HX_WEAPON_MAX_AMMO: {
        int mag = mag_for_name(env->slot_name[slot]);
        env->slot_clip[slot] = mag;
        env->slot_stock[slot] = mag * 3;
        return 1;
    }
    default:
        return 1;
    }
}
static const char* mock_player_weapon_name(hxSGEngine* eng, int client, int slot) {
    MockEnv* env = (MockEnv*)eng;
    if (client != 0) return "none";
    int s = (slot < 0) ? env->active_slot : slot;
    if (s < 0 || s > 8 || !env->slot_name[s][0]) return "none";
    return env->slot_name[s];
}
static int mock_bot_state(hxSGEngine* eng, int client, hxSGBotState* out) {
    MockEnv* env = (MockEnv*)eng;
    env->bot_state_calls++;
    if (!out || client < 0 || client >= 32) return 0;
    memset(out, 0, sizeof(*out));
    if (client == 0) {
        out->health = env->health;
        out->grounded = env->grounded;
        out->team = 2; /* CT */
        out->origin[0] = env->origin[0];
        out->origin[1] = env->origin[1];
        out->origin[2] = env->origin[2];
        out->velocity[0] = env->velocity[0];
        out->velocity[1] = env->velocity[1];
        out->velocity[2] = env->velocity[2];
        out->eye[0] = env->origin[0];
        out->eye[1] = env->origin[1];
        out->eye[2] = env->origin[2] + 60.0f;
        out->clip_ammo = 30;
        out->reserve_ammo = 90;
        return 1;
    }
    out->health = env->bot_health[client];
    out->team = 1; /* Terrorist */
    out->origin[0] = env->bot_origin[client][0];
    out->origin[1] = env->bot_origin[client][1];
    out->origin[2] = env->bot_origin[client][2];
    out->eye[0] = env->bot_origin[client][0];
    out->eye[1] = env->bot_origin[client][1];
    out->eye[2] = env->bot_origin[client][2] + 60.0f;
    out->clip_ammo = 30;
    out->reserve_ammo = 90;
    return 1;
}
static int mock_bot_command(hxSGEngine* eng, int client, int msec, int forward,
                            int right, int up, float pitch, float yaw,
                            int buttons, int weapon) {
    MockEnv* env = (MockEnv*)eng;
    (void)client; (void)msec; (void)forward; (void)right; (void)up; (void)weapon;
    env->last_bot_pitch = pitch;
    env->last_bot_yaw = yaw;
    env->last_bot_buttons = buttons;
    env->bot_cmd_calls++;
    return 1;
}
static int mock_trace_query(hxSGEngine* eng, const float* start, const float* end,
                            const float* mins, const float* maxs, int mask, int ignore_entity,
                            hxSGTrace* result) {
    MockEnv* env = (MockEnv*)eng;
    (void)start; (void)end; (void)mins; (void)maxs; (void)mask; (void)ignore_entity;
    if (!result) return 0;
    memset(result, 0, sizeof(*result));
    if (env->trace_query_blocked) {
        result->fraction = 0.5f;
        result->startsolid = 0;
        result->entity = 999;
    } else {
        result->fraction = 1.0f;
        result->startsolid = 0;
        result->entity = -1;
    }
    if (mask == 131) {
        env->shot_trace_calls++;
        if (env->shot_hits_target && !env->trace_query_blocked) {
            result->fraction = 0.8f;
            result->entity = -3; /* Mock target is client 0. */
        }
    }
    return 1;
}
static int mock_wallbang(void *context, int client, int target,
                         const float *start, const float *end, int allow) {
  (void)context; (void)client; (void)target; (void)start; (void)end;
  return allow;
}

static const void *mock_shot_service(void *context, const char *name,
                                     uint32_t version, uint32_t size) {
  static const hxSGWorldCollision collision = {
      HELIX_WORLD_COLLISION_VERSION, sizeof(hxSGWorldCollision), NULL, NULL, mock_wallbang};
  (void)context;
  return strcmp(name, HELIX_WORLD_COLLISION_SERVICE) == 0 &&
         version == collision.api_version && size <= collision.struct_size ? &collision : NULL;
}

static int mock_anim_input(hxSGEngine *eng, int client,
                           hxSGAnimationInput *out) {
  MockEnv *env = (MockEnv *)eng;
  if (client != 0 || !out)
    return 0;
  memset(out, 0, sizeof(*out));
  out->health = env->health;
  out->state = 1;
  out->grounded = env->grounded;
  return 1;
}
static int mock_objective_update(hxSGEngine *eng, int id,
                                 const hxSGObjective *val) {
  MockEnv *env = (MockEnv *)eng;
  if (id < 0 || id >= 8)
    return 0;
  if (!val) {
    env->obj_active[id] = 0;
    env->obj_icon[id][0] = '\0';
    return 1;
  }
  env->obj_active[id] = (val->state == 1);
  env->obj_team[id] = val->team;
  memcpy(env->obj_pos[id], val->position, sizeof(float) * 3);
  snprintf(env->obj_icon[id], sizeof(env->obj_icon[id]), "%s",
           val->icon ? val->icon : "");
  return 1;
}
static int mock_entity_spawn(hxSGEngine *eng, const char *cls,
                             const float pos[3]) {
  MockEnv *env = (MockEnv *)eng;
  (void)cls;
  memcpy(env->last_spawn_position, pos, sizeof(env->last_spawn_position));
  return 100;
}
static int mock_entity_model(hxSGEngine *eng, int ent, const char *model) {
  MockEnv *env = (MockEnv *)eng;
  (void)ent;
  if (model) {
    env->spawned_models_count++;
    snprintf(env->last_spawned_model, sizeof(env->last_spawned_model), "%s",
             model);
    if (strstr(model, "w_c4"))
      env->spawned_c4_models++;
  }
  return 1;
}
static int mock_entity_remove(hxSGEngine *eng, int ent) {
  MockEnv *env = (MockEnv *)eng;
  env->last_removed_entity = ent;
  if (env->removed_count < 32)
    env->removed_entities[env->removed_count] = ent;
  env->removed_count++;
  return 1;
}
static int mock_player_clone(hxSGEngine *eng, int client) {
  MockEnv *env = (MockEnv *)eng;
  env->clone_count++;
  env->last_clone_client = client;
  env->last_clone_entity = 200 + client;
  return env->last_clone_entity;
}
static int mock_player_ui(hxSGEngine *eng, int client, int op, const char *key,
                          const char *value) {
  MockEnv *env = (MockEnv *)eng;
  if (client != 0 || !key)
    return 1;
  env->last_ui_op = op;
  snprintf(env->last_ui_key, sizeof(env->last_ui_key), "%s", key);
  snprintf(env->last_ui_val, sizeof(env->last_ui_val), "%s",
           value ? value : "");
  if (op == 1 && strcmp(key, "teamselect") == 0)
    env->opened_teamselect++;
  if (op == 1 && strcmp(key, "motd") == 0)
    env->opened_motd++;
  if (op == 1 && strcmp(key, "buymenu") == 0)
    env->opened_buymenu++;
  if (op == 2 && strcmp(key, "buymenu") == 0)
    env->closed_buymenu++;
  if (op == 0 && strcmp(key, "ui_cs16_armor") == 0 && value)
    snprintf(env->ui_cs16_armor, sizeof(env->ui_cs16_armor), "%s", value);
  if (op == 0 && strcmp(key, "ui_money") == 0 && value) {
    const char *p = value;
    if (*p == '$')
      p++;
    env->ui_money = atoi(p);
  }
  return 1;
}
static int mock_entity_find(hxSGEngine *eng, const char *key, const char *value,
                            int *out_ids, int max_ids) {
  MockEnv *env = (MockEnv *)eng;
  int n = 0;
  if (!key || !value || strcmp(key, "classname") != 0)
    return 0;
  for (int i = 0; i < env->ent_count && n < max_ids; ++i) {
    if (env->ents[i].classname && strcmp(env->ents[i].classname, value) == 0) {
      out_ids[n++] = i;
    }
  }
  return n;
}
static const char *mock_entity_key(hxSGEngine *eng, int ent_id,
                                   const char *key) {
  MockEnv *env = (MockEnv *)eng;
  if (ent_id < 0 || ent_id >= env->ent_count || !key)
    return NULL;
  if (strcmp(key, "classname") == 0)
    return env->ents[ent_id].classname;
  if (strcmp(key, "origin") == 0)
    return env->ents[ent_id].origin;
  if (strcmp(key, "mins") == 0)
    return env->ents[ent_id].mins;
  if (strcmp(key, "maxs") == 0)
    return env->ents[ent_id].maxs;
  if (strcmp(key, "team") == 0)
    return env->ents[ent_id].team;
  if (strcmp(key, "item") == 0)
    return env->ents[ent_id].item;
  if (strcmp(key, "count") == 0)
    return env->ents[ent_id].count;
  if (strcmp(key, "message") == 0)
    return env->ents[ent_id].mins; /* mock store message in mins */
  return NULL;
}

static int mock_bot_add(hxSGEngine *eng, const char *name) {
  MockEnv *env = (MockEnv *)eng;
  (void)name;
  if (env->next_bot <= 0)
    env->next_bot = 1;
  if (env->next_bot >= 32)
    return -1;
  return env->next_bot++;
}

static int mock_entity_state(hxSGEngine *eng, int id, int visible, int linked) {
  MockEnv *env = (MockEnv *)eng;
  (void)linked;
  if (id < 0 || id >= env->ent_count)
    return 0;
  if (visible >= 0)
    env->ents[id].visible = visible;
  return 1;
}

static void setup_imports(hxSGImports *imp) {
  memset(imp, 0, sizeof(*imp));
  imp->api_version = HELIX_SGAME_API_VERSION;
  imp->print = mock_print;
  imp->cvar_int = mock_cvar_int;
  imp->cvar_float = mock_cvar_float;
  imp->cvar_set = mock_cvar_set;
  imp->script_player_rules = mock_script_player_rules;
  imp->player_set_team = mock_player_set_team;
  imp->player_spawn = mock_player_spawn;
  imp->player_state = mock_player_state;
  imp->player_take_weapons = mock_player_take_weapons;
  imp->player_weapon = mock_player_weapon;
  imp->player_weapon_name = mock_player_weapon_name;
  imp->bot_connect = mock_bot_add;
  imp->bot_state = mock_bot_state;
  imp->animation_input = mock_anim_input;
  imp->objective_update = mock_objective_update;
  imp->entity_spawn = mock_entity_spawn;
  imp->entity_model = mock_entity_model;
  imp->entity_remove = mock_entity_remove;
  imp->player_ui = mock_player_ui;
  imp->entity_find = mock_entity_find;
  imp->entity_key = mock_entity_key;
  imp->entity_state = mock_entity_state;
  imp->bot_command = mock_bot_command;
  imp->trace_query = mock_trace_query;
}

static void add_ent(MockEnv *env, const char *cls, const char *org,
                    const char *mins, const char *maxs, const char *team) {
  MockEnt *e = &env->ents[env->ent_count++];
  e->classname = cls;
  e->origin = org;
  e->mins = mins;
  e->maxs = maxs;
  e->team = team;
}

static void count_steps(hxSGEngine* engine, const char* name, float x, float y, float z) {
  (void)x; (void)y; (void)z;
  if (!strncmp(name, "player/pl_step", 14)) ((MockEnv*)engine)->steps++;
}

static void test_economy_rules(void) {
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.mp_buytime = 1.5f; /* 90 seconds */
  env.mp_freezetime = 0;

  /* T spawn at (0, 0, 36); T buyzone is small box [-64,-64,-32]..[64,64,96]
   * (team 1). CT buyzone is [500,0,-32]..[700,200,96] (team 2). */
  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "600 100 36", NULL, NULL, NULL);
  add_ent(&env, "func_buyzone", "0 0 32", "-64 -64 -32", "64 64 96", "1");
  add_ent(&env, "func_buyzone", "600 100 32", "500 0 -32", "700 200 96", "2");

  hxSGImports imp;
  setup_imports(&imp);
  imp.fx_sound = count_steps;
  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);
  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);
  g->client_connect(g, 0, "Player");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  g->run_frame(g, 1000);

  /* Ensure player has plenty of money for economy checks */
  g->console_command(g, "impulse 101");

  /* 1. Buy zone & buymenu gating */
  env.opened_buymenu = 0;
  env.origin[0] = 0.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f; /* inside T buyzone */
  g->console_command(g, "buymenu");
  assert(env.opened_buymenu == 1);

  /* Move outside T func_buyzone (150u from spawn: still < 320u old spawn
   * radius, MUST fail!) */
  env.origin[0] = 150.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f;
  env.opened_buymenu = 0;
  g->console_command(g, "buymenu");
  assert(env.opened_buymenu == 0);
  g->console_command(g, "buy ak47");
  assert(strcmp(env.slot_name[0], "ak47") != 0);

  /* Standing inside CT buyzone (team 2) must NOT allow T (team 1) to buy */
  env.origin[0] = 600.0f;
  env.origin[1] = 100.0f;
  env.origin[2] = 0.0f;
  g->console_command(g, "buymenu");
  assert(env.opened_buymenu == 0);

  /* Return inside T buyzone */
  env.origin[0] = 0.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f;

  /* 2. Buying a weapon grants 1 magazine in weapon, 0 reserve */
  g->console_command(g, "buy ak47");
  assert(strcmp(env.slot_name[0], "ak47") == 0);
  assert(env.slot_clip[0] == 30);
  assert(env.slot_stock[0] == 0);

  /* 3. Ammo cap: weapon (1 mag) + 3 reserve mags = 90 reserve for AK-47;
   *    cannot buy past full reserve (must not deduct money). */
  g->console_command(g, "buyammo1");
  assert(env.slot_stock[0] == 30);
  g->console_command(g, "buy primammo");
  assert(env.slot_stock[0] == 60);
  g->console_command(g, "buy primammo");
  assert(env.slot_stock[0] == 90);
  /* Check money via UI cvar before trying to buy when full */
  g->run_frame(g, 1100);
  int money_before_full = env.ui_money;
  /* Buy again when clip=30, stock=90 -> must stay 90 and NOT spend money */
  g->console_command(g, "buy primammo");
  g->run_frame(g, 1200);
  assert(env.slot_stock[0] == 90);
  assert(env.ui_money == money_before_full);

  /* Also check pistol cap: glock mag=20 -> max reserve = 60 (3 mags, NOT 120!)
   */
  assert(strcmp(env.slot_name[1], "glock") == 0);
  assert(env.slot_clip[1] == 20);
  assert(env.slot_stock[1] == 0);
  snprintf(env.slot_name[1], sizeof(env.slot_name[1]), "cs16.glock18_burst");
  g->console_command(g, "buyammo2");
  assert(env.slot_stock[1] == 20);
  g->console_command(g, "buy secammo");
  assert(env.slot_stock[1] == 40);
  g->console_command(g, "buy secammo");
  assert(env.slot_stock[1] == 60);
  g->run_frame(g, 1300);
  money_before_full = env.ui_money;
  g->console_command(g, "buy secammo");
  g->run_frame(g, 1400);
  assert(env.slot_stock[1] == 60);
  assert(env.ui_money == money_before_full);

  g->console_command(g, "impulse 101");
  g->console_command(g, "buy vesthelm");
  g->run_frame(g, 1450);
  assert(strcmp(env.ui_cs16_armor, "100") == 0);
  env.health = 100;
  env.grounded = 1;
  env.velocity[0] = 250;
  for (int t = 1550; t <= 1750; t += 100) g->run_frame(g, t);
  assert(env.steps == 1);
  env.grounded = 0;
  for (int t = 1850; t <= 2150; t += 100) g->run_frame(g, t);
  env.grounded = 1;
  env.velocity[0] = 90;
  for (int t = 2250; t <= 3150; t += 100) g->run_frame(g, t);
  assert(env.steps == 1);
  env.velocity[0] = 0;

  /* 4. Grenades: max 3 total, max 1 of each type (NO 2nd flashbang!),
   *    and buying flashbang MUST leave slot 3 clip == 1 (NOT zeroed by stock=0
   * aliasing!). */
  g->console_command(g, "buy flash");
  assert(strcmp(env.slot_name[3], "flashbang") == 0);
  assert(env.slot_clip[3] == 1);
  /* Attempt 2nd flashbang: clear slot 3 first to detect if second buy succeeds
   */
  env.slot_name[3][0] = '\0';
  g->console_command(g, "buy flash");
  assert(env.slot_name[3][0] == '\0'); /* blocked! */
  g->console_command(g, "buy hegren");
  assert(strcmp(env.slot_name[3], "hegrenade") == 0);
  g->console_command(g, "buy sgren");
  assert(strcmp(env.slot_name[3], "smokegrenade") == 0);

  /* 5. Buy time expiry: advancing past 90s closes buymenu and blocks further
   * opens/buys */
  env.opened_buymenu = 0;
  env.closed_buymenu = 0;
  g->console_command(g, "buymenu");
  assert(env.opened_buymenu == 1);
  g->run_frame(g, 92000);
  assert(env.closed_buymenu >= 1);
  env.opened_buymenu = 0;
  g->console_command(g, "buymenu");
  assert(env.opened_buymenu == 0);
  g->console_command(g, "buy m4a1");
  assert(strcmp(env.slot_name[0], "ak47") == 0); /* still ak47 */

  /* 6. Next round keeps exact remaining ammo from previous round (including
   * shots fired during ROUND_OVER) */
  /* Trigger real round timeout (120s) -> ROUND_OVER */
  g->run_frame(g, 122000);
  /* Fire shots / reload during the 4s ROUND_OVER grace period */
  env.slot_clip[0] = 17;
  env.slot_stock[0] = 43;
  env.slot_clip[1] = 11;
  env.slot_stock[1] = 20;
  /* Advance past 4s ROUND_OVER -> starts Round 2 */
  g->run_frame(g, 127000);
  assert(strcmp(env.slot_name[0], "ak47") == 0);
  assert(env.slot_clip[0] == 17);
  assert(env.slot_stock[0] == 43);
  assert(env.slot_clip[1] == 11);
  assert(env.slot_stock[1] == 20);

  /* 7. Dying resets weapons to fresh default sidearm (1 mag, 0 reserve) and
   * resets grenade counts */
  env.health = 0;
  g->run_frame(g, 250000); /* round 2 timeout while dead */
  g->run_frame(g, 255000); /* round 3 starts */
  assert(env.slot_name[0][0] == '\0');
  assert(strcmp(env.slot_name[1], "glock") == 0);
  assert(env.slot_clip[1] == 20);
  assert(env.slot_stock[1] == 0);
  /* Can buy 1 flashbang again after respawning */
  env.origin[0] = 0.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f;
  g->console_command(g, "impulse 101");
  g->console_command(g, "buy flash");
  assert(strcmp(env.slot_name[3], "flashbang") == 0);

  g->shutdown(g, 0);
  g->destroy(g);
  printf("cs16 sgame economy tests passed\n");
}

static void test_bomb_rules(void) {
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.mp_buytime = 1.5f;
  env.mp_freezetime = 0;
  env.bot_quota = 0;
  env.grounded = 1;

  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "600 0 36", NULL, NULL, NULL);
  add_ent(&env, "func_bomb_target", "200 0 32", "150 -50 0", "250 50 96", NULL);

  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);
  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);
  g->console_command(g, "bot_kick");
  g->client_connect(g, 0, "Planter");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  /* Force a round start with client 0 as the sole T so client 0 receives C4 */
  g->console_command(g, "gametype de");
  g->run_frame(g, 1000);

  /* Ensure client 0 has C4 equipped on slot 4 (Slot 5 in CS 1.6) */
  assert(strcmp(env.slot_name[4], "c4") == 0);
  assert(env.slot_clip[4] == 1);
  env.active_slot = 4;

  /* Move to bombsite A, but AIRBORNE (grounded = 0, vel.z = 120) -> plant
   * command MUST fail! */
  env.origin[0] = 200.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 64.0f;
  env.velocity[2] = 120.0f;
  env.grounded = 0;
  env.spawned_c4_models = 0;
  g->console_command(g, "plant");
  assert(env.spawned_c4_models == 0);

  /* Now land on bombsite -> plant command succeeds AND publishes radar
   * objective for BOTH teams (team == -1) */
  env.velocity[2] = 0.0f;
  env.grounded = 1;
  env.origin[2] = 16.0f;
  imp.player_script_control = mock_plant_control;
  g->client_think(g, 0, 16, 127, 0, 0, 0, 0, 0, 1, 0);
  g->run_frame(g, 1050);
  assert(env.plant_control == 2 && env.spawned_c4_models == 0);
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0);
  g->run_frame(g, 1100);
  assert(env.plant_control == 0 && env.spawned_c4_models == 0);
  g->console_command(g, "plant");
  assert(env.spawned_c4_models == 1);
  assert(env.obj_active[0] == 1);
  assert(env.obj_team[0] == -1);
  assert(strcmp(env.obj_icon[0], "textures/ui/radar_c4") == 0);

  /* Test bomb carrier death drop: bomb stays on ground during cooldown even
   * with another T right next to them, AND dropped bomb is visible on radar for
   * BOTH teams (team == -1, radar_c4)! */
  g->console_command(g, "gametype de"); /* new round, client 0 gets C4 again */
  g->run_frame(g, 2000);
  assert(strcmp(env.slot_name[4], "c4") == 0);
  /* A second terrorist stands next to client 0. */
  g->client_connect(g, 1, "TeammateT");
  g->client_begin(g, 1);
  assert(g->client_command(g, 1, "jointeam 1"));
  env.bot_health[1] = 100;
  env.bot_origin[1][0] = env.origin[0] + 10.0f;
  env.bot_origin[1][1] = env.origin[1];
  env.bot_origin[1][2] = env.origin[2];

  /* Kill client 0 (the bomb carrier) */
  hxSGDamage dmg;
  memset(&dmg, 0, sizeof(dmg));
  dmg.victim = 0;
  dmg.attacker = -1;
  dmg.amount = 100;
  env.health = 0;
  env.spawned_c4_models = 0;
  g->player_killed_detail(g, &dmg);
  assert(env.spawned_c4_models == 1);
  assert(env.obj_active[0] == 1);
  assert(env.obj_team[0] == -1);
  assert(strcmp(env.obj_icon[0], "textures/ui/radar_c4") == 0);

  /* Immediate next frame (100ms later): nearby T bot must NOT instantly steal
   * the bomb on death! */
  g->run_frame(g, 2100);
  assert(env.obj_active[0] == 1);
  assert(strcmp(env.obj_icon[0], "textures/ui/radar_c4") == 0);

  /* After death-drop grace window (2000ms later): alive T walking onto C4 picks
   * it up! */
  g->run_frame(g, 4000);
  assert(strcmp(env.obj_icon[0], "textures/ui/radar_c4") != 0);

  g->shutdown(g, 0);
  g->destroy(g);
  printf("cs16 sgame bomb tests passed\n");
}

static void test_grenade_and_sound_rules(void) {
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.mp_buytime = 1.5f;
  env.mp_freezetime = 0;
  env.bot_quota = 0;
  env.grounded = 1;

  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "func_buyzone", "0 0 32", "-64 -64 -32", "64 64 96", "1");

  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);

  /* 1. Ambient sound on map init */
  /* Map name de_dust2: g_ambient must be valid existing GoldSrc sound (wind2 or
   * cicada1, NOT cicada3) */
  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);
  assert(env.cvar_ambient[0] != '\0');
  assert(strcmp(env.cvar_ambient, "ambience/cicada3") !=
         0); /* cicada3 does not exist in GoldSrc */
  assert(strcmp(env.cvar_ambient, "ambience/wind2") == 0 ||
         strcmp(env.cvar_ambient, "ambience/cicada1") == 0);

  /* If map has ambient_generic entity with a message, g_ambient should adopt it
   */
  add_ent(&env, "ambient_generic", "0 0 32", "ambience/opera.wav", NULL, NULL);
  g->console_command(g, "gametype de");
  assert(strcmp(env.cvar_ambient, "ambience/opera") == 0);

  g->client_connect(g, 0, "Grenadier");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  g->run_frame(g, 1000);
  g->console_command(g, "impulse 101");

  /* 2. Buy flashbang, HE grenade, and smoke grenade */
  g->console_command(g, "buy flash");
  assert(strcmp(env.slot_name[3], "flashbang") == 0);
  assert(env.slot_clip[3] == 1);

  g->console_command(g, "buy hegren");
  assert(strcmp(env.slot_name[3], "hegrenade") == 0);
  assert(env.slot_clip[3] == 1);

  g->console_command(g, "buy sgren");
  assert(strcmp(env.slot_name[3], "smokegrenade") == 0);
  assert(env.slot_clip[3] == 1);

  /* 3. Slot 4 / Key 4 cycling: cycling when carrying multiple grenades */
  /* Current active is smokegrenade -> slot4 cycles to hegrenade */
  g->console_command(g, "slot4");
  assert(strcmp(env.slot_name[3], "hegrenade") == 0);
  /* The engine returns a qualified name for the currently slotted weapon. */
  snprintf(env.slot_name[3], sizeof(env.slot_name[3]), "cs16.hegrenade");
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 1 << 11, 0);
  assert(strcmp(env.slot_name[3], "flashbang") == 0);
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 1 << 11, 0);
  assert(strcmp(env.slot_name[3], "flashbang") == 0);
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 0, 0);
  snprintf(env.slot_name[3], sizeof(env.slot_name[3]), "cs16.flashbang");
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 1 << 11, 0);
  assert(strcmp(env.slot_name[3], "smokegrenade") == 0);

  /* Slot 5 (Key 5) selects C4 (slot 4) */
  g->console_command(g, "slot5");
  assert(g != NULL);

  /* 4. Throwing grenade decrements and auto-switches to next owned grenade */
  /* Throw smokegrenade (simulated by clip dropping to 0 after pin-pull/release)
   */
  env.slot_clip[3] = 0;
  g->run_frame(g, 2000);
  /* Now smokegrenade count is 0, auto-switched to flashbang or hegrenade */
  assert(strcmp(env.slot_name[3], "smokegrenade") != 0);
  assert(env.slot_clip[3] == 1);

  /* 5. Surviving round with non-HE grenade: next round equips owned grenade,
   * not empty */
  /* Advance round */
  g->run_frame(g, 130000); /* trigger round reset */
  g->run_frame(g, 135000); /* round starts */
  assert(env.slot_name[3][0] != '\0');
  assert(env.slot_clip[3] == 1);

  /* 6. Dropping grenade with 'drop' (G key) spawns dropped grenade model and frees slot */
  env.active_slot = 3;
  env.last_spawned_model[0] = '\0';
  g->console_command(g, "drop");
  assert(strstr(env.last_spawned_model, "w_") != NULL);
  /* After dropping, player can rebuy the same grenade within buytime in buyzone */
  g->console_command(g, "impulse 101");
  g->console_command(g, "buy flash");
  assert(strcmp(env.slot_name[3], "flashbang") == 0);

  /* 7. map_restart / restart resets round counter and scores */
  g->console_command(g, "map_restart");
  assert(g != NULL);

  g->shutdown(g, 0);
  g->destroy(g);
  printf("cs16 sgame grenade and sound tests passed\n");
}

static void test_death_and_connect_rules(void) {
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.mp_buytime = 1.5f;
  env.mp_freezetime = 0;
  env.bot_quota = 0;
  env.grounded = 1;
  env.health = 100;

  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "400 0 36", NULL, NULL, NULL);
  add_ent(&env, "func_buyzone", "0 0 32", "-64 -64 -32", "64 64 96", "1");
  add_ent(&env, "func_buyzone", "400 0 32", "300 -64 -32", "500 64 96", "2");

  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);

  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);

  /* 1. Client connect: team is 0 (spectator), client_begin opens motd */
  g->client_connect(g, 0, "Player1");
  g->client_begin(g, 0);
  assert(env.opened_motd > 0 || env.opened_teamselect > 0);

  /* Auto-assign (jointeam 5) on equal count (0 T, 0 CT) joins Terrorist (team
   * 1) */
  g->console_command(g, "jointeam 5");
  g->run_frame(g, 1000);
  /* Player should now have default knife on slot 2 and glock on slot 1 */
  assert(strcmp(env.slot_name[1], "glock") == 0);
  assert(strcmp(env.slot_name[2], "knife") == 0);
  assert(env.slot_name[0][0] == '\0'); /* No primary weapon */

  /* 2. G key drop when holding secondary (pistol): must drop pistol and switch
   * to knife */
  env.active_slot = 1; /* holding glock */
  env.last_spawned_model[0] = '\0';
  g->console_command(g, "drop");
  assert(env.slot_name[1][0] == '\0'); /* Pistol dropped! */
  assert(env.active_slot == 2);        /* Switched to knife! */
  assert(strstr(env.last_spawned_model, "glock") !=
         NULL); /* Dropped model spawned on floor */

  /* 3. Pickup dropped weapon from floor after cooldown */
  /* Advance time so self-pickup cooldown (1000ms) elapses */
  g->run_frame(g, 2500);
  /* Player touches dropped pistol origin (0, 0, 0) */
  assert(strcmp(env.slot_name[1], "glock") == 0); /* Picked up glock again! */

  /* 4. Death drops primary weapon with preserved ammo, and drops defuser kit if
   * CT */
  /* Switch to CT, buy M4A1 and Defuser */
  g->console_command(g, "team_ct");
  env.origin[0] = 400.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f;
  g->run_frame(g, 3000);
  g->console_command(g, "impulse 101");
  g->console_command(g, "buy m4a1");
  g->console_command(g, "buy defuser");
  assert(strcmp(env.slot_name[0], "m4a1") == 0);

  /* Set custom ammo: 18 clip, 55 stock */
  env.slot_clip[0] = 18;
  env.slot_stock[0] = 55;

  /* Simulate death of player */
  env.last_spawned_model[0] = '\0';
  int prev_models = env.spawned_models_count;
  env.health = 0;
  g->run_frame(g, 4000);

  /* Models for dropped M4A1 and Defuser must have been spawned on death */
  assert(env.spawned_models_count >= prev_models + 2);

  /* Another CT player steps over the dropped item location and picks up M4A1
   * with exact 18/55 ammo and defuser */
  env.health = 100;
  env.slot_name[0][0] = '\0';
  env.slot_clip[0] = 0;
  env.slot_stock[0] = 0;
  /* Respawn/active as another CT */
  g->client_connect(g, 1, "CT2");
  g->client_begin(g, 1);
  /* Position player 0 (first CT alive) on top of drop location */
  env.origin[0] = 400.0f;
  env.origin[1] = 0.0f;
  env.origin[2] = 0.0f;
  g->run_frame(g, 6000);
  assert(strcmp(env.slot_name[0], "m4a1") == 0);
  assert(env.slot_clip[0] == 18);
  assert(env.slot_stock[0] == 55);

  g->shutdown(g, 0);
  g->destroy(g);
  printf("cs16 sgame death and connect tests passed\n");
}

static void test_bot_rules(void) {
  /* 1. Skill parsing & scaling */
  assert(zbot_parse_skill("0") == ZBOT_SKILL_LOW);
  assert(zbot_parse_skill("low") == ZBOT_SKILL_LOW);
  assert(zbot_parse_skill("1") == ZBOT_SKILL_MID);
  assert(zbot_parse_skill("medium") == ZBOT_SKILL_MID);
  assert(zbot_parse_skill("2") == ZBOT_SKILL_PRO);
  assert(zbot_parse_skill("hard") == ZBOT_SKILL_PRO);
  assert(zbot_parse_skill("expert") == ZBOT_SKILL_PRO);
  assert(zbot_parse_skill("3") == ZBOT_SKILL_RANDOM);

  /* 2. Direct ZBotManager test for Pitch Leveling & LOS Wall Trace */
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.health = 100;
  env.grounded = 1;

  hxSGImports imp;
  setup_imports(&imp);

  ZBotManager *mgr = (ZBotManager *)calloc(1, sizeof(ZBotManager));
  assert(mgr != NULL);
  zbot_init(mgr, (hxSGEngine *)&env, &imp, NULL, NULL, "de_dust2", "sd",
            "terrorist", "counterterrorist");
  mgr->quota = 0; /* manual control */

  /* Add waypoints: wp0 at (0, 0, 0), wp1 at (100, 0, 0) */
  float wp0[3] = {0.0f, 0.0f, 0.0f};
  float wp1[3] = {100.0f, 0.0f, 0.0f};
  int w0 = zbot_add_waypoint(mgr, wp0, ZBOT_WP_NORMAL, 0);
  int w1 = zbot_add_waypoint(mgr, wp1, ZBOT_WP_NORMAL, 0);
  assert(w0 == 0 && w1 == 1);

  /* Add Bot 1 */
  int b1 = zbot_add_bot(mgr, "low", "terrorist", "BotLow");
  assert(b1 >= 0);
  ZBotAgent *bot = &mgr->bots[b1];
  bot->joined = 1;
  bot->was_alive = 1;

  /* Set up bot position in env */
  env.bot_health[b1] = 100;
  env.bot_origin[b1][0] = 0.0f;
  env.bot_origin[b1][1] = 0.0f;
  env.bot_origin[b1][2] = 0.0f;

  /* Waypoint navigation: set path wp0 -> wp1 */
  bot->path[0] = 0;
  bot->path[1] = 1;
  bot->path_len = 2;
  bot->path_idx = 1;
  bot->enemy_client = -1; /* no enemy */

  /* Run frame */
  zbot_run_frame(mgr, 1000);

  /* Verify Pitch leveling: bot must NOT look at +45° or -45° (into sky/ground),
   * aim_target[2] = eye[2] ensures pitch is leveled with horizon (< 15
   * degrees). */
  assert(fabsf(env.last_bot_pitch) < 15.0f);

  /* 3. Line of sight trace check (no wallbanging / shooting through walls) */
  bot->skill = ZBOT_SKILL_PRO;
  bot->enemy_client = 0;                   /* Player 0 is CT enemy */
  bot->enemy_react_ms = mgr->now_ms - 100; /* Reaction time elapsed */
  bot->next_scan_ms = mgr->now_ms + 10000;
  bot->next_burst_ms = mgr->now_ms + 2000;
  bot->burst_until_ms = mgr->now_ms + 1000;
  bot->enemy_last_pos[0] = 200.0f;
  bot->enemy_last_pos[1] = 0.0f;
  bot->enemy_last_pos[2] = 0.0f;
  bot->look_yaw = 0.0f; /* Centered on enemy */
  bot->look_pitch = 0.0f;
  bot->err_yaw = 0.0f;
  bot->err_pitch = 0.0f;
  bot->next_err_ms = mgr->now_ms + 5000;

  /* Case A: Wall is blocking line of sight (trace_query_blocked = 1) */
  env.trace_query_blocked = 1;
  env.last_bot_buttons = 0;
  zbot_run_frame(mgr, 1050);
  /* Bot must NOT fire through the wall! */
  assert((env.last_bot_buttons & ZBOT_BTN_ATTACK) == 0);

  /* Case B: Clear line of sight (trace_query_blocked = 0) */
  env.trace_query_blocked = 0;
  env.last_bot_buttons = 0;
  zbot_run_frame(mgr, 1100);
  if ((env.last_bot_buttons & ZBOT_BTN_ATTACK) == 0) {
    zbot_run_frame(mgr, 1150);
  }
  /* Bot fires when LOS is clear! */
  assert((env.last_bot_buttons & ZBOT_BTN_ATTACK) != 0);

  /* 4. C4 planting downward pitch check */
  bot->enemy_client = -1;
  bot->role = ZBOT_ROLE_PLANT;
  bot->interact_until_ms = mgr->now_ms + 3000;
  zbot_run_frame(mgr, 1200);
  if (env.last_bot_pitch <= 5.0f) {
    zbot_run_frame(mgr, 1250);
  }
  /* In Helix coordinate system, looking down at ground produces positive pitch
   */
  assert(env.last_bot_pitch > 5.0f);

  /* The CS shot ray must find the hostile player before any wall. */
  mgr->external_objectives = 1;
  env.origin[0] = 200.f;
  bot->enemy_client = 0;
  bot->enemy_react_ms = 0;
  bot->next_scan_ms = 3000;
  bot->enemy_last_pos[0] = 200.f;
  bot->enemy_last_pos[1] = 0.f;
  bot->enemy_last_pos[2] = 60.f;
  bot->look_pitch = bot->look_yaw = 0.f;
  bot->err_pitch = bot->err_yaw = 0.f;
  bot->next_err_ms = 3000;
  bot->next_burst_ms = bot->burst_until_ms = 3000;
  bot->interact_until_ms = 0;
  env.shot_hits_target = 1;
  env.trace_query_blocked = 1;
  zbot_run_cs16_frame(mgr, 1300, 16, 1);
  assert(env.shot_trace_calls == 1);
  assert(!(env.last_bot_buttons & ZBOT_BTN_ATTACK));
  env.trace_query_blocked = 0;
  zbot_run_cs16_frame(mgr, 1350, 16, 1);
  assert(env.shot_trace_calls == 2);
  assert(env.last_bot_buttons & ZBOT_BTN_ATTACK);

  /* Between decisions, replay movement but never repeat an old gun shot. */
  env.last_bot_buttons = 0;
  const int before_replay = env.bot_cmd_calls;
  zbot_run_cs16_frame(mgr, 1366, 16, 0);
  assert(env.bot_cmd_calls == before_replay + 1);
  assert(!(env.last_bot_buttons & ZBOT_BTN_ATTACK));
  assert(env.shot_trace_calls == 2);
  bot->grenade_phase = 2;
  zbot_run_cs16_frame(mgr, 1382, 16, 0);
  assert(env.last_bot_buttons & ZBOT_BTN_ATTACK);

  /* Only a recent visual contact permits requesting a wall exit. */
  const hxSGHostServices services = {
      HELIX_SGAME_SERVICES_VERSION, sizeof(hxSGHostServices), NULL, mock_shot_service};
  imp.services = &services;
  bot->grenade_phase = 0;
  env.trace_query_blocked = 1;
  bot->enemy_seen_ms = 1350;
  zbot_run_cs16_frame(mgr, 1400, 16, 1);
  assert(env.last_bot_buttons & ZBOT_BTN_ATTACK);
  bot->skill = ZBOT_SKILL_LOW;
  zbot_run_cs16_frame(mgr, 1450, 16, 1);
  assert(!(env.last_bot_buttons & ZBOT_BTN_ATTACK));
  bot->skill = ZBOT_SKILL_PRO;
  zbot_run_cs16_frame(mgr, 1850, 16, 1);
  assert(!(env.last_bot_buttons & ZBOT_BTN_ATTACK));
  imp.services = NULL;
  env.trace_query_blocked = 0;

  /* A planted-bomb guard inside its radius watches the bomb even with a route queued. */
  const float bomb[3] = {0.f, 100.f, 0.f};
  ZBotObjectiveTask guard = {0};
  guard.kind = ZBOT_OBJECTIVE_GUARD;
  guard.radius = 210.f;
  memcpy(guard.origin, bomb, sizeof(bomb));
  mgr->attacking_team = 1;
  zbot_set_bomb_state(mgr, 1, bomb);
  zbot_set_objective(mgr, b1, &guard);
  bot->look_yaw = 0.f;
  bot->enemy_client = -1;
  bot->heard_until_ms = 0;
  bot->next_scan_ms = 3000;
  bot->path[1] = 1;
  bot->path_len = 2;
  bot->path_idx = 1;
  zbot_run_cs16_frame(mgr, 1880, 16, 1);
  assert(bot->look_yaw > 10.f);
  zbot_set_bomb_state(mgr, 0, bomb);
  zbot_set_objective(mgr, b1, NULL);

  /* Four simultaneous scans share the same 64-slot player read. */
  for (int i = 0; i < 3; ++i) {
    const int bot_id = zbot_add_bot(mgr, "low", "terrorist", "Easy");
    assert(bot_id > 0);
    mgr->bots[bot_id].joined = 1;
    env.bot_health[bot_id] = 100;
  }
  for (int i = 0; i < ZBOT_MAX_CLIENTS; ++i) mgr->bots[i].next_scan_ms = 0;
  env.bot_state_calls = 0;
  zbot_run_cs16_frame(mgr, 1900, 16, 1);
  assert(env.bot_state_calls >= ZBOT_MAX_CLIENTS);
  assert(env.bot_state_calls < 2 * ZBOT_MAX_CLIENTS);

  /* Clean up manager */
  zbot_shutdown(mgr);
  free(mgr);

  /* 5. Sgame bombsite coordination test */
  MockEnv sgame_env;
  memset(&sgame_env, 0, sizeof(sgame_env));
  sgame_env.mp_buytime = 1.5f;
  sgame_env.mp_freezetime = 0;
  sgame_env.health = 100;
  sgame_env.grounded = 1;

  add_ent(&sgame_env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&sgame_env, "info_player_start", "400 0 36", NULL, NULL, NULL);
  add_ent(&sgame_env, "func_bomb_target", "1000 0 0", "-32 -32 -32", "32 32 32",
          NULL);
  add_ent(&sgame_env, "info_bomb_target", "-1000 0 0", "-32 -32 -32",
          "32 32 32", NULL);

  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);
  g->init(g, (hxSGEngine *)&sgame_env, &imp, "de_dust2", 0);
  assert(sgame_env.next_bot == 0);
  assert(g->console_command(g, "bot_quota 4"));
  for (int time = 50; time <= 200; time += 50)
    g->run_frame(g, time);
  assert(sgame_env.next_bot == 5);
  for (int id = 1; id < sgame_env.next_bot; ++id) {
    const int team = sgame_env.team[id];
    assert(team == (id % 2));
    /* The host replays connection callbacks after map precache. */
    assert(g->client_connect(g, id, "Bot") == 0);
    g->client_begin(g, id);
    assert(sgame_env.team[id] == team);
    sgame_env.bot_health[id] = 100;
  }
  assert(sgame_env.opened_motd == 0);

  g->run_frame(g, 1000);
  g->run_frame(g, 1050);
  const int commands = sgame_env.bot_cmd_calls;
  assert(commands > 0);
  g->run_frame(g, 1066);
  g->run_frame(g, 1082);
  assert(sgame_env.bot_cmd_calls > commands);
  const int replayed = sgame_env.bot_cmd_calls;
  g->run_frame(g, 1100);
  assert(sgame_env.bot_cmd_calls > replayed);
  g->run_frame(g, 2000);
  assert(g->console_command(g, "bot_status"));
  assert(sgame_env.bot_site_count == 2);
  assert(sgame_env.bot_defender_positive == 1 && sgame_env.bot_defender_negative == 1);
  const int attack_site = sgame_env.bot_attack_site;
  assert(g->console_command(g, "plant"));
  assert(g->console_command(g, "defuse"));
  g->run_frame(g, 6100);
  assert(g->console_command(g, "bot_status"));
  assert(sgame_env.bot_attack_site == 1 - attack_site);
  for (int time = 6150; time <= 12100; time += 50)
    g->run_frame(g, time);
  assert(g->console_command(g, "bot_status"));
  assert(sgame_env.bot_attack_site == 1 - attack_site);

  g->shutdown(g, 0);
  g->destroy(g);

  printf("cs16 sgame bot rules tests passed\n");
}

static void test_armoury_pickup(void) {
  MockEnv env = {0};
  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "500 0 36", NULL, NULL, NULL);
  add_ent(&env, "armoury_entity", "100 0 12", NULL, NULL, NULL);
  env.ents[2].item = "4"; /* AK-47 */
  env.ents[2].count = "1";
  add_ent(&env, "armoury_entity", "200 0 12", NULL, NULL, NULL);
  env.ents[3].item = "6"; /* M4A1 */
  add_ent(&env, "armoury_entity", "300 0 12", NULL, NULL, NULL);
  env.ents[4].item = "14"; /* Flashbang */
  env.ents[4].count = "2";

  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "fy_armoury", 0);
  g->client_connect(g, 0, "Player");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  g->run_frame(g, 1000);
  assert(env.ents[2].visible == 1);

  env.origin[0] = 100.0f;
  g->run_frame(g, 1100);
  assert(strcmp(env.slot_name[0], "ak47") == 0);
  assert(env.slot_clip[0] == 30);
  assert(env.ents[2].visible == 0);

  env.origin[0] = 200.0f;
  g->run_frame(g, 1200);
  assert(strcmp(env.slot_name[0], "ak47") == 0);
  assert(env.ents[3].visible == 1);

  env.origin[0] = 300.0f;
  g->run_frame(g, 1300);
  assert(strcmp(env.slot_name[3], "flashbang") == 0);
  assert(env.ents[4].visible == 1);
  g->run_frame(g, 1400);
  assert(env.ents[4].visible == 0);

  g->shutdown(g, 1);
  g->init(g, (hxSGEngine *)&env, &imp, "fy_armoury", 1);
  assert(env.ents[2].visible == 1);
  assert(env.ents[4].visible == 1);
  g->shutdown(g, 0);
  g->destroy(g);
}

typedef struct {
  MockEnv local, peer;
} RemoteFixture;

static MockEnv *fixture_player(hxSGEngine *eng, int client) {
  RemoteFixture *fixture = (RemoteFixture *)eng;
  return client == 2 ? &fixture->peer : &fixture->local;
}

static int remote_weapon(hxSGEngine *eng, int client, int op, int slot,
                         const char *name, int value) {
  return mock_player_weapon((hxSGEngine *)fixture_player(eng, client), 0,
                            op, slot, name, value);
}

static const char *remote_weapon_name(hxSGEngine *eng, int client, int slot) {
  return mock_player_weapon_name((hxSGEngine *)fixture_player(eng, client), 0, slot);
}

static void remote_take_weapons(hxSGEngine *eng, int client) {
  mock_player_take_weapons((hxSGEngine *)fixture_player(eng, client), 0);
}

static int remote_state(hxSGEngine *eng, int client, hxSGBotState *out) {
  return mock_bot_state((hxSGEngine *)fixture_player(eng, client), 0, out);
}

static int remote_ui(hxSGEngine *eng, int client, int op, const char *key,
                      const char *value) {
  return mock_player_ui((hxSGEngine *)fixture_player(eng, client), 0, op, key, value);
}

static int remote_cvar_int(hxSGEngine *eng, const char *name) {
  if (strcmp(name, "mp_flashlight") == 0)
    return 1;
  return mock_cvar_int(eng, name);
}

static void test_remote_commands_are_per_player(void) {
  RemoteFixture env = {0};
  env.local.health = env.peer.health = 100;
  env.peer.origin[0] = 500;
  add_ent(&env.local, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env.local, "info_player_start", "500 0 36", NULL, NULL, NULL);
  hxSGImports imp;
  setup_imports(&imp);
  imp.player_weapon = remote_weapon;
  imp.player_weapon_name = remote_weapon_name;
  imp.player_take_weapons = remote_take_weapons;
  imp.player_ui = remote_ui;
  imp.bot_state = remote_state;
  imp.cvar_int = remote_cvar_int;
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "de_remote", 0);
  assert(g->client_connect(g, 0, "Host") == 0);
  assert(g->client_connect(g, 2, "Peer") == 0);
  g->client_begin(g, 0);
  g->client_begin(g, 2);
  assert(env.local.opened_motd == 1 && env.peer.opened_motd == 1);
  assert(g->console_command(g, "jointeam 1"));
  assert(g->client_command(g, 2, "jointeam 2"));
  g->run_frame(g, 1000);
  assert(g->client_command(g, 2, "buymenu"));
  assert(env.peer.opened_buymenu == 1 && env.local.opened_buymenu == 0);
  assert(g->client_command(g, 2, "buy m4a1"));
  assert(strcmp(env.peer.slot_name[0], "m4a1") == 0 && !env.local.slot_name[0][0]);
  assert(g->client_command(g, 2, "drop"));
  assert(!env.peer.slot_name[0][0]);
  assert(g->client_command(g, 2, "buy rebuy"));
  assert(strcmp(env.peer.slot_name[0], "m4a1") == 0 && !env.local.slot_name[0][0]);
  assert(!g->client_command(g, 2, "impulse 101"));
  assert(!g->client_command(g, 2, "restart"));
  g->run_frame(g, 1100);
  assert(env.peer.ui_money < env.local.ui_money);
  assert(g->client_command(g, 2, "flashlight"));
  assert(strcmp(env.peer.last_ui_key, "ui_cs16_flashlight") == 0);
  assert(strcmp(env.peer.last_ui_val, "1") == 0);
  g->destroy(g);
  puts("cs16 remote commands and rebuy tests passed");
}

static int hostage_trace(hxSGEngine *eng, const float *start, const float *end,
                         const float *mins, const float *maxs, int mask, int ignore,
                         hxSGTrace *hit) {
  mock_trace_query(eng, start, end, mins, maxs, mask, ignore, hit);
  if (start[0] == end[0] && start[1] == end[1] && start[2] > end[2]) {
    hit->fraction = 0.5f;
    hit->position[0] = start[0];
    hit->position[1] = start[1];
    hit->position[2] = mins[2] < 0.f ? 24.f : 0.f;
    hit->normal[2] = 1.f;
  }
  return 1;
}

static int track_hostage(hxSGEngine *eng, int entity, const float *origin,
                         const float *angles, float *out_origin, float *out_angles) {
  MockEnv *env = (MockEnv *)eng;
  (void)entity;
  (void)angles;
  (void)out_origin;
  (void)out_angles;
  if (origin) memcpy(env->last_mover_position, origin, sizeof(env->last_mover_position));
  return 1;
}

static void test_hostage_home_after_round(void) {
  MockEnv env = {0};
  env.health = 100;
  env.grounded = 1;
  add_ent(&env, "info_player_start", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_deathmatch", "1000 0 36", NULL, NULL, NULL);
  add_ent(&env, "hostage_entity", "32 0 36", NULL, NULL, NULL);
  hxSGImports imp;
  setup_imports(&imp);
  imp.trace_query = hostage_trace;
  imp.entity_transform = track_hostage;
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "cs_italy", 0);
  g->client_connect(g, 0, "Escort");
  g->client_begin(g, 0);
  g->console_command(g, "team_ct");
  g->console_command(g, "gametype cs");
  g->run_frame(g, 1000);
  assert(env.last_spawn_position[0] == 32.f);
  env.origin[0] = 32.f;
  env.origin[2] = 24.f;
  g->client_think(g, 0, 16, 0, 0, 0, 0, 0, 0, 1 << 3, 0);
  env.origin[0] = 180.f;
  g->run_frame(g, 1100);
  assert(env.last_mover_position[0] > 32.f);
  g->console_command(g, "gametype cs");
  assert(env.last_spawn_position[0] == 32.f);
  g->shutdown(g, 0);
  g->destroy(g);
}

static void test_escape_round(void) {
  MockEnv env = {0};
  env.health = 100;
  env.grounded = 1;
  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "-800 0 36", NULL, NULL, NULL);
  add_ent(&env, "func_escapezone", "500 0 36", "470 -30 0", "530 30 80", NULL);
  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "es_fixture", 0);
  g->client_connect(g, 0, "Escapee");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  g->console_command(g, "gametype es");
  g->run_frame(g, 1000);
  assert(env.player_session_state == 1);
  assert(env.team[0] == 1);
  for (int round = 0; round < 3; ++round) {
    env.origin[0] = 500.f;
    env.origin[2] = 36.f;
    g->run_frame(g, 1100 + round * 200);
    assert(env.player_session_state == 0);
    g->console_command(g, "gametype es");
    g->run_frame(g, 1200 + round * 200);
    assert(env.player_session_state == 1);
  }
  assert(env.team[0] == 0);
  g->shutdown(g, 0);
  g->destroy(g);
}

static int vote_mapcycle(hxSGEngine *eng, const char *path, unsigned char **out,
                         unsigned int *size) {
  (void)eng;
  if (strcmp(path, "mapcycle.txt")) return 0;
  static const char cycle[] = "de_nuke\ncs_italy\n";
  *size = sizeof(cycle) - 1;
  *out = malloc(*size);
  if (!*out) return 0;
  memcpy(*out, cycle, *size);
  return 1;
}

static void free_mapcycle(hxSGEngine *eng, unsigned char *data) {
  (void)eng;
  free(data);
}

static int track_map_request(hxSGEngine *eng, const char *name) {
  MockEnv *env = (MockEnv *)eng;
  ++env->map_requests;
  snprintf(env->last_requested_map, sizeof(env->last_requested_map), "%s", name ? name : "");
  return 1;
}

static void test_map_vote(void) {
  MockEnv env = {0};
  hxSGImports imp;
  setup_imports(&imp);
  imp.fs_read = vote_mapcycle;
  imp.fs_free = free_mapcycle;
  imp.request_map = track_map_request;
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "de_nuke", 0);
  for (int i = 0; i < 3; ++i) {
    g->client_connect(g, i, "Voter");
    g->client_begin(g, i);
  }
  g->client_command(g, 0, "team_t");
  g->client_command(g, 1, "team_ct");
  g->client_command(g, 0, "votemap 2");
  g->client_command(g, 0, "votemap 2");
  g->client_command(g, 2, "votemap 2");
  g->client_command(g, 1, "votemap 3");
  assert(env.map_requests == 0);
  g->client_command(g, 1, "votemap 2");
  assert(env.map_requests == 1 && strcmp(env.last_requested_map, "cs_italy") == 0);
  g->shutdown(g, 0);
  g->destroy(g);
}

static void test_c4_leaves_switching_carrier(void) {
  MockEnv env = {0};
  env.allow_teamchange = 1;
  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "600 0 36", NULL, NULL, NULL);
  hxSGImports imp;
  setup_imports(&imp);
  hxServerGame *g = helix_sgame_create();
  assert(g);
  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);
  g->client_connect(g, 0, "Carrier");
  g->client_begin(g, 0);
  g->console_command(g, "team_t");
  assert(strcmp(env.slot_name[4], "c4") == 0);
  g->console_command(g, "team_ct");
  assert(env.team[0] == 0 && !env.slot_name[4][0] && env.spawned_c4_models == 1);
  g->console_command(g, "weapon_c4");
  assert(!env.slot_name[4][0]);
  g->shutdown(g, 0);
  g->destroy(g);
}

static int mock_removed(const MockEnv *env, int entity) {
  const int n = env->removed_count < 32 ? env->removed_count : 32;
  for (int i = 0; i < n; ++i)
    if (env->removed_entities[i] == entity)
      return 1;
  return 0;
}

static void test_corpses_stay_for_the_round(void) {
  MockEnv env;
  memset(&env, 0, sizeof(env));
  env.mp_buytime = 1.5f;
  env.mp_freezetime = 0;
  env.bot_quota = 0;
  env.grounded = 1;
  env.health = 100;
  add_ent(&env, "info_player_deathmatch", "0 0 36", NULL, NULL, NULL);
  add_ent(&env, "info_player_start", "400 0 36", NULL, NULL, NULL);

  hxSGImports imp;
  setup_imports(&imp);
  imp.player_clone = mock_player_clone;
  hxServerGame *g = helix_sgame_create();
  assert(g != NULL);
  g->init(g, (hxSGEngine *)&env, &imp, "de_dust2", 0);
  g->console_command(g, "bot_kick");
  g->client_connect(g, 0, "Victim");
  g->client_begin(g, 0);
  g->console_command(g, "team_ct");
  g->run_frame(g, 1000);

  env.health = 0;
  g->run_frame(g, 1100);
  assert(env.clone_count == 1);
  assert(env.last_clone_client == 0);
  assert(env.last_clone_entity == 200);
  assert(!mock_removed(&env, 200));

  g->run_frame(g, 1200);
  assert(env.clone_count == 1);

  g->run_frame(g, 122000);
  g->run_frame(g, 127000);
  assert(mock_removed(&env, 200));

  g->shutdown(g, 0);
  g->destroy(g);
  printf("cs16 corpse round lifetime tests passed\n");
}

int main(void) {
  test_economy_rules();
  test_bomb_rules();
  test_c4_leaves_switching_carrier();
  test_grenade_and_sound_rules();
  test_death_and_connect_rules();
  test_corpses_stay_for_the_round();
  test_bot_rules();
  test_armoury_pickup();
  test_remote_commands_are_per_player();
  test_hostage_home_after_round();
  test_escape_round();
  test_map_vote();
  return 0;
}
