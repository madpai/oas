#ifndef OAS_BOT_H
#define OAS_BOT_H

#include "common.h"

typedef struct Game Game;
OasCmd bot_think(Game* g, int slot);
void   bot_set_difficulty(int d);   /* 0=easy, 1=medium, 2=hard */
int    bot_get_difficulty(void);
void   bot_map_changed(void);       /* call when map is loaded/rotated */

#endif
