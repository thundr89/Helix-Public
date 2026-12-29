/* GPL-2.0-or-later. CoD1 SP queries against live adapter state and SDK imports.
 * Included by sgame.c. Zero means unhandled, negative means invalid/unavailable. */
static float sp_distance_sq3(const float *a, const float *b) {
    float z = a[2] - b[2];
    return sp_dist_sq(a, b) + z*z;
}

static int sp_entity_eye(CodGame *g, int id, float eye[3]) {
    hxSGPlayerView view;
    hxSGImports *imp = g->imp;
    if (id <= -3 && id >= -2-COD_CLIENTS && imp->player_view &&
        imp->player_view(g->eng, -3-id, &view)) {
        memcpy(eye, view.eye, sizeof(view.eye));
        return 1;
    }
    return id >= 0 && imp->api_version >= 23 && imp->entity_tag_transform &&
           imp->entity_tag_transform(g->eng, id, "TAG_EYE", eye, NULL);
}

/* The SDK trace mask for a shot includes solid, body and shotclip. For
 * a vector-only visibility test the target body itself must not occlude it. */
enum { SP_SHOT_WORLD = 1 | 128, SP_SHOT_BODIES = SP_SHOT_WORLD | 2 };
static int sp_clear_ray(CodGame *g, int self, int target, const float *from, const float *to) {
    hxSGTrace hit = {0};
    float point[3] = {0};
    hit.entity = -1;
    if (!g->imp->trace_query ||
        !g->imp->trace_query(g->eng, from, to, point, point,
                             target == -1 ? SP_SHOT_WORLD : SP_SHOT_BODIES, self, &hit)) return -1;
    return !hit.startsolid && !hit.allsolid &&
           (hit.fraction >= 1.f || (target != -1 && hit.entity == target));
}

static int sp_actor_team(CodGame *g, const CodActor *actor) {
    GscArgument value;
    if (gsc_runtime_get_entity_value(g->runtime, actor->entity, "team", NULL, &value) &&
        value.kind == GSC_NATIVE_STRING) {
        if (native_name(value.text, "axis")) return 2;
        if (native_name(value.text, "allies")) return 1;
        return 0;
    }
    return actor->team;
}

static int sp_closest_enemy(CodGame *g, const CodActor *actor, const float *origin,
                            GscNativeValue *out) {
    int team = sp_actor_team(g, actor);
    float best = FLT_MAX;
    hxSGPlayerView player;
    out->kind = GSC_NATIVE_UNDEFINED;
    if (!team) return 1;
    if (team == 2 && g->imp->player_view && g->imp->player_view(g->eng, 0, &player) &&
        player.health > 0) best = sp_distance_sq3(origin, player.origin);
    for (int i=0; i<COD_MAX_ACTORS; ++i) {
        const CodActor *other = &g->actors[i];
        float pos[3];
        if (!other->active || other == actor || other->dead || !other->team ||
            sp_actor_team(g, other) != 3-team) continue;
        if (g->imp->entity_transform(g->eng, other->entity, NULL, NULL, pos, NULL))
            best = fminf(best, sp_distance_sq3(origin, pos));
    }
    if (best < FLT_MAX) {
        out->kind = GSC_NATIVE_FLOAT;
        out->number = best;
    }
    return 1;
}

/* A scripted fire note is already timed by GSC. Do not start a second
 * animation, consume bulletsInClip or advance the autonomous AI timer here. */
static int sp_script_shot(CodGame *g, int id, const GscNativeValue *args, int argc) {
    CodActor *actor = actor_find(g,id);
    hxSGImports *imp = g->imp;
    hxSGTrace hit = {0};
    GscArgument field;
    double multiplier = 1, accuracy = 1;
    float start[3], end[3], dir[3], zero[3] = {0};
    float length;
    int aimed = 0;
    if (!actor || actor->dead || argc > 2 || !imp->trace_query ||
        (argc && (!presentation_number(args,&multiplier) || multiplier < 0))) return -1;
    if (argc == 2) {
        if (!scene_vec(args+1,end)) return -1;
        aimed = 1;
    }
    if (imp->api_version < 23 || !imp->entity_tag_transform ||
        !imp->entity_tag_transform(g->eng,id,"tag_flash",start,NULL)) {
        if (!sp_entity_eye(g,id,start)) return -1;
    }
    if (!aimed && gsc_runtime_get_entity_value(g->runtime,id,"enemy",NULL,&field) &&
        field.kind == GSC_NATIVE_ENTITY) aimed = sp_entity_eye(g,field.integer,end);
    if (!aimed) {
        float angles[3], pos[3];
        if (!imp->entity_transform ||
            !imp->entity_transform(g->eng,id,NULL,NULL,pos,angles)) return -1;
        float pitch = angles[0]*.01745329252f, yaw = angles[1]*.01745329252f;
        end[0] = start[0]+2048.f*cosf(pitch)*cosf(yaw);
        end[1] = start[1]+2048.f*cosf(pitch)*sinf(yaw);
        end[2] = start[2]-2048.f*sinf(pitch);
    }
    length = sqrtf(sp_distance_sq3(start,end));
    if (!(length > 0) || !isfinite(length)) return -1;
    for (int i=0; i<3; ++i) dir[i]=(end[i]-start[i])/length;
    if (gsc_runtime_get_entity_value(g->runtime,id,"accuracy",NULL,&field)) {
        if (field.kind == GSC_NATIVE_FLOAT) accuracy = field.number;
        if (field.kind == GSC_NATIVE_INT) accuracy = field.integer;
    }
    hit.entity = -1;
    if (!imp->trace_query(g->eng,start,end,zero,zero,SP_SHOT_BODIES,id,&hit) ||
        !isfinite(hit.fraction) || hit.fraction < 0 || hit.fraction > 1) return -1;
    if (imp->particle_emit) {
        hxSGParticle flash = {"gfx/effects/muzflash2",2,.06f,5.f,10.f,35.f,0.f};
        imp->particle_emit(g->eng,start,dir,&flash,1);
    }
    /* Use the adapter's existing AI damage values. Accuracy gates damage,
     * not the muzzle flash. Only the first unobstructed hit is eligible. */
    unsigned sample = (++actor->shots * 2654435761u) ^ ((unsigned)id * 2246822519u);
    if (hit.startsolid || hit.allsolid) return 1;
    for (int i=0; i<3; ++i) end[i]=start[i]+hit.fraction*(end[i]-start[i]);
    sp_notify_ai_shot_triggers(g,id,start,end);
    if (!(sample/4294967296.0 < accuracy*multiplier)) return 1;
    if (hit.entity >= 0 && hit.entity != id) {
        CodActor *victim = actor_find(g,hit.entity);
        if (victim && !victim->dead) sp_actor_damage(g,victim,20);
    } else if (hit.entity <= -3 && hit.entity >= -2-COD_CLIENTS &&
               imp->api_version >= 12 && imp->player_finish_damage) {
        imp->player_finish_damage(g->eng,-3-hit.entity,-1,8);
    }
    return 1;
}

static int sp_stance_bit(const GscNativeValue *arg) {
    if (arg->kind != GSC_NATIVE_STRING) return 0;
    if (native_name(arg->text,"stand")) return 1;
    if (native_name(arg->text,"crouch")) return 2;
    if (native_name(arg->text,"prone")) return 4;
    return 0;
}

#ifdef HELIX_SCENE_CONTROL_SERVICE
static const hxSGSceneControl *sp_scene_control(CodGame *g) {
    if (!g || !g->imp || g->imp->api_version < 20 || !g->imp->services || !g->imp->services->query)
        return NULL;
    const hxSGSceneControl *sc = (const hxSGSceneControl *)g->imp->services->query(
        g->imp->services->context, HELIX_SCENE_CONTROL_SERVICE,
        HELIX_SCENE_CONTROL_VERSION, sizeof(hxSGSceneControl));
    if (!sc || sc->api_version != HELIX_SCENE_CONTROL_VERSION ||
        sc->struct_size < sizeof(hxSGSceneControl))
        return NULL;
    return sc;
}

#endif
static int sp_query_native(CodGame *g, const char *name, int receiver, int id,
                           const GscNativeValue *args, int argc, GscNativeValue *out) {
    hxSGImports *imp = g->imp;
    float start[3], end[3], angles[3];
    if (!receiver && native_name(name, "getMoveDelta")) {
        double first, last;
        const CodSceneRootClip *clip;
        float a[3] = {0}, b[3] = {0}, ra[3] = {0}, rb[3] = {0};
        if (argc != 3 || args[0].kind != GSC_NATIVE_ANIMATION ||
            !presentation_number(args+1, &first) || !presentation_number(args+2, &last) ||
            first < 0 || first > 1 || last < 0 || last > 1) return -1;
        clip = sp_root_clip(g, args[0].text, 1);
        if (!clip) return -1;
        sp_root_pose(clip, (float)first, a, ra);
        sp_root_pose(clip, (float)last, b, rb);
        out->kind = GSC_NATIVE_VECTOR;
        for (int i=0; i<3; ++i) out->vector[i] = b[i]-a[i];
        return 1;
    }
    if (!receiver && native_name(name, "spawnTurret")) {
        GscArgument weapon = {0};
        if (argc != 3 || args[0].kind != GSC_NATIVE_STRING ||
            !native_name(args[0].text,"misc_turret") || !scene_vec(args+1,start) ||
            args[2].kind != GSC_NATIVE_STRING || !*args[2].text ||
            !imp->entity_spawn || !imp->entity_remove) return -1;
        int turret = imp->entity_spawn(g->eng,"misc_turret",start);
        if (turret < 0) return -1;
        weapon.kind = GSC_NATIVE_STRING;
        weapon.text = args[2].text;
        if (!gsc_runtime_set_entity_value(g->runtime,turret,"weaponinfo",NULL,&weapon) ||
            !sp_turret_find_or_add(g,turret)) {
            imp->entity_remove(g->eng,turret);
            return -1;
        }
        out->kind = GSC_NATIVE_ENTITY;
        out->integer = turret;
        return 1;
    }
    if (!receiver && native_name(name,"drawCompassFriendlies")) {
        GscArgument flag = {0};
        if (argc != 1 || args[0].kind != GSC_NATIVE_INT || !imp->objective_update) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = !args[0].integer;
        if (!gsc_runtime_set_entity_value(g->runtime,-1,"@hideFriendlies",NULL,&flag)) return -1;
        sp_sync_friendly_compass(g);
        return 1;
    }
    if (!receiver && native_name(name, "getPartName")) {
        static char part_name[64];
        unsigned char *buf = NULL;
        unsigned int size = 0;
        char path[256];
        const char *mname;
        if (argc != 2 || args[0].kind != GSC_NATIVE_STRING || !args[0].text[0] ||
            args[1].kind != GSC_NATIVE_INT || args[1].integer < 0) return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        if (!imp->fs_read || !imp->fs_free) return 1;
        mname = args[0].text;
        if (!strncmp(mname, "xmodel/", 7)) mname += 7;
        if (snprintf(path, sizeof(path), "xmodelparts/%s", mname) >= (int)sizeof(path)) return 1;
        if (!imp->fs_read(g->eng, path, &buf, &size) || !buf) return 1;
        if (size >= 6) {
            unsigned short child_count = (unsigned short)(buf[2] | (buf[3] << 8));
            unsigned short root_count = (unsigned short)(buf[4] | (buf[5] << 8));
            int total = (int)child_count + (int)root_count;
            size_t off = 6 + (size_t)child_count * 19;
            for (int i = 0; i < total && off < size; ++i) {
                size_t n = 0;
                while (off < size && buf[off] != 0 && n + 1 < sizeof(part_name))
                    part_name[n++] = (char)buf[off++];
                part_name[n] = '\0';
                while (off < size && buf[off] != 0) off++;
                if (off >= size) break;
                off++;
                if (i == args[1].integer) {
                    out->kind = GSC_NATIVE_STRING;
                    out->text = part_name;
                    break;
                }
                if (off + 24 > size) break;
                off += 24;
            }
        }
        imp->fs_free(g->eng, buf);
        return 1;
    }
    if (!receiver && native_name(name, "bulletTracer")) {
        float dir[3];
        float len;
        if (argc != 2 || !scene_vec(args, start) || !scene_vec(args+1, end)) return -1;
        len = sqrtf(sp_distance_sq3(start, end));
        if (len > 0.001f && imp->particle_emit) {
            for (int i = 0; i < 3; ++i) dir[i] = (end[i] - start[i]) / len;
            hxSGParticle tracer = {"gfx/effects/muzflash2", 1, 0.08f, 1.5f, 1.5f, fminf(len * 10.f, 4000.f), 0.f};
            imp->particle_emit(g->eng, start, dir, &tracer, 1);
        }
        return 1;
    }
#ifdef HELIX_SCENE_CONTROL_SERVICE
    if (!receiver && native_name(name, "cinematic")) {
        const hxSGSceneControl *sc = sp_scene_control(g);
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING || !args[0].text[0] ||
            !sc || !sc->play_cinematic) return -1;
        return sc->play_cinematic(sc->context, args[0].text) ? 1 : -1;
    }
#endif
    if (!receiver && native_name(name, "setCullDist")) {
        double dist;
        char text[48];
        if (argc != 1 || !presentation_number(args, &dist) || dist < 0.0 || dist > 1e8 ||
            !imp->cvar_set) return -1;
        snprintf(text, sizeof(text), "%.9g", dist);
        imp->cvar_set(g->eng, "r_cullDist", text);
        return 1;
    }
    if (!receiver) return 0;
    if (native_name(name, "getEye")) {
        if (argc || !sp_entity_eye(g, id, start)) return -1;
        out->kind = GSC_NATIVE_VECTOR;
        for (int i=0; i<3; ++i) out->vector[i] = start[i];
        return 1;
    }
    if (native_name(name, "allowStand") || native_name(name, "allowCrouch") ||
        native_name(name, "allowProne")) {
        GscArgument cur = {0}, mask = {0};
        int bit = native_name(name, "allowStand") ? 1 : native_name(name, "allowCrouch") ? 2 : 4;
        int prev = 7;
        if (argc != 1 || args[0].kind != GSC_NATIVE_INT) return -1;
        if (gsc_runtime_get_entity_value(g->runtime, id, "@stances", NULL, &cur) &&
            cur.kind == GSC_NATIVE_INT) prev = cur.integer;
        mask.kind = GSC_NATIVE_INT;
        mask.integer = args[0].integer ? (prev | bit) : (prev & ~bit);
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@stances", NULL, &mask)) return -1;
        if (id >= 0) {
            CodActor *actor = actor_find(g, id);
            if (actor && mask.integer &&
                (actor->stance < 0 || actor->stance > 2 || !(mask.integer & (1 << actor->stance)))) {
                actor->stance = (mask.integer & 1) ? 0 : (mask.integer & 2) ? 1 : 2;
                actor->speed = sp_actor_speed_for_stance(actor->stance);
                sp_set_actor_anim(g, id, sp_actor_anim_for_state(actor->stance, actor->has_goal));
            }
        }
        return 1;
    }
    if (native_name(name, "setAutoPickup")) {
        GscArgument flag = {0};
        if (argc != 1 || args[0].kind != GSC_NATIVE_INT) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = args[0].integer ? 1 : 0;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@autoPickup", NULL, &flag)) return -1;
        return 1;
    }
    if (native_name(name,"isStanceAllowed")) {
        GscArgument cur = {0};
        int bit = (argc == 1) ? sp_stance_bit(args) : 0;
        if (!bit) return -1;
        out->kind = GSC_NATIVE_INT;
        if (gsc_runtime_get_entity_value(g->runtime, id, "@stances", NULL, &cur) &&
            cur.kind == GSC_NATIVE_INT)
            out->integer = (cur.integer & bit) != 0;
        else
            out->integer = 1;
        return 1;
    }
#ifdef HELIX_SCENE_CONTROL_SERVICE
    if (native_name(name, "setReverb")) {
        const hxSGSceneControl *sc = sp_scene_control(g);
        double dry = 1.0, wet = 0.0, fade = 0.0;
        int client = (id <= -3 && id >= -2 - COD_CLIENTS) ? (-3 - id) : -1;
        if (argc < 2 || argc > 4 || args[0].kind != GSC_NATIVE_STRING ||
            !presentation_number(args + 1, &dry) || dry < 0.0 || dry > 1.0 ||
            !sc || !sc->set_reverb) return -1;
        if (argc == 2) {
            wet = 1.0 - dry;
        } else if (argc == 3) {
            double v2;
            if (!presentation_number(args + 2, &v2) || v2 < 0.0) return -1;
            if (v2 > 1.0) { wet = 1.0 - dry; fade = v2; }
            else { wet = v2; }
        } else {
            if (!presentation_number(args + 2, &wet) || wet < 0.0 || wet > 1.0 ||
                !presentation_number(args + 3, &fade) || fade < 0.0) return -1;
        }
        return sc->set_reverb(sc->context, client, args[0].text,
                              (float)dry, (float)wet, (float)fade) ? 1 : -1;
    }
    if (native_name(name, "setVelocity")) {
        const hxSGSceneControl *sc = sp_scene_control(g);
        int client = (id <= -3 && id >= -2 - COD_CLIENTS) ? (-3 - id) : -1;
        if (argc != 1 || client < 0 || !scene_vec(args, start) ||
            !sc || !sc->set_player_velocity) return -1;
        return sc->set_player_velocity(sc->context, client, start) ? 1 : -1;
    }
#endif
    if (native_name(name, "getNormalHealth")) {
        CodActor *actor = id >= 0 ? actor_find(g, id) : NULL;
        int cid = id <= -3 ? -3 - id : -1;
        GscArgument max, hp_val;
        double maximum = 100.0;
        if (argc) return -1;
        if (gsc_runtime_get_entity_value(g->runtime,id,"maxhealth",NULL,&max)) {
            if (max.kind == GSC_NATIVE_INT && max.integer > 0) maximum = max.integer;
            if (max.kind == GSC_NATIVE_FLOAT && max.number > 0) maximum = max.number;
        }
        if (actor) {
            out->kind = GSC_NATIVE_FLOAT;
            out->number = actor->dead ? 0 : fmin(1.0, fmax(0.0, actor->health/maximum));
            return 1;
        }
        if (cid >= 0 && cid < COD_CLIENTS) {
            double hp = maximum;
            hxSGPlayerView view;
            if (gsc_runtime_get_entity_value(g->runtime,id,"health",NULL,&hp_val) &&
                (hp_val.kind == GSC_NATIVE_INT || hp_val.kind == GSC_NATIVE_FLOAT)) {
                hp = hp_val.kind == GSC_NATIVE_FLOAT ? hp_val.number : (double)hp_val.integer;
            } else if (imp->api_version >= 6 && imp->player_view && imp->player_view(g->eng, cid, &view)) {
                hp = view.health;
            }
            out->kind = GSC_NATIVE_FLOAT;
            out->number = fmin(1.0, fmax(0.0, hp/maximum));
            return 1;
        }
        return -1;
    }
    if (id < 0) return 0;
    if (native_name(name,"animMode")) {
        GscArgument mode = {0};
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING) return -1;
        mode.kind = GSC_NATIVE_INT;
        if (native_name(args[0].text,"angle deltas")) mode.integer = SP_ANIM_ANGLES;
        else if (native_name(args[0].text,"nogravity")) mode.integer = SP_ANIM_NO_GRAVITY;
        else if (native_name(args[0].text,"nophysics")) mode.integer = SP_ANIM_NO_PHYSICS;
        else if (!native_name(args[0].text,"none") && !native_name(args[0].text,"gravity")) return -1;
        CodActor *actor = actor_find_or_add(g,id);
        if (!actor || !gsc_runtime_set_entity_value(g->runtime,id,"@animMode",NULL,&mode)) return -1;
        actor->anim_mode = mode.integer;
        return 1;
    }
    if (native_name(name,"melee")) {
        /* animscripts/init.gsc sets meleeRangeSq to 64*64. The melee note
         * fires once; collision decides whether the attack connects. */
        hxSGTrace hit = {0};
        float pos[3], point[3] = {0};
        CodActor *actor = actor_find(g,id);
        if (argc || !actor || actor->dead || !imp->entity_transform || !imp->trace_query ||
            !imp->entity_transform(g->eng,id,NULL,NULL,pos,angles) || !sp_entity_eye(g,id,start))
            return -1;
        float rad = angles[1]*.01745329252f;
        end[0] = start[0]+64*cosf(rad);
        end[1] = start[1]+64*sinf(rad);
        end[2] = start[2];
        hit.entity = -1;
        if (!imp->trace_query(g->eng,start,end,point,point,SP_SHOT_BODIES,id,&hit)) return -1;
        if (hit.startsolid || hit.allsolid) return 1;
        if (hit.entity >= 0 && hit.entity != id) {
            CodActor *victim = actor_find(g,hit.entity);
            if (victim) sp_actor_damage(g,victim,50);
        } else if (hit.entity <= -3 && hit.entity >= -2-COD_CLIENTS &&
                   imp->api_version >= 12 && imp->player_finish_damage) {
            imp->player_finish_damage(g->eng,-3-hit.entity,-1,50);
        }
        return 1;
    }
    if (native_name(name,"allowedStances")) {
        GscArgument mask = {0};
        mask.kind = GSC_NATIVE_INT;
        if (argc < 1 || argc > 3) return -1;
        for (int i=0; i<argc; ++i) {
            int bit = sp_stance_bit(args+i);
            if (!bit) return -1;
            mask.integer |= bit;
        }
        CodActor *actor = actor_find_or_add(g,id);
        if (!actor || !gsc_runtime_set_entity_value(g->runtime,id,"@stances",NULL,&mask)) return -1;
        if (actor->stance < 0 || actor->stance > 2 || !(mask.integer & (1 << actor->stance))) {
            actor->stance = (mask.integer & 1) ? 0 : (mask.integer & 2) ? 1 : 2;
            actor->speed = sp_actor_speed_for_stance(actor->stance);
            sp_set_actor_anim(g,id,sp_actor_anim_for_state(actor->stance,actor->has_goal));
        }
        return 1;
    }
    if (native_name(name,"checkProne")) {
        double yaw;
        float mins[3] = {-10,-10,0}, maxs[3] = {10,10,16};
        hxSGTrace hit = {0};
        if (argc != 3 || !scene_vec(args,start) || !presentation_number(args+1,&yaw) ||
            args[2].kind != GSC_NATIVE_INT || !imp->trace_query) return -1;
        /* Sweep the prone hull backwards to check leg room at the requested yaw.
         * Use the existing standing and prone hull heights for body extension. */
        float rad = (float)remainder(yaw,360.0)*.01745329252f;
        start[2] += 8.f;
        end[0] = start[0] - (40.f-16.f)*cosf(rad);
        end[1] = start[1] - (40.f-16.f)*sinf(rad);
        end[2] = start[2];
        if (!imp->trace_query(g->eng,start,end,mins,maxs,19,id,&hit)) return -1;
        out->kind = GSC_NATIVE_INT;
        out->integer = !hit.allsolid && !hit.startsolid && hit.fraction >= 1.f;
        return 1;
    }
    if (native_name(name,"shoot")) return sp_script_shot(g,id,args,argc);
    if (native_name(name,"addVehicleToCompass")) {
        int free_slot = -1;
        GscArgument vehicle = {0};
        char key[24];
        if (argc || !imp->objective_update) return -1;
        for (int i=0; i<16; ++i) {
            int existing = sp_compass_vehicle(g,i);
            if (existing == id) return 1;
            if (existing < 0 && free_slot < 0) free_slot = i;
        }
        if (free_slot < 0) return -1;
        snprintf(key,sizeof(key),"@compassVehicle%d",free_slot);
        vehicle.kind = GSC_NATIVE_ENTITY;
        vehicle.integer = id;
        if (!gsc_runtime_set_entity_value(g->runtime,-1,key,NULL,&vehicle)) return -1;
        sp_sync_friendly_compass(g);
        return 1;
    }
    if (native_name(name,"getTurretTarget")) {
        if (argc) return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        for (int i=0; i<16; ++i) {
            const CodSpTurretFire *t = &g->sp_turrets[i];
            if (!t->active || t->entity != id || t->target_ent == -1) continue;
            out->kind = GSC_NATIVE_ENTITY;
            out->integer = t->target_ent;
            break;
        }
        return 1;
    }
    if (native_name(name,"makeTurretUnusable") || native_name(name,"setTurretTeam")) {
        GscArgument flag = {0};
        int team = native_name(name,"setTurretTeam");
        if (argc != team || (team && args[0].kind != GSC_NATIVE_STRING)) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = 1;
        if (team) {
            if (native_name(args[0].text,"axis")) flag.integer = 2;
            else if (native_name(args[0].text,"neutral")) flag.integer = 3;
            else if (!native_name(args[0].text,"allies")) return -1;
        }
        if (!gsc_runtime_set_entity_value(g->runtime,id,team?"@turretTeam":"@unusable",NULL,&flag))
            return -1;
        if (!team) {
            for (int i=0; i<COD_CLIENTS; ++i) {
                int slot = g->turrets.clients[i].mounted;
                if (slot>=0 && slot<g->turrets.count && g->turrets.guns[slot].id==id)
                    turret_release(g,i);
            }
        }
        return 1;
    }
    if (native_name(name, "canSee") || native_name(name, "canShoot")) {
        int target = -1;
        if (native_name(name, "canSee")) {
            if (argc != 1 || args[0].kind != GSC_NATIVE_ENTITY) return -1;
            target = args[0].integer;
            if (!sp_entity_eye(g, id, start) || !sp_entity_eye(g, target, end)) return -1;
        } else {
            /* utility.gsc passes the target and a world-space muzzle offset. */
            float offset[3];
            if (argc != 2 || !scene_vec(args, end) || !scene_vec(args+1, offset) ||
                imp->api_version < 23 || !imp->entity_tag_transform ||
                !imp->entity_tag_transform(g->eng, id, "tag_flash", start, NULL)) return -1;
            for (int i=0; i<3; ++i) start[i] += offset[i];
        }
        out->kind = GSC_NATIVE_INT;
        out->integer = sp_clear_ray(g, id, target, start, end);
        return out->integer < 0 ? -1 : 1;
    }
    if (native_name(name, "getSpeedMPH")) {
        if (argc) return -1;
        out->kind = GSC_NATIVE_FLOAT;
        out->number = 0;
        for (size_t i=0; i<sizeof(g->vehicle_paths)/sizeof(*g->vehicle_paths); ++i) {
            const CodVehiclePath *p = &g->vehicle_paths[i];
            if (!p->active || p->entity != id || !p->running || p->end <= p->start) continue;
            /* Inverse of the segment duration in vehicle_paths_tick. */
            out->number = sqrtf(sp_distance_sq3(p->from, p->to))*1000.0 /
                          (17.6*((double)p->end-p->start));
            break;
        }
        return 1;
    }
    if (native_name(name, "stopEngineSound")) {
        if (argc || imp->api_version < 11 || !imp->entity_loop_sound) return -1;
        return imp->entity_loop_sound(g->eng, id, NULL) ? 1 : -1;
    }
    if (native_name(name, "setSpawnerTeam")) {
        GscArgument tval = {0};
        CodActor *actor = actor_find(g, id);
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING) return -1;
        tval.kind = GSC_NATIVE_STRING;
        tval.text = args[0].text;
        gsc_runtime_set_entity_value(g->runtime, id, "team", NULL, &tval);
        gsc_runtime_set_entity_value(g->runtime, id, "@spawnerTeam", NULL, &tval);
        if (actor) {
            if (native_name(args[0].text, "allies")) actor->team = 1;
            else if (native_name(args[0].text, "axis")) actor->team = 2;
            else actor->team = 0;
        }
        return 1;
    }
    if (native_name(name, "traverseMode")) {
        GscArgument mval = {0};
        CodActor *actor = actor_find_or_add(g, id);
        int mode = 0;
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING || !actor) return -1;
        if (native_name(args[0].text, "gravity")) mode = 0;
        else if (native_name(args[0].text, "nogravity")) mode = 1;
        else if (native_name(args[0].text, "noclip")) mode = 2;
        else return -1;
        actor->traverse_mode = mode;
        mval.kind = GSC_NATIVE_INT;
        mval.integer = mode;
        gsc_runtime_set_entity_value(g->runtime, id, "@traverseMode", NULL, &mval);
        return 1;
    }
    if (native_name(name, "setTurretAnim")) {
        GscArgument aval = {0};
        if (argc != 1 || (args[0].kind != GSC_NATIVE_ANIMATION && args[0].kind != GSC_NATIVE_STRING)) return -1;
        aval.kind = GSC_NATIVE_STRING;
        aval.text = args[0].text;
        gsc_runtime_set_entity_value(g->runtime, id, "@turretAnim", NULL, &aval);
        if (args[0].text[0] && imp->api_version >= 15 && imp->entity_animation) {
            char apath[192];
            hxSGAnimation cmd = {0};
            snprintf(apath, sizeof(apath), "cod/animations/%s.hxa", args[0].text);
            cmd.clips[0] = apath;
            cmd.rates[0] = 1.f;
            imp->entity_animation(g->eng, id, &cmd);
        }
        return 1;
    }
    if (native_name(name, "getTurret")) {
        if (argc) return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        for (int i = 0; i < 16; ++i) {
            if (g->sp_turrets[i].active && g->sp_turrets[i].gunner == id && g->sp_turrets[i].entity >= 0) {
                out->kind = GSC_NATIVE_ENTITY;
                out->integer = g->sp_turrets[i].entity;
                break;
            }
        }
        return 1;
    }
    if (native_name(name, "getNegotiationEndPos")) {
        CodActor *actor = actor_find(g, id);
        float pos[3] = {0, 0, 0};
        if (argc) return -1;
        if (actor && actor->has_goal) {
            memcpy(pos, actor->goal_pos, sizeof(pos));
        } else if (imp->entity_transform) {
            imp->entity_transform(g->eng, id, NULL, NULL, pos, NULL);
        }
        out->kind = GSC_NATIVE_VECTOR;
        out->vector[0] = pos[0]; out->vector[1] = pos[1]; out->vector[2] = pos[2];
        return 1;
    }
    if (native_name(name, "stopUseAnimTree")) {
        GscArgument empty = {0};
        CodEntState *es = ent_state_find(g, id);
        if (argc) return -1;
        if (es) {
            es->anim_tree[0] = '\0';
            es->body_clip[0] = '\0';
            es->face_clip[0] = '\0';
            es->face_end_ms = 0;
        }
        cancel_anim_channel(g, id, 0);
        cancel_anim_channel(g, id, 1);
        empty.kind = GSC_NATIVE_STRING;
        empty.text = "";
        gsc_runtime_set_entity_value(g->runtime, id, "@animTree", NULL, &empty);
        if (imp->api_version >= 15 && imp->entity_animation)
            imp->entity_animation(g->eng, id, NULL);
        return 1;
    }
    if (native_name(name, "beginPrediction") || native_name(name, "endPrediction")) {
        GscArgument f = {0}, zero = {0}, none = {0};
        int begin = native_name(name, "beginPrediction");
        if (argc) return -1;
        f.kind = GSC_NATIVE_INT; f.integer = begin ? 1 : 0;
        gsc_runtime_set_entity_value(g->runtime, id, "@predActive", NULL, &f);
        if (begin) {
            zero.kind = GSC_NATIVE_INT; zero.integer = 0;
            none.kind = GSC_NATIVE_STRING; none.text = "none";
            gsc_runtime_set_entity_value(g->runtime, id, "@predDeflected", NULL, &zero);
            gsc_runtime_set_entity_value(g->runtime, id, "@predHitType", NULL, &none);
            zero.kind = GSC_NATIVE_FLOAT; zero.number = 0.0;
            gsc_runtime_set_entity_value(g->runtime, id, "@predHitYaw", NULL, &zero);
        }
        return 1;
    }
    if (native_name(name, "predictAnim")) {
        GscArgument defl = {0}, htype = {0}, hyaw = {0};
        float pos[3] = {0, 0, 0}, ang[3] = {0, 0, 0}, dst[3];
        if (argc != 1 || (args[0].kind != GSC_NATIVE_ANIMATION && args[0].kind != GSC_NATIVE_STRING)) return -1;
        defl.kind = GSC_NATIVE_INT; defl.integer = 0;
        htype.kind = GSC_NATIVE_STRING; htype.text = "none";
        hyaw.kind = GSC_NATIVE_FLOAT; hyaw.number = 0.0;
        if (imp->entity_transform && imp->trace_query &&
            imp->entity_transform(g->eng, id, NULL, NULL, pos, ang)) {
            float rad = ang[1] * 0.01745329252f;
            float zero3[3] = {0, 0, 0};
            hxSGTrace hit = {0};
            pos[2] += 18.f;
            dst[0] = pos[0] + 48.f * cosf(rad);
            dst[1] = pos[1] + 48.f * sinf(rad);
            dst[2] = pos[2];
            if (imp->trace_query(g->eng, pos, dst, zero3, zero3, 19, id, &hit) && hit.fraction < 1.f) {
                defl.integer = 1;
                htype.text = hit.entity >= 0 ? "entity" : "world";
                hyaw.number = ang[1];
            }
        }
        gsc_runtime_set_entity_value(g->runtime, id, "@predDeflected", NULL, &defl);
        gsc_runtime_set_entity_value(g->runtime, id, "@predHitType", NULL, &htype);
        gsc_runtime_set_entity_value(g->runtime, id, "@predHitYaw", NULL, &hyaw);
        return 1;
    }
    if (native_name(name, "predictOriginAndAngles")) {
        if (argc) return -1;
        return 1;
    }
    if (native_name(name, "isDeflected")) {
        GscArgument v = {0};
        if (argc) return -1;
        out->kind = GSC_NATIVE_INT;
        out->integer = (gsc_runtime_get_entity_value(g->runtime, id, "@predDeflected", NULL, &v) &&
                        v.kind == GSC_NATIVE_INT && v.integer) ? 1 : 0;
        return 1;
    }
    if (native_name(name, "getHitEntType")) {
        GscArgument v = {0};
        if (argc) return -1;
        out->kind = GSC_NATIVE_STRING;
        out->text = (gsc_runtime_get_entity_value(g->runtime, id, "@predHitType", NULL, &v) &&
                     v.kind == GSC_NATIVE_STRING && v.text) ? v.text : "none";
        return 1;
    }
    if (native_name(name, "getHitYaw")) {
        GscArgument v = {0};
        if (argc) return -1;
        out->kind = GSC_NATIVE_FLOAT;
        out->number = (gsc_runtime_get_entity_value(g->runtime, id, "@predHitYaw", NULL, &v) &&
                       v.kind == GSC_NATIVE_FLOAT) ? v.number : 0.0;
        return 1;
    }
    if (native_name(name, "getGroundEntType")) {
        float pos[3] = {0, 0, 0}, dst[3];
        if (argc) return -1;
        out->kind = GSC_NATIVE_STRING;
        out->text = "world";
        if (imp->entity_transform && imp->trace_query &&
            imp->entity_transform(g->eng, id, NULL, NULL, pos, NULL)) {
            float zero3[3] = {0, 0, 0};
            hxSGTrace hit = {0};
            pos[2] += 8.f;
            dst[0] = pos[0]; dst[1] = pos[1]; dst[2] = pos[2] - 72.f;
            if (imp->trace_query(g->eng, pos, dst, zero3, zero3, 19, id, &hit))
                out->text = hit.fraction >= 1.f ? "none" : (hit.entity >= 0 ? "entity" : "world");
        }
        return 1;
    }
    if (native_name(name, "canAttackEnemyNode")) {
        CodActor *actor = actor_find(g, id);
        if (argc) return -1;
        out->kind = GSC_NATIVE_INT;
        out->integer = (actor && !actor->dead && !actor->cant_attack_from_cover) ? 1 : 0;
        return 1;
    }
    if (native_name(name, "pickUpGrenade")) {
        float pos[3] = {0, 0, 0};
        GscArgument flag = {0};
        if (argc) return -1;
        if (imp->entity_transform && imp->entity_transform(g->eng, id, NULL, NULL, pos, NULL)) {
            for (size_t gi = 0; gi < sizeof(g->sp_grenades) / sizeof(g->sp_grenades[0]); ++gi) {
                if (!g->sp_grenades[gi].active) continue;
                float gpos[3] = {0, 0, 0};
                if (imp->entity_transform(g->eng, g->sp_grenades[gi].entity, NULL, NULL, gpos, NULL) &&
                    sp_distance_sq3(pos, gpos) <= 128.f * 128.f) {
                    g->sp_grenades[gi].active = 0;
                    if (imp->entity_remove) imp->entity_remove(g->eng, g->sp_grenades[gi].entity);
                    break;
                }
            }
        }
        flag.kind = GSC_NATIVE_INT; flag.integer = 1;
        gsc_runtime_set_entity_value(g->runtime, id, "@hasPickedGrenade", NULL, &flag);
        return 1;
    }
    if (native_name(name, "lerpPosition")) {
        float pos[3], ang[3];
        if (argc != 2 || !scene_vec(args, pos) || !scene_vec(args + 1, ang)) return -1;
        if (imp->entity_transform)
            imp->entity_transform(g->eng, id, pos, ang, NULL, NULL);
        return 1;
    }
    if (native_name(name, "launch")) {
        float vel[3];
        GscArgument varg = {0};
        if (argc != 1 || !scene_vec(args, vel)) return -1;
        varg.kind = GSC_NATIVE_VECTOR;
        varg.vector[0] = vel[0]; varg.vector[1] = vel[1]; varg.vector[2] = vel[2];
        gsc_runtime_set_entity_value(g->runtime, id, "@launchVel", NULL, &varg);
        return 1;
    }
    if (native_name(name, "startScriptedAnim")) {
        float pos[3], ang[3];
        if (argc < 4 || args[0].kind != GSC_NATIVE_STRING ||
            !scene_vec(args + 1, pos) || !scene_vec(args + 2, ang)) return -1;
        if (imp->entity_transform)
            imp->entity_transform(g->eng, id, pos, ang, NULL, NULL);
        if (args[3].kind == GSC_NATIVE_ANIMATION && args[3].text[0] &&
            imp->api_version >= 15 && imp->entity_animation) {
            char apath[192];
            hxSGAnimation cmd = {0};
            snprintf(apath, sizeof(apath), "cod/animations/%s.hxa", args[3].text);
            cmd.clips[0] = apath; cmd.rates[0] = 1.f; cmd.restart_mask = 1;
            imp->entity_animation(g->eng, id, &cmd);
        }
        schedule_notify_ex(g, id, 100, args[0].text, "end");
        return 1;
    }
    if (native_name(name, "approxPathDist") || native_name(name, "getMotionAngle") ||
        native_name(name, "getStandingNode") || native_name(name, "mayMoveToPoint") ||
        native_name(name, "getClosestEnemySqDist")) {
        CodActor *actor = actor_find(g, id);
        int move = native_name(name, "mayMoveToPoint");
        if (argc != move || !actor || !imp->entity_transform ||
            !imp->entity_transform(g->eng,id,NULL,NULL,start,angles)) return -1;
        if (move) {
            if (!imp->trace || !scene_vec(args,end)) return -1;
            out->kind = GSC_NATIVE_INT;
            out->integer = sp_walk_clear(g,start,end,actor->stance);
        } else if (native_name(name,"getClosestEnemySqDist")) {
            return sp_closest_enemy(g,actor,start,out);
        } else if (native_name(name,"getStandingNode")) {
            out->kind = GSC_NATIVE_UNDEFINED;
            if (actor->goal_node >= 0 && !actor->has_goal &&
                imp->entity_transform(g->eng,actor->goal_node,NULL,NULL,end,NULL) &&
                sp_distance_sq3(start,end) <= 16.f*16.f) {
                out->kind = GSC_NATIVE_ENTITY;
                out->integer = actor->goal_node;
            }
        } else if (native_name(name,"approxPathDist")) {
            out->kind = GSC_NATIVE_FLOAT;
            out->number = actor->has_goal ? sqrtf(sp_dist_sq(start, actor->goal_pos)) : 0;
            if (actor->has_goal && actor->has_final_goal)
                out->number += sqrtf(sp_dist_sq(actor->goal_pos, actor->final_goal_pos));
        } else {
            float dx = actor->goal_pos[0]-start[0], dy = actor->goal_pos[1]-start[1];
            out->kind = GSC_NATIVE_FLOAT;
            out->number = actor->has_goal && (dx || dy) ?
                remainderf(atan2f(dy,dx)*57.2957795f-angles[1],360.f) : 0;
        }
        return 1;
    }
    if (native_name(name, "useBy")) {
        GscArgument owner = {0};
        if (argc != 1 || args[0].kind != GSC_NATIVE_ENTITY) return -1;
        owner.kind = GSC_NATIVE_ENTITY;
        owner.integer = args[0].integer;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@vehicleOwner", NULL, &owner)) return -1;
        gsc_runtime_notify(g->runtime, id, "trigger", &owner, 1);
        return 1;
    }
    if (native_name(name, "getVehicleOwner")) {
        GscArgument owner = {0};
        if (argc) return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        if (gsc_runtime_get_entity_value(g->runtime, id, "@vehicleOwner", NULL, &owner) &&
            owner.kind == GSC_NATIVE_ENTITY) {
            out->kind = GSC_NATIVE_ENTITY;
            out->integer = owner.integer;
            return 1;
        }
        for (int c = 0; c < COD_CLIENTS; ++c) {
            int slot = g->turrets.clients[c].mounted;
            if (slot >= 0 && slot < g->turrets.count && g->turrets.guns[slot].id == id) {
                out->kind = GSC_NATIVE_ENTITY;
                out->integer = -3 - c;
                return 1;
            }
        }
        return 1;
    }
    if (native_name(name, "isTurretReady")) {
        if (argc) return -1;
        out->kind = GSC_NATIVE_INT;
        out->integer = 1;
        for (int i = 0; i < 16; ++i) {
            if (g->sp_turrets[i].active && g->sp_turrets[i].entity == id) {
                out->integer = (g->scene_now >= g->sp_turrets[i].next_fire_ms) ? 1 : 0;
                break;
            }
        }
        return 1;
    }
    if (native_name(name, "makeFakeAI")) {
        GscArgument flag = {0};
        CodEntState *es;
        if (argc) return -1;
        es = ent_state_find_or_add(g, id);
        if (!es) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = 1;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@fakeAI", NULL, &flag)) return -1;
        es->fake_ai = 1;
        return 1;
    }
    if (native_name(name, "getWheelSurface")) {
        static const char *const kSurfaces[23] = {
            "dirt","bark","brick","carpet","cloth","concrete","dirt","flesh",
            "foliage","glass","grass","gravel","ice","metal","mud","paper",
            "plaster","rock","sand","snow","water","wood","asphalt"
        };
        if (argc != 1 || args[0].kind != GSC_NATIVE_STRING) return -1;
        out->kind = GSC_NATIVE_STRING;
        out->text = "dirt";
        if (imp->entity_transform && imp->trace_query &&
            imp->entity_transform(g->eng, id, NULL, NULL, start, angles)) {
            float rad = angles[1] * 0.01745329252f;
            float side_sign = native_name(args[0].text, "left") ? 24.f :
                              native_name(args[0].text, "right") ? -24.f : 0.f;
            float zero[3] = {0};
            hxSGTrace hit = {0};
            start[0] -= sinf(rad) * side_sign;
            start[1] += cosf(rad) * side_sign;
            start[2] += 16.f;
            end[0] = start[0]; end[1] = start[1]; end[2] = start[2] - 64.f;
            if (imp->trace_query(g->eng, start, end, zero, zero, 1 | 16, id, &hit)) {
                if (hit.fraction >= 1.f) out->text = "none";
                else {
                    int idx = (hit.surface_flags >> 20) & 31;
                    out->text = (idx >= 0 && idx < 23) ? kSurfaces[idx] : "dirt";
                }
            }
        }
        return 1;
    }
    if (native_name(name, "setAnimKnob")) {
        double weight = 1.0, fade = 0.2, rate = 1.0;
        char path[192];
        if (argc < 1 || argc > 4 || args[0].kind != GSC_NATIVE_ANIMATION || !args[0].text[0]) return -1;
        if ((argc >= 2 && !presentation_number(args+1, &weight)) ||
            (argc >= 3 && !presentation_number(args+2, &fade)) ||
            (argc >= 4 && !presentation_number(args+3, &rate))) return -1;
        if (weight < 0.0 || fade < 0.0 || rate < 0.0) return -1;
        if (snprintf(path, sizeof(path), "cod/animations/%s.hxa", args[0].text) < (int)sizeof(path)) {
            if (imp->api_version >= 17 && imp->entity_animation) {
                hxSGAnimation anim;
                memset(&anim, 0, sizeof(anim));
                anim.clips[0] = path;
                anim.rates[0] = (float)rate;
                anim.fade_seconds = (float)fade;
                sp_play_layer(g, id, &anim, 0, 0);
            } else {
                CodEntState *es = ent_state_find_or_add(g, id);
                if (es) {
                    snprintf(es->body_clip, sizeof(es->body_clip), "%s", path);
                    es->body_rate = (float)rate;
                    es->body_start_ms = g->scene_now;
                }
            }
        }
        return 1;
    }
    if (native_name(name, "getAnimTime")) {
        CodEntState *es = ent_state_find(g, id);
        float duration = 0.f, speed = 0.f;
        int loop = 0;
        if (argc != 1 || args[0].kind != GSC_NATIVE_ANIMATION) return -1;
        out->kind = GSC_NATIVE_FLOAT;
        out->number = 0.0;
        if (es && es->body_clip[0] && imp->api_version >= 17 && imp->animation_info &&
            imp->animation_info(g->eng, es->body_clip, &duration, &loop, &speed) &&
            isfinite(duration) && duration > 0.f) {
            float rate = es->body_rate > 0.f ? es->body_rate : 1.f;
            float t = (float)(g->scene_now - es->body_start_ms) * 0.001f * rate / duration;
            if (loop) {
                t = fmodf(t, 1.f);
                if (t < 0.f) t += 1.f;
            } else {
                if (t < 0.f) t = 0.f;
                if (t > 1.f) t = 1.f;
            }
            out->number = t;
        }
        return 1;
    }
    if (native_name(name, "isSuppressed")) {
        CodActor *actor = actor_find(g, id);
        if (argc) return -1;
        out->kind = GSC_NATIVE_INT;
        out->integer = (actor && g->scene_now < actor->suppressed_until_ms) ? 1 : 0;
        return 1;
    }
    if (native_name(name, "cantAttackFromCover")) {
        GscArgument flag = {0};
        CodActor *actor;
        if (argc) return -1;
        actor = actor_find_or_add(g, id);
        if (!actor) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = 1;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@cantAttackFromCover", NULL, &flag)) return -1;
        actor->cant_attack_from_cover = 1;
        return 1;
    }
    if (native_name(name, "interruptPoint")) {
        GscArgument ts = {0};
        if (argc) return -1;
        ts.kind = GSC_NATIVE_INT;
        ts.integer = g->scene_now;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@interruptPointMs", NULL, &ts)) return -1;
        return 1;
    }
    if (native_name(name, "setAimAnims")) {
        if (argc != 3 && argc != 6) return -1;
        for (int i = 0; i < argc; ++i) {
            char key[24];
            GscArgument av = {0};
            if (args[i].kind != GSC_NATIVE_ANIMATION) return -1;
            snprintf(key, sizeof(key), "@aimAnim%d", i);
            av.kind = GSC_NATIVE_STRING; av.text = args[i].text;
            gsc_runtime_set_entity_value(g->runtime, id, key, NULL, &av);
        }
        return 1;
    }
    if (native_name(name, "aimAtPos")) {
        GscArgument pos_arg = {0};
        if (argc != 1 || !scene_vec(args, end) || !imp->entity_transform ||
            !imp->entity_transform(g->eng, id, NULL, NULL, start, angles)) return -1;
        float dx = end[0] - start[0], dy = end[1] - start[1];
        float target_yaw = (dx || dy) ? atan2f(dy, dx) * 57.2957795f : angles[1];
        float delta = fabsf(remainderf(target_yaw - angles[1], 360.f));
        pos_arg.kind = GSC_NATIVE_VECTOR;
        for (int i = 0; i < 3; ++i) pos_arg.vector[i] = end[i];
        (void)gsc_runtime_set_entity_value(g->runtime, id, "@aimPos", NULL, &pos_arg);
        if (dx || dy) {
            angles[1] = target_yaw;
            (void)imp->entity_transform(g->eng, id, NULL, angles, NULL, NULL);
        }
        out->kind = GSC_NATIVE_FLOAT;
        out->number = fmaxf(0.05f, delta / 180.f);
        return 1;
    }
    if (native_name(name, "setLookAtAnimNodes")) {
        if (argc != 3) return -1;
        for (int i = 0; i < 3; ++i) {
            char key[24];
            GscArgument av = {0};
            if (args[i].kind != GSC_NATIVE_ANIMATION) return -1;
            snprintf(key, sizeof(key), "@lookAtAnim%d", i);
            av.kind = GSC_NATIVE_STRING; av.text = args[i].text;
            gsc_runtime_set_entity_value(g->runtime, id, key, NULL, &av);
        }
        return 1;
    }
    if (native_name(name, "setLookAtYawLimits")) {
        double v0, v1, v2;
        GscArgument lv = {0};
        if (argc != 3 || !presentation_number(args, &v0) ||
            !presentation_number(args+1, &v1) || !presentation_number(args+2, &v2)) return -1;
        lv.kind = GSC_NATIVE_VECTOR;
        lv.vector[0] = v0; lv.vector[1] = v1; lv.vector[2] = v2;
        gsc_runtime_set_entity_value(g->runtime, id, "@lookAtYawLimits", NULL, &lv);
        return 1;
    }
    if (native_name(name, "setLookAt")) {
        double speed = 0;
        GscArgument active = {0}, pos_arg = {0}, spd_arg = {0};
        if (argc < 1 || argc > 2 || !scene_vec(args, end) ||
            (argc == 2 && !presentation_number(args+1, &speed))) return -1;
        active.kind = GSC_NATIVE_INT; active.integer = 1;
        pos_arg.kind = GSC_NATIVE_VECTOR;
        for (int i = 0; i < 3; ++i) pos_arg.vector[i] = end[i];
        spd_arg.kind = GSC_NATIVE_FLOAT; spd_arg.number = speed;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@lookAtActive", NULL, &active) ||
            !gsc_runtime_set_entity_value(g->runtime, id, "@lookAtPos", NULL, &pos_arg) ||
            !gsc_runtime_set_entity_value(g->runtime, id, "@lookAtSpeed", NULL, &spd_arg)) return -1;
        return 1;
    }
    if (native_name(name, "stopLookAt")) {
        double speed = 0;
        GscArgument active = {0};
        if (argc > 1 || (argc == 1 && !presentation_number(args, &speed))) return -1;
        active.kind = GSC_NATIVE_INT; active.integer = 0;
        if (!gsc_runtime_set_entity_value(g->runtime, id, "@lookAtActive", NULL, &active)) return -1;
        return 1;
    }
    if (native_name(name, "setProneAnimNodes")) {
        double min_p, max_p;
        GscArgument lim = {0};
        if (argc != 5 || !presentation_number(args, &min_p) || !presentation_number(args+1, &max_p))
            return -1;
        for (int i = 2; i < 5; ++i)
            if (args[i].kind != GSC_NATIVE_ANIMATION) return -1;
        lim.kind = GSC_NATIVE_VECTOR;
        lim.vector[0] = min_p; lim.vector[1] = max_p; lim.vector[2] = 0.0;
        gsc_runtime_set_entity_value(g->runtime, id, "@pronePitchLimits", NULL, &lim);
        for (int i = 0; i < 3; ++i) {
            char key[24];
            GscArgument av = {0};
            snprintf(key, sizeof(key), "@proneAnim%d", i);
            av.kind = GSC_NATIVE_STRING; av.text = args[2 + i].text;
            gsc_runtime_set_entity_value(g->runtime, id, key, NULL, &av);
        }
        return 1;
    }
    if (native_name(name, "dropWeapon")) {
        float vel[3];
        CodActor *actor = actor_find(g, id);
        if (argc != 3 || args[0].kind != GSC_NATIVE_STRING || args[1].kind != GSC_NATIVE_STRING ||
            !scene_vec(args+2, vel)) return -1;
        if (actor) actor->has_weapon = 0;
        if (args[0].text[0] && imp->entity_spawn && imp->entity_transform &&
            imp->entity_transform(g->eng, id, NULL, NULL, start, NULL)) {
            char cls[96];
            int wid;
            if (!strncmp(args[0].text, "weapon_", 7))
                snprintf(cls, sizeof(cls), "%s", args[0].text);
            else
                snprintf(cls, sizeof(cls), "weapon_%s", args[0].text);
            wid = imp->entity_spawn(g->eng, cls, start);
            if (wid >= 0) {
                GscArgument vv = {0};
                vv.kind = GSC_NATIVE_VECTOR;
                vv.vector[0] = vel[0]; vv.vector[1] = vel[1]; vv.vector[2] = vel[2];
                gsc_runtime_set_entity_value(g->runtime, wid, "@dropVel", NULL, &vv);
                if (vel[0]*vel[0] + vel[1]*vel[1] + vel[2]*vel[2] > 1.f) {
                    int slot;
                    for (slot = 0; slot < 256; ++slot) {
                        if (!g->motions[slot].active) {
                            CodMotion *m = &g->motions[slot];
                            m->active = 1;
                            m->id = wid;
                            m->rotation = 0;
                            m->gravity = 1;
                            m->start = g->scene_now;
                            m->end = g->scene_now + 500;
                            m->accel = 0.f;
                            m->decel = 0.f;
                            memcpy(m->from, start, sizeof(start));
                            memcpy(m->to, start, sizeof(start));
                            memcpy(m->velocity, vel, sizeof(vel));
                            break;
                        }
                    }
                }
            }
        }
        return 1;
    }
    if (native_name(name, "disableGrenadeBounce") || native_name(name, "enableGrenadeTouchDamage")) {
        GscArgument flag = {0};
        if (argc) return -1;
        flag.kind = GSC_NATIVE_INT;
        flag.integer = 1;
        const char *key = native_name(name, "disableGrenadeBounce") ? "@noGrenadeBounce" : "@grenadeTouchDamage";
        if (!gsc_runtime_set_entity_value(g->runtime, id, key, NULL, &flag)) return -1;
        return 1;
    }
    if (native_name(name, "checkGrenadeThrow")) {
        CodActor *actor = actor_find_or_add(g, id);
        GscArgument enemy_field = {0};
        float offset[3], enemy_pos[3], vel[3], mid[3];
        float dx, dy, dz, horiz, t;
        int mode = 0;
        if (argc != 2 || !actor || !scene_vec(args, offset) ||
            args[1].kind != GSC_NATIVE_STRING || !imp->entity_transform) return -1;
        if (native_name(args[1].text, "min energy")) mode = 0;
        else if (native_name(args[1].text, "min time")) mode = 1;
        else if (native_name(args[1].text, "max time")) mode = 2;
        else return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        actor->has_grenade_throw = 0;
        if (!imp->entity_transform(g->eng, id, NULL, NULL, start, NULL)) return 1;
        for (int i = 0; i < 3; ++i) start[i] += offset[i];
        if (!gsc_runtime_get_entity_value(g->runtime, id, "enemy", NULL, &enemy_field) ||
            enemy_field.kind != GSC_NATIVE_ENTITY) return 1;
        if (!sp_entity_eye(g, enemy_field.integer, enemy_pos)) {
            if (enemy_field.integer < 0 ||
                !imp->entity_transform(g->eng, enemy_field.integer, NULL, NULL, enemy_pos, NULL))
                return 1;
        }
        dx = enemy_pos[0] - start[0];
        dy = enemy_pos[1] - start[1];
        dz = enemy_pos[2] - start[2];
        horiz = hypotf(dx, dy);
        if (horiz < 64.f || horiz > 1400.f) return 1;
        t = (mode == 1) ? fmaxf(0.4f, horiz / 750.f) :
            (mode == 2) ? fmaxf(1.2f, horiz / 350.f) :
                          fmaxf(0.7f, horiz / 520.f);
        vel[0] = dx / t;
        vel[1] = dy / t;
        vel[2] = (dz + 0.5f * 800.f * t * t) / t;
        for (int i = 0; i < 3; ++i) mid[i] = start[i] + vel[i] * (t * 0.5f);
        mid[2] -= 0.5f * 800.f * (t * 0.5f) * (t * 0.5f);
        if (imp->trace_query) {
            if (sp_clear_ray(g, id, enemy_field.integer, start, mid) <= 0 ||
                sp_clear_ray(g, id, enemy_field.integer, mid, enemy_pos) <= 0)
                return 1;
        }
        actor->has_grenade_throw = 1;
        memcpy(actor->grenade_origin, start, sizeof(start));
        memcpy(actor->grenade_vel, vel, sizeof(vel));
        out->kind = GSC_NATIVE_VECTOR;
        for (int i = 0; i < 3; ++i) out->vector[i] = vel[i];
        return 1;
    }
    if (native_name(name, "throwGrenade")) {
        CodActor *actor = actor_find(g, id);
        if (argc) return -1;
        out->kind = GSC_NATIVE_UNDEFINED;
        if (!actor || !actor->has_grenade_throw) return 1;
        actor->has_grenade_throw = 0;
        int gid = sp_grenade_spawn(g, id, actor->grenade_origin, actor->grenade_vel, 3.0f);
        if (gid >= 0) {
            out->kind = GSC_NATIVE_ENTITY;
            out->integer = gid;
        }
        return 1;
    }
    if (native_name(name, "magicGrenadeManual")) {
        double delay;
        if (argc != 3 || !scene_vec(args, start) || !scene_vec(args+1, end) ||
            !presentation_number(args+2, &delay) || delay < 0.0) return -1;
        (void)sp_grenade_spawn(g, id, start, end, (float)delay);
        return 1;
    }
#ifdef HELIX_SCENE_CONTROL_SERVICE
    if (native_name(name, "lockLightVis")) {
        const hxSGSceneControl *sc = sp_scene_control(g);
        if (argc || !sc || !sc->lock_light_vis) return -1;
        return sc->lock_light_vis(sc->context, id, 1) ? 1 : -1;
    }
#endif
    return 0;
}
