#include "cod4_console.h"
#include "cod4_settings.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Cod4Console {
    const hxPackService* pack;
    char loaded[13];
} Cod4Console;

static Cod4Console g_console;

static int field_ready(const hxPackService* pack, size_t end) {
    return pack && pack->struct_size >= end;
}

static int profile_name(const char* name) {
    size_t i, n;
    if (!name) return 0;
    n = strlen(name);
    if (n < 1 || n > 12) return 0;
    for (i = 0; i < n; i++) {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
    }
    return 1;
}

static int read_cvar(Cod4Console* self, const char* name, char* out, size_t cap) {
    if (!self->pack || !self->pack->get_cvar || cap < 2) return 0;
    return self->pack->get_cvar(self->pack->context, name, out, (uint32_t)cap);
}

static int profile_bytes(void* userdata, char* out, uint32_t capacity, uint32_t* out_size) {
    Cod4Console* self = (Cod4Console*)userdata;
    if (!self || !self->pack || !self->pack->archived_config) return 0;
    return self->pack->archived_config(self->pack->context, out, capacity, out_size);
}

typedef struct NameList {
    char** names;
    uint32_t count;
} NameList;

static int collect_name(void* context, const char* name) {
    NameList* list = (NameList*)context;
    size_t n;
    char* copy;
    char** grown;
    if (!name) return 0;
    n = strlen(name);
    if (n < 1 || n > 12) return 1;
    copy = (char*)malloc(n + 1);
    if (!copy) return 0;
    grown = (char**)realloc(list->names, (list->count + 1) * sizeof(char*));
    if (!grown) {
        free(copy);
        return 0;
    }
    memcpy(copy, name, n + 1);
    list->names = grown;
    list->names[list->count++] = copy;
    return 1;
}

static void free_names(NameList* list) {
    uint32_t i;
    for (i = 0; i < list->count; i++) free(list->names[i]);
    free(list->names);
    list->names = NULL;
    list->count = 0;
}

static void refresh_profiles(Cod4Console* self) {
    NameList list;
    const char** values;
    char count[16];
    uint32_t i;
    if (!self->pack->profile_list || !self->pack->set_feeder || !self->pack->set_cvar) return;
    memset(&list, 0, sizeof(list));
    if (!self->pack->profile_list(self->pack->context, "profiles", "config.cfg", collect_name, &list)) {
        free_names(&list);
        return;
    }
    values = NULL;
    if (list.count) {
        values = (const char**)malloc(list.count * sizeof(char*));
        if (!values) {
            free_names(&list);
            return;
        }
        for (i = 0; i < list.count; i++) values[i] = list.names[i];
    }
    self->pack->set_feeder(self->pack->context, "cod4_profiles", values, NULL, list.count);
    snprintf(count, sizeof(count), "%u", list.count);
    self->pack->set_cvar(self->pack->context, "ui_playerProfileCount", count);
    free(values);
    free_names(&list);
}

static int copy_archive(Cod4Console* self, char** out, uint32_t* out_size) {
    uint32_t need = 0;
    char* buf;
    if (!self->pack->archived_config(self->pack->context, NULL, 0, &need)) {
        if (!out_size) return 0;
    }
    buf = (char*)malloc(need ? need : 1);
    if (!buf) return 0;
    if (!self->pack->archived_config(self->pack->context, buf, need ? need : 1, &need)) {
        free(buf);
        return 0;
    }
    *out = buf;
    *out_size = need;
    return 1;
}

static void HELIX_HOST_CALL on_dvar(void* userdata, uint32_t argc, const char* const* argv) {
    Cod4Console* self = (Cod4Console*)userdata;
    if (!self || !self->pack || argc != 3 || !argv) return;
    cod4_apply_dvar(self->pack, argv[1], argv[2]);
}

static void HELIX_HOST_CALL on_refresh(void* userdata, uint32_t argc, const char* const* argv) {
    (void)argc;
    (void)argv;
    if (userdata) refresh_profiles((Cod4Console*)userdata);
}

static void HELIX_HOST_CALL on_loaded(void* userdata, uint32_t argc, const char* const* argv) {
    Cod4Console* self = (Cod4Console*)userdata;
    (void)argc;
    (void)argv;
    if (!self || !self->pack || !profile_name(self->loaded)) return;
    self->pack->define_cvar(self->pack->context, "com_playerProfile", "", HELIX_PACK_CVAR_ARCHIVE);
    self->pack->set_cvar(self->pack->context, "com_playerProfile", self->loaded);
    self->pack->set_cvar(self->pack->context, "ui_playerProfileSelected", self->loaded);
    self->pack->profile_set_active(self->pack->context, "profiles", "config.cfg", self->loaded, profile_bytes, self);
    if (self->pack->save_config) self->pack->save_config(self->pack->context);
}

static void HELIX_HOST_CALL on_create(void* userdata, uint32_t argc, const char* const* argv) {
    Cod4Console* self = (Cod4Console*)userdata;
    char name[64];
    char* archived = NULL;
    uint32_t size = 0;
    (void)argc;
    (void)argv;
    if (!self || !self->pack) return;
    if (!read_cvar(self, "ui_playerProfileNameNew", name, sizeof(name)) || !profile_name(name)) return;
    if (!self->pack->define_cvar(self->pack->context, "com_playerProfile", "", HELIX_PACK_CVAR_ARCHIVE)) return;
    if (!self->pack->set_cvar(self->pack->context, "com_playerProfile", name)) return;
    self->pack->set_cvar(self->pack->context, "ui_playerProfileSelected", name);
    if (!copy_archive(self, &archived, &size)) return;
    if (!self->pack->profile_create(self->pack->context, "profiles", "config.cfg", name, archived, size)) {
        free(archived);
        return;
    }
    free(archived);
    self->pack->profile_set_active(self->pack->context, "profiles", "config.cfg", name, profile_bytes, self);
    refresh_profiles(self);
    if (self->pack->save_config) self->pack->save_config(self->pack->context);
}

static void HELIX_HOST_CALL on_delete(void* userdata, uint32_t argc, const char* const* argv) {
    Cod4Console* self = (Cod4Console*)userdata;
    char name[64], active[64];
    (void)argc;
    (void)argv;
    if (!self || !self->pack) return;
    if (!read_cvar(self, "ui_playerProfileSelected", name, sizeof(name)) || !profile_name(name)) return;
    if (!self->pack->profile_erase(self->pack->context, "profiles", "config.cfg", name)) return;
    if (read_cvar(self, "com_playerProfile", active, sizeof(active)) && strcmp(active, name) == 0)
        self->pack->set_cvar(self->pack->context, "com_playerProfile", "");
    self->pack->set_cvar(self->pack->context, "ui_playerProfileSelected", "");
    refresh_profiles(self);
    if (self->pack->save_config) self->pack->save_config(self->pack->context);
}

static void HELIX_HOST_CALL on_load(void* userdata, uint32_t argc, const char* const* argv) {
    Cod4Console* self = (Cod4Console*)userdata;
    char name[64];
    (void)argc;
    (void)argv;
    if (!self || !self->pack) return;
    if (!read_cvar(self, "ui_playerProfileSelected", name, sizeof(name)) || !profile_name(name)) return;
    memcpy(self->loaded, name, strlen(name) + 1);
    self->pack->profile_load(self->pack->context, "profiles", "config.cfg", name, "cod4_profile_loaded");
}

static int add_named(const hxPackService* pack, const char* name, hxPackCommandFn fn) {
    return pack->add_command(pack->context, name, &g_console, fn);
}

int cod4_register_console(const hxHostFacade* host) {
    const hxPackService* pack;
    if (!host || host->struct_size < offsetof(hxHostFacade, pack) + sizeof(host->pack)) return 1;
    pack = host->pack;
    if (!field_ready(pack, offsetof(hxPackService, add_command) + sizeof(pack->add_command)) ||
        !pack->add_command || !pack->get_cvar || !pack->set_cvar) return 1;
    g_console.pack = pack;
    g_console.loaded[0] = '\0';
    if (!add_named(pack, "setfromdvar", on_dvar)) return 0;
    if (!field_ready(pack, offsetof(hxPackService, save_config) + sizeof(pack->save_config)) ||
        !pack->define_cvar || !pack->set_feeder || !pack->archived_config || !pack->profile_list ||
        !pack->profile_create || !pack->profile_erase || !pack->profile_load || !pack->profile_set_active ||
        !pack->save_config) return 1;
    if (!add_named(pack, "cod4_profiles_refresh", on_refresh) ||
        !add_named(pack, "cod4_profile_create", on_create) ||
        !add_named(pack, "cod4_profile_delete", on_delete) ||
        !add_named(pack, "cod4_profile_load", on_load) ||
        !add_named(pack, "cod4_profile_loaded", on_loaded)) return 0;
    return 1;
}
