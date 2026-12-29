/*
 * CoD1 Singleplayer full state savegame / loadgame / quicksave / quickload / autosave.
 * Included by sgame.c so it can serialize CodGame and GscRuntime atomically.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "savegame.h"

#define SP_PAYLOAD_MAGIC   0x4C505053u /* "SPPL" */
#define SP_PAYLOAD_VERSION 3u

typedef struct SpWBuf {
    unsigned char* data;
    size_t len, cap;
    int err;
} SpWBuf;

typedef struct SpRBuf {
    const unsigned char* data;
    size_t len, pos;
    int err;
} SpRBuf;

static void spw_reserve(SpWBuf* b, size_t extra) {
    if (b->err) return;
    if (extra > SIZE_MAX - b->len) { b->err = 1; return; }
    if (b->len + extra <= b->cap) return;
    size_t ncap = b->cap ? b->cap : 8192;
    while (ncap < b->len + extra) {
        if (ncap > SIZE_MAX / 2) { ncap = b->len + extra; break; }
        ncap *= 2;
    }
    unsigned char* nd = (unsigned char*)realloc(b->data, ncap);
    if (!nd) { b->err = 1; return; }
    b->data = nd;
    b->cap = ncap;
}

static void spw_bytes(SpWBuf* b, const void* src, size_t n) {
    if (!n || b->err) return;
    spw_reserve(b, n);
    if (b->err) return;
    memcpy(b->data + b->len, src, n);
    b->len += n;
}

static void spw_u32(SpWBuf* b, uint32_t v) {
    unsigned char t[4];
    t[0] = (unsigned char)(v & 0xFFu);
    t[1] = (unsigned char)((v >> 8) & 0xFFu);
    t[2] = (unsigned char)((v >> 16) & 0xFFu);
    t[3] = (unsigned char)((v >> 24) & 0xFFu);
    spw_bytes(b, t, 4);
}

static void spw_i32(SpWBuf* b, int32_t v) { spw_u32(b, (uint32_t)v); }

static void spw_f32(SpWBuf* b, float v) {
    uint32_t u = 0;
    memcpy(&u, &v, 4);
    spw_u32(b, u);
}

static void spw_vec3(SpWBuf* b, const float v[3]) {
    spw_f32(b, v[0]); spw_f32(b, v[1]); spw_f32(b, v[2]);
}

static void spw_str(SpWBuf* b, const char* s) {
    size_t n = s ? strlen(s) : 0;
    if (n > 65535u) n = 65535u;
    spw_u32(b, (uint32_t)n);
    if (n) spw_bytes(b, s, n);
}

static int spr_bytes(SpRBuf* b, void* dst, size_t n) {
    if (b->err || n > b->len - b->pos) { b->err = 1; return 0; }
    if (n) memcpy(dst, b->data + b->pos, n);
    b->pos += n;
    return 1;
}

static uint32_t spr_u32(SpRBuf* b) {
    unsigned char t[4] = {0, 0, 0, 0};
    if (!spr_bytes(b, t, 4)) return 0;
    return (uint32_t)t[0] | ((uint32_t)t[1] << 8) |
           ((uint32_t)t[2] << 16) | ((uint32_t)t[3] << 24);
}

static int32_t spr_i32(SpRBuf* b) { return (int32_t)spr_u32(b); }

static float spr_f32(SpRBuf* b) {
    uint32_t u = spr_u32(b);
    float v = 0.f;
    memcpy(&v, &u, 4);
    return v;
}

static void spr_vec3(SpRBuf* b, float v[3]) {
    v[0] = spr_f32(b); v[1] = spr_f32(b); v[2] = spr_f32(b);
}

static void spr_str(SpRBuf* b, char* dst, size_t cap) {
    uint32_t n = spr_u32(b);
    if (b->err || n > b->len - b->pos) { b->err = 1; if (cap) dst[0] = '\0'; return; }
    if (cap > 0) {
        size_t copy = n < cap - 1 ? n : cap - 1;
        if (copy) memcpy(dst, b->data + b->pos, copy);
        dst[copy] = '\0';
    }
    b->pos += n;
}

static void sp_save_dir(CodGame* g, char* out, size_t cap) {
    const char* hint = (g && g->imp && g->imp->cvar_string)
        ? g->imp->cvar_string(g->eng, "ui_sp_save_dir")
        : NULL;
    cod_save_dir_resolve(hint, NULL, out, cap);
}

static void sp_hud_notify(CodGame* g, const char* msg) {
    if (!g || !g->imp || !msg || !msg[0]) return;
    if (g->imp->api_version >= 12 && g->imp->player_ui && g->players[0].active) {
        g->imp->player_ui(g->eng, 0, 4, msg, "");
    }
    if (g->imp->print) {
        char line[256];
        snprintf(line, sizeof(line), "%s\n", msg);
        g->imp->print(g->eng, line);
    }
}

static void sp_current_objective_desc(CodGame* g, char* out, size_t cap) {
    int i;
    out[0] = '\0';
    for (i = 0; i < 32; ++i) {
        if (g->objectives[i].active && g->objectives[i].sp_state == 1 && g->objectives[i].desc[0]) {
            snprintf(out, cap, "%s", g->objectives[i].desc);
            return;
        }
    }
    for (i = 0; i < 32; ++i) {
        if (g->objectives[i].active && g->objectives[i].desc[0]) {
            snprintf(out, cap, "%s", g->objectives[i].desc);
            return;
        }
    }
}

static int sp_save_game(CodGame* g, const char* raw_slot, int kind, const char* desc_override) {
    char save_dir[1024], slot[64];
    CodSaveHeader hdr;
    SpWBuf b;
    hxSGPlayerState ps;
    hxSGPlayerView pv;
    unsigned char* vm_data = NULL;
    size_t vm_size = 0;
    int i, j, count;

    if (!g || !g->singleplayer || !g->imp || !g->map[0] || !g->runtime) return 0;

    if (!raw_slot || !raw_slot[0]) {
        const char* cv = g->imp->cvar_string ? g->imp->cvar_string(g->eng, "ui_savegame") : NULL;
        if (cv && cv[0]) raw_slot = cv;
        else raw_slot = (kind == COD_SAVE_KIND_QUICKSAVE) ? "quicksave" : "save1";
    }
    if (!cod_save_sanitize_name(raw_slot, slot, sizeof(slot))) {
        sp_hud_notify(g, "Invalid savegame name.");
        return 0;
    }

    memset(&b, 0, sizeof(b));
    spw_u32(&b, SP_PAYLOAD_MAGIC);
    spw_u32(&b, SP_PAYLOAD_VERSION);
    spw_i32(&b, g->scene_now);

    /* 1. Player state + weapons */
    memset(&ps, 0, sizeof(ps));
    memset(&pv, 0, sizeof(pv));
    if (g->imp->api_version >= 12 && g->imp->player_state)
        g->imp->player_state(g->eng, 0, NULL, &ps);
    if (g->imp->api_version >= 6 && g->imp->player_view &&
        g->imp->player_view(g->eng, 0, &pv)) {
        if (ps.health <= 0 && pv.health > 0) ps.health = pv.health;
        if (ps.origin[0] == 0.f && ps.origin[1] == 0.f && ps.origin[2] == 0.f) {
            memcpy(ps.origin, pv.origin, sizeof(ps.origin));
            ps.angles[0] = pv.pitch;
            ps.angles[1] = pv.yaw;
            ps.angles[2] = 0.f;
        }
    }
    spw_vec3(&b, ps.origin);
    spw_vec3(&b, ps.angles);
    spw_i32(&b, ps.health > 0 ? ps.health : 100);
    spw_i32(&b, g->players[0].maxhealth > 0 ? g->players[0].maxhealth : 100);
    spw_i32(&b, ps.team);
    spw_i32(&b, ps.state);
    spw_i32(&b, ps.view_variant);
    spw_i32(&b, g->players[0].linked);
    spw_i32(&b, g->players[0].link_entity);
    spw_str(&b, g->players[0].weapon);
    spw_str(&b, g->player_tag_links[0].tag);
    spw_vec3(&b, g->player_tag_links[0].offset);
    spw_vec3(&b, g->player_tag_links[0].angle_offset);
    spw_i32(&b, g->player_tag_links[0].sampled);
    spw_i32(&b, g->player_tag_links[0].prepared);

    {
        const char* active_w = (g->imp->api_version >= 12 && g->imp->player_weapon_name)
            ? g->imp->player_weapon_name(g->eng, 0, -1) : NULL;
        spw_str(&b, active_w ? active_w : "");
        for (i = 0; i < 4; ++i) {
            const char* wn = (g->imp->api_version >= 12 && g->imp->player_weapon_name)
                ? g->imp->player_weapon_name(g->eng, 0, i) : NULL;
            int clip = 0, stock = 0;
            if (wn && wn[0] && g->imp->api_version >= 12 && g->imp->player_weapon) {
                clip = g->imp->player_weapon(g->eng, 0, HX_WEAPON_GET_CLIP, i, NULL, 0);
                stock = g->imp->player_weapon(g->eng, 0, HX_WEAPON_GET_STOCK, i, NULL, 0);
            }
            spw_str(&b, wn ? wn : "");
            spw_i32(&b, clip);
            spw_i32(&b, stock);
        }
    }

    /* 2. Environment, fog, music, friendly chain */
    spw_str(&b, g->allies);
    spw_str(&b, g->axis);
    spw_str(&b, g->ambient);
    spw_str(&b, g->sp_pending_music);
    spw_str(&b, g->sp_next_map);
    spw_i32(&b, g->friendly_chain_node);
    spw_i32(&b, g->friendly_chain_start_count);
    for (i = 0; i < g->friendly_chain_start_count && i < 8; ++i)
        spw_i32(&b, g->friendly_chain_starts[i]);
    for (i = 0; i < 5; ++i) spw_f32(&b, g->fog_from[i]);
    for (i = 0; i < 5; ++i) spw_f32(&b, g->fog_target[i]);
    spw_i32(&b, g->fog_start);
    spw_i32(&b, g->fog_end);

    /* 3. Objectives */
    count = 0;
    for (i = 0; i < 32; ++i) if (g->objectives[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 32; ++i) {
        const CodObjective* o = &g->objectives[i];
        if (!o->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, o->player);
        spw_i32(&b, o->sp_state);
        spw_i32(&b, o->value.state);
        spw_i32(&b, o->value.team);
        spw_i32(&b, o->value.entity);
        spw_vec3(&b, o->value.position);
        spw_str(&b, o->icon);
        spw_str(&b, o->desc);
    }

    /* 4. HUD elements */
    spw_i32(&b, g->hud_next);
    count = 0;
    for (i = 0; i < 128; ++i) if (g->hud[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 128; ++i) {
        const CodHud* h = &g->hud[i];
        if (!h->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, h->handle);
        spw_i32(&b, h->timer);
        spw_i32(&b, h->timer_end);
        spw_i32(&b, h->timer_last);
        spw_i32(&b, h->retired_owner);
        spw_i32(&b, h->clock_start);
        spw_i32(&b, h->clock_end);
        spw_f32(&b, h->clock_total);
        spw_i32(&b, h->value.client);
        spw_i32(&b, h->value.team);
        spw_f32(&b, h->value.x);
        spw_f32(&b, h->value.y);
        spw_f32(&b, h->value.width);
        spw_f32(&b, h->value.height);
        spw_f32(&b, h->value.scale);
        for (j = 0; j < 4; ++j) spw_f32(&b, h->value.color[j]);
        spw_i32(&b, h->value.align_x);
        spw_i32(&b, h->value.align_y);
        spw_i32(&b, h->fade_start); spw_i32(&b, h->fade_end);
        spw_i32(&b, h->move_start); spw_i32(&b, h->move_end);
        spw_i32(&b, h->scale_start); spw_i32(&b, h->scale_end);
        for (j = 0; j < 4; ++j) spw_f32(&b, h->fade_from[j]);
        for (j = 0; j < 2; ++j) spw_f32(&b, h->move_from[j]);
        for (j = 0; j < 2; ++j) spw_f32(&b, h->scale_from[j]);
        spw_str(&b, h->text);
        spw_str(&b, h->shader);
    }

    /* 5. Actors */
    count = 0;
    for (i = 0; i < COD_MAX_ACTORS; ++i) if (g->actors[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < COD_MAX_ACTORS; ++i) {
        const CodActor* a = &g->actors[i];
        float aorg[3] = {0, 0, 0}, aang[3] = {0, 0, 0};
        int vis = 1;
        if (!a->active) continue;
        if (g->imp->entity_transform)
            g->imp->entity_transform(g->eng, a->entity, NULL, NULL, aorg, aang);
        {
            const char* vk = host_key(g, a->entity, "visible");
            if (vk && vk[0]) vis = atoi(vk) ? 1 : 0;
        }
        spw_i32(&b, i);
        spw_i32(&b, a->entity);
        spw_i32(&b, vis);
        spw_vec3(&b, aorg);
        spw_vec3(&b, aang);
        spw_i32(&b, a->has_goal);
        spw_i32(&b, a->has_goal_yaw);
        spw_i32(&b, a->stance);
        spw_i32(&b, a->team);
        spw_i32(&b, a->health);
        spw_i32(&b, a->dead);
        spw_i32(&b, a->next_fire_ms);
        spw_i32(&b, a->has_weapon);
        spw_i32(&b, a->scripted_anim);
        spw_i32(&b, a->scripted_anim_end_ms);
        spw_i32(&b, a->goal_entity);
        spw_i32(&b, a->goal_node);
        spw_i32(&b, a->traverse_mode);
        spw_i32(&b, a->next_traverse);
        spw_vec3(&b, a->goal_start);
        spw_vec3(&b, a->goal_pos);
        spw_f32(&b, a->goal_yaw);
        spw_f32(&b, a->speed);
        spw_i32(&b, a->last_tick_ms);
        {
            const CodEntState* es = ent_state_find(g, a->entity);
            spw_str(&b, es ? es->anim_tree : "");
            spw_str(&b, a->classname);
            spw_i32(&b, es ? es->attach_count : 0);
            for (j = 0; es && j < es->attach_count && j < 8; ++j) {
                spw_str(&b, es->attachments[j].model);
                spw_str(&b, es->attachments[j].tag);
                spw_i32(&b, es->attachments[j].ignore);
                spw_i32(&b, es->attachments[j].ent_id);
                spw_f32(&b, es->attachments[j].z_offset);
                spw_f32(&b, es->attachments[j].pitch_offset);
                spw_f32(&b, es->attachments[j].yaw_offset);
            }
        }
    }

    /* 6. Triggers */
    spw_i32(&b, g->trigger_count);
    for (i = 0; i < g->trigger_count; ++i) {
        spw_i32(&b, g->triggers[i].id);
        spw_i32(&b, g->triggers[i].fired);
        spw_str(&b, g->triggers[i].hint);
    }

    /* 7. Placed pickups */
    spw_i32(&b, g->placed_count);
    for (i = 0; i < g->placed_count; ++i) {
        spw_i32(&b, g->placed[i].id);
        spw_i32(&b, g->placed[i].visible);
        spw_i32(&b, g->placed[i].picked);
    }

    /* 8. Motions */
    count = 0;
    for (i = 0; i < 256; ++i) if (g->motions[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 256; ++i) {
        const CodMotion* m = &g->motions[i];
        if (!m->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, m->id);
        spw_i32(&b, m->start);
        spw_i32(&b, m->end);
        spw_i32(&b, m->rotation);
        spw_i32(&b, m->gravity);
        spw_vec3(&b, m->from);
        spw_vec3(&b, m->to);
        spw_vec3(&b, m->velocity);
        spw_f32(&b, m->accel);
        spw_f32(&b, m->decel);
    }

    /* 9. Vehicle paths */
    count = 0;
    for (i = 0; i < 64; ++i) if (g->vehicle_paths[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 64; ++i) {
        const CodVehiclePath* vp = &g->vehicle_paths[i];
        if (!vp->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, vp->running);
        spw_i32(&b, vp->entity);
        spw_i32(&b, vp->node);
        spw_i32(&b, vp->next);
        spw_i32(&b, vp->wait_node);
        spw_i32(&b, vp->start);
        spw_i32(&b, vp->end);
        spw_vec3(&b, vp->from);
        spw_vec3(&b, vp->to);
        spw_vec3(&b, vp->angles);
        spw_vec3(&b, vp->angle_delta);
        spw_i32(&b, vp->switch_from);
        spw_i32(&b, vp->switch_to);
        spw_i32(&b, vp->wait_speed_armed);
        spw_f32(&b, vp->speed_mph);
        spw_f32(&b, vp->wait_speed_mph);
    }

    /* 10. Entity links */
    count = 0;
    for (i = 0; i < 128; ++i) if (g->ent_links[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 128; ++i) {
        const CodEntLink* lk = &g->ent_links[i];
        if (!lk->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, lk->child);
        spw_i32(&b, lk->parent);
        spw_str(&b, lk->tag);
        spw_vec3(&b, lk->offset);
        spw_vec3(&b, lk->ang_offset);
    }

    /* 11. SP Turrets */
    count = 0;
    for (i = 0; i < 16; ++i) if (g->sp_turrets[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < 16; ++i) {
        const CodSpTurretFire* tf = &g->sp_turrets[i];
        if (!tf->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, tf->entity);
        spw_i32(&b, tf->gunner);
        spw_i32(&b, tf->target_ent);
        spw_i32(&b, tf->manual_mode);
        spw_i32(&b, tf->firing);
        spw_i32(&b, tf->next_fire_ms);
        spw_i32(&b, tf->next_snd_ms);
    }

    /* 12. Pending notifies */
    count = 0;
    for (i = 0; i < g->pending_notify_cap; ++i) if (g->pending_notifies[i].active) count++;
    spw_i32(&b, count);
    for (i = 0; i < g->pending_notify_cap; ++i) {
        const CodPendingNotify* pn = &g->pending_notifies[i];
        if (!pn->active) continue;
        spw_i32(&b, i);
        spw_i32(&b, pn->entity);
        spw_i32(&b, pn->fire_ms);
        spw_str(&b, pn->event);
        spw_str(&b, pn->note);
    }

    /* 13. Full GSC VM snapshot */
    if (!gsc_runtime_serialize(g->runtime, &vm_data, &vm_size) || vm_size > COD_SAVE_MAX_BYTES) {
        free(vm_data);
        free(b.data);
        sp_hud_notify(g, "Save failed: VM serialization error.");
        return 0;
    }
    spw_u32(&b, (uint32_t)vm_size);
    spw_bytes(&b, vm_data, vm_size);
    free(vm_data);

    /* 14. Generic entity states (attachments, parallel body/face anims, anim_tree, fake_ai) */
    count = 0;
    for (i = 0; i < g->ent_state_cap; ++i)
        if (g->ent_states[i].active) ++count;
    spw_i32(&b, count);
    for (i = 0; i < g->ent_state_cap; ++i) {
        const CodEntState* es = &g->ent_states[i];
        if (!es->active) continue;
        spw_i32(&b, es->entity);
        spw_i32(&b, es->fake_ai);
        spw_str(&b, es->anim_tree);
        spw_str(&b, es->body_clip);
        spw_str(&b, es->face_clip);
        spw_f32(&b, es->body_rate);
        spw_f32(&b, es->face_rate);
        spw_i32(&b, es->body_once);
        spw_i32(&b, es->body_start_ms);
        spw_i32(&b, es->face_end_ms);
        spw_i32(&b, es->attach_count);
        for (j = 0; j < es->attach_count && j < 8; ++j) {
            spw_str(&b, es->attachments[j].model);
            spw_str(&b, es->attachments[j].tag);
            spw_i32(&b, es->attachments[j].ignore);
            spw_i32(&b, es->attachments[j].ent_id);
            spw_f32(&b, es->attachments[j].z_offset);
            spw_f32(&b, es->attachments[j].pitch_offset);
            spw_f32(&b, es->attachments[j].yaw_offset);
        }
    }

    if (b.err) {
        free(b.data);
        sp_hud_notify(g, "Save failed: out of memory.");
        return 0;
    }

    memset(&hdr, 0, sizeof(hdr));
    hdr.kind = kind;
    hdr.saved_time_ms = g->scene_now;
    snprintf(hdr.map, sizeof(hdr.map), "%s", g->map);
    if (kind == COD_SAVE_KIND_QUICKSAVE) {
        snprintf(hdr.title, sizeof(hdr.title), "Quicksave (%s)", g->map);
    } else if (kind == COD_SAVE_KIND_AUTOSAVE) {
        snprintf(hdr.title, sizeof(hdr.title), "Autosave (%s)", g->map);
    } else {
        snprintf(hdr.title, sizeof(hdr.title), "%s", slot);
    }
    if (desc_override && desc_override[0]) {
        char formatted[160];
        sp_loc_format(g, desc_override, NULL, 0, formatted, sizeof(formatted));
        snprintf(hdr.description, sizeof(hdr.description), "%s", formatted[0] ? formatted : desc_override);
    } else {
        sp_current_objective_desc(g, hdr.description, sizeof(hdr.description));
        if (!hdr.description[0]) snprintf(hdr.description, sizeof(hdr.description), "Map: %s", g->map);
    }

    sp_save_dir(g, save_dir, sizeof(save_dir));
    if (!cod_save_write_file(save_dir, slot, &hdr, b.data, b.len)) {
        free(b.data);
        sp_hud_notify(g, "Save failed: could not write file.");
        return 0;
    }
    free(b.data);

    if (g->imp->cvar_set) {
        g->imp->cvar_set(g->eng, "ui_sp_last_save", slot);
        g->imp->cvar_set(g->eng, "ui_savegame", slot);
    }
    sp_hud_notify(g, kind == COD_SAVE_KIND_AUTOSAVE ? "Checkpoint Reached" : "Game Saved");
    return 1;
}

static int sp_request_load_game(CodGame* g, const char* raw_slot) {
    char save_dir[1024], slot[64];
    CodSaveHeader hdr;
    unsigned char* payload = NULL;
    size_t payload_size = 0;

    if (!g || !g->singleplayer || !g->imp || !g->imp->request_map) return 0;
    sp_save_dir(g, save_dir, sizeof(save_dir));

    if (!raw_slot || !raw_slot[0]) {
        const char* cv = g->imp->cvar_string ? g->imp->cvar_string(g->eng, "ui_savegame") : NULL;
        if (cv && cv[0]) raw_slot = cv;
    }
    if (!raw_slot || !raw_slot[0] || !cod_save_sanitize_name(raw_slot, slot, sizeof(slot))) {
        sp_hud_notify(g, "No savegame selected.");
        return 0;
    }
    if (!cod_save_read_file(save_dir, slot, &hdr, &payload, &payload_size)) {
        char msg[160];
        snprintf(msg, sizeof(msg), "Savegame '%s' not found or corrupted.", slot);
        sp_hud_notify(g, msg);
        return 0;
    }
    free(payload);

    if (g->imp->cvar_set) {
        g->imp->cvar_set(g->eng, "ui_sp_pending_load", slot);
        g->imp->cvar_set(g->eng, "ui_sp_last_save", slot);
    }
    g->imp->request_map(g->eng, hdr.map);
    return 1;
}

static int sp_apply_pending_load(CodGame* g) {
    char save_dir[1024], slot[64];
    CodSaveHeader hdr;
    unsigned char* payload = NULL;
    size_t payload_size = 0;
    SpRBuf b;
    uint32_t magic, ver, vm_size;
    int32_t saved_now, delta, count, i, j;
    hxSGPlayerState ps;
    char active_weapon[64];
    char slot_weapons[4][64];
    int slot_clips[4], slot_stocks[4];

    if (!g || !g->singleplayer || !g->imp || !g->sp_pending_load[0]) return 0;
    snprintf(slot, sizeof(slot), "%s", g->sp_pending_load);
    g->sp_pending_load[0] = '\0';

    sp_save_dir(g, save_dir, sizeof(save_dir));
    if (!cod_save_read_file(save_dir, slot, &hdr, &payload, &payload_size)) {
        sp_hud_notify(g, "Failed to read savegame.");
        return 0;
    }

    memset(&b, 0, sizeof(b));
    b.data = payload;
    b.len = payload_size;

    magic = spr_u32(&b);
    ver = spr_u32(&b);
    if (b.err || magic != SP_PAYLOAD_MAGIC || ver < 1u || ver > SP_PAYLOAD_VERSION) {
        free(payload);
        sp_hud_notify(g, "Incompatible savegame format.");
        return 0;
    }

    saved_now = spr_i32(&b);
    delta = g->scene_now - saved_now;

    /* 1. Player state + weapons */
    memset(&ps, 0, sizeof(ps));
    spr_vec3(&b, ps.origin);
    spr_vec3(&b, ps.angles);
    ps.health = spr_i32(&b);
    g->players[0].maxhealth = spr_i32(&b);
    ps.team = spr_i32(&b);
    ps.state = spr_i32(&b);
    ps.view_variant = spr_i32(&b);
    g->players[0].linked = spr_i32(&b);
    g->players[0].link_entity = spr_i32(&b);
    spr_str(&b, g->players[0].weapon, sizeof(g->players[0].weapon));
    spr_str(&b, g->player_tag_links[0].tag, sizeof(g->player_tag_links[0].tag));
    spr_vec3(&b, g->player_tag_links[0].offset);
    spr_vec3(&b, g->player_tag_links[0].angle_offset);
    g->player_tag_links[0].sampled = spr_i32(&b);
    g->player_tag_links[0].prepared = spr_i32(&b);

    spr_str(&b, active_weapon, sizeof(active_weapon));
    for (i = 0; i < 4; ++i) {
        spr_str(&b, slot_weapons[i], sizeof(slot_weapons[i]));
        slot_clips[i] = spr_i32(&b);
        slot_stocks[i] = spr_i32(&b);
    }

    /* 2. Environment */
    spr_str(&b, g->allies, sizeof(g->allies));
    spr_str(&b, g->axis, sizeof(g->axis));
    spr_str(&b, g->ambient, sizeof(g->ambient));
    spr_str(&b, g->sp_pending_music, sizeof(g->sp_pending_music));
    spr_str(&b, g->sp_next_map, sizeof(g->sp_next_map));
    g->friendly_chain_node = spr_i32(&b);
    g->friendly_chain_start_count = 0;
    if (ver >= 2u) {
        int fsc = spr_i32(&b);
        if (fsc < 0 || fsc > 8) { b.err = 1; }
        else {
            g->friendly_chain_start_count = fsc;
            for (i = 0; i < fsc; ++i) g->friendly_chain_starts[i] = spr_i32(&b);
        }
    } else if (g->friendly_chain_node >= 0) {
        g->friendly_chain_starts[0] = g->friendly_chain_node;
        g->friendly_chain_start_count = 1;
    }
    for (i = 0; i < 5; ++i) g->fog_from[i] = spr_f32(&b);
    for (i = 0; i < 5; ++i) g->fog_target[i] = spr_f32(&b);
    g->fog_start = spr_i32(&b) + delta;
    g->fog_end = spr_i32(&b) + delta;

    /* 3. Objectives */
    for (i = 0; i < 32; ++i) {
        if (g->objectives[i].active && g->imp->objective_update)
            g->imp->objective_update(g->eng, i, NULL);
    }
    memset(g->objectives, 0, sizeof(g->objectives));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 32) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 32) { b.err = 1; break; }
        CodObjective* o = &g->objectives[idx];
        o->active = 1;
        o->player = spr_i32(&b);
        o->sp_state = spr_i32(&b);
        o->value.state = spr_i32(&b);
        o->value.team = spr_i32(&b);
        o->value.entity = spr_i32(&b);
        spr_vec3(&b, o->value.position);
        spr_str(&b, o->icon, sizeof(o->icon));
        spr_str(&b, o->desc, sizeof(o->desc));
    }

    /* 4. HUD elements */
    for (i = 0; i < 128; ++i) {
        if (g->hud[i].active && g->imp->hud_update)
            g->imp->hud_update(g->eng, i, NULL);
    }
    memset(g->hud, 0, sizeof(g->hud));
    memset(g->hud_used, 0, sizeof(g->hud_used));
    g->hud_next = spr_i32(&b);
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 128) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 128) { b.err = 1; break; }
        CodHud* h = &g->hud[idx];
        h->active = 1;
        g->hud_used[idx] = 1;
        h->handle = spr_i32(&b);
        h->timer = spr_i32(&b);
        h->timer_end = spr_i32(&b); if (h->timer_end) h->timer_end += delta;
        h->timer_last = spr_i32(&b);
        h->retired_owner = spr_i32(&b);
        h->clock_start = spr_i32(&b); if (h->clock_start) h->clock_start += delta;
        h->clock_end = spr_i32(&b); if (h->clock_end) h->clock_end += delta;
        h->clock_total = spr_f32(&b);
        h->value.client = spr_i32(&b);
        h->value.team = spr_i32(&b);
        h->value.x = spr_f32(&b);
        h->value.y = spr_f32(&b);
        h->value.width = spr_f32(&b);
        h->value.height = spr_f32(&b);
        h->value.scale = spr_f32(&b);
        for (j = 0; j < 4; ++j) h->value.color[j] = spr_f32(&b);
        h->value.align_x = spr_i32(&b);
        h->value.align_y = spr_i32(&b);
        h->fade_start = spr_i32(&b); if (h->fade_start) h->fade_start += delta;
        h->fade_end = spr_i32(&b); if (h->fade_end) h->fade_end += delta;
        h->move_start = spr_i32(&b); if (h->move_start) h->move_start += delta;
        h->move_end = spr_i32(&b); if (h->move_end) h->move_end += delta;
        h->scale_start = spr_i32(&b); if (h->scale_start) h->scale_start += delta;
        h->scale_end = spr_i32(&b); if (h->scale_end) h->scale_end += delta;
        for (j = 0; j < 4; ++j) h->fade_from[j] = spr_f32(&b);
        for (j = 0; j < 2; ++j) h->move_from[j] = spr_f32(&b);
        for (j = 0; j < 2; ++j) h->scale_from[j] = spr_f32(&b);
        spr_str(&b, h->text, sizeof(h->text));
        spr_str(&b, h->shader, sizeof(h->shader));
    }

    /* 5. Actors */
    memset(g->actors, 0, sizeof(g->actors));
    if (g->ent_states && g->ent_state_cap > 0)
        memset(g->ent_states, 0, (size_t)g->ent_state_cap * sizeof(CodEntState));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > COD_MAX_ACTORS) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        float aorg[3], aang[3];
        int vis, is_non_ai;
        CodActor tmp;
        char saved_tree[64];
        int saved_ac = 0;
        CodEntAttachment saved_att[8];
        if (idx < 0 || idx >= COD_MAX_ACTORS) { b.err = 1; break; }
        memset(&tmp, 0, sizeof(tmp));
        memset(saved_att, 0, sizeof(saved_att));
        tmp.active = 1;
        tmp.entity = spr_i32(&b);
        vis = spr_i32(&b);
        spr_vec3(&b, aorg);
        spr_vec3(&b, aang);
        tmp.has_goal = spr_i32(&b);
        tmp.has_goal_yaw = spr_i32(&b);
        tmp.stance = spr_i32(&b);
        tmp.team = spr_i32(&b);
        tmp.health = spr_i32(&b);
        tmp.dead = spr_i32(&b);
        tmp.next_fire_ms = spr_i32(&b) + delta;
        tmp.has_weapon = spr_i32(&b);
        tmp.scripted_anim = spr_i32(&b);
        tmp.scripted_anim_end_ms = spr_i32(&b);
        if (tmp.scripted_anim_end_ms) tmp.scripted_anim_end_ms += delta;
        tmp.goal_entity = spr_i32(&b);
        tmp.goal_node = spr_i32(&b);
        tmp.traverse_mode = spr_i32(&b);
        tmp.next_traverse = spr_i32(&b);
        spr_vec3(&b, tmp.goal_start);
        spr_vec3(&b, tmp.goal_pos);
        tmp.goal_yaw = spr_f32(&b);
        tmp.speed = spr_f32(&b);
        tmp.last_tick_ms = spr_i32(&b) + delta;
        spr_str(&b, saved_tree, sizeof(saved_tree));
        spr_str(&b, tmp.classname, sizeof(tmp.classname));
        saved_ac = spr_i32(&b);
        if (saved_ac < 0 || saved_ac > 8) { b.err = 1; break; }
        for (j = 0; j < saved_ac && !b.err; ++j) {
            spr_str(&b, saved_att[j].model, sizeof(saved_att[j].model));
            spr_str(&b, saved_att[j].tag, sizeof(saved_att[j].tag));
            saved_att[j].ignore = spr_i32(&b);
            saved_att[j].ent_id = spr_i32(&b);
            saved_att[j].z_offset = spr_f32(&b);
            saved_att[j].pitch_offset = spr_f32(&b);
            saved_att[j].yaw_offset = spr_f32(&b);
        }
        if (b.err) break;
        is_non_ai = sp_entity_is_non_ai_class(g, tmp.entity);
        if (!is_non_ai && ver < 3u && tmp.team == 0 && strncmp(tmp.classname, "actor_", 6) != 0)
            is_non_ai = 1;
        if (saved_tree[0] || saved_ac > 0 || (is_non_ai && ver < 3u)) {
            CodEntState* es = ent_state_find_or_add(g, tmp.entity);
            if (es) {
                snprintf(es->anim_tree, sizeof(es->anim_tree), "%s", saved_tree);
                es->attach_count = saved_ac;
                for (j = 0; j < saved_ac; ++j) es->attachments[j] = saved_att[j];
            }
        }
        if (g->imp->entity_transform)
            g->imp->entity_transform(g->eng, tmp.entity, aorg, aang, NULL, NULL);
        if (g->imp->api_version >= 22 && g->imp->entity_attach) {
            g->imp->entity_attach(g->eng, tmp.entity, 2, "", "");
            for (j = 0; j < saved_ac; ++j) {
                if (saved_att[j].model[0]) {
                    char mpath[256], lpath[256], *p;
                    snprintf(mpath, sizeof(mpath), "%s%s",
                             strncmp(saved_att[j].model, "xmodel/", 7) ? "xmodel/" : "",
                             saved_att[j].model);
                    if (!g->imp->entity_attach(g->eng, tmp.entity, 1, mpath, saved_att[j].tag)) {
                        snprintf(lpath, sizeof(lpath), "%s", mpath);
                        for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
                        (void)g->imp->entity_attach(g->eng, tmp.entity, 1, lpath, saved_att[j].tag);
                    }
                }
            }
        }
        if (!is_non_ai) {
            g->actors[idx] = tmp;
            if (g->imp->entity_state)
                g->imp->entity_state(g->eng, tmp.entity, vis, (vis && !tmp.dead) ? 1 : 0);
            if (vis && !tmp.dead) {
                sp_set_actor_anim(g, tmp.entity, sp_actor_anim_for_state(tmp.stance, tmp.has_goal));
            }
        }
    }

    /* 6. Triggers */
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 512) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int tid = spr_i32(&b);
        int fired = spr_i32(&b);
        char hint[256];
        spr_str(&b, hint, sizeof(hint));
        for (j = 0; j < g->trigger_count; ++j) {
            if (g->triggers[j].id == tid) {
                g->triggers[j].fired = fired;
                snprintf(g->triggers[j].hint, sizeof(g->triggers[j].hint), "%s", hint);
                break;
            }
        }
    }

    /* 7. Placed pickups */
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 256) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int pid = spr_i32(&b);
        int vis = spr_i32(&b);
        int picked = spr_i32(&b);
        for (j = 0; j < g->placed_count; ++j) {
            if (g->placed[j].id == pid) {
                g->placed[j].visible = vis;
                g->placed[j].picked = picked;
                if ((picked || !vis) && g->imp->entity_state)
                    g->imp->entity_state(g->eng, pid, 0, 0);
                break;
            }
        }
    }

    /* 8. Motions */
    memset(g->motions, 0, sizeof(g->motions));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 256) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 256) { b.err = 1; break; }
        CodMotion* m = &g->motions[idx];
        m->active = 1;
        m->id = spr_i32(&b);
        m->start = spr_i32(&b) + delta;
        m->end = spr_i32(&b) + delta;
        m->rotation = spr_i32(&b);
        m->gravity = spr_i32(&b);
        spr_vec3(&b, m->from);
        spr_vec3(&b, m->to);
        spr_vec3(&b, m->velocity);
        m->accel = spr_f32(&b);
        m->decel = spr_f32(&b);
    }

    /* 9. Vehicle paths */
    memset(g->vehicle_paths, 0, sizeof(g->vehicle_paths));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 64) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 64) { b.err = 1; break; }
        CodVehiclePath* vp = &g->vehicle_paths[idx];
        vp->active = 1;
        vp->running = spr_i32(&b);
        vp->entity = spr_i32(&b);
        vp->node = spr_i32(&b);
        vp->next = spr_i32(&b);
        vp->wait_node = spr_i32(&b);
        vp->start = spr_i32(&b) + delta;
        vp->end = spr_i32(&b) + delta;
        spr_vec3(&b, vp->from);
        spr_vec3(&b, vp->to);
        spr_vec3(&b, vp->angles);
        spr_vec3(&b, vp->angle_delta);
        if (ver >= 2u) {
            vp->switch_from = spr_i32(&b);
            vp->switch_to = spr_i32(&b);
            vp->wait_speed_armed = spr_i32(&b);
            vp->speed_mph = spr_f32(&b);
            vp->wait_speed_mph = spr_f32(&b);
        } else {
            vp->switch_from = -1;
            vp->switch_to = -1;
            vp->wait_speed_armed = 0;
            vp->speed_mph = 0.f;
            vp->wait_speed_mph = 0.f;
        }
    }

    /* 10. Entity links */
    memset(g->ent_links, 0, sizeof(g->ent_links));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 128) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 128) { b.err = 1; break; }
        CodEntLink* lk = &g->ent_links[idx];
        lk->active = 1;
        lk->child = spr_i32(&b);
        lk->parent = spr_i32(&b);
        spr_str(&b, lk->tag, sizeof(lk->tag));
        spr_vec3(&b, lk->offset);
        spr_vec3(&b, lk->ang_offset);
    }

    /* 11. SP Turrets */
    memset(g->sp_turrets, 0, sizeof(g->sp_turrets));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > 16) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= 16) { b.err = 1; break; }
        CodSpTurretFire* tf = &g->sp_turrets[idx];
        tf->active = 1;
        tf->entity = spr_i32(&b);
        tf->gunner = spr_i32(&b);
        tf->target_ent = spr_i32(&b);
        tf->manual_mode = spr_i32(&b);
        tf->firing = spr_i32(&b);
        tf->next_fire_ms = spr_i32(&b) + delta;
        tf->next_snd_ms = spr_i32(&b) + delta;
    }

    /* 12. Pending notifies */
    if (g->pending_notifies && g->pending_notify_cap > 0)
        memset(g->pending_notifies, 0, (size_t)g->pending_notify_cap * sizeof(CodPendingNotify));
    count = spr_i32(&b);
    if (b.err || count < 0 || count > COD_PENDING_NOTIFIES_MAX) { free(payload); return 0; }
    for (i = 0; i < count && !b.err; ++i) {
        int idx = spr_i32(&b);
        if (idx < 0 || idx >= COD_PENDING_NOTIFIES_MAX) { b.err = 1; break; }
        if (idx >= g->pending_notify_cap && !pending_notify_ensure_cap(g, idx + 1)) { b.err = 1; break; }
        CodPendingNotify* pn = &g->pending_notifies[idx];
        pn->active = 1;
        pn->entity = spr_i32(&b);
        pn->fire_ms = spr_i32(&b) + delta;
        spr_str(&b, pn->event, sizeof(pn->event));
        spr_str(&b, pn->note, sizeof(pn->note));
    }

    /* 13. Full GSC VM deserialize */
    vm_size = spr_u32(&b);
    if (b.err || vm_size > b.len - b.pos) {
        free(payload);
        sp_hud_notify(g, "Savegame VM block truncated.");
        return 0;
    }
    if (!gsc_runtime_deserialize(g->runtime, b.data + b.pos, vm_size)) {
        free(payload);
        sp_hud_notify(g, "Failed to restore GSC VM state.");
        return 0;
    }
    b.pos += vm_size;
    gsc_runtime_rebase_time(g->runtime, g->scene_now);
    sp_paths_restore(g);
    for (i=0; i<COD_MAX_ACTORS; ++i)
        if (g->actors[i].active) {
            g->actors[i].anim_mode = sp_flag(g,g->actors[i].entity,"@animMode");
            g->actors[i].cant_attack_from_cover = sp_flag(g,g->actors[i].entity,"@cantAttackFromCover");
            if (ver < 3u && sp_flag(g, g->actors[i].entity, "@fakeAI")) {
                CodEntState* es = ent_state_find_or_add(g, g->actors[i].entity);
                if (es) es->fake_ai = 1;
            }
        }
    if (ver < 3u && g->ent_states) {
        for (i = 0; i < g->ent_state_cap; ++i) {
            if (g->ent_states[i].active && sp_flag(g, g->ent_states[i].entity, "@fakeAI"))
                g->ent_states[i].fake_ai = 1;
        }
    }
    /* 14. Generic entity states (v3+) */
    if (ver >= 3u) {
        if (g->ent_states && g->ent_state_cap > 0)
            memset(g->ent_states, 0, (size_t)g->ent_state_cap * sizeof(CodEntState));
        count = spr_i32(&b);
        if (b.err || count < 0 || count > COD_ENT_STATES_MAX || !ent_state_ensure_cap(g, count)) {
            free(payload);
            sp_hud_notify(g, "Savegame entity state block invalid.");
            return 0;
        }
        for (i = 0; i < count && !b.err; ++i) {
            int ent = spr_i32(&b);
            CodEntState* es = ent_state_find_or_add(g, ent);
            if (!es) { b.err = 1; break; }
            es->fake_ai = spr_i32(&b);
            spr_str(&b, es->anim_tree, sizeof(es->anim_tree));
            spr_str(&b, es->body_clip, sizeof(es->body_clip));
            spr_str(&b, es->face_clip, sizeof(es->face_clip));
            es->body_rate = spr_f32(&b);
            es->face_rate = spr_f32(&b);
            es->body_once = spr_i32(&b);
            es->body_start_ms = spr_i32(&b);
            if (es->body_start_ms) es->body_start_ms += delta;
            es->face_end_ms = spr_i32(&b);
            if (es->face_end_ms) es->face_end_ms += delta;
            es->attach_count = spr_i32(&b);
            if (es->attach_count < 0 || es->attach_count > 8) { b.err = 1; break; }
            for (j = 0; j < es->attach_count && !b.err; ++j) {
                spr_str(&b, es->attachments[j].model, sizeof(es->attachments[j].model));
                spr_str(&b, es->attachments[j].tag, sizeof(es->attachments[j].tag));
                es->attachments[j].ignore = spr_i32(&b);
                es->attachments[j].ent_id = spr_i32(&b);
                es->attachments[j].z_offset = spr_f32(&b);
                es->attachments[j].pitch_offset = spr_f32(&b);
                es->attachments[j].yaw_offset = spr_f32(&b);
            }
            if (!b.err && g->imp->api_version >= 22 && g->imp->entity_attach) {
                g->imp->entity_attach(g->eng, es->entity, 2, "", "");
                for (j = 0; j < es->attach_count; ++j) {
                    if (es->attachments[j].model[0]) {
                        char mpath[256], lpath[256], *p;
                        snprintf(mpath, sizeof(mpath), "%s%s",
                                 strncmp(es->attachments[j].model, "xmodel/", 7) ? "xmodel/" : "",
                                 es->attachments[j].model);
                        if (!g->imp->entity_attach(g->eng, es->entity, 1, mpath, es->attachments[j].tag)) {
                            snprintf(lpath, sizeof(lpath), "%s", mpath);
                            for (p = lpath; *p; ++p) *p = (char)tolower((unsigned char)*p);
                            (void)g->imp->entity_attach(g->eng, es->entity, 1, lpath, es->attachments[j].tag);
                        }
                    }
                }
            }
            if (!b.err && g->imp->api_version >= 17 && g->imp->entity_animation &&
                (es->body_clip[0] || (es->face_end_ms > g->scene_now && es->face_clip[0]))) {
                hxSGAnimation anim;
                memset(&anim, 0, sizeof(anim));
                if (es->body_clip[0]) {
                    anim.clips[0] = es->body_clip;
                    anim.rates[0] = es->body_rate > 0.f ? es->body_rate : 1.f;
                    anim.once_mask |= (unsigned)(es->body_once & 1);
                }
                if (es->face_end_ms > g->scene_now && es->face_clip[0]) {
                    anim.clips[2] = es->face_clip;
                    anim.rates[2] = es->face_rate > 0.f ? es->face_rate : 1.f;
                    anim.once_mask |= 4u;
                }
                g->imp->entity_animation(g->eng, es->entity, &anim);
            }
        }
        if (b.err) {
            free(payload);
            sp_hud_notify(g, "Savegame entity state block truncated.");
            return 0;
        }
    }
    g->history_size = g->history_next = 0;
    free(payload);

    /* Apply player vitals, position, angles, weapons, and HUD/objectives to engine. */
    if (g->imp->api_version >= 12 && g->imp->player_state) {
        ps.mask = HX_PLAYER_ORIGIN | HX_PLAYER_ANGLES | HX_PLAYER_HEALTH |
                  HX_PLAYER_TEAM | HX_PLAYER_VIEW_VARIANT;
        g->imp->player_state(g->eng, 0, &ps, NULL);
    }
    if (g->imp->player_take_weapons) g->imp->player_take_weapons(g->eng, 0);
    for (i = 0; i < 4; ++i) {
        if (!slot_weapons[i][0]) continue;
        if (g->imp->player_give_weapon) g->imp->player_give_weapon(g->eng, 0, slot_weapons[i]);
        if (g->imp->api_version >= 12 && g->imp->player_weapon) {
            if (slot_clips[i] >= 0)
                g->imp->player_weapon(g->eng, 0, HX_WEAPON_SET_CLIP, i, slot_weapons[i], slot_clips[i]);
            if (slot_stocks[i] >= 0)
                g->imp->player_weapon(g->eng, 0, HX_WEAPON_SET_STOCK, i, slot_weapons[i], slot_stocks[i]);
        }
    }
    if (active_weapon[0] && g->imp->api_version >= 12 && g->imp->player_weapon) {
        g->imp->player_weapon(g->eng, 0, HX_WEAPON_SWITCH, -1, active_weapon, 0);
    }

    for (i = 0; i < 32; ++i) if (g->objectives[i].active) objective_sync(g, i);
    for (i = 0; i < 128; ++i) if (g->hud[i].active) presentation_sync(g, i);
    sp_sync_friendly_compass(g);
    fog_publish(g, g->scene_now);
    g->sp_actors_grounded = 1;
    sp_hud_notify(g, "Game Loaded");
    return 1;
}

static int sp_save_console_command(CodGame* g, const char* cmd) {
    char verb[32], arg[96];
    int n;
    if (!g || !g->singleplayer || !cmd || !cmd[0]) return 0;
    verb[0] = arg[0] = '\0';
    n = sscanf(cmd, "%31s %95s", verb, arg);
    if (n <= 0) return 0;

    if (!strcmp(verb, "quicksave")) {
        sp_save_game(g, "quicksave", COD_SAVE_KIND_QUICKSAVE, NULL);
        return 1;
    }
    if (!strcmp(verb, "quickload")) {
        sp_request_load_game(g, "quicksave");
        return 1;
    }
    if (!strcmp(verb, "savegame")) {
        const char* target = (n >= 2) ? arg : NULL;
        int kind = (target && !strcmp(target, "quicksave"))
            ? COD_SAVE_KIND_QUICKSAVE : COD_SAVE_KIND_MANUAL;
        sp_save_game(g, target, kind, NULL);
        return 1;
    }
    if (!strcmp(verb, "loadgame")) {
        sp_request_load_game(g, (n >= 2) ? arg : NULL);
        return 1;
    }
    if (!strcmp(verb, "loadgame_continue")) {
        char save_dir[1024], latest[64];
        const char* last = (g->imp && g->imp->cvar_string)
            ? g->imp->cvar_string(g->eng, "ui_sp_last_save") : NULL;
        if (last && last[0] && sp_request_load_game(g, last)) return 1;
        sp_save_dir(g, save_dir, sizeof(save_dir));
        if (cod_save_find_latest(save_dir, latest, sizeof(latest)) &&
            sp_request_load_game(g, latest)) return 1;
        if (g->map[0] && g->imp && g->imp->request_map) {
            g->imp->request_map(g->eng, g->map);
            return 1;
        }
        return 1;
    }
    if (!strcmp(verb, "loadgame_restart")) {
        if (g->map[0] && g->imp && g->imp->request_map) {
            g->imp->request_map(g->eng, g->map);
            return 1;
        }
        return 1;
    }
    return 0;
}
