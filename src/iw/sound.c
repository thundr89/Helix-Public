/*
 * IW sound-alias CSV reader and Helix sound-shader translator.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "iw/sound.h"
#include "iw/text.h"
#include "iw/emit.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    COL_NONE = 0,
    COL_NAME,
    COL_SEQUENCE,
    COL_FILE,
    COL_SUBTITLE,
    COL_VOL_MIN,
    COL_VOL_MAX,
    COL_PITCH_MIN,
    COL_PITCH_MAX,
    COL_DIST_MIN,
    COL_DIST_MAX,
    COL_CHANNEL,
    COL_TYPE,
    COL_LOOP,
    COL_PROBABILITY
};

int iw_sound_is_wav(const void* data, size_t size) {
    const unsigned char* p = (const unsigned char*)data;
    if (!data || size < 12) return 0;
    return memcmp(p, "RIFF", 4) == 0 && memcmp(p + 8, "WAVE", 4) == 0;
}

static const char* skip_bom(const char* p, const char* end) {
    const unsigned char* u = (const unsigned char*)p;
    if ((size_t)(end - p) >= 3 && u[0] == 0xef && u[1] == 0xbb && u[2] == 0xbf) return p + 3;
    return p;
}

static int column_id(const char* name) {
    if (iw_strcasecmp(name, "name") == 0) return COL_NAME;
    if (iw_strcasecmp(name, "sequence") == 0) return COL_SEQUENCE;
    if (iw_strcasecmp(name, "file") == 0) return COL_FILE;
    if (iw_strcasecmp(name, "subtitle") == 0) return COL_SUBTITLE;
    if (iw_strcasecmp(name, "vol_min") == 0) return COL_VOL_MIN;
    if (iw_strcasecmp(name, "vol_max") == 0) return COL_VOL_MAX;
    if (iw_strcasecmp(name, "pitch_min") == 0) return COL_PITCH_MIN;
    if (iw_strcasecmp(name, "pitch_max") == 0) return COL_PITCH_MAX;
    if (iw_strcasecmp(name, "dist_min") == 0) return COL_DIST_MIN;
    if (iw_strcasecmp(name, "dist_max") == 0) return COL_DIST_MAX;
    if (iw_strcasecmp(name, "channel") == 0) return COL_CHANNEL;
    if (iw_strcasecmp(name, "type") == 0) return COL_TYPE;
    if (iw_strcasecmp(name, "loop") == 0) return COL_LOOP;
    if (iw_strcasecmp(name, "probability") == 0) return COL_PROBABILITY;
    return COL_NONE;
}

static int next_field(const char** pp, const char* end, char* out, size_t cap, int* eol) {
    const char* p = *pp;
    size_t n = 0;
    if (eol) *eol = 0;
    if (p >= end) {
        if (cap) out[0] = '\0';
        if (eol) *eol = 1;
        return 0;
    }
    if (*p == '"') {
        p++;
        while (p < end) {
            if (*p == '"') {
                if (p + 1 < end && p[1] == '"') { p += 2; if (n + 1 < cap) out[n++] = '"'; continue; }
                break;
            }
            char c = *p++;
            if (c == '\\' && p < end) c = *p++;
            if (n + 1 < cap) out[n++] = c;
        }
        if (p < end && *p == '"') p++;
    } else {
        while (p < end && *p != ',' && *p != '\n' && *p != '\r') {
            if (n + 1 < cap) out[n++] = *p;
            p++;
        }
    }
    out[n] = '\0';
    if (p < end && *p == ',') {
        p++;
    } else {
        if (p < end && *p == '\r') p++;
        if (p < end && *p == '\n') p++;
        if (eol) *eol = 1;
    }
    *pp = p;
    return 1;
}

static void alias_defaults(IwSoundAlias* a) {
    memset(a, 0, sizeof(*a));
    a->vol_min = 1.f;
    a->vol_max = 1.f;
    a->pitch_min = 1.f;
    a->pitch_max = 1.f;
    a->dist_min = 120.f;
    a->dist_max = 0.f;
    a->probability = 1.f;
    memcpy(a->channel, "auto", 5);
    memcpy(a->type, "loaded", 7);
}

static void apply_field(IwSoundAlias* a, int col, const char* text, int* saw_vol_max) {
    switch (col) {
    case COL_NAME: snprintf(a->name, sizeof(a->name), "%s", text); break;
    case COL_SEQUENCE: a->sequence = atoi(text); break;
    case COL_FILE: snprintf(a->file, sizeof(a->file), "%s", text); break;
    case COL_SUBTITLE: snprintf(a->subtitle, sizeof(a->subtitle), "%s", text); break;
    case COL_VOL_MIN: a->vol_min = (float)atof(text); break;
    case COL_VOL_MAX:
        a->vol_max = (float)atof(text);
        if (saw_vol_max) *saw_vol_max = 1;
        break;
    case COL_PITCH_MIN:
        a->pitch_min = (float)atof(text);
        a->pitch_max = a->pitch_min;
        break;
    case COL_PITCH_MAX: a->pitch_max = (float)atof(text); break;
    case COL_DIST_MIN: a->dist_min = (float)atof(text); break;
    case COL_DIST_MAX: a->dist_max = (float)atof(text); break;
    case COL_CHANNEL: snprintf(a->channel, sizeof(a->channel), "%s", text); break;
    case COL_TYPE: snprintf(a->type, sizeof(a->type), "%s", text); break;
    case COL_LOOP: a->looping = iw_strcasecmp(text, "looping") == 0; break;
    case COL_PROBABILITY: a->probability = (float)atof(text); break;
    default: break;
    }
}

static int push_alias(IwSoundAliasFile* out, const IwSoundAlias* a) {
    IwSoundAlias* grown;
    if (!a->name[0] || !a->file[0]) return 1;
    grown = (IwSoundAlias*)realloc(out->aliases, (size_t)(out->count + 1) * sizeof(IwSoundAlias));
    if (!grown) return 0;
    out->aliases = grown;
    out->aliases[out->count++] = *a;
    return 1;
}

int iw_sound_read_aliases(const void* data, size_t size, IwSoundAliasFile* out) {
    const char* p;
    const char* end;
    int cols[64];
    int ncol = 0;
    int saw_name = 0, saw_file = 0;

    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!data || size == 0) return 0;
    p = skip_bom((const char*)data, (const char*)data + size);
    end = (const char*)data + size;

    while (p < end) {
        int eol = 0;
        char field[256];
        while (p < end && (*p == ' ' || *p == '\t')) p++;
        if (p < end && (*p == '\r' || *p == '\n')) {
            if (*p == '\r') p++;
            if (p < end && *p == '\n') p++;
            continue;
        }
        if (p < end && *p == '#') {
            while (p < end && *p != '\n') p++;
            continue;
        }
        {
            const char* row = p;
            next_field(&p, end, field, sizeof(field), &eol);
            if (!field[0] || field[0] == '#') {
                while (!eol && p < end) next_field(&p, end, field, sizeof(field), &eol);
                continue;
            }
            p = row;
        }
        if (ncol == 0) {
            do {
                if (!next_field(&p, end, field, sizeof(field), &eol)) break;
                if (ncol < 64) {
                    cols[ncol] = column_id(field);
                    if (cols[ncol] == COL_NAME) saw_name = 1;
                    if (cols[ncol] == COL_FILE) saw_file = 1;
                    ncol++;
                }
            } while (!eol && p < end);
            if (!saw_name || !saw_file) {
                iw_sound_free(out);
                return 0;
            }
            continue;
        }
        {
            IwSoundAlias alias;
            int col = 0;
            int saw_vol_max = 0;
            alias_defaults(&alias);
            do {
                if (!next_field(&p, end, field, sizeof(field), &eol)) break;
                if (col < ncol && field[0]) apply_field(&alias, cols[col], field, &saw_vol_max);
                col++;
            } while (!eol && p < end);
            if (!saw_vol_max) alias.vol_max = alias.vol_min;
            if (!push_alias(out, &alias)) {
                iw_sound_free(out);
                return 0;
            }
        }
    }
    return 1;
}

void iw_sound_free(IwSoundAliasFile* file) {
    if (!file) return;
    free(file->aliases);
    file->aliases = NULL;
    file->count = 0;
}

static int has_prefix(const char* name, const char* const* prefixes, int count) {
    int i;
    if (!name || !prefixes || count <= 0) return 0;
    for (i = 0; i < count; i++) {
        size_t n;
        if (!prefixes[i] || !prefixes[i][0]) continue;
        n = strlen(prefixes[i]);
        if (strncmp(name, prefixes[i], n) == 0) return 1;
    }
    return 0;
}

int iw_sound_to_helix(const IwSoundAliasFile* aliases, const IwSoundRules* rules,
                      unsigned char** out_buf, unsigned int* out_size) {
    IwEmit e;
    int i;
    if (!aliases || !out_buf || !out_size) return 0;
    if (!iw_emit_init(&e)) return 0;
    for (i = 0; i < aliases->count; i++) {
        const IwSoundAlias* a = &aliases->aliases[i];
        float max_dist = a->dist_max > 0.f ? a->dist_max : 1250.f;
        int looping = a->looping ? 1 : 0;
        const char* file = a->file;
        int step = rules && has_prefix(a->name, rules->step_prefixes, rules->step_count);
        int voice = rules && has_prefix(a->name, rules->voice_prefixes, rules->voice_count);
        char prefixed[128];
        int variant;
        if (strstr(a->channel, "ambient") || strstr(a->channel, "music")) {
            max_dist = 100000.f;
            looping = 1;
        }
        if (strncmp(file, "sound/", 6) != 0 && strncmp(file, "sound\\", 6) != 0) {
            snprintf(prefixed, sizeof(prefixed), "sound/%s", file);
            file = prefixed;
        }
        if (voice) max_dist = rules->voice_max_dist;
        for (variant = 0; variant < (step && a->sequence > 0 ? 2 : 1); variant++) {
            char emitted[128];
            if (variant) snprintf(emitted, sizeof(emitted), "%s__variant_%d", a->name, a->sequence);
            else snprintf(emitted, sizeof(emitted), "%s", a->name);
            if (!iw_emit_fmt(&e, "sound \"%s\" {\n", emitted) ||
                !iw_emit_fmt(&e, "  file \"%s\"\n", file) ||
                !iw_emit_fmt(&e, "  volume %g\n", a->vol_min) ||
                !iw_emit_fmt(&e, "  spatial %d\n", step || voice) ||
                !iw_emit_fmt(&e, "  min_dist %g\n", a->dist_min) ||
                !iw_emit_fmt(&e, "  max_dist %g\n", max_dist) ||
                !iw_emit_fmt(&e, "  looping %d\n", looping) ||
                !iw_emit_fmt(&e, "  channel \"%s\"\n", a->channel) ||
                !iw_emit_fmt(&e, "  type \"%s\"\n", a->type) ||
                !iw_emit_add(&e, "}\n")) {
                iw_emit_free(&e);
                return 0;
            }
        }
    }
    if (!iw_emit_take(&e, out_buf, out_size)) {
        iw_emit_free(&e);
        return 0;
    }
    return 1;
}

int iw_sound_csv_to_helix(const void* data, size_t size, const IwSoundRules* rules,
                          unsigned char** out_buf, unsigned int* out_size) {
    IwSoundAliasFile file;
    int ok;
    if (!iw_sound_read_aliases(data, size, &file)) return 0;
    ok = iw_sound_to_helix(&file, rules, out_buf, out_size);
    iw_sound_free(&file);
    return ok;
}
