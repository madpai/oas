#ifndef OAS_GAME_H
#define OAS_GAME_H

#include "common.h"

typedef struct Map Map;

typedef struct {
    Vector3 pos;
    int     value;
    float   timer;
} DmgNumber;

typedef struct KillLogEntry {
    char attacker[32];
    char victim[32];
    int  weapon;
    float time;
} KillLogEntry;

typedef struct Game {
    OasGamemode mode;
    uint32_t    tick;
    bool        is_host;
    bool        shutdown;
    bool        paused;

    OasEntity   ents[OAS_MAX_ENTITIES];
    int         ent_count;

    int         local_player_slot;
    OasCmd      local_cmd;

    Map*        map;
    char        map_name[64];

    int         score[OAS_MAX_PLAYERS];
    int         deaths[OAS_MAX_PLAYERS];
    int         team_score[3];           /* 0=neutral, 1=red, 2=blue */
    float       round_time;
    int         frag_limit;
    float       time_limit;

    /* CTF state */
    Vector3     flag_home[3];            /* base position for red (1) and blue (2) */
    int         flag_carrier[3];         /* player slot carrying each team's flag, -1 = not held */
    float       flag_return_timer[3];    /* if dropped, auto-returns after N seconds */
    int         flag_ent_slot[3];        /* entity index of the flag entity (-1 if none) */
    float       ctf_announce_timer;      /* >0 while showing "RED CAPTURED" etc */
    char        ctf_announce[64];

    /* Match end */
    bool        match_ended;             /* true when frag/capture limit reached */
    int         winner_slot;             /* -1 = team or no-winner */
    int         winner_team;             /* 0 = no team winner, 1 = red, 2 = blue */
    float       match_end_timer;         /* counts up from match end */
    int         matches_on_map;          /* how many matches played on current map */

    /* Chat */
    bool        chat_open;               /* input mode active */
    bool        chat_team_only;          /* true = team chat, false = global */
    char        chat_input[128];         /* being-typed message */
    int         chat_input_len;
    struct {
        char     text[160];              /* "Name: message" */
        float    time;                   /* fade timer (seconds) */
        uint8_t  team;                   /* team color: 1 = red, 2 = blue, 0 = neutral */
    } chat_log[8];
    int         chat_log_count;

    char        player_names[OAS_MAX_PLAYERS][32];
    uint8_t     player_teams[OAS_MAX_PLAYERS];
    bool        player_connected[OAS_MAX_PLAYERS];
    bool        player_is_bot[OAS_MAX_PLAYERS];

    /* Kill feed (client-side HUD) */
    KillLogEntry killlog[8];
    int          killlog_count;

    /* Hit feedback */
    float       hit_flash;   /* >0 for a few frames after dealing damage */
    float       pain_flash;  /* >0 for a few frames after taking damage */
    float       cam_shake;   /* unified shake magnitude, decays to 0 each tick */
    Vector2     last_hit_dir;   /* XZ world dir FROM attacker TOWARD local player (normalized) */
    float       last_hit_timer; /* fades directional indicator, counts down from 0.8 */

    /* Powerup timers (one per player slot) */
    float       quad_time[OAS_MAX_PLAYERS];    /* seconds of Quad Damage remaining */
    float       megahealth_decay[OAS_MAX_PLAYERS]; /* 150→100 HP decay, seconds left */

    /* Death info for the local player — drives the respawn screen */
    int         last_killer_slot;   /* -1 if none / suicide */
    int         last_killer_weapon; /* weapon slot used in the killing blow */

    /* Kill confirmation + streak */
    float       kill_confirm_timer;  /* >0 while showing frag label */
    int         kill_streak_count;   /* frags since last streak reset */
    float       kill_streak_timer;   /* resets streak after inactivity */

    /* Announcer */
    char        announcer_text[64];
    float       announcer_timer;     /* counts down from 2.5; drives HUD display */
    Color       announcer_color;
    int         multikill_count;     /* kills within the 3s multi-kill window */
    float       multikill_timer;     /* countdown; >0 = window open */
    bool        first_blood_done;    /* cleared each match restart */

    /* Floating damage numbers (local player as attacker) */
    DmgNumber   dmg_numbers[16];
    int         dmg_number_count;

    float       snap_timer;   /* counts down; emits [SNAP] on expiry */
} Game;

void   game_init           (Game* g, OasGamemode mode);
void   game_shutdown       (Game* g);
void   game_restart_match  (Game* g);

/* Chat */
void   game_chat_push(Game* g, const char* name, uint8_t team, const char* text);
void   game_chat_tick(Game* g, float dt);
void   game_tick           (Game* g);
void   game_load_map       (Game* g, const char* name);
int    game_add_bot        (Game* g);
int    game_add_player     (Game* g, const char* name);
void   game_remove_player  (Game* g, int slot);
void   game_apply_cmd      (Game* g, int slot, const OasCmd* cmd);
void   game_poll_input     (Game* g);   /* call every frame from main */
void   game_build_local_cmd(Game* g);
void   game_predict_local  (Game* g);
OasEntity* game_find_spawn (Game* g, int team);
OasEntity* game_player_entity(Game* g, int slot);
void   game_respawn_player (Game* g, int slot);
void   game_announce       (Game* g, const char* text, Color color, bool big);
void   game_damage_player  (Game* g, int victim, int attacker, int dmg, int weapon);
void   game_spawn_effect   (Game* g, Vector3 pos, float lifetime, int kind);
void   game_spawn_impact   (Game* g, Vector3 pos, int hit_flesh);

#endif
