/* GPL-2.0-or-later. Offline compiler/linker probe. No scheduling or host simulation. */
#include "gsc/compile.h"
#include "gsc/linked.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int read_source(void *user, const char *path, char **text, size_t *size) {
    FILE *f;
    long len;
    (void)user;
    if (strstr(path, "..") || strchr(path, ':') || *path == '/' || *path == '\\') return 0;
    f = fopen(path, "rb");
    if (!f) return 0;
    if (fseek(f, 0, SEEK_END) || (len = ftell(f)) < 0 || len > 16777216) {
        fclose(f);
        return 0;
    }
    rewind(f);
    *text = malloc((size_t)len + 1);
    if (!*text || fread(*text, 1, len, f) != (size_t)len) {
        free(*text);
        *text = NULL;
        fclose(f);
        return 0;
    }
    fclose(f);
    (*text)[len] = 0;
    *size = (size_t)len;
    return 1;
}

static void error(void *user, const char *message) {
    fprintf(stderr, "%s: %s\n", (const char *)user, message);
}
static int never_call(void *user, int method, int receiver, const GscNativeValue *args,
                      int argc, GscNativeValue *out) {
    abort();
}
static int link_root(const char *path, const char *text, size_t size) {
    static const GscNativeBinding entries[] = {
#define COD_NATIVE(name, flags) {#name, flags, never_call, NULL},
#define COD_SPECIAL COD_NATIVE
#include "gsc/cod1_natives.inc"
#undef COD_SPECIAL
#undef COD_NATIVE
    };
    GscHost h = {0};
    GscRuntime *r;
    int ok;
    h.user = (void *)path;
    h.error = error;
    h.read_file = read_source;
    r = gsc_runtime_create_linked(&h, entries, sizeof(entries)/sizeof(*entries));
    if (!r) return 0;
    ok = gsc_runtime_add_source(r, path, text, size) &&
         gsc_runtime_require_entry(r, path, "main") && gsc_runtime_link(r);
    gsc_runtime_destroy(r);
    return ok;
}

static int inspect(const char *path, const char *text, size_t size) {
    GscProg p = {0};
    GscCompileDiagnostic d = {0};
    GscCompileOptions opt = {0};
    if (!gsc_compile_runtime_options(text, size, &p, &opt, &d)) {
        fprintf(stderr, "%s:%u:%u: %s\n", path, d.line, d.column, d.message);
        return 0;
    }
    for (int i = 0; i < p.ncode; ++i) {
        const GscIns *in = &p.code[i];
        if (in->op == GSC_BUILTIN) {
            /* Aliases intentionally share the same VM operation. */
            const char *name = NULL;
            switch (in->a) {
            case GSC_BU_GETAIARRAY: name = "getaiarray"; break;
            case GSC_BU_GETSPAWNERARRAY: name = "getspawnerarray"; break;
            case GSC_BU_GETNODEARRAY: name = "getnodearray"; break;
            case GSC_BU_GETVEHICLENODEARRAY: name = "getvehiclenodearray"; break;
            case GSC_BU_GETENTARRAY: name = "getentarray"; break;
            }
            if (name) printf("builtin\t%s\t%d\t%s\t%u\n", name, in->b, path, in->line);
        } else if (in->op == GSC_METHOD || in->op == GSC_NAMED_CALL)
            printf("%s\t%s\t%d\t%s\t%u\n", in->op == GSC_METHOD ? "method" : "named",
                   p.strs + p.stroff[in->a], in->b, path, in->line);
    }
    gsc_prog_free(&p);
    return 1;
}

int main(int argc, char **argv) {
    int failures = 0;
    if (argc < 3 || (strcmp(argv[1], "link") && strcmp(argv[1], "inspect"))) return 2;
    for (int i = 2; i < argc; ++i) {
        char *text = NULL;
        size_t size = 0;
        if (!read_source(NULL, argv[i], &text, &size)) {
            fprintf(stderr, "Cannot read %s\n", argv[i]);
            ++failures;
            continue;
        }
        if (!(argv[1][0] == 'l' ? link_root : inspect)(argv[i], text, size)) ++failures;
        free(text);
    }
    fprintf(stderr, "%s: %d files, %d failed\n", argv[1], argc-2, failures);
    return failures != 0;
}
