/* Temporary diagnostic: log unique unbound CoD4 GSC natives during boot. */
#include "helix/fs/iasset_plugin.h"
#include "gsc/compile.h"
#include "gsc/vm.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern hxAssetPlugin* helix_asset_plugin_create(void);

typedef struct Survey {
    hxAssetPlugin* assets;
    char names[256][64];
    int nnames;
    int errors;
} Survey;

static void error(void* user, const char* text) {
    Survey* s = (Survey*)user;
    if (s->errors++ < 12) fprintf(stderr, "%s\n", text);
}

static int read_script(void* user, const char* path, char** text, size_t* size) {
    Survey* s = (Survey*)user;
    unsigned char* raw = NULL;
    unsigned n = 0;
    char* copy;
    *text = NULL;
    *size = 0;
    if (!s->assets->read(s->assets, path, &raw, &n)) {
        fprintf(stderr, "missing asset: %s\n", path);
        return 0;
    }
    if (n > 1024u * 1024u) {
        s->assets->free_buf(s->assets, raw);
        return 0;
    }
    copy = (char*)malloc((size_t)n + 1);
    if (!copy) {
        s->assets->free_buf(s->assets, raw);
        return 0;
    }
    memcpy(copy, raw, n);
    copy[n] = 0;
    s->assets->free_buf(s->assets, raw);
    *text = copy;
    *size = n;
    return 1;
}

static const char* get_cvar(void* user, const char* name) {
    (void)user;
    if (!strcmp(name, "g_gametype")) return "dm";
    if (!strcmp(name, "mapname")) return "mp_backlot";
    if (!strcmp(name, "developer")) return "0";
    return "";
}

static void set_cvar(void* user, const char* name, const char* value) {
    (void)user;
    (void)name;
    (void)value;
}

static int native_call(void* user, const char* name, int has_receiver, int receiver,
                       const GscNativeValue* args, int argc, GscNativeValue* result) {
    Survey* s = (Survey*)user;
    int i;
    (void)has_receiver;
    (void)receiver;
    (void)args;
    (void)argc;
    if (result) memset(result, 0, sizeof(*result));
    for (i = 0; i < s->nnames; i++) {
        if (!_stricmp(s->names[i], name)) return 1;
    }
    if (s->nnames < 256) {
        snprintf(s->names[s->nnames], sizeof(s->names[0]), "%s", name);
        printf("unbound %s receiver=%d argc=%d\n", name, has_receiver, argc);
        s->nnames++;
    }
    return 1;
}

int main(int argc, char** argv) {
    Survey data;
    GscHost host;
    GscRuntime* runtime;
    char* source = NULL;
    size_t size = 0;
    int i;
    const char* root;
    const char* map_script = "maps/mp/mp_backlot.gsc";
    memset(&data, 0, sizeof(data));
    if (argc < 2) {
        fprintf(stderr, "usage: cod4_gsc_survey <retail-root> [map.gsc]\n");
        return 2;
    }
    root = argv[1];
    if (argc >= 3) map_script = argv[2];
    data.assets = helix_asset_plugin_create();
    if (!data.assets || !data.assets->open_dir(data.assets, root)) return 2;
    memset(&host, 0, sizeof(host));
    host.user = &data;
    host.read_file = read_script;
    host.get_cvar = get_cvar;
    host.set_cvar = set_cvar;
    host.error = error;
    host.native_call = native_call;
    runtime = gsc_runtime_create(&host);
    if (!runtime) return 2;
    if (read_script(&data, "maps/mp/gametypes/dm.gsc", &source, &size)) {
        gsc_runtime_start(runtime, "maps/mp/gametypes/dm.gsc", source, size, "main", -1);
        free(source);
        source = NULL;
    }
    if (read_script(&data, map_script, &source, &size)) {
        gsc_runtime_start(runtime, map_script, source, size, "main", -1);
        free(source);
    }
    gsc_runtime_start_gametype(runtime);
    for (i = 0; i < 40; i++) gsc_runtime_tick(runtime, i * 50, 200000);
    printf("unique_unbound=%d errors=%d threads=%d start=%d callback=%s\n",
           data.nnames, gsc_runtime_errors(runtime), gsc_runtime_threads(runtime),
           gsc_runtime_start_dispatched(runtime),
           gsc_runtime_level_function(runtime, "callbackPlayerConnect"));
    gsc_runtime_destroy(runtime);
    data.assets->destroy(data.assets);
    return 0;
}
