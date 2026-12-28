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
        const char *kind = NULL, *name = NULL, *module = "";
        int flags = 0, argc = in->b;
        switch (in->op) {
        case GSC_BUILTIN:
            kind = "builtin";
            name = p.strs + p.stroff[in->str];
            break;
        case GSC_METHOD: case GSC_NAMED_CALL:
            flags = in->op == GSC_METHOD ? 1 : in->str;
            kind = (flags & 1) ? "method" : "named";
            name = p.strs + p.stroff[in->a];
            /* Event output variables are arguments in the source. */
            for (int j=i+1; j<p.ncode && p.code[j].op==GSC_EVENT_ARG; ++j) ++argc;
            break;
        case GSC_THREAD: case GSC_ENTITY_THREAD:
        case GSC_CALL: case GSC_ENTITY_CALL: case GSC_FAR: case GSC_ENTITY_FAR:
            flags = (in->op == GSC_THREAD || in->op == GSC_ENTITY_THREAD) ? 2 : 0;
            if (in->op == GSC_ENTITY_CALL || in->op == GSC_ENTITY_THREAD || in->op == GSC_ENTITY_FAR)
                flags |= 1;
            if (in->str >= 0) {
                kind = "far";
                module = p.strs + p.stroff[in->a];
                name = p.strs + p.stroff[in->b];
                argc = in->str;
            } else {
                kind = "local";
                module = path;
                name = p.funcs[in->a].name;
            }
            break;
        case GSC_INDIRECT:
            flags = in->a; kind = "indirect"; name = "[[dynamic]]"; break;
        case GSC_WAIT: kind = "statement"; name = "wait"; argc = 1; break;
        case GSC_FRAME_END: kind = "statement"; name = "waittillframeend"; argc = 0; break;
        case GSC_CAST_INT: case GSC_CAST_FLOAT: case GSC_CAST_STRING: case GSC_CAST_BOOL:
            kind = "cast"; argc = 1;
            name = in->op == GSC_CAST_INT ? "int" : in->op == GSC_CAST_FLOAT ? "float" :
                   in->op == GSC_CAST_STRING ? "string" : "bool";
            break;
        default: continue;
        }
        printf("%s\t%s\t%d\t%s\t%u\t%u\t%d\t%d\t%s\n", kind, name, argc, path,
               in->line, in->column, flags & 1, (flags >> 1) & 1, module);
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
