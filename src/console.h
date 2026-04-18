#ifndef OAS_CONSOLE_H
#define OAS_CONSOLE_H

#include "common.h"

typedef struct Game Game;

void console_init(void);
void console_shutdown(void);

/* Call every frame. Handles ~ key to open/close, GetCharPressed for input,
 * Enter to execute, Escape to close. Movement should be suppressed while
 * console_is_open() is true (same pattern as chat_open). */
void console_poll(Game* g);
bool console_is_open(void);

/* Render the console panel when open. Call after HUD, before match-end. */
void console_render(void);

/* Execute a string command directly (from launch args or scripts). */
void console_exec(Game* g, const char* line);

/* Cheat state accessors (used by game.c and player.c). */
bool console_god_mode(void);
bool console_noclip_mode(void);

#endif
