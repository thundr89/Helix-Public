/*
 * IW sound-alias CSV → Helix sound-shader text.
 * Column names are the shared CoD1/CoD2 family table. A game supplies name
 * prefixes through IwSoundRules. A NULL rules pointer adds none of them.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef IW_SOUND_H
#define IW_SOUND_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IwSoundRules {
    const char* const* step_prefixes;
    int step_count;
    const char* const* voice_prefixes;
    int voice_count;
    float voice_max_dist;
} IwSoundRules;

typedef struct IwSoundAlias {
    char name[64];
    char file[96];
    char subtitle[128];
    char channel[24];
    char type[16];
    int sequence;
    float vol_min, vol_max;
    float pitch_min, pitch_max;
    float dist_min, dist_max;
    float probability;
    int looping;
} IwSoundAlias;

typedef struct IwSoundAliasFile {
    IwSoundAlias* aliases;
    int count;
} IwSoundAliasFile;

int iw_sound_is_wav(const void* data, size_t size);
int iw_sound_read_aliases(const void* data, size_t size, IwSoundAliasFile* out);
void iw_sound_free(IwSoundAliasFile* file);
int iw_sound_to_helix(const IwSoundAliasFile* aliases, const IwSoundRules* rules,
                      unsigned char** out_buf, unsigned int* out_size);
int iw_sound_csv_to_helix(const void* data, size_t size, const IwSoundRules* rules,
                          unsigned char** out_buf, unsigned int* out_size);

#ifdef __cplusplus
}
#endif

#endif /* IW_SOUND_H */
