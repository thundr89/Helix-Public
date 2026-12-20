#include "spr.h"

#include <stdlib.h>
#include <string.h>

static unsigned rd_u16(const unsigned char* p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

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

static int parse_single_frame(const unsigned char* data, size_t size, size_t* cursor,
                              unsigned* out_w, unsigned* out_h, const unsigned char** out_pix) {
    if (*cursor + 16u > size) return 0;
    unsigned fw = rd_u32(data + *cursor + 8);
    unsigned fh = rd_u32(data + *cursor + 12);
    *cursor += 16u;
    if (fw == 0 || fh == 0 || fw > 4096u || fh > 4096u) return 0;
    size_t npix = (size_t)fw * (size_t)fh;
    if (*cursor + npix > size) return 0;
    if (out_w) *out_w = fw;
    if (out_h) *out_h = fh;
    if (out_pix) *out_pix = data + *cursor;
    *cursor += npix;
    return 1;
}

int goldsrc_spr_to_dds(const unsigned char* data, size_t size,
                       int frame_index,
                       unsigned char** out_buf, unsigned int* out_size) {
    if (!data || size < 42u || !out_buf || !out_size) return 0;
    if (memcmp(data, "IDSP", 4) != 0) return 0;
    if (rd_u32(data + 4) != 2u) return 0;

    unsigned tex_format = rd_u32(data + 12);
    unsigned num_frames = rd_u32(data + 28);
    if (num_frames == 0 || num_frames > 4096u) return 0;

    unsigned pal_colors = rd_u16(data + 40);
    if (pal_colors == 0 || pal_colors > 256u) return 0;
    size_t pal_bytes = (size_t)pal_colors * 3u;
    if (42u + pal_bytes > size) return 0;

    unsigned char pal[256 * 3];
    memset(pal, 0, sizeof(pal));
    memcpy(pal, data + 42u, pal_bytes);

    int target = frame_index;
    if (target < 0) target = (int)(num_frames / 2u);
    if ((unsigned)target >= num_frames) target = (int)(num_frames - 1u);

    size_t cursor = 42u + pal_bytes;
    unsigned chosen_w = 0, chosen_h = 0;
    const unsigned char* chosen_pix = NULL;

    for (unsigned f = 0; f < num_frames; ++f) {
        if (cursor + 4u > size) return 0;
        unsigned group = rd_u32(data + cursor);
        cursor += 4u;
        if (group == 0u) {
            unsigned fw = 0, fh = 0;
            const unsigned char* pix = NULL;
            if (!parse_single_frame(data, size, &cursor, &fw, &fh, &pix)) return 0;
            if ((int)f == target) {
                chosen_w = fw;
                chosen_h = fh;
                chosen_pix = pix;
            }
        } else {
            if (cursor + 4u > size) return 0;
            unsigned count = rd_u32(data + cursor);
            cursor += 4u;
            if (count == 0u || count > 256u) return 0;
            if (cursor + (size_t)count * 4u > size) return 0;
            cursor += (size_t)count * 4u; /* frame intervals */
            for (unsigned g = 0; g < count; ++g) {
                unsigned fw = 0, fh = 0;
                const unsigned char* pix = NULL;
                if (!parse_single_frame(data, size, &cursor, &fw, &fh, &pix)) return 0;
                if ((int)f == target && g == 0u) {
                    chosen_w = fw;
                    chosen_h = fh;
                    chosen_pix = pix;
                }
            }
        }
    }

    if (!chosen_pix || chosen_w == 0 || chosen_h == 0) return 0;

    size_t pixels = (size_t)chosen_w * (size_t)chosen_h * 4u;
    unsigned char* dds = (unsigned char*)malloc(128u + pixels);
    if (!dds) return 0;
    memset(dds, 0, 128u + pixels);
    memcpy(dds, "DDS ", 4);
    wr_u32(dds + 4, 124);
    wr_u32(dds + 8, 0x0002100F);
    wr_u32(dds + 12, chosen_h);
    wr_u32(dds + 16, chosen_w);
    wr_u32(dds + 20, chosen_w * 4u);
    wr_u32(dds + 24, 1);
    wr_u32(dds + 28, 1);
    wr_u32(dds + 76, 32);
    wr_u32(dds + 80, 0x41);
    wr_u32(dds + 88, 32);
    wr_u32(dds + 92, 0x00FF0000);
    wr_u32(dds + 96, 0x0000FF00);
    wr_u32(dds + 100, 0x000000FF);
    wr_u32(dds + 104, 0xFF000000);
    wr_u32(dds + 108, 0x00001000u);

    unsigned char* dst = dds + 128u;
    size_t count = (size_t)chosen_w * (size_t)chosen_h;
    unsigned char base_r = pal[255 * 3 + 0];
    unsigned char base_g = pal[255 * 3 + 1];
    unsigned char base_b = pal[255 * 3 + 2];

    for (size_t i = 0; i < count; ++i) {
        unsigned char idx = chosen_pix[i];
        unsigned char r = pal[idx * 3 + 0];
        unsigned char g = pal[idx * 3 + 1];
        unsigned char b = pal[idx * 3 + 2];
        unsigned char a = 255u;

        switch (tex_format) {
        case 1u: /* SPR_ADDITIVE */
            a = r;
            if (g > a) a = g;
            if (b > a) a = b;
            break;
        case 2u: /* SPR_INDEXALPHA */
            r = base_r;
            g = base_g;
            b = base_b;
            a = idx;
            break;
        case 3u: /* SPR_ALPHTEST */
            if (idx == 255u || (r == 0u && g == 0u && b == 255u)) {
                r = g = b = a = 0u;
            }
            break;
        default: /* SPR_NORMAL */
            a = r;
            if (g > a) a = g;
            if (b > a) a = b;
            break;
        }

        dst[i * 4u + 0] = b;
        dst[i * 4u + 1] = g;
        dst[i * 4u + 2] = r;
        dst[i * 4u + 3] = a;
    }

    *out_buf = dds;
    *out_size = (unsigned)(128u + pixels);
    return 1;
}
