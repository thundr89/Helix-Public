/* GoldSrc armoury item numbers are map format IDs, independent of weapon IDs. */
enum {
  CS_ARMOURY_KEVLAR = 16,
  CS_ARMOURY_ASSAULT = 17,
};

static const char *const cs16_armoury_names[] = {
    "mp5", "tmp", "p90", "mac10", "ak47", "sg552", "m4a1", "aug", "scout",
    "g3sg1", "awp", "m3", "xm1014", "m249", "flashbang", "hegrenade",
    "kevlar", "assault", "smokegrenade",
};

static int cs16_armoury_key_int(Cs16SGame *g, int id, const char *key,
                               int default_value) {
  const char *text = g->imp->entity_key(g->eng, id, key);
  if (!text || !*text)
    return default_value;
  char *end = NULL;
  long value = strtol(text, &end, 10);
  return end != text && !*end && value >= 0 && value <= 2147483647L
             ? (int)value : -1;
}

static void cs16_armoury_load(Cs16SGame *g) {
  g->num_armoury = 0;
  if (!g->imp || !g->imp->entity_find || !g->imp->entity_key)
    return;

  int ids[MAX_ARMOURY];
  const int count = g->imp->entity_find(g->eng, "classname", "armoury_entity",
                                         ids, MAX_ARMOURY);
  for (int i = 0; i < count; ++i) {
    const int id = ids[i];
    const int item = cs16_armoury_key_int(g, id, "item", 0);
    int stock = cs16_armoury_key_int(g, id, "count", 1);
    if (item < 0 || (size_t)item >= sizeof(cs16_armoury_names) / sizeof(cs16_armoury_names[0]) || stock < 0)
      continue;

    const char *origin_key = g->imp->entity_key(g->eng, id, "origin");
    float origin[3];
    if (!origin_key || sscanf(origin_key, "%f %f %f", &origin[0], &origin[1], &origin[2]) != 3 ||
        !isfinite(origin[0]) || !isfinite(origin[1]) || !isfinite(origin[2]))
      continue;

    CsArmoury *armoury = &g->armoury[g->num_armoury++];
    armoury->id = id;
    armoury->item = item;
    armoury->count = stock;
    memcpy(armoury->origin, origin, sizeof(origin));

    if (g->imp->precache_asset && g->imp->entity_model) {
      char model[64];
      snprintf(model, sizeof(model), "models/w_%s.obj", cs16_armoury_names[item]);
      if (g->imp->precache_asset(g->eng, HX_PRECACHE_MODEL, model))
        g->imp->entity_model(g->eng, id, model);
    }
  }
}

static void cs16_armoury_reset(Cs16SGame *g) {
  for (int i = 0; i < g->num_armoury; ++i) {
    CsArmoury *armoury = &g->armoury[i];
    armoury->remaining = armoury->count;
    if (g->imp->entity_state)
      g->imp->entity_state(g->eng, armoury->id, armoury->remaining > 0, -1);
  }
}

static int cs16_armoury_give(Cs16SGame *g, int cid, int item) {
  CsClient *client = &g->clients[cid];
  if (item == CS_ARMOURY_KEVLAR || item == CS_ARMOURY_ASSAULT) {
    const int helmet = item == CS_ARMOURY_ASSAULT;
    if (client->armor >= 100 && (!helmet || client->has_helmet))
      return 0;
    if (client->armor < 100)
      client->armor = 100;
    if (helmet)
      client->has_helmet = 1;
    return 1;
  }

  const char *name = cs16_armoury_names[item];
  int mag = 0, slot = 0;
  if (!g->imp->player_weapon || !cs16_get_ammo_info(name, &mag, NULL, &slot))
    return 0;

  if (slot == 3) {
    if (client->flashbang_count + client->hegrenade_count + client->smokegrenade_count >= 3)
      return 0;
    int *count = &client->smokegrenade_count;
    int limit = 1;
    if (strcmp(name, "flashbang") == 0) {
      count = &client->flashbang_count;
      limit = 2;
    } else if (strcmp(name, "hegrenade") == 0) {
      count = &client->hegrenade_count;
    }
    if (*count >= limit)
      return 0;
    ++*count;
    cs16_equip_best_grenade(g, cid);
    return 1;
  }

  if (client->primary_weap[0])
    return 0;
  if (g->imp->player_weapon_name) {
    const char *held = cs_short_weapon(g->imp->player_weapon_name(g->eng, cid, slot));
    if (*held && strcmp(held, "none") != 0)
      return 0;
  }
  if (g->imp->player_weapon(g->eng, cid, HX_WEAPON_SLOT_SET, slot, name, 1) <= 0)
    return 0;

  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_CLIP, slot, name, mag);
  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SET_STOCK, slot, name, 0);
  g->imp->player_weapon(g->eng, cid, HX_WEAPON_SWITCH, slot, name, 0);
  snprintf(client->primary_weap, sizeof(client->primary_weap), "%s", name);
  client->primary_clip = mag;
  client->primary_stock = 0;
  return 1;
}

static void cs16_armoury_touch(Cs16SGame *g) {
  if (!g->num_armoury || !g->imp->bot_state)
    return;

  for (int cid = 0; cid < MAX_CLIENTS; ++cid) {
    hxSGBotState st;
    if (!g->clients[cid].active || g->clients[cid].team <= 0 ||
        !g->imp->bot_state(g->eng, cid, &st) || st.health <= 0)
      continue;

    for (int i = 0; i < g->num_armoury; ++i) {
      CsArmoury *armoury = &g->armoury[i];
      if (!armoury->remaining || fabsf(st.origin[2] - armoury->origin[2]) > 48.0f ||
          dist2d(st.origin, armoury->origin) > 32.0f ||
          !cs16_armoury_give(g, cid, armoury->item))
        continue;
      --armoury->remaining;
      if (!armoury->remaining && g->imp->entity_state)
        g->imp->entity_state(g->eng, armoury->id, 0, -1);
    }
  }
}
