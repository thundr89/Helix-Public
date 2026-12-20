#include "iw/bsp.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

int main(void) {
    unsigned char hdr[8 + 33 * 8];
    IwBspLump lumps[33];
    const IwBspRules cod1 = {59u, 33};
    const IwBspRules other = {4u, 39};
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "IBSP", 4);
    hdr[4] = 59;
    expect(iw_bsp_valid(hdr, sizeof(hdr), &cod1) == 1, "ibsp magic");
    expect(iw_bsp_valid(hdr, 4, &cod1) == 0, "short header");
    expect(iw_bsp_valid(hdr, sizeof(hdr), &other) == 0, "other version rejected");
    expect(iw_bsp_valid(hdr, 8, NULL) == 1, "ident without rules");
    expect(iw_bsp_read_lumps(hdr, sizeof(hdr), NULL, lumps, 33) == 0, "lumps need rules");
    hdr[8] = 72;
    hdr[12] = 16;
    hdr[13] = 1;
    expect(iw_bsp_read_lumps(hdr, sizeof(hdr), &cod1, lumps, 33) == 1, "lumps read");
    expect(lumps[0].length == 72 && lumps[0].offset == 272, "length then offset");
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
