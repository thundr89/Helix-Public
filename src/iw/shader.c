/*
 * IW .shader text reader.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "iw/shader.h"
#include "iw/text.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int ci_eq(const char* a, const char* b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return 0;
        a++;
        b++;
    }
    return *a == *b;
}

static const char* skip_ws_comments(const char* p, const char* end) {
    for (;;) {
        while (p < end && isspace((unsigned char)*p)) p++;
        if (p + 1 < end && p[0] == '/' && p[1] == '/') {
            while (p < end && *p != '\n') p++;
            continue;
        }
        if (p + 1 < end && p[0] == '/' && p[1] == '*') {
            p += 2;
            while (p + 1 < end && !(p[0] == '*' && p[1] == '/')) p++;
            if (p + 1 < end) p += 2;
            continue;
        }
        return p;
    }
}

static int take_token(const char** pp, const char* end, char* out, size_t cap) {
    const char* p = skip_ws_comments(*pp, end);
    size_t n = 0;
    if (p >= end) return 0;
    if (*p == '"') {
        p++;
        while (p < end && *p != '"') {
            if (n + 1 < cap) out[n++] = *p;
            p++;
        }
        if (p < end && *p == '"') p++;
        out[n] = '\0';
        *pp = p;
        return 1;
    }
    if (*p == '{' || *p == '}') {
        if (cap < 2) return 0;
        out[0] = *p;
        out[1] = '\0';
        *pp = p + 1;
        return 1;
    }
    while (p < end && !isspace((unsigned char)*p) && *p != '{' && *p != '}' && *p != '"') {
        if (n + 1 < cap) out[n++] = *p;
        p++;
    }
    if (n == 0) return 0;
    out[n] = '\0';
    *pp = p;
    return 1;
}

static int useful_image(const char* path) {
    if (!path || !path[0]) return 0;
    if (path[0] == '$') return 0;
    if (strcmp(path, "*white") == 0) return 0;
    if (strstr(path, "lightmap")) return 0;
    return 1;
}

static int parm_invisible(const IwShaderRules* rules, const char* t) {
    int i;
    if (!rules || !rules->invisible_parms || rules->invisible_count <= 0 || !t) return 0;
    for (i = 0; i < rules->invisible_count; i++) {
        if (rules->invisible_parms[i] && strcmp(t, rules->invisible_parms[i]) == 0) return 1;
    }
    return 0;
}

int iw_shader_read(const void* data, size_t size, const IwShaderRules* rules, IwShaderFile* out) {
    const char* p;
    const char* end;
    char tok[256];
    char pending[128];
    int depth = 0;
    int have_pending = 0;
    int perlight = 0;
    int base_chosen = 0;
    int stage_has_image = 0;
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    if (!data || size == 0) return 0;
    p = (const char*)data;
    end = p + size;
    pending[0] = '\0';
    while (take_token(&p, end, tok, sizeof(tok))) {
        if (strcmp(tok, "{") == 0) {
            if (depth == 0 && have_pending) {
                IwShader s;
                IwShader* grown;
                memset(&s, 0, sizeof(s));
                memcpy(s.name, pending, sizeof(s.name) - 1);
                grown = (IwShader*)realloc(out->shaders, (size_t)(out->count + 1) * sizeof(IwShader));
                if (!grown) {
                    iw_shader_free(out);
                    return 0;
                }
                out->shaders = grown;
                out->shaders[out->count++] = s;
                have_pending = 0;
            }
            if (depth == 0) base_chosen = 0;
            if (depth == 1) { perlight = 0; stage_has_image = 0; }
            depth++;
            continue;
        }
        if (strcmp(tok, "}") == 0) {
            if (depth == 2 && stage_has_image) base_chosen = 1;
            if (depth > 0) depth--;
            if (depth < 2) perlight = 0;
            continue;
        }
        if (depth == 0) {
            strncpy(pending, tok, sizeof(pending) - 1);
            pending[sizeof(pending) - 1] = '\0';
            have_pending = 1;
            continue;
        }
        if (out->count > 0 &&
            (strcmp(tok, "map") == 0 || strcmp(tok, "clampmap") == 0 || strcmp(tok, "animmap") == 0)) {
            char image[256];
            IwShader* s = &out->shaders[out->count - 1];
            if (strcmp(tok, "animmap") == 0 && !take_token(&p, end, image, sizeof(image))) break;
            if (!take_token(&p, end, image, sizeof(image))) break;
            if (strcmp(tok, "map") == 0 &&
                (iw_strcasecmp(image, "clamp") == 0 || iw_strcasecmp(image, "clampx") == 0 ||
                 iw_strcasecmp(image, "clampy") == 0)) {
                if (!take_token(&p, end, image, sizeof(image))) break;
            }
            if (useful_image(image) && !base_chosen && !perlight) {
                stage_has_image = 1;
                strncpy(s->image, image, sizeof(s->image) - 1);
                s->image[sizeof(s->image) - 1] = '\0';
            }
        } else if (out->count > 0 && strcmp(tok, "qer_editorimage") == 0) {
            char image[256];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, image, sizeof(image))) break;
            if (s->image[0] == '\0' && useful_image(image)) {
                strncpy(s->image, image, sizeof(s->image) - 1);
                s->image[sizeof(s->image) - 1] = '\0';
            }
        } else if (out->count > 0 && strcmp(tok, "sunfile") == 0) {
            take_token(&p, end, out->shaders[out->count - 1].sunfile, 128);
        } else if (out->count > 0 && strcmp(tok, "skyParms") == 0) {
            char base[128], discard[128];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, base, sizeof(base))) break;
            take_token(&p, end, discard, sizeof(discard));
            take_token(&p, end, discard, sizeof(discard));
            if (strcmp(base, "-") != 0) snprintf(s->skybox, sizeof(s->skybox), "%s", base);
        } else if (out->count > 0 && strcmp(tok, "surfaceparm") == 0) {
            char parm[64];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, parm, sizeof(parm))) break;
            if (parm_invisible(rules, parm)) s->invisible = 1;
        } else if (out->count > 0 && ci_eq(tok, "blendFunc")) {
            char a[64];
            char b[64];
            IwShader* s = &out->shaders[out->count - 1];
            a[0] = b[0] = '\0';
            if (!take_token(&p, end, a, sizeof(a))) break;
            if (strncmp(a, "GL_", 3) == 0) take_token(&p, end, b, sizeof(b));
            if (perlight || base_chosen) continue;
            if (ci_eq(a, "add") || (ci_eq(a, "GL_ONE") && ci_eq(b, "GL_ONE")) ||
                (ci_eq(a, "GL_SRC_ALPHA") && ci_eq(b, "GL_ONE")))
                s->blend = 2;
            else if ((!ci_eq(a, "filter") && !ci_eq(a, "GL_DST_COLOR")) &&
                     (ci_eq(a, "blend") || ci_eq(a, "GL_SRC_ALPHA") ||
                      ci_eq(b, "GL_ONE_MINUS_SRC_ALPHA")))
                s->blend = s->blend == 2 ? 2 : 1;
        } else if (out->count > 0 && ci_eq(tok, "tcGen")) {
            char kind[64];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, kind, sizeof(kind))) break;
            if (!perlight && !base_chosen && ci_eq(kind, "environment"))
                s->env_map = 1;
        } else if (out->count > 0 && ci_eq(tok, "alphaGen")) {
            char kind[64], val[64];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, kind, sizeof(kind))) break;
            if (!perlight && !base_chosen && ci_eq(kind, "const") && take_token(&p, end, val, sizeof(val))) {
                float a = (float)strtod(val, NULL);
                if (a > 0.f && a <= 1.f) s->const_alpha = a;
            }
        } else if (out->count > 0 && ci_eq(tok, "alphaFunc")) {
            char fn[64];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, fn, sizeof(fn))) break;
            if (base_chosen || perlight) continue;
            if (ci_eq(fn, "GE128") || ci_eq(fn, "GT128")) s->alpha_test = 0.5f;
            else if (ci_eq(fn, "GT0") || ci_eq(fn, "GE0")) s->alpha_test = 0.004f;
        } else if (out->count > 0 && strcmp(tok, "perlight") == 0) {
            perlight = 1;
        } else if (out->count > 0 && strcmp(tok, "tcMod") == 0) {
            char kind[32];
            IwShader* s = &out->shaders[out->count - 1];
            if (!take_token(&p, end, kind, sizeof(kind))) break;
            if (strcmp(kind, "transform") == 0 && !s->has_uv_xform) {
                char num[32];
                int k;
                for (k = 0; k < 6; k++) {
                    if (!take_token(&p, end, num, sizeof(num))) break;
                    s->uv_xform[k] = (float)strtod(num, NULL);
                }
                if (k == 6) s->has_uv_xform = 1;
            } else if (strcmp(kind, "scroll") == 0) {
                char s_val[32], t_val[32];
                if (take_token(&p, end, s_val, sizeof(s_val)) && take_token(&p, end, t_val, sizeof(t_val))) {
                    s->uv_scroll[0] = (float)strtod(s_val, NULL);
                    s->uv_scroll[1] = (float)strtod(t_val, NULL);
                }
            } else if (strcmp(kind, "rotate") == 0) {
                char deg_val[32];
                if (take_token(&p, end, deg_val, sizeof(deg_val)))
                    s->uv_rotate = (float)strtod(deg_val, NULL);
            } else if (strcmp(kind, "scale") == 0) {
                char s_val[32], t_val[32];
                if (take_token(&p, end, s_val, sizeof(s_val)) && take_token(&p, end, t_val, sizeof(t_val))) {
                    if (!s->has_uv_xform) {
                        s->uv_xform[0] = (float)strtod(s_val, NULL);
                        s->uv_xform[1] = 0.f;
                        s->uv_xform[2] = 0.f;
                        s->uv_xform[3] = (float)strtod(t_val, NULL);
                        s->uv_xform[4] = 0.f;
                        s->uv_xform[5] = 0.f;
                        s->has_uv_xform = 1;
                    }
                }
            } else if (strcmp(kind, "turb") == 0) {
                char t0[32], t1[32], t2[32], t3[32];
                if (take_token(&p, end, t0, sizeof(t0)) && take_token(&p, end, t1, sizeof(t1)) &&
                    take_token(&p, end, t2, sizeof(t2))) {
                    const char* save = p;
                    s->uv_turb[0] = (float)strtod(t0, NULL);
                    s->uv_turb[1] = (float)strtod(t1, NULL);
                    s->uv_turb[2] = (float)strtod(t2, NULL);
                    /* Retail water.shader uses 3-arg tcMod turb (amp freq phase) before '}'. */
                    if (take_token(&p, end, t3, sizeof(t3)) &&
                        (isdigit((unsigned char)t3[0]) || t3[0] == '.' || t3[0] == '-' || t3[0] == '+')) {
                        s->uv_turb[3] = (float)strtod(t3, NULL);
                    } else {
                        s->uv_turb[3] = 0.f;
                        p = save;
                    }
                }
            }
        } else if (out->count > 0 && strcmp(tok, "polygonOffset") == 0) {
            out->shaders[out->count - 1].polygon_offset = 1;
        } else if (out->count > 0 &&
                   (strcmp(tok, "cull") == 0 || strcmp(tok, "culltwosided") == 0)) {
            IwShader* s = &out->shaders[out->count - 1];
            if (strcmp(tok, "culltwosided") == 0) {
                s->two_sided = 1;
            } else {
                char mode[64];
                if (!take_token(&p, end, mode, sizeof(mode))) break;
                if (strcmp(mode, "disable") == 0 || strcmp(mode, "none") == 0 ||
                    strcmp(mode, "twosided") == 0 || strcmp(mode, "twoSided") == 0)
                    s->two_sided = 1;
            }
        }
    }
    return out->count > 0;
}

void iw_shader_free(IwShaderFile* file) {
    if (!file) return;
    free(file->shaders);
    file->shaders = NULL;
    file->count = 0;
}
