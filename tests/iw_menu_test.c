#include "iw/menu.h"

#include <stdio.h>
#include <string.h>

static int g_fail;

static void expect(int ok, const char* text) {
    if (ok) return;
    fprintf(stderr, "fail: %s\n", text);
    g_fail++;
}

int main(void) {
    IwMenuFile file;
    const char* menu =
        "menuDef {\n"
        "  name \"main\"\n"
        "  itemDef {\n"
        "    name \"play\"\n"
        "    type ITEM_TYPE_BUTTON\n"
        "    action { open \"select\" ; setcvar \"g_gametype\" \"dm\" ; }\n"
        "  }\n"
        "}\n";
    memset(&file, 0, sizeof(file));
    expect(iw_menu_read("itemDef { name \"x\" }", 18, &file) == 0, "no menuDef");
    expect(iw_menu_read(menu, strlen(menu), &file) == 1, "menu");
    expect(file.nmenus == 1 && strcmp(file.menus[0].name, "main") == 0, "menu name");
    expect(file.menus[0].nitems == 1 && strcmp(file.menus[0].items[0].type, "ITEM_TYPE_BUTTON") == 0, "type button");
    expect(file.menus[0].items[0].nactions == 2 &&
           strcmp(file.menus[0].items[0].actions[0].cmd, "open") == 0 &&
           strcmp(file.menus[0].items[0].actions[0].arg1, "select") == 0, "open");
    expect(strcmp(file.menus[0].items[0].actions[1].cmd, "setcvar") == 0 &&
           strcmp(file.menus[0].items[0].actions[1].arg1, "g_gametype") == 0 &&
           strcmp(file.menus[0].items[0].actions[1].arg2, "dm") == 0, "setcvar");
    iw_menu_free(&file);
    if (g_fail) {
        fprintf(stderr, "%d failed\n", g_fail);
        return 1;
    }
    printf("ok\n");
    return 0;
}
