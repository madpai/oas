#ifndef OAS_WEAPONS_H
#define OAS_WEAPONS_H

#include "common.h"

typedef struct Game Game;

typedef enum { WPN_FIRE_HITSCAN, WPN_FIRE_PROJECTILE } WpnFireType;

typedef struct WeaponDef {
    char  name[32];
    uint8_t slot;
    WpnFireType fire_type;
    int     damage;
    float   rof;
    int     pellets;
    float   spread;
    float   proj_speed;
    float   proj_radius;
    int     ammo_per_shot;
    Color   tracer_color;
} WeaponDef;

void weapons_init     (Game* g);
void weapons_shutdown (Game* g);
int  weapons_register (Game* g, const WeaponDef* def);
const WeaponDef* weapons_get(const Game* g, int slot);
int  weapons_count    (const Game* g);
void weapons_fire     (Game* g, OasEntity* shooter, bool alt);
void weapons_tick     (Game* g, float dt);

#endif
