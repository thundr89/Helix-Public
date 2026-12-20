#include "cod4_settings.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void lower_copy(const char* in, char* out, size_t cap) {
    size_t i = 0;
    if (!in) in = "";
    for (; in[i] && i + 1 < cap; i++) {
        char c = in[i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        out[i] = c;
    }
    out[i] = '\0';
}

static int same_text(const char* a, const char* b) {
    return a && b && strcmp(a, b) == 0;
}

static const char* native_name(const char* name, char* buf, size_t cap) {
    lower_copy(name, buf, cap);
    if (same_text(buf, "r_aasamples")) return "r_msaa";
    if (same_text(buf, "snd_volume")) return "s_volume";
    if (same_text(buf, "snd_khz")) return "s_khz";
    return buf;
}

static int pack_get(const hxPackService* pack, const char* name, char** out) {
    char* buf = (char*)malloc(1024u * 1024u);
    if (!buf) return 0;
    if (!pack->get_cvar(pack->context, name, buf, 1024u * 1024u)) {
        free(buf);
        return 0;
    }
    *out = buf;
    return 1;
}

static int pack_set(const hxPackService* pack, const char* name, const char* value) {
    return pack->set_cvar(pack->context, name, value) ? 1 : 0;
}

static int full_int(const char* text, int* out) {
    char* end = NULL;
    long value;
    if (!text || !isdigit((unsigned char)text[0])) return 0;
    value = strtol(text, &end, 10);
    if (!end || *end || value < -2000000000L || value > 2000000000L) return 0;
    *out = (int)value;
    return 1;
}

static int video_size(const char* text, int* width, int* height) {
    const char* split;
    char left[32];
    size_t n;
    if (!text) return 0;
    split = strchr(text, 'x');
    if (!split) split = strchr(text, 'X');
    if (!split || split == text) return 0;
    n = (size_t)(split - text);
    if (n >= sizeof(left)) return 0;
    memcpy(left, text, n);
    left[n] = '\0';
    if (!full_int(left, width) || !full_int(split + 1, height)) return 0;
    return *width >= 320 && *width <= 16384 && *height >= 200 && *height <= 16384;
}

static int sample_count(const char* text, int* out) {
    if (!full_int(text, out)) return 0;
    return *out == 0 || *out == 1 || *out == 2 || *out == 4 || *out == 8;
}

int cod4_apply_dvar(const hxPackService* pack, const char* destination, const char* source) {
    char from_buf[64], to_buf[64], number[32];
    const char* from;
    const char* to;
    char* value = NULL;
    int ok = 0;
    int samples = 0;
    int source_aa, destination_aa;
    if (!pack || !pack->get_cvar || !pack->set_cvar || !destination || !source) return 0;
    from = native_name(source, from_buf, sizeof(from_buf));
    to = native_name(destination, to_buf, sizeof(to_buf));
    source_aa = same_text(from_buf, "r_aasamples");
    destination_aa = same_text(to_buf, "r_aasamples");
    if (same_text(from, "r_mode")) {
        char* width = NULL;
        char* height = NULL;
        int w = 0, h = 0;
        if (!pack_get(pack, "r_width", &width) || !pack_get(pack, "r_height", &height) ||
            !full_int(width, &w) || !full_int(height, &h)) {
            free(width);
            free(height);
            return 0;
        }
        snprintf(number, sizeof(number), "%dx%d", w, h);
        value = (char*)malloc(strlen(number) + 1);
        if (value) strcpy(value, number);
        free(width);
        free(height);
        if (!value) return 0;
    } else if (!pack_get(pack, from, &value)) {
        return 0;
    }
    if (same_text(to, "r_mode")) {
        int width = 0, height = 0;
        char* previous = NULL;
        char written[32];
        ok = video_size(value, &width, &height) && pack_get(pack, "r_width", &previous);
        if (ok) {
            snprintf(written, sizeof(written), "%d", width);
            ok = pack_set(pack, "r_width", written);
        }
        if (ok) {
            snprintf(written, sizeof(written), "%d", height);
            if (!pack_set(pack, "r_height", written)) {
                pack_set(pack, "r_width", previous);
                ok = 0;
            }
        }
        free(previous);
        free(value);
        return ok;
    }
    if (source_aa || destination_aa) {
        if (!sample_count(value, &samples)) {
            free(value);
            return 0;
        }
        if (source_aa && samples <= 1) {
            free(value);
            value = (char*)malloc(2);
            if (!value) return 0;
            strcpy(value, "1");
        }
        if (destination_aa && samples == 1) {
            free(value);
            value = (char*)malloc(2);
            if (!value) return 0;
            strcpy(value, "0");
        }
    }
    ok = pack_set(pack, to, value);
    free(value);
    return ok;
}
