#include "bot.h"
#include "game.h"
#include "map.h"

/* How much a given bot "wants" a given pickup right now. Higher = more urgent. */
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

    OasEntity* me = game_player_entity(g, slot);
    if (!me || (me->flags & EF_DEAD)) return c;

    OasEntity* threat = nearest_threat(g, me, 12.0f);

    /* Find nearest live enemy */
    OasEntity* target = NULL;
    float target_dist = 1e9f;
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = &g->ents[i];
        if (!e->active || e->type != ENT_PLAYER) continue;
        if (e->owner == (uint8_t)slot) continue;
        if (e->flags & EF_DEAD) continue;
        float d = Vector3Distance(e->pos, me->pos);
        if (d < target_dist) { target_dist = d; target = e; }
    }

    /* Find most desirable pickup */
    OasEntity* best_pickup = NULL;
    float best_pickup_score = 0.0f;
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* p = &g->ents[i];
        if (!p->active || p->type != ENT_PICKUP) continue;
        float desire = pickup_desire(me, p);
        if (desire <= 0.0f) continue;
        float dist = Vector3Distance(p->pos, me->pos);
        float score = desire - dist;
        if (score > best_pickup_score) {
            best_pickup_score = score;
            best_pickup = p;
        }
    }

    /* Decide high-level goal */
    bool retreating = (me->health < 35 && best_pickup &&
                       best_pickup->team == PICKUP_HEALTH);
    bool shopping = (!target || target_dist > 25.0f) && best_pickup &&
                    best_pickup_score > 10.0f;

    /* Choose what to look at / move toward */
    Vector3 move_toward, look_at;
    if (retreating && best_pickup) {
        move_toward = best_pickup->pos;
        look_at     = best_pickup->pos;
        if (target) {
            look_at.x = (look_at.x + target->pos.x) * 0.5f;
            look_at.z = (look_at.z + target->pos.z) * 0.5f;
        }
    } else if (shopping && best_pickup) {
        move_toward = best_pickup->pos;
        look_at     = best_pickup->pos;
    } else if (target) {
        move_toward = target->pos;
        look_at     = target->pos;
    } else {
        c.forward = 1.0f;
        c.yaw = me->yaw + 0.03f;
        return c;
    }

    /* Aim */
    Vector3 look_off = Vector3Subtract(look_at, me->pos);
    float desired_yaw = atan2f(-look_off.x, -look_off.z);
    c.yaw = desired_yaw;
    float dxz = sqrtf(look_off.x * look_off.x + look_off.z * look_off.z);
    c.pitch = atan2f(look_off.y + 1.0f, dxz);

    /* Move */
    Vector3 move_off = Vector3Subtract(move_toward, me->pos);
    float move_dist = sqrtf(move_off.x * move_off.x + move_off.z * move_off.z);
    if (move_dist > 2.5f) {
        c.forward = 1.0f;
    } else if (!retreating && !shopping && target && target_dist < 6.0f) {
        c.forward = -0.6f;
    }

    /* Strafe: dodge or unpredictable */
    if (threat) {
        Vector3 tv = threat->vel;
        float tvlen = sqrtf(tv.x * tv.x + tv.z * tv.z);
        if (tvlen > 0.001f) {
            Vector3 tdir = { tv.x / tvlen, 0, tv.z / tvlen };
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
        int pattern = (h >> 16) & 0x7;
        switch (pattern) {
            case 0: case 1: c.strafe =  1.0f; break;
            case 2: case 3: c.strafe = -1.0f; break;
            case 4:         c.strafe =  0.5f; break;
            case 5:         c.strafe = -0.5f; break;
            case 6: case 7: c.strafe =  0.0f; break;
        }
        if ((g->tick + (uint32_t)slot * 13) % 90 == 0) c.buttons |= CMD_JUMP;
    }

    /* Weapon choice */
    if (target) {
        float d = target_dist;
        if (d < 4.0f && me->ammo[1] > 0) {
            c.weapon_select = 2;
        } else if (d < 12.0f && me->ammo[1] > 0) {
            c.weapon_select = 2;
        } else if (d < 30.0f && me->ammo[2] > 0) {
            c.weapon_select = 3;
        } else if (me->ammo[3] > 0) {
            c.weapon_select = 4;
        } else if (me->ammo[2] > 0) {
            c.weapon_select = 3;
        } else {
            c.weapon_select = 1;
        }
    }

    /* Fire decision */
    if (target && !shopping && !retreating) {
        Vector3 dir = Vector3Subtract(target->pos, me->pos);
        float dlen = Vector3Length(dir);
        if (dlen > 0.001f) dir = Vector3Scale(dir, 1.0f / dlen);
        Vector3 origin = Vector3Add(me->pos, (Vector3){0, OAS_EYE_HEIGHT, 0});
        float t = map_trace(g->map, origin, dir, target_dist);
        bool los = (t >= target_dist - 0.5f);
        bool in_range = (target_dist < 50.0f);
        bool safe_to_rocket = (me->weapon != 2) || (target_dist > 3.5f);
        if (los && in_range && safe_to_rocket) {
            c.buttons |= CMD_FIRE;
        }
    }

    return c;
}
