#include "bsp.h"
#include "miptex.h"
#include "pak_file.h"
#include "sky.h"
#include "spr.h"
#include "walk.h"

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

static void put_u32(unsigned char* p, unsigned int v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned read_u32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static void test_miptex(void) {
    unsigned char lump[40 + 1 + 1 + 2 + 768];
    memset(lump, 0, sizeof(lump));
    memcpy(lump, "wall", 4);
    put_u32(lump + 16, 1);
    put_u32(lump + 20, 1);
    put_u32(lump + 24, 40);
    put_u32(lump + 36, 41);
    lump[40] = 0;
    lump[44] = 10;
    lump[45] = 20;
    lump[46] = 30;
    lump[44 + 255 * 3 + 0] = 1;
    lump[44 + 255 * 3 + 1] = 2;
    lump[44 + 255 * 3 + 2] = 3;
    unsigned char* dds = NULL;
    unsigned int size = 0;
    assert(goldsrc_miptex_to_dds(lump, sizeof(lump), "wall", &dds, &size));
    assert(size == 132);
    assert(memcmp(dds, "DDS ", 4) == 0);
    assert(read_u32(dds + 12) == 1 && read_u32(dds + 16) == 1);
    assert(read_u32(dds + 28) == 1);
    assert(dds[128] == 30 && dds[129] == 20 && dds[130] == 10 && dds[131] == 255);
    free(dds);

    lump[44] = 0;
    lump[45] = 0;
    lump[46] = 255;
    lump[44 + 255 * 3 + 0] = 0;
    lump[44 + 255 * 3 + 1] = 0;
    lump[44 + 255 * 3 + 2] = 255;
    assert(goldsrc_miptex_to_dds(lump, sizeof(lump), "wall", &dds, &size));
    assert(dds[131] == 0);
    free(dds);
    assert(goldsrc_miptex_to_dds(lump, sizeof(lump), "{wall", &dds, &size));
    assert(dds[131] == 255);
    free(dds);
    lump[40] = 255;
    assert(goldsrc_miptex_to_dds(lump, sizeof(lump), "{wall", &dds, &size));
    assert(dds[131] == 0);
    free(dds);
    assert(!goldsrc_miptex_to_dds(lump, 8, "wall", &dds, &size));

    /* 8, 4, 2 and 1 are four different stored pictures. A resample of the
       full image would make every lower level red. */
    const unsigned dims[4] = {8, 4, 2, 1};
    unsigned pixels = 0;
    for (int i = 0; i < 4; ++i) pixels += dims[i] * dims[i];
    size_t lump_size = 40u + pixels + 2u + 768u;
    unsigned char* chain = (unsigned char*)calloc(1, lump_size);
    assert(chain);
    put_u32(chain + 16, 8);
    put_u32(chain + 20, 8);
    unsigned at = 40;
    for (int i = 0; i < 4; ++i) {
        put_u32(chain + 24 + i * 4, at);
        chain[at] = (unsigned char)i;
        at += dims[i] * dims[i];
    }
    unsigned char* pal = chain + at + 2;
    pal[0] = 255; pal[1] = 0; pal[2] = 0;
    pal[3] = 0; pal[4] = 255; pal[5] = 0;
    pal[6] = 0; pal[7] = 0; pal[8] = 255;
    pal[9] = 255; pal[10] = 255; pal[11] = 0;
    pal[255 * 3 + 0] = 1;
    pal[255 * 3 + 1] = 2;
    pal[255 * 3 + 2] = 3;
    assert(goldsrc_miptex_to_dds(chain, lump_size, "wall", &dds, &size));
    assert(read_u32(dds + 28) == 4);
    assert(read_u32(dds + 16) == 8 && read_u32(dds + 12) == 8);
    const unsigned char expect[4][4] = {
        {0, 0, 255, 255},
        {0, 255, 0, 255},
        {255, 0, 0, 255},
        {0, 255, 255, 255}
    };
    unsigned pix = 128;
    for (int i = 0; i < 4; ++i) {
        assert(memcmp(dds + pix, expect[i], 4) == 0);
        pix += dims[i] * dims[i] * 4u;
    }
    free(dds);

    put_u32(chain + 28, 0);
    assert(goldsrc_miptex_to_dds(chain, lump_size, "wall", &dds, &size));
    assert(read_u32(dds + 28) == 1);
    assert(dds[128] == 0 && dds[130] == 255);
    free(dds);
    free(chain);
}

static void test_sky(void) {
    const char* ents = "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"Dust\"\n}\n";
    GoldSrcSky sky;
    assert(goldsrc_sky_from_entities(ents, strlen(ents), ".tga", &sky));
    assert(strcmp(sky.name, "dust") == 0);
    assert(strcmp(sky.face[0], "gfx/env/dustrt.tga") == 0);
    assert(strcmp(sky.face[1], "gfx/env/dustlf.tga") == 0);
    assert(strcmp(sky.face[5], "gfx/env/dustdn.tga") == 0);
    assert(goldsrc_sky_from_entities(NULL, 0, NULL, &sky));
    assert(strcmp(sky.name, "des") == 0);
    assert(strcmp(sky.face[0], "gfx/env/desrt.tga") == 0);
}

static void add_entry(unsigned char* dir, const char* name, unsigned int offset, unsigned int size) {
    memset(dir, 0, 64);
    memcpy(dir, name, strlen(name));
    put_u32(dir + 56, offset);
    put_u32(dir + 60, size);
}

static void test_pak(void) {
    unsigned char bytes[12 + 5 + 64 * 2];
    memset(bytes, 0, sizeof(bytes));
    memcpy(bytes, "PACK", 4);
    put_u32(bytes + 4, 17);
    put_u32(bytes + 8, 128);
    memcpy(bytes + 12, "old", 3);
    memcpy(bytes + 15, "NEW", 2);
    add_entry(bytes + 17, "maps/a.txt", 12, 3);
    add_entry(bytes + 17 + 64, "Maps\\A.TXT", 15, 2);
    GoldSrcPak* pak = goldsrc_pak_open_mem(bytes, sizeof(bytes));
    assert(pak);
    assert(goldsrc_pak_contains(pak, "MAPS/a.txt"));
    unsigned char* out = NULL;
    unsigned int size = 0;
    assert(goldsrc_pak_read(pak, "maps/a.txt", &out, &size));
    assert(size == 2 && memcmp(out, "NEW", 2) == 0);
    free(out);
    char** names = NULL;
    unsigned int count = 0;
    goldsrc_pak_list(pak, &names, &count);
    assert(count == 1 && strcmp(names[0], "maps/a.txt") == 0);
    goldsrc_pak_free_list(names, count);
    goldsrc_pak_close(pak);
    assert(!goldsrc_pak_open_mem("XXXX", 4));
}

typedef struct {
    int files;
    int dirs;
    int saw_nested;
    int saw_root;
} WalkCount;

static int count_visit(void* user, const char* rel, const char* full, int is_dir) {
    WalkCount* count = user;
    (void)full;
    if (is_dir) count->dirs++;
    else count->files++;
    if (strcmp(rel, "a.txt") == 0) count->saw_root = 1;
    if (strcmp(rel, "sub/b.txt") == 0) count->saw_nested = 1;
    return 0;
}

static int skip_sub(void* user, const char* rel, const char* full, int is_dir) {
    (void)full;
    if (is_dir && strcmp(rel, "sub") == 0) return 1;
    return count_visit(user, rel, full, is_dir);
}

static void test_walk(void) {
    const char* root = "goldsrc-walk-fixture";
    make_dir(root);
    make_dir("goldsrc-walk-fixture/sub");
    FILE* f = fopen("goldsrc-walk-fixture/a.txt", "wb");
    assert(f);
    fputs("a", f);
    fclose(f);
    f = fopen("goldsrc-walk-fixture/sub/b.txt", "wb");
    assert(f);
    fputs("b", f);
    fclose(f);

    WalkCount count;
    memset(&count, 0, sizeof(count));
    assert(goldsrc_walk(root, count_visit, &count) == 1);
    assert(count.saw_root && count.saw_nested && count.files == 2 && count.dirs >= 1);
    memset(&count, 0, sizeof(count));
    assert(goldsrc_walk(root, skip_sub, &count) == 1);
    assert(count.saw_root && !count.saw_nested);
    assert(goldsrc_walk("goldsrc-walk-missing", count_visit, &count) == 0);

    remove("goldsrc-walk-fixture/sub/b.txt");
    remove("goldsrc-walk-fixture/a.txt");
    rmdir("goldsrc-walk-fixture/sub");
    rmdir(root);
}

static int contains_text(const unsigned char* buf, unsigned int size, const char* text) {
    size_t n = strlen(text);
    if (size < n) return 0;
    for (unsigned int i = 0; i + n <= size; ++i) {
        if (memcmp(buf + i, text, n) == 0) return 1;
    }
    return 0;
}

static void put_lump(unsigned char* hdr, int index, unsigned int offset, unsigned int length) {
    put_u32(hdr + 4 + index * 8, offset);
    put_u32(hdr + 8 + index * 8, length);
}

static unsigned char* empty_bsp(const char* ents, unsigned int* out_size) {
    unsigned int ent_len = (unsigned int)strlen(ents);
    unsigned int size = 124u + ent_len;
    unsigned char* bsp = (unsigned char*)calloc(1, size);
    assert(bsp);
    put_u32(bsp, 30);
    for (int i = 0; i < 15; ++i) put_lump(bsp, i, 124, 0);
    put_lump(bsp, 0, 124, ent_len);
    memcpy(bsp + 124, ents, ent_len);
    *out_size = size;
    return bsp;
}

static void test_bsp(void) {
    const char* ents =
        "{\n\"classname\" \"worldspawn\"\n\"skyname\" \"Dust\"\n}\n"
        "{\n\"classname\" \"info_player_start\"\n\"origin\" \"1 2 3\"\n}\n"
        "{\n\"classname\" \"func_buyzone\"\n\"team\" \"1\"\n\"model\" \"*1\"\n}\n"
        "{\n\"item\" \"0\"\n\"classname\" \"armoury_entity\"\n\"count\" \"3\"\n}\n";
    unsigned int bsp_size = 0;
    unsigned char* bsp = empty_bsp(ents, &bsp_size);
    unsigned char* map = NULL;
    unsigned int map_size = 0;
    assert(!goldsrc_bsp_to_hxmap(bsp, 8, "maps/de_dust2.bsp", NULL, &map, &map_size));
    assert(goldsrc_bsp_to_hxmap(bsp, bsp_size, "maps/de_dust2.bsp", NULL, &map, &map_size));
    assert(contains_text(map, map_size, "name de_dust2"));
    assert(!contains_text(map, map_size, "cs16_map"));
    assert(contains_text(map, map_size, "gfx/env/dustrt.tga"));
    assert(contains_text(map, map_size, "info_player_start"));
    assert(contains_text(map, map_size, "\"item\" \"0\""));
    assert(contains_text(map, map_size, "\"count\" \"3\""));
    assert(!contains_text(map, map_size, "spawn_anchor"));
    free(map);

    const char* hidden[] = {"func_buyzone"};
    const char* anchors[] = {"info_player_start"};
    GoldSrcBspRules rules;
    memset(&rules, 0, sizeof(rules));
    rules.hidden = hidden;
    rules.hidden_count = 1;
    rules.anchors = anchors;
    rules.anchor_count = 1;
    assert(goldsrc_bsp_to_hxmap(bsp, bsp_size, NULL, &rules, &map, &map_size));
    assert(contains_text(map, map_size, "name map"));
    assert(contains_text(map, map_size, "spawn_anchor"));
    assert(contains_text(map, map_size, "func_buyzone"));
    assert(contains_text(map, map_size, "\"team\" \"1\""));
    free(map);
    free(bsp);
    assert(!goldsrc_bsp_extract_embedded_texture(NULL, 0, "wall", &map, &map_size));
}

typedef struct {
    int count;
    char name[64];
    int masked;
} BspTexVisit;

static void on_bsp_tex(void* user, const char* clean_name, int is_masked) {
    BspTexVisit* v = (BspTexVisit*)user;
    v->count++;
    snprintf(v->name, sizeof(v->name), "%s", clean_name);
    v->masked = is_masked;
}

static void test_bsp_embedded_textures(void) {
    /* Build a minimal BSP v30 with 1 embedded 4x4 miptex "{GRATE" in LUMP_TEXTURES (index 2). */
    unsigned char miptex[40 + 16 + 4 + 1 + 1 + 2 + 768];
    memset(miptex, 0, sizeof(miptex));
    memcpy(miptex, "{GRATE", 6);
    put_u32(miptex + 16, 4);
    put_u32(miptex + 20, 4);
    put_u32(miptex + 24, 40);
    put_u32(miptex + 28, 40 + 16);
    put_u32(miptex + 32, 40 + 16 + 4);
    put_u32(miptex + 36, 40 + 16 + 4 + 1);
    miptex[40 + 16 + 4 + 1 + 1] = 0;
    miptex[40 + 16 + 4 + 1 + 2] = 1; /* 256 palette entries */
    miptex[40 + 16 + 4 + 1 + 3 + 0] = 200;

    unsigned int tex_lump_len = 8u + (unsigned int)sizeof(miptex);
    unsigned int bsp_size = 124u + tex_lump_len;
    unsigned char* bsp = (unsigned char*)calloc(1, bsp_size);
    assert(bsp);
    put_u32(bsp, 30);
    for (int i = 0; i < 15; ++i) put_lump(bsp, i, 124, 0);
    put_lump(bsp, 2, 124, tex_lump_len);
    put_u32(bsp + 124, 1);
    put_u32(bsp + 128, 8);
    memcpy(bsp + 132, miptex, sizeof(miptex));

    BspTexVisit vis;
    memset(&vis, 0, sizeof(vis));
    assert(goldsrc_bsp_visit_embedded_textures(bsp, bsp_size, on_bsp_tex, &vis) == 1);
    assert(vis.count == 1);
    assert(strcmp(vis.name, "_grate") == 0);
    assert(vis.masked == 1);

    unsigned char* dds = NULL;
    unsigned int dds_size = 0;
    assert(goldsrc_bsp_extract_embedded_texture(bsp, bsp_size, "_grate", &dds, &dds_size) == 1);
    assert(dds && dds_size >= 128 && memcmp(dds, "DDS ", 4) == 0);
    free(dds);
    free(bsp);
}

static void test_spr(void) {
    /* Synthetic IDSP v2 INDEXALPHA 2x2 sprite (like gas_puff_01.spr) */
    unsigned char spr[42 + 768 + 4 + 16 + 4];
    memset(spr, 0, sizeof(spr));
    memcpy(spr, "IDSP", 4);
    put_u32(spr + 4, 2);     /* version */
    put_u32(spr + 12, 2);    /* SPR_INDEXALPHA */
    put_u32(spr + 20, 2);    /* width */
    put_u32(spr + 24, 2);    /* height */
    put_u32(spr + 28, 1);    /* numframes */
    spr[40] = 0; spr[41] = 1;/* 256 palette entries */
    spr[42 + 255 * 3 + 0] = 210; /* R */
    spr[42 + 255 * 3 + 1] = 215; /* G */
    spr[42 + 255 * 3 + 2] = 220; /* B */
    size_t f = 42 + 768;
    put_u32(spr + f, 0);     /* single frame */
    put_u32(spr + f + 12, 2);/* fw */
    put_u32(spr + f + 16, 2);/* fh */
    spr[f + 20 + 0] = 0;     /* transparent */
    spr[f + 20 + 1] = 128;   /* half alpha */
    spr[f + 20 + 2] = 255;   /* opaque */
    spr[f + 20 + 3] = 64;

    unsigned char* dds = NULL;
    unsigned int dds_size = 0;
    assert(goldsrc_spr_to_dds(spr, sizeof(spr), 0, &dds, &dds_size));
    assert(dds && dds_size == 128u + 16u && memcmp(dds, "DDS ", 4) == 0);
    assert(dds[128 + 0 * 4 + 3] == 0);
    assert(dds[128 + 1 * 4 + 3] == 128);
    assert(dds[128 + 2 * 4 + 0] == 220 && dds[128 + 2 * 4 + 1] == 215 &&
           dds[128 + 2 * 4 + 2] == 210 && dds[128 + 2 * 4 + 3] == 255);
    free(dds);

    /* ADDITIVE sprite: alpha derives from max(R, G, B) */
    put_u32(spr + 12, 1);    /* SPR_ADDITIVE */
    spr[42 + 128 * 3 + 0] = 255;
    spr[42 + 128 * 3 + 1] = 120;
    spr[42 + 128 * 3 + 2] = 10;
    assert(goldsrc_spr_to_dds(spr, sizeof(spr), 0, &dds, &dds_size));
    assert(dds[128 + 0 * 4 + 3] == 0);   /* index 0 = black -> alpha 0 */
    assert(dds[128 + 1 * 4 + 2] == 255 && dds[128 + 1 * 4 + 3] == 255);
    free(dds);

    /* Reject bad magic */
    assert(!goldsrc_spr_to_dds((const unsigned char*)"BAD!", 4, 0, &dds, &dds_size));
}

int main(void) {
    test_miptex();
    test_sky();
    test_pak();
    test_walk();
    test_bsp();
    test_bsp_embedded_textures();
    test_spr();
    printf("goldsrc tests passed\n");
    return 0;
}
