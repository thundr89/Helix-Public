#include "helix/game/ihost_facade.h"
#include "common/hxfs_cache.h"
#include "goldsrc/bsp.h"
#include "goldsrc/pak_file.h"
#include "goldsrc/walk.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define HL1_EXPORT __declspec(dllexport)
#else
#define HL1_EXPORT __attribute__((visibility("default")))
#endif

typedef struct HlMap {
    struct HlMap* next;
    char name[64];
    char* loose_path;
} HlMap;

typedef struct {
    HlMap* maps;
    GoldSrcPak* pak;
    int scan_failed;
} HlAssets;

static int read_file(const char* path, unsigned char** bytes, unsigned int* size) {
    FILE* file = fopen(path, "rb");
    if (!file) return 0;
    long length = fseek(file, 0, SEEK_END) == 0 ? ftell(file) : -1;
    int ok = 0;
    if (length > 0 && (unsigned long)length <= UINT_MAX && fseek(file, 0, SEEK_SET) == 0) {
        unsigned char* data = malloc((size_t)length);
        if (data && fread(data, 1, (size_t)length, file) == (size_t)length) {
            *bytes = data;
            *size = (unsigned int)length;
            ok = 1;
        } else {
            free(data);
        }
    }
    fclose(file);
    return ok;
}

static HlMap* find_map(HlAssets* assets, const char* name) {
    for (HlMap* map = assets->maps; map; map = map->next) {
        if (strcmp(map->name, name) == 0) return map;
    }
    return NULL;
}

static int add_bsp(HlAssets* assets, const char* path, const char* loose_path) {
    char normalized[sizeof(((HlMap*)0)->name) + 10];
    size_t length = strlen(path);
    if (length <= 9 || length >= sizeof(normalized)) return 1;
    for (size_t i = 0; i <= length; ++i) normalized[i] = (char)tolower((unsigned char)path[i]);
    if (strncmp(normalized, "maps/", 5) != 0 || strcmp(normalized + length - 4, ".bsp") != 0) return 1;
    normalized[length - 4] = '\0';
    const char* name = normalized + 5;
    if (strlen(name) >= sizeof(((HlMap*)0)->name) || strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != strlen(name)) return 1;

    HlMap* map = find_map(assets, name);
    if (!map) {
        map = calloc(1, sizeof(*map));
        if (!map) return 0;
        strcpy(map->name, name);
        map->next = assets->maps;
        assets->maps = map;
    }
    if (loose_path && (!map->loose_path || strcmp(loose_path, map->loose_path) < 0)) {
        char* copy = malloc(strlen(loose_path) + 1);
        if (!copy) return 0;
        strcpy(copy, loose_path);
        free(map->loose_path);
        map->loose_path = copy;
    }
    return 1;
}

static int scan_maps(void* context, const char* relative, const char* full, int directory) {
    HlAssets* assets = context;
    if (directory) {
        return strlen(relative) != 4 ||
               tolower((unsigned char)relative[0]) != 'm' ||
               tolower((unsigned char)relative[1]) != 'a' ||
               tolower((unsigned char)relative[2]) != 'p' ||
               tolower((unsigned char)relative[3]) != 's';
    }
    if (add_bsp(assets, relative, full)) return 0;
    assets->scan_failed = 1;
    return -1;
}

static int HELIX_HOST_CALL hl_assets_create(void* context, void** instance) {
    (void)context;
    *instance = calloc(1, sizeof(HlAssets));
    return *instance != NULL;
}

static void HELIX_HOST_CALL hl_assets_close(void* instance) {
    HlAssets* assets = instance;
    while (assets->maps) {
        HlMap* map = assets->maps;
        assets->maps = map->next;
        free(map->loose_path);
        free(map);
    }
    goldsrc_pak_close(assets->pak);
    assets->pak = NULL;
}

static void HELIX_HOST_CALL hl_assets_destroy(void* context, void* instance) {
    (void)context;
    hl_assets_close(instance);
    free(instance);
}

static int HELIX_HOST_CALL hl_assets_open(void* instance, const char* root) {
    HlAssets* assets = instance;
    char path[1024];
    int length = snprintf(path, sizeof(path), "%s/pak0.pak", root);
    if (length < 0 || (size_t)length >= sizeof(path)) return 0;
    unsigned char* data = NULL;
    unsigned int size = 0;
    if (read_file(path, &data, &size)) {
        assets->pak = goldsrc_pak_open_mem(data, size);
        free(data);
        if (!assets->pak) return 0;
    }

    char** members = NULL;
    unsigned int count = 0;
    goldsrc_pak_list(assets->pak, &members, &count);
    for (unsigned int i = 0; i < count; ++i) {
        if (!add_bsp(assets, members[i], NULL)) {
            goldsrc_pak_free_list(members, count);
            hl_assets_close(assets);
            return 0;
        }
    }
    goldsrc_pak_free_list(members, count);
    if (goldsrc_walk(root, scan_maps, assets) && !assets->scan_failed && assets->maps) return 1;
    hl_assets_close(assets);
    return 0;
}

static char g_hl1_cache_dir[512] = "";

static const char* hl1_cache_dir(void) {
    if (g_hl1_cache_dir[0]) return g_hl1_cache_dir;
    const char* env = getenv("HXFS_CACHE_DIR");
    return (env && env[0]) ? env : NULL;
}

static int HELIX_HOST_CALL hl_assets_read(void* instance, const char* path,
                                         unsigned char** bytes, uint32_t* size) {
    HlAssets* assets = instance;
    if (strncmp(path, "maps/", 5) != 0) return 0;
    const char* suffix = strchr(path + 5, '.');
    if (!suffix) return 0;
    char name[sizeof(((HlMap*)0)->name)];
    size_t length = (size_t)(suffix - (path + 5));
    if (!length || length >= sizeof(name)) return 0;
    memcpy(name, path + 5, length);
    name[length] = '\0';
    HlMap* map = find_map(assets, name);
    if (!map) return 0;

    int page = -1;
    if (strcmp(suffix, ".hxmap") != 0) {
        if (strncmp(suffix, ".lm", 3) != 0 || !isdigit((unsigned char)suffix[3])) return 0;
        char* end = NULL;
        long value = strtol(suffix + 3, &end, 10);
        if (value >= INT_MAX || strcmp(end, ".tga") != 0) return 0;
        page = (int)value;
    }

    const char* cdir = hl1_cache_dir();
    unsigned int src_crc = 0;
    int has_loose_fp = 0;
    if (cdir && map->loose_path && hxfs_cache_file_fingerprint(map->loose_path, &src_crc)) {
        unsigned int cached_sz = 0;
        has_loose_fp = 1;
        if (hxfs_cache_load(cdir, path, 0x484C0001u, src_crc, bytes, &cached_sz)) {
            *size = cached_sz;
            return 1;
        }
    }

    char bsp_path[80];
    snprintf(bsp_path, sizeof(bsp_path), "maps/%s.bsp", map->name);
    unsigned char* bsp = NULL;
    unsigned int bsp_size = 0;
    int found = map->loose_path ? read_file(map->loose_path, &bsp, &bsp_size)
                                : goldsrc_pak_read(assets->pak, bsp_path, &bsp, &bsp_size);
    if (!found) return -1;
    if (cdir && !has_loose_fp) {
        unsigned int cached_sz = 0;
        src_crc = hxfs_cache_crc32(bsp, bsp_size);
        if (hxfs_cache_load(cdir, path, 0x484C0001u, src_crc, bytes, &cached_sz)) {
            free(bsp);
            *size = cached_sz;
            return 1;
        }
    }
    unsigned int output_size = 0;
    int converted = page < 0
        ? goldsrc_bsp_to_hxmap(bsp, bsp_size, bsp_path, NULL, bytes, &output_size)
        : goldsrc_bsp_lightmap_page(bsp, bsp_size, page, bytes, &output_size);
    free(bsp);
    if (!converted) return page < 0 ? -1 : 0;
    if (cdir) {
        hxfs_cache_store(cdir, path, 0x484C0001u, src_crc, *bytes, output_size);
    }
    *size = output_size;
    return 1;
}

static void HELIX_HOST_CALL hl_assets_free(void* instance, unsigned char* bytes) {
    (void)instance;
    free(bytes);
}

static int HELIX_HOST_CALL hl_assets_enumerate(void* instance, hxVfsEmitFn emit, void* context) {
    const HlAssets* assets = instance;
    for (const HlMap* map = assets->maps; map; map = map->next) {
        char path[80];
        snprintf(path, sizeof(path), "maps/%s.hxmap", map->name);
        if (!emit(context, path)) return 0;
    }
    return 1;
}

static int hl_pack_setup(const hxHostFacade* host) {
    static const char type[] = "hl1.install";
    static const hxTypeProvider provider = {
        HELIX_TYPE_PROVIDER_VERSION, sizeof(hxTypeProvider), NULL, hl_assets_create, hl_assets_destroy
    };
    static const hxVfsOps ops = {
        HELIX_VFS_OPS_VERSION, sizeof(hxVfsOps), hl_assets_open, hl_assets_close,
        hl_assets_read, hl_assets_free, hl_assets_enumerate
    };
    if (!host || host->version != HELIX_HOST_FACADE_VERSION ||
        host->struct_size < offsetof(hxHostFacade, vfs) + sizeof(host->vfs)) return 0;
    const hxVfsService* vfs = host->vfs;
    if (!vfs || vfs->version != HELIX_VFS_SERVICE_VERSION ||
        vfs->struct_size < offsetof(hxVfsService, mount) + sizeof(vfs->mount) ||
        !vfs->mount || !vfs->register_provider) return 0;
    if (vfs->struct_size >= offsetof(hxVfsService, cache_dir) + sizeof(vfs->cache_dir) &&
        vfs->cache_dir && vfs->cache_dir[0]) {
        snprintf(g_hl1_cache_dir, sizeof(g_hl1_cache_dir), "%s", vfs->cache_dir);
    }
    const char* root = getenv("HELIX_HL1_ROOT");
    if (!root || !*root) root = "valve";
    /* A listen server enters both roles and shares the existing mount. */
    int mounted = vfs->mount(vfs->context, type, root) != 0;
    if (!mounted) {
        mounted = vfs->register_provider(vfs->context, type, &provider, &ops) &&
                  vfs->mount(vfs->context, type, root) != 0;
    }
    if (mounted) {
        const char* hd_env = getenv("HELIX_GS_HD_MODELS");
        int want_hd = (hd_env && *hd_env) ? (strcmp(hd_env, "0") != 0) : 0;
        if (!want_hd && (!hd_env || !*hd_env)) {
            FILE* cf = fopen("hl1/config.cfg", "r");
            if (!cf) cf = fopen("config.cfg", "r");
            if (cf) {
                char line[256];
                while (fgets(line, sizeof(line), cf)) {
                    if (strstr(line, "gs_hd_models") != NULL) {
                        if (strstr(line, "\"1\"") != NULL || strstr(line, " 1") != NULL) want_hd = 1;
                        else if (strstr(line, "\"0\"") != NULL || strstr(line, " 0") != NULL) want_hd = 0;
                    }
                }
                fclose(cf);
            }
        }
        if (want_hd) {
            char hd_root[1024];
            snprintf(hd_root, sizeof(hd_root), "%s_hd", root);
            if (!vfs->mount(vfs->context, type, hd_root)) {
                fprintf(stderr, "[HL1] HD asset folder (%s) not found; falling back to standard valve assets.\n", hd_root);
            }
        }
    }
    return mounted;
}

HL1_EXPORT int HELIX_HOST_CALL helix_game_server(const hxHostFacade* host) {
    return hl_pack_setup(host);
}

HL1_EXPORT int HELIX_HOST_CALL helix_game_client(const hxHostFacade* host) {
    return hl_pack_setup(host);
}
