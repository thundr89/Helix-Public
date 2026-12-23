/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "hxbot_adapter.h"
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef HMODULE Library;
#else
#include <dlfcn.h>
#include <unistd.h>
typedef void* Library;
#endif

struct HxBotAdapter {
    Library library;
    hxBotModule* module;
    hxBotImports host;
    hxBotCombatImports combat;
    unsigned char attached[HX_BOT_MAX_AGENTS], pending[HX_BOT_MAX_AGENTS];
    HxBotFrame frames[HX_BOT_MAX_AGENTS];
};

static Library open_library(void) {
    char path[4096];
    const char* override = getenv("HELIX_HXBOT_MODULE");
    if (override && *override) {
#ifdef _WIN32
        return LoadLibraryA(override);
#else
        return dlopen(override, RTLD_LOCAL | RTLD_NOW);
#endif
    }
#ifdef _WIN32
    const size_t length = GetModuleFileNameA(NULL, path, sizeof(path));
    const char filename[] = "hxbot.dll";
    const char separator = '\\';
#else
    const ssize_t result = readlink("/proc/self/exe", path, sizeof(path) - 1);
    const size_t length = result > 0 ? (size_t)result : 0;
    const char filename[] = "hxbot.so";
    const char separator = '/';
#endif
    if (!length || length >= sizeof(path) - 1) return NULL;
    path[length] = 0;
    char* base = strrchr(path, separator);
    if (!base || (size_t)(base - path) + sizeof(filename) >= sizeof(path)) return NULL;
    memcpy(base + 1, filename, sizeof(filename));
#ifdef _WIN32
    return LoadLibraryA(path);
#else
    return dlopen(path, RTLD_LOCAL | RTLD_NOW);
#endif
}

static int32_t observe_move(void* context, uint32_t client, hxBotObservation* output) {
    HxBotAdapter* adapter = context;
    if (!adapter->pending[client]) return 0;
    *output = adapter->frames[client].movement;
    return 1;
}

static int32_t route_next(void* context, uint32_t client, const float feet[3],
                          const float goal[3], float waypoint[3]) {
    HxBotAdapter* adapter = context;
    (void)feet;
    if (!adapter->pending[client]) return 0;
    /* The game adapter already selected a reachable local waypoint. */
    memcpy(waypoint, goal, 3 * sizeof(float));
    return 1;
}

static void command_move(void* context, uint32_t client, const hxBotCommand* command) {
    HxBotAdapter* adapter = context;
    adapter->frames[client].move_result = *command;
}

static int32_t observe_combat(void* context, uint32_t client, hxBotCombatObservation* output) {
    HxBotAdapter* adapter = context;
    if (!adapter->pending[client]) return 0;
    *output = adapter->frames[client].combat;
    return 1;
}

static void command_combat(void* context, uint32_t client, const hxBotCombatCommand* command) {
    HxBotAdapter* adapter = context;
    adapter->frames[client].combat_result = *command;
}

HxBotAdapter* hxbot_adapter_open(void) {
    Library library = open_library();
    if (!library) return NULL;
    HxBotAdapter* adapter = calloc(1, sizeof(*adapter));
    if (!adapter) {
#ifdef _WIN32
        FreeLibrary(library);
#else
        dlclose(library);
#endif
        return NULL;
    }
    adapter->library = library;
    hxBotCreateFn create = NULL;
    hxBotSetCombatFn set_combat = NULL;
#ifdef _WIN32
    FARPROC create_symbol = GetProcAddress(library, HX_BOT_ENTRY);
    FARPROC combat_symbol = GetProcAddress(library, HX_BOT_COMBAT_ENTRY);
#else
    void* create_symbol = dlsym(library, HX_BOT_ENTRY);
    void* combat_symbol = dlsym(library, HX_BOT_COMBAT_ENTRY);
#endif
    memcpy(&create, &create_symbol, sizeof(create));
    memcpy(&set_combat, &combat_symbol, sizeof(set_combat));
    if (create && set_combat) {
        adapter->host = (hxBotImports){HX_BOT_ABI_VERSION, sizeof(adapter->host), adapter,
                                       observe_move, route_next, command_move};
        adapter->combat = (hxBotCombatImports){HX_BOT_COMBAT_VERSION, sizeof(adapter->combat), adapter,
                                               observe_combat, command_combat};
        adapter->module = create(&adapter->host);
        if (adapter->module && adapter->module->api_version == HX_BOT_ABI_VERSION &&
            adapter->module->struct_size >= sizeof(*adapter->module) &&
            adapter->module->attach && adapter->module->detach && adapter->module->tick &&
            set_combat(adapter->module, &adapter->combat)) return adapter;
    }
    hxbot_adapter_close(adapter);
    return NULL;
}

void hxbot_adapter_close(HxBotAdapter* adapter) {
    if (!adapter) return;
    if (adapter->module && adapter->module->struct_size >= sizeof(*adapter->module) &&
        adapter->module->destroy)
        adapter->module->destroy(adapter->module);
#ifdef _WIN32
    FreeLibrary(adapter->library);
#else
    dlclose(adapter->library);
#endif
    free(adapter);
}

void hxbot_adapter_detach(HxBotAdapter* adapter, unsigned client) {
    if (!adapter || client >= HX_BOT_MAX_AGENTS || !adapter->attached[client]) return;
    adapter->module->detach(adapter->module, client);
    adapter->attached[client] = adapter->pending[client] = 0;
}

void hxbot_adapter_begin(HxBotAdapter* adapter) {
    if (adapter) memset(adapter->pending, 0, sizeof(adapter->pending));
}

int hxbot_adapter_stage(HxBotAdapter* adapter, unsigned client, const HxBotFrame* input) {
    if (!adapter || client >= HX_BOT_MAX_AGENTS) return 0;
    if (!adapter->attached[client]) {
        const hxBotProfile profile = {sizeof(profile), 127.f, 8.f};
        if (!adapter->module->attach(adapter->module, client, &profile)) return 0;
        adapter->attached[client] = 1;
    }
    adapter->frames[client] = *input;
    adapter->pending[client] = 1;
    return 1;
}

int hxbot_adapter_tick(HxBotAdapter* adapter, int time_ms) {
    return adapter && adapter->module->tick(adapter->module, time_ms);
}

const HxBotFrame* hxbot_adapter_result(const HxBotAdapter* adapter, unsigned client) {
    if (!adapter || client >= HX_BOT_MAX_AGENTS || !adapter->pending[client]) return NULL;
    return &adapter->frames[client];
}
