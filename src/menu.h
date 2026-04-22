#ifndef OAS_MENU_H
#define OAS_MENU_H

#include "common.h"

typedef struct Game Game;

typedef enum {
    MENU_MAIN,
    MENU_SINGLEPLAYER,
    MENU_MULTIPLAYER,
    MENU_HOST,
    MENU_JOIN,
    MENU_SETTINGS,
    MENU_INGAME     /* no menu visible, in game */
} MenuScreen;

typedef enum {
    MENU_ACTION_NONE,
    MENU_ACTION_START_LOCAL,   /* singleplayer / offline bots */
    MENU_ACTION_HOST_SERVER,   /* host a multiplayer server */
    MENU_ACTION_JOIN_SERVER,   /* join by IP */
    MENU_ACTION_OPEN_SETTINGS, /* from pause menu, go to settings screen */
    MENU_ACTION_QUIT,
    MENU_ACTION_RETURN_TO_MENU,
    MENU_ACTION_OPEN_EDITOR
} MenuAction;

typedef struct MenuResult {
    MenuAction  action;
    OasGamemode mode;
    char        map[64];
    char        host[128];
    int         port;
    int         bots;
    int         bot_difficulty; /* 0=easy 1=medium 2=hard */
    int         frag_limit;     /* 0 = use default */
    char        script[128];    /* optional Lua script to load before match */
} MenuResult;

void menu_init(void);
MenuResult menu_update_and_draw(Game* g);
void menu_go_to(MenuScreen s);
MenuScreen menu_current(void);

/* Set by main.c before switching to MENU_SETTINGS from the pause menu.
 * When set, the Back button returns to gameplay instead of the main menu. */
extern bool g_settings_came_from_pause;

/* Pause menu — returns action while in-game */
MenuAction pause_menu_update(Game* g);

#endif
