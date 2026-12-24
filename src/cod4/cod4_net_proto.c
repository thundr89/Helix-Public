/*
 * CoD4 1.7 wire protocol implementation.
 * Ported from janost/vcod (GPL-3.0) crates/cod4/src/net/{delta,parse,clmsg}.rs.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "cod4_net_proto.h"
#include "cod4_net_fields.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define COD4_ENTITY_LC_FIELDS 61

typedef struct Cod4DeltaCtx {
    int32_t time;
    float map_center[3];
} Cod4DeltaCtx;

float cod4_u32_to_f32(uint32_t u) {
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

uint32_t cod4_f32_to_u32(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof(u));
    return u;
}

static int min_bits_u32(uint32_t n) {
    int b = 0;
    while (n > 0) {
        n >>= 1;
        b++;
    }
    return b;
}

static int32_t cvtt_f32(float f) {
    if (f >= -2147483648.0f && f < 2147483648.0f) return (int32_t)f;
    return (int32_t)0x80000000u;
}

static uint32_t short_angle_to_u32(int16_t units) {
    float deg = (float)((double)units * (360.0 / 65536.0));
    return cod4_f32_to_u32(deg);
}

static uint32_t read_intfloat(Cod4MsgReader* r, uint32_t from, int low_bits, int zero_mode) {
    int bias = 1 << (low_bits + 7);
    if (zero_mode != 0 && cod4_msg_read_bits(r, 1) == 0) {
        if (zero_mode == 1) { /* Signed zero */
            return ((uint32_t)cod4_msg_read_bits(r, 1)) << 31;
        }
        return 0;
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        return ((uint32_t)cod4_msg_read_long(r)) ^ from;
    }
    {
        uint32_t low = (uint32_t)cod4_msg_read_bits(r, low_bits);
        uint32_t hi = (uint32_t)cod4_msg_read_byte(r);
        int32_t v = (int32_t)((hi << low_bits) | low);
        int32_t old = cvtt_f32(cod4_u32_to_f32(from));
        int32_t n = (int32_t)(((uint32_t)v ^ (uint32_t)(old + bias)) - (uint32_t)bias);
        return cod4_f32_to_u32((float)n);
    }
}

static uint32_t read_origin_axis(Cod4MsgReader* r, const Cod4DeltaCtx* ctx, int axis, uint32_t from) {
    float base = cod4_u32_to_f32(from);
    double units;
    if (cod4_msg_read_bits(r, 1) != 0) {
        int32_t centre = cvtt_f32(ctx->map_center[axis] + 0.5f);
        int32_t biased_old = (int32_t)((uint32_t)cvtt_f32(base) - (uint32_t)centre + 0x8000u);
        int32_t v = (int32_t)((uint32_t)cod4_msg_read_bits(r, 16) ^ (uint32_t)biased_old);
        units = (double)(int32_t)((uint32_t)v - 0x8000u + (uint32_t)centre);
    } else {
        int32_t step = cod4_msg_read_bits(r, 7) - 64;
        units = (double)base + (double)step;
    }
    return cod4_f32_to_u32((float)units);
}

static uint32_t read_delta_field(Cod4MsgReader* r, const Cod4DeltaCtx* ctx,
                                 uint32_t from, const Cod4NetField* f) {
    int bits = f->bits;
    if (f->hint != 2 && cod4_msg_read_bits(r, 1) == 0) {
        return from;
    }
    if (bits == -85 && cod4_msg_read_bits(r, 1) != 0) {
        uint8_t a = (uint8_t)((from >> 24) & 0xffu);
        uint8_t na = a ? 0u : 0xffu;
        return (from & 0x00ffffffu) | ((uint32_t)na << 24);
    }
    switch (bits) {
        case 0:
            return read_intfloat(r, from, 5, 1);
        case -89:
            return read_intfloat(r, from, 5, 0);
        case -99:
            return read_intfloat(r, from, 4, 2);
        case -88:
            return ((uint32_t)cod4_msg_read_long(r)) ^ from;
        case -98:
            if (cod4_msg_read_bits(r, 1) != 0) {
                uint32_t b0 = cod4_msg_read_byte(r);
                uint32_t b1 = cod4_msg_read_byte(r);
                uint32_t b2 = cod4_msg_read_byte(r);
                return b0 | (b1 << 8) | (b2 << 16);
            } else {
                uint32_t bit_idx = (uint32_t)cod4_msg_read_bits(r, 5);
                return from ^ (1u << bit_idx);
            }
        case -97:
            if (cod4_msg_read_bits(r, 1) != 0) {
                return (uint32_t)cod4_msg_read_long(r);
            } else {
                int32_t ago = cod4_msg_read_bits(r, 8);
                return (uint32_t)(ctx->time - ago);
            }
        case -96:
            if (cod4_msg_read_bits(r, 1) != 0) return COD4_ENTITYNUM_WORLD;
            if (cod4_msg_read_bits(r, 1) != 0) return 0;
            {
                uint32_t lo = (uint32_t)cod4_msg_read_bits(r, 2);
                uint32_t hi = (uint32_t)cod4_msg_read_byte(r);
                return lo | (hi << 2);
            }
        case -95:
            return (uint32_t)cod4_msg_read_bits(r, 7) * 100u;
        case -94:
        case -93:
            return (uint32_t)cod4_msg_read_byte(r);
        case -92:
            return read_origin_axis(r, ctx, 0, from);
        case -91:
            return read_origin_axis(r, ctx, 1, from);
        case -90:
            return read_origin_axis(r, ctx, 2, from);
        case -100: {
            uint32_t v;
            if (cod4_msg_read_bits(r, 1) == 0) return 0;
            v = short_angle_to_u32(cod4_msg_read_short(r));
            return (v == 0) ? 1u : v;
        }
        case -87:
            return short_angle_to_u32(cod4_msg_read_short(r));
        case -86: {
            float sc = (float)((double)cod4_msg_read_bits(r, 5) / 10.0 + 1.4);
            return cod4_f32_to_u32(sc);
        }
        case -85: {
            uint32_t rgba = from;
            if (cod4_msg_read_bits(r, 1) == 0) {
                uint32_t r8 = cod4_msg_read_byte(r);
                uint32_t g8 = cod4_msg_read_byte(r);
                uint32_t b8 = cod4_msg_read_byte(r);
                rgba = (rgba & 0xff000000u) | r8 | (g8 << 8) | (b8 << 16);
            }
            {
                uint32_t a8 = ((uint32_t)cod4_msg_read_bits(r, 5) << 3) & 0xffu;
                return (rgba & 0x00ffffffu) | (a8 << 24);
            }
        }
        default: {
            int width = bits < 0 ? -bits : bits;
            uint32_t mask, v, sign;
            if (cod4_msg_read_bits(r, 1) == 0) return 0;
            mask = (width >= 32) ? 0xffffffffu : ((1u << width) - 1u);
            v = (((uint32_t)cod4_msg_read_packed_bits(r, width)) ^ from) & mask;
            if (bits < 0 && width < 32) {
                sign = 1u << (width - 1);
                if (v & sign) v |= ~mask;
            }
            return v;
        }
    }
}

static int read_entity_index(Cod4MsgReader* r, int32_t* last, int index_bits, uint32_t* out_num) {
    if (cod4_msg_read_bits(r, 1) != 0) {
        *last += 1;
    } else if (index_bits != COD4_GENTITYNUM_BITS || cod4_msg_read_bits(r, 1) != 0) {
        *last = cod4_msg_read_bits(r, index_bits);
    } else {
        *last += cod4_msg_read_bits(r, 4);
    }
    if (r->overflowed || *last < 0) return 0;
    *out_num = (uint32_t)*last;
    return 1;
}

/* Returns: 1 = kept/updated in *to, 0 = removed, -1 = error */
static int read_delta_entity(Cod4MsgReader* r, const Cod4DeltaCtx* ctx,
                             const Cod4EntityState* from, uint32_t number,
                             Cod4EntityState* to) {
    int lc, i;
    uint32_t etype;
    const Cod4FieldTable* tbl;
    if (cod4_msg_read_bits(r, 1) != 0) return 0; /* removed */
    *to = *from;
    to->words[0] = number;
    if (cod4_msg_read_bits(r, 1) == 0) return 1; /* unchanged */
    lc = cod4_msg_read_bits(r, min_bits_u32(COD4_ENTITY_LC_FIELDS));
    if (r->overflowed || lc < 0) return -1;
    if (lc > 0) {
        const Cod4NetField* ef = &COD4_FIELDS_ENTITY_GENERAL[0];
        to->words[ef->offset / 4] = read_delta_field(r, ctx, from->words[ef->offset / 4], ef);
    }
    etype = to->words[1];
    tbl = &COD4_ENTITY_TABLES[etype < 17u ? etype : 17u];
    if (lc > tbl->count) return -1;
    for (i = 1; i < lc; ++i) {
        const Cod4NetField* f = &tbl->fields[i];
        int w = f->offset / 4;
        to->words[w] = read_delta_field(r, ctx, from->words[w], f);
    }
    return r->overflowed ? -1 : 1;
}

static int read_delta_client(Cod4MsgReader* r, const Cod4DeltaCtx* ctx,
                             const Cod4ClientState* from, uint32_t number,
                             Cod4ClientState* to) {
    int lc, i;
    if (cod4_msg_read_bits(r, 1) != 0) return 0; /* removed */
    *to = *from;
    to->words[0] = number;
    if (cod4_msg_read_bits(r, 1) == 0) return 1; /* unchanged */
    lc = cod4_msg_read_bits(r, min_bits_u32(COD4_FIELDS_CLIENT_STATE_COUNT));
    if (r->overflowed || lc < 0 || lc > COD4_FIELDS_CLIENT_STATE_COUNT) return -1;
    for (i = 0; i < lc; ++i) {
        const Cod4NetField* f = &COD4_FIELDS_CLIENT_STATE[i];
        int w = f->offset / 4;
        to->words[w] = read_delta_field(r, ctx, from->words[w], f);
    }
    return r->overflowed ? -1 : 1;
}

static int read_delta_hudelems(Cod4MsgReader* r, const Cod4DeltaCtx* ctx,
                               const Cod4HudElem from[COD4_MAX_HUDELEMS],
                               Cod4HudElem to[COD4_MAX_HUDELEMS]) {
    int inuse = cod4_msg_read_bits(r, 5);
    int i, k;
    if (inuse > COD4_MAX_HUDELEMS) return 0;
    for (i = 0; i < inuse; ++i) {
        int lc = cod4_msg_read_bits(r, 6);
        if (lc < 0 || lc >= COD4_FIELDS_HUDELEM_COUNT) return 0;
        for (k = 0; k <= lc; ++k) {
            const Cod4NetField* f = &COD4_FIELDS_HUDELEM[k];
            int w = f->offset / 4;
            to[i].words[w] = read_delta_field(r, ctx, from[i].words[w], f);
        }
    }
    for (i = inuse; i < COD4_MAX_HUDELEMS; ++i) {
        if (to[i].words[0] == 0) break;
        memset(&to[i], 0, sizeof(to[i]));
    }
    return !r->overflowed;
}

static int read_delta_playerstate(Cod4MsgReader* r, const Cod4DeltaCtx* ctx,
                                  const Cod4PlayerState* from, Cod4PlayerState* to) {
    static const Cod4PlayerState zero_ps;
    const Cod4PlayerState* base_ps = from ? from : &zero_ps;
    int lc, i, j;

    *to = *base_ps;
    to->origin_sent = cod4_msg_read_bits(r, 1);
    lc = cod4_msg_read_bits(r, min_bits_u32(COD4_FIELDS_PLAYER_STATE_COUNT));
    if (r->overflowed || lc < 0 || lc > COD4_FIELDS_PLAYER_STATE_COUNT) return 0;

    for (i = 0; i < lc; ++i) {
        const Cod4NetField* f = &COD4_FIELDS_PLAYER_STATE[i];
        int w = f->offset / 4;
        uint32_t base_w = (to->origin_sent && f->hint == 3) ? 0u : base_ps->words[w];
        to->words[w] = read_delta_field(r, ctx, base_w, f);
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        uint32_t mask = (uint32_t)cod4_msg_read_bits(r, 5);
        for (i = 0; i < 3; ++i) {
            if (mask & (1u << i)) to->stats[i] = (int32_t)cod4_msg_read_short(r);
        }
        if (mask & 8u) to->stats[3] = cod4_msg_read_bits(r, 6);
        if (mask & 16u) to->stats[4] = (int32_t)cod4_msg_read_byte(r);
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        for (j = 0; j < 4; ++j) {
            if (cod4_msg_read_bits(r, 1) != 0) {
                uint16_t mask = (uint16_t)cod4_msg_read_short(r);
                for (i = 0; i < 16; ++i) {
                    if (mask & (1u << i)) to->ammo[j * 16 + i] = (int32_t)cod4_msg_read_short(r);
                }
            }
        }
    }
    for (j = 0; j < 8; ++j) {
        if (cod4_msg_read_bits(r, 1) != 0) {
            uint16_t mask = (uint16_t)cod4_msg_read_short(r);
            for (i = 0; i < 16; ++i) {
                if (mask & (1u << i)) to->ammoclip[j * 16 + i] = (int32_t)cod4_msg_read_short(r);
            }
        }
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        for (i = 0; i < COD4_MAX_OBJECTIVES; ++i) {
            to->objectives[i].state = (uint32_t)cod4_msg_read_bits(r, 3);
            if (cod4_msg_read_bits(r, 1) != 0) {
                for (j = 0; j < COD4_FIELDS_OBJECTIVE_COUNT; ++j) {
                    const Cod4NetField* f = &COD4_FIELDS_OBJECTIVE[j];
                    int w = f->offset / 4;
                    to->objectives[i].words[w] =
                        read_delta_field(r, ctx, base_ps->objectives[i].words[w], f);
                }
            }
        }
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        if (!read_delta_hudelems(r, ctx, base_ps->hud_archival, to->hud_archival)) return 0;
        if (!read_delta_hudelems(r, ctx, base_ps->hud_current, to->hud_current)) return 0;
    }
    if (cod4_msg_read_bits(r, 1) != 0) {
        for (i = 0; i < 128; ++i) {
            to->weapon_models[i] = cod4_msg_read_byte(r);
        }
    }
    return !r->overflowed;
}

int cod4_info_value(const char* info, const char* key, char* out, size_t out_cap) {
    size_t klen;
    const char* p;
    if (!info || !key || !out || out_cap == 0) return 0;
    out[0] = '\0';
    klen = strlen(key);
    p = info;
    if (*p == '\\') p++;
    while (*p) {
        const char* kstart = p;
        const char* kend = strchr(p, '\\');
        const char* vstart;
        const char* vend;
        size_t kl, vl;
        if (!kend) break;
        kl = (size_t)(kend - kstart);
        vstart = kend + 1;
        vend = strchr(vstart, '\\');
        vl = vend ? (size_t)(vend - vstart) : strlen(vstart);
        if (kl == klen && strncmp(kstart, key, klen) == 0) {
            if (vl >= out_cap) vl = out_cap - 1;
            memcpy(out, vstart, vl);
            out[vl] = '\0';
            return 1;
        }
        p = vend ? vend + 1 : vstart + vl;
    }
    return 0;
}

static void parse_map_center(const char* s, float out[3]) {
    out[0] = out[1] = out[2] = 0.0f;
    if (!s || !*s) return;
    (void)sscanf(s, "%f %f %f", &out[0], &out[1], &out[2]);
}

static void set_configstring(Cod4ClientStateMachine* cl, int idx, const char* val) {
    size_t n;
    char* copy;
    if (idx < 0 || idx >= COD4_MAX_CONFIGSTRINGS) return;
    free(cl->configstrings[idx]);
    cl->configstrings[idx] = NULL;
    if (!val) return;
    n = strlen(val);
    copy = (char*)malloc(n + 1);
    if (!copy) return;
    memcpy(copy, val, n + 1);
    cl->configstrings[idx] = copy;

    if (idx == COD4_CS_MAPCENTER) {
        parse_map_center(copy, cl->map_center);
    } else if (idx == COD4_CS_SERVERINFO) {
        (void)cod4_info_value(copy, "mapname", cl->map_name, sizeof(cl->map_name));
        (void)cod4_info_value(copy, "g_gametype", cl->gametype, sizeof(cl->gametype));
    } else if (idx == COD4_CS_SYSTEMINFO) {
        char buf[32];
        if (cod4_info_value(copy, "sv_serverid", buf, sizeof(buf))) {
            cl->server_id = atoi(buf);
        }
    }
}

int cod4_client_init(Cod4ClientStateMachine* cl) {
    memset(cl, 0, sizeof(*cl));
    cod4_huff_init(&cl->huff);
    cl->baselines = (Cod4EntityState*)calloc(1024, sizeof(Cod4EntityState));
    cl->snap_ring = (Cod4Snapshot*)calloc(COD4_PACKET_BACKUP, sizeof(Cod4Snapshot));
    if (!cl->baselines || !cl->snap_ring) {
        cod4_client_free(cl);
        return 0;
    }
    cl->last_snap_slot = -1;
    return 1;
}

void cod4_client_reset_gamestate(Cod4ClientStateMachine* cl) {
    int i;
    if (!cl) return;
    for (i = 0; i < COD4_MAX_CONFIGSTRINGS; ++i) {
        free(cl->configstrings[i]);
        cl->configstrings[i] = NULL;
    }
    if (cl->baselines) memset(cl->baselines, 0, 1024 * sizeof(Cod4EntityState));
    memset(cl->baseline_present, 0, sizeof(cl->baseline_present));
    if (cl->snap_ring) memset(cl->snap_ring, 0, COD4_PACKET_BACKUP * sizeof(Cod4Snapshot));
    cl->have_gamestate = 0;
    cl->have_snap = 0;
    cl->last_snap_slot = -1;
    cl->map_center[0] = cl->map_center[1] = cl->map_center[2] = 0.0f;
    cl->map_name[0] = '\0';
    cl->gametype[0] = '\0';
}

void cod4_client_free(Cod4ClientStateMachine* cl) {
    if (!cl) return;
    cod4_client_reset_gamestate(cl);
    free(cl->baselines);
    free(cl->snap_ring);
    cl->baselines = NULL;
    cl->snap_ring = NULL;
}

static int parse_gamestate(Cod4ClientStateMachine* cl, Cod4MsgReader* r) {
    int32_t last_ent = -1;
    cod4_client_reset_gamestate(cl);
    cl->server_command_seq = cod4_msg_read_long(r);
    for (;;) {
        uint8_t op = cod4_msg_read_byte(r);
        if (r->overflowed) return 0;
        if (op == COD4_SVC_EOF) break;
        if (op == COD4_SVC_CONFIGSTRING) {
            uint16_t count = (uint16_t)cod4_msg_read_short(r);
            int32_t last = -1;
            uint16_t k;
            char strbuf[4096];
            for (k = 0; k < count; ++k) {
                int32_t idx = cod4_msg_read_bits(r, 1) ? (last + 1) : cod4_msg_read_bits(r, 12);
                if (idx < 0 || idx >= COD4_MAX_CONFIGSTRINGS) return 0;
                cod4_msg_read_string(r, strbuf, sizeof(strbuf));
                if (r->overflowed) return 0;
                set_configstring(cl, idx, strbuf);
                last = idx;
            }
        } else if (op == COD4_SVC_BASELINE) {
            uint32_t num = 0;
            Cod4DeltaCtx ctx;
            Cod4EntityState zero_ent, out_ent;
            int rc;
            if (!read_entity_index(r, &last_ent, COD4_GENTITYNUM_BITS, &num) || num >= 1024u)
                return 0;
            ctx.time = 0;
            memcpy(ctx.map_center, cl->map_center, sizeof(ctx.map_center));
            memset(&zero_ent, 0, sizeof(zero_ent));
            rc = read_delta_entity(r, &ctx, &zero_ent, num, &out_ent);
            if (rc <= 0) return 0;
            cl->baselines[num] = out_ent;
            cl->baseline_present[num] = 1;
        } else {
            return 0;
        }
    }
    cl->client_num = cod4_msg_read_long(r);
    cl->checksum_feed = cod4_msg_read_long(r);
    if (r->overflowed) return 0;
    cl->have_gamestate = 1;
    if (cl->on_gamestate) cl->on_gamestate(cl->cb_userdata);
    return 1;
}

static int parse_snapshot(Cod4ClientStateMachine* cl, Cod4MsgReader* r, int32_t msg_num) {
    int32_t server_time, delta, base_num;
    uint8_t snap_flags;
    const Cod4Snapshot* old = NULL;
    Cod4Snapshot* dst;
    Cod4DeltaCtx ctx;
    int oi, last_idx;
    int slot;

    if (!cl->have_gamestate) return 0;
    server_time = cod4_msg_read_long(r);
    delta = (int32_t)cod4_msg_read_byte(r);
    snap_flags = cod4_msg_read_byte(r);
    base_num = (delta == 0) ? -1 : (msg_num - delta);
    if (base_num > 0) {
        int bslot = base_num & (COD4_PACKET_BACKUP - 1);
        if (cl->snap_ring[bslot].valid && cl->snap_ring[bslot].message_num == base_num) {
            old = &cl->snap_ring[bslot];
        } else {
            return 0;
        }
    }

    slot = msg_num & (COD4_PACKET_BACKUP - 1);
    dst = &cl->snap_ring[slot];
    if (dst == old) {
        /* Should not happen for delta < 32, guard just in case */
        return 0;
    }
    memset(dst, 0, sizeof(*dst));
    dst->message_num = msg_num;
    dst->server_time = server_time;
    dst->delta_num = delta;
    dst->snap_flags = snap_flags;

    ctx.time = server_time;
    memcpy(ctx.map_center, cl->map_center, sizeof(ctx.map_center));

    if (!read_delta_playerstate(r, &ctx, old ? &old->ps : NULL, &dst->ps)) return 0;

    /* Entities */
    oi = 0;
    last_idx = -1;
    for (;;) {
        uint32_t num = 0;
        Cod4EntityState base_ent, out_ent;
        int rc;
        if (!read_entity_index(r, &last_idx, COD4_GENTITYNUM_BITS, &num)) return 0;
        if (num == COD4_ENTITYNUM_NONE) break;
        if (num > COD4_ENTITYNUM_NONE) return 0;
        while (old && oi < old->entity_count && old->entities[oi].words[0] < num) {
            if (dst->entity_count < COD4_MAX_SNAP_ENTITIES) {
                dst->entities[dst->entity_count++] = old->entities[oi];
            }
            oi++;
        }
        if (old && oi < old->entity_count && old->entities[oi].words[0] == num) {
            base_ent = old->entities[oi++];
        } else if (cl->baseline_present[num]) {
            base_ent = cl->baselines[num];
        } else {
            memset(&base_ent, 0, sizeof(base_ent));
        }
        rc = read_delta_entity(r, &ctx, &base_ent, num, &out_ent);
        if (rc < 0) return 0;
        if (rc > 0 && dst->entity_count < COD4_MAX_SNAP_ENTITIES) {
            dst->entities[dst->entity_count++] = out_ent;
        }
    }
    while (old && oi < old->entity_count) {
        if (dst->entity_count < COD4_MAX_SNAP_ENTITIES) {
            dst->entities[dst->entity_count++] = old->entities[oi];
        }
        oi++;
    }

    /* Clients */
    oi = 0;
    last_idx = -1;
    while (cod4_msg_read_bits(r, 1) != 0) {
        uint32_t num = 0;
        Cod4ClientState base_cl, out_cl;
        int rc;
        if (!read_entity_index(r, &last_idx, COD4_CLIENTNUM_BITS, &num)) return 0;
        while (old && oi < old->client_count && old->clients[oi].words[0] < num) {
            if (dst->client_count < COD4_MAX_SNAP_CLIENTS) {
                dst->clients[dst->client_count++] = old->clients[oi];
            }
            oi++;
        }
        if (old && oi < old->client_count && old->clients[oi].words[0] == num) {
            base_cl = old->clients[oi++];
        } else {
            memset(&base_cl, 0, sizeof(base_cl));
        }
        rc = read_delta_client(r, &ctx, &base_cl, num, &out_cl);
        if (rc < 0) return 0;
        if (rc > 0 && dst->client_count < COD4_MAX_SNAP_CLIENTS) {
            dst->clients[dst->client_count++] = out_cl;
        }
    }
    while (old && oi < old->client_count) {
        if (dst->client_count < COD4_MAX_SNAP_CLIENTS) {
            dst->clients[dst->client_count++] = old->clients[oi];
        }
        oi++;
    }

    if (r->overflowed) return 0;
    dst->valid = 1;
    cl->last_snap_slot = slot;
    cl->have_snap = 1;
    if (cl->on_snapshot) cl->on_snapshot(cl->cb_userdata, dst);
    return 1;
}

int cod4_client_parse_server_message(Cod4ClientStateMachine* cl, uint32_t seq,
                                     const uint8_t* comp_block, size_t comp_len) {
    uint8_t* plain;
    size_t plain_len;
    Cod4MsgReader r;
    int ok = 1;

    plain = (uint8_t*)malloc(COD4_NET_MAX_MSGLEN);
    if (!plain) return 0;
    plain_len = cod4_huff_decompress(&cl->huff, comp_block, comp_len, plain, COD4_NET_MAX_MSGLEN);
    cod4_msg_reader_init(&r, plain, plain_len);

    for (;;) {
        uint8_t op = cod4_msg_read_byte(&r);
        if (r.overflowed) {
            ok = 0;
            break;
        }
        if (op == COD4_SVC_EOF) break;
        if (op == COD4_SVC_NOP) continue;
        if (op == COD4_SVC_SERVERCOMMAND) {
            int32_t cseq = cod4_msg_read_long(&r);
            char text[2048];
            cod4_msg_read_string(&r, text, sizeof(text));
            if (r.overflowed) {
                ok = 0;
                break;
            }
            if (cseq > cl->server_command_seq) cl->server_command_seq = cseq;
            if (cl->on_server_cmd) cl->on_server_cmd(cl->cb_userdata, cseq, text);
        } else if (op == COD4_SVC_GAMESTATE) {
            if (!parse_gamestate(cl, &r)) {
                ok = 0;
                break;
            }
        } else if (op == COD4_SVC_SNAPSHOT) {
            if (!parse_snapshot(cl, &r, (int32_t)seq)) {
                ok = 0;
                break;
            }
        } else {
            ok = 0;
            break;
        }
    }
    free(plain);
    return ok;
}

/* ---- UserCmd encoder (long-branch full encoding for maximum server compatibility) ---- */

static uint32_t move_mask_of(const Cod4UserCmd* c) {
    uint32_t f = (c->forwardmove > 10) ? 1u : (c->forwardmove < -10 ? 2u : 0u);
    uint32_t r = (c->rightmove > 10) ? 1u : (c->rightmove < -10 ? 2u : 0u);
    return f | (r << 2);
}

static void write_keyed_bit(Cod4MsgWriter* w, int on, int32_t key) {
    cod4_msg_write_bits(w, ((on ? 1 : 0) ^ key) & 1, 1);
}

static void write_usercmd_full(Cod4MsgWriter* w, int32_t key,
                               const Cod4UserCmd* from, const Cod4UserCmd* to) {
    uint32_t dt = (uint32_t)(to->server_time - from->server_time);
    int stepped = dt < 256u;
    int32_t tk = key ^ to->server_time;

    cod4_msg_write_bits(w, stepped ? 1 : 0, 1);
    if (stepped) cod4_msg_write_byte(w, (uint8_t)dt);
    else cod4_msg_write_long(w, to->server_time);

    /* Branch::Long = bit1=1, bit2=1 */
    write_keyed_bit(w, 1, key);
    write_keyed_bit(w, 1, key);
    /* Attack bit keyed with bare key on Long branch */
    write_keyed_bit(w, (to->buttons & COD4_BTN_ATTACK) != 0, key);

    /* Pitch (short, bare key) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_short(w, (int16_t)(to->angles[0] ^ (uint16_t)key));
    /* Yaw (short, bare key) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_short(w, (int16_t)(to->angles[1] ^ (uint16_t)key));
    /* Moves (4 bits, bare key) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_bits(w, (int32_t)((move_mask_of(to) ^ (uint32_t)key) & 0xfu), 4);
    /* Roll (short, key ^ time) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_short(w, (int16_t)(to->angles[2] ^ (uint16_t)tk));
    /* Buttons >> 1 (20 bits, key ^ time) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_bits(w, (int32_t)(((to->buttons >> 1) ^ (uint32_t)tk) & 0xfffffu), 20);
    /* Weapon (7 bits, key ^ time) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_bits(w, (int32_t)((to->weapon ^ (uint32_t)tk) & 0x7fu), 7);
    /* Offhand (7 bits, key ^ time) */
    cod4_msg_write_bits(w, 1, 1);
    cod4_msg_write_bits(w, (int32_t)((to->offhand ^ (uint32_t)tk) & 0x7fu), 7);

    if (to->buttons & COD4_BTN_MELEE) {
        cod4_msg_write_bits(w, 1, 1);
        cod4_msg_write_short(w, (int16_t)(to->melee_charge_yaw ^ (uint16_t)tk));
        cod4_msg_write_bits(w, 1, 1);
        cod4_msg_write_bits(w, (int32_t)((to->melee_charge_dist ^ (uint32_t)tk) & 0xffu), 8);
    }
}

size_t cod4_build_client_ops(const Cod4ClientStateMachine* cl,
                             int32_t msg_ack, const char* key_server_cmd,
                             const int32_t* cmd_seqs, const char* const* cmd_texts, int cmd_count,
                             const Cod4UserCmd* ucmds, int ucmd_count,
                             int no_delta,
                             const float predicted_origin[3], int32_t origin_time,
                             uint8_t* out_ops, size_t out_cap) {
    Cod4MsgWriter w;
    int i;
    cod4_msg_writer_init(&w, out_ops, out_cap);

    for (i = 0; i < cmd_count; ++i) {
        cod4_msg_write_byte(&w, COD4_CLC_CLIENT_COMMAND);
        cod4_msg_write_long(&w, cmd_seqs[i]);
        cod4_msg_write_string(&w, cmd_texts[i]);
    }
    if (ucmd_count > 0 && ucmds) {
        int32_t key = cl->checksum_feed ^ msg_ack ^ cod4_com_hash_key(key_server_cmd, 32);
        Cod4UserCmd prev;
        memset(&prev, 0, sizeof(prev));
        if (ucmd_count > 32) ucmd_count = 32;
        cod4_msg_write_byte(&w, no_delta ? COD4_CLC_MOVE_NO_DELTA : COD4_CLC_MOVE);
        cod4_msg_write_byte(&w, (uint8_t)ucmd_count);
        for (i = 0; i < ucmd_count; ++i) {
            write_usercmd_full(&w, key, &prev, &ucmds[i]);
            prev = ucmds[i];
        }
        cod4_msg_write_long(&w, (int32_t)cod4_f32_to_u32(predicted_origin ? predicted_origin[0] : 0.0f));
        cod4_msg_write_long(&w, (int32_t)cod4_f32_to_u32(predicted_origin ? predicted_origin[1] : 0.0f));
        cod4_msg_write_long(&w, (int32_t)cod4_f32_to_u32(predicted_origin ? predicted_origin[2] : 0.0f));
        cod4_msg_write_long(&w, origin_time);
    }
    cod4_msg_write_byte(&w, COD4_CLC_EOF);
    return w.overflowed ? 0 : w.size;
}

/* ---- Field accessors (word offsets from COD4_FIELDS_PLAYER_STATE / ENTITY_GENERAL) ---- */

void cod4_ps_get_origin(const Cod4PlayerState* ps, float out[3]) {
    out[0] = cod4_u32_to_f32(ps->words[28 / 4]);
    out[1] = cod4_u32_to_f32(ps->words[32 / 4]);
    out[2] = cod4_u32_to_f32(ps->words[36 / 4]);
}

void cod4_ps_get_velocity(const Cod4PlayerState* ps, float out[3]) {
    out[0] = cod4_u32_to_f32(ps->words[40 / 4]);
    out[1] = cod4_u32_to_f32(ps->words[44 / 4]);
    out[2] = cod4_u32_to_f32(ps->words[48 / 4]);
}

void cod4_ps_get_viewangles(const Cod4PlayerState* ps, float out[3]) {
    out[0] = cod4_u32_to_f32(ps->words[264 / 4]);
    out[1] = cod4_u32_to_f32(ps->words[268 / 4]);
    out[2] = cod4_u32_to_f32(ps->words[272 / 4]);
}

void cod4_ps_get_delta_angles(const Cod4PlayerState* ps, float out[3]) {
    out[0] = cod4_u32_to_f32(ps->words[100 / 4]);
    out[1] = cod4_u32_to_f32(ps->words[104 / 4]);
    out[2] = cod4_u32_to_f32(ps->words[108 / 4]);
}

float cod4_ps_get_viewheight(const Cod4PlayerState* ps) {
    float vh = cod4_u32_to_f32(ps->words[280 / 4]);
    return (vh > 1.0f && vh < 128.0f) ? vh : 60.0f;
}

float cod4_ps_get_ads(const Cod4PlayerState* ps) {
    return cod4_u32_to_f32(ps->words[244 / 4]);
}

int cod4_ps_get_health(const Cod4PlayerState* ps) {
    return (int)ps->stats[0];
}

int cod4_ps_get_pm_type(const Cod4PlayerState* ps) {
    return (int)ps->words[4 / 4];
}

int cod4_ps_get_weapon(const Cod4PlayerState* ps) {
    return (int)ps->words[232 / 4];
}

int cod4_ps_get_offhand(const Cod4PlayerState* ps) {
    return (int)ps->words[224 / 4];
}

uint32_t cod4_ps_get_eflags(const Cod4PlayerState* ps) {
    return ps->words[176 / 4];
}

int cod4_ps_get_event_seq(const Cod4PlayerState* ps) {
    return (int)ps->words[180 / 4];
}

void cod4_es_get_origin(const Cod4EntityState* es, float out[3]) {
    out[0] = cod4_u32_to_f32(es->words[24 / 4]);
    out[1] = cod4_u32_to_f32(es->words[28 / 4]);
    out[2] = cod4_u32_to_f32(es->words[32 / 4]);
}

void cod4_es_get_angles(const Cod4EntityState* es, float out[3]) {
    out[0] = cod4_u32_to_f32(es->words[60 / 4]);
    out[1] = cod4_u32_to_f32(es->words[64 / 4]);
    out[2] = cod4_u32_to_f32(es->words[68 / 4]);
}

void cod4_es_get_velocity(const Cod4EntityState* es, float out[3]) {
    out[0] = cod4_u32_to_f32(es->words[36 / 4]);
    out[1] = cod4_u32_to_f32(es->words[40 / 4]);
    out[2] = cod4_u32_to_f32(es->words[44 / 4]);
}

int cod4_es_get_client_num(const Cod4EntityState* es) {
    return (int)es->words[140 / 4];
}

uint32_t cod4_es_get_eflags(const Cod4EntityState* es) {
    return es->words[8 / 4];
}
