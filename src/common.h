#ifndef OAS_COMMON_H
#define OAS_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#include "raylib.h"
#include "raymath.h"

/* Versioning */
#define OAS_VERSION "1.0.0"
#define OAS_PROTOCOL_VERSION 1

/* Simulation */
#define OAS_TICK_HZ          60
#define OAS_TICK_DT          (1.0f / (float)OAS_TICK_HZ)
#define OAS_MAX_PLAYERS      16
#define OAS_MAX_ENTITIES     2048
#define OAS_MAX_WEAPONS      16
#define OAS_SNAPSHOT_HZ      20
#define OAS_DEFAULT_PORT     27960

/* Movement (Quake-ish tuning) */
#define OAS_PLAYER_RADIUS    0.35f
#define OAS_PLAYER_HEIGHT    1.80f
#define OAS_EYE_HEIGHT       1.65f
#define OAS_CROUCH_HEIGHT    1.10f
#define OAS_GRAVITY          22.0f
#define OAS_JUMP_VELOCITY    8.5f
#define OAS_GROUND_ACCEL     80.0f
#define OAS_AIR_ACCEL        15.0f
#define OAS_GROUND_FRICTION  6.0f
#define OAS_MAX_GROUND_SPEED 6.0f
#define OAS_MAX_AIR_SPEED    1.2f
#define OAS_STOP_SPEED       2.0f

/* Match rotation: how many matches on one map before rotating to the next */
#define OAS_MATCHES_PER_MAP  2

/* Gamemodes — Arena is classic free-for-all deathmatch */
typedef enum {
    OAS_MODE_ARENA = 0,     /* Free-for-all deathmatch */
    OAS_MODE_TDM,           /* Team deathmatch — red vs blue */
    OAS_MODE_CTF,           /* Capture the flag — red vs blue with flags */
    OAS_MODE_SANDBOX,       /* No scoring, just play */
    OAS_MODE_COUNT
} OasGamemode;

/* Entity types */
typedef enum {
    ENT_NONE = 0,
    ENT_PLAYER,
    ENT_PROJECTILE,
    ENT_PICKUP,
    ENT_SPAWN,
    ENT_EFFECT,     /* short-lived visual: muzzle flash, explosion */
    ENT_FLAG,       /* CTF flag (team 1 = red, team 2 = blue) */
    ENT_COUNT
} OasEntityType;

/* Flag states stored in flag entity's `flags` field (re-uses generic flag bits) */
#define EF_FLAG_AT_BASE  (1u << 6)
#define EF_FLAG_CARRIED  (1u << 7)
#define EF_FLAG_DROPPED  (1u << 8)

/* Pickup kinds (stored in entity.team field) */
#define PICKUP_ARMOR     1
#define PICKUP_HEALTH    2
#define PICKUP_ROCKETS   3
#define PICKUP_RAILS     4
#define PICKUP_SHELLS    5
#define PICKUP_MG_AMMO   6
#define PICKUP_QUAD      7   /* quad damage: 4x for 30s */
#define PICKUP_MEGAHEALTH 8  /* instant 150 HP, decays to 100 over time */

/* Entity flag bits */
#define EF_ON_GROUND   (1u << 0)
#define EF_CROUCHING   (1u << 1)
#define EF_FIRING      (1u << 2)
#define EF_JUST_FIRED  (1u << 3)
#define EF_DEAD        (1u << 4)
#define EF_PICKED_UP   (1u << 5)
#define EF_AIR_JUMPED  (1u << 9)  /* double jump has been used this airborne phase */

typedef struct {
    uint16_t id;
    uint8_t  type;
    uint8_t  owner;
    uint8_t  active;
    uint8_t  weapon;
    uint8_t  team;
    uint8_t  pad_;

    Vector3  pos;
    Vector3  vel;
    float    yaw;
    float    pitch;

    int16_t  health;
    int16_t  armor;
    uint16_t ammo[OAS_MAX_WEAPONS];

    float    lifetime;
    float    respawn_timer;
    float    fire_anim;     /* counts down — drives muzzle flash */
    float    spawn_protect; /* seconds of spawn invulnerability remaining */
    uint16_t flags;
} OasEntity;

/* Input command */
typedef struct {
    uint32_t tick;
    float    forward;
    float    strafe;
    float    yaw;
    float    pitch;
    uint16_t buttons;
    uint8_t  weapon_select;
} OasCmd;

#define CMD_JUMP     (1u << 0)
#define CMD_FIRE     (1u << 1)
#define CMD_ALT_FIRE (1u << 2)
#define CMD_CROUCH   (1u << 3)
#define CMD_USE      (1u << 4)

static inline float oas_clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

#endif
