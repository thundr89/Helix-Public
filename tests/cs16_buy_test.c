#include "cs16_weapon.h"
#include "cs16_menu.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/cs16/cgame.c"

static const char* test_inventory(hxCGEngine* eng, const char* key) {
    (void)eng;
    return strcmp(key, "ui_cs16_slot1") == 0 ? "sprites/hud/ak47" : "";
}

static void test_set_preview(hxCGEngine* eng, const char* key, const char* value) {
    (void)eng;
    (void)key;
    (void)value;
}

static void test_lastinv_selection_pulse(void) {
    hxCGImports imports = {0};
    Cs16CGame game = {0};
    imports.cvar_string = test_inventory;
    imports.cvar_set = test_set_preview;
    game.imp = &imports;
    game.pending = -1;

    assert(filter_buttons(&game, PRIMARY, PRIMARY, 0, 0) == PRIMARY);
    assert(game.pending == -1);
    assert(filter_buttons(&game, PRIMARY | FIRE, PRIMARY, 1, 0) == PRIMARY);
    assert(filter_buttons(&game, FIRE, 0, 2, 0) == 0);
    assert(filter_buttons(&game, 0, 0, 3, 0) == 0);

    // A physical slot key still opens the inventory preview.
    assert(filter_buttons(&game, PRIMARY, 0, 4, 0) == 0);
    assert(game.pending == 0);
    assert(filter_buttons(&game, FIRE, 0, 5, 0) == PRIMARY);
}

int main(void) {
    test_lastinv_selection_pulse();
    const Cs16Weapon* glock = cs16_weapon_find("glock18");
    assert(glock && strcmp(glock->id, "glock") == 0 && glock->cost == 400 && glock->slot == 1);
    assert(glock->mag == 20 && cs16_weapon_max_reserve(glock) == 60);
    const Cs16Weapon* awp = cs16_weapon_find("AWP");
    assert(awp && awp->cost == 4750 && awp->slot == 0 && awp->klass == CS16_CLASS_SNIPER);
    assert(awp->mag == 10 && cs16_weapon_max_reserve(awp) == 30);
    const Cs16Weapon* g3sg1 = cs16_weapon_find("d3au1");
    assert(g3sg1 && strcmp(g3sg1->id, "g3sg1") == 0 && g3sg1->cost == 5000 && g3sg1->klass == CS16_CLASS_SNIPER);
    assert(g3sg1->mag == 20 && cs16_weapon_max_reserve(g3sg1) == 60);
    const Cs16Weapon* sg550 = cs16_weapon_find("krieg550");
    assert(sg550 && strcmp(sg550->id, "sg550") == 0 && sg550->cost == 4200 && sg550->klass == CS16_CLASS_SNIPER);
    assert(sg550->mag == 30 && cs16_weapon_max_reserve(sg550) == 90);
    const Cs16Weapon* p90 = cs16_weapon_find("p90");
    assert(p90 && p90->mag == 50 && cs16_weapon_max_reserve(p90) == 150);
    const Cs16Weapon* flash = cs16_weapon_find("flash");
    assert(flash && strcmp(flash->id, "flashbang") == 0 && flash->nade == CS16_NADE_FLASH && flash->cost == 200);
    assert(cs16_weapon_max_reserve(flash) == 0);
    assert(cs16_weapon_find("vesthelm") == NULL);
    assert(strcmp(cs16_weapon_alias("slot4_2", 1), "ak47") == 0);
    assert(strcmp(cs16_weapon_alias("slot4_2", 2), "scout") == 0);
    assert(cs16_weapon_alias("glock", 1) == NULL);

    Cs16MenuHit hit;
    assert(cs16_menu_key("buymenu", "1", &hit));
    assert(hit.buy == NULL && strcmp(hit.close_menu, "buymenu") == 0 && strcmp(hit.open_menu, "buy_pistols") == 0);
    assert(cs16_menu_key("buy_pistols", "1", &hit));
    assert(strcmp(hit.buy, "glock") == 0 && strcmp(hit.close_menu, "buy_pistols") == 0 && hit.open_menu == NULL);
    assert(cs16_menu_key("buy_rifles", "5", &hit));
    assert(strcmp(hit.buy, "slot4_5") == 0);
    assert(cs16_menu_key("buy_equip", "6", &hit));
    assert(strcmp(hit.buy, "defuser") == 0);
    assert(cs16_menu_key("buymenu", "a", &hit) && strcmp(hit.buy, "autobuy") == 0);
    assert(!cs16_menu_key("buymenu", "z", &hit));

    printf("cs16 buy tests passed\n");
    return 0;
}
