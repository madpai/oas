#ifndef OAS_PLAYER_H
#define OAS_PLAYER_H

#include "common.h"

typedef struct Game Game;
void player_move(Game* g, OasEntity* e, const OasCmd* cmd, float dt);

#endif
