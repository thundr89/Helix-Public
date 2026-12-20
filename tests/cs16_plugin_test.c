#include "helix/fs/iasset_plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#undef NDEBUG
#include <assert.h>

#ifdef _WIN32
#include <direct.h>
#define make_dir(path) _mkdir(path)
#else
#include <sys/stat.h>
#define make_dir(path) mkdir(path, 0755)
#endif

extern hxAssetPlugin* helix_asset_plugin_create(void);

static void write_file(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

static int list_has(hxAssetPlugin* plugin, const char* want) {
    char** names = NULL;
    unsigned int count = 0;
    plugin->list(plugin, &names, &count);
    int found = 0;
    for (unsigned int i = 0; i < count; ++i) {
        if (names[i] && strcmp(names[i], want) == 0) found = 1;
    }
    plugin->free_list(plugin, names, count);
    return found;
}

static void test_layers_and_discard(void) {
    const char* root = "cs16-layer-fixture";
    make_dir(root);
    make_dir("cs16-layer-fixture/valve");
    make_dir("cs16-layer-fixture/valve/maps");
    make_dir("cs16-layer-fixture/valve/cl_dlls");
    make_dir("cs16-layer-fixture/valve/gfx");
    make_dir("cs16-layer-fixture/cstrike");
    make_dir("cs16-layer-fixture/cstrike/maps");
    make_dir("cs16-layer-fixture/cstrike/cl_dlls");
    write_file("cs16-layer-fixture/valve/shared.txt", "VALVE");
    write_file("cs16-layer-fixture/valve/only_valve.txt", "valve");
    write_file("cs16-layer-fixture/valve/config.cfg", "valve-cfg");
    write_file("cs16-layer-fixture/valve/gfx/note.txt", "sky");
    write_file("cs16-layer-fixture/valve/maps/c0a0.bsp", "hl");
    write_file("cs16-layer-fixture/valve/cl_dlls/client.dll", "valve-dll");
    write_file("cs16-layer-fixture/cstrike/shared.txt", "CS");
    write_file("cs16-layer-fixture/cstrike/config.cfg", "cs-cfg");
    write_file("cs16-layer-fixture/cstrike/maps/de_dust2.bsp", "dust");
    write_file("cs16-layer-fixture/cstrike/maps/boot_camp.bsp", "camp");
    write_file("cs16-layer-fixture/cstrike/cl_dlls/client.dll", "cs-dll");

    hxAssetPlugin* plugin = helix_asset_plugin_create();
    assert(plugin);
    assert(plugin->api_version >= 3);
    assert(plugin->set_layers && plugin->set_discard);

    const char* paths[] = {
        "cs16-layer-fixture/valve",
        "cs16-layer-fixture/cstrike"
    };
    plugin->set_layers(plugin, paths, 2);
    assert(list_has(plugin, "maps/boot_camp.bsp"));
    assert(list_has(plugin, "maps/c0a0.bsp"));
    assert(list_has(plugin, "cl_dlls/client.dll"));
    assert(list_has(plugin, "config.cfg"));
    assert(list_has(plugin, "only_valve.txt"));

    hxAssetDiscard rules[3];
    memset(rules, 0, sizeof(rules));
    rules[0].layer = "valve";
    rules[0].prefix = "maps";
    rules[1].layer = "valve";
    rules[1].prefix = "cl_dlls";
    rules[2].prefix = "config.cfg";
    plugin->set_discard(plugin, rules, 3);

    assert(!list_has(plugin, "maps/c0a0.bsp"));
    assert(list_has(plugin, "maps/boot_camp.bsp"));
    assert(list_has(plugin, "maps/boot_camp.hxmap"));
    assert(list_has(plugin, "cl_dlls/client.dll"));
    assert(!list_has(plugin, "config.cfg"));
    assert(list_has(plugin, "maps/de_dust2.bsp"));
    assert(list_has(plugin, "maps/de_dust2.hxmap"));
    assert(list_has(plugin, "gfx/note.txt"));
    assert(list_has(plugin, "only_valve.txt"));

    unsigned char* buf = NULL;
    unsigned int size = 0;
    assert(plugin->read(plugin, "shared.txt", &buf, &size));
    assert(size == 2 && memcmp(buf, "CS", 2) == 0);
    plugin->free_buf(plugin, buf);

    assert(plugin->open_many(plugin, paths, 2) == 2);
    buf = NULL;
    assert(plugin->read(plugin, "only_valve.txt", &buf, &size));
    assert(size == 5 && memcmp(buf, "valve", 5) == 0);
    plugin->free_buf(plugin, buf);
    assert(list_has(plugin, "maps/boot_camp.bsp"));
    assert(!list_has(plugin, "maps/c0a0.bsp"));
    assert(!list_has(plugin, "config.cfg"));

    unsigned char* dll = NULL;
    assert(plugin->read(plugin, "cl_dlls/client.dll", &dll, &size));
    assert(size == 6 && memcmp(dll, "cs-dll", 6) == 0);
    plugin->free_buf(plugin, dll);

    plugin->destroy(plugin);
    remove("cs16-layer-fixture/cstrike/cl_dlls/client.dll");
    remove("cs16-layer-fixture/cstrike/maps/boot_camp.bsp");
    remove("cs16-layer-fixture/cstrike/maps/de_dust2.bsp");
    remove("cs16-layer-fixture/cstrike/config.cfg");
    remove("cs16-layer-fixture/cstrike/shared.txt");
    remove("cs16-layer-fixture/valve/cl_dlls/client.dll");
    remove("cs16-layer-fixture/valve/maps/c0a0.bsp");
    remove("cs16-layer-fixture/valve/config.cfg");
    remove("cs16-layer-fixture/valve/gfx/note.txt");
    remove("cs16-layer-fixture/valve/only_valve.txt");
    remove("cs16-layer-fixture/valve/shared.txt");
    rmdir("cs16-layer-fixture/cstrike/cl_dlls");
    rmdir("cs16-layer-fixture/cstrike/maps");
    rmdir("cs16-layer-fixture/cstrike");
    rmdir("cs16-layer-fixture/valve/cl_dlls");
    rmdir("cs16-layer-fixture/valve/maps");
    rmdir("cs16-layer-fixture/valve/gfx");
    rmdir("cs16-layer-fixture/valve");
    rmdir(root);
}

static void test_cs_names(void) {
    hxAssetPlugin* plugin = helix_asset_plugin_create();
    assert(plugin);
    assert(!plugin->contains(plugin, "cod/arsenal.txt"));
    assert(list_has(plugin, "cs16/animations/idle.hxac"));
    assert(list_has(plugin, "cs16/animations/shoot_knife.hxac"));
    assert(list_has(plugin, "cs16/animations/crouch_plant.hxac"));
    assert(!list_has(plugin, "cod/arsenal.txt"));
    assert(!list_has(plugin, "cod/animations/cs16_idle.hxac"));
    char** names = NULL;
    unsigned int count = 0;
    plugin->list(plugin, &names, &count);
    for (unsigned int i = 0; i < count; ++i)
        assert(names[i] && strncmp(names[i], "cod/", 4) != 0);
    plugin->free_list(plugin, names, count);
    plugin->destroy(plugin);
}


static void test_open_dir_and_notify_layers(void) {
    const char* root = "cs16-open-fixture";
    make_dir(root);
    make_dir("cs16-open-fixture/valve");
    make_dir("cs16-open-fixture/valve/maps");
    make_dir("cs16-open-fixture/cstrike");
    make_dir("cs16-open-fixture/cstrike/maps");
    make_dir("cs16-open-fixture/engine");
    write_file("cs16-open-fixture/valve/maps/c0a0.bsp", "hl");
    write_file("cs16-open-fixture/cstrike/maps/de_dust2.bsp", "dust2");
    write_file("cs16-open-fixture/cstrike/maps/de_inferno.bsp", "inferno");
    write_file("cs16-open-fixture/engine/note.txt", "engine");

    hxAssetPlugin* plugin = helix_asset_plugin_create();
    assert(plugin);
    assert(plugin->open_dir);

    /* 1. open_dir on cstrike automatically detects sibling valve and sets discard */
    assert(plugin->open_dir(plugin, "cs16-open-fixture/cstrike") > 0);
    assert(list_has(plugin, "maps/de_dust2.bsp"));
    assert(list_has(plugin, "maps/de_dust2.hxmap"));
    assert(list_has(plugin, "maps/de_inferno.bsp"));
    assert(list_has(plugin, "maps/de_inferno.hxmap"));
    assert(!list_has(plugin, "maps/c0a0.bsp")); /* Discarded on valve layer */

    /* 2. When engine notify_asset_plugins calls set_layers with engine search paths,
     *    the opened GoldSrc roots are NOT lost! */
    const char* engine_paths[] = { "cs16-open-fixture/engine" };
    plugin->set_layers(plugin, engine_paths, 1);
    assert(list_has(plugin, "note.txt"));
    assert(list_has(plugin, "maps/de_dust2.bsp"));
    assert(list_has(plugin, "maps/de_dust2.hxmap"));
    assert(list_has(plugin, "maps/de_inferno.bsp"));
    assert(list_has(plugin, "maps/de_inferno.hxmap"));
    assert(!list_has(plugin, "maps/c0a0.bsp"));

    plugin->destroy(plugin);
    remove("cs16-open-fixture/engine/note.txt");
    remove("cs16-open-fixture/cstrike/maps/de_dust2.bsp");
    remove("cs16-open-fixture/cstrike/maps/de_inferno.bsp");
    remove("cs16-open-fixture/valve/maps/c0a0.bsp");
    rmdir("cs16-open-fixture/engine");
    rmdir("cs16-open-fixture/cstrike/maps");
    rmdir("cs16-open-fixture/cstrike");
    rmdir("cs16-open-fixture/valve/maps");
    rmdir("cs16-open-fixture/valve");
    rmdir(root);
}

static void put_u32(unsigned char* dst, unsigned value) {
    for (unsigned i = 0; i < 4; ++i) dst[i] = (unsigned char)(value >> (i * 8));
}

static void write_texture_wad(const char* path, const char* name, unsigned char red) {
    enum { HEADER = 12, LUMP = 40 + 1 + 1 + 2 + 768, DIRECTORY = HEADER + LUMP };
    unsigned char wad[DIRECTORY + 32] = {0};
    memcpy(wad, "WAD3", 4);
    put_u32(wad + 4, 1);
    put_u32(wad + 8, DIRECTORY);
    memcpy(wad + HEADER, name, strlen(name));
    put_u32(wad + HEADER + 16, 1);
    put_u32(wad + HEADER + 20, 1);
    put_u32(wad + HEADER + 24, 40);
    put_u32(wad + HEADER + 36, 41);
    wad[HEADER + 44] = red;
    put_u32(wad + DIRECTORY, HEADER);
    put_u32(wad + DIRECTORY + 4, LUMP);
    put_u32(wad + DIRECTORY + 8, LUMP);
    wad[DIRECTORY + 12] = 0x43;
    memcpy(wad + DIRECTORY + 16, name, strlen(name));
    FILE* file = fopen(path, "wb");
    assert(file);
    assert(fwrite(wad, 1, sizeof(wad), file) == sizeof(wad));
    fclose(file);
}

static void test_indexed_wad_alias_and_layer_override(void) {
    make_dir("cs16-wad-fixture");
    make_dir("cs16-wad-fixture/base");
    make_dir("cs16-wad-fixture/overlay");
    write_texture_wad("cs16-wad-fixture/base/sample.wad", "-wall", 37);
    write_texture_wad("cs16-wad-fixture/overlay/sample.wad", "+wall", 72);
    const char* paths[] = {"cs16-wad-fixture/base", "cs16-wad-fixture/overlay"};
    const char* key = "textures/_wall.tga";
    hxAssetPlugin* plugin = helix_asset_plugin_create();
    assert(plugin);
    for (int layers = 2; layers >= 1; --layers) {
        plugin->set_layers(plugin, paths, layers);
        assert(plugin->contains(plugin, key));
        assert(list_has(plugin, key));
        unsigned char* bytes = NULL;
        unsigned int size = 0;
        assert(plugin->read(plugin, key, &bytes, &size));
        assert(size == 132 && memcmp(bytes, "DDS ", 4) == 0);
        assert(bytes[130] == (layers == 2 ? 72 : 37));
        plugin->free_buf(plugin, bytes);
    }
    plugin->close(plugin);
    plugin->destroy(plugin);
}

static void test_manifest_skips_model_companions_and_reads_empty_files(void) {
    make_dir("cs16-manifest-fixture");
    make_dir("cs16-manifest-fixture/models");
    write_file("cs16-manifest-fixture/models/fixture01.mdl", "IDSQ");
    write_file("cs16-manifest-fixture/empty.cfg", "");
    hxAssetPlugin* plugin = helix_asset_plugin_create();
    assert(plugin && plugin->open_dir(plugin, "cs16-manifest-fixture"));
    assert(list_has(plugin, "models/fixture01.mdl"));
    assert(!list_has(plugin, "models/fixture01.obj"));
    assert(!plugin->contains(plugin, "models/fixture01.obj"));
    unsigned char* bytes = NULL;
    unsigned int size = 0;
    assert(plugin->read(plugin, "models/fixture01.mdl", &bytes, &size));
    assert(size == 4 && memcmp(bytes, "IDSQ", 4) == 0);
    plugin->free_buf(plugin, bytes);
    assert(list_has(plugin, "empty.cfg"));
    assert(plugin->read(plugin, "empty.cfg", &bytes, &size) && size == 0);
    plugin->free_buf(plugin, bytes);
    plugin->close(plugin);
    plugin->destroy(plugin);
}

int main(void) {
    test_indexed_wad_alias_and_layer_override();
    test_manifest_skips_model_companions_and_reads_empty_files();
    test_cs_names();
    test_layers_and_discard();
    test_open_dir_and_notify_layers();
    printf("cs16 plugin tests passed\n");
    return 0;
}
