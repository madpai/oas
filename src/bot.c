#include "bot.h"
#include "game.h"
#include "map.h"

#define BOT_MAX_WP       48
#define BOT_PATH_INTERVAL 1.5f

typedef enum {
    BOT_ROLE_NONE = 0,   /* FFA / TDM — no special CTF role */
    BOT_ROLE_ATTACKER,   /* CTF: go take the enemy flag */
    BOT_ROLE_DEFENDER,   /* CTF: guard own flag / return if dropped */
} BotRole;

typedef struct {
    Vector3 waypoints[BOT_MAX_WP];
    int     wp_count;
    int     wp_idx;
    float   path_timer;
    float   aim_yaw;
    float   aim_pitch;
    bool    aim_init;
    float   reaction_timer;
    int     last_target_slot;
    Vector3 last_target_pos;
    float   strafe_dir;          /* +1 or -1 — perpendicular dodge direction */
    float   strafe_change_timer; /* time until we flip strafe direction */
    /* Stuck detection */
    Vector3 last_move_pos;       /* position at last check interval */
    float   stuck_check_timer;   /* counts down; fires check when <= 0 */
    float   unstuck_timer;       /* > 0 while running escape maneuver */
    float   unstuck_yaw;         /* heading to aim during escape */
    /* CTF */
    BotRole role;                /* assigned once per spawn, re-evaluated if flag state changes */
} BotState;

static BotState g_bot_states[OAS_MAX_PLAYERS];
static bool     g_bot_states_init = false;
static int      g_bot_difficulty  = 1;   /* 0=easy 1=medium 2=hard */

typedef struct { float aim_speed; float noise; float react; } BotDiff;
static const BotDiff DIFF[3] = {
    { 2.0f, 0.12f,  0.80f },   /* easy   */
    { 5.5f, 0.022f, 0.18f },   /* medium */
    { 9.0f, 0.008f, 0.08f },   /* hard   */
};

void bot_set_difficulty(int d) {
    if (d < 0) d = 0;
    if (d > 2) d = 2;
    g_bot_difficulty = d;
}
int bot_get_difficulty(void) { return g_bot_difficulty; }

void bot_map_changed(void) {
    memset(g_bot_states, 0, sizeof(g_bot_states));
    for (int i = 0; i < OAS_MAX_PLAYERS; i++)
        g_bot_states[i].last_target_slot = -1;
    /* Leave g_bot_states_init true — arrays are now freshly zeroed */
}

static float pickup_desire(const OasEntity* bot, const OasEntity* p) {
    if (!(p->active) || p->type != ENT_PICKUP) return 0.0f;
    if (p->flags & EF_PICKED_UP) return 0.0f;
    switch (p->team) {
        case PICKUP_ARMOR:      return 60.0f - (float)bot->armor  * 0.5f;
        case PICKUP_HEALTH:     return 80.0f - (float)bot->health * 0.8f;
        case PICKUP_ROCKETS:    return (bot->ammo[2] == 0 ? 55.0f : 30.0f) - (float)bot->ammo[2] * 1.5f;
        case PICKUP_RAILS:      return (bot->ammo[3] == 0 ? 48.0f : 25.0f) - (float)bot->ammo[3] * 3.0f;
        case PICKUP_SHELLS:     return (bot->ammo[1] == 0 ? 45.0f : 20.0f) - (float)bot->ammo[1] * 1.0f;
        case PICKUP_MG_AMMO:    return (bot->ammo[4] == 0 ? 40.0f : 18.0f) - (float)bot->ammo[4] * 0.4f;
        case PICKUP_QUAD:       return 55.0f;  /* always very desirable */
        case PICKUP_MEGAHEALTH: return 70.0f - (float)bot->health * 0.5f;
    }
    return 0.0f;
}

static OasEntity* nearest_threat(const Game* g, const OasEntity* me, float search_radius) {
    OasEntity* threat = NULL;
    float best_score = 1e9f;
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = (OasEntity*)&g->ents[i];
        if (!e->active || e->type != ENT_PROJECTILE) continue;
        if (e->owner == me->owner) continue;
        Vector3 to = Vector3Subtract(me->pos, e->pos);
        float d = Vector3Length(to);
        if (d > search_radius) continue;
        Vector3 vel_dir = e->vel;
        float vlen = Vector3Length(vel_dir);
        if (vlen < 0.001f) continue;
        vel_dir = Vector3Scale(vel_dir, 1.0f / vlen);
        Vector3 to_us = d > 0.001f ? Vector3Scale(to, 1.0f / d) : (Vector3){0,0,0};
        float align = Vector3DotProduct(vel_dir, to_us);
        if (align < 0.4f) continue;
        float score = d - align * 5.0f;
        if (score < best_score) { best_score = score; threat = e; }
    }
    return threat;
}

OasCmd bot_think(Game* g, int slot) {
    OasCmd c = {0};
    c.tick = g->tick;

    if (!g_bot_states_init) {
        memset(g_bot_states, 0, sizeof(g_bot_states));
        for (int i = 0; i < OAS_MAX_PLAYERS; i++)
            g_bot_states[i].last_target_slot = -1;
        g_bot_states_init = true;
    }

    OasEntity* me = game_player_entity(g, slot);
    if (!me || (me->flags & EF_DEAD)) {
        BotState* bs = &g_bot_states[slot];
        bs->wp_count = 0;
        bs->aim_init = false;
        bs->reaction_timer = 0;
        return c;
    }

    BotState*       bs   = &g_bot_states[slot];
    const BotDiff*  diff = &DIFF[g_bot_difficulty];

    OasEntity* threat = nearest_threat(g, me, 12.0f);

    /* Find nearest live enemy */
    OasEntity* target = NULL;
    int        target_slot = -1;
    float      target_dist = 1e9f;
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = &g->ents[i];
        if (!e->active || e->type != ENT_PLAYER) continue;
        if (e->owner == (uint8_t)slot) continue;
        if (e->flags & EF_DEAD) continue;
        /* Skip teammates in team modes */
        if ((g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF) &&
            e->team == me->team) continue;
        /* In sandbox/horde mode bots only target human players */
        if (g->mode == OAS_MODE_SANDBOX && g->player_is_bot[e->owner]) continue;
        float d = Vector3Distance(e->pos, me->pos);
        if (d < target_dist) { target_dist = d; target = e; target_slot = e->owner; }
    }

    /* Find most desirable pickup */
    OasEntity* best_pickup = NULL;
    float best_pickup_score = 0.0f;
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* p = &g->ents[i];
        if (!p->active || p->type != ENT_PICKUP) continue;
        float desire = pickup_desire(me, p);
        if (desire <= 0.0f) continue;
        float score = desire - Vector3Distance(p->pos, me->pos);
        if (score > best_pickup_score) { best_pickup_score = score; best_pickup = p; }
    }

    bool retreating = (me->health < 35 && best_pickup && best_pickup->team == PICKUP_HEALTH);
    bool shopping   = (!target || target_dist > 25.0f) && best_pickup && best_pickup_score > 10.0f;

    /* Choose movement goal */
    Vector3 move_toward = {0,0,0};
    bool has_goal = false;
    if (retreating && best_pickup) { move_toward = best_pickup->pos; has_goal = true; }
    else if (shopping && best_pickup) { move_toward = best_pickup->pos; has_goal = true; }
    else if (target) { move_toward = target->pos; has_goal = true; }

    /* CTF role assignment + goal override */
    if (g->mode == OAS_MODE_CTF && me->team >= 1 && me->team <= 2) {
        uint8_t my_team    = me->team;
        int     enemy_team = (my_team == 1) ? 2 : 1;

        /* Assign role once (cleared on map change / respawn via bot_map_changed). */
        if (bs->role == BOT_ROLE_NONE) {
            /* Count bots already assigned on my team to determine attacker/defender ratio:
             * every 3rd bot (0-indexed) on the team becomes a defender, rest attack. */
            int my_bot_idx = 0;
            for (int s = 0; s < slot; s++) {
                if (g->player_connected[s] && g->player_is_bot[s] &&
                    g->player_teams[s] == my_team)
                    my_bot_idx++;
            }
            bs->role = (my_bot_idx % 3 == 0) ? BOT_ROLE_DEFENDER : BOT_ROLE_ATTACKER;
        }

        bool i_carry_enemy  = (g->flag_carrier[enemy_team] == slot);
        bool enemy_carries  = (g->flag_carrier[my_team] >= 0);
        bool own_flag_dropped = (g->flag_ent_slot[my_team] >= 0 &&
            (g->ents[g->flag_ent_slot[my_team]].flags & EF_FLAG_DROPPED));

        Vector3 ctf_goal = {0};
        bool    has_ctf_goal = false;

        if (i_carry_enemy) {
            /* Always rush home when carrying the flag */
            ctf_goal = g->flag_home[my_team];
            has_ctf_goal = true;
        } else if (bs->role == BOT_ROLE_ATTACKER) {
            /* Go to wherever the enemy flag currently is */
            if (g->flag_ent_slot[enemy_team] >= 0) {
                ctf_goal = g->ents[g->flag_ent_slot[enemy_team]].pos;
                has_ctf_goal = true;
            }
        } else {
            /* Defender logic */
            if (own_flag_dropped && g->flag_ent_slot[my_team] >= 0) {
                /* Return dropped flag */
                ctf_goal = g->ents[g->flag_ent_slot[my_team]].pos;
                has_ctf_goal = true;
            } else if (enemy_carries && g->flag_carrier[my_team] >= 0) {
                /* Chase the enemy who stole our flag */
                OasEntity* carrier = game_player_entity(g, g->flag_carrier[my_team]);
                if (carrier) { ctf_goal = carrier->pos; has_ctf_goal = true; }
            } else {
                /* Patrol near own flag base */
                ctf_goal = g->flag_home[my_team];
                has_ctf_goal = true;
            }
        }

        /* CTF goal takes priority over shopping, but NOT over health retreat */
        if (has_ctf_goal && !retreating) {
            move_toward = ctf_goal;
            has_goal    = true;
        }
    }

    if (!has_goal) {
        /* Wander in place */
        c.forward = 1.0f;
        c.yaw = me->yaw + 0.03f;
        return c;
    }

    /* Path update: re-plan when timer expires or target changes */
    bs->path_timer -= OAS_TICK_DT;
    bool target_changed  = (target_slot != bs->last_target_slot);
    bool target_moved    = target && (Vector3Distance(target->pos, bs->last_target_pos) > 6.0f);

    if (bs->path_timer <= 0 || bs->wp_count == 0 || target_changed || target_moved) {
        bs->wp_count = map_find_path(g->map, me->pos, move_toward, bs->waypoints, BOT_MAX_WP);
        bs->wp_idx   = 0;
        bs->path_timer = BOT_PATH_INTERVAL;
        bs->last_target_slot = target_slot;
        if (target) bs->last_target_pos = target->pos;
    }

    /* Determine steering vector: follow waypoints when available */
    float move_dist = 0.0f;
    float mdx = 0, mdz = 0;
    if (bs->wp_count > 0 && bs->wp_idx < bs->wp_count) {
        Vector3 wp = bs->waypoints[bs->wp_idx];
        mdx = wp.x - me->pos.x;
        mdz = wp.z - me->pos.z;
        move_dist = sqrtf(mdx*mdx + mdz*mdz);
        /* Advance waypoint when close */
        if (move_dist < 1.2f && bs->wp_idx + 1 < bs->wp_count) {
            bs->wp_idx++;
            wp = bs->waypoints[bs->wp_idx];
            mdx = wp.x - me->pos.x; mdz = wp.z - me->pos.z;
            move_dist = sqrtf(mdx*mdx + mdz*mdz);
        }
    } else {
        mdx = move_toward.x - me->pos.x;
        mdz = move_toward.z - me->pos.z;
        move_dist = sqrtf(mdx*mdx + mdz*mdz);
    }

    /* Aim smoothing — exponential blend toward desired angles + noise */
    Vector3 look_at  = target ? target->pos : move_toward;
    Vector3 look_off = Vector3Subtract(look_at, me->pos);
    float desired_yaw   = atan2f(-look_off.x, -look_off.z);
    float dxz           = sqrtf(look_off.x*look_off.x + look_off.z*look_off.z);
    float desired_pitch = atan2f(look_off.y + 1.0f, dxz);   /* +1 for head center */

    if (!bs->aim_init) {
        bs->aim_yaw = desired_yaw; bs->aim_pitch = desired_pitch; bs->aim_init = true;
    }

    float alpha   = oas_clampf(OAS_TICK_DT * diff->aim_speed, 0.0f, 1.0f);
    float noise_y = ((float)GetRandomValue(-1000, 1000) / 1000.0f) * diff->noise;
    float noise_p = ((float)GetRandomValue(-1000, 1000) / 1000.0f) * diff->noise * 0.5f;

    float dyaw = (desired_yaw + noise_y) - bs->aim_yaw;
    while (dyaw >  3.14159265f) dyaw -= 6.28318530f;
    while (dyaw < -3.14159265f) dyaw += 6.28318530f;
    bs->aim_yaw += dyaw * alpha;
    bs->aim_pitch += ((desired_pitch + noise_p) - bs->aim_pitch) * alpha;
    bs->aim_pitch  = oas_clampf(bs->aim_pitch, -1.55f, 1.55f);

    c.yaw   = bs->aim_yaw;
    c.pitch = bs->aim_pitch;

    /* Forward/back movement */
    if (move_dist > 1.8f) {
        c.forward = 1.0f;
    } else if (!retreating && !shopping && target && target_dist < 6.0f) {
        c.forward = -0.6f;
    }

    /* Strafe: dodge incoming projectiles, otherwise vary */
    if (threat) {
        Vector3 tv = threat->vel;
        float tvlen = sqrtf(tv.x*tv.x + tv.z*tv.z);
        if (tvlen > 0.001f) {
            Vector3 tdir = { tv.x/tvlen, 0, tv.z/tvlen };
            Vector3 perp = { -tdir.z, 0, tdir.x };
            Vector3 me_to_proj = Vector3Subtract(threat->pos, me->pos);
            float side = Vector3DotProduct(me_to_proj, perp);
            int sign = (side > 0) ? -1 : 1;
            if (slot & 1) sign = -sign;
            c.strafe = (float)sign;
            if ((g->tick + (uint32_t)slot * 7) % 20 == 0) c.buttons |= CMD_JUMP;
        }
    } else if (target && bs->reaction_timer <= 0) {
        /* Combat strafe: dodge perpendicular to target direction.
         * Periodically flip direction so the bot isn't trivially predictable. */
        bs->strafe_change_timer -= OAS_TICK_DT;
        if (bs->strafe_change_timer <= 0 || bs->strafe_dir == 0) {
            bs->strafe_dir = ((g->tick + (uint32_t)slot * 37) & 1) ? 1.0f : -1.0f;
            /* Change interval: 0.6–1.4s so bots vary by slot */
            bs->strafe_change_timer = 0.6f + 0.8f * ((float)((slot * 17) & 0x7) / 7.0f);
        }
        c.strafe = bs->strafe_dir;
        /* Occasional jump during combat (every ~2s) */
        if ((g->tick + (uint32_t)slot * 13) % 120 == 0) c.buttons |= CMD_JUMP;
    } else {
        /* No target: idle wander */
        uint32_t h = g->tick * 2654435761u + (uint32_t)slot * 1597334677u;
        switch ((h >> 16) & 0x3) {
            case 0: c.strafe =  0.4f; break;
            case 1: c.strafe = -0.4f; break;
            default: c.strafe = 0.0f; break;
        }
        if ((g->tick + (uint32_t)slot * 13) % 90 == 0) c.buttons |= CMD_JUMP;
    }

    /* Weapon selection: slot numbers are 1-based (weapon_select = slot index) */
    if (target) {
        if      (target_dist < 6.0f  && me->ammo[1] > 0) c.weapon_select = 2; /* shotgun close */
        else if (target_dist < 14.0f && me->ammo[4] > 0) c.weapon_select = 5; /* mg close-mid */
        else if (target_dist < 20.0f && me->ammo[2] > 0) c.weapon_select = 3; /* rockets mid */
        else if (me->ammo[3] > 0)                         c.weapon_select = 4; /* rail long */
        else if (me->ammo[4] > 0)                         c.weapon_select = 5; /* mg fallback */
        else if (me->ammo[2] > 0)                         c.weapon_select = 3;
        else                                              c.weapon_select = 1;
    }

    /* Reaction timer — resets when a new target is acquired */
    if (target_changed && target) bs->reaction_timer = diff->react;
    if (bs->reaction_timer > 0)  bs->reaction_timer -= OAS_TICK_DT;

    /* Fire: only after reaction has expired and we have LOS */
    if (target && !shopping && !retreating && bs->reaction_timer <= 0) {
        Vector3 dir = Vector3Subtract(target->pos, me->pos);
        float dlen = Vector3Length(dir);
        if (dlen > 0.001f) dir = Vector3Scale(dir, 1.0f / dlen);
        Vector3 origin = Vector3Add(me->pos, (Vector3){0, OAS_EYE_HEIGHT, 0});
        float t = map_trace(g->map, origin, dir, target_dist);
        bool los             = (t >= target_dist - 0.5f);
        bool in_range        = (target_dist < 50.0f);
        bool safe_to_rocket  = (me->weapon != 2) || (target_dist > 3.5f);
        if (los && in_range && safe_to_rocket) c.buttons |= CMD_FIRE;
    }

    /* Stuck detection: every 0.9s check if we've moved while following a path.
     * If barely moved, trigger a short escape: spin ~90° and jump clear. */
    bs->stuck_check_timer -= OAS_TICK_DT;
    if (bs->stuck_check_timer <= 0.0f) {
        bs->stuck_check_timer = 0.9f;
        if (bs->wp_count > 0 && Vector3Distance(me->pos, bs->last_move_pos) < 0.5f) {
            bs->unstuck_timer = 0.55f;
            /* Escape yaw: 90° turn + per-slot variance so adjacent bots don't copy */
            bs->unstuck_yaw = me->yaw + 1.2f + (float)((slot * 23) & 0x7) * 0.15f;
            bs->wp_count = 0;   /* invalidate stale path */
        }
        bs->last_move_pos = me->pos;
    }
    /* Override cmd during unstuck maneuver */
    if (bs->unstuck_timer > 0.0f) {
        bs->unstuck_timer -= OAS_TICK_DT;
        c.yaw     = bs->unstuck_yaw;
        c.pitch   = 0.0f;
        c.forward = 1.0f;
        c.strafe  = 0.0f;
        c.buttons |= CMD_JUMP;
    }

    return c;
}
