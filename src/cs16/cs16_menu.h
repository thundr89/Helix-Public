#ifndef CS16_MENU_H
#define CS16_MENU_H

typedef struct Cs16MenuHit {
    const char* buy;
    const char* close_menu;
    const char* open_menu;
} Cs16MenuHit;

/* page is the open menu name (buymenu, buy_pistols, ...). key is one token. */
int cs16_menu_key(const char* page, const char* key, Cs16MenuHit* out);

#endif
