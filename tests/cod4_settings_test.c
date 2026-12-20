#include "cod4_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Var {
    char name[64];
    char value[128];
    int rom;
} Var;

static Var g_vars[16];
static int g_count;
static int g_fail;

static Var* find_var(const char* name) {
    int i;
    for (i = 0; i < g_count; i++) if (strcmp(g_vars[i].name, name) == 0) return &g_vars[i];
    return NULL;
}

static void put_var(const char* name, const char* value, int rom) {
    Var* var = find_var(name);
    if (!var) {
        var = &g_vars[g_count++];
        snprintf(var->name, sizeof(var->name), "%s", name);
    }
    snprintf(var->value, sizeof(var->value), "%s", value);
    var->rom = rom;
}

static int HELIX_HOST_CALL test_get(void* context, const char* name, char* out, uint32_t cap) {
    Var* var;
    (void)context;
    var = find_var(name);
    if (!var || strlen(var->value) + 1 > cap) return 0;
    memcpy(out, var->value, strlen(var->value) + 1);
    return 1;
}

static int HELIX_HOST_CALL test_set(void* context, const char* name, const char* value) {
    Var* var;
    (void)context;
    var = find_var(name);
    if (var && var->rom) return 0;
    put_var(name, value, 0);
    return 1;
}

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

static int is_value(const char* name, const char* value) {
    Var* var = find_var(name);
    return var && strcmp(var->value, value) == 0;
}

int main(void) {
    hxPackService pack;
    memset(&pack, 0, sizeof(pack));
    memset(g_vars, 0, sizeof(g_vars));
    g_count = 0;
    pack.struct_size = sizeof(pack);
    pack.get_cvar = test_get;
    pack.set_cvar = test_set;
    put_var("s_volume", "0.5", 0);
    put_var("s_khz", "44", 0);
    put_var("r_msaa", "1", 0);
    put_var("r_width", "1920", 0);
    put_var("r_height", "1080", 0);
    put_var("literal", "value; echo other", 0);
    expect(cod4_apply_dvar(&pack, "ui_volume", "snd_volume") && is_value("ui_volume", "0.5"), "volume");
    expect(cod4_apply_dvar(&pack, "ui_rate", "snd_khz") && is_value("ui_rate", "44"), "rate");
    expect(cod4_apply_dvar(&pack, "r_aasamples", "r_msaa") && is_value("r_msaa", "0"), "aa down to zero");
    put_var("r_msaa", "0", 0);
    expect(cod4_apply_dvar(&pack, "r_msaa", "r_aasamples") && is_value("r_msaa", "1"), "aa zero becomes one");
    put_var("r_msaa", "3", 0);
    expect(!cod4_apply_dvar(&pack, "r_msaa", "r_aasamples") && is_value("r_msaa", "3"), "reject sample 3");
    expect(!cod4_apply_dvar(&pack, "ui_volume", "missing"), "missing source");
    expect(cod4_apply_dvar(&pack, "ui_literal", "literal") && is_value("ui_literal", "value; echo other"), "literal semicolon");
    expect(cod4_apply_dvar(&pack, "ui_mode", "r_mode") && is_value("ui_mode", "1920x1080"), "read mode");
    put_var("ui_mode", "1280x720", 0);
    expect(cod4_apply_dvar(&pack, "r_mode", "ui_mode") && is_value("r_width", "1280") && is_value("r_height", "720"), "write mode");
    put_var("ui_mode", "10x10", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode") && is_value("r_width", "1280"), "tiny mode");
    put_var("ui_mode", "abc", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode"), "text mode");
    put_var("ui_mode", "1920", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode"), "missing height");
    put_var("ui_mode", "1920x", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode"), "empty height");
    put_var("ui_mode", "0x720", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode"), "zero width");
    put_var("r_width", "800", 0);
    put_var("r_height", "600", 1);
    put_var("ui_mode", "1024x768", 0);
    expect(!cod4_apply_dvar(&pack, "r_mode", "ui_mode") && is_value("r_width", "800") && is_value("r_height", "600"), "rom height restores width");
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
