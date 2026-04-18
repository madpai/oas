#ifndef OAS_RENDER_H
#define OAS_RENDER_H

#include "common.h"

typedef struct Game Game;
void render_init(void);
void render_shutdown(void);
void render_world(const Game* g, float alpha);
void render_hud(const Game* g);
void render_scoreboard(const Game* g);
void render_debug_overlay(const Game* g, float mouse_dx, float mouse_dy);
void render_pause_menu(const Game* g, int selected);

#endif
