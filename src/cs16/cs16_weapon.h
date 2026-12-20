#ifndef CS16_WEAPON_H
#define CS16_WEAPON_H

enum {
    CS16_CLASS_PISTOL = 1,
    CS16_CLASS_SHOTGUN,
    CS16_CLASS_SMG,
    CS16_CLASS_RIFLE,
    CS16_CLASS_SNIPER,
    CS16_CLASS_HEAVY,
    CS16_CLASS_GRENADE
};

enum {
    CS16_NADE_NONE = 0,
    CS16_NADE_FLASH,
    CS16_NADE_SMOKE,
    CS16_NADE_HE
};

typedef struct Cs16Weapon {
    const char* id;
    int cost;
    int slot;
    int klass;
    int nade;
    int mag;
} Cs16Weapon;

const Cs16Weapon* cs16_weapon_find(const char* name);
/* Max reserve ammo: 3 spare magazines for firearms (1 in weapon + 3 reserve), 0 for grenades. */
int cs16_weapon_max_reserve(const Cs16Weapon* weapon);
/* Team 1 is the terrorist column. Any other team uses the CT column.
 * A name that is not a slot alias returns NULL. */
const char* cs16_weapon_alias(const char* name, int team);

#endif
