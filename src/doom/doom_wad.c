#include "doom_wad.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int dw_strcasecmp(const char* a, const char* b) {
    while (*a && *b) {
        int ca = tolower((unsigned char)*a);
        int cb = tolower((unsigned char)*b);
        if (ca != cb) return ca - cb;
        a++; b++;
    }
    return tolower((unsigned char)*a) - tolower((unsigned char)*b);
}

DoomWad* doom_wad_open(const char* path) {
    WadFile* archive = wad_open_file(path);
    if (!archive) return NULL;
    DoomWad* w = (DoomWad*)calloc(1, sizeof(*w));
    if (w && !wad_take_wad1(archive, &w->data, &w->size, &w->lumps, &w->num_lumps)) {
        free(w);
        w = NULL;
    }
    wad_close(archive);
    return w;
}

void doom_wad_close(DoomWad* w) {
    if (!w) return;
    free(w->lumps);
    free(w->data);
    free(w);
}

int doom_wad_find_lump(const DoomWad* w, const char* name, int start_idx) {
    if (!w || !name) return -1;
    if (start_idx < 0) start_idx = 0;
    for (unsigned int i = (unsigned int)start_idx; i < w->num_lumps; ++i) {
        if (dw_strcasecmp(w->lumps[i].name, name) == 0) return (int)i;
    }
    return -1;
}

const unsigned char* doom_wad_lump_ptr(const DoomWad* w, int idx, unsigned int* out_size) {
    if (!w || idx < 0 || (unsigned int)idx >= w->num_lumps) return NULL;
    const DoomLump* l = &w->lumps[idx];
    if ((size_t)l->filepos + (size_t)l->size > w->size) return NULL;
    if (out_size) *out_size = l->size;
    return w->data + l->filepos;
}
