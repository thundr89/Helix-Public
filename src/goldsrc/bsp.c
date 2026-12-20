#include "bsp.h"
#include "miptex.h"
#include "sky.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GOLDSRC_BSP_VERSION 30

enum {
    LUMP_ENTITIES = 0,
    LUMP_PLANES = 1,
    LUMP_TEXTURES = 2,
    LUMP_VERTEXES = 3,
    LUMP_VISIBILITY = 4,
    LUMP_NODES = 5,
    LUMP_TEXINFO = 6,
    LUMP_FACES = 7,
    LUMP_LIGHTING = 8,
    LUMP_CLIPNODES = 9,
    LUMP_LEAFS = 10,
    LUMP_MARKSURFACES = 11,
    LUMP_EDGES = 12,
    LUMP_SURFEDGES = 13,
    LUMP_MODELS = 14,
    HEADER_LUMPS = 15
};

#pragma pack(push, 1)
typedef struct {
    int offset;
    int length;
} BspLump;

typedef struct {
    int version;
    BspLump lumps[HEADER_LUMPS];
} BspHeader;

typedef struct {
    float normal[3];
    float dist;
    int type;
} BspPlane;

typedef struct {
    float point[3];
} BspVertex;

typedef struct {
    unsigned short v[2];
} BspEdge;

typedef struct {
    float vecs[2][4];
    int miptex;
    int flags;
} BspTexInfo;

typedef struct {
    short planenum;
    short side;
    int firstedge;
    short numedges;
    short texinfo;
    unsigned char styles[4];
    int lightofs;
} BspFace;

typedef struct {
    float mins[3];
    float maxs[3];
    float origin[3];
    int headnode[4];
    int visleafs;
    int firstface;
    int numfaces;
} BspModel;

typedef struct {
    char name[16];
    unsigned int width;
    unsigned int height;
    unsigned int offsets[4];
} BspMipTex;
#pragma pack(pop)

typedef struct {
    char* data;
    size_t len;
    size_t cap;
} StrBuf;

static int sb_init(StrBuf* sb, size_t initial_cap) {
    sb->cap = initial_cap ? initial_cap : 65536;
    sb->len = 0;
    sb->data = (char*)malloc(sb->cap);
    if (!sb->data) return 0;
    sb->data[0] = '\0';
    return 1;
}

static int sb_append_n(StrBuf* sb, const char* s, size_t n) {
    if (sb->len + n + 1 > sb->cap) {
        size_t new_cap = sb->cap * 2;
        while (new_cap < sb->len + n + 1) new_cap *= 2;
        char* p = (char*)realloc(sb->data, new_cap);
        if (!p) return 0;
        sb->data = p;
        sb->cap = new_cap;
    }
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
    return 1;
}

static int sb_appendf(StrBuf* sb, const char* fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n < 0) return 0;
    if ((size_t)n < sizeof(tmp)) {
        return sb_append_n(sb, tmp, (size_t)n);
    }
    char* big = (char*)malloc((size_t)n + 1);
    if (!big) return 0;
    va_start(ap, fmt);
    vsnprintf(big, (size_t)n + 1, fmt, ap);
    va_end(ap);
    int ok = sb_append_n(sb, big, (size_t)n);
    free(big);
    return ok;
}

static int lump_ok(const BspHeader* hdr, size_t total, int idx, size_t elem_size, unsigned int* out_count) {
    const BspLump* l = &hdr->lumps[idx];
    if (l->offset < 0 || l->length < 0) return 0;
    if ((size_t)l->offset + (size_t)l->length > total) return 0;
    if (elem_size > 0 && out_count) {
        *out_count = (unsigned int)((size_t)l->length / elem_size);
    }
    return 1;
}

static void sanitize_texname(const char* in, char* out, size_t cap) {
    char clean[64];
    goldsrc_miptex_key(in, clean, sizeof(clean));
    if (!clean[0]) snprintf(out, cap, "common/caulk");
    else snprintf(out, cap, "textures/%s", clean);
}

static void get_miptex_info(const unsigned char* bsp_data, const BspHeader* hdr,
                            int miptex_idx, char* out_name, size_t cap,
                            unsigned int* out_w, unsigned int* out_h, int* cutout) {
    snprintf(out_name, cap, "common/caulk");
    if (out_w) *out_w = 16;
    if (out_h) *out_h = 16;
    const BspLump* tl = &hdr->lumps[LUMP_TEXTURES];
    if (tl->length < 4 || miptex_idx < 0) return;
    const unsigned char* base = bsp_data + tl->offset;
    int count = 0;
    memcpy(&count, base, 4);
    if (miptex_idx >= count) return;
    if (4 + (miptex_idx + 1) * 4 > tl->length) return;
    int ofs = 0;
    memcpy(&ofs, base + 4 + miptex_idx * 4, 4);
    if (ofs < 0 || ofs + (int)sizeof(BspMipTex) > tl->length) return;
    const BspMipTex* mt = (const BspMipTex*)(base + ofs);
    char raw[17];
    memcpy(raw, mt->name, 16);
    raw[16] = '\0';
    sanitize_texname(raw, out_name, cap);
    *cutout = goldsrc_miptex_is_masked(raw);
    if (out_w) *out_w = mt->width ? mt->width : 16;
    if (out_h) *out_h = mt->height ? mt->height : 16;
}

int goldsrc_bsp_visit_embedded_textures(const unsigned char* bsp_data, size_t bsp_size,
                                        GoldSrcBspTexFn fn, void* user) {
    if (!bsp_data || bsp_size < sizeof(BspHeader) || !fn) return 0;
    const BspHeader* hdr = (const BspHeader*)bsp_data;
    if (hdr->version != GOLDSRC_BSP_VERSION) return 0;
    const BspLump* tl = &hdr->lumps[LUMP_TEXTURES];
    if (tl->offset <= 0 || tl->length < 4 || (size_t)tl->offset + (size_t)tl->length > bsp_size) return 1;

    const unsigned char* base = bsp_data + tl->offset;
    int count = 0;
    memcpy(&count, base, 4);
    if (count <= 0 || count > 4096) return 1;
    for (int i = 0; i < count; ++i) {
        if (4 + (i + 1) * 4 > tl->length) break;
        int ofs = 0;
        memcpy(&ofs, base + 4 + i * 4, 4);
        if (ofs <= 0 || ofs + (int)sizeof(BspMipTex) > tl->length) continue;
        const BspMipTex* mt = (const BspMipTex*)(base + ofs);
        if (mt->offsets[0] == 0) continue;

        char raw[17];
        memcpy(raw, mt->name, 16);
        raw[16] = '\0';
        char clean[64];
        size_t j = 0;
        for (size_t k = 0; raw[k] && j + 1 < sizeof(clean); ++k) {
            unsigned char uc = (unsigned char)raw[k];
            char c = (char)tolower(uc);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
            clean[j++] = c;
        }
        clean[j] = '\0';
        if (!clean[0]) continue;
        int is_masked = goldsrc_miptex_is_masked(raw);
        fn(user, clean, is_masked);
    }
    return 1;
}

int goldsrc_bsp_extract_embedded_texture(const unsigned char* bsp_data, size_t bsp_size,
                                      const char* sanitized_name,
                                      unsigned char** out_buf, unsigned int* out_size) {
    if (!bsp_data || bsp_size < sizeof(BspHeader) || !sanitized_name || !out_buf || !out_size) return 0;
    const BspHeader* hdr = (const BspHeader*)bsp_data;
    if (hdr->version != GOLDSRC_BSP_VERSION) return 0;
    const BspLump* tl = &hdr->lumps[LUMP_TEXTURES];
    if (tl->offset < 0 || tl->length < 4 || (size_t)tl->offset + (size_t)tl->length > bsp_size) return 0;

    const unsigned char* base = bsp_data + tl->offset;
    int count = 0;
    memcpy(&count, base, 4);
    for (int i = 0; i < count; ++i) {
        if (4 + (i + 1) * 4 > tl->length) break;
        int ofs = 0;
        memcpy(&ofs, base + 4 + i * 4, 4);
        if (ofs < 0 || ofs + (int)sizeof(BspMipTex) > tl->length) continue;
        const BspMipTex* mt = (const BspMipTex*)(base + ofs);
        if (mt->offsets[0] == 0) continue; /* Not embedded */

        char clean[64];
        char raw[17];
        memcpy(raw, mt->name, 16);
        raw[16] = '\0';
        goldsrc_miptex_key(raw, clean, sizeof(clean));

        if (strcmp(clean, sanitized_name) == 0) {
            const unsigned char* lump_ptr = base + ofs;
            size_t max_lump_sz = (size_t)(tl->length - ofs);
            return goldsrc_miptex_to_dds(lump_ptr, max_lump_sz, raw, out_buf, out_size);
        }
    }
    return 0;
}

static int class_listed(const char* const* names, int count, const char* classname) {
    if (!names || count <= 0 || !classname) return 0;
    for (int i = 0; i < count; ++i) {
        if (names[i] && strcmp(names[i], classname) == 0) return 1;
    }
    return 0;
}

static void get_visible_models(const char* ent_text, size_t ent_len,
                               unsigned char* is_visible, float (*origins)[3], unsigned int num_models,
                               const GoldSrcBspRules* rules) {
    if (!is_visible || num_models == 0) return;
    for (unsigned int i = 0; i < num_models; ++i) is_visible[i] = 1;

    const char* p = ent_text;
    const char* end = ent_text + ent_len;
    while (p < end) {
        while (p < end && *p != '{') p++;
        if (p >= end) break;
        p++;

        char classname[64] = {0};
        char model_str[32] = {0};
        char origin[64] = {0};

        while (p < end && *p != '}') {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
            if (p >= end || *p == '}') break;
            if (*p != '"') { p++; continue; }
            p++;
            const char* kstart = p;
            while (p < end && *p != '"') p++;
            size_t klen = (size_t)(p - kstart);
            if (p < end) p++;

            while (p < end && *p != '"' && *p != '}') p++;
            if (p >= end || *p == '}') break;
            p++;
            const char* vstart = p;
            while (p < end && *p != '"') p++;
            size_t vlen = (size_t)(p - vstart);
            if (p < end) p++;

            if (klen == 9 && strncmp(kstart, "classname", 9) == 0) {
                size_t c = vlen < sizeof(classname) - 1 ? vlen : sizeof(classname) - 1;
                memcpy(classname, vstart, c);
                classname[c] = '\0';
            } else if (klen == 6 && strncmp(kstart, "origin", 6) == 0) {
                size_t c = vlen < sizeof(origin) - 1 ? vlen : sizeof(origin) - 1;
                memcpy(origin, vstart, c);
                origin[c] = 0;
            } else if (klen == 5 && strncmp(kstart, "model", 5) == 0) {
                size_t c = vlen < sizeof(model_str) - 1 ? vlen : sizeof(model_str) - 1;
                memcpy(model_str, vstart, c);
                model_str[c] = '\0';
            }
        }

        if (model_str[0] == '*') {
            int midx = atoi(model_str + 1);
            if (midx > 0 && (unsigned int)midx < num_models) {
                if (origins && origin[0])
                    sscanf(origin, "%f %f %f", &origins[midx][0], &origins[midx][1], &origins[midx][2]);
                int hidden = strcmp(classname, "func_ladder") == 0 ||
                             strcmp(classname, "func_monsterclip") == 0 ||
                             strcmp(classname, "func_bomb_target") == 0 ||
                             strcmp(classname, "func_buyzone") == 0 ||
                             strcmp(classname, "func_escapezone") == 0 ||
                             strcmp(classname, "func_vip_safetyzone") == 0 ||
                             strncmp(classname, "trigger_", 8) == 0 ||
                             (rules && class_listed(rules->hidden, rules->hidden_count, classname));
                if (hidden) is_visible[midx] = 0;
                else if (strcmp(classname, "func_illusionary") == 0) is_visible[midx] = 2;
            }
        }
    }
}

static void emit_entities(StrBuf* sb, const char* ent_text, size_t ent_len,
                          const BspModel* models, unsigned int num_models,
                          const GoldSrcBspRules* rules) {
    const char* p = ent_text;
    const char* end = ent_text + ent_len;

    while (p < end) {
        while (p < end && *p != '{') p++;
        if (p >= end) break;
        p++; /* skip '{' */

        char classname[64] = {0};
        char origin[64] = {0};
        char mins_str[64] = {0};
        char maxs_str[64] = {0};
        char angles[64] = {0};
        char model_str[32] = {0};
        char target[64] = {0};
        char targetname[64] = {0};
        char message[128] = {0};
        char team_str[16] = {0};
        char dmg_str[32] = {0};
        char explodemagnitude_str[32] = {0};
        int health = 0;
        int spawnflags = 0;

        char keys[32][64];
        char vals[32][128];
        int kv_count = 0;

        while (p < end) {
            while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
            if (p >= end || *p == '}') {
                if (p < end) p++;
                break;
            }
            if (*p != '"') {
                p++;
                continue;
            }
            p++;
            const char* kstart = p;
            while (p < end && *p != '"') p++;
            size_t klen = (size_t)(p - kstart);
            if (p < end) p++;

            while (p < end && *p != '"' && *p != '}') p++;
            if (p >= end || *p == '}') break;
            p++;
            const char* vstart = p;
            while (p < end && *p != '"') p++;
            size_t vlen = (size_t)(p - vstart);
            if (p < end) p++;

            if (kv_count < 32) {
                size_t kc = klen < 63 ? klen : 63;
                size_t vc = vlen < 127 ? vlen : 127;
                memcpy(keys[kv_count], kstart, kc);
                keys[kv_count][kc] = '\0';
                memcpy(vals[kv_count], vstart, vc);
                vals[kv_count][vc] = '\0';

                if (strcmp(keys[kv_count], "classname") == 0) {
                    snprintf(classname, sizeof(classname), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "origin") == 0) {
                    snprintf(origin, sizeof(origin), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "angles") == 0) {
                    snprintf(angles, sizeof(angles), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "model") == 0) {
                    snprintf(model_str, sizeof(model_str), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "target") == 0) {
                    snprintf(target, sizeof(target), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "targetname") == 0) {
                    snprintf(targetname, sizeof(targetname), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "message") == 0) {
                    snprintf(message, sizeof(message), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "team") == 0) {
                    snprintf(team_str, sizeof(team_str), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "explodemagnitude") == 0) {
                    snprintf(explodemagnitude_str, sizeof(explodemagnitude_str), "%s", vals[kv_count]);
                    int expl = atoi(vals[kv_count]);
                    if (expl > 0 && dmg_str[0] == '\0') {
                        snprintf(dmg_str, sizeof(dmg_str), "%d", expl);
                    }
                } else if (strcmp(keys[kv_count], "dmg") == 0) {
                    snprintf(dmg_str, sizeof(dmg_str), "%s", vals[kv_count]);
                } else if (strcmp(keys[kv_count], "health") == 0) {
                    health = atoi(vals[kv_count]);
                } else if (strcmp(keys[kv_count], "spawnflags") == 0) {
                    spawnflags = atoi(vals[kv_count]);
                }
                kv_count++;
            }
        }

        if (strcmp(classname, "worldspawn") == 0) continue;
        if (classname[0] == '\0') continue;

        /* For func_ladder, emit a brush with contents ladder (invisible physical brush) */
        if (strcmp(classname, "func_ladder") == 0 && model_str[0] == '*') {
            int midx = atoi(model_str + 1);
            if (midx > 0 && (unsigned int)midx < num_models) {
                const BspModel* m = &models[midx];
                sb_appendf(sb, "brush {\n  mins %.1f %.1f %.1f\n  maxs %.1f %.1f %.1f\n  contents ladder\n  visible false\n}\n",
                           m->mins[0], m->mins[1], m->mins[2], m->maxs[0], m->maxs[1], m->maxs[2]);
            }
            continue;
        }

        /* Skip static brush models whose faces are already part of the solid mesh world */
        if (strcmp(classname, "func_wall") == 0 || strcmp(classname, "func_illusionary") == 0) {
            continue;
        }
        if (rules && rules->breakable_trigger_health > 0 &&
            strcmp(classname, "func_breakable") == 0 && (spawnflags & 1) && health <= 0) {
            health = rules->breakable_trigger_health;
        }

        /* Compute origin and mins/maxs from brush model if present */
        if (model_str[0] == '*') {
            int midx = atoi(model_str + 1);
            if (midx > 0 && (unsigned int)midx < num_models) {
                const BspModel* m = &models[midx];
                float offset[3] = {0};
                if (origin[0]) sscanf(origin, "%f %f %f", &offset[0], &offset[1], &offset[2]);
                if (origin[0] == '\0') {
                    float cx = 0.5f * (m->mins[0] + m->maxs[0]);
                    float cy = 0.5f * (m->mins[1] + m->maxs[1]);
                    float cz = 0.5f * (m->mins[2] + m->maxs[2]);
                    snprintf(origin, sizeof(origin), "%.1f %.1f %.1f", cx, cy, cz);
                }
                snprintf(mins_str, sizeof(mins_str), "%.1f %.1f %.1f", m->mins[0] + offset[0], m->mins[1] + offset[1], m->mins[2] + offset[2]);
                snprintf(maxs_str, sizeof(maxs_str), "%.1f %.1f %.1f", m->maxs[0] + offset[0], m->maxs[1] + offset[1], m->maxs[2] + offset[2]);
            }
        }

        sb_append_n(sb, "entity {\n", 9);
        sb_appendf(sb, "  \"classname\" \"%s\"\n", classname);
        if (strcmp(classname, "func_door") == 0 ||
            strcmp(classname, "func_door_rotating") == 0 ||
            strcmp(classname, "trigger_multiple") == 0)
            sb_appendf(sb, "  \"inline_brush_mover\" \"1\"\n");
        if (model_str[0]) sb_appendf(sb, "  \"model\" \"%s\"\n", model_str);
        if (origin[0]) sb_appendf(sb, "  \"origin\" \"%s\"\n", origin);
        if (mins_str[0]) sb_appendf(sb, "  \"mins\" \"%s\"\n", mins_str);
        if (maxs_str[0]) sb_appendf(sb, "  \"maxs\" \"%s\"\n", maxs_str);
        if (angles[0]) sb_appendf(sb, "  \"angles\" \"%s\"\n", angles);
        if (target[0]) sb_appendf(sb, "  \"target\" \"%s\"\n", target);
        if (targetname[0]) sb_appendf(sb, "  \"targetname\" \"%s\"\n", targetname);
        if (strcmp(classname, "func_door") == 0 || strcmp(classname, "func_door_rotating") == 0) {
            for (int i = 0; i < kv_count; ++i) {
                const char* key = keys[i];
                if (strcmp(key, "angle") == 0 || strcmp(key, "speed") == 0 ||
                    strcmp(key, "wait") == 0 || strcmp(key, "lip") == 0 ||
                    strcmp(key, "distance") == 0)
                    sb_appendf(sb, "  \"%s\" \"%s\"\n", key, vals[i]);
            }
        }
        if (strcmp(classname, "armoury_entity") == 0) {
            for (int i = 0; i < kv_count; ++i) {
                if (strcmp(keys[i], "item") == 0 || strcmp(keys[i], "count") == 0)
                    sb_appendf(sb, "  \"%s\" \"%s\"\n", keys[i], vals[i]);
            }
        }
        if (message[0]) sb_appendf(sb, "  \"message\" \"%s\"\n", message);
        if (team_str[0]) sb_appendf(sb, "  \"team\" \"%s\"\n", team_str);
        if (dmg_str[0]) sb_appendf(sb, "  \"dmg\" \"%s\"\n", dmg_str);
        if (explodemagnitude_str[0]) sb_appendf(sb, "  \"explodemagnitude\" \"%s\"\n", explodemagnitude_str);
        if (health > 0) sb_appendf(sb, "  \"health\" \"%d\"\n", health);
        if (spawnflags > 0) sb_appendf(sb, "  \"spawnflags\" \"%d\"\n", spawnflags);
        if (rules && class_listed(rules->anchors, rules->anchor_count, classname)) {
            sb_append_n(sb, "  \"spawn_anchor\" \"1\"\n", 21);
        }
        sb_append_n(sb, "}\n", 2);
    }
}

enum { LIGHTMAP_SIZE = 512, LIGHTMAP_PAGES = 32 };

typedef struct {
    int page, x, y, s, t, width, height;
} FaceLightmap;

static FaceLightmap* pack_lightmaps(const unsigned char* bsp, size_t size,
                                    unsigned int* face_count) {
    if (size < sizeof(BspHeader)) return NULL;
    const BspHeader* h = (const BspHeader*)bsp;
    unsigned int vertices, edges, surfedges, texinfo, lighting;
    if (h->version != GOLDSRC_BSP_VERSION ||
        !lump_ok(h,size,LUMP_FACES,sizeof(BspFace),face_count) ||
        !lump_ok(h,size,LUMP_VERTEXES,sizeof(BspVertex),&vertices) ||
        !lump_ok(h,size,LUMP_EDGES,sizeof(BspEdge),&edges) ||
        !lump_ok(h,size,LUMP_SURFEDGES,sizeof(int),&surfedges) ||
        !lump_ok(h,size,LUMP_TEXINFO,sizeof(BspTexInfo),&texinfo) ||
        !lump_ok(h,size,LUMP_LIGHTING,1,&lighting) || !lighting)
        return NULL;
    const BspFace* face = (const BspFace*)(bsp + h->lumps[LUMP_FACES].offset);
    const BspTexInfo* ti = (const BspTexInfo*)(bsp + h->lumps[LUMP_TEXINFO].offset);
    const BspVertex* v = (const BspVertex*)(bsp + h->lumps[LUMP_VERTEXES].offset);
    const BspEdge* e = (const BspEdge*)(bsp + h->lumps[LUMP_EDGES].offset);
    const int* surf = (const int*)(bsp + h->lumps[LUMP_SURFEDGES].offset);
    FaceLightmap* result = (FaceLightmap*)calloc(*face_count, sizeof(*result));
    if (!result) return NULL;
    int page = 0, x = 0, y = 0, shelf = 0;
    for (unsigned int fi = 0; fi < *face_count && page < LIGHTMAP_PAGES; ++fi) {
        const BspFace* f = &face[fi];
        if (f->lightofs < 0 || (unsigned)f->lightofs >= lighting ||
            f->texinfo < 0 || (unsigned)f->texinfo >= texinfo ||
            f->numedges < 3 || f->firstedge < 0 ||
            (size_t)f->firstedge + f->numedges > surfedges)
            continue;
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        int valid = 1;
        for (int i = 0; i < f->numedges; ++i) {
            const int se = surf[f->firstedge + i];
            const unsigned edge = se < 0 ? 0u - (unsigned)se : (unsigned)se;
            if (edge >= edges || e[edge].v[se < 0] >= vertices) { valid = 0; break; }
            const float* pos = v[e[edge].v[se < 0]].point;
            for (int axis = 0; axis < 2; ++axis) {
                const float* vec = ti[f->texinfo].vecs[axis];
                const float value = (pos[0]*vec[0]+pos[1]*vec[1]+pos[2]*vec[2]+vec[3])/16.f;
                if (!isfinite(value) || fabsf(value) > 1e6f) valid = 0;
                lo[axis] = fminf(lo[axis], value);
                hi[axis] = fmaxf(hi[axis], value);
            }
        }
        if (!valid) continue;
        const int s = (int)floorf(lo[0]), t = (int)floorf(lo[1]);
        const int w = (int)ceilf(hi[0])-s+1, ht = (int)ceilf(hi[1])-t+1;
        if (w <= 0 || ht <= 0 || w > LIGHTMAP_SIZE-2 || ht > LIGHTMAP_SIZE-2 ||
            (size_t)w * ht * 3 > lighting - (unsigned)f->lightofs)
            continue;
        if (x + w + 2 > LIGHTMAP_SIZE) { x = 0; y += shelf; shelf = 0; }
        if (y + ht + 2 > LIGHTMAP_SIZE) { ++page; x = y = shelf = 0; }
        if (page >= LIGHTMAP_PAGES) break;
        result[fi] = (FaceLightmap){page, x+1, y+1, s, t, w, ht};
        x += w + 2;
        if (shelf < ht + 2) shelf = ht + 2;
    }
    return result;
}

int goldsrc_bsp_lightmap_page(const unsigned char* bsp, size_t size, int page,
                             unsigned char** out, unsigned int* out_size) {
    if (!bsp || !out || !out_size || page < 0 || page >= LIGHTMAP_PAGES) return 0;
    unsigned int count = 0;
    FaceLightmap* layout = pack_lightmaps(bsp, size, &count);
    if (!layout) return 0;
    const BspHeader* h = (const BspHeader*)bsp;
    const BspFace* faces = (const BspFace*)(bsp + h->lumps[LUMP_FACES].offset);
    const unsigned char* light = bsp + h->lumps[LUMP_LIGHTING].offset;
    enum { BYTES = 18 + LIGHTMAP_SIZE * LIGHTMAP_SIZE * 3 };
    unsigned char* tga = (unsigned char*)calloc(1, BYTES);
    int found = 0;
    if (tga) for (unsigned int i = 0; i < count; ++i) {
        const FaceLightmap* lm = &layout[i];
        if (!lm->width || lm->page != page) continue;
        found = 1;
        const unsigned char* source = light + faces[i].lightofs;
        for (int row = -1; row <= lm->height; ++row) {
            const int v = row < 0 ? 0 : row >= lm->height ? lm->height-1 : row;
            for (int col = -1; col <= lm->width; ++col) {
                const int u = col < 0 ? 0 : col >= lm->width ? lm->width-1 : col;
                const unsigned char* rgb = source + (v*lm->width + u)*3;
                unsigned char* pixel = tga + 18 + ((lm->y+row)*LIGHTMAP_SIZE + lm->x+col)*3;
                pixel[0] = rgb[2]; pixel[1] = rgb[1]; pixel[2] = rgb[0];
            }
        }
    }
    free(layout);
    if (!found) { free(tga); return 0; }
    tga[2] = 2;
    tga[13] = tga[15] = LIGHTMAP_SIZE >> 8;
    tga[16] = 24;
    tga[17] = 0x20;
    *out = tga;
    *out_size = BYTES;
    return 1;
}

/* Material group structures for batching world geometry into meshes */
typedef struct {
    float x, y, z;
    float u, v;
    float nx, ny, nz;
    float lu, lv;
} MeshVert;

typedef struct {
    char mat[64];
    int nonsolid;
    int cutout;
    int lightmap_page;
    unsigned int map_model;
    MeshVert* verts;
    unsigned int num_verts;
    unsigned int cap_verts;
    unsigned int* indices;
    unsigned int num_indices;
    unsigned int cap_indices;
} MeshGroup;

static int add_tri_to_group(MeshGroup* g, const MeshVert* v0, const MeshVert* v1, const MeshVert* v2) {
    if (g->num_verts + 3 > g->cap_verts) {
        unsigned int nc = g->cap_verts ? g->cap_verts * 2 : 256;
        while (nc < g->num_verts + 3) nc *= 2;
        MeshVert* nv = (MeshVert*)realloc(g->verts, nc * sizeof(MeshVert));
        if (!nv) return 0;
        g->verts = nv;
        g->cap_verts = nc;
    }
    if (g->num_indices + 3 > g->cap_indices) {
        unsigned int nc = g->cap_indices ? g->cap_indices * 2 : 256;
        while (nc < g->num_indices + 3) nc *= 2;
        unsigned int* ni = (unsigned int*)realloc(g->indices, nc * sizeof(unsigned int));
        if (!ni) return 0;
        g->indices = ni;
        g->cap_indices = nc;
    }
    unsigned int base = g->num_verts;
    g->verts[base + 0] = *v0;
    g->verts[base + 1] = *v1;
    g->verts[base + 2] = *v2;
    g->num_verts += 3;

    g->indices[g->num_indices + 0] = base + 0;
    g->indices[g->num_indices + 1] = base + 1;
    g->indices[g->num_indices + 2] = base + 2;
    g->num_indices += 3;
    return 1;
}

int goldsrc_bsp_to_hxmap(const unsigned char* bsp_data, size_t bsp_size,
                         const char* map_name, const GoldSrcBspRules* rules,
                         unsigned char** out_buf, unsigned int* out_size) {
    if (!bsp_data || bsp_size < sizeof(BspHeader) || !out_buf || !out_size) return 0;

    const BspHeader* hdr = (const BspHeader*)bsp_data;
    if (hdr->version != GOLDSRC_BSP_VERSION) return 0;

    unsigned int num_planes = 0, num_verts = 0, num_edges = 0, num_surfedges = 0;
    unsigned int num_texinfo = 0, num_faces = 0, num_models = 0;

    if (!lump_ok(hdr, bsp_size, LUMP_PLANES, sizeof(BspPlane), &num_planes) ||
        !lump_ok(hdr, bsp_size, LUMP_VERTEXES, sizeof(BspVertex), &num_verts) ||
        !lump_ok(hdr, bsp_size, LUMP_EDGES, sizeof(BspEdge), &num_edges) ||
        !lump_ok(hdr, bsp_size, LUMP_SURFEDGES, sizeof(int), &num_surfedges) ||
        !lump_ok(hdr, bsp_size, LUMP_TEXINFO, sizeof(BspTexInfo), &num_texinfo) ||
        !lump_ok(hdr, bsp_size, LUMP_FACES, sizeof(BspFace), &num_faces) ||
        !lump_ok(hdr, bsp_size, LUMP_MODELS, sizeof(BspModel), &num_models) ||
        !lump_ok(hdr, bsp_size, LUMP_ENTITIES, 1, NULL) ||
        !lump_ok(hdr, bsp_size, LUMP_TEXTURES, 1, NULL)) {
        return 0;
    }

    const BspPlane* planes = (const BspPlane*)(bsp_data + hdr->lumps[LUMP_PLANES].offset);
    const BspVertex* verts = (const BspVertex*)(bsp_data + hdr->lumps[LUMP_VERTEXES].offset);
    const BspEdge* edges = (const BspEdge*)(bsp_data + hdr->lumps[LUMP_EDGES].offset);
    const int* surfedges = (const int*)(bsp_data + hdr->lumps[LUMP_SURFEDGES].offset);
    const BspTexInfo* texinfos = (const BspTexInfo*)(bsp_data + hdr->lumps[LUMP_TEXINFO].offset);
    const BspFace* faces = (const BspFace*)(bsp_data + hdr->lumps[LUMP_FACES].offset);
    const BspModel* models = (const BspModel*)(bsp_data + hdr->lumps[LUMP_MODELS].offset);

    StrBuf sb;
    if (!sb_init(&sb, 2 * 1024 * 1024)) return 0;

    char clean_map[64] = "map";
    if (map_name && map_name[0]) {
        const char* slash = strrchr(map_name, '/');
        const char* base = slash ? slash + 1 : map_name;
        size_t i = 0;
        while (base[i] && base[i] != '.' && i + 1 < sizeof(clean_map)) {
            clean_map[i] = base[i];
            i++;
        }
        clean_map[i] = '\0';
    }
    sb_appendf(&sb, "map {\n  version 2\n  name %s\n}\n", clean_map);

    /* Parse skyname and emit environment_skybox */
    const char* ent_text = (const char*)(bsp_data + hdr->lumps[LUMP_ENTITIES].offset);
    size_t ent_len = (size_t)hdr->lumps[LUMP_ENTITIES].length;
    GoldSrcSky sky;
    goldsrc_sky_from_entities(ent_text, ent_len, ".tga", &sky);

    sb_append_n(&sb, "entity {\n", 9);
    sb_append_n(&sb, "  \"classname\" \"environment_skybox\"\n", 35);
    sb_appendf(&sb, "  \"face_rt\" \"%s\"\n", sky.face[0]);
    sb_appendf(&sb, "  \"face_lf\" \"%s\"\n", sky.face[1]);
    sb_appendf(&sb, "  \"face_bk\" \"%s\"\n", sky.face[2]);
    sb_appendf(&sb, "  \"face_ft\" \"%s\"\n", sky.face[3]);
    sb_appendf(&sb, "  \"face_up\" \"%s\"\n", sky.face[4]);
    sb_appendf(&sb, "  \"face_dn\" \"%s\"\n", sky.face[5]);
    sb_append_n(&sb, "}\n", 2);

    /* Group visible faces into meshes by material */
    MeshGroup* groups = (MeshGroup*)calloc(num_faces ? num_faces : 1, sizeof(*groups));
    if (!groups) { free(sb.data); return 0; }
    int group_count = 0;
    unsigned int lm_faces = 0;
    FaceLightmap* lightmaps = map_name && strncmp(map_name, "maps/", 5) == 0
        ? pack_lightmaps(bsp_data, bsp_size, &lm_faces) : NULL;

    /* Determine visible models from entities (submodels like crates, decorations, walls) */
    unsigned char* is_visible_model = (unsigned char*)calloc(num_models ? num_models : 1, 1);
    float (*origins)[3] = (float (*)[3])calloc(num_models ? num_models : 1, sizeof(*origins));
    if (is_visible_model) {
        get_visible_models(ent_text, ent_len, is_visible_model, origins, num_models, rules);
    }

    MeshVert poly[64];
    for (unsigned int midx = 0; midx < (num_models ? num_models : 1); ++midx) {
        if (num_models > 0 && is_visible_model && !is_visible_model[midx]) continue;

        unsigned int start_face = (num_models > 0) ? (unsigned int)models[midx].firstface : 0;
        unsigned int face_count = (num_models > 0) ? (unsigned int)models[midx].numfaces : num_faces;
        unsigned int end_face = start_face + face_count;
        if (end_face > num_faces) end_face = num_faces;

        for (unsigned int fi = start_face; fi < end_face; ++fi) {
            const BspFace* f = &faces[fi];
            if (f->numedges < 3 || f->numedges > 64) continue;
            if (f->firstedge < 0 || (unsigned int)(f->firstedge + f->numedges) > num_surfedges) continue;
            if (f->planenum < 0 || (unsigned int)f->planenum >= num_planes) continue;

            char mat[64] = "common/caulk";
            unsigned int tex_w = 16, tex_h = 16;
            int cutout = 0;
            if (f->texinfo >= 0 && (unsigned int)f->texinfo < num_texinfo) {
                get_miptex_info(bsp_data, hdr, texinfos[f->texinfo].miptex, mat, sizeof(mat), &tex_w, &tex_h, &cutout);
            }
            /* Skip sky, triggers, clips, hints, skips, nulls, caulk, nodraw from solid world geometry */
            if (strstr(mat, "sky") != NULL || strstr(mat, "trigger") != NULL ||
                strstr(mat, "clip") != NULL || strstr(mat, "null") != NULL ||
                strstr(mat, "origin") != NULL || strstr(mat, "hint") != NULL ||
                strstr(mat, "skip") != NULL || strstr(mat, "caulk") != NULL ||
                strstr(mat, "nodraw") != NULL || strstr(mat, "invisible") != NULL ||
                strstr(mat, "aaatrigger") != NULL || strstr(mat, "ladder") != NULL) {
                continue;
            }

            const BspPlane* pl = &planes[f->planenum];
            float fn[3] = {
                f->side ? -pl->normal[0] : pl->normal[0],
                f->side ? -pl->normal[1] : pl->normal[1],
                f->side ? -pl->normal[2] : pl->normal[2]
            };

            if (f->texinfo < 0 || (unsigned)f->texinfo >= num_texinfo) continue;
            const BspTexInfo* ti = &texinfos[f->texinfo];
            const FaceLightmap* lm = lightmaps && fi < lm_faces ? &lightmaps[fi] : NULL;
            const int lightmap_page = lm && lm->width ? lm->page : -1;
            float inv_w = 1.0f / (float)tex_w;
            float inv_h = 1.0f / (float)tex_h;

            int npts = 0;
            for (int ei = 0; ei < f->numedges; ++ei) {
                int se = surfedges[f->firstedge + ei];
                unsigned int eidx = (unsigned int)(se >= 0 ? se : -se);
                if (eidx >= num_edges) { npts = 0; break; }
                unsigned short vidx = (se >= 0) ? edges[eidx].v[0] : edges[eidx].v[1];
                if (vidx >= num_verts) { npts = 0; break; }

                float px = verts[vidx].point[0];
                float py = verts[vidx].point[1];
                float pz = verts[vidx].point[2];

                float u = (px * ti->vecs[0][0] + py * ti->vecs[0][1] + pz * ti->vecs[0][2] + ti->vecs[0][3]) * inv_w;
                float v = (px * ti->vecs[1][0] + py * ti->vecs[1][1] + pz * ti->vecs[1][2] + ti->vecs[1][3]) * inv_h;

                poly[npts].x = px + (origins ? origins[midx][0] : 0.f);
                poly[npts].y = py + (origins ? origins[midx][1] : 0.f);
                poly[npts].z = pz + (origins ? origins[midx][2] : 0.f);
                poly[npts].u = u;
                poly[npts].v = v;
                poly[npts].nx = fn[0];
                poly[npts].ny = fn[1];
                poly[npts].nz = fn[2];
                poly[npts].lu = poly[npts].lv = 0.f;
                if (lightmap_page >= 0) {
                    poly[npts].lu = (lm->x + 0.5f + u * tex_w / 16.f - lm->s) / LIGHTMAP_SIZE;
                    poly[npts].lv = (lm->y + 0.5f + v * tex_h / 16.f - lm->t) / LIGHTMAP_SIZE;
                }
                npts++;
            }
            if (npts < 3) continue;

            /* Find or create group */
            int is_nonsolid = (num_models > 0 && is_visible_model && is_visible_model[midx] == 2) ? 1 : 0;
            int gidx = -1;
            for (int g = 0; g < group_count; ++g) {
                if (groups[g].nonsolid == is_nonsolid && groups[g].map_model == midx &&
                    groups[g].lightmap_page == lightmap_page && groups[g].cutout == cutout && strcmp(groups[g].mat, mat) == 0) {
                    gidx = g;
                    break;
                }
            }
            if (gidx < 0) {
                if ((unsigned)group_count < num_faces) {
                    gidx = group_count++;
                    snprintf(groups[gidx].mat, sizeof(groups[gidx].mat), "%s", mat);
                    groups[gidx].nonsolid = is_nonsolid;
                    groups[gidx].cutout = cutout;
                    groups[gidx].map_model = midx;
                    groups[gidx].lightmap_page = lightmap_page;
                } else {
                    continue;
                }
            }

            /* GoldSrc BSP edges wind clockwise with respect to face normal; reverse order (0, i+1, i) so normal points outward */
            for (int i = 1; i + 1 < npts; ++i) {
                add_tri_to_group(&groups[gidx], &poly[0], &poly[i + 1], &poly[i]);
            }
        }
    }
    if (is_visible_model) free(is_visible_model);
    free(lightmaps);
    free(origins);

    /* Emit meshes */
    for (int g = 0; g < group_count; ++g) {
        MeshGroup* grp = &groups[g];
        if (grp->num_indices == 0) continue;

        sb_append_n(&sb, "mesh {\n", 7);
        if (grp->map_model > 0) {
            sb_appendf(&sb, "  model %u\n", grp->map_model);
        }
        sb_appendf(&sb, "  material \"%s\"\n", grp->mat);
        if (grp->cutout) sb_appendf(&sb, "  cutout 1\n");
        if (grp->lightmap_page >= 0) {
            const char* ext = strrchr(map_name, '.');
            const int length = ext ? (int)(ext - map_name) : (int)strlen(map_name);
            sb_appendf(&sb, "  lightmap \"%.*s.lm%d.tga\"\n", length, map_name, grp->lightmap_page);
        }
        if (grp->nonsolid) {
            sb_append_n(&sb, "  contents nonsolid\n", 20);
        } else {
            sb_append_n(&sb, "  contents solid\n", 17);
        }

        for (unsigned int v = 0; v < grp->num_verts; ++v) {
            const MeshVert* mv = &grp->verts[v];
            sb_appendf(&sb, "  v %.2f %.2f %.2f %.4f %.4f %.3f %.3f %.3f %.7f %.7f\n",
                       mv->x, mv->y, mv->z, mv->u, mv->v, mv->nx, mv->ny, mv->nz, mv->lu, mv->lv);
        }
        for (unsigned int idx = 0; idx + 2 < grp->num_indices; idx += 3) {
            sb_appendf(&sb, "  f %u %u %u\n", grp->indices[idx], grp->indices[idx + 1], grp->indices[idx + 2]);
        }
        sb_append_n(&sb, "}\n", 2);

        free(grp->verts);
        free(grp->indices);
    }
    free(groups);

    /* Emit entities (spawns, items, breakables, ladders) */
    emit_entities(&sb, ent_text, ent_len, models, num_models, rules);

    *out_buf = (unsigned char*)sb.data;
    *out_size = (unsigned int)sb.len;
    return 1;
}
