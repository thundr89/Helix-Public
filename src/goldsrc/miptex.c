#include "miptex.h"
#include <ctype.h>

#include <stdlib.h>
#include <string.h>

static unsigned rd_u32(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) |
           ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static void wr_u32(unsigned char* p, unsigned v) {
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned level_dim(unsigned full, int level) {
    unsigned d = full >> level;
    return d ? d : 1u;
}

/* Decode one indexed level into BGRA and dilate color into transparent texels. */
static void decode_level(const unsigned char* src, unsigned w, unsigned h,
                         const unsigned char* pal, int has_alpha, int legacy_blue,
                         unsigned char* dst) {
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            unsigned char idx = src[y * w + x];
            unsigned char* px = dst + ((size_t)y * w + x) * 4u;
            px[0] = pal[idx * 3 + 2];
            px[1] = pal[idx * 3 + 1];
            px[2] = pal[idx * 3 + 0];
            int transparent = has_alpha && (idx == 255 ||
                (legacy_blue && px[0] == 255 && px[1] == 0 && px[2] == 0));
            px[3] = transparent ? 0 : 255;
        }
    }
    if (!has_alpha) return;
    for (unsigned y = 0; y < h; ++y) {
        for (unsigned x = 0; x < w; ++x) {
            unsigned char* px = dst + ((size_t)y * w + x) * 4u;
            if (px[3] != 0) continue;
            for (int dy = -1; dy <= 1 && px[3] == 0; ++dy) {
                for (int dx = -1; dx <= 1 && px[3] == 0; ++dx) {
                    if (!dx && !dy) continue;
                    int nx = (int)x + dx;
                    int ny = (int)y + dy;
                    if (nx < 0 || ny < 0 || nx >= (int)w || ny >= (int)h) continue;
                    unsigned char* n = dst + ((size_t)ny * w + (unsigned)nx) * 4u;
                    if (n[3] == 0) continue;
                    px[0] = n[0];
                    px[1] = n[1];
                    px[2] = n[2];
                }
            }
        }
    }
}

int goldsrc_miptex_to_dds(const unsigned char* lump, size_t lump_size,
                          const char* tex_name,
                          unsigned char** out_buf, unsigned int* out_size) {
    if (!lump || lump_size < 40 || !out_buf || !out_size) return 0;
    unsigned w = rd_u32(lump + 16);
    unsigned h = rd_u32(lump + 20);
    if (!w || !h || w > 4096 || h > 4096) return 0;

    unsigned offsets[4];
    unsigned dims_w[4];
    unsigned dims_h[4];
    int count = 0;
    unsigned prev_w = 0;
    unsigned prev_h = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned lw = level_dim(w, i);
        unsigned lh = level_dim(h, i);
        if (i > 0 && prev_w == 1 && prev_h == 1) break;
        if (i > 0 && (lw != (prev_w / 2u ? prev_w / 2u : 1u) ||
                      lh != (prev_h / 2u ? prev_h / 2u : 1u))) break;
        unsigned ofs = rd_u32(lump + 24 + (size_t)i * 4u);
        size_t need = (size_t)ofs + (size_t)lw * lh;
        /* A zero offset, or a level that does not fit, ends the chain.
           The full image still loads from the levels that are present. */
        if (i > 0 && (ofs == 0 || need > lump_size)) break;
        if (need > lump_size) return 0;
        offsets[i] = ofs;
        dims_w[i] = lw;
        dims_h[i] = lh;
        prev_w = lw;
        prev_h = lh;
        count = i + 1;
    }
    if (count < 1) return 0;

    /* The palette always sits after the fourth stored image, even when a
       later image is not copied into the DDS. */
    unsigned mip3 = rd_u32(lump + 36);
    unsigned mip3w = level_dim(w, 3);
    unsigned mip3h = level_dim(h, 3);
    size_t pal_at = (size_t)mip3 + (size_t)mip3w * mip3h + 2u;
    if (pal_at + 768u > lump_size) return 0;
    const unsigned char* pal = lump + pal_at;

    const int masked_name = goldsrc_miptex_is_masked(tex_name);
    int has_alpha = masked_name ||
                    (pal[255 * 3] == 0 && pal[255 * 3 + 1] == 0 && pal[255 * 3 + 2] == 255);

    size_t pixels = 0;
    for (int i = 0; i < count; ++i)
        pixels += (size_t)dims_w[i] * dims_h[i] * 4u;
    unsigned char* dds = (unsigned char*)malloc(128u + pixels);
    if (!dds) return 0;
    memset(dds, 0, 128u + pixels);
    memcpy(dds, "DDS ", 4);
    wr_u32(dds + 4, 124);
    wr_u32(dds + 8, 0x0002100F);          /* caps, size, pitch, pixel format, mip count */
    wr_u32(dds + 12, h);
    wr_u32(dds + 16, w);
    wr_u32(dds + 20, w * 4u);
    wr_u32(dds + 24, 1);
    wr_u32(dds + 28, (unsigned)count);
    wr_u32(dds + 76, 32);
    wr_u32(dds + 80, 0x41);               /* RGB + alpha */
    wr_u32(dds + 88, 32);
    wr_u32(dds + 92, 0x00FF0000);
    wr_u32(dds + 96, 0x0000FF00);
    wr_u32(dds + 100, 0x000000FF);
    wr_u32(dds + 104, 0xFF000000);
    wr_u32(dds + 108, count > 1 ? 0x00401008u : 0x00001000u);

    size_t at = 128;
    for (int i = 0; i < count; ++i) {
        decode_level(lump + offsets[i], dims_w[i], dims_h[i], pal, has_alpha, !masked_name, dds + at);
        at += (size_t)dims_w[i] * dims_h[i] * 4u;
    }
    *out_buf = dds;
    *out_size = (unsigned)(128u + pixels);
    return 1;
}

void goldsrc_miptex_key(const char* in, char* out, size_t cap) {
    size_t j = 0;
    for (size_t i = 0; in[i] && j + 1 < cap; ++i) {
        unsigned char uc = (unsigned char)in[i];
        char c = (char)tolower(uc);
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) c = '_';
        out[j++] = c;
    }
    out[j] = '\0';
}
