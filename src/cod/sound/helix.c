/*
 * CoD1 sound-alias rules and gameplay shader append.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#include "sound/helix.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const IwSoundRules* cod_sound_rules(void) {
    static const char* steps[] = {"step_"};
    static const char* voices[] = {"american_", "british_", "russian_", "german_"};
    static const IwSoundRules rules = {steps, 1, voices, 4, 900.f};
    return &rules;
}

int sound_read_is_wav(const void* data, size_t size) {
    return iw_sound_is_wav(data, size);
}

int sound_read_aliases(const void* data, size_t size, SoundAliasFile* out) {
    return iw_sound_read_aliases(data, size, out);
}

void sound_read_free(SoundAliasFile* file) {
    iw_sound_free(file);
}

int sound_to_helix(const SoundAliasFile* aliases,
                   unsigned char** out_buf, unsigned int* out_size) {
    return iw_sound_to_helix(aliases, cod_sound_rules(), out_buf, out_size);
}

int sound_csv_to_helix(const void* data, size_t size,
                       unsigned char** out_buf, unsigned int* out_size) {
    return iw_sound_csv_to_helix(data, size, cod_sound_rules(), out_buf, out_size);
}

int sound_append_gameplay(const CodArchive* ar, unsigned char** buf, unsigned int* size) {
    static const char* files[] = {
        "sound/weapons/bar/bar_01.wav",
        "sound/weapons/m1garand/m1garand_01.wav",
    };
    static const char* shaders[] = {"weapon/mg", "weapon/sg"};
    int i;
    if (!ar || !buf || !*buf || !size) return 0;
    for (i = 0; i < 2; i++) {
        char marker[64];
        char line[256];
        size_t extra;
        unsigned char* grown;
        if (!cod_archive_contains(ar, files[i])) continue;
        snprintf(marker, sizeof(marker), "sound \"%s\"", shaders[i]);
        if (strstr((const char*)*buf, marker)) continue;
        snprintf(line, sizeof(line),
                 "sound \"%s\" {\n  file \"%s\"\n  volume 1\n  min_dist 24\n  max_dist 900\n  looping 0\n}\n",
                 shaders[i], files[i]);
        extra = strlen(line);
        grown = (unsigned char*)realloc(*buf, (size_t)(*size) + extra + 1);
        if (!grown) return 0;
        memcpy(grown + *size, line, extra + 1);
        *buf = grown;
        *size += (unsigned int)extra;
    }
    return 1;
}
