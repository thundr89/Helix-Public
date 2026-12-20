/*
 * IW menuDef / itemDef records. Field names follow the menu text.
 * Copyright (C) 2026 Helix-Public contributors
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#ifndef IW_MENU_H
#define IW_MENU_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct IwMenuAction {
    char cmd[32];
    char arg1[128];
    char arg2[128];
    char arg3[512];
} IwMenuAction;

typedef struct IwMenuChoice {char label[256],value[128];} IwMenuChoice;

typedef struct IwMenuItem {
    char name[64];
    char type[64];
    IwMenuChoice* choices;int nchoices;
    int max_chars;
    char text[1024];
    char image[160];
    char textalign[32];
    char feeder[80];
    char ownerdraw[64];
    char cvar[64];
    char cvar_test[64];
    char show_cvar[64];
    char hide_cvar[64];
    char disable_cvar[64],enable_cvar[64];
    char group[64];
    float origin[2];
    int has_origin;
    float rect[4];
    int has_rect;
    float textscale;
    int has_textscale;
    float textalignx;
    float textaligny;
    int has_text_anchor;
    float range_default;
    float range_min;
    float range_max;
    int has_range;
    float forecolor[4];
    int has_forecolor;
    float backcolor[4];
    int has_backcolor;
    float focuscolor[4];
    int has_focuscolor;
    int decoration;
    int autowrapped;
    int visible;
    int has_visible;
    IwMenuAction* actions;
    int nactions;
    IwMenuAction* on_focus;
    int n_on_focus;
    IwMenuAction* on_leave;
    int n_on_leave;
} IwMenuItem;

typedef struct IwMenuKey {
    char key[16];
    IwMenuAction* actions;
    int count;
} IwMenuKey;

typedef struct IwMenu {
    char name[64];
    float rect[4];
    int has_rect;
    int fullscreen;
    int has_fullscreen;
    int visible;
    int has_visible;
    char background[160];
    float focuscolor[4];
    int has_focuscolor;
    IwMenuAction* on_open;
    int n_on_open;
    IwMenuAction* on_close;
    int n_on_close;
    IwMenuKey* keys;
    int nkeys;
    IwMenuAction* on_esc;
    int n_on_esc;
    IwMenuItem* items;
    int nitems;
} IwMenu;

typedef struct IwMenuFile {
    IwMenu* menus;
    int nmenus;
} IwMenuFile;

/* Returns 0 when the text has no menuDef. */
int iw_menu_read(const void* data, size_t size, IwMenuFile* out);
void iw_menu_free(IwMenuFile* file);

#ifdef __cplusplus
}
#endif

#endif /* IW_MENU_H */
