#include "bot.h"
#include "game.h"
#include "map.h"

#define BOT_MAX_WP       48
#define BOT_PATH_INTERVAL 1.5f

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
} BotState;

static BotState g_bot_states[OAS_MAX_PLAYERS];
static bool     g_bot_states_init = false;
static int      g_bot_difficulty  = 1;   /* 0=easy 1=medium 2=hard */

typedef struct { float aim_speed; float noise; float react; } BotDiff;
static const BotDiff DIFF[3] = {
    { 2.0f, 0.12f,  0.80f },   /* easy   */
    { 4.5f, 0.040f, 0.30f },   /* medium */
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
        case PICKUP_ARMOR:   return 60.0f - (float)bot->armor  * 0.5f;
        case PICKUP_HEALTH:  return 80.0f - (float)bot->health * 0.8f;
        case PICKUP_ROCKETS: return 30.0f - (float)bot->ammo[2] * 1.5f;
        case PICKUP_RAILS:   return 25.0f - (float)bot->ammo[3] * 3.0f;
        case PICKUP_SHELLS:  return 20.0f - (float)bot->ammo[1] * 1.0f;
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
    } else {
        uint32_t h = g->tick * 2654435761u + (uint32_t)slot * 1597334677u;
        switch ((h >> 16) & 0x7) {
            case 0: case 1: c.strafe =  1.0f; break;
            case 2: case 3: c.strafe = -1.0f; break;
            case 4:         c.strafe =  0.5f; break;
            case 5:         c.strafe = -0.5f; break;
            default:        c.strafe =  0.0f; break;
        }
        if ((g->tick + (uint32_t)slot * 13) % 90 == 0) c.buttons |= CMD_JUMP;
    }

    /* Weapon selection */
    if (target) {
        if      (target_dist < 8.0f  && me->ammo[1] > 0) c.weapon_select = 2;
        else if (target_dist < 20.0f && me->ammo[2] > 0) c.weapon_select = 3;
        else if (me->ammo[3] > 0)                         c.weapon_select = 4;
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

    return c;
}
