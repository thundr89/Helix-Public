/*
 * Full GSC VM binary serialization / deserialization.
 * Included by vm.c so internal VM types stay encapsulated.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#define GSC_SAVE_MAGIC 0x4D565347u /* "GSVM" */
#define GSC_SAVE_VERSION 1u

typedef struct GscSaveBuf {
    unsigned char* data;
    size_t len;
    size_t cap;
    int err;
} GscSaveBuf;

typedef struct GscLoadBuf {
    const unsigned char* data;
    size_t len;
    size_t pos;
    int err;
} GscLoadBuf;

static void sb_reserve(GscSaveBuf* b, size_t extra) {
    if (b->err) return;
    if (extra > SIZE_MAX - b->len) { b->err = 1; return; }
    if (b->len + extra <= b->cap) return;
    size_t ncap = b->cap ? b->cap : 4096;
    while (ncap < b->len + extra) {
        if (ncap > SIZE_MAX / 2) { ncap = b->len + extra; break; }
        ncap *= 2;
    }
    unsigned char* nd = (unsigned char*)realloc(b->data, ncap);
    if (!nd) { b->err = 1; return; }
    b->data = nd;
    b->cap = ncap;
}

static void sb_bytes(GscSaveBuf* b, const void* src, size_t n) {
    if (!n || b->err) return;
    sb_reserve(b, n);
    if (b->err) return;
    memcpy(b->data + b->len, src, n);
    b->len += n;
}

static void sb_u8(GscSaveBuf* b, uint8_t v) { sb_bytes(b, &v, 1); }

static void sb_u32(GscSaveBuf* b, uint32_t v) {
    unsigned char tmp[4];
    tmp[0] = (unsigned char)(v & 0xFFu);
    tmp[1] = (unsigned char)((v >> 8) & 0xFFu);
    tmp[2] = (unsigned char)((v >> 16) & 0xFFu);
    tmp[3] = (unsigned char)((v >> 24) & 0xFFu);
    sb_bytes(b, tmp, 4);
}

static void sb_i32(GscSaveBuf* b, int32_t v) { sb_u32(b, (uint32_t)v); }

static void sb_i64(GscSaveBuf* b, int64_t v) {
    uint64_t u = (uint64_t)v;
    sb_u32(b, (uint32_t)(u & 0xFFFFFFFFu));
    sb_u32(b, (uint32_t)((u >> 32) & 0xFFFFFFFFu));
}

static void sb_f64(GscSaveBuf* b, double v) {
    uint64_t u = 0;
    memcpy(&u, &v, sizeof(u));
    sb_i64(b, (int64_t)u);
}

static void sb_str(GscSaveBuf* b, const char* s) {
    size_t n = s ? strlen(s) : 0;
    if (n > 65535u) n = 65535u;
    sb_u32(b, (uint32_t)n);
    if (n) sb_bytes(b, s, n);
}

static int lb_bytes(GscLoadBuf* b, void* dst, size_t n) {
    if (b->err || n > b->len - b->pos) { b->err = 1; return 0; }
    if (n) memcpy(dst, b->data + b->pos, n);
    b->pos += n;
    return 1;
}

static uint8_t lb_u8(GscLoadBuf* b) {
    uint8_t v = 0;
    lb_bytes(b, &v, 1);
    return v;
}

static uint32_t lb_u32(GscLoadBuf* b) {
    unsigned char tmp[4] = {0, 0, 0, 0};
    if (!lb_bytes(b, tmp, 4)) return 0;
    return (uint32_t)tmp[0] | ((uint32_t)tmp[1] << 8) |
           ((uint32_t)tmp[2] << 16) | ((uint32_t)tmp[3] << 24);
}

static int32_t lb_i32(GscLoadBuf* b) { return (int32_t)lb_u32(b); }

static int64_t lb_i64(GscLoadBuf* b) {
    uint32_t lo = lb_u32(b);
    uint32_t hi = lb_u32(b);
    return (int64_t)((uint64_t)lo | ((uint64_t)hi << 32));
}

static double lb_f64(GscLoadBuf* b) {
    uint64_t u = (uint64_t)lb_i64(b);
    double v = 0.0;
    memcpy(&v, &u, sizeof(v));
    return v;
}

static int lb_str(GscLoadBuf* b, char* dst, size_t cap) {
    uint32_t n = lb_u32(b);
    if (b->err || n >= cap || n > b->len - b->pos) { b->err = 1; return 0; }
    if (n) memcpy(dst, b->data + b->pos, n);
    dst[n] = '\0';
    b->pos += n;
    return 1;
}

static void sb_val(GscSaveBuf* b, const GscVal* v) {
    sb_u8(b, (uint8_t)v->kind);
    switch (v->kind) {
        case V_UNDEF:
            break;
        case V_INT:
        case V_FUNCTION:
            sb_i32(b, v->i);
            break;
        case V_FLOAT:
            sb_f64(b, v->f);
            break;
        case V_STR:
        case V_ISTR:
            sb_i32(b, v->s);
            break;
        case V_ANIMATION:
        case V_ANIMTREE:
            sb_i32(b, v->i);
            sb_i32(b, v->s);
            break;
        case V_VECTOR:
            sb_f64(b, v->vector[0]);
            sb_f64(b, v->vector[1]);
            sb_f64(b, v->vector[2]);
            break;
        case V_ARRAY:
            sb_i32(b, v->p ? ((const GscArr*)v->p)->arena_index : -1);
            break;
        case V_OBJECT:
            sb_i32(b, v->p ? ((const GscObj*)v->p)->arena_index : -1);
            break;
        default:
            b->err = 1;
            break;
    }
}

static GscVal lb_val(GscLoadBuf* b, const GscArena* ar, int nstr, int nfunc) {
    GscVal v = make_undef();
    uint8_t kind = lb_u8(b);
    if (b->err) return v;
    v.kind = (GscVk)kind;
    switch (v.kind) {
        case V_UNDEF:
            break;
        case V_INT:
            v.i = lb_i32(b);
            break;
        case V_FUNCTION:
            v.i = lb_i32(b);
            if (v.i < -1 || v.i >= nfunc) b->err = 1;
            break;
        case V_FLOAT:
            v.f = lb_f64(b);
            break;
        case V_STR:
        case V_ISTR:
            v.s = lb_i32(b);
            if (v.s < 0 || v.s >= nstr) b->err = 1;
            break;
        case V_ANIMATION:
        case V_ANIMTREE:
            v.i = lb_i32(b);
            v.s = lb_i32(b);
            if (v.s < 0 || v.s >= nstr) b->err = 1;
            break;
        case V_VECTOR:
            v.vector[0] = lb_f64(b);
            v.vector[1] = lb_f64(b);
            v.vector[2] = lb_f64(b);
            break;
        case V_ARRAY: {
            int32_t idx = lb_i32(b);
            if (idx == -1) {
                v.p = NULL;
            } else if (idx >= 0 && idx < ar->n && ar->kinds[idx] == 0) {
                v.p = ar->items[idx];
            } else {
                b->err = 1;
            }
            break;
        }
        case V_OBJECT: {
            int32_t idx = lb_i32(b);
            if (idx == -1) {
                v.p = NULL;
            } else if (idx >= 0 && idx < ar->n && ar->kinds[idx] == 1) {
                v.p = ar->items[idx];
            } else {
                b->err = 1;
            }
            break;
        }
        default:
            b->err = 1;
            break;
    }
    return v;
}

int gsc_runtime_serialize(const GscRuntime* r, unsigned char** out_data, size_t* out_size) {
    GscSaveBuf b;
    int i, j, k, live_threads = 0;
    if (!r || !out_data || !out_size) return 0;
    *out_data = NULL;
    *out_size = 0;
    memset(&b, 0, sizeof(b));

    sb_u32(&b, GSC_SAVE_MAGIC);
    sb_u32(&b, GSC_SAVE_VERSION);

    /* 1. Compiled program (GscProg). */
    sb_i32(&b, r->prog.ncode);
    for (i = 0; i < r->prog.ncode && !b.err; ++i) {
        const GscIns* in = &r->prog.code[i];
        sb_u8(&b, in->op);
        sb_i32(&b, in->a);
        sb_i32(&b, in->b);
        sb_i32(&b, in->str);
        if (in->op == GSC_PUSH_FLOAT) sb_f64(&b, in->f);
    }
    sb_i32(&b, r->prog.nfunc);
    for (i = 0; i < r->prog.nfunc && !b.err; ++i) {
        const GscFunc* fn = &r->prog.funcs[i];
        sb_str(&b, fn->name);
        sb_i32(&b, fn->entry);
        sb_i32(&b, fn->nparams);
        sb_i32(&b, fn->nlocals);
    }
    sb_i32(&b, r->prog.nstr);
    sb_i32(&b, r->prog.strbytes);
    for (i = 0; i < r->prog.nstr && !b.err; ++i) sb_i32(&b, r->prog.stroff[i]);
    if (r->prog.strbytes > 0) sb_bytes(&b, r->prog.strs, (size_t)r->prog.strbytes);
    sb_i32(&b, r->prog.fuel);

    /* 2. Loaded files (RtFile). */
    sb_i32(&b, r->nfiles);
    for (i = 0; i < r->nfiles && !b.err; ++i) {
        const RtFile* f = &r->files[i];
        sb_str(&b, f->path);
        sb_i32(&b, f->first);
        sb_i32(&b, f->count);
        sb_i32(&b, f->code_first);
        sb_i32(&b, f->code_count);
        sb_i32(&b, f->valid);
        sb_i32(&b, f->nimports);
        for (j = 0; j < f->nimports; ++j) sb_i32(&b, f->imports[j]);
    }

    /* 3. Arena: kinds first (so forward references resolve cleanly on load), then contents. */
    sb_i32(&b, r->arena.n);
    sb_i32(&b, r->arena.limit);
    for (i = 0; i < r->arena.n && !b.err; ++i) sb_u8(&b, (uint8_t)r->arena.kinds[i]);
    for (i = 0; i < r->arena.n && !b.err; ++i) {
        if (r->arena.kinds[i] == 0) {
            const GscArr* a = (const GscArr*)r->arena.items[i];
            sb_i32(&b, a->size);
            sb_i32(&b, a->count);
            for (j = 0; j < a->size; ++j) sb_val(&b, &a->items[j]);
            sb_i32(&b, a->nstrings);
            for (j = 0; j < a->nstrings; ++j) {
                sb_i32(&b, a->strings[j].key);
                sb_val(&b, &a->strings[j].value);
            }
        } else {
            const GscObj* o = (const GscObj*)r->arena.items[i];
            sb_i32(&b, o->is_entity);
            sb_i32(&b, o->retired);
            sb_i32(&b, o->deleted);
            sb_i32(&b, o->entity_id);
            sb_i32(&b, o->size);
            for (j = 0; j < o->size; ++j) {
                sb_str(&b, o->fields[j].key);
                sb_val(&b, &o->fields[j].val);
            }
        }
    }

    /* 4. Global roots & scheduler state. */
    sb_val(&b, &r->level);
    sb_val(&b, &r->game);
    sb_val(&b, &r->anim);
    sb_i32(&b, r->errors);
    sb_i32(&b, r->now);
    sb_i32(&b, r->budget);
    sb_i32(&b, r->start_requested);
    sb_i32(&b, r->start_dispatched);
    sb_i32(&b, r->start_function);
    sb_i32(&b, r->start_complete);
    sb_i32(&b, r->native_field_failure);
    sb_u32(&b, r->epoch);
    sb_u32(&b, r->cursor);
    sb_i32(&b, r->event_ready);
    sb_u32(&b, r->random_state);
    sb_i32(&b, r->linked_code);
    sb_i32(&b, r->closed_link);
    sb_i32(&b, r->sealed);
    sb_i32(&b, r->link_failed);
    sb_i32(&b, r->retire_serial);

    /* 5. Live coroutine threads. */
    for (i = 0; i < RT_THREADS; ++i) {
        if (r->threads[i] && r->threads[i]->state != 3) live_threads++;
    }
    sb_i32(&b, live_threads);
    for (i = 0; i < RT_THREADS && !b.err; ++i) {
        const RtThread* t = r->threads[i];
        if (!t || t->state == 3) continue;
        sb_i32(&b, i);
        sb_i32(&b, t->main_root);
        sb_i32(&b, t->start_root);
        sb_i32(&b, t->sp);
        sb_i32(&b, t->fp);
        sb_i32(&b, t->ip);
        sb_i32(&b, t->state);
        sb_i32(&b, t->event_name);
        sb_i32(&b, t->payload_count);
        sb_i32(&b, t->match_count);
        sb_i64(&b, t->wake);
        sb_u32(&b, t->epoch);
        sb_u32(&b, t->frame_end_epoch);
        sb_i32(&b, t->nendon);
        sb_val(&b, &t->self);
        sb_val(&b, &t->event_receiver);
        for (j = 0; j < t->sp; ++j) sb_val(&b, &t->stack[j]);
        for (j = 0; j < t->payload_count; ++j) sb_val(&b, &t->payload[j]);
        for (j = 0; j < t->match_count; ++j) sb_val(&b, &t->match[j]);
        for (j = 0; j < t->nendon; ++j) {
            sb_val(&b, &t->endon[j].receiver);
            sb_i32(&b, t->endon[j].name);
        }
        for (j = 0; j < t->fp; ++j) {
            const GscFrame* fr = &t->frames[j];
            sb_i32(&b, fr->return_ip);
            sb_i32(&b, fr->nlocals);
            sb_i32(&b, fr->from_thread);
            sb_i32(&b, fr->sp_base);
            sb_val(&b, &fr->saved_self);
            for (k = 0; k < fr->nlocals; ++k) sb_val(&b, &fr->locals[k]);
        }
    }

    if (b.err) {
        free(b.data);
        return 0;
    }
    *out_data = b.data;
    *out_size = b.len;
    return 1;
}

static void rt_clear_state_for_load(GscRuntime* r) {
    int i;
    for (i = 0; i < RT_THREADS; ++i) {
        rt_free_thread(r->threads[i]);
        r->threads[i] = NULL;
    }
    for (i = 0; i < r->nfiles; ++i) {
        free(r->files[i].imports);
        r->files[i].imports = NULL;
        r->files[i].nimports = 0;
    }
    r->nfiles = 0;
    arena_free(&r->arena);
    gsc_prog_free(&r->prog);
    memset(&r->prog, 0, sizeof(r->prog));
    r->level = make_undef();
    r->game = make_undef();
    r->anim = make_undef();
}

int gsc_runtime_deserialize(GscRuntime* r, const unsigned char* data, size_t size) {
    GscLoadBuf b;
    GscRuntime tmp;
    uint32_t magic, ver;
    int i, j, k, ncode, nfunc, nstr, strbytes, nfiles, narena, arena_limit, nthreads;

    if (!r || !data || size < 16 || r->running) return 0;
    memset(&b, 0, sizeof(b));
    b.data = data;
    b.len = size;
    memset(&tmp, 0, sizeof(tmp));
    tmp.host = r->host;
    tmp.bindings = r->bindings;
    tmp.nbindings = r->nbindings;

    magic = lb_u32(&b);
    ver = lb_u32(&b);
    if (b.err || magic != GSC_SAVE_MAGIC || ver != GSC_SAVE_VERSION) return 0;

    /* 1. GscProg */
    ncode = lb_i32(&b);
    if (b.err || ncode < 0 || ncode > 2000000) goto fail;
    if (ncode > 0) {
        tmp.prog.code = (GscIns*)calloc((size_t)ncode, sizeof(GscIns));
        if (!tmp.prog.code) goto fail;
        tmp.prog.ncode = ncode;
        tmp.prog.cap = ncode;
        for (i = 0; i < ncode && !b.err; ++i) {
            GscIns* in = &tmp.prog.code[i];
            in->op = lb_u8(&b);
            in->a = lb_i32(&b);
            in->b = lb_i32(&b);
            in->str = lb_i32(&b);
            if (in->op == GSC_PUSH_FLOAT) in->f = lb_f64(&b);
        }
    }
    if (b.err) goto fail;

    nfunc = lb_i32(&b);
    if (b.err || nfunc < 0 || nfunc > 200000) goto fail;
    if (nfunc > 0) {
        tmp.prog.funcs = (GscFunc*)calloc((size_t)nfunc, sizeof(GscFunc));
        if (!tmp.prog.funcs) goto fail;
        tmp.prog.nfunc = nfunc;
        tmp.prog.fcap = nfunc;
        for (i = 0; i < nfunc && !b.err; ++i) {
            GscFunc* fn = &tmp.prog.funcs[i];
            if (!lb_str(&b, fn->name, sizeof(fn->name))) goto fail;
            fn->entry = lb_i32(&b);
            fn->nparams = lb_i32(&b);
            fn->nlocals = lb_i32(&b);
        }
    }
    if (b.err) goto fail;

    nstr = lb_i32(&b);
    strbytes = lb_i32(&b);
    if (b.err || nstr < 0 || nstr > 500000 || strbytes < 0 || strbytes > 16 * 1024 * 1024) goto fail;
    if (nstr > 0) {
        tmp.prog.stroff = (int*)calloc((size_t)nstr, sizeof(int));
        if (!tmp.prog.stroff) goto fail;
        tmp.prog.nstr = nstr;
        tmp.prog.scap = nstr;
        for (i = 0; i < nstr && !b.err; ++i) {
            tmp.prog.stroff[i] = lb_i32(&b);
            if (tmp.prog.stroff[i] < 0 || tmp.prog.stroff[i] >= strbytes) b.err = 1;
        }
    }
    if (strbytes > 0) {
        tmp.prog.strs = (char*)malloc((size_t)strbytes);
        if (!tmp.prog.strs) goto fail;
        if (!lb_bytes(&b, tmp.prog.strs, (size_t)strbytes)) goto fail;
        tmp.prog.strbytes = strbytes;
        tmp.prog.bytecap = strbytes;
        tmp.prog.strs[strbytes - 1] = '\0';
    }
    tmp.prog.fuel = lb_i32(&b);
    if (b.err) goto fail;

    /* 2. Loaded files */
    nfiles = lb_i32(&b);
    if (b.err || nfiles < 0 || nfiles > RT_FILES) goto fail;
    tmp.nfiles = nfiles;
    for (i = 0; i < nfiles && !b.err; ++i) {
        RtFile* f = &tmp.files[i];
        if (!lb_str(&b, f->path, sizeof(f->path))) goto fail;
        f->first = lb_i32(&b);
        f->count = lb_i32(&b);
        f->code_first = lb_i32(&b);
        f->code_count = lb_i32(&b);
        f->valid = lb_i32(&b);
        f->nimports = lb_i32(&b);
        if (b.err || f->nimports < 0 || f->nimports > RT_FILES) goto fail;
        if (f->nimports > 0) {
            f->imports = (int*)calloc((size_t)f->nimports, sizeof(int));
            if (!f->imports) goto fail;
            for (j = 0; j < f->nimports; ++j) f->imports[j] = lb_i32(&b);
        }
    }
    if (b.err) goto fail;

    /* 3. Arena */
    narena = lb_i32(&b);
    arena_limit = lb_i32(&b);
    if (b.err || narena < 0 || narena > 8192) goto fail;
    tmp.arena.limit = arena_limit;
    if (narena > 0) {
        tmp.arena.items = (void**)calloc((size_t)narena, sizeof(void*));
        tmp.arena.kinds = (int*)calloc((size_t)narena, sizeof(int));
        if (!tmp.arena.items || !tmp.arena.kinds) goto fail;
        tmp.arena.cap = narena;
        tmp.arena.n = narena;
        for (i = 0; i < narena && !b.err; ++i) {
            uint8_t knd = lb_u8(&b);
            if (knd > 1) goto fail;
            tmp.arena.kinds[i] = (int)knd;
            if (knd == 0) {
                GscArr* a = (GscArr*)calloc(1, sizeof(GscArr));
                if (!a) goto fail;
                a->arena_index = i;
                tmp.arena.items[i] = a;
            } else {
                GscObj* o = (GscObj*)calloc(1, sizeof(GscObj));
                if (!o) goto fail;
                o->arena_index = i;
                tmp.arena.items[i] = o;
            }
        }
        if (b.err) goto fail;
        for (i = 0; i < narena && !b.err; ++i) {
            if (tmp.arena.kinds[i] == 0) {
                GscArr* a = (GscArr*)tmp.arena.items[i];
                int asz = lb_i32(&b);
                int acnt = lb_i32(&b);
                if (b.err || asz < 0 || asz > GSC_ARR_MAX || acnt < 0) goto fail;
                if (asz > 0) {
                    a->items = (GscVal*)calloc((size_t)asz, sizeof(GscVal));
                    if (!a->items) goto fail;
                    a->size = asz;
                    a->cap = asz;
                    for (j = 0; j < asz && !b.err; ++j)
                        a->items[j] = lb_val(&b, &tmp.arena, nstr, nfunc);
                }
                a->count = acnt;
                int nst = lb_i32(&b);
                if (b.err || nst < 0 || nst > GSC_ARR_MAX) goto fail;
                if (nst > 0) {
                    a->strings = (GscStringEntry*)calloc((size_t)nst, sizeof(GscStringEntry));
                    if (!a->strings) goto fail;
                    a->nstrings = nst;
                    a->stringcap = nst;
                    for (j = 0; j < nst && !b.err; ++j) {
                        a->strings[j].key = lb_i32(&b);
                        if (a->strings[j].key < 0 || a->strings[j].key >= nstr) b.err = 1;
                        a->strings[j].value = lb_val(&b, &tmp.arena, nstr, nfunc);
                    }
                }
            } else {
                GscObj* o = (GscObj*)tmp.arena.items[i];
                o->is_entity = lb_i32(&b);
                o->retired = lb_i32(&b);
                o->deleted = lb_i32(&b);
                o->entity_id = lb_i32(&b);
                int fsz = lb_i32(&b);
                if (b.err || fsz < 0 || fsz > 16384) goto fail;
                if (fsz > 0) {
                    o->fields = (GscField*)calloc((size_t)fsz, sizeof(GscField));
                    if (!o->fields) goto fail;
                    o->size = fsz;
                    o->cap = fsz;
                    for (j = 0; j < fsz && !b.err; ++j) {
                        if (!lb_str(&b, o->fields[j].key, sizeof(o->fields[j].key))) goto fail;
                        o->fields[j].val = lb_val(&b, &tmp.arena, nstr, nfunc);
                    }
                }
            }
        }
    }
    if (b.err) goto fail;

    /* 4. Global roots & scheduler state */
    tmp.level = lb_val(&b, &tmp.arena, nstr, nfunc);
    tmp.game = lb_val(&b, &tmp.arena, nstr, nfunc);
    tmp.anim = lb_val(&b, &tmp.arena, nstr, nfunc);
    tmp.errors = lb_i32(&b);
    tmp.now = lb_i32(&b);
    tmp.budget = lb_i32(&b);
    tmp.start_requested = lb_i32(&b);
    tmp.start_dispatched = lb_i32(&b);
    tmp.start_function = lb_i32(&b);
    tmp.start_complete = lb_i32(&b);
    tmp.native_field_failure = lb_i32(&b);
    tmp.epoch = lb_u32(&b);
    tmp.cursor = lb_u32(&b);
    tmp.event_ready = lb_i32(&b);
    tmp.random_state = lb_u32(&b);
    tmp.linked_code = lb_i32(&b);
    tmp.closed_link = lb_i32(&b);
    tmp.sealed = lb_i32(&b);
    tmp.link_failed = lb_i32(&b);
    tmp.retire_serial = lb_i32(&b);
    if (b.err) goto fail;

    /* 5. Live coroutine threads */
    nthreads = lb_i32(&b);
    if (b.err || nthreads < 0 || nthreads > RT_THREADS) goto fail;
    for (i = 0; i < nthreads && !b.err; ++i) {
        int slot = lb_i32(&b);
        RtThread* t;
        if (b.err || slot < 0 || slot >= RT_THREADS || tmp.threads[slot]) goto fail;
        t = (RtThread*)calloc(1, sizeof(RtThread));
        if (!t) goto fail;
        tmp.threads[slot] = t;
        t->main_root = lb_i32(&b);
        t->start_root = lb_i32(&b);
        t->sp = lb_i32(&b);
        t->fp = lb_i32(&b);
        t->ip = lb_i32(&b);
        t->state = lb_i32(&b);
        t->event_name = lb_i32(&b);
        t->payload_count = lb_i32(&b);
        t->match_count = lb_i32(&b);
        t->wake = lb_i64(&b);
        t->wait_since_ms = r->now;
        t->wait_id = (t->state == 2) ? ++r->next_wait_id : 0;
        t->wait_since_seq = r->next_notify_seq;
        t->wait_mismatch_count = 0;
        t->wait_last_mismatch_arg[0] = '\0';
        t->epoch = lb_u32(&b);
        t->frame_end_epoch = lb_u32(&b);
        t->nendon = lb_i32(&b);
        if (b.err || t->sp < 0 || t->sp > GSC_STACK_MAX ||
            t->fp < 0 || t->fp > GSC_FRAME_MAX ||
            t->payload_count < 0 || t->payload_count > GSC_ARGUMENT_MAX ||
            t->match_count < 0 || t->match_count > GSC_ARGUMENT_MAX ||
            t->nendon < 0 || t->nendon > RT_EVENTS) goto fail;
        t->self = lb_val(&b, &tmp.arena, nstr, nfunc);
        t->event_receiver = lb_val(&b, &tmp.arena, nstr, nfunc);
        for (j = 0; j < t->sp && !b.err; ++j)
            t->stack[j] = lb_val(&b, &tmp.arena, nstr, nfunc);
        for (j = 0; j < t->payload_count && !b.err; ++j)
            t->payload[j] = lb_val(&b, &tmp.arena, nstr, nfunc);
        for (j = 0; j < t->match_count && !b.err; ++j)
            t->match[j] = lb_val(&b, &tmp.arena, nstr, nfunc);
        for (j = 0; j < t->nendon && !b.err; ++j) {
            t->endon[j].receiver = lb_val(&b, &tmp.arena, nstr, nfunc);
            t->endon[j].name = lb_i32(&b);
        }
        for (j = 0; j < t->fp && !b.err; ++j) {
            GscFrame* fr = &t->frames[j];
            fr->return_ip = lb_i32(&b);
            fr->nlocals = lb_i32(&b);
            fr->from_thread = lb_i32(&b);
            fr->sp_base = lb_i32(&b);
            fr->saved_self = lb_val(&b, &tmp.arena, nstr, nfunc);
            if (b.err || fr->nlocals < 0 || fr->nlocals > 4096) goto fail;
            if (fr->nlocals > 0) {
                fr->locals = (GscVal*)calloc((size_t)fr->nlocals, sizeof(GscVal));
                if (!fr->locals) goto fail;
                for (k = 0; k < fr->nlocals && !b.err; ++k)
                    fr->locals[k] = lb_val(&b, &tmp.arena, nstr, nfunc);
            }
        }
    }
    if (b.err) goto fail;

    /* Commit: replace r's old state with tmp atomically. */
    rt_clear_state_for_load(r);
    *r = tmp;
    return 1;

fail:
    rt_clear_state_for_load(&tmp);
    return 0;
}

void gsc_runtime_rebase_time(GscRuntime* r, int new_now) {
    int i;
    int64_t delta;
    if (!r) return;
    delta = (int64_t)new_now - (int64_t)r->now;
    r->now = new_now;
    if (delta == 0) return;
    for (i = 0; i < RT_THREADS; ++i) {
        RtThread* t = r->threads[i];
        if (!t) continue;
        if (t->state == 1) t->wake += delta;
        if (t->state == 1 || t->state == 2) t->wait_since_ms += (int)delta;
    }
}
