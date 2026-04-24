#include "game.h"
#include "console.h"
#include "log.h"
#include "player.h"
#include "weapons.h"
#include "map.h"
#include "bot.h"
#include "settings.h"
#include "sound.h"
#include "script.h"

/* Tracked for Q quick-switch — updated whenever local player changes weapon */
uint8_t g_last_weapon = 0;
uint8_t g_curr_weapon = 2;    /* default: rocket launcher */

static OasEntity* alloc_entity(Game* g, OasEntityType type) {
    for (int i = 0; i < OAS_MAX_ENTITIES; i++) {
        if (!g->ents[i].active) {
            OasEntity* e = &g->ents[i];
            uint16_t id = (uint16_t)i;
            memset(e, 0, sizeof(*e));
            e->id = id;
            e->type = (uint8_t)type;
            e->active = 1;
            e->owner = 0xFF;
            if (i >= g->ent_count) g->ent_count = i + 1;
            return e;
        }
    }
    return NULL;
}

OasEntity* game_player_entity(Game* g, int slot) {
    if (slot < 0 || slot >= OAS_MAX_PLAYERS) return NULL;
    for (int i = 0; i < g->ent_count; i++) {
        if (g->ents[i].active && g->ents[i].type == ENT_PLAYER &&
            g->ents[i].owner == (uint8_t)slot) {
            return &g->ents[i];
        }
    }
    return NULL;
}

void game_init(Game* g, OasGamemode mode) {
    memset(g, 0, sizeof(*g));
    g->mode = mode;
    g->local_player_slot = -1;
    g->last_killer_slot = -1;
    g->snap_timer = 5.0f;
    g->frag_limit = (mode == OAS_MODE_CTF) ? 5 : 30;
    /* Default time limits per mode. 0 = unlimited. */
    switch (mode) {
        case OAS_MODE_ARENA: g->time_limit = 10.0f * 60.0f; break;   /* 10 min */
        case OAS_MODE_TDM:   g->time_limit = 10.0f * 60.0f; break;
        case OAS_MODE_CTF:   g->time_limit = 15.0f * 60.0f; break;   /* 15 min */
        default:             g->time_limit = 0.0f; break;
    }
    for (int i = 0; i < OAS_MAX_ENTITIES; i++) {
        g->ents[i].id = (uint16_t)i;
    }
    /* CTF state: no flags placed yet (map load does it) */
    for (int t = 0; t < 3; t++) {
        g->flag_carrier[t]     = -1;
        g->flag_return_timer[t] = 0;
        g->flag_ent_slot[t]    = -1;
        g->flag_home[t]        = (Vector3){0, 0, 0};
    }
    weapons_init(g);
}

void game_shutdown(Game* g) {
    if (g->map) { map_free(g->map); g->map = NULL; }
    weapons_shutdown(g);
}

void game_load_map(Game* g, const char* name) {
    if (g->map) { map_free(g->map); g->map = NULL; }
    strncpy(g->map_name, name, sizeof(g->map_name) - 1);
    g->map = map_load(name);
    if (!g->map) {
        LOG_W("[game] failed to load map '%s'", name);
        return;
    }
    /* Clear non-player entities and respawn map entities */
    for (int i = 0; i < g->ent_count; i++) {
        if (g->ents[i].active && g->ents[i].type != ENT_PLAYER) {
            g->ents[i].active = 0;
        }
    }
    map_spawn_entities(g->map, g);
    bot_map_changed();   /* clear stale per-bot path state */

    /* Respawn all connected players at new map spawns */
    for (int slot = 0; slot < OAS_MAX_PLAYERS; slot++) {
        if (g->player_connected[slot]) game_respawn_player(g, slot);
    }
    script_on_map_load(g, name);
    LOG_EVENT("map_load map=%s mode=%d", name, g->mode);
    log_auto_screenshot_request("map_load");
}

int game_add_player(Game* g, const char* name) {
    for (int slot = 0; slot < OAS_MAX_PLAYERS; slot++) {
        if (!g->player_connected[slot]) {
            g->player_connected[slot] = true;
            g->player_is_bot[slot] = false;
            strncpy(g->player_names[slot], name ? name : "Player",
                    sizeof(g->player_names[slot]) - 1);
            OasEntity* e = alloc_entity(g, ENT_PLAYER);
            if (!e) { g->player_connected[slot] = false; return -1; }
            e->owner = (uint8_t)slot;
            e->health = 100;
            e->armor = 0;

            /* Team assignment: TDM and CTF balance red/blue by filling slots alternately */
            if (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF) {
                int red_count = 0, blue_count = 0;
                for (int s = 0; s < OAS_MAX_PLAYERS; s++) {
                    if (!g->player_connected[s]) continue;
                    if (s == slot) continue;  /* exclude self */
                    if (g->player_teams[s] == 1) red_count++;
                    else if (g->player_teams[s] == 2) blue_count++;
                }
                uint8_t team = (red_count <= blue_count) ? 1 : 2;
                g->player_teams[slot] = team;
                e->team = team;
            } else {
                g->player_teams[slot] = 0;
                e->team = 0;
            }

            /* Starting loadout */
            if (g->mode == OAS_MODE_ARENA || g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF) {
                e->ammo[0] = 999;  /* pistol */
                e->ammo[1] = 30;   /* shotgun */
                e->ammo[2] = 8;    /* rockets */
                e->ammo[3] = 5;    /* rails */
                e->ammo[4] = 60;   /* machinegun */
                e->weapon = 2;     /* start with rockets */
            } else {
                e->ammo[0] = 9999; e->ammo[1] = 9999; e->ammo[2] = 9999; e->ammo[3] = 9999; e->ammo[4] = 9999;
                e->weapon = 2;
            }
            game_respawn_player(g, slot);
            script_on_player_connect(g, slot);
            return slot;
        }
    }
    return -1;
}

int game_add_bot(Game* g) {
    static int bot_counter = 0;
    char name[32];
    const char* bot_names[] = {
        "Klesk", "Xaero", "Grunt", "Sarge", "Orbb", "Major", "Visor", "Hunter",
        "Anarki", "Mynx", "Doom", "Ranger"
    };
    snprintf(name, sizeof(name), "%s",
             bot_names[bot_counter++ % (int)(sizeof(bot_names)/sizeof(bot_names[0]))]);
    int slot = game_add_player(g, name);
    if (slot >= 0) g->player_is_bot[slot] = true;
    return slot;
}

void game_remove_player(Game* g, int slot) {
    if (slot < 0 || slot >= OAS_MAX_PLAYERS) return;
    script_on_player_disconnect(g, slot);
    g->player_connected[slot] = false;
    g->player_is_bot[slot] = false;
    g->player_names[slot][0] = 0;
    OasEntity* e = game_player_entity(g, slot);
    if (e) e->active = 0;
}

OasEntity* game_find_spawn(Game* g, int team) {
    OasEntity* candidates[64];
    int n = 0;
    /* First pass: team-matching spawns */
    if (team == 1 || team == 2) {
        for (int i = 0; i < g->ent_count && n < 64; i++) {
            if (g->ents[i].active && g->ents[i].type == ENT_SPAWN &&
                g->ents[i].team == (uint8_t)team) {
                candidates[n++] = &g->ents[i];
            }
        }
    }
    /* Fallback: any spawn */
    if (n == 0) {
        for (int i = 0; i < g->ent_count && n < 64; i++) {
            if (g->ents[i].active && g->ents[i].type == ENT_SPAWN) {
                candidates[n++] = &g->ents[i];
            }
        }
    }
    if (n == 0) return NULL;

    /* Pick the candidate farthest from all living players so respawning
     * players don't pop back into the middle of a fight. */
    OasEntity* best = candidates[0];
    float best_min_dist = -1.0f;
    for (int c = 0; c < n; c++) {
        float min_dist = 1e9f;
        for (int i = 0; i < g->ent_count; i++) {
            OasEntity* e = &g->ents[i];
            if (!e->active || e->type != ENT_PLAYER) continue;
            if (e->flags & EF_DEAD) continue;
            float d = Vector3Distance(candidates[c]->pos, e->pos);
            if (d < min_dist) min_dist = d;
        }
        if (min_dist > best_min_dist) {
            best_min_dist = min_dist;
            best = candidates[c];
        }
    }
    return best;
}

void game_respawn_player(Game* g, int slot) {
    OasEntity* e = game_player_entity(g, slot);
    if (!e) return;
    OasEntity* s = game_find_spawn(g, e->team);
    if (s) {
        e->pos = s->pos;
        e->pos.y = 0.0f;   /* sit on floor, not floating above */
        e->yaw = s->yaw;
    } else {
        e->pos = (Vector3){4, 0, 4};
        e->yaw = 0;
    }
    e->vel = (Vector3){0, 0, 0};
    e->pitch = 0;
    e->health = 100;
    e->flags &= ~(EF_DEAD | EF_CROUCHING | EF_AIR_JUMPED);
    e->flags |= EF_ON_GROUND;
    e->respawn_timer = 0;
    e->spawn_protect = 3.0f;

    /* Spawn flash — expanding ring + brief beam so bystanders see the respawn */
    game_spawn_effect(g, e->pos, 0.55f, 5);
    script_on_player_spawn(g, slot);

    if (g->mode == OAS_MODE_ARENA) {
        e->ammo[0] = 999;
        e->ammo[1] = 20;
        e->ammo[2] = 5;
        e->ammo[3] = 3;
        e->ammo[4] = 40;
    }
    /* Clear powerups on respawn */
    g->quad_time[slot] = 0;
    g->megahealth_decay[slot] = 0;
}

void game_announce(Game* g, const char* text, Color color, bool big) {
    strncpy(g->announcer_text, text, sizeof(g->announcer_text) - 1);
    g->announcer_text[sizeof(g->announcer_text) - 1] = '\0';
    g->announcer_timer = 2.5f;
    g->announcer_color = color;
    snd_play(big ? SND_ANNOUNCER_BIG : SND_ANNOUNCER);
}

void game_damage_player(Game* g, int victim, int attacker, int dmg, int weapon) {
    if (victim < 0 || victim >= OAS_MAX_PLAYERS) return;
    OasEntity* ve = game_player_entity(g, victim);
    if (!ve || (ve->flags & EF_DEAD)) return;

    /* Cheat: god mode ignores all incoming damage for the local player */
    if (victim == g->local_player_slot && console_god_mode()) {
        return;
    }

    /* Spawn protection blocks all incoming damage (except self-damage so
     * rocket jumping still consumes HP if you fire during your protection). */
    if (ve->spawn_protect > 0.0f && victim != attacker) {
        return;
    }

    /* Friendly fire prevention: in team modes, same-team hits deal no damage
     * (except self-damage, which still applies for rocket jumping). */
    bool team_mode = (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF);
    if (team_mode && attacker >= 0 && attacker != victim) {
        uint8_t va_team = g->player_teams[victim];
        uint8_t at_team = g->player_teams[attacker];
        if (va_team == at_team && va_team != 0) {
            /* Same team, not self — no damage but still knockback (already applied) */
            return;
        }
    }

    /* Script hook — may modify damage (e.g. custom gamemode damage rules) */
    dmg = script_on_damage(g, victim, attacker, dmg, weapon);

    /* Quad Damage multiplier — attacker's active powerup */
    if (attacker >= 0 && attacker < OAS_MAX_PLAYERS && g->quad_time[attacker] > 0.0f) {
        dmg *= 4;
    }

    /* Armor absorbs 2/3 of damage */
    int absorbed = 0;
    if (ve->armor > 0) {
        absorbed = (dmg * 2) / 3;
        if (absorbed > ve->armor) absorbed = ve->armor;
        ve->armor -= (int16_t)absorbed;
        dmg -= absorbed;
    }
    ve->health -= (int16_t)dmg;

    /* Directional damage indicator — store where shot came FROM */
    if (victim == g->local_player_slot && attacker != victim && attacker >= 0) {
        OasEntity* ae = game_player_entity(g, attacker);
        if (ae) {
            float dx = ae->pos.x - ve->pos.x;
            float dz = ae->pos.z - ve->pos.z;
            float len = sqrtf(dx * dx + dz * dz);
            if (len > 0.1f) {
                g->last_hit_dir = (Vector2){ dx / len, dz / len };
                g->last_hit_timer = 0.8f;
            }
        }
    }

    /* Feedback flashes (only applies if victim/attacker is the local player) */
    if (victim == g->local_player_slot) {
        g->pain_flash = 0.3f;
        float pain_shake = oas_clampf((float)dmg / 50.0f * 0.7f, 0.1f, 0.9f);
        g->cam_shake += pain_shake;
        if (g->cam_shake > 1.5f) g->cam_shake = 1.5f;
        snd_play(SND_PAIN);
    }
    if (attacker == g->local_player_slot && victim != attacker) {
        g->hit_flash = 0.15f;
        snd_play(SND_HIT);
        /* Floating damage number at victim's position */
        if (g->dmg_number_count < 16) {
            DmgNumber* dn = &g->dmg_numbers[g->dmg_number_count++];
            dn->pos   = ve->pos;
            dn->pos.y += 1.8f;
            dn->value = dmg + absorbed;
            dn->timer = 1.2f;
        }
    }

    if (ve->health <= 0) {
        ve->flags |= EF_DEAD;
        g->deaths[victim]++;
        script_on_player_death(g, victim, attacker, weapon);

        const char* wname = "unknown";
        const WeaponDef* wd = weapons_get(g, weapon);
        if (wd) wname = wd->name;

        /* Record killer info if the local player was killed */
        if (victim == g->local_player_slot) {
            g->last_killer_slot   = (attacker != victim) ? attacker : -1;
            g->last_killer_weapon = weapon;
            const char* killer = (attacker >= 0 && attacker != victim)
                                 ? g->player_names[attacker] : "world";
            LOG_EVENT("death victim=%s killer=%s weapon=%s",
                      g->player_names[victim], killer, wname);
            char ss[64];
            snprintf(ss, sizeof(ss), "death_%s_%s", killer, wname);
            log_auto_screenshot_request(ss);
        }
        if (attacker >= 0 && attacker != victim) {
            g->score[attacker]++;
            if (team_mode) {
                uint8_t t = g->player_teams[attacker];
                if (t == 1 || t == 2) g->team_score[t]++;
            }
            /* Kill confirm + streak for local player */
            if (attacker == g->local_player_slot) {
                g->kill_confirm_timer = 0.6f;
                g->kill_streak_timer  = 4.0f;
                g->kill_streak_count++;
                snd_play(SND_KILL_CONFIRM);

                /* --- Announcer --- */
                {
                    bool announced = false;

                    /* First blood: very first kill of the match */
                    if (!g->first_blood_done) {
                        g->first_blood_done = true;
                        game_announce(g, "FIRST BLOOD!", (Color){255, 60, 60, 255}, false);
                        announced = true;
                    }

                    /* Multi-kill window: another kill within 3s of the last one */
                    if (!announced) {
                        if (g->multikill_timer > 0.0f) {
                            g->multikill_count++;
                        } else {
                            g->multikill_count = 1;
                        }
                        g->multikill_timer = 3.0f;

                        if (g->multikill_count >= 2) {
                            const char* mk_msgs[] = {
                                "DOUBLE KILL!", "TRIPLE KILL!",
                                "ULTRA KILL!", "MONSTER KILL!"
                            };
                            int idx = g->multikill_count - 2;
                            if (idx > 3) idx = 3;
                            game_announce(g, mk_msgs[idx],
                                          (Color){255, 180, 20, 255}, (idx >= 1));
                            announced = true;
                        }
                    } else {
                        /* Not a multi-kill context this kill — open a fresh window */
                        g->multikill_count = 1;
                        g->multikill_timer = 3.0f;
                    }

                    /* Killing spree milestones */
                    if (!announced) {
                        const char* spree_msg = NULL;
                        bool spree_big = false;
                        switch (g->kill_streak_count) {
                            case  3: spree_msg = "KILLING SPREE!"; break;
                            case  5: spree_msg = "RAMPAGE!";       break;
                            case  7: spree_msg = "DOMINATING!";    spree_big = true; break;
                            case 10: spree_msg = "UNSTOPPABLE!";   spree_big = true; break;
                            case 15: spree_msg = "GODLIKE!";       spree_big = true; break;
                            case 20: spree_msg = "WICKED SICK!";   spree_big = true; break;
                        }
                        if (spree_msg)
                            game_announce(g, spree_msg, (Color){255, 100, 20, 255}, spree_big);
                    }
                }

                LOG_EVENT("kill attacker=%s victim=%s weapon=%s streak=%d",
                          g->player_names[attacker], g->player_names[victim],
                          wname, g->kill_streak_count);
                char ss[64];
                snprintf(ss, sizeof(ss), "kill_%s_%s", g->player_names[victim], wname);
                log_auto_screenshot_request(ss);
            } else {
                /* Log all kills even when not involving local player */
                LOG_EVENT("kill attacker=%s victim=%s weapon=%s",
                          g->player_names[attacker], g->player_names[victim], wname);
            }
        } else {
            g->score[victim]--;
        }

        /* CTF: if the victim was carrying a flag, drop it */
        if (g->mode == OAS_MODE_CTF) {
            for (int t = 1; t <= 2; t++) {
                if (g->flag_carrier[t] == victim) {
                    g->flag_carrier[t] = -1;
                    g->flag_return_timer[t] = 30.0f;  /* auto-return after 30s */
                    /* Move flag entity to drop position */
                    if (g->flag_ent_slot[t] >= 0) {
                        OasEntity* fe = &g->ents[g->flag_ent_slot[t]];
                        fe->pos = ve->pos;
                        fe->pos.y = 0.0f;
                        fe->flags &= ~EF_FLAG_CARRIED;
                        fe->flags |= EF_FLAG_DROPPED;
                    }
                }
            }
        }

        /* Death sound — spatial for others, centered for self */
        if (victim == g->local_player_slot) {
            snd_play(SND_DEATH);
        } else {
            OasEntity* me = game_player_entity(g, g->local_player_slot);
            if (me) snd_play_at(SND_DEATH, ve->pos, me->pos, me->yaw);
        }

        /* Add to kill log */
        if (g->killlog_count < 8) {
            KillLogEntry* k = &g->killlog[g->killlog_count++];
            strncpy(k->attacker,
                    (attacker >= 0 && attacker != victim) ? g->player_names[attacker] : "",
                    sizeof(k->attacker) - 1);
            strncpy(k->victim, g->player_names[victim], sizeof(k->victim) - 1);
            k->weapon = weapon;
            k->time = 5.0f;
        }

        /* Bot chatter — killer or victim bots occasionally say something.
         * Keeps singleplayer from feeling silent. */
        if (attacker >= 0 && attacker != victim && g->player_is_bot[attacker]) {
            /* 15% chance for killer bot to trash-talk */
            if (GetRandomValue(0, 99) < 15) {
                static const char* killer_lines[] = {
                    "Too easy.", "gg", "Skill issue.", "Next.",
                    "Haha!", "Try harder.", "Got 'em.",
                    "That was satisfying.", "You should aim better.",
                    "Better luck next time.", "Who's next?"
                };
                const char* line = killer_lines[GetRandomValue(0,
                    (int)(sizeof(killer_lines)/sizeof(killer_lines[0])) - 1)];
                game_chat_push(g, g->player_names[attacker],
                               g->player_teams[attacker], line);
            }
        }
        if (g->player_is_bot[victim]) {
            /* 8% chance for victim bot to react */
            if (GetRandomValue(0, 99) < 8) {
                static const char* victim_lines[] = {
                    "No way!", "Cheater.", "Lucky shot.",
                    "I'll get you next time.", "Cheap kill.",
                    "Bah.", "Ouch.", "Not fair!"
                };
                const char* line = victim_lines[GetRandomValue(0,
                    (int)(sizeof(victim_lines)/sizeof(victim_lines[0])) - 1)];
                game_chat_push(g, g->player_names[victim],
                               g->player_teams[victim], line);
            }
        }

        /* Spawn a small cloud of gib effects at the death position. These are
         * short-lived ENT_EFFECT entities of kind=3 that render and tumble
         * for a second or two before vanishing. */
        for (int g_i = 0; g_i < 8; g_i++) {
            OasEntity* gib = alloc_entity(g, ENT_EFFECT);
            if (!gib) break;
            gib->pos = ve->pos;
            gib->pos.y += 1.0f + ((GetRandomValue(0, 100) - 50) * 0.01f);
            /* Random initial velocity (feet-ish explosion) */
            float ang = GetRandomValue(0, 628) * 0.01f;
            float pwr = 3.0f + GetRandomValue(0, 50) * 0.1f;
            gib->vel.x = cosf(ang) * pwr;
            gib->vel.z = sinf(ang) * pwr;
            gib->vel.y = 4.0f + GetRandomValue(0, 40) * 0.1f;
            gib->lifetime = 1.6f + GetRandomValue(0, 40) * 0.01f;
            gib->team = 3;   /* kind=3 means "gib" in render code */
            gib->weapon = (uint8_t)GetRandomValue(0, 3);   /* variant */
            /* Encode a color tint into pitch (hack) */
            gib->pitch = (float)GetRandomValue(80, 120);
        }

        /* Drop a weapon/ammo pickup where the victim died — gives others
         * a reason to engage kills. Prefers the weapon they were holding
         * if it had ammo; otherwise drops whatever they had most of. */
        if (g->mode != OAS_MODE_SANDBOX) {
            int drop_kind = 0;      /* which PICKUP_* */
            int drop_weapon = -1;
            /* Priority: held weapon first if it had ammo */
            if (ve->weapon == 1 && ve->ammo[1] >= 2) {
                drop_weapon = 1; drop_kind = PICKUP_SHELLS;
            } else if (ve->weapon == 2 && ve->ammo[2] >= 1) {
                drop_weapon = 2; drop_kind = PICKUP_ROCKETS;
            } else if (ve->weapon == 3 && ve->ammo[3] >= 1) {
                drop_weapon = 3; drop_kind = PICKUP_RAILS;
            } else {
                /* Pick the highest-ammo non-pistol */
                int best = 0, best_kind = 0;
                if (ve->ammo[2] >= 1) { best = ve->ammo[2]; drop_weapon = 2; best_kind = PICKUP_ROCKETS; }
                if (ve->ammo[3] * 3 > best) { best = ve->ammo[3] * 3; drop_weapon = 3; best_kind = PICKUP_RAILS; }
                if (ve->ammo[1] / 2 > best) { best = ve->ammo[1] / 2; drop_weapon = 1; best_kind = PICKUP_SHELLS; }
                drop_kind = best_kind;
            }
            if (drop_weapon > 0 && drop_kind > 0) {
                OasEntity* pk = alloc_entity(g, ENT_PICKUP);
                if (pk) {
                    pk->pos = ve->pos;
                    pk->pos.y = 0.3f;
                    pk->team = (uint8_t)drop_kind;
                    pk->owner = 0xFF;
                    pk->flags = 0;   /* available immediately */
                    pk->lifetime = 20.0f;   /* dropped pickups self-destruct */
                    pk->respawn_timer = 0;
                    /* Mark as "dropped" via the weapon field so update/render
                     * can tell it apart from map pickups. */
                    pk->weapon = (uint8_t)drop_weapon;
                    pk->armor = 1;   /* sentinel: this is a dropped (non-respawning) pickup */
                }
            }
        }

        ve->respawn_timer = 3.0f;
    }
}

void game_spawn_effect(Game* g, Vector3 pos, float lifetime, int kind) {
    OasEntity* e = alloc_entity(g, ENT_EFFECT);
    if (!e) return;
    e->pos = pos;
    e->lifetime = lifetime;
    e->team = (uint8_t)kind;
}

void game_spawn_impact(Game* g, Vector3 pos, int hit_flesh) {
    OasEntity* e = alloc_entity(g, ENT_EFFECT);
    if (!e) return;
    e->pos = pos;
    e->lifetime = 0.12f;
    e->team = 4;            /* kind: hitscan impact puff */
    e->weapon = (uint8_t)hit_flesh;   /* 0 = wall/concrete, 1 = flesh */
}

void game_apply_cmd(Game* g, int slot, const OasCmd* cmd) {
    OasEntity* e = game_player_entity(g, slot);
    if (!e) return;
    if (e->flags & EF_DEAD) return;

    /* Spawn protection breaks on firing — not movement, so bots (who always
     * move) aren't instantly stripped of protection the tick they respawn. */
    if (e->spawn_protect > 0.0f) {
        if (cmd->buttons & (CMD_FIRE | CMD_ALT_FIRE)) {
            e->spawn_protect = 0.0f;
        }
    }

    e->yaw = cmd->yaw;
    e->pitch = cmd->pitch;
    player_move(g, e, cmd, OAS_TICK_DT);
    if (cmd->weapon_select > 0 && cmd->weapon_select <= OAS_MAX_WEAPONS) {
        int want = cmd->weapon_select - 1;
        if (e->ammo[want] > 0 || want == 0) {
            /* Track previous weapon for Q quick-switch (local player only) */
            if ((int)e->owner == g->local_player_slot && e->weapon != (uint8_t)want) {
                g_last_weapon = e->weapon;
                g_curr_weapon = (uint8_t)want;
                snd_play(SND_WEAPON_SWITCH);
            }
            e->weapon = (uint8_t)want;
        }
    }
    if (cmd->buttons & CMD_FIRE)     weapons_fire(g, e, false);
    if (cmd->buttons & CMD_ALT_FIRE) weapons_fire(g, e, true);

    /* Pickup collision */
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* p = &g->ents[i];
        if (!p->active || p->type != ENT_PICKUP) continue;
        if (p->flags & EF_PICKED_UP) continue;
        float d = Vector3Distance(p->pos, e->pos);
        if (d < 1.2f) {
            switch (p->team) {
                case PICKUP_ARMOR:    e->armor = (e->armor + 50) > 150 ? 150 : e->armor + 50; break;
                case PICKUP_HEALTH:   e->health = (e->health + 25) > 100 ? 100 : e->health + 25; break;
                case PICKUP_ROCKETS:  e->ammo[2] += 5; break;
                case PICKUP_RAILS:    e->ammo[3] += 3; break;
                case PICKUP_SHELLS:   e->ammo[1] += 10; break;
                case PICKUP_MG_AMMO:  e->ammo[4] += 25; break;
                case PICKUP_QUAD:
                    g->quad_time[e->owner] = 30.0f;
                    if ((int)e->owner == g->local_player_slot) snd_play(SND_QUAD_PICKUP);
                    break;
                case PICKUP_MEGAHEALTH:
                    e->health = 150;
                    g->megahealth_decay[e->owner] = 20.0f;  /* 20s to decay from 150→100 */
                    if ((int)e->owner == g->local_player_slot) snd_play(SND_MEGA_PICKUP);
                    break;
            }
            script_on_pickup(g, slot, p->team);
            p->flags |= EF_PICKED_UP;
            /* Dropped pickups (armor == 1 sentinel) vanish on pickup instead of
             * respawning. Map pickups respawn on a 15s timer as before. */
            if (p->armor == 1) {
                p->active = 0;
            } else {
                p->respawn_timer = 15.0f;
            }
            /* Pickup chime for the local player only */
            if ((int)e->owner == g->local_player_slot) {
                snd_play(SND_PICKUP);
            }
        }
    }

    /* CTF flag interactions */
    if (g->mode == OAS_MODE_CTF) {
        uint8_t my_team = g->player_teams[slot];
        for (int t = 1; t <= 2; t++) {
            if (g->flag_ent_slot[t] < 0) continue;
            OasEntity* fe = &g->ents[g->flag_ent_slot[t]];
            if (!fe->active) continue;
            float d = Vector3Distance(fe->pos, e->pos);

            if (t == my_team) {
                /* My own team's flag — two possible interactions */
                /* 1. If carrying enemy flag AND our flag is home: capture! */
                int enemy_team = (my_team == 1) ? 2 : 1;
                if (g->flag_carrier[enemy_team] == slot &&
                    (fe->flags & EF_FLAG_AT_BASE) && d < 1.5f) {
                    /* Score the capture */
                    g->team_score[my_team]++;
                    g->score[slot] += 5;   /* bonus to personal score */
                    script_on_flag_captured(g, slot, my_team);
                    LOG_EVENT("flag_captured team=%d carrier=%s score=%d-%d",
                              my_team, g->player_names[slot],
                              g->team_score[1], g->team_score[2]);
                    if (slot == g->local_player_slot || true) {
                        char ss[32];
                        snprintf(ss, sizeof(ss), "flag_cap_team%d", my_team);
                        log_auto_screenshot_request(ss);
                    }
                    /* Return enemy flag to its home */
                    if (g->flag_ent_slot[enemy_team] >= 0) {
                        OasEntity* ef = &g->ents[g->flag_ent_slot[enemy_team]];
                        ef->pos = g->flag_home[enemy_team];
                        ef->flags = EF_FLAG_AT_BASE;
                    }
                    g->flag_carrier[enemy_team] = -1;
                    g->flag_return_timer[enemy_team] = 0;
                    /* Announcement */
                    snprintf(g->ctf_announce, sizeof(g->ctf_announce),
                             "%s TEAM CAPTURED THE FLAG!",
                             my_team == 1 ? "RED" : "BLUE");
                    g->ctf_announce_timer = 4.0f;
                    if (g->local_player_slot == slot) snd_play(SND_PICKUP);
                    /* Bot chatter on capture */
                    if (g->player_is_bot[slot] && GetRandomValue(0, 99) < 40) {
                        static const char* cap_lines[] = {
                            "Got it!", "Score!", "Who's the champion now?",
                            "Point for us!", "That's how it's done.",
                            "Flag captured!", "Too easy!",
                        };
                        const char* line = cap_lines[GetRandomValue(0,
                            (int)(sizeof(cap_lines)/sizeof(cap_lines[0])) - 1)];
                        game_chat_push(g, g->player_names[slot],
                                       g->player_teams[slot], line);
                    }
                }
                /* 2. If own flag is dropped and I touch it, return it */
                if ((fe->flags & EF_FLAG_DROPPED) && d < 1.5f) {
                    fe->pos = g->flag_home[my_team];
                    fe->flags = EF_FLAG_AT_BASE;
                    g->flag_return_timer[my_team] = 0;
                    g->score[slot] += 1;   /* small return bonus */
                    snprintf(g->ctf_announce, sizeof(g->ctf_announce),
                             "%s FLAG RETURNED", my_team == 1 ? "RED" : "BLUE");
                    g->ctf_announce_timer = 2.0f;
                    if ((int)e->owner == g->local_player_slot) snd_play(SND_PICKUP);
                    if (g->player_is_bot[slot] && GetRandomValue(0, 99) < 25) {
                        static const char* ret_lines[] = {
                            "Got our flag back.", "Saved it.",
                            "Defense wins games.", "Returned!",
                        };
                        const char* line = ret_lines[GetRandomValue(0,
                            (int)(sizeof(ret_lines)/sizeof(ret_lines[0])) - 1)];
                        game_chat_push(g, g->player_names[slot],
                                       g->player_teams[slot], line);
                    }
                }
            } else {
                /* Enemy team's flag — pick it up if touched */
                if (!(fe->flags & EF_FLAG_CARRIED) && d < 1.5f) {
                    g->flag_carrier[t] = slot;
                    fe->flags = EF_FLAG_CARRIED;
                    script_on_flag_taken(g, slot, t);
                    g->flag_return_timer[t] = 0;
                    snprintf(g->ctf_announce, sizeof(g->ctf_announce),
                             "%s HAS THE %s FLAG!",
                             g->player_names[slot],
                             t == 1 ? "RED" : "BLUE");
                    g->ctf_announce_timer = 2.5f;
                    if ((int)e->owner == g->local_player_slot) snd_play(SND_PICKUP);
                    if (g->player_is_bot[slot] && GetRandomValue(0, 99) < 30) {
                        static const char* grab_lines[] = {
                            "Got the flag!", "Incoming!",
                            "Cover me!", "I have it!",
                            "Heading back!",
                        };
                        const char* line = grab_lines[GetRandomValue(0,
                            (int)(sizeof(grab_lines)/sizeof(grab_lines[0])) - 1)];
                        game_chat_push(g, g->player_names[slot],
                                       g->player_teams[slot], line);
                    }
                }
            }
        }
    }
}

void game_tick(Game* g) {
    if (g->paused) return;
    g->tick++;
    g->round_time += OAS_TICK_DT;
    script_on_tick(g, OAS_TICK_DT);

    /* Bots think */
    for (int slot = 0; slot < OAS_MAX_PLAYERS; slot++) {
        if (g->player_connected[slot] && g->player_is_bot[slot]) {
            OasCmd bc = bot_think(g, slot);
            game_apply_cmd(g, slot, &bc);
        }
    }

    /* Projectiles and effects */
    weapons_tick(g, OAS_TICK_DT);
    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = &g->ents[i];
        if (!e->active) continue;
        if (e->type == ENT_EFFECT) {
            /* Gibs (team == 3) are physics-animated — apply gravity and update
             * position so they tumble through the air before vanishing. */
            if (e->team == 3) {
                e->vel.y -= OAS_GRAVITY * OAS_TICK_DT;
                e->pos.x += e->vel.x * OAS_TICK_DT;
                e->pos.y += e->vel.y * OAS_TICK_DT;
                e->pos.z += e->vel.z * OAS_TICK_DT;
                /* Crude ground stick so they don't fall through floor */
                if (e->pos.y < 0.1f) {
                    e->pos.y = 0.1f;
                    e->vel.y = -e->vel.y * 0.3f;  /* small bounce */
                    e->vel.x *= 0.5f;
                    e->vel.z *= 0.5f;
                }
            }
            e->lifetime -= OAS_TICK_DT;
            if (e->lifetime <= 0) e->active = 0;
        } else if (e->type == ENT_PICKUP && (e->flags & EF_PICKED_UP)) {
            e->respawn_timer -= OAS_TICK_DT;
            if (e->respawn_timer <= 0) e->flags &= ~EF_PICKED_UP;
        } else if (e->type == ENT_PICKUP && e->armor == 1 && e->lifetime > 0) {
            /* Dropped pickup — decays after lifetime expires */
            e->lifetime -= OAS_TICK_DT;
            if (e->lifetime <= 0) e->active = 0;
        } else if (e->type == ENT_PLAYER && (e->flags & EF_DEAD)) {
            if (e->respawn_timer > 0) {
                e->respawn_timer -= OAS_TICK_DT;
                if (e->respawn_timer <= 0) game_respawn_player(g, e->owner);
            }
        }
        if (e->fire_anim > 0) e->fire_anim -= OAS_TICK_DT;
        if (e->spawn_protect > 0) e->spawn_protect -= OAS_TICK_DT;
    }

    /* Decay UI feedback */
    if (g->hit_flash > 0)       g->hit_flash      -= OAS_TICK_DT;
    if (g->pain_flash > 0)      g->pain_flash     -= OAS_TICK_DT;
    if (g->last_hit_timer > 0)  g->last_hit_timer -= OAS_TICK_DT;
    if (g->cam_shake > 0) {
        g->cam_shake -= OAS_TICK_DT * 8.0f;
        if (g->cam_shake < 0.0f) g->cam_shake = 0.0f;
    }
    if (g->ctf_announce_timer > 0) g->ctf_announce_timer -= OAS_TICK_DT;

    /* Powerup timers */
    for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
        if (g->quad_time[i] > 0) {
            g->quad_time[i] -= OAS_TICK_DT;
            if (g->quad_time[i] < 0) g->quad_time[i] = 0;
        }
        if (g->megahealth_decay[i] > 0) {
            g->megahealth_decay[i] -= OAS_TICK_DT;
            OasEntity* pe = game_player_entity(g, i);
            if (pe && !(pe->flags & EF_DEAD) && pe->health > 100) {
                /* Drain at 2.5 HP/s — 20s to go from 150 to 100 */
                pe->health -= 1;
                if (pe->health < 100) pe->health = 100;
            }
            if (g->megahealth_decay[i] < 0) g->megahealth_decay[i] = 0;
        }
    }
    if (g->kill_confirm_timer > 0) g->kill_confirm_timer -= OAS_TICK_DT;
    if (g->kill_streak_timer  > 0) {
        g->kill_streak_timer -= OAS_TICK_DT;
        if (g->kill_streak_timer <= 0) g->kill_streak_count = 0;
    }
    if (g->multikill_timer  > 0) g->multikill_timer  -= OAS_TICK_DT;
    if (g->announcer_timer  > 0) g->announcer_timer  -= OAS_TICK_DT;
    /* Float damage numbers upward and expire them */
    {
        int w = 0;
        for (int i = 0; i < g->dmg_number_count; i++) {
            g->dmg_numbers[i].timer -= OAS_TICK_DT;
            g->dmg_numbers[i].pos.y += OAS_TICK_DT * 1.5f;
            if (g->dmg_numbers[i].timer > 0)
                g->dmg_numbers[w++] = g->dmg_numbers[i];
        }
        g->dmg_number_count = w;
    }
    game_chat_tick(g, OAS_TICK_DT);

    /* Periodic state snapshot — every 5 seconds */
    g->snap_timer -= OAS_TICK_DT;
    if (g->snap_timer <= 0.0f) {
        g->snap_timer = 5.0f;

        /* Count live entities */
        int ent_count = 0;
        for (int i = 0; i < g->ent_count; i++)
            if (g->ents[i].active) ent_count++;

        /* Build compact per-player string */
        char players[512];
        int  plen = 0;
        for (int i = 0; i < OAS_MAX_PLAYERS && plen < 480; i++) {
            if (!g->player_connected[i]) continue;
            OasEntity* pe = game_player_entity(g, i);
            const char* state = (pe && !(pe->flags & EF_DEAD)) ? "alive" : "dead";
            int hp = pe ? pe->health : 0;
            int w  = pe ? pe->weapon : -1;
            plen += snprintf(players + plen, sizeof(players) - (size_t)plen,
                             " %s%s:%s/hp=%d/w=%d/s=%d",
                             g->player_names[i],
                             g->player_is_bot[i] ? "(b)" : "",
                             state, hp, w, g->score[i]);
        }

        LOG_I("[SNAP] t=%.1f mode=%d map=%s team1=%d team2=%d ents=%d%s",
              g->round_time, g->mode, g->map_name,
              g->team_score[1], g->team_score[2],
              ent_count, players);
    }

    /* CTF: update flag positions and return timers */
    if (g->mode == OAS_MODE_CTF) {
        for (int t = 1; t <= 2; t++) {
            if (g->flag_ent_slot[t] < 0) continue;
            OasEntity* fe = &g->ents[g->flag_ent_slot[t]];
            if (!fe->active) continue;

            int carrier = g->flag_carrier[t];
            if (carrier >= 0) {
                /* Flag stays with carrier */
                OasEntity* ce = game_player_entity(g, carrier);
                if (ce && !(ce->flags & EF_DEAD)) {
                    fe->pos = ce->pos;
                    fe->pos.y += 1.2f;   /* hover above their head */
                }
            } else if (fe->flags & EF_FLAG_DROPPED) {
                /* Count down to auto-return */
                g->flag_return_timer[t] -= OAS_TICK_DT;
                if (g->flag_return_timer[t] <= 0) {
                    fe->pos = g->flag_home[t];
                    fe->flags = EF_FLAG_AT_BASE;
                    snprintf(g->ctf_announce, sizeof(g->ctf_announce),
                             "%s FLAG AUTO-RETURNED", t == 1 ? "RED" : "BLUE");
                    g->ctf_announce_timer = 2.0f;
                }
            }
        }
    }
    for (int k = 0; k < g->killlog_count; k++) {
        g->killlog[k].time -= OAS_TICK_DT;
    }
    /* Compact kill log */
    int w = 0;
    for (int k = 0; k < g->killlog_count; k++) {
        if (g->killlog[k].time > 0) g->killlog[w++] = g->killlog[k];
    }
    g->killlog_count = w;

    /* Match end */
    if (!g->match_ended) {
        /* Time limit — applies to all scoring modes. On timeout, highest
         * score wins (team scores for team modes, per-player for FFA). */
        if (g->time_limit > 0.0f && g->round_time >= g->time_limit) {
            if (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF) {
                g->match_ended = true;
                g->winner_slot = -1;
                /* Higher team score wins; equal = no winner (draw) */
                if (g->team_score[1] > g->team_score[2])      g->winner_team = 1;
                else if (g->team_score[2] > g->team_score[1]) g->winner_team = 2;
                else                                           g->winner_team = 0;
                g->match_end_timer = 0.0f;
            } else if (g->mode == OAS_MODE_ARENA) {
                int best_slot = -1, best_score = -99999;
                for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
                    if (!g->player_connected[i]) continue;
                    if (g->score[i] > best_score) {
                        best_score = g->score[i];
                        best_slot = i;
                    }
                }
                g->match_ended = true;
                g->winner_slot = best_slot;
                g->winner_team = 0;
                g->match_end_timer = 0.0f;
            }
        }
        if (!g->match_ended && g->mode == OAS_MODE_ARENA) {
            for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
                if (g->score[i] >= g->frag_limit) {
                    g->match_ended = true;
                    g->winner_slot = i;
                    g->winner_team = 0;
                    g->match_end_timer = 0.0f;
                    break;
                }
            }
        } else if (!g->match_ended &&
                   (g->mode == OAS_MODE_TDM || g->mode == OAS_MODE_CTF)) {
            for (int t = 1; t <= 2; t++) {
                if (g->team_score[t] >= g->frag_limit) {
                    g->match_ended = true;
                    g->winner_slot = -1;
                    g->winner_team = t;
                    g->match_end_timer = 0.0f;
                    break;
                }
            }
        }
    } else {
        g->match_end_timer += OAS_TICK_DT;
        /* Auto-restart after 8 seconds: reset scores, rotate map every N rounds. */
        if (g->match_end_timer >= 8.0f) {
            game_restart_match(g);
        }
    }
    /* Fire match-end hook exactly once on the tick match_ended becomes true */
    if (g->match_ended && g->match_end_timer == 0.0f) {
        script_on_match_end(g, g->winner_slot, g->winner_team);
        g->match_end_timer = OAS_TICK_DT;   /* advance past 0 so hook fires once */

        /* Structured event log + match summary */
        const char* winner_name = "nobody";
        if (g->winner_slot >= 0 && g->winner_slot < OAS_MAX_PLAYERS)
            winner_name = g->player_names[g->winner_slot];
        else if (g->winner_team == 1) winner_name = "RED";
        else if (g->winner_team == 2) winner_name = "BLUE";
        LOG_EVENT("match_end map=%s mode=%d winner=%s score=%d/%d",
                  g->map_name, g->mode, winner_name,
                  g->team_score[1], g->team_score[2]);

        /* Per-player summary */
        LOG_I("[SUMMARY] --- Match ended on %s ---", g->map_name);
        for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
            if (!g->player_connected[i]) continue;
            LOG_I("[SUMMARY] %s%s  K=%d D=%d score=%d",
                  g->player_names[i],
                  g->player_is_bot[i] ? "(bot)" : "",
                  g->score[i] > 0 ? g->score[i] : 0,
                  g->deaths[i],
                  g->score[i]);
        }
        log_auto_screenshot_request("match_end");
    }
}

/* ---- Match restart / map rotation ---- */

/* Map rotation tables per gamemode. Keep these in sync with the maps that
 * exist in assets/maps/. If a mode has only one map, it just replays it. */
static const char* MAP_ROT_FFA[] = { "dm_highrise", "dm_bunker", "dm_tower", "dm_arena", "dm_vertigo", NULL };
static const char* MAP_ROT_TDM[] = { "dm_highrise", "dm_bunker", "dm_tower", "dm_arena", "dm_vertigo", NULL };
static const char* MAP_ROT_CTF[] = { "ctf_twin", NULL };

/* How many matches on a given map before rotating. With 2 matches per map,
 * the "current map" stays long enough for players to settle in but eventually
 * rotates. */
/* OAS_MATCHES_PER_MAP defined in common.h so render.c can read it too */

static void get_map_rotation(const Game* g, const char* const** out_list, int* out_count) {
    const char* const* list = MAP_ROT_FFA;
    switch (g->mode) {
        case OAS_MODE_TDM: list = MAP_ROT_TDM; break;
        case OAS_MODE_CTF: list = MAP_ROT_CTF; break;
        default:           list = MAP_ROT_FFA; break;
    }
    int n = 0;
    while (list[n]) n++;
    *out_list = list;
    *out_count = n;
}

void game_restart_match(Game* g) {
    /* Decide whether to rotate the map */
    const char* const* rot;
    int rot_n;
    get_map_rotation(g, &rot, &rot_n);
    g->matches_on_map++;
    bool rotate = (rot_n > 1) && (g->matches_on_map >= OAS_MATCHES_PER_MAP);
    const char* next_map = g->map_name;
    if (rotate) {
        /* Find current map index in rotation and pick next */
        int idx = 0;
        for (int i = 0; i < rot_n; i++) {
            if (strcmp(rot[i], g->map_name) == 0) { idx = i; break; }
        }
        idx = (idx + 1) % rot_n;
        next_map = rot[idx];
        g->matches_on_map = 0;
    }

    /* Reset scores, match-end flags, kill log */
    memset(g->score, 0, sizeof(g->score));
    memset(g->deaths, 0, sizeof(g->deaths));
    memset(g->team_score, 0, sizeof(g->team_score));
    g->killlog_count = 0;
    g->match_ended = false;
    g->match_end_timer = 0.0f;
    g->winner_slot = -1;
    g->winner_team = 0;
    g->round_time = 0.0f;
    g->ctf_announce_timer = 0.0f;
    g->ctf_announce[0]    = '\0';
    g->kill_streak_count  = 0;
    g->kill_streak_timer  = 0.0f;
    g->announcer_text[0]  = '\0';
    g->announcer_timer    = 0.0f;
    g->multikill_count    = 0;
    g->multikill_timer    = 0.0f;
    g->first_blood_done   = false;

    /* If rotating, load the next map; otherwise just respawn everyone on the
     * same map and reset pickup/flag state. */
    if (rotate) {
        game_load_map(g, next_map);
    } else {
        /* Reset pickups */
        for (int i = 0; i < g->ent_count; i++) {
            OasEntity* e = &g->ents[i];
            if (e->active && e->type == ENT_PICKUP) {
                e->flags &= ~EF_PICKED_UP;
                e->respawn_timer = 0;
            }
        }
        /* Reset flags to home bases */
        if (g->mode == OAS_MODE_CTF) {
            for (int t = 1; t <= 2; t++) {
                if (g->flag_ent_slot[t] >= 0) {
                    OasEntity* fe = &g->ents[g->flag_ent_slot[t]];
                    fe->pos = g->flag_home[t];
                    fe->flags = EF_FLAG_AT_BASE;
                }
                g->flag_carrier[t] = -1;
                g->flag_return_timer[t] = 0;
            }
        }
        /* Respawn all connected players */
        for (int slot = 0; slot < OAS_MAX_PLAYERS; slot++) {
            if (g->player_connected[slot]) game_respawn_player(g, slot);
        }
    }

    game_announce(g, "FIGHT!", (Color){100, 255, 100, 255}, true);
}

/* Per-frame input buffers. Accumulated in game_poll_input (called every frame
 * from main.c) and consumed in game_build_local_cmd (called once per tick).
 * This is necessary because IsKeyPressed / GetMouseWheelMove are frame-scoped:
 * if we only sampled them in the tick, keypresses happening on frames between
 * ticks (at 1000+ FPS vs 60Hz tick) would be silently lost.
 *
 * Mouse delta is also accumulated here. At uncapped FPS (2000+), raylib's
 * PollInputEvents resets the delta accumulator every frame. game_build_local_cmd
 * runs at 60Hz, so calling GetMouseDelta() there directly discards ~32/33 frames
 * of movement. Accumulating here and consuming once per tick recovers all of it. */
static uint8_t  g_pending_weapon_select = 0;
static bool     g_pending_quick_switch  = false;
static float    g_pending_wheel         = 0.0f;
static Vector2  g_pending_mouse         = {0.0f, 0.0f};

void game_poll_input(Game* g) {
    (void)g;
    int wcount = weapons_count(g);
    for (int k = KEY_ONE; k < KEY_ONE + wcount; k++) {
        if (IsKeyPressed(k)) g_pending_weapon_select = (uint8_t)(k - KEY_ONE + 1);
    }
    if (IsKeyPressed(KEY_Q)) g_pending_quick_switch = true;
    g_pending_wheel += GetMouseWheelMove();
    Vector2 md = GetMouseDelta();
    g_pending_mouse.x += md.x;
    g_pending_mouse.y += md.y;
}

void game_build_local_cmd(Game* g) {
    OasCmd c = {0};
    c.tick = g->tick;
    if (g->paused) {
        c.yaw = g->local_cmd.yaw;
        c.pitch = g->local_cmd.pitch;
        g->local_cmd = c;
        return;
    }
    /* When chat/console is open, freeze movement/firing but keep facing
     * direction so we don't suddenly snap when closed. */
    if (g->chat_open || console_is_open()) {
        g_pending_mouse = (Vector2){0.0f, 0.0f};
        c.yaw = g->local_cmd.yaw;
        c.pitch = g->local_cmd.pitch;
        g->local_cmd = c;
        return;
    }
    if (IsKeyDown(KEY_W)) c.forward += 1.0f;
    if (IsKeyDown(KEY_S)) c.forward -= 1.0f;
    if (IsKeyDown(KEY_D)) c.strafe  += 1.0f;
    if (IsKeyDown(KEY_A)) c.strafe  -= 1.0f;
    if (IsKeyDown(KEY_SPACE))        c.buttons |= CMD_JUMP;
    if (IsKeyDown(KEY_LEFT_CONTROL)) c.buttons |= CMD_CROUCH;
    if (IsKeyDown(KEY_E))            c.buttons |= CMD_USE;
    if (IsMouseButtonDown(MOUSE_BUTTON_LEFT))  c.buttons |= CMD_FIRE;
    if (IsMouseButtonDown(MOUSE_BUTTON_RIGHT)) c.buttons |= CMD_ALT_FIRE;

    /* Consume accumulated mouse delta (summed across all frames since last tick). */
    Vector2 md = g_pending_mouse;
    g_pending_mouse = (Vector2){0.0f, 0.0f};
    /* Periodic log: shows per-tick accumulated delta (should be non-zero when moving). */
    {
        static int md_log_counter = 0;
        if (++md_log_counter >= 60) {
            md_log_counter = 0;
            LOG_D("mouse dx=%.3f dy=%.3f sens=%.3f fps=%d",
                  md.x, md.y, g_settings.mouse_sensitivity, GetFPS());
        }
    }
    static float yaw = 0.0f, pitch = 0.0f;
    const float base_sens = 0.0045f;
    float sens = base_sens * g_settings.mouse_sensitivity;
    yaw   -= md.x * sens;
    pitch -= (g_settings.invert_mouse_y ? -md.y : md.y) * sens;
    pitch = oas_clampf(pitch, -1.55f, 1.55f);
    c.yaw = yaw;
    c.pitch = pitch;

    /* Consume buffered weapon-select input — priority: number key > Q > wheel */
    if (g_pending_weapon_select > 0) {
        c.weapon_select = g_pending_weapon_select;
        g_pending_weapon_select = 0;
        g_pending_wheel = 0.0f;  /* cancel any pending wheel — explicit key wins */
    } else if (g_pending_quick_switch) {
        if (g_last_weapon != g_curr_weapon) {
            c.weapon_select = (uint8_t)(g_last_weapon + 1);
        }
        g_pending_quick_switch = false;
    } else if (fabsf(g_pending_wheel) >= 0.5f && g->local_player_slot >= 0) {
        OasEntity* me = game_player_entity(g, g->local_player_slot);
        if (me) {
            int dir = g_pending_wheel > 0 ? 1 : -1;
            int steps = (int)fabsf(g_pending_wheel);
            int nw = weapons_count(g);
            if (steps < 1) steps = 1;
            if (steps > nw) steps = nw;
            int w = me->weapon;
            for (int s = 0; s < steps; s++) {
                int candidate = w;
                for (int tries = 0; tries < nw; tries++) {
                    candidate = (candidate + dir + nw) % nw;
                    if (me->ammo[candidate] > 0 || candidate == 0) {
                        w = candidate;
                        break;
                    }
                }
            }
            c.weapon_select = (uint8_t)(w + 1);
            g_pending_wheel = 0.0f;
        }
    }

    g->local_cmd = c;
}

void game_predict_local(Game* g) {
    /* When we're the host, the server already applied our cmd in its own
     * net_server_poll -> game_apply_cmd path. Running physics again here
     * would double up gravity, friction, and acceleration — causing the
     * "ice skating, bouncing, auto-jumping" feel. Only predict on real
     * remote-server connections where we want input to feel instant. */
    if (g->is_host) return;
    if (g->local_player_slot >= 0) {
        game_apply_cmd(g, g->local_player_slot, &g->local_cmd);
    }
}

/* ---- Chat ---- */

void game_chat_push(Game* g, const char* name, uint8_t team, const char* text) {
    if (!g || !text) return;
    /* Shift older messages down if at capacity */
    int cap = (int)(sizeof(g->chat_log) / sizeof(g->chat_log[0]));
    if (g->chat_log_count >= cap) {
        for (int i = 0; i < cap - 1; i++) g->chat_log[i] = g->chat_log[i + 1];
        g->chat_log_count = cap - 1;
    }
    int i = g->chat_log_count++;
    snprintf(g->chat_log[i].text, sizeof(g->chat_log[i].text),
             "%s: %s", name ? name : "?", text);
    g->chat_log[i].time = 10.0f;   /* visible for 10 seconds */
    g->chat_log[i].team = team;
}

void game_chat_tick(Game* g, float dt) {
    if (!g) return;
    int w = 0;
    for (int i = 0; i < g->chat_log_count; i++) {
        g->chat_log[i].time -= dt;
        /* Keep messages visible while chat is open even if expired */
        if (g->chat_log[i].time > 0 || g->chat_open) {
            if (w != i) g->chat_log[w] = g->chat_log[i];
            w++;
        }
    }
    g->chat_log_count = w;
}
