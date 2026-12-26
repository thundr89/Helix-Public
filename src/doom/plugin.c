#include "helix/fs/iasset_plugin.h"
#include "helix/game/ihost_facade.h"
#include "../common/hxfs_cache.h"
#include "doom_wad.h"
#include "doom_map.h"
#include "doom_tex.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define DOOM_EXPORT __declspec(dllexport)
#else
#define DOOM_EXPORT __attribute__((visibility("default")))
#endif

typedef struct {
    hxAssetPlugin base;
    DoomWad* doom1;
    DoomWad* doom2;
    unsigned int doom1_fp;
    unsigned int doom2_fp;
} DoomPlugin;

static char g_doom_cache_dir[512] = "";

static void dm_set_cache_dir(hxAssetPlugin* self, const char* dir) {
    (void)self;
    if (dir && dir[0]) snprintf(g_doom_cache_dir, sizeof(g_doom_cache_dir), "%s", dir);
    else g_doom_cache_dir[0] = '\0';
}

static const char* dm_cache_dir(void) {
    if (g_doom_cache_dir[0]) return g_doom_cache_dir;
    const char* env = getenv("HXFS_CACHE_DIR");
    return (env && env[0]) ? env : NULL;
}

static int dm_strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

static char* dm_strdup(const char* s) {
    size_t n = strlen(s) + 1;
    char* p = (char*)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

static int parse_map_vpath(const char* name, char* out_lump, size_t cap, int* is_doom2) {
    if (!name || strncmp(name, "maps/", 5) != 0) return 0;
    const char* base = name + 5;
    size_t len = strlen(base);
    if (len < 7 || dm_strcasecmp(base + len - 6, ".hxmap") != 0) return 0;
    size_t nlen = len - 6;
    if (nlen == 0 || nlen >= cap) return 0;
    for (size_t i = 0; i < nlen; ++i) {
        out_lump[i] = (char)toupper((unsigned char)base[i]);
    }
    out_lump[nlen] = '\0';

    if (out_lump[0] == 'E' && isdigit((unsigned char)out_lump[1]) &&
        out_lump[2] == 'M' && isdigit((unsigned char)out_lump[3]) && nlen == 4) {
        *is_doom2 = 0;
        return 1;
    }
    if (strncmp(out_lump, "MAP", 3) == 0 && isdigit((unsigned char)out_lump[3]) &&
        isdigit((unsigned char)out_lump[4]) && nlen == 5) {
        *is_doom2 = 1;
        return 1;
    }
    return 0;
}

static void dm_close(hxAssetPlugin* self) {
    DoomPlugin* p = (DoomPlugin*)self;
    doom_wad_close(p->doom1); p->doom1 = NULL;
    doom_wad_close(p->doom2); p->doom2 = NULL;
}

static int dm_open_dir(hxAssetPlugin* self, const char* dir_path) {
    DoomPlugin* p = (DoomPlugin*)self;
    dm_close(self);
    if (!dir_path || !dir_path[0]) return 0;

    char path[1024];
    p->doom1_fp = 0;
    p->doom2_fp = 0;
    snprintf(path, sizeof(path), "%s/doom.wad", dir_path);
    p->doom1 = doom_wad_open(path);
    if (p->doom1) hxfs_cache_file_fingerprint(path, &p->doom1_fp);
    snprintf(path, sizeof(path), "%s/doom2.wad", dir_path);
    p->doom2 = doom_wad_open(path);
    if (p->doom2) hxfs_cache_file_fingerprint(path, &p->doom2_fp);

    if (!p->doom1) {
        snprintf(path, sizeof(path), "%s/DOOM.WAD", dir_path);
        p->doom1 = doom_wad_open(path);
        if (p->doom1) hxfs_cache_file_fingerprint(path, &p->doom1_fp);
    }
    if (!p->doom2) {
        snprintf(path, sizeof(path), "%s/DOOM2.WAD", dir_path);
        p->doom2 = doom_wad_open(path);
        if (p->doom2) hxfs_cache_file_fingerprint(path, &p->doom2_fp);
    }
    if (!p->doom2) {
        snprintf(path, sizeof(path), "%s/doom2/DOOM2.WAD", dir_path);
        p->doom2 = doom_wad_open(path);
        if (p->doom2) hxfs_cache_file_fingerprint(path, &p->doom2_fp);
    }
    return (p->doom1 || p->doom2) ? 1 : 0;
}

static int dm_open(hxAssetPlugin* self, const char* path) {
    return dm_open_dir(self, path);
}

static int dm_open_many(hxAssetPlugin* self, const char** paths, int count) {
    if (!paths || count <= 0) return 0;
    return dm_open_dir(self, paths[count - 1]);
}

static int dm_ends_with(const char* s, const char* suffix) {
    size_t sl = strlen(s);
    size_t su = strlen(suffix);
    if (sl < su) return 0;
    return dm_strcasecmp(s + sl - su, suffix) == 0;
}

static int tex_name_for_tga(const char* name, char* out, size_t cap) {
    if (strncmp(name, "textures/", 9) != 0 && strncmp(name, "TEXTURES/", 9) != 0) return 0;
    const char* base = name + 9;
    size_t len = strlen(base);
    if (len == 0) return 0;
    if (dm_ends_with(base, ".tga")) len -= 4;
    else if (strchr(base, '.') != NULL) return 0;
    if (len == 0 || len >= cap) return 0;
    memcpy(out, base, len);
    out[len] = '\0';
    return 1;
}

static int dm_contains(hxAssetPlugin* self, const char* name) {
    DoomPlugin* p = (DoomPlugin*)self;
    if (!name || !name[0]) return 0;

    char lump[16];
    int is_d2 = 0;
    if (parse_map_vpath(name, lump, sizeof(lump), &is_d2)) {
        DoomWad* w = is_d2 ? p->doom2 : p->doom1;
        return (w && doom_wad_find_lump(w, lump, 0) >= 0) ? 1 : 0;
    }

    char tex_name[64];
    if (tex_name_for_tga(name, tex_name, sizeof(tex_name))) {
        return doom_tex_exists(p->doom1, p->doom2, tex_name);
    }
    return 0;
}

static int dm_read(hxAssetPlugin* self, const char* name,
                   unsigned char** out_buf, unsigned int* out_size) {
    DoomPlugin* p = (DoomPlugin*)self;
    if (!name || !out_buf || !out_size) return 0;

    const char* cdir = dm_cache_dir();
    char lump[16];
    int is_d2 = 0;
    if (parse_map_vpath(name, lump, sizeof(lump), &is_d2)) {
        DoomWad* w = is_d2 ? p->doom2 : p->doom1;
        unsigned int fp = is_d2 ? p->doom2_fp : p->doom1_fp;
        if (!w) return 0;
        if (cdir && fp && hxfs_cache_load(cdir, name, 0xD00A0001u, fp, out_buf, out_size)) {
            return 1;
        }
        int ok = doom_map_to_hxmap(w, lump, out_buf, out_size);
        if (ok && cdir && fp) {
            hxfs_cache_store(cdir, name, 0xD00A0001u, fp, *out_buf, *out_size);
        }
        return ok;
    }

    char tex_name[64];
    if (tex_name_for_tga(name, tex_name, sizeof(tex_name))) {
        unsigned int fp = p->doom1_fp ^ (p->doom2_fp * 2654435761u);
        if (cdir && fp && hxfs_cache_load(cdir, name, 0xD00A0001u, fp, out_buf, out_size)) {
            return 1;
        }
        int ok = doom_tex_extract(p->doom1, p->doom2, tex_name, out_buf, out_size);
        if (ok && cdir && fp) {
            hxfs_cache_store(cdir, name, 0xD00A0001u, fp, *out_buf, *out_size);
        }
        return ok;
    }
    return 0;
}

static void dm_free_buf(hxAssetPlugin* self, unsigned char* buf) {
    (void)self;
    free(buf);
}

static void dm_list(hxAssetPlugin* self, char*** names, unsigned int* count) {
    DoomPlugin* p = (DoomPlugin*)self;
    if (!names || !count) return;
    char** out = (char**)malloc(128 * sizeof(char*));
    unsigned int n = 0;
    if (!out) { *names = NULL; *count = 0; return; }

    if (p->doom1) {
        for (int e = 1; e <= 4; ++e) {
            for (int m = 1; m <= 9; ++m) {
                char lump[16], vpath[32];
                snprintf(lump, sizeof(lump), "E%dM%d", e, m);
                if (doom_wad_find_lump(p->doom1, lump, 0) >= 0) {
                    snprintf(vpath, sizeof(vpath), "maps/e%dm%d.hxmap", e, m);
                    out[n++] = dm_strdup(vpath);
                }
            }
        }
    }
    if (p->doom2) {
        for (int m = 1; m <= 32; ++m) {
            char lump[16], vpath[32];
            snprintf(lump, sizeof(lump), "MAP%02d", m);
            if (doom_wad_find_lump(p->doom2, lump, 0) >= 0) {
                snprintf(vpath, sizeof(vpath), "maps/map%02d.hxmap", m);
                out[n++] = dm_strdup(vpath);
            }
        }
    }
    *names = out;
    *count = n;
}

static void dm_free_list(hxAssetPlugin* self, char** names, unsigned int count) {
    (void)self;
    if (!names) return;
    for (unsigned int i = 0; i < count; ++i) free(names[i]);
    free(names);
}

static void dm_destroy(hxAssetPlugin* self) {
    dm_close(self);
    free(self);
}

DOOM_EXPORT hxAssetPlugin* helix_asset_plugin_create(void) {
    DoomPlugin* p = (DoomPlugin*)calloc(1, sizeof(DoomPlugin));
    if (!p) return NULL;
    p->base.api_version = HELIX_ASSET_PLUGIN_API_CACHE;
    p->base.format_name = "doom";
    p->base.open = dm_open;
    p->base.contains = dm_contains;
    p->base.read = dm_read;
    p->base.free_buf = dm_free_buf;
    p->base.list = dm_list;
    p->base.free_list = dm_free_list;
    p->base.close = dm_close;
    p->base.destroy = dm_destroy;
    p->base.open_many = dm_open_many;
    p->base.open_dir = dm_open_dir;
    p->base.set_cache_dir = dm_set_cache_dir;
    return &p->base;
}

static int HELIX_HOST_CALL dm_vfs_create(void* userdata, void** instance) {
    (void)userdata;
    *instance = helix_asset_plugin_create();
    return *instance != NULL;
}

static void HELIX_HOST_CALL dm_vfs_destroy(void* userdata, void* instance) {
    (void)userdata;
    dm_destroy(instance);
}

static int HELIX_HOST_CALL dm_vfs_open(void* instance, const char* path) {
    return dm_open_dir(instance, path);
}

static void HELIX_HOST_CALL dm_vfs_close(void* instance) {
    dm_close(instance);
}

static int HELIX_HOST_CALL dm_vfs_read(void* instance, const char* path,
                                     unsigned char** bytes, uint32_t* size) {
    unsigned int length = 0;
    if (!dm_contains(instance, path)) return 0;
    if (!dm_read(instance, path, bytes, &length)) return -1;
    *size = length;
    return 1;
}

static void HELIX_HOST_CALL dm_vfs_free(void* instance, unsigned char* bytes) {
    dm_free_buf(instance, bytes);
}

static int HELIX_HOST_CALL dm_vfs_enumerate(void* instance, hxVfsEmitFn emit, void* context) {
    char** names = NULL;
    unsigned int count = 0;
    dm_list(instance, &names, &count);
    if (!names) return 0;
    int ok = 1;
    for (unsigned int i = 0; i < count; ++i) {
        if (!names[i] || !emit(context, names[i])) {
            ok = 0;
            break;
        }
    }
    dm_free_list(instance, names, count);
    return ok;
}

static int dm_pack_setup(const hxHostFacade* host) {
    static const char type[] = "doom.install";
    static const hxTypeProvider provider = {
        HELIX_TYPE_PROVIDER_VERSION, sizeof(hxTypeProvider), NULL,
        dm_vfs_create, dm_vfs_destroy
    };
    static const hxVfsOps ops = {
        HELIX_VFS_OPS_VERSION, sizeof(hxVfsOps), dm_vfs_open, dm_vfs_close,
        dm_vfs_read, dm_vfs_free, dm_vfs_enumerate
    };
    if (!host || host->version != HELIX_HOST_FACADE_VERSION ||
        host->struct_size < offsetof(hxHostFacade, vfs) + sizeof(host->vfs)) return 0;
    const hxVfsService* vfs = host->vfs;
    if (!vfs || vfs->version != HELIX_VFS_SERVICE_VERSION ||
        vfs->struct_size < offsetof(hxVfsService, mount) + sizeof(vfs->mount) ||
        !vfs->mount || !vfs->register_provider) return 0;
    if (vfs->struct_size >= offsetof(hxVfsService, cache_dir) + sizeof(vfs->cache_dir) &&
        vfs->cache_dir && vfs->cache_dir[0]) {
        snprintf(g_doom_cache_dir, sizeof(g_doom_cache_dir), "%s", vfs->cache_dir);
    }
    const char* root = getenv("HELIX_DOOM_ROOT");
    if (!root || !*root) root = ".";
    /* A listen server enters both roles and shares a single WAD mount. */
    if (vfs->mount(vfs->context, type, root)) return 1;
    return vfs->register_provider(vfs->context, type, &provider, &ops) &&
           vfs->mount(vfs->context, type, root) != 0;
}

DOOM_EXPORT int HELIX_HOST_CALL helix_game_server(const hxHostFacade* host) {
    return dm_pack_setup(host);
}

DOOM_EXPORT int HELIX_HOST_CALL helix_game_client(const hxHostFacade* host) {
    return dm_pack_setup(host);
}
