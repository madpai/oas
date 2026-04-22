#ifndef OAS_SOUND_H
#define OAS_SOUND_H

#include "common.h"

typedef enum {
    SND_NONE = 0,
    SND_PISTOL,
    SND_SHOTGUN,
    SND_ROCKET_FIRE,
    SND_ROCKET_EXPLODE,
    SND_RAIL_FIRE,
    SND_HIT,           /* bullet/hit impact */
    SND_PAIN,          /* local player took damage */
    SND_DEATH,
    SND_JUMP,
    SND_LAND,
    SND_PICKUP,
    SND_UI_CLICK,
    SND_UI_HOVER,
    SND_DOUBLE_JUMP,
    SND_FOOTSTEP,       /* boot-on-concrete thud */
    SND_WEAPON_SWITCH,  /* mechanical click on weapon change */
    SND_MACHINEGUN,     /* rapid metallic crack */
    SND_QUAD_PICKUP,    /* rising electrical whine — power surge */
    SND_MEGA_PICKUP,    /* deep resonant pulse — health surge */
    SND_KILL_CONFIRM,   /* clean high-pitched ding — you scored a kill */
    SND_ANNOUNCER,      /* mid-tier announcement: spree, double-kill (quad whine placeholder) */
    SND_ANNOUNCER_BIG,  /* major announcement: GODLIKE, FIGHT! (mega pulse placeholder) */
    SND_COUNT
} SoundId;

void snd_init(void);
void snd_shutdown(void);
void snd_tick(void);            /* call every frame — drives music streaming */
void snd_music_start(void);
void snd_music_stop(void);

/* 2D sound — plays at full volume, centered. Use for first-person actions
 * (your own gun, your own pain sound, UI clicks). */
void snd_play(SoundId id);

/* Positional sound — attenuated and panned based on where the sound is
 * relative to the listener. Use for remote events (other players firing,
 * distant explosions, bot deaths). */
void snd_play_at(SoundId id, Vector3 source,
                 Vector3 listener_pos, float listener_yaw);

/* Set master volume. 0..1. Pulled from settings. */
void snd_set_master_volume(float v);

#endif
