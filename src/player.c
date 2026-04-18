#include "player.h"
#include "game.h"
#include "map.h"
#include "sound.h"
#include "console.h"

static Vector3 wishdir_from_cmd(const OasCmd* cmd) {
    float sy = sinf(cmd->yaw), cy = cosf(cmd->yaw);
    Vector3 fwd   = { -sy, 0.0f, -cy };
    Vector3 right = {  cy, 0.0f, -sy };
    Vector3 wish = Vector3Add(
        Vector3Scale(fwd,   cmd->forward),
        Vector3Scale(right, cmd->strafe));
    float len = Vector3Length(wish);
    if (len > 0.0001f) wish = Vector3Scale(wish, 1.0f / len);
    return wish;
}

static void accelerate(Vector3* vel, Vector3 wishdir, float wishspeed,
                       float accel, float dt) {
    float cur = Vector3DotProduct(*vel, wishdir);
    float add = wishspeed - cur;
    if (add <= 0.0f) return;
    float gain = accel * wishspeed * dt;
    if (gain > add) gain = add;
    *vel = Vector3Add(*vel, Vector3Scale(wishdir, gain));
}

static void friction(Vector3* vel, float dt) {
    Vector3 h = { vel->x, 0.0f, vel->z };
    float speed = Vector3Length(h);
    if (speed < 0.01f) { vel->x = 0; vel->z = 0; return; }
    float control = speed < OAS_STOP_SPEED ? OAS_STOP_SPEED : speed;
    float drop = control * OAS_GROUND_FRICTION * dt;
    float newspeed = speed - drop;
    if (newspeed < 0.0f) newspeed = 0.0f;
    float scale = newspeed / speed;
    vel->x *= scale;
    vel->z *= scale;
}

void player_move(Game* g, OasEntity* e, const OasCmd* cmd, float dt) {
    /* Cheat: noclip — fly through walls with free movement (local player only) */
    if ((int)e->owner == g->local_player_slot && console_noclip_mode()) {
        Vector3 wishdir = wishdir_from_cmd(cmd);
        float speed = 12.0f;
        /* In noclip, jump = up, crouch = down */
        float vy = 0.0f;
        if (cmd->buttons & CMD_JUMP)   vy += speed;
        if (cmd->buttons & CMD_CROUCH) vy -= speed;
        e->vel.x = wishdir.x * speed;
        e->vel.y = vy;
        e->vel.z = wishdir.z * speed;
        e->pos = Vector3Add(e->pos, Vector3Scale(e->vel, dt));
        e->flags &= ~EF_ON_GROUND;
        return;
    }

    bool on_ground = (e->flags & EF_ON_GROUND) != 0;
    bool was_on_ground = on_ground;
    Vector3 wishdir = wishdir_from_cmd(cmd);

    if (cmd->buttons & CMD_CROUCH) e->flags |=  EF_CROUCHING;
    else                           e->flags &= ~EF_CROUCHING;

    bool jumped_this_tick = false;
    if (on_ground) {
        friction(&e->vel, dt);
        accelerate(&e->vel, wishdir, OAS_MAX_GROUND_SPEED,
                   OAS_GROUND_ACCEL, dt);
        if (cmd->buttons & CMD_JUMP) {
            e->vel.y = OAS_JUMP_VELOCITY;
            e->flags &= ~EF_ON_GROUND;
            on_ground = false;
            jumped_this_tick = true;
        }
    } else {
        accelerate(&e->vel, wishdir, OAS_MAX_AIR_SPEED, OAS_AIR_ACCEL, dt);
        e->vel.y -= OAS_GRAVITY * dt;
    }

    Vector3 newpos = Vector3Add(e->pos, Vector3Scale(e->vel, dt));
    float height = (e->flags & EF_CROUCHING) ? OAS_CROUCH_HEIGHT : OAS_PLAYER_HEIGHT;
    Vector3 resolved = map_resolve_move(g->map, e->pos, newpos,
                                        OAS_PLAYER_RADIUS, height,
                                        &e->vel, &e->flags);
    e->pos = resolved;

    /* Jump/land sounds — only for the local player (don't spam on every bot) */
    if ((int)e->owner == g->local_player_slot) {
        if (jumped_this_tick) {
            snd_play(SND_JUMP);
        }
        /* Landed: was airborne, now grounded. Avoid retriggering at spawn. */
        bool now_on_ground = (e->flags & EF_ON_GROUND) != 0;
        if (!was_on_ground && now_on_ground && !jumped_this_tick) {
            snd_play(SND_LAND);
        }
    }
}
