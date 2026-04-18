#include "weapons.h"
#include "game.h"
#include "map.h"
#include "sound.h"

typedef struct {
    WeaponDef defs[OAS_MAX_WEAPONS];
    int count;
    double last_fire_time[OAS_MAX_PLAYERS][OAS_MAX_WEAPONS];
} WeaponsState;

static WeaponsState g_ws;

int weapons_count(const Game* g) { (void)g; return g_ws.count; }

void weapons_init(Game* g) {
    (void)g;
    memset(&g_ws, 0, sizeof(g_ws));

    /* Weapon balance philosophy:
     *   Pistol — reliable fallback, infinite ammo, moderate DPS at any range.
     *            Not best at anything, but never useless.  85 DPS.
     *   Shotgun — devastating at close range, useless past 12m. Tight spread
     *             so all pellets hit at 5m, scattered past 10m. 100+ DPS in face.
     *   Rocket  — AOE damage with self-damage risk. Slow projectile = skilled
     *             shot. One-shot from full HP, but must commit to firing.
     *   Rail    — instant hit, zero spread, very long range. Two-shot kill at
     *             any distance. Slow ROF forces positioning over spam.
     */
    WeaponDef pistol  = { "Pistol",          1, WPN_FIRE_HITSCAN,    17, 0.18f, 1, 0.004f, 0,     0,     1, YELLOW };
    WeaponDef shotgun = { "Shotgun",         2, WPN_FIRE_HITSCAN,     9, 0.85f, 10, 0.05f, 0,     0,     1, ORANGE };
    WeaponDef rocket  = { "Rocket Launcher", 3, WPN_FIRE_PROJECTILE, 85, 0.85f, 0, 0,      28.0f, 3.2f, 1, RED };
    WeaponDef rail    = { "Rail Gun",        4, WPN_FIRE_HITSCAN,   100, 1.5f,  1, 0.0f,   0,     0,     1, SKYBLUE };
    weapons_register(g, &pistol);
    weapons_register(g, &shotgun);
    weapons_register(g, &rocket);
    weapons_register(g, &rail);
}

void weapons_shutdown(Game* g) { (void)g; memset(&g_ws, 0, sizeof(g_ws)); }

int weapons_register(Game* g, const WeaponDef* def) {
    (void)g;
    if (g_ws.count >= OAS_MAX_WEAPONS) return -1;
    g_ws.defs[g_ws.count] = *def;
    return g_ws.count++;
}

const WeaponDef* weapons_get(const Game* g, int slot) {
    (void)g;
    if (slot < 0 || slot >= g_ws.count) return NULL;
    return &g_ws.defs[slot];
}

static Vector3 view_forward(const OasEntity* e) {
    float cy = cosf(e->yaw),   sy = sinf(e->yaw);
    float cp = cosf(e->pitch), sp = sinf(e->pitch);
    return (Vector3){ -sy * cp, sp, -cy * cp };
}

static void spawn_projectile(Game* g, OasEntity* owner, const WeaponDef* w) {
    for (int i = 0; i < OAS_MAX_ENTITIES; i++) {
        if (!g->ents[i].active) {
            OasEntity* p = &g->ents[i];
            uint16_t id = (uint16_t)i;
            memset(p, 0, sizeof(*p));
            p->id = id;
            p->type = ENT_PROJECTILE;
            p->active = 1;
            p->owner = owner->owner;
            p->weapon = owner->weapon;
            Vector3 fwd = view_forward(owner);
            p->pos = Vector3Add(owner->pos, (Vector3){0, OAS_EYE_HEIGHT, 0});
            p->pos = Vector3Add(p->pos, Vector3Scale(fwd, 0.5f));
            p->vel = Vector3Scale(fwd, w->proj_speed);
            p->health = (int16_t)w->damage;
            p->armor  = (int16_t)(w->proj_radius * 100);
            p->lifetime = 5.0f;
            if (i >= g->ent_count) g->ent_count = i + 1;
            return;
        }
    }
}

static void do_hitscan(Game* g, OasEntity* shooter, const WeaponDef* w) {
    Vector3 origin = Vector3Add(shooter->pos, (Vector3){0, OAS_EYE_HEIGHT, 0});
    for (int p = 0; p < w->pellets; p++) {
        Vector3 dir = view_forward(shooter);
        if (w->spread > 0.0f) {
            float rx = ((float)GetRandomValue(-1000, 1000) / 1000.0f) * w->spread;
            float ry = ((float)GetRandomValue(-1000, 1000) / 1000.0f) * w->spread;
            dir.x += rx; dir.y += ry;
            dir = Vector3Normalize(dir);
        }
        float best_t = 1e9f;
        int   hit_slot = -1;
        float map_t = map_trace(g->map, origin, dir, 200.0f);
        if (map_t < best_t) best_t = map_t;

        for (int i = 0; i < g->ent_count; i++) {
            OasEntity* e = &g->ents[i];
            if (!e->active || e->type != ENT_PLAYER) continue;
            if (e->owner == shooter->owner) continue;
            if (e->flags & EF_DEAD) continue;
            Vector3 center = Vector3Add(e->pos, (Vector3){0, OAS_EYE_HEIGHT - 0.25f, 0});
            Vector3 oc = Vector3Subtract(origin, center);
            float b = Vector3DotProduct(oc, dir);
            float c = Vector3DotProduct(oc, oc) - 0.40f * 0.40f;
            float disc = b*b - c;
            if (disc < 0) continue;
            float t = -b - sqrtf(disc);
            if (t > 0 && t < best_t) { best_t = t; hit_slot = e->owner; }
        }

        /* Spawn tracer effect */
        Vector3 end = Vector3Add(origin, Vector3Scale(dir, best_t < 1e8f ? best_t : 50.0f));
        OasEntity* tracer = NULL;
        for (int k = 0; k < OAS_MAX_ENTITIES; k++) {
            if (!g->ents[k].active) {
                tracer = &g->ents[k];
                uint16_t id = (uint16_t)k;
                memset(tracer, 0, sizeof(*tracer));
                tracer->id = id;
                tracer->type = ENT_EFFECT;
                tracer->active = 1;
                tracer->pos = origin;
                tracer->vel = end;   /* abuse vel as end-point */
                tracer->weapon = shooter->weapon;
                tracer->lifetime = (shooter->weapon == 3) ? 0.5f : 0.1f; /* rail lingers */
                tracer->team = 1;  /* effect kind: tracer */
                if (k >= g->ent_count) g->ent_count = k + 1;
                break;
            }
        }
        (void)tracer;

        if (hit_slot >= 0) {
            game_damage_player(g, hit_slot, shooter->owner, w->damage, shooter->weapon);
        }
    }
}

void weapons_fire(Game* g, OasEntity* shooter, bool alt) {
    (void)alt;
    if (shooter->flags & EF_DEAD) return;
    const WeaponDef* w = weapons_get(g, shooter->weapon);
    if (!w) return;
    double now = GetTime();
    int slot = shooter->owner;
    if (slot < 0 || slot >= OAS_MAX_PLAYERS) return;
    if (now - g_ws.last_fire_time[slot][shooter->weapon] < w->rof) return;
    if (shooter->ammo[shooter->weapon] < (uint16_t)w->ammo_per_shot) return;
    g_ws.last_fire_time[slot][shooter->weapon] = now;
    shooter->ammo[shooter->weapon] -= (uint16_t)w->ammo_per_shot;
    shooter->flags |= EF_JUST_FIRED;
    shooter->fire_anim = 0.08f;

    /* Sound: if this is the local player, play centered; otherwise spatial */
    SoundId fire_snd = SND_NONE;
    switch (shooter->weapon) {
        case 0: fire_snd = SND_PISTOL;      break;
        case 1: fire_snd = SND_SHOTGUN;     break;
        case 2: fire_snd = SND_ROCKET_FIRE; break;
        case 3: fire_snd = SND_RAIL_FIRE;   break;
    }
    if (fire_snd != SND_NONE) {
        if ((int)shooter->owner == g->local_player_slot) {
            snd_play(fire_snd);
        } else {
            OasEntity* me = game_player_entity(g, g->local_player_slot);
            if (me) snd_play_at(fire_snd, shooter->pos, me->pos, me->yaw);
            else    snd_play(fire_snd);
        }
    }

    if (w->fire_type == WPN_FIRE_HITSCAN) do_hitscan(g, shooter, w);
    else                                  spawn_projectile(g, shooter, w);
}

void weapons_tick(Game* g, float dt) {
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = &g->ents[i];
        if (!e->active || e->type != ENT_PROJECTILE) continue;
        e->lifetime -= dt;
        if (e->lifetime <= 0) { e->active = 0; continue; }

        Vector3 next = Vector3Add(e->pos, Vector3Scale(e->vel, dt));
        Vector3 delta = Vector3Subtract(next, e->pos);
        float len = Vector3Length(delta);

        bool exploded = false;
        if (len > 0.001f) {
            Vector3 dir = Vector3Scale(delta, 1.0f / len);

            /* Wall collision (X/Z plane DDA) */
            float t = map_trace(g->map, e->pos, dir, len);
            if (t < len) {
                next = Vector3Add(e->pos, Vector3Scale(dir, t));
                exploded = true;
            }

            /* Floor/ceiling collision along Y.  map_trace is 2D so it misses
             * surfaces parallel to the XZ plane.  Sample the cell at the
             * endpoint and check if the path crosses floor_h or ceil_h. */
            if (!exploded && g->map) {
                float cs = g->map->cell_size;
                int nx = (int)(next.x / cs);
                int nz = (int)(next.z / cs);
                Cell* nc = map_cell_at(g->map, nx, nz);
                float floor_h = nc ? nc->floor_h : 0.0f;
                float ceil_h  = nc ? nc->ceil_h  : 4.0f;
                float dy = next.y - e->pos.y;
                if (next.y <= floor_h && e->pos.y > floor_h) {
                    float tf = (fabsf(dy) > 1e-6f) ? (e->pos.y - floor_h) / fabsf(dy) : 1.0f;
                    next = Vector3Add(e->pos, Vector3Scale(delta, tf));
                    next.y = floor_h;
                    exploded = true;
                } else if (next.y >= ceil_h && e->pos.y < ceil_h) {
                    float tf = (fabsf(dy) > 1e-6f) ? (ceil_h - e->pos.y) / fabsf(dy) : 1.0f;
                    next = Vector3Add(e->pos, Vector3Scale(delta, tf));
                    next.y = ceil_h;
                    exploded = true;
                }
            }
        }
        /* Player collision check */
        for (int j = 0; j < g->ent_count && !exploded; j++) {
            OasEntity* v = &g->ents[j];
            if (!v->active || v->type != ENT_PLAYER) continue;
            if (v->owner == e->owner) continue;
            if (v->flags & EF_DEAD) continue;
            Vector3 center = Vector3Add(v->pos, (Vector3){0, OAS_EYE_HEIGHT - 0.25f, 0});
            if (Vector3Distance(next, center) < 0.5f) { exploded = true; break; }
        }

        if (exploded) {
            float radius = (float)e->armor / 100.0f;
            int dmg = (int)e->health;
            for (int j = 0; j < g->ent_count; j++) {
                OasEntity* v = &g->ents[j];
                if (!v->active || v->type != ENT_PLAYER) continue;
                if (v->flags & EF_DEAD) continue;
                Vector3 center = Vector3Add(v->pos, (Vector3){0, OAS_EYE_HEIGHT - 0.25f, 0});
                float d = Vector3Distance(center, next);
                if (d < radius) {
                    float falloff_frac = 1.0f - d / radius;
                    int falloff = (int)(dmg * falloff_frac);

                    /* Self-damage at reduced rate — enables rocket jumping.
                     * Classic Quake value is ~50%. We use 40% to keep it
                     * survivable while still costing real health. */
                    bool self_hit = ((int)v->owner == (int)e->owner);
                    if (self_hit) falloff = (falloff * 40) / 100;
                    if (falloff > 0) {
                        game_damage_player(g, v->owner, e->owner, falloff, e->weapon);
                    }

                    /* Knockback — applied regardless of damage threshold so
                     * even 0-damage grazes shove you. Direction: from blast
                     * center outward to the target's feet (so upward force
                     * is natural when rockets hit the ground). */
                    Vector3 push_dir = Vector3Subtract(v->pos, next);
                    float plen = Vector3Length(push_dir);
                    if (plen > 0.01f) {
                        push_dir = Vector3Scale(push_dir, 1.0f / plen);
                    } else {
                        push_dir = (Vector3){0, 1, 0};   /* straight up if dead-on */
                    }
                    /* Rocket-jumper kit: boost Y component so self-hits vault
                     * the player up rather than just sliding them sideways. */
                    if (self_hit) {
                        push_dir.y = fmaxf(push_dir.y, 0.6f);
                        push_dir = Vector3Normalize(push_dir);
                    }
                    /* Base knockback in m/s — scales with distance falloff
                     * so a point-blank rocket launches you hard, a graze nudges. */
                    float knockback = 18.0f * falloff_frac;
                    v->vel = Vector3Add(v->vel, Vector3Scale(push_dir, knockback));
                    /* Clear on-ground flag so next-tick physics does air control */
                    v->flags &= ~EF_ON_GROUND;
                }
            }
            /* Explosion effect */
            game_spawn_effect(g, next, 0.35f, 2);
            /* Positional explosion sound */
            OasEntity* me = game_player_entity(g, g->local_player_slot);
            if (me) snd_play_at(SND_ROCKET_EXPLODE, next, me->pos, me->yaw);
            else    snd_play(SND_ROCKET_EXPLODE);
            e->active = 0;
            continue;
        }
        e->pos = next;
    }
}
