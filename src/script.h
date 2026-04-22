#ifndef OAS_SCRIPT_H
#define OAS_SCRIPT_H

#include "common.h"

typedef struct Game Game;

/* Lifecycle */
bool        script_init       (void);
void        script_shutdown   (void);
void        script_set_game   (Game* g);
bool        script_load       (const char* path);    /* load and exec a .lua file */

/* Game hooks — called from game.c / main.c */
void        script_on_map_load          (Game* g, const char* map_name);
void        script_on_match_start       (Game* g);
void        script_on_match_end         (Game* g, int winner_slot, int winner_team);
void        script_on_tick              (Game* g, float dt);
void        script_on_player_connect    (Game* g, int slot);
void        script_on_player_disconnect (Game* g, int slot);
void        script_on_player_spawn      (Game* g, int slot);
void        script_on_player_death      (Game* g, int victim, int attacker, int weapon);
void        script_on_pickup            (Game* g, int slot, int kind);
int         script_on_damage            (Game* g, int victim, int attacker, int dmg, int weapon);
void        script_on_flag_taken        (Game* g, int slot, int team);
void        script_on_flag_captured     (Game* g, int slot, int team);

/* HUD hook — called from render.c each frame */
void        script_on_hud_draw          (Game* g, int sw, int sh, int local_slot);

/* Custom player model path (returns "" if none set) */
const char* script_get_player_model     (int slot);

#endif
