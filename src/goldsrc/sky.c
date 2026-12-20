#include "sky.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

static const char* kFaceSuffix[6] = { "rt", "lf", "bk", "ft", "up", "dn" };

static void copy_lower(char* dst, size_t cap, const char* src, size_t length) {
    size_t n = length < cap - 1 ? length : cap - 1;
    for (size_t i = 0; i < n; ++i) dst[i] = (char)tolower((unsigned char)src[i]);
    dst[n] = '\0';
}

int goldsrc_sky_from_entities(const char* text, size_t length, const char* extension, GoldSrcSky* out) {
    if (!out) return 0;
    memset(out, 0, sizeof(*out));
    memcpy(out->name, "des", 4);
    if (!extension || !extension[0]) extension = ".tga";

    if (text && length > 0) {
        const char* p = text;
        const char* end = text + length;
        while (p < end && *p != '{') p++;
        const char* block_end = p;
        while (block_end < end && *block_end != '}') block_end++;
        const char* cur = p;
        while (cur < block_end) {
            while (cur < block_end && (*cur == ' ' || *cur == '\t' || *cur == '\r' || *cur == '\n')) cur++;
            if (cur >= block_end || *cur != '"') {
                if (cur < block_end) cur++;
                continue;
            }
            cur++;
            const char* key = cur;
            while (cur < block_end && *cur != '"') cur++;
            size_t key_len = (size_t)(cur - key);
            if (cur < block_end) cur++;
            while (cur < block_end && *cur != '"') cur++;
            if (cur >= block_end) break;
            cur++;
            const char* value = cur;
            while (cur < block_end && *cur != '"') cur++;
            size_t value_len = (size_t)(cur - value);
            if (cur < block_end) cur++;
            if (key_len == 7 && strncmp(key, "skyname", 7) == 0 && value_len > 0) {
                copy_lower(out->name, sizeof(out->name), value, value_len);
                break;
            }
        }
    }

    for (int i = 0; i < 6; ++i) {
        snprintf(out->face[i], sizeof(out->face[i]), "gfx/env/%s%s%s", out->name, kFaceSuffix[i], extension);
    }
    return 1;
}
