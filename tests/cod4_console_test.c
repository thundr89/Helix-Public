#include "cod4_console.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static char g_commands[8][64];
static hxPackCommandFn g_fns[8];
static void* g_userdata[8];
static int g_command_count;
static int g_creates;
static char g_cvars[8][2][64];
static int g_cvar_count;
static int g_saved;
static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

static int HELIX_HOST_CALL add_command(void* context, const char* name, void* userdata, hxPackCommandFn fn) {
    (void)context;
    (void)userdata;
    (void)fn;
    if (g_command_count >= 8) return 0;
    snprintf(g_commands[g_command_count], sizeof(g_commands[0]), "%s", name);
    g_fns[g_command_count] = fn;
    g_userdata[g_command_count] = userdata;
    g_command_count++;
    return 1;
}

static void run_command(const char* name) {
    int i;
    const char* argv[1];
    for (i = 0; i < g_command_count; i++) {
        if (strcmp(g_commands[i], name) == 0) {
            argv[0] = name;
            g_fns[i](g_userdata[i], 1, argv);
            return;
        }
    }
}

static int HELIX_HOST_CALL get_cvar(void* context, const char* name, char* out, uint32_t cap) {
    int i;
    (void)context;
    for (i = 0; i < g_cvar_count; i++) {
        if (strcmp(g_cvars[i][0], name) == 0) {
            if (strlen(g_cvars[i][1]) + 1 > cap) return 0;
            memcpy(out, g_cvars[i][1], strlen(g_cvars[i][1]) + 1);
            return 1;
        }
    }
    return 0;
}

static int HELIX_HOST_CALL set_cvar(void* context, const char* name, const char* value) {
    int i;
    (void)context;
    for (i = 0; i < g_cvar_count; i++) {
        if (strcmp(g_cvars[i][0], name) == 0) {
            snprintf(g_cvars[i][1], sizeof(g_cvars[i][1]), "%s", value);
            return 1;
        }
    }
    if (g_cvar_count >= 8) return 0;
    snprintf(g_cvars[g_cvar_count][0], sizeof(g_cvars[0][0]), "%s", name);
    snprintf(g_cvars[g_cvar_count][1], sizeof(g_cvars[0][1]), "%s", value);
    g_cvar_count++;
    return 1;
}

static int HELIX_HOST_CALL define_cvar(void* context, const char* name, const char* value, uint32_t flags) {
    (void)flags;
    return set_cvar(context, name, value);
}

static int HELIX_HOST_CALL profile_create(void* context, const char* dir, const char* file, const char* name, const char* content, uint32_t size) {
    (void)context;
    (void)dir;
    (void)file;
    (void)content;
    (void)size;
    g_creates++;
    (void)name;
    return 1;
}

static int HELIX_HOST_CALL archived_config(void* context, char* out, uint32_t capacity, uint32_t* out_size) {
    const char text[] = "seta a \"1\"\n";
    (void)context;
    *out_size = (uint32_t)(sizeof(text) - 1);
    if (!out || capacity < *out_size) return 0;
    memcpy(out, text, *out_size);
    return 1;
}

static int HELIX_HOST_CALL save_config(void* context) {
    (void)context;
    g_saved++;
    return 1;
}

static int HELIX_HOST_CALL noop_list(void* c, const char* a, const char* b, hxNameEmitFn d, void* e) {
    (void)c; (void)a; (void)b; (void)d; (void)e; return 1;
}
static int HELIX_HOST_CALL noop_erase(void* c, const char* a, const char* b, const char* d) {
    (void)c; (void)a; (void)b; (void)d; return 1;
}
static int HELIX_HOST_CALL noop_load(void* c, const char* a, const char* b, const char* d, const char* e) {
    (void)c; (void)a; (void)b; (void)d; (void)e; return 1;
}
static int HELIX_HOST_CALL noop_active(void* c, const char* a, const char* b, const char* d, hxProfileContentFn e, void* f) {
    (void)c; (void)a; (void)b; (void)d; (void)e; (void)f; return 1;
}
static int HELIX_HOST_CALL noop_feeder(void* c, const char* a, const char* const* b, const char* const* d, uint32_t e) {
    (void)c; (void)a; (void)b; (void)d; (void)e; return 1;
}

static int has_command(const char* name) {
    int i;
    for (i = 0; i < g_command_count; i++) if (strcmp(g_commands[i], name) == 0) return 1;
    return 0;
}

static void fill(hxPackService* pack) {
    memset(pack, 0, sizeof(*pack));
    pack->version = 1;
    pack->get_cvar = get_cvar;
    pack->set_cvar = set_cvar;
    pack->add_command = add_command;
    pack->define_cvar = define_cvar;
    pack->set_feeder = noop_feeder;
    pack->archived_config = archived_config;
    pack->profile_list = noop_list;
    pack->profile_create = profile_create;
    pack->profile_erase = noop_erase;
    pack->profile_load = noop_load;
    pack->profile_set_active = noop_active;
    pack->save_config = save_config;
}

int main(void) {
    hxHostFacade host;
    hxPackService pack;
    hxVfsService vfs;
    memset(&host, 0, sizeof(host));
    memset(&vfs, 0, sizeof(vfs));
    host.version = HELIX_HOST_FACADE_VERSION;
    host.struct_size = sizeof(host);
    host.vfs = &vfs;
    host.pack = &pack;

    fill(&pack);
    pack.struct_size = offsetof(hxPackService, request_download) + sizeof(pack.request_download);
    g_command_count = 0;
    expect(cod4_register_console(&host) == 1 && g_command_count == 0, "old host registers nothing");

    fill(&pack);
    pack.struct_size = offsetof(hxPackService, add_command) + sizeof(pack.add_command);
    pack.profile_list = NULL;
    g_command_count = 0;
    expect(cod4_register_console(&host) == 1 && has_command("setfromdvar") && !has_command("cod4_profile_create"),
           "command without profiles");

    fill(&pack);
    pack.struct_size = sizeof(pack);
    g_command_count = 0;
    g_creates = 0;
    g_cvar_count = 0;
    g_saved = 0;
    expect(cod4_register_console(&host) == 1 && has_command("cod4_profile_create") && has_command("cod4_profile_loaded"),
           "full registration");
    set_cvar(NULL, "ui_playerProfileNameNew", "Abcdefghijklm");
    run_command("cod4_profile_create");
    expect(g_creates == 0, "13 character name stays in the plugin");
    set_cvar(NULL, "ui_playerProfileNameNew", "Alpha");
    run_command("cod4_profile_create");
    expect(g_creates == 1 && g_saved == 1, "create reaches the host and saves");
    {
        char value[64];
        expect(get_cvar(NULL, "com_playerProfile", value, sizeof(value)) && strcmp(value, "Alpha") == 0, "create sets the profile");
        expect(get_cvar(NULL, "ui_playerProfileSelected", value, sizeof(value)) && strcmp(value, "Alpha") == 0, "create selects it");
        expect(get_cvar(NULL, "ui_playerProfileCount", value, sizeof(value)) && strcmp(value, "0") == 0, "create refreshes the count");
    }
    run_command("cod4_profile_delete");
    {
        char value[64];
        expect(get_cvar(NULL, "com_playerProfile", value, sizeof(value)) && value[0] == '\0', "delete clears the active name");
        expect(get_cvar(NULL, "ui_playerProfileSelected", value, sizeof(value)) && value[0] == '\0', "delete clears the selection");
        expect(g_saved == 2, "delete saves");
    }
    set_cvar(NULL, "ui_playerProfileSelected", "Alpha");
    run_command("cod4_profile_load");
    run_command("cod4_profile_loaded");
    {
        char value[64];
        expect(get_cvar(NULL, "com_playerProfile", value, sizeof(value)) && strcmp(value, "Alpha") == 0, "loaded restores the name");
        expect(g_saved == 3, "loaded saves");
    }
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
