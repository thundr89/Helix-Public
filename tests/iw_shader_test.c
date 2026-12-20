#include "iw/shader.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

static const IwShaderRules* cod_rules(void) {
    static const char* parms[] = {
        "nodraw", "caulk", "hint", "skip", "clusterportal", "areaportal", "portal"
    };
    static const IwShaderRules rules = {parms, 7};
    return &rules;
}

int main(void) {
    IwShaderFile file;
    const char* sky = "textures/sky/test { surfaceparm sky skyParms env/native 512 - }";
    const char* hidden = "textures/common/nodraw { surfaceparm nodraw }";
    const char* area = "textures/common/area { surfaceparm areaportal }";
    memset(&file, 0, sizeof(file));
    expect(iw_shader_read(sky, strlen(sky), cod_rules(), &file), "sky shader parses");
    expect(file.count == 1 && !strcmp(file.shaders[0].skybox, "env/native"), "native skyParms base retained");
    iw_shader_free(&file);
    expect(iw_shader_read(hidden, strlen(hidden), cod_rules(), &file) && file.shaders[0].invisible == 1, "rules mark nodraw");
    iw_shader_free(&file);
    expect(iw_shader_read(hidden, strlen(hidden), NULL, &file) && file.count == 1 && file.shaders[0].invisible == 0,
           "no rules, nodraw visible");
    iw_shader_free(&file);
    expect(iw_shader_read(area, strlen(area), cod_rules(), &file) && file.shaders[0].invisible == 1, "areaportal stays hidden");
    iw_shader_free(&file);
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
