#include "iw/xanim.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

int main(void) {
    unsigned char bin[4] = {14, 0, 1, 2};
    const char* text = "ANIMATION\nVERSION 1\n";
    expect(iw_xanim_identify(text, strlen(text)) == IW_XANIM_TEXT, "text kind");
    expect(iw_xanim_identify(bin, sizeof(bin)) == IW_XANIM_BINARY, "binary kind");
    expect(iw_xanim_binary_version(bin, sizeof(bin)) == 14, "version 14");
    expect(iw_xanim_identify(bin, 1) == IW_XANIM_NONE, "short buffer");
    expect(iw_xanim_binary_version("XANIM", 5) == 0, "text has no binary version");
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
