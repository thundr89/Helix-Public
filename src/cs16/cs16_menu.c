#include "cs16_menu.h"
#include <ctype.h>
#include <string.h>

typedef struct Cs16MenuKey {
    const char* page;
    char key;
    const char* buy;
    const char* close_menu;
    const char* open_menu;
} Cs16MenuKey;

static const Cs16MenuKey kKeys[] = {
    { "buymenu", '1', NULL, "buymenu", "buy_pistols" },
    { "buymenu", '2', NULL, "buymenu", "buy_shotguns" },
    { "buymenu", '3', NULL, "buymenu", "buy_smgs" },
    { "buymenu", '4', NULL, "buymenu", "buy_rifles" },
    { "buymenu", '5', NULL, "buymenu", "buy_machineguns" },
    { "buymenu", '6', "primammo", "buymenu", NULL },
    { "buymenu", '7', "secammo", "buymenu", NULL },
    { "buymenu", '8', NULL, "buymenu", "buy_equip" },
    { "buymenu", ',', "primammo", NULL, NULL },
    { "buymenu", '.', "secammo", NULL, NULL },
    { "buymenu", 'a', "autobuy", "buymenu", NULL },
    { "buymenu", 'r', "rebuy", "buymenu", NULL },
    { "buymenu", '0', NULL, "buymenu", NULL },

    { "buy_pistols", '1', "glock", "buy_pistols", NULL },
    { "buy_pistols", '2', "usp", "buy_pistols", NULL },
    { "buy_pistols", '3', "p228", "buy_pistols", NULL },
    { "buy_pistols", '4', "deagle", "buy_pistols", NULL },
    { "buy_pistols", '5', "slot1_5", "buy_pistols", NULL },
    { "buy_pistols", '9', NULL, "buy_pistols", "buymenu" },
    { "buy_pistols", '0', NULL, "buy_pistols", NULL },
    { "buy_pistols", ',', "primammo", NULL, NULL },
    { "buy_pistols", '.', "secammo", NULL, NULL },

    { "buy_shotguns", '1', "m3", "buy_shotguns", NULL },
    { "buy_shotguns", '2', "xm1014", "buy_shotguns", NULL },
    { "buy_shotguns", '9', NULL, "buy_shotguns", "buymenu" },
    { "buy_shotguns", '0', NULL, "buy_shotguns", NULL },
    { "buy_shotguns", ',', "primammo", NULL, NULL },
    { "buy_shotguns", '.', "secammo", NULL, NULL },

    { "buy_smgs", '1', "slot3_1", "buy_smgs", NULL },
    { "buy_smgs", '2', "mp5", "buy_smgs", NULL },
    { "buy_smgs", '3', "ump45", "buy_smgs", NULL },
    { "buy_smgs", '4', "p90", "buy_smgs", NULL },
    { "buy_smgs", '9', NULL, "buy_smgs", "buymenu" },
    { "buy_smgs", '0', NULL, "buy_smgs", NULL },
    { "buy_smgs", ',', "primammo", NULL, NULL },
    { "buy_smgs", '.', "secammo", NULL, NULL },

    { "buy_rifles", '1', "slot4_1", "buy_rifles", NULL },
    { "buy_rifles", '2', "slot4_2", "buy_rifles", NULL },
    { "buy_rifles", '3', "slot4_3", "buy_rifles", NULL },
    { "buy_rifles", '4', "slot4_4", "buy_rifles", NULL },
    { "buy_rifles", '5', "slot4_5", "buy_rifles", NULL },
    { "buy_rifles", '6', "slot4_6", "buy_rifles", NULL },
    { "buy_rifles", '9', NULL, "buy_rifles", "buymenu" },
    { "buy_rifles", '0', NULL, "buy_rifles", NULL },
    { "buy_rifles", ',', "primammo", NULL, NULL },
    { "buy_rifles", '.', "secammo", NULL, NULL },

    { "buy_machineguns", '1', "m249", "buy_machineguns", NULL },
    { "buy_machineguns", '9', NULL, "buy_machineguns", "buymenu" },
    { "buy_machineguns", '0', NULL, "buy_machineguns", NULL },
    { "buy_machineguns", ',', "primammo", NULL, NULL },
    { "buy_machineguns", '.', "secammo", NULL, NULL },

    { "buy_equip", '1', "vest", "buy_equip", NULL },
    { "buy_equip", '2', "vesthelm", "buy_equip", NULL },
    { "buy_equip", '3', "flash", "buy_equip", NULL },
    { "buy_equip", '4', "hegren", "buy_equip", NULL },
    { "buy_equip", '5', "sgren", "buy_equip", NULL },
    { "buy_equip", '6', "defuser", "buy_equip", NULL },
    { "buy_equip", '9', NULL, "buy_equip", "buymenu" },
    { "buy_equip", '0', NULL, "buy_equip", NULL },
    { "buy_equip", ',', "primammo", NULL, NULL },
    { "buy_equip", '.', "secammo", NULL, NULL }
};

int cs16_menu_key(const char* page, const char* key, Cs16MenuHit* out) {
    if (!page || !key || !key[0] || key[1] || !out) return 0;
    char folded = (char)tolower((unsigned char)key[0]);
    for (int i = 0; i < (int)(sizeof(kKeys) / sizeof(kKeys[0])); ++i) {
        if (kKeys[i].key != folded || strcmp(page, kKeys[i].page) != 0) continue;
        out->buy = kKeys[i].buy;
        out->close_menu = kKeys[i].close_menu;
        out->open_menu = kKeys[i].open_menu;
        return 1;
    }
    return 0;
}
