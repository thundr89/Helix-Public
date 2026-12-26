#include "helix/fs/iasset_plugin.h"
#include "common/hxfs_cache.h"
#include "goldsrc/bsp.h"

static char g_cs16_cache_dir[512] = "";
#include "goldsrc/mdl.h"
#include "goldsrc/miptex.h"
#include "goldsrc/spr.h"
#include "goldsrc/walk.h"
#include "goldsrc/wad_textures.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define CS16_EXPORT __declspec(dllexport)
#else
#include <dirent.h>
#include <sys/stat.h>
#define CS16_EXPORT __attribute__((visibility("default")))
#endif

typedef struct {
    char* vpath;
    char* disk_path;
    char* layer_name;
    int has_obj;
} LooseEntry;

typedef struct {
    char clean_name[64];
    int is_masked;
    char* bsp_disk_path;
} EmbeddedTex;

typedef struct {
    char clean_name[64];
    int tex_index;
    int is_masked;
    char* mdl_disk_path;
} ModelTex;

typedef struct {
    char* layer;
    char* prefix;
    char* name;
} StoredDiscard;

typedef struct {
    hxAssetPlugin base;
    GoldSrcWad** wads;
    int wad_count;
    int wad_cap;
    LooseEntry* files;
    int file_count;
    int file_cap;
    EmbeddedTex* embedded_texs;
    int embedded_tex_count;
    int embedded_tex_cap;
    ModelTex* model_texs;
    int model_tex_count;
    int model_tex_cap;
    char** layer_paths;
    int layer_count;
    StoredDiscard* discards;
    int discard_count;
    char* opened_root;
    int hd_available;
} Cs16Plugin;

static int cs_strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static int cs_ends_with(const char* s, const char* suffix) {
    size_t sl = strlen(s);
    size_t su = strlen(suffix);
    if (sl < su) return 0;
    return cs_strcasecmp(s + sl - su, suffix) == 0;
}

static char* cs_strdup(const char* s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char* p = (char*)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static const char* layer_name_from_path(const char* path) {
    if (!path || !path[0]) return "";
    const char* slash = strrchr(path, '/');
    const char* bslash = strrchr(path, '\\');
    const char* last = slash > bslash ? slash : bslash;
    return last ? last + 1 : path;
}

static int is_discarded(const Cs16Plugin* p, const char* vpath, const char* layer) {
    if (!p || !vpath || !p->discards || p->discard_count <= 0) return 0;
    for (int i = 0; i < p->discard_count; ++i) {
        const StoredDiscard* d = &p->discards[i];
        if (d->layer && d->layer[0]) {
            if (!layer || !layer[0] || cs_strcasecmp(d->layer, layer) != 0) continue;
        }
        if (d->name && d->name[0]) {
            const char* slash = strrchr(vpath, '/');
            const char* base = slash ? slash + 1 : vpath;
            if (cs_strcasecmp(base, d->name) == 0) return 1;
        }
        if (d->prefix && d->prefix[0]) {
            size_t plen = strlen(d->prefix);
            if (cs_strcasecmp(vpath, d->prefix) == 0) return 1;
            if (strncasecmp(vpath, d->prefix, plen) == 0 && (vpath[plen] == '/' || vpath[plen] == '\0')) return 1;
        }
    }
    return 0;
}

static void add_wad(Cs16Plugin* p, const char* path) {
    GoldSrcWad* wad = goldsrc_wad_open(path);
    if (!wad) return;
    if (p->wad_count == p->wad_cap) {
        int nc = p->wad_cap ? p->wad_cap * 2 : 16;
        GoldSrcWad** nw = (GoldSrcWad**)realloc(p->wads, (size_t)nc * sizeof(*nw));
        if (!nw) { goldsrc_wad_close(wad); return; }
        p->wads = nw;
        p->wad_cap = nc;
    }
    p->wads[p->wad_count++] = wad;
}

static void add_loose_file(Cs16Plugin* p, const char* vpath, const char* disk_path, const char* layer, int has_obj) {
    if (is_discarded(p, vpath, layer)) return;
    for (int i = 0; i < p->file_count; ++i) {
        if (cs_strcasecmp(p->files[i].vpath, vpath) == 0) {
            free(p->files[i].disk_path);
            free(p->files[i].layer_name);
            p->files[i].disk_path = cs_strdup(disk_path);
            p->files[i].layer_name = cs_strdup(layer);
            p->files[i].has_obj = has_obj;
            return;
        }
    }
    if (p->file_count == p->file_cap) {
        int nc = p->file_cap ? p->file_cap * 2 : 256;
        LooseEntry* nf = (LooseEntry*)realloc(p->files, (size_t)nc * sizeof(LooseEntry));
        if (!nf) return;
        p->files = nf;
        p->file_cap = nc;
    }
    p->files[p->file_count].vpath = cs_strdup(vpath);
    p->files[p->file_count].disk_path = cs_strdup(disk_path);
    p->files[p->file_count].layer_name = cs_strdup(layer);
    p->files[p->file_count].has_obj = has_obj;
    p->file_count++;
}

static void index_bsp_embedded_textures(Cs16Plugin* p, const char* bsp_disk_path) {
    FILE* f = fopen(bsp_disk_path, "rb");
    if (!f) return;
    int version = 0;
    if (fread(&version, 1, 4, f) != 4 || version != 30) {
        fclose(f);
        return;
    }
    if (fseek(f, 4 + 2 * 8, SEEK_SET) != 0) { fclose(f); return; }
    int lump_ofs = 0, lump_len = 0;
    if (fread(&lump_ofs, 1, 4, f) != 4 || fread(&lump_len, 1, 4, f) != 4) { fclose(f); return; }
    if (lump_ofs <= 0 || lump_len < 4) { fclose(f); return; }

    if (fseek(f, lump_ofs, SEEK_SET) != 0) { fclose(f); return; }
    int count = 0;
    if (fread(&count, 1, 4, f) != 4 || count <= 0 || count > 4096) { fclose(f); return; }

    int* offsets = (int*)malloc((size_t)count * sizeof(int));
    if (!offsets) { fclose(f); return; }
    if (fread(offsets, sizeof(int), (size_t)count, f) != (size_t)count) {
        free(offsets);
        fclose(f);
        return;
    }

    for (int i = 0; i < count; ++i) {
        if (offsets[i] <= 0 || offsets[i] + 40 > lump_len) continue;
        if (fseek(f, lump_ofs + offsets[i], SEEK_SET) != 0) continue;
        char name[16];
        unsigned int width, height, mofs[4];
        if (fread(name, 1, 16, f) != 16) continue;
        if (fread(&width, 1, 4, f) != 4) continue;
        if (fread(&height, 1, 4, f) != 4) continue;
        if (fread(mofs, sizeof(unsigned int), 4, f) != 4) continue;
        if (mofs[0] == 0) continue;

        char raw[17];
        memcpy(raw, name, 16);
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

        int exists = 0;
        for (int e = 0; e < p->embedded_tex_count; ++e) {
            if (strcmp(p->embedded_texs[e].clean_name, clean) == 0) {
                exists = 1;
                break;
            }
        }
        if (exists) continue;

        if (p->embedded_tex_count == p->embedded_tex_cap) {
            int nc = p->embedded_tex_cap ? p->embedded_tex_cap * 2 : 64;
            EmbeddedTex* ne = (EmbeddedTex*)realloc(p->embedded_texs, (size_t)nc * sizeof(EmbeddedTex));
            if (!ne) break;
            p->embedded_texs = ne;
            p->embedded_tex_cap = nc;
        }
        snprintf(p->embedded_texs[p->embedded_tex_count].clean_name,
                 sizeof(p->embedded_texs[p->embedded_tex_count].clean_name), "%s", clean);
        p->embedded_texs[p->embedded_tex_count].is_masked = goldsrc_miptex_is_masked(raw);
        p->embedded_texs[p->embedded_tex_count].bsp_disk_path = cs_strdup(bsp_disk_path);
        p->embedded_tex_count++;
    }

    free(offsets);
    fclose(f);
}

static void index_mdl_textures(Cs16Plugin* p, const char* mdl_disk_path) {
    FILE* f = fopen(mdl_disk_path, "rb");
    if (!f) return;
    int id = 0, version = 0;
    if (fread(&id, 1, 4, f) != 4 || fread(&version, 1, 4, f) != 4) {
        fclose(f);
        return;
    }
    if (id != 0x54534449 || version != 10) {
        fclose(f);
        return;
    }
    if (fseek(f, 180, SEEK_SET) != 0) { fclose(f); return; }
    int numtex = 0, texidx = 0;
    if (fread(&numtex, 1, 4, f) != 4 || fread(&texidx, 1, 4, f) != 4) { fclose(f); return; }
    if (numtex <= 0 || numtex > 512 || texidx <= 0) { fclose(f); return; }

    for (int i = 0; i < numtex; ++i) {
        if (fseek(f, texidx + i * 80, SEEK_SET) != 0) break;
        char name[64];
        if (fread(name, 1, 64, f) != 64) break;
        name[63] = '\0';
        int flags = 0, width = 0, height = 0, pix_idx = 0;
        if (fread(&flags, 1, 4, f) != 4) break;
        if (fread(&width, 1, 4, f) != 4) break;
        if (fread(&height, 1, 4, f) != 4) break;
        if (fread(&pix_idx, 1, 4, f) != 4) break;
        if (width <= 0 || height <= 0 || pix_idx <= 0) continue;

        char clean[64];
        size_t j = 0;
        for (size_t k = 0; name[k] && j + 1 < sizeof(clean); ++k) {
            unsigned char uc = (unsigned char)name[k];
            char c = (char)tolower(uc);
            if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
            clean[j++] = c;
        }
        clean[j] = '\0';
        size_t clen = strlen(clean);
        if (clen > 4 && strcmp(clean + clen - 4, "_bmp") == 0) clean[clen - 4] = '\0';
        else if (clen > 4 && strcmp(clean + clen - 4, "_tga") == 0) clean[clen - 4] = '\0';
        if (!clean[0]) continue;

        int exists = 0;
        for (int e = 0; e < p->model_tex_count; ++e) {
            if (strcmp(p->model_texs[e].clean_name, clean) == 0) {
                exists = 1;
                break;
            }
        }
        if (exists) continue;

        if (p->model_tex_count == p->model_tex_cap) {
            int nc = p->model_tex_cap ? p->model_tex_cap * 2 : 64;
            ModelTex* ne = (ModelTex*)realloc(p->model_texs, (size_t)nc * sizeof(ModelTex));
            if (!ne) break;
            p->model_texs = ne;
            p->model_tex_cap = nc;
        }
        snprintf(p->model_texs[p->model_tex_count].clean_name,
                 sizeof(p->model_texs[p->model_tex_count].clean_name), "%s", clean);
        p->model_texs[p->model_tex_count].tex_index = i;
        p->model_texs[p->model_tex_count].is_masked = (name[0] == '{' || (flags & 0x0040) != 0) ? 1 : 0;
        p->model_texs[p->model_tex_count].mdl_disk_path = cs_strdup(mdl_disk_path);
        p->model_tex_count++;
    }
    fclose(f);
}

typedef struct {
    Cs16Plugin* plugin;
    const char* layer;
} Cs16Scan;

static int read_disk_file(const char* path, unsigned char** out_buf, unsigned int* out_size);

static int mdl_exports_obj(const char* path) {
    unsigned char* raw = NULL;
    unsigned int raw_size = 0;
    if (!read_disk_file(path, &raw, &raw_size)) return 0;
    unsigned char* obj = NULL;
    unsigned int obj_size = 0;
    int ok = goldsrc_mdl_to_obj(raw, raw_size, &obj, &obj_size);
    free(obj);
    free(raw);
    return ok;
}

static int scan_asset(void* user, const char* rel, const char* full, int is_dir) {
    Cs16Scan* scan = (Cs16Scan*)user;
    if (is_dir) return 0;
    if (!strchr(rel, '/') && cs_ends_with(rel, ".wad")) {
        add_wad(scan->plugin, full);
        return 0;
    }
    char* name = cs_strdup(rel);
    if (!name) return -1;
    for (char* c = name; *c; ++c) *c = (char)tolower((unsigned char)*c);
    if (!is_discarded(scan->plugin, name, scan->layer)) {
        const int studio_file = cs_ends_with(name, ".mdl");
        add_loose_file(scan->plugin, name, full, scan->layer,
                       studio_file && mdl_exports_obj(full));
        if (cs_ends_with(name, ".bsp"))
            index_bsp_embedded_textures(scan->plugin, full);
        else if (studio_file)
            index_mdl_textures(scan->plugin, full);
    }
    free(name);
    return 0;
}

static int read_disk_file(const char* path, unsigned char** out_buf, unsigned int* out_size) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0 || (unsigned long)sz > UINT_MAX) { fclose(f); return 0; }
    unsigned char* buf = (unsigned char*)malloc(sz ? (size_t)sz : 1);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    *out_buf = buf;
    *out_size = (unsigned int)sz;
    return 1;
}

static const LooseEntry* find_loose(const Cs16Plugin* p, const char* name) {
    for (int i = 0; i < p->file_count; ++i) {
        if (cs_strcasecmp(p->files[i].vpath, name) == 0) {
            return &p->files[i];
        }
    }
    return NULL;
}

static const char* const menu_backdrop_path = "textures/ui/cs16_original_backdrop.tga";

static int read_menu_backdrop(const Cs16Plugin* p, unsigned char** out_buf, unsigned int* out_size) {
    enum { width = 800, height = 600, tile_size = 256, header_size = 18, pixel_size = 3 };
    const unsigned int size = header_size + width * height * pixel_size;
    unsigned char* image = (unsigned char*)calloc(1, size);
    if (!image) return 0;
    image[2] = 2;
    image[12] = width & 255;
    image[13] = width >> 8;
    image[14] = height & 255;
    image[15] = height >> 8;
    image[16] = pixel_size * 8;
    image[17] = 0x20;

    /* Read a complete set from one layer so missing tiles cannot mix two games' backgrounds. */
    for (int layer = p->layer_count - 1; layer >= 0; --layer) {
        const char* root = p->layer_paths[layer];
        if (!root || !*root) continue;
        const char* layer_name = layer_name_from_path(root);
        if (cs_strcasecmp(layer_name, "valve") == 0) continue;
        int complete = 1;
        for (int y = 0; y < height && complete; y += tile_size) {
            for (int x = 0; x < width && complete; x += tile_size) {
                char tile_path[72], disk_path[2048];
                snprintf(tile_path, sizeof(tile_path), "resource/background/800_%d_%c_loading.tga",
                         y / tile_size + 1, 'a' + x / tile_size);
                const int disk_length = snprintf(disk_path, sizeof(disk_path), "%s/%s", root, tile_path);
                unsigned char* tile = NULL;
                unsigned int tile_bytes = 0;
                const int w = width - x < tile_size ? width - x : tile_size;
                const int h = height - y < tile_size ? height - y : tile_size;
                if (!is_discarded(p, tile_path, layer_name) && disk_length > 0 &&
                    (size_t)disk_length < sizeof(disk_path) && read_disk_file(disk_path, &tile, &tile_bytes) &&
                    tile_bytes >= header_size && tile[1] == 0 && tile[2] == 2 &&
                    (tile[12] | (tile[13] << 8)) == w && (tile[14] | (tile[15] << 8)) == h &&
                    tile[16] == pixel_size * 8 && (tile[17] & 0xd0) == 0 &&
                    tile_bytes >= (unsigned int)(header_size + tile[0] + w * h * pixel_size)) {
                    const unsigned char* pixels = tile + header_size + tile[0];
                    for (int row = 0; row < h; ++row) {
                        const int src_row = (tile[17] & 0x20) ? row : h - 1 - row;
                        memcpy(image + header_size + ((y + row) * width + x) * pixel_size,
                               pixels + src_row * w * pixel_size, w * pixel_size);
                    }
                } else {
                    complete = 0;
                }
                free(tile);
            }
        }
        if (complete) {
            *out_buf = image;
            *out_size = size;
            return 1;
        }
    }
    free(image);
    return 0;
}

static int bsp_path_for_hxmap(const char* name, char* out, size_t cap) {
    size_t len = strlen(name);
    if (len < 6 || !cs_ends_with(name, ".hxmap")) return 0;
    snprintf(out, cap, "%.*s.bsp", (int)(len - 6), name);
    return 1;
}

static int tex_name_for_tga(const char* name, char* out, size_t cap) {
    if (strncmp(name, "textures/", 9) != 0 && strncmp(name, "TEXTURES/", 9) != 0) return 0;
    const char* base = name + 9;
    size_t len = strlen(base);
    if (len == 0) return 0;
    if (cs_ends_with(base, ".tga")) len -= 4;
    else if (strchr(base, '.') != NULL) return 0;
    const char* star = memchr(base, '*', len);
    if (star) len = (size_t)(star - base);
    if (len == 0 || len >= cap) return 0;
    memcpy(out, base, len);
    out[len] = '\0';
    return 1;
}

static void free_storage(Cs16Plugin* p) {
    for (int i = 0; i < p->wad_count; ++i) {
        goldsrc_wad_close(p->wads[i]);
    }
    free(p->wads);
    p->wads = NULL;
    p->wad_count = 0;
    p->wad_cap = 0;

    for (int i = 0; i < p->file_count; ++i) {
        free(p->files[i].vpath);
        free(p->files[i].disk_path);
        free(p->files[i].layer_name);
    }
    free(p->files);
    p->files = NULL;
    p->file_count = 0;
    p->file_cap = 0;

    for (int i = 0; i < p->embedded_tex_count; ++i) {
        free(p->embedded_texs[i].bsp_disk_path);
    }
    free(p->embedded_texs);
    p->embedded_texs = NULL;
    p->embedded_tex_count = 0;
    p->embedded_tex_cap = 0;

    for (int i = 0; i < p->model_tex_count; ++i) {
        free(p->model_texs[i].mdl_disk_path);
    }
    free(p->model_texs);
    p->model_texs = NULL;
    p->model_tex_count = 0;
    p->model_tex_cap = 0;
}

static void reload_layers(Cs16Plugin* p) {
    free_storage(p);
    if (!p->layer_paths || p->layer_count <= 0) return;

    for (int i = 0; i < p->layer_count; ++i) {
        const char* root = p->layer_paths[i];
        if (!root || !root[0]) continue;
        Cs16Scan scan = {p, layer_name_from_path(root)};
        goldsrc_walk(root, scan_asset, &scan);
    }
}

static int dir_exists(const char* path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY));
#else
    struct stat st;
    return (stat(path, &st) == 0 && S_ISDIR(st.st_mode));
#endif
}

static void cs16_close(hxAssetPlugin* self) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    free_storage(p);
    for (int i = 0; i < p->layer_count; ++i) {
        free(p->layer_paths[i]);
    }
    free(p->layer_paths);
    p->layer_paths = NULL;
    p->layer_count = 0;

    for (int i = 0; i < p->discard_count; ++i) {
        free(p->discards[i].layer);
        free(p->discards[i].prefix);
        free(p->discards[i].name);
    }
    free(p->discards);
    p->discards = NULL;
    p->discard_count = 0;

    if (p->opened_root) {
        free(p->opened_root);
        p->opened_root = NULL;
    }
}

static void cs16_set_layers(hxAssetPlugin* self, const char** paths, int count) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    for (int i = 0; i < p->layer_count; ++i) {
        free(p->layer_paths[i]);
    }
    free(p->layer_paths);
    p->layer_paths = NULL;
    p->layer_count = 0;

    /* If opened_root is set, retain the opened GoldSrc base layers if paths doesn't contain them */
    int include_opened = 0;
    char valve_path[1024];
    valve_path[0] = '\0';
    if (p->opened_root && p->opened_root[0]) {
        int already_has = 0;
        for (int i = 0; i < count; ++i) {
            if (paths[i] && cs_strcasecmp(paths[i], p->opened_root) == 0) {
                already_has = 1;
                break;
            }
        }
        if (!already_has) {
            include_opened = 1;
            size_t dlen = strlen(p->opened_root);
            if (cs_ends_with(p->opened_root, "/cstrike") || cs_ends_with(p->opened_root, "\\cstrike")) {
                snprintf(valve_path, sizeof(valve_path), "%.*s/valve", (int)(dlen - 8), p->opened_root);
                if (!dir_exists(valve_path)) valve_path[0] = '\0';
            }
        }
    }

    int extra = include_opened ? (valve_path[0] ? 2 : 1) : 0;
    int total = count + extra;
    if (total > 0) {
        p->layer_paths = (char**)malloc((size_t)total * sizeof(char*));
        if (p->layer_paths) {
            int idx = 0;
            if (include_opened) {
                if (valve_path[0]) p->layer_paths[idx++] = cs_strdup(valve_path);
                p->layer_paths[idx++] = cs_strdup(p->opened_root);
            }
            for (int i = 0; i < count; ++i) {
                if (paths[i]) p->layer_paths[idx++] = cs_strdup(paths[i]);
            }
            p->layer_count = idx;
        }
    }
    reload_layers(p);
}

static void cs16_set_discard(hxAssetPlugin* self, const hxAssetDiscard* rules, int count) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    for (int i = 0; i < p->discard_count; ++i) {
        free(p->discards[i].layer);
        free(p->discards[i].prefix);
        free(p->discards[i].name);
    }
    free(p->discards);
    p->discards = NULL;
    p->discard_count = 0;

    if (rules && count > 0) {
        p->discards = (StoredDiscard*)calloc((size_t)count, sizeof(StoredDiscard));
        if (p->discards) {
            p->discard_count = count;
            for (int i = 0; i < count; ++i) {
                p->discards[i].layer = cs_strdup(rules[i].layer);
                p->discards[i].prefix = cs_strdup(rules[i].prefix);
                p->discards[i].name = cs_strdup(rules[i].name);
            }
        }
    }
    reload_layers(p);
}

static int cs16_hd_requested(void) {
    const char* env = getenv("HELIX_GS_HD_MODELS");
    if (env && *env) return strcmp(env, "0") != 0;
    FILE* f = fopen("cs16/config.cfg", "r");
    if (!f) f = fopen("config.cfg", "r");
    if (!f) return 0;
    char line[256];
    int enabled = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strstr(line, "gs_hd_models") != NULL) {
            if (strstr(line, "\"1\"") != NULL || strstr(line, " 1") != NULL) enabled = 1;
            else if (strstr(line, "\"0\"") != NULL || strstr(line, " 0") != NULL) enabled = 0;
        }
    }
    fclose(f);
    return enabled;
}

static int cs16_open_dir(hxAssetPlugin* self, const char* dir_path) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    if (!dir_path || !dir_path[0]) return 0;

    char cstrike_path[1024];
    char valve_path[1024];
    char cstrike_hd[1024];
    char valve_hd[1024];
    cstrike_path[0] = valve_path[0] = cstrike_hd[0] = valve_hd[0] = '\0';
    size_t dlen = strlen(dir_path);
    if (cs_ends_with(dir_path, "/cstrike") || cs_ends_with(dir_path, "\\cstrike")) {
        snprintf(cstrike_path, sizeof(cstrike_path), "%s", dir_path);
        snprintf(valve_path, sizeof(valve_path), "%.*s/valve", (int)(dlen - 8), dir_path);
        snprintf(cstrike_hd, sizeof(cstrike_hd), "%.*s/cstrike_hd", (int)(dlen - 8), dir_path);
        snprintf(valve_hd, sizeof(valve_hd), "%.*s/valve_hd", (int)(dlen - 8), dir_path);
    } else {
        snprintf(cstrike_path, sizeof(cstrike_path), "%s/cstrike", dir_path);
        snprintf(valve_path, sizeof(valve_path), "%s/valve", dir_path);
        snprintf(cstrike_hd, sizeof(cstrike_hd), "%s/cstrike_hd", dir_path);
        snprintf(valve_hd, sizeof(valve_hd), "%s/valve_hd", dir_path);
        if (!dir_exists(cstrike_path)) {
            snprintf(cstrike_path, sizeof(cstrike_path), "%s", dir_path);
        }
    }

    if (p->opened_root) free(p->opened_root);
    p->opened_root = cs_strdup(cstrike_path);

    const int has_valve = valve_path[0] && dir_exists(valve_path);
    const int has_valve_hd = valve_hd[0] && dir_exists(valve_hd);
    const int has_cstrike_hd = cstrike_hd[0] && dir_exists(cstrike_hd);
    p->hd_available = (has_valve_hd || has_cstrike_hd) ? 1 : 0;

    int want_hd = cs16_hd_requested();
    if (want_hd && !p->hd_available) {
        fprintf(stderr, "[CS16] HD asset folders (valve_hd / cstrike_hd) not found; falling back to standard assets.\n");
        want_hd = 0;
    }

    const char* layers[4];
    int nlayers = 0;
    if (has_valve) layers[nlayers++] = valve_path;
    if (want_hd && has_valve_hd) layers[nlayers++] = valve_hd;
    layers[nlayers++] = cstrike_path;
    if (want_hd && has_cstrike_hd) layers[nlayers++] = cstrike_hd;

    cs16_set_layers(self, (const char**)layers, nlayers);
    if (has_valve && p->discard_count == 0) {
        hxAssetDiscard default_rules[3];
        memset(default_rules, 0, sizeof(default_rules));
        default_rules[0].layer = "valve";
        default_rules[0].prefix = "maps";
        default_rules[1].layer = "valve";
        default_rules[1].prefix = "cl_dlls";
        default_rules[2].prefix = "config.cfg";
        cs16_set_discard(self, default_rules, 3);
    }
    return (p->file_count > 0 || p->wad_count > 0) ? 1 : 0;
}

static int cs16_open(hxAssetPlugin* self, const char* path) {
    return cs16_open_dir(self, path);
}

static int cs16_open_many(hxAssetPlugin* self, const char** paths, int count) {
    if (!paths || count <= 0) return 0;
    cs16_set_layers(self, paths, count);
    return count;
}

static const LooseEntry* find_model_loose(const Cs16Plugin* p, const char* name) {
    const LooseEntry* le = find_loose(p, name);
    if (le) return le;
    if (strncmp(name, "models/", 7) != 0) {
        char buf[256];
        snprintf(buf, sizeof(buf), "models/%s", name);
        le = find_loose(p, buf);
        if (le) return le;
    } else {
        le = find_loose(p, name + 7);
        if (le) return le;
    }
    return NULL;
}

static const LooseEntry* find_obj_source(const Cs16Plugin* p, const char* path) {
    const LooseEntry* source = find_model_loose(p, path);
    return source && source->has_obj ? source : NULL;
}

static int convert_mdl_path_to_obj_ex(const Cs16Plugin* p, const char* mdl_vpath, unsigned char** out_buf, unsigned int* out_size, int include_backpack) {
    const LooseEntry* le = find_obj_source(p, mdl_vpath);
    if (!le) return 0;
    unsigned char* raw = NULL;
    unsigned int raw_sz = 0;
    if (!read_disk_file(le->disk_path, &raw, &raw_sz)) return 0;
    int ok = goldsrc_mdl_to_obj_ex(raw, (size_t)raw_sz, out_buf, out_size, include_backpack);
    free(raw);
    return ok;
}

static int convert_mdl_path_to_obj(const Cs16Plugin* p, const char* mdl_vpath, unsigned char** out_buf, unsigned int* out_size) {
    return convert_mdl_path_to_obj_ex(p, mdl_vpath, out_buf, out_size, 0);
}

static const char* get_player_mdl_path_ex(const char* name, int* out_is_bomb) {
    if (out_is_bomb) *out_is_bomb = 0;
    if (strstr(name, "_bomb") != NULL) {
        if (out_is_bomb) *out_is_bomb = 1;
    }
    if (cs_strcasecmp(name, "player") == 0 || cs_strcasecmp(name, "player_t1") == 0 || cs_strcasecmp(name, "models/player.obj") == 0 || cs_strcasecmp(name, "models/player_t1.obj") == 0 || cs_strcasecmp(name, "models/player_t1_bomb.obj") == 0) return "models/player/terror/terror.mdl";
    if (cs_strcasecmp(name, "player_t2") == 0 || cs_strcasecmp(name, "models/player_t2.obj") == 0 || cs_strcasecmp(name, "models/player_t2_bomb.obj") == 0) return "models/player/leet/leet.mdl";
    if (cs_strcasecmp(name, "player_t3") == 0 || cs_strcasecmp(name, "models/player_t3.obj") == 0 || cs_strcasecmp(name, "models/player_t3_bomb.obj") == 0) return "models/player/arctic/arctic.mdl";
    if (cs_strcasecmp(name, "player_t4") == 0 || cs_strcasecmp(name, "models/player_t4.obj") == 0 || cs_strcasecmp(name, "models/player_t4_bomb.obj") == 0) return "models/player/guerilla/guerilla.mdl";
    if (cs_strcasecmp(name, "player_ct") == 0 || cs_strcasecmp(name, "player_ct1") == 0 || cs_strcasecmp(name, "models/player_ct.obj") == 0 || cs_strcasecmp(name, "models/player_ct1.obj") == 0) return "models/player/urban/urban.mdl";
    if (cs_strcasecmp(name, "player_ct2") == 0 || cs_strcasecmp(name, "models/player_ct2.obj") == 0) return "models/player/gsg9/gsg9.mdl";
    if (cs_strcasecmp(name, "player_ct3") == 0 || cs_strcasecmp(name, "models/player_ct3.obj") == 0) return "models/player/sas/sas.mdl";
    if (cs_strcasecmp(name, "player_ct4") == 0 || cs_strcasecmp(name, "models/player_ct4.obj") == 0) return "models/player/gign/gign.mdl";
    if (cs_strcasecmp(name, "player_vip") == 0 || cs_strcasecmp(name, "models/player_vip.obj") == 0) return "models/player/vip/vip.mdl";
    return NULL;
}

static const char* get_player_mdl_path(const char* name) {
    return get_player_mdl_path_ex(name, NULL);
}

static int shield_view_source(const char* name, char* path, size_t capacity) {
    const char* prefix = "models/v_shield_";
    if (!name || strncmp(name, prefix, strlen(prefix)) != 0) return 0;
    const char* stem = name + strlen(prefix);
    const char* dot = strchr(stem, '.');
    if (!dot) return 0;
    int len = (int)(dot - stem);
    if (len >= 3 && memcmp(dot - 3, "_up", 3) == 0) len -= 3;
    int written = snprintf(path, capacity, "models/shield/v_shield_%.*s.mdl", len, stem);
    return written > 0 && (size_t)written < capacity;
}

static int resolve_and_convert_model(const Cs16Plugin* p, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    char shield_path[128];
    if (shield_view_source(name, shield_path, sizeof(shield_path)) &&
        convert_mdl_path_to_obj(p, shield_path, out_buf, out_size)) return 1;
    int is_bomb = 0;
    const char* pmdl = get_player_mdl_path_ex(name, &is_bomb);
    if (pmdl) {
        if (convert_mdl_path_to_obj_ex(p, pmdl, out_buf, out_size, is_bomb)) return 1;
        if (convert_mdl_path_to_obj_ex(p, "models/player/terror/terror.mdl", out_buf, out_size, is_bomb)) return 1;
        if (convert_mdl_path_to_obj_ex(p, "models/player/urban/urban.mdl", out_buf, out_size, 0)) return 1;
        return 0;
    }
    if (cs_strcasecmp(name, "models/view_mg.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/v_m249.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/v_ak47.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/v_m4a1.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/weapon_mg.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/p_m249.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_m249.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/p_ak47.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_ak47.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/view_sg.obj") == 0 || cs_strcasecmp(name, "models/v_glock.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/v_glock18.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/v_usp.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/v_m3.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/v_ak47.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/weapon_sg.obj") == 0 || cs_strcasecmp(name, "models/p_glock.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/p_glock18.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_glock18.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/p_m3.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_m3.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/hostage.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/hostage.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/scientist.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/player/vip/vip.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/player/urban/urban.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/p_g3sg1.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/p_g3sg1.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_g3sg1.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/p_scout.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_scout.mdl", out_buf, out_size)) return 1;
    }
    if (cs_strcasecmp(name, "models/p_sg550.obj") == 0) {
        if (convert_mdl_path_to_obj(p, "models/p_sg550.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_sg550.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/p_scout.mdl", out_buf, out_size)) return 1;
        if (convert_mdl_path_to_obj(p, "models/w_scout.mdl", out_buf, out_size)) return 1;
    }
    if (cs_ends_with(name, ".obj")) {
        char mdl_path[512];
        size_t len = strlen(name);
        if (len >= 4 && len < sizeof(mdl_path)) {
            snprintf(mdl_path, sizeof(mdl_path), "%.*s.mdl", (int)(len - 4), name);
            if (convert_mdl_path_to_obj(p, mdl_path, out_buf, out_size)) return 1;
        }
    }
    return 0;
}

static int can_resolve_model(const Cs16Plugin* p, const char* name) {
    char shield_path[128];
    if (shield_view_source(name, shield_path, sizeof(shield_path)) &&
        find_obj_source(p, shield_path)) return 1;
    if (get_player_mdl_path(name)) {
        return 1;
    }
    if (cs_strcasecmp(name, "models/view_mg.obj") == 0) {
        return find_obj_source(p, "models/v_m249.mdl") != NULL ||
               find_obj_source(p, "models/v_ak47.mdl") != NULL ||
               find_obj_source(p, "models/v_m4a1.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/weapon_mg.obj") == 0) {
        return find_obj_source(p, "models/p_m249.mdl") != NULL ||
               find_obj_source(p, "models/w_m249.mdl") != NULL ||
               find_obj_source(p, "models/p_ak47.mdl") != NULL ||
               find_obj_source(p, "models/w_ak47.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/view_sg.obj") == 0 || cs_strcasecmp(name, "models/v_glock.obj") == 0) {
        return find_obj_source(p, "models/v_glock18.mdl") != NULL ||
               find_obj_source(p, "models/v_usp.mdl") != NULL ||
               find_obj_source(p, "models/v_m3.mdl") != NULL ||
               find_obj_source(p, "models/v_ak47.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/weapon_sg.obj") == 0 || cs_strcasecmp(name, "models/p_glock.obj") == 0) {
        return find_obj_source(p, "models/p_glock18.mdl") != NULL ||
               find_obj_source(p, "models/w_glock18.mdl") != NULL ||
               find_obj_source(p, "models/p_m3.mdl") != NULL ||
               find_obj_source(p, "models/w_m3.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/hostage.obj") == 0) {
        return find_obj_source(p, "models/hostage.mdl") != NULL ||
               find_obj_source(p, "models/scientist.mdl") != NULL ||
               find_obj_source(p, "models/player/vip/vip.mdl") != NULL ||
               find_obj_source(p, "models/player/urban/urban.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/p_g3sg1.obj") == 0) {
        return find_obj_source(p, "models/p_g3sg1.mdl") != NULL ||
               find_obj_source(p, "models/w_g3sg1.mdl") != NULL ||
               find_obj_source(p, "models/p_scout.mdl") != NULL ||
               find_obj_source(p, "models/w_scout.mdl") != NULL;
    }
    if (cs_strcasecmp(name, "models/p_sg550.obj") == 0) {
        return find_obj_source(p, "models/p_sg550.mdl") != NULL ||
               find_obj_source(p, "models/w_sg550.mdl") != NULL ||
               find_obj_source(p, "models/p_scout.mdl") != NULL ||
               find_obj_source(p, "models/w_scout.mdl") != NULL;
    }
    if (cs_ends_with(name, ".obj")) {
        char mdl_path[512];
        size_t len = strlen(name);
        if (len >= 4 && len < sizeof(mdl_path)) {
            snprintf(mdl_path, sizeof(mdl_path), "%.*s.mdl", (int)(len - 4), name);
            return find_obj_source(p, mdl_path) != NULL;
        }
    }
    return 0;
}

typedef struct {
    const char* vpath;
    const char* seq_label;
    int looped;
    int bone_filter;
} Cs16AnimMap;

static const Cs16AnimMap s_cs16_anims[] = {
    { "cs16/animations/idle.hxac",          "idle1",                1, 1 },
    { "cs16/animations/walk.hxac",          "walk",                 1, 1 },
    { "cs16/animations/run.hxac",           "run",                  1, 1 },
    { "cs16/animations/crouch_idle.hxac",   "crouch_idle",          1, 1 },
    { "cs16/animations/crouch_walk.hxac",   "crouchrun",            1, 1 },
    { "cs16/animations/jump.hxac",          "jump",                 0, 1 },
    { "cs16/animations/aim_rifle.hxac",     "ref_aim_ak47",         1, 2 },
    { "cs16/animations/shoot_rifle.hxac",   "ref_shoot_ak47",       0, 2 },
    { "cs16/animations/reload_rifle.hxac",  "ref_reload_ak47",      0, 2 },
    { "cs16/animations/aim_pistol.hxac",    "ref_aim_onehanded",    1, 2 },
    { "cs16/animations/shoot_pistol.hxac",  "ref_shoot_onehanded",  0, 2 },
    { "cs16/animations/reload_pistol.hxac", "ref_reload_onehanded", 0, 2 },
    { "cs16/animations/aim_knife.hxac",     "ref_aim_knife",        1, 2 },
    { "cs16/animations/shoot_knife.hxac",   "ref_shoot_knife",      0, 2 },
    { "cs16/animations/crouch_plant.hxac",  "crouch_plant",         1, 2 },
    { "cs16/animations/death.hxac",         "die_simple",           0, 0 }
};

static int parse_vm_anim_path(const char* name, char* mdl_path, size_t mdl_sz, char* action, size_t act_sz) {
    if (!name || strncmp(name, "models/v_", 9) != 0 || !cs_ends_with(name, ".hxac")) return 0;
    const char* last_dot = strrchr(name, '.');
    if (!last_dot) return 0;
    const char* prev_dot = NULL;
    for (const char* c = last_dot - 1; c > name; --c) {
        if (*c == '.') { prev_dot = c; break; }
    }
    if (!prev_dot) return 0;
    size_t stem_len = (size_t)(prev_dot - name);
    size_t act_len = (size_t)(last_dot - prev_dot - 1);
    if (stem_len + 5 >= mdl_sz || act_len >= act_sz) return 0;
    memcpy(mdl_path, name, stem_len);
    strcpy(mdl_path + stem_len, ".mdl");
    memcpy(action, prev_dot + 1, act_len);
    action[act_len] = '\0';
    return 1;
}

static const LooseEntry* find_vm_model_loose(const Cs16Plugin* p, const char* mdl_path) {
    char shield_path[128];
    if (shield_view_source(mdl_path, shield_path, sizeof(shield_path)))
        return find_model_loose(p, shield_path);
    const LooseEntry* le = find_model_loose(p, mdl_path);
    if (le) return le;
    if (cs_strcasecmp(mdl_path, "models/v_glock.mdl") == 0) return find_model_loose(p, "models/v_glock18.mdl");
    if (cs_strcasecmp(mdl_path, "models/view_sg.mdl") == 0) return find_model_loose(p, "models/v_glock18.mdl");
    if (cs_strcasecmp(mdl_path, "models/view_mg.mdl") == 0) return find_model_loose(p, "models/v_m249.mdl");
    return NULL;
}

static int can_resolve_animation(const Cs16Plugin* p, const char* name) {
    if (!name) return 0;
    if (strncmp(name, "cs16/animations/", 16) == 0) {
        const LooseEntry* le = find_model_loose(p, "models/player/terror/terror.mdl");
        if (!le) le = find_model_loose(p, "models/player/urban/urban.mdl");
        if (!le) return 0;
        for (size_t i = 0; i < sizeof(s_cs16_anims) / sizeof(s_cs16_anims[0]); ++i) {
            if (cs_strcasecmp(name, s_cs16_anims[i].vpath) == 0) return 1;
        }
        return 0;
    }
    char mdl_path[256];
    char action[64];
    if (parse_vm_anim_path(name, mdl_path, sizeof(mdl_path), action, sizeof(action))) {
        return find_vm_model_loose(p, mdl_path) != NULL;
    }
    return 0;
}

static int resolve_and_convert_animation(const Cs16Plugin* p, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    if (!name) return 0;
    if (strncmp(name, "cs16/animations/", 16) == 0) {
        const Cs16AnimMap* am = NULL;
        for (size_t i = 0; i < sizeof(s_cs16_anims) / sizeof(s_cs16_anims[0]); ++i) {
            if (cs_strcasecmp(name, s_cs16_anims[i].vpath) == 0) {
                am = &s_cs16_anims[i];
                break;
            }
        }
        if (!am) return 0;
        const LooseEntry* le = find_model_loose(p, "models/player/terror/terror.mdl");
        if (!le) le = find_model_loose(p, "models/player/urban/urban.mdl");
        if (!le) return 0;
        unsigned char* raw = NULL;
        unsigned int raw_sz = 0;
        if (!read_disk_file(le->disk_path, &raw, &raw_sz)) return 0;
        int ok = goldsrc_mdl_seq_to_hxac(raw, (size_t)raw_sz, am->seq_label, am->looped, am->bone_filter, out_buf, out_size);
        free(raw);
        return ok;
    }
    char mdl_path[256];
    char action[64];
    if (parse_vm_anim_path(name, mdl_path, sizeof(mdl_path), action, sizeof(action))) {
        const LooseEntry* le = find_vm_model_loose(p, mdl_path);
        if (!le) return 0;
        unsigned char* raw = NULL;
        unsigned int raw_sz = 0;
        if (!read_disk_file(le->disk_path, &raw, &raw_sz)) return 0;
        const char* suffix = "_silenced";
        const int silenced = cs_ends_with(action, suffix);
        if (silenced)
            action[strlen(action) - strlen(suffix)] = '\0';
        int ok;
        if (strncmp(mdl_path, "models/v_shield_", 16) == 0 &&
            strcmp(action, "altraise") == 0)
            ok = goldsrc_mdl_seq_to_hxac(raw, raw_sz,
                cs_ends_with(mdl_path, "_up.mdl") ? "shield_up" : "shield_down", 0, 0, out_buf, out_size);
        else if (strncmp(mdl_path, "models/v_shield_", 16) == 0 &&
                 cs_ends_with(mdl_path, "_up.mdl") && strcmp(action, "idle") == 0)
            ok = goldsrc_mdl_seq_to_hxac(raw, raw_sz, "shield_idle", 1, 0, out_buf, out_size);
        else
            ok = goldsrc_mdl_vm_seq_to_hxac(raw, (size_t)raw_sz, action, silenced, out_buf, out_size);
        free(raw);
        return ok;
    }
    return 0;
}

static int is_decal_key(const char* clean) {
    if (!clean) return 0;
    return strstr(clean, "site") != NULL || strstr(clean, "target") != NULL ||
           strstr(clean, "arrow") != NULL || strstr(clean, "logo") != NULL ||
           strstr(clean, "decal") != NULL || strstr(clean, "graffiti") != NULL ||
           strstr(clean, "blood") != NULL || strstr(clean, "scorch") != NULL;
}

static int build_cs16_mtr(const Cs16Plugin* p, unsigned char** out_buf, unsigned int* out_size) {
    size_t cap = 65536;
    size_t len = 0;
    char* buf = (char*)malloc(cap);
    if (!buf) return 0;
    len = (size_t)snprintf(buf, cap,
        "material particle/cs16_c4_led {\n  albedo_map sprites/ledglow.dds\n  blend additive\n  twoSided\n}\n");

    for (int w = 0; w < p->wad_count; ++w) {
        unsigned int wcount = goldsrc_wad_texture_count(p->wads[w]);
        for (unsigned int j = 0; j < wcount; ++j) {
            if (!goldsrc_miptex_is_masked(goldsrc_wad_texture_name(p->wads[w], j))) continue;
            char clean[64];
            goldsrc_miptex_key(goldsrc_wad_texture_name(p->wads[w], j), clean, sizeof(clean));
            if (!clean[0]) continue;
            int decal = is_decal_key(clean);
            char entry[384];
            int n = snprintf(entry, sizeof(entry),
                "material textures/%s {\n  albedo_map textures/%s.tga\n  alphaTest 0.5\n  twoSided\n%s}\n",
                clean, clean, decal ? "  polygonOffset\n" : "");
            if (n > 0) {
                if (len + (size_t)n + 1 > cap) {
                    cap *= 2;
                    char* nb = (char*)realloc(buf, cap);
                    if (!nb) { free(buf); return 0; }
                    buf = nb;
                }
                memcpy(buf + len, entry, (size_t)n + 1);
                len += (size_t)n;
            }
        }
    }

    for (int e = 0; e < p->embedded_tex_count; ++e) {
        if (!p->embedded_texs[e].is_masked) continue;
        const char* clean = p->embedded_texs[e].clean_name;
        int decal = is_decal_key(clean);
        char entry[384];
        int n = snprintf(entry, sizeof(entry),
            "material textures/%s {\n  albedo_map textures/%s.tga\n  alphaTest 0.5\n  twoSided\n%s}\n",
            clean, clean, decal ? "  polygonOffset\n" : "");
        if (n > 0) {
            if (len + (size_t)n + 1 > cap) {
                cap *= 2;
                char* nb = (char*)realloc(buf, cap);
                if (!nb) { free(buf); return 0; }
                buf = nb;
            }
            memcpy(buf + len, entry, (size_t)n + 1);
            len += (size_t)n;
        }
    }

    for (int m = 0; m < p->model_tex_count; ++m) {
        if (!p->model_texs[m].is_masked && p->model_texs[m].clean_name[0] != '_') continue;
        const char* clean = p->model_texs[m].clean_name;
        char entry[512];
        int n = snprintf(entry, sizeof(entry),
            "material textures/models/%s.tga {\n  albedo_map textures/models/%s.tga\n  alphaTest 0.5\n  twoSided\n}\n"
            "material textures/models/%s {\n  albedo_map textures/models/%s.tga\n  alphaTest 0.5\n  twoSided\n}\n",
            clean, clean, clean, clean);
        if (n > 0) {
            if (len + (size_t)n + 1 > cap) {
                cap *= 2;
                char* nb = (char*)realloc(buf, cap);
                if (!nb) { free(buf); return 0; }
                buf = nb;
            }
            memcpy(buf + len, entry, (size_t)n + 1);
            len += (size_t)n;
        }
    }

    if (len == 0) {
        int n = snprintf(buf, cap, "# CS 1.6 Materials\n");
        len = (n > 0) ? (size_t)n : 0;
    }

    *out_buf = (unsigned char*)buf;
    *out_size = (unsigned int)len;
    return 1;
}

static void sanitize_stem(const char* in, char* out, size_t cap) {
    const char* slash = strrchr(in, '/');
    const char* bslash = strrchr(in, '\\');
    const char* base = slash > bslash ? slash : bslash;
    base = base ? base + 1 : in;

    const char* dot = strrchr(base, '.');
    size_t stem_len = dot ? (size_t)(dot - base) : strlen(base);

    size_t j = 0;
    for (size_t i = 0; i < stem_len && j + 1 < cap; ++i) {
        unsigned char uc = (unsigned char)base[i];
        char c = (char)tolower(uc);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
        out[j++] = c;
    }
    out[j] = '\0';
}

static const char* get_player_texture_mdl(const char* name) {
    if (cs_ends_with(name, ".dds")) return NULL;
    char clean[64];
    sanitize_stem(name, clean, sizeof(clean));
    return get_player_mdl_path(clean);
}

static int extract_model_texture(const Cs16Plugin* p, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    if (cs_ends_with(name, ".dds")) return 0;

    const char* pmdl = get_player_texture_mdl(name);
    if (pmdl) {
        const LooseEntry* le = find_model_loose(p, pmdl);
        if (!le) le = find_model_loose(p, "models/player/urban/urban.mdl");
        if (!le) le = find_model_loose(p, "models/player/terror/terror.mdl");
        if (le) {
            unsigned char* raw = NULL;
            unsigned int raw_sz = 0;
            if (read_disk_file(le->disk_path, &raw, &raw_sz)) {
                int ok = goldsrc_mdl_extract_texture(raw, (size_t)raw_sz, 0, out_buf, out_size, NULL, 0);
                free(raw);
                if (ok) return 1;
            }
        }
        return 0;
    }

    char clean[64];
    sanitize_stem(name, clean, sizeof(clean));
    if (!clean[0]) return 0;

    for (int i = 0; i < p->model_tex_count; ++i) {
        if (strcmp(p->model_texs[i].clean_name, clean) == 0) {
            unsigned char* raw = NULL;
            unsigned int raw_sz = 0;
            if (read_disk_file(p->model_texs[i].mdl_disk_path, &raw, &raw_sz)) {
                int ok = goldsrc_mdl_extract_texture(raw, (size_t)raw_sz, p->model_texs[i].tex_index, out_buf, out_size, NULL, 0);
                free(raw);
                if (ok) return 1;
            }
        }
    }
    return 0;
}

static int can_extract_model_texture(const Cs16Plugin* p, const char* name) {
    if (cs_ends_with(name, ".dds")) return 0;

    const char* pmdl = get_player_texture_mdl(name);
    if (pmdl) {
        return find_model_loose(p, pmdl) != NULL ||
               find_model_loose(p, "models/player/urban/urban.mdl") != NULL ||
               find_model_loose(p, "models/player/terror/terror.mdl") != NULL;
    }

    char clean[64];
    sanitize_stem(name, clean, sizeof(clean));
    if (!clean[0]) return 0;

    for (int i = 0; i < p->model_tex_count; ++i) {
        if (strcmp(p->model_texs[i].clean_name, clean) == 0) return 1;
    }
    return 0;
}

static const LooseEntry* find_sprite_frame(const Cs16Plugin* p, const char* name,
                                           int* frame) {
    if (cs_strcasecmp(name, "sprites/ledglow.dds") == 0) {
        *frame = 0;
        return find_loose(p, "sprites/ledglow.spr");
    }
    char stem[16];
    int consumed = 0;
    if (sscanf(name, "sprites/%15[a-z]_%2d.dds%n", stem, frame, &consumed) != 2 ||
        !consumed || name[consumed] ||
        *frame < 0 || *frame >= 30)
        return NULL;
    if (strcmp(stem, "eexplo") && strcmp(stem, "fexplo") && strcmp(stem, "steam"))
        return NULL;
    if (strcmp(stem, "steam") == 0)
        return find_loose(p, "sprites/steam1.spr");
    char source[32];
    snprintf(source, sizeof(source), "sprites/%s.spr", stem);
    return find_loose(p, source);
}

static const LooseEntry* find_lightmap_bsp(const Cs16Plugin* p, const char* name, int* page) {
    if (strncmp(name, "maps/", 5) != 0 || !cs_ends_with(name, ".tga")) return NULL;
    const char* marker = strstr(name, ".lm");
    int suffix = 0;
    if (!marker || sscanf(marker, ".lm%2d.tga%n", page, &suffix) != 1 ||
        !suffix || marker[suffix] || *page < 0 || *page >= 32)
        return NULL;
    char bsp[512];
    if ((size_t)(marker - name) + sizeof(".bsp") > sizeof(bsp)) return NULL;
    snprintf(bsp, sizeof(bsp), "%.*s.bsp", (int)(marker-name), name);
    return find_loose(p, bsp);
}

/* Resolve the installed game's HUD atlas at runtime. Only the requested
 * rectangle is returned, using the existing uncompressed SPR decoder. */
static int hud_icon(const Cs16Plugin* p, const char* name, unsigned char** out, unsigned* size) {
    char key[48];
    int used = 0;
    if (sscanf(name, "sprites/hud/%47[a-z0-9_].dds%n", key, &used) != 1 || name[used]) return 0;
    const char* wanted = key;
    if (!strcmp(key,"d_glock")) wanted="d_glock18";
    if (!strcmp(key,"d_elites")) wanted="d_elite";
    if (!strcmp(key,"d_mp5")) wanted="d_mp5navy";
    if (!strcmp(key,"d_hegrenade")) wanted="d_grenade";
    if (!strcmp(key,"d_c4")) wanted="c4";
    if (!strcmp(key,"inv_c4")) wanted="c4";
    char manifest_path[96] = "sprites/hud.txt";
    if ((!strncmp(key, "inv_", 4) || !strncmp(key, "sel_", 4)) && strcmp(key, "inv_c4")) {
        const char* weapon = key + 4;
        if (!strcmp(weapon, "glock")) weapon = "glock18";
        if (!strcmp(weapon, "elites")) weapon = "elite";
        if (!strcmp(weapon, "mp5")) weapon = "mp5navy";
        snprintf(manifest_path, sizeof(manifest_path), "sprites/weapon_%s.txt", weapon);
        wanted = key[0] == 's' ? "weapon_s" : "weapon";
    }
    const LooseEntry* manifest = find_loose(p,manifest_path);
    FILE* f = manifest ? fopen(manifest->disk_path,"r") : NULL;
    if (!f) return 0;
    char line[512], tag[64], atlas[64];
    unsigned res,x,y,w,h;
    const LooseEntry* entry = NULL;
    while (fgets(line,sizeof(line),f)) {
        if (sscanf(line,"%63s %u %63[a-zA-Z0-9_] %u %u %u %u",tag,&res,atlas,&x,&y,&w,&h)!=7 ||
            res!=640 || strcmp(tag,wanted)) continue;
        char path[96];
        snprintf(path,sizeof(path),"sprites/%s.spr",atlas);
        entry=find_loose(p,path);
        break;
    }
    fclose(f);
    if (!entry || !w || !h) return 0;
    if (!out) return 1;
    unsigned char *raw=NULL, *dds=NULL;
    unsigned bytes=0, len=0;
    if (!read_disk_file(entry->disk_path,&raw,&bytes)) return 0;
    int ok=goldsrc_spr_to_dds(raw,bytes,0,&dds,&len);
    free(raw);
    if (!ok || len<128) { free(dds); return 0; }
    unsigned aw,ah;
    memcpy(&ah,dds+12,4);
    memcpy(&aw,dds+16,4);
    if (w>aw || h>ah || x>aw-w || y>ah-h || (size_t)aw*ah>(len-128)/4) {
        free(dds);
        return 0;
    }
    /* Weapon atlas cells include the full selection column. Remove the
     * transparent padding so small items remain legible in a single row. */
    if (!strncmp(key,"inv_",4) || !strncmp(key,"sel_",4)) {
        unsigned left=w, top=h, right=0, bottom=0;
        for (unsigned row=0; row<h; ++row) {
            for (unsigned col=0; col<w; ++col) {
                if (dds[128+((y+row)*aw+x+col)*4+3] < 8) continue;
                if (col<left) left=col;
                if (row<top) top=row;
                if (col>right) right=col;
                if (row>bottom) bottom=row;
            }
        }
        if (left<=right && top<=bottom) {
            x+=left; y+=top;
            w=right-left+1; h=bottom-top+1;
        }
    }
    unsigned pitch=w*4;
    for (unsigned i=0;i<h;++i)
        memmove(dds+128+i*pitch,dds+128+((y+i)*aw+x)*4,pitch);
    /* The original HUD uses additive monochrome masks. The SPR decoder
     * already put the mask intensity in alpha. Tint HUD icons to CS 1.6 colors. */
    const int green_icon = !strcmp(key,"buyzone") || !strcmp(key,"c4") || !strcmp(key,"defuser");
    const int amber_icon = !strncmp(key,"inv_",4) || !strncmp(key,"sel_",4) ||
        !strncmp(key,"d_",2) ||
        !strcmp(key,"cross") || !strcmp(key,"stopwatch") || !strcmp(key,"dollar") ||
        !strncmp(key,"suit",4) || !strncmp(key,"flash_",6);
    if (green_icon || amber_icon) {
        for (unsigned i=0; i<w*h; ++i) {
            unsigned char* pixel=dds+128+4*i;
            if (green_icon) {
                pixel[0]=64;
                pixel[1]=255;
                pixel[2]=64;
            } else {
                pixel[0]=32;
                pixel[1]=key[0]=='s' && key[1]=='e' ? 226 : 184;
                pixel[2]=255;
            }
        }
    }
    memcpy(dds+12,&h,4);
    memcpy(dds+16,&w,4);
    memcpy(dds+20,&pitch,4);
    *out=dds;
    *size=128+pitch*h;
    return 1;
}

static int cs16_contains(hxAssetPlugin* self, const char* name) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    if (!name || !name[0]) return 0;
    if (!strcmp(name, "cs16/hd_available")) return p->hd_available;
    if (!strncmp(name,"sprites/hud/",12)) return hud_icon(p,name,NULL,NULL);

    if (cs_strcasecmp(name, "cod/arsenal.txt") == 0) return 0;
    if (strncmp(name, "cod/animations/", 15) == 0) return 0;

    if (cs_strcasecmp(name, menu_backdrop_path) == 0) return p->layer_count > 0;
    if (cs_strcasecmp(name, "materials/cs16.mtr") == 0) return 1;
    int frame;
    if (find_sprite_frame(p, name, &frame)) return 1;
    if (find_lightmap_bsp(p, name, &frame)) return 1;
    if (can_resolve_animation(p, name)) return 1;
    if (find_loose(p, name) != NULL) return 1;
    if (can_resolve_model(p, name)) return 1;
    if (can_extract_model_texture(p, name)) return 1;

    char bsp_path[512];
    if (bsp_path_for_hxmap(name, bsp_path, sizeof(bsp_path))) {
        return find_loose(p, bsp_path) != NULL;
    }

    char tex_name[64];
    if (tex_name_for_tga(name, tex_name, sizeof(tex_name))) {
        for (int i = p->wad_count - 1; i >= 0; --i) {
            if (goldsrc_wad_has_texture(p->wads[i], tex_name)) return 1;
        }
        for (int i = 0; i < p->embedded_tex_count; ++i) {
            if (strcmp(p->embedded_texs[i].clean_name, tex_name) == 0) {
                return 1;
            }
        }
    }
    return 0;
}

static int cs16_read(hxAssetPlugin* self, const char* name, unsigned char** out_buf, unsigned int* out_size) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    if (!name || !out_buf || !out_size) return 0;
    if (!strcmp(name, "cs16/hd_available")) {
        if (!p->hd_available) return 0;
        unsigned char* b = (unsigned char*)malloc(2);
        if (!b) return 0;
        b[0] = '1'; b[1] = '\0';
        *out_buf = b;
        *out_size = 1;
        return 1;
    }
    if (!strncmp(name,"sprites/hud/",12)) return hud_icon(p,name,out_buf,out_size);

    if (cs_strcasecmp(name, "cod/arsenal.txt") == 0) return 0;
    if (strncmp(name, "cod/animations/", 15) == 0) return 0;

    if (cs_strcasecmp(name, "materials/cs16.mtr") == 0) {
        return build_cs16_mtr(p, out_buf, out_size);
    }

    if (cs_strcasecmp(name, menu_backdrop_path) == 0) return read_menu_backdrop(p, out_buf, out_size);

    int frame;
    const LooseEntry* lightmap_bsp = find_lightmap_bsp(p, name, &frame);
    if (lightmap_bsp) {
        unsigned char* raw = NULL;
        unsigned int size = 0;
        if (!read_disk_file(lightmap_bsp->disk_path, &raw, &size)) return 0;
        const int ok = goldsrc_bsp_lightmap_page(raw, size, frame, out_buf, out_size);
        free(raw);
        return ok;
    }
    const LooseEntry* sprite = find_sprite_frame(p, name, &frame);
    if (sprite) {
        unsigned char* raw = NULL;
        unsigned int size = 0;
        if (!read_disk_file(sprite->disk_path, &raw, &size)) return 0;
        int ok = goldsrc_spr_to_dds(raw, size, frame, out_buf, out_size);
        free(raw);
        return ok;
    }

    if (resolve_and_convert_animation(p, name, out_buf, out_size)) {
        return 1;
    }

    const LooseEntry* le = find_loose(p, name);
    if (le) {
        return read_disk_file(le->disk_path, out_buf, out_size);
    }

    if (resolve_and_convert_model(p, name, out_buf, out_size)) {
        return 1;
    }

    if (extract_model_texture(p, name, out_buf, out_size)) {
        return 1;
    }

    char bsp_path[512];
    if (bsp_path_for_hxmap(name, bsp_path, sizeof(bsp_path))) {
        const LooseEntry* bsp = find_loose(p, bsp_path);
        if (!bsp) return 0;
        char cdir[512];
        unsigned int src_crc = 0;
        int has_cache = 0;
        {
            const char* env = getenv("HXFS_CACHE_DIR");
            const char* picked = g_cs16_cache_dir[0] ? g_cs16_cache_dir : (env && env[0] ? env : NULL);
            if (picked && hxfs_cache_file_fingerprint(bsp->disk_path, &src_crc)) {
                snprintf(cdir, sizeof(cdir), "%s", picked);
                has_cache = 1;
                if (hxfs_cache_load(cdir, name, 0xC5160001u, src_crc, out_buf, out_size)) {
                    return 1;
                }
            }
        }
        unsigned char* raw = NULL;
        unsigned int raw_sz = 0;
        if (!read_disk_file(bsp->disk_path, &raw, &raw_sz)) return 0;
        static const char* const spawn_classes[] = {
            "info_player_deathmatch", "info_player_start"
        };
        const GoldSrcBspRules rules = {NULL, 0, spawn_classes, 2, 0};
        int ok = goldsrc_bsp_to_hxmap(raw, raw_sz, bsp_path, &rules, out_buf, out_size);
        free(raw);
        if (ok && has_cache) {
            hxfs_cache_store(cdir, name, 0xC5160001u, src_crc, *out_buf, *out_size);
        }
        return ok;
    }

    char tex_name[64];
    if (tex_name_for_tga(name, tex_name, sizeof(tex_name))) {
        for (int i = p->wad_count - 1; i >= 0; --i) {
            if (goldsrc_wad_read_texture(p->wads[i], tex_name, out_buf, out_size)) return 1;
        }
        for (int i = 0; i < p->embedded_tex_count; ++i) {
            if (strcmp(p->embedded_texs[i].clean_name, tex_name) == 0) {
                unsigned char* bsp_raw = NULL;
                unsigned int bsp_sz = 0;
                if (read_disk_file(p->embedded_texs[i].bsp_disk_path, &bsp_raw, &bsp_sz)) {
                    int ok = goldsrc_bsp_extract_embedded_texture(bsp_raw, (size_t)bsp_sz, tex_name, out_buf, out_size);
                    free(bsp_raw);
                    if (ok) return 1;
                }
            }
        }
    }
    return 0;
}

static void cs16_free_buf(hxAssetPlugin* self, unsigned char* buf) {
    (void)self;
    free(buf);
}

static void cs16_list(hxAssetPlugin* self, char*** names, unsigned int* count) {
    Cs16Plugin* p = (Cs16Plugin*)self;
    if (!names || !count) return;
    unsigned int cap = (unsigned int)(p->file_count * 2 + p->embedded_tex_count + p->model_tex_count + 128);
    char** out = (char**)malloc(cap * sizeof(char*));
    unsigned int n = 0;
    if (!out) { *names = NULL; *count = 0; return; }

    for (int i = 0; i < p->file_count; ++i) {
        if (is_discarded(p, p->files[i].vpath, p->files[i].layer_name)) continue;
        if (n + 3 > cap) {
            cap *= 2;
            out = (char**)realloc(out, cap * sizeof(char*));
        }
        out[n++] = cs_strdup(p->files[i].vpath);
        if (cs_ends_with(p->files[i].vpath, ".bsp")) {
            char hx[512];
            size_t l = strlen(p->files[i].vpath);
            snprintf(hx, sizeof(hx), "%.*s.hxmap", (int)(l - 4), p->files[i].vpath);
            if (!is_discarded(p, hx, p->files[i].layer_name)) {
                out[n++] = cs_strdup(hx);
            }
        } else if (p->files[i].has_obj) {
            char mobj[512];
            size_t l = strlen(p->files[i].vpath);
            snprintf(mobj, sizeof(mobj), "%.*s.obj", (int)(l - 4), p->files[i].vpath);
            if (!is_discarded(p, mobj, p->files[i].layer_name)) {
                out[n++] = cs_strdup(mobj);
            }
        }
    }

    const char* virtual_assets[] = {
        "materials/cs16.mtr",
        "models/player.obj",
        "models/player_t1.obj",
        "models/player_t2.obj",
        "models/player_t3.obj",
        "models/player_t4.obj",
        "models/player_ct.obj",
        "models/player_ct1.obj",
        "models/player_ct2.obj",
        "models/player_ct3.obj",
        "models/player_ct4.obj",
        "models/player_vip.obj",
        "models/hostage.obj",
        "models/v_glock.obj",
        "models/p_glock.obj",
        "models/view_mg.obj",
        "models/weapon_mg.obj",
        "models/view_sg.obj",
        "models/weapon_sg.obj",
        "cs16/animations/idle.hxac",
        "cs16/animations/walk.hxac",
        "cs16/animations/run.hxac",
        "cs16/animations/crouch_idle.hxac",
        "cs16/animations/crouch_walk.hxac",
        "cs16/animations/jump.hxac",
        "cs16/animations/aim_rifle.hxac",
        "cs16/animations/shoot_rifle.hxac",
        "cs16/animations/reload_rifle.hxac",
        "cs16/animations/aim_pistol.hxac",
        "cs16/animations/shoot_pistol.hxac",
        "cs16/animations/reload_pistol.hxac",
        "cs16/animations/aim_knife.hxac",
        "cs16/animations/shoot_knife.hxac",
        "cs16/animations/crouch_plant.hxac",
        "cs16/animations/death.hxac",
        "textures/models/player.tga",
        "textures/models/player_t1.tga",
        "textures/models/player_t2.tga",
        "textures/models/player_t3.tga",
        "textures/models/player_t4.tga",
        "textures/models/player_ct.tga",
        "textures/models/player_ct1.tga",
        "textures/models/player_ct2.tga",
        "textures/models/player_ct3.tga",
        "textures/models/player_ct4.tga",
        "textures/models/player_vip.tga"
    };
    for (size_t vi = 0; vi < sizeof(virtual_assets) / sizeof(virtual_assets[0]); ++vi) {
        if (n + 1 > cap) {
            cap *= 2;
            out = (char**)realloc(out, cap * sizeof(char*));
        }
        out[n++] = cs_strdup(virtual_assets[vi]);
    }

    for (int w = 0; w < p->wad_count; ++w) {
        unsigned int wcount = goldsrc_wad_texture_count(p->wads[w]);
        for (unsigned int j = 0; j < wcount; ++j) {
            if (n + 2 > cap) {
                cap *= 2;
                out = (char**)realloc(out, cap * sizeof(char*));
            }
            char clean[64];
            goldsrc_miptex_key(goldsrc_wad_texture_name(p->wads[w], j), clean, sizeof(clean));
            char tpath[96];
            snprintf(tpath, sizeof(tpath), "textures/%s.tga", clean);
            out[n++] = cs_strdup(tpath);
        }
    }

    for (int e = 0; e < p->embedded_tex_count; ++e) {
        if (n + 1 > cap) {
            cap *= 2;
            out = (char**)realloc(out, cap * sizeof(char*));
        }
        char tpath[96];
        snprintf(tpath, sizeof(tpath), "textures/%s.tga", p->embedded_texs[e].clean_name);
        out[n++] = cs_strdup(tpath);
    }

    for (int m = 0; m < p->model_tex_count; ++m) {
        if (n + 1 > cap) {
            cap *= 2;
            out = (char**)realloc(out, cap * sizeof(char*));
        }
        char tpath[96];
        snprintf(tpath, sizeof(tpath), "textures/%s.tga", p->model_texs[m].clean_name);
        out[n++] = cs_strdup(tpath);
    }

    *names = out;
    *count = n;
}

static void cs16_free_list(hxAssetPlugin* self, char** names, unsigned int count) {
    (void)self;
    if (!names) return;
    for (unsigned int i = 0; i < count; ++i) free(names[i]);
    free(names);
}

static void cs16_set_cache_dir(hxAssetPlugin* self, const char* dir) {
    (void)self;
    if (dir && dir[0]) {
        snprintf(g_cs16_cache_dir, sizeof(g_cs16_cache_dir), "%s", dir);
    } else {
        g_cs16_cache_dir[0] = '\0';
    }
}

static void cs16_destroy(hxAssetPlugin* self) {
    cs16_close(self);
    free(self);
}

CS16_EXPORT hxAssetPlugin* helix_asset_plugin_create(void) {
    Cs16Plugin* p = (Cs16Plugin*)calloc(1, sizeof(Cs16Plugin));
    if (!p) return NULL;
    p->base.api_version = HELIX_ASSET_PLUGIN_API_CACHE;
    p->base.format_name = "cs16";
    p->base.open = cs16_open;
    p->base.contains = cs16_contains;
    p->base.read = cs16_read;
    p->base.free_buf = cs16_free_buf;
    p->base.list = cs16_list;
    p->base.free_list = cs16_free_list;
    p->base.close = cs16_close;
    p->base.destroy = cs16_destroy;
    p->base.open_many = cs16_open_many;
    p->base.open_dir = cs16_open_dir;
    p->base.set_layers = cs16_set_layers;
    p->base.set_discard = cs16_set_discard;
    p->base.set_cache_dir = cs16_set_cache_dir;
    return &p->base;
}
