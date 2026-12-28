/* GPL-2.0-or-later. CoD1 SP thrown grenade simulation (throwGrenade,
 * magicGrenadeManual) honoring disableGrenadeBounce and enableGrenadeTouchDamage.
 * Included by sgame.c. */
static int sp_grenade_spawn(CodGame *g, int owner, const float origin[3],
                            const float vel[3], float delay_s) {
    hxSGImports *imp = g->imp;
    int slot = -1;
    for (int i = 0; i < 32; ++i) {
        if (!g->sp_grenades[i].active) { slot = i; break; }
    }
    if (slot < 0) return -1;
    CodSpGrenade *gr = &g->sp_grenades[slot];
    memset(gr, 0, sizeof(*gr));
    gr->active = 1;
    gr->owner = owner;
    gr->entity = -1;
    gr->last_ms = g->scene_now;
    if (delay_s < 0.f) delay_s = 0.f;
    if (delay_s > 30.f) delay_s = 30.f;
    gr->explode_ms = g->scene_now + (int)(delay_s * 1000.f);
    memcpy(gr->origin, origin, sizeof(gr->origin));
    memcpy(gr->vel, vel, sizeof(gr->vel));
    if (imp->entity_spawn) {
        int id = imp->entity_spawn(g->eng, "script_model", origin);
        if (id >= 0) {
            gr->entity = id;
            if (imp->entity_model) imp->entity_model(g->eng, id, "xmodel/weapon_mk2fraggrenade");
        }
    }
    return gr->entity;
}

static void sp_grenades_tick(CodGame *g, int now) {
    hxSGImports *imp = g->imp;
    const float mins[3] = {-3.f, -3.f, -3.f}, maxs[3] = {3.f, 3.f, 3.f};
    if (!g || !g->singleplayer || !imp) return;
    for (int i = 0; i < 32; ++i) {
        CodSpGrenade *gr = &g->sp_grenades[i];
        float dt, next[3];
        if (!gr->active) continue;
        dt = (float)(now - gr->last_ms) * 0.001f;
        gr->last_ms = now;
        if (dt > 0.f) {
            if (dt > 0.1f) dt = 0.1f;
            gr->vel[2] -= 800.f * dt;
            for (int k = 0; k < 3; ++k) next[k] = gr->origin[k] + gr->vel[k] * dt;
            if (imp->trace_query) {
                hxSGTrace hit = {0};
                hit.entity = -1;
                if (imp->trace_query(g->eng, gr->origin, next, mins, maxs, 1 | 2 | 16,
                                     gr->owner, &hit) && hit.fraction < 1.f) {
                    int no_bounce = (hit.entity >= 0 && sp_flag(g, hit.entity, "@noGrenadeBounce"));
                    int touch_dmg = (hit.entity >= 0 && sp_flag(g, hit.entity, "@grenadeTouchDamage"));
                    if (touch_dmg && g->runtime) {
                        GscArgument dmg_arg = {0};
                        dmg_arg.kind = GSC_NATIVE_INT;
                        dmg_arg.integer = 10;
                        gsc_runtime_notify(g->runtime, hit.entity, "damage", &dmg_arg, 1);
                    }
                    if (no_bounce) {
                        memcpy(gr->origin, next, sizeof(gr->origin));
                    } else {
                        float dot = gr->vel[0]*hit.normal[0] + gr->vel[1]*hit.normal[1] + gr->vel[2]*hit.normal[2];
                        for (int k = 0; k < 3; ++k) {
                            gr->origin[k] += hit.fraction * (next[k] - gr->origin[k]);
                            gr->vel[k] = (gr->vel[k] - 2.f * dot * hit.normal[k]) * 0.5f;
                        }
                    }
                } else {
                    memcpy(gr->origin, next, sizeof(gr->origin));
                }
            } else {
                memcpy(gr->origin, next, sizeof(gr->origin));
            }
            if (gr->entity >= 0 && imp->entity_transform)
                imp->entity_transform(g->eng, gr->entity, gr->origin, NULL, NULL, NULL);
        }
        if (now >= gr->explode_ms) {
            if (imp->api_version >= 15 && imp->radius_damage)
                imp->radius_damage(g->eng, gr->origin, 256.f, 200, 20, gr->owner, gr->entity,
                                   g->radius_ignore_players);
            if (imp->particle_emit) {
                float up[3] = {0.f, 0.f, 1.f};
                hxSGParticle burst = {"gfx/effects/explosion", 6, 0.45f, 12.f, 64.f, 120.f, 150.f};
                imp->particle_emit(g->eng, gr->origin, up, &burst, 1);
            }
            if (imp->fx_sound)
                imp->fx_sound(g->eng, "grenade_explode_default", gr->origin[0], gr->origin[1], gr->origin[2]);
            if (gr->entity >= 0 && imp->entity_remove)
                imp->entity_remove(g->eng, gr->entity);
            gr->active = 0;
        }
    }
}
