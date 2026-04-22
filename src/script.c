#include "script.h"
#include "game.h"
#include "weapons.h"
#include "log.h"

#ifdef OAS_WITH_LUA

#include <lua5.4/lua.h>
#include <lua5.4/lauxlib.h>
#include <lua5.4/lualib.h>

static lua_State* L       = NULL;
static Game*      s_game  = NULL;

/* Custom player model paths set by scripts */
static char s_player_model[OAS_MAX_PLAYERS][128];

/* ------------------------------------------------------------------ helpers */

static void push_vec3(lua_State* l, Vector3 v) {
    lua_createtable(l, 0, 3);
    lua_pushnumber(l, v.x); lua_setfield(l, -2, "x");
    lua_pushnumber(l, v.y); lua_setfield(l, -2, "y");
    lua_pushnumber(l, v.z); lua_setfield(l, -2, "z");
}

static Vector3 check_vec3(lua_State* l, int idx) {
    Vector3 v = {0};
    luaL_checktype(l, idx, LUA_TTABLE);
    lua_getfield(l, idx, "x"); v.x = (float)lua_tonumber(l, -1); lua_pop(l, 1);
    lua_getfield(l, idx, "y"); v.y = (float)lua_tonumber(l, -1); lua_pop(l, 1);
    lua_getfield(l, idx, "z"); v.z = (float)lua_tonumber(l, -1); lua_pop(l, 1);
    return v;
}

/* Call a named global function in the oas_hooks table.
 * Push all args before calling, then call with nargs/nret. */
static bool call_hook(const char* fn, int nargs, int nret) {
    if (!L) return false;
    lua_getglobal(L, "oas_hooks");
    if (!lua_istable(L, -1)) { lua_pop(L, 1 + nargs); return false; }
    lua_getfield(L, -1, fn);
    lua_remove(L, -2);  /* remove oas_hooks table */
    if (!lua_isfunction(L, -1)) { lua_pop(L, 1 + nargs); return false; }
    /* rotate function below the args already on stack */
    if (nargs > 0) lua_rotate(L, -(nargs + 1), 1);
    if (lua_pcall(L, nargs, nret, 0) != LUA_OK) {
        LOG_W("[script] %s: %s", fn, lua_tostring(L, -1));
        lua_pop(L, 1);
        return false;
    }
    return true;
}

/* ------------------------------------------------------------------ oas.* API */

/* oas.log(msg) */
static int l_log(lua_State* l) {
    LOG_I("[lua] %s", luaL_checkstring(l, 1));
    return 0;
}

/* oas.get_player(slot) -> table or nil */
static int l_get_player(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    if (slot < 0 || slot >= OAS_MAX_PLAYERS || !s_game->player_connected[slot]) {
        lua_pushnil(l); return 1;
    }
    OasEntity* e = game_player_entity(s_game, slot);
    lua_createtable(l, 0, 12);
    lua_pushinteger(l, slot);        lua_setfield(l, -2, "slot");
    lua_pushstring(l, s_game->player_names[slot]); lua_setfield(l, -2, "name");
    lua_pushinteger(l, s_game->player_teams[slot]); lua_setfield(l, -2, "team");
    lua_pushboolean(l, s_game->player_is_bot[slot]); lua_setfield(l, -2, "is_bot");
    if (e) {
        lua_pushinteger(l, e->health);  lua_setfield(l, -2, "health");
        lua_pushinteger(l, e->armor);   lua_setfield(l, -2, "armor");
        lua_pushinteger(l, e->weapon);  lua_setfield(l, -2, "weapon");
        push_vec3(l, e->pos);           lua_setfield(l, -2, "pos");
        push_vec3(l, e->vel);           lua_setfield(l, -2, "vel");
        lua_pushboolean(l, (e->flags & EF_DEAD) != 0); lua_setfield(l, -2, "dead");
    }
    lua_pushinteger(l, s_game->score[slot]);  lua_setfield(l, -2, "score");
    lua_pushinteger(l, s_game->deaths[slot]); lua_setfield(l, -2, "deaths");
    return 1;
}

/* oas.set_player_health(slot, hp) */
static int l_set_player_health(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    int hp   = (int)luaL_checkinteger(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->health = (int16_t)hp;
    return 0;
}

/* oas.set_player_armor(slot, ar) */
static int l_set_player_armor(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    int ar   = (int)luaL_checkinteger(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->armor = (int16_t)ar;
    return 0;
}

/* oas.set_player_team(slot, team) */
static int l_set_player_team(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    int team = (int)luaL_checkinteger(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) { e->team = (uint8_t)team; s_game->player_teams[slot] = (uint8_t)team; }
    return 0;
}

/* oas.set_player_pos(slot, vec3) */
static int l_set_player_pos(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    Vector3 p = check_vec3(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->pos = p;
    return 0;
}

/* oas.set_player_vel(slot, vec3) */
static int l_set_player_vel(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    Vector3 v = check_vec3(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->vel = v;
    return 0;
}

/* oas.set_player_ammo(slot, weapon_slot, amount) */
static int l_set_player_ammo(lua_State* l) {
    if (!s_game) return 0;
    int slot  = (int)luaL_checkinteger(l, 1);
    int wpn   = (int)luaL_checkinteger(l, 2);
    int ammo  = (int)luaL_checkinteger(l, 3);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e && wpn >= 0 && wpn < OAS_MAX_WEAPONS) e->ammo[wpn] = (uint16_t)ammo;
    return 0;
}

/* oas.set_player_weapon(slot, weapon_slot) */
static int l_set_player_weapon(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    int wpn  = (int)luaL_checkinteger(l, 2);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->weapon = (uint8_t)wpn;
    return 0;
}

/* oas.set_player_model(slot, path) */
static int l_set_player_model(lua_State* l) {
    int slot = (int)luaL_checkinteger(l, 1);
    const char* path = luaL_checkstring(l, 2);
    if (slot >= 0 && slot < OAS_MAX_PLAYERS)
        strncpy(s_player_model[slot], path, sizeof(s_player_model[0]) - 1);
    return 0;
}

/* oas.damage_player(victim, attacker, dmg, weapon) */
static int l_damage_player(lua_State* l) {
    if (!s_game) return 0;
    int victim   = (int)luaL_checkinteger(l, 1);
    int attacker = (int)luaL_checkinteger(l, 2);
    int dmg      = (int)luaL_checkinteger(l, 3);
    int wpn      = (int)luaL_checkinteger(l, 4);
    game_damage_player(s_game, victim, attacker, dmg, wpn);
    return 0;
}

/* oas.kill_player(slot) */
static int l_kill_player(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    OasEntity* e = game_player_entity(s_game, slot);
    if (e) e->health = 0;
    return 0;
}

/* oas.respawn_player(slot) */
static int l_respawn_player(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    game_respawn_player(s_game, slot);
    return 0;
}

/* oas.add_bot() -> slot */
static int l_add_bot(lua_State* l) {
    if (!s_game) { lua_pushinteger(l, -1); return 1; }
    lua_pushinteger(l, game_add_bot(s_game));
    return 1;
}

/* oas.remove_player(slot) */
static int l_remove_player(lua_State* l) {
    if (!s_game) return 0;
    game_remove_player(s_game, (int)luaL_checkinteger(l, 1));
    return 0;
}

/* oas.player_count() -> n */
static int l_player_count(lua_State* l) {
    int n = 0;
    if (s_game) for (int i = 0; i < OAS_MAX_PLAYERS; i++) if (s_game->player_connected[i]) n++;
    lua_pushinteger(l, n);
    return 1;
}

/* oas.get_mode() -> int */
static int l_get_mode(lua_State* l) {
    lua_pushinteger(l, s_game ? (int)s_game->mode : 0);
    return 1;
}

/* oas.get_map_name() -> string */
static int l_get_map_name(lua_State* l) {
    lua_pushstring(l, s_game ? s_game->map_name : "");
    return 1;
}

/* oas.get_round_time() -> float */
static int l_get_round_time(lua_State* l) {
    lua_pushnumber(l, s_game ? (double)s_game->round_time : 0.0);
    return 1;
}

/* oas.get_score(slot) -> int */
static int l_get_score(lua_State* l) {
    int slot = (int)luaL_checkinteger(l, 1);
    lua_pushinteger(l, (s_game && slot >= 0 && slot < OAS_MAX_PLAYERS) ? s_game->score[slot] : 0);
    return 1;
}

/* oas.set_score(slot, value) */
static int l_set_score(lua_State* l) {
    if (!s_game) return 0;
    int slot = (int)luaL_checkinteger(l, 1);
    int val  = (int)luaL_checkinteger(l, 2);
    if (slot >= 0 && slot < OAS_MAX_PLAYERS) s_game->score[slot] = val;
    return 0;
}

/* oas.get_team_score(team) -> int */
static int l_get_team_score(lua_State* l) {
    int team = (int)luaL_checkinteger(l, 1);
    lua_pushinteger(l, (s_game && team >= 0 && team < 3) ? s_game->team_score[team] : 0);
    return 1;
}

/* oas.set_team_score(team, value) */
static int l_set_team_score(lua_State* l) {
    if (!s_game) return 0;
    int team = (int)luaL_checkinteger(l, 1);
    int val  = (int)luaL_checkinteger(l, 2);
    if (team >= 0 && team < 3) s_game->team_score[team] = val;
    return 0;
}

/* oas.get_frag_limit() -> int */
static int l_get_frag_limit(lua_State* l) {
    lua_pushinteger(l, s_game ? s_game->frag_limit : 0);
    return 1;
}

/* oas.set_frag_limit(n) */
static int l_set_frag_limit(lua_State* l) {
    if (s_game) s_game->frag_limit = (int)luaL_checkinteger(l, 1);
    return 0;
}

/* oas.end_match(winner_slot, winner_team) */
static int l_end_match(lua_State* l) {
    if (!s_game) return 0;
    s_game->winner_slot = (int)luaL_checkinteger(l, 1);
    s_game->winner_team = (int)luaL_checkinteger(l, 2);
    s_game->match_ended = true;
    return 0;
}

/* oas.send_chat(name, text) */
static int l_send_chat(lua_State* l) {
    if (!s_game) return 0;
    const char* name = luaL_checkstring(l, 1);
    const char* text = luaL_checkstring(l, 2);
    game_chat_push(s_game, name, 0, text);
    return 0;
}

/* oas.spawn_pickup(kind, x, y, z) */
static int l_spawn_pickup(lua_State* l) {
    if (!s_game) return 0;
    int kind = (int)luaL_checkinteger(l, 1);
    Vector3 pos = {
        (float)luaL_checknumber(l, 2),
        (float)luaL_checknumber(l, 3),
        (float)luaL_checknumber(l, 4)
    };
    for (int i = 0; i < OAS_MAX_ENTITIES; i++) {
        if (!s_game->ents[i].active) {
            OasEntity* e = &s_game->ents[i];
            memset(e, 0, sizeof(*e));
            e->id = (uint16_t)i;
            e->type = ENT_PICKUP;
            e->active = 1;
            e->team = (uint8_t)kind;
            e->pos = pos;
            e->owner = 0xFF;
            if (i >= s_game->ent_count) s_game->ent_count = i + 1;
            break;
        }
    }
    return 0;
}

/* oas.spawn_effect(x, y, z, lifetime, kind) */
static int l_spawn_effect(lua_State* l) {
    if (!s_game) return 0;
    Vector3 pos = {
        (float)luaL_checknumber(l, 1),
        (float)luaL_checknumber(l, 2),
        (float)luaL_checknumber(l, 3)
    };
    float lt = (float)luaL_optnumber(l, 4, 1.0);
    int kind  = (int)luaL_optinteger(l, 5, 0);
    game_spawn_effect(s_game, pos, lt, kind);
    return 0;
}

/* oas.register_weapon(def_table) -> slot
 * def_table fields: name, damage, rof, fire_mode ("hitscan"|"projectile"),
 *                   spread, pellets, proj_speed, proj_radius, ammo_per_shot, color{r,g,b} */
static int l_register_weapon(lua_State* l) {
    if (!s_game) { lua_pushinteger(l, -1); return 1; }
    luaL_checktype(l, 1, LUA_TTABLE);
    WeaponDef def;
    memset(&def, 0, sizeof(def));

    lua_getfield(l, 1, "name");
    strncpy(def.name, luaL_optstring(l, -1, "custom"), sizeof(def.name)-1);
    lua_pop(l, 1);

#define GETFLOAT(field, key, def_val) \
    lua_getfield(l, 1, key); def.field = (float)luaL_optnumber(l, -1, def_val); lua_pop(l, 1);
#define GETINT(field, key, def_val) \
    lua_getfield(l, 1, key); def.field = (int)luaL_optinteger(l, -1, def_val); lua_pop(l, 1);

    GETINT(damage,       "damage",       20);
    GETFLOAT(rof,        "rof",          0.5f);
    GETINT(pellets,      "pellets",      1);
    GETFLOAT(spread,     "spread",       0.0f);
    GETFLOAT(proj_speed, "proj_speed",   0.0f);
    GETFLOAT(proj_radius,"proj_radius",  0.3f);
    GETINT(ammo_per_shot,"ammo_per_shot",1);
#undef GETFLOAT
#undef GETINT

    lua_getfield(l, 1, "fire_mode");
    const char* fm = luaL_optstring(l, -1, "hitscan");
    def.fire_type = (strcmp(fm, "projectile") == 0) ? WPN_FIRE_PROJECTILE : WPN_FIRE_HITSCAN;
    lua_pop(l, 1);

    lua_getfield(l, 1, "color");
    if (lua_istable(l, -1)) {
        lua_getfield(l, -1, "r"); def.tracer_color.r = (uint8_t)lua_tointeger(l, -1); lua_pop(l, 1);
        lua_getfield(l, -1, "g"); def.tracer_color.g = (uint8_t)lua_tointeger(l, -1); lua_pop(l, 1);
        lua_getfield(l, -1, "b"); def.tracer_color.b = (uint8_t)lua_tointeger(l, -1); lua_pop(l, 1);
        def.tracer_color.a = 255;
    }
    lua_pop(l, 1);

    int slot = weapons_register(s_game, &def);
    lua_pushinteger(l, slot);
    return 1;
}

/* oas.get_time() -> float  (wall clock, seconds) */
static int l_get_time(lua_State* l) {
    lua_pushnumber(l, GetTime());
    return 1;
}

/* oas.screen_size() -> w, h */
static int l_screen_size(lua_State* l) {
    lua_pushinteger(l, GetScreenWidth());
    lua_pushinteger(l, GetScreenHeight());
    return 2;
}

/* oas.draw_text(text, x, y, size, r, g, b, a) */
static int l_draw_text(lua_State* l) {
    const char* text = luaL_checkstring(l, 1);
    int x    = (int)luaL_checkinteger(l, 2);
    int y    = (int)luaL_checkinteger(l, 3);
    int sz   = (int)luaL_optinteger(l, 4, 20);
    int r    = (int)luaL_optinteger(l, 5, 255);
    int g    = (int)luaL_optinteger(l, 6, 255);
    int b    = (int)luaL_optinteger(l, 7, 255);
    int a    = (int)luaL_optinteger(l, 8, 255);
    DrawText(text, x, y, sz, (Color){(uint8_t)r,(uint8_t)g,(uint8_t)b,(uint8_t)a});
    return 0;
}

/* oas.draw_rect(x, y, w, h, r, g, b, a) */
static int l_draw_rect(lua_State* l) {
    int x = (int)luaL_checkinteger(l, 1);
    int y = (int)luaL_checkinteger(l, 2);
    int w = (int)luaL_checkinteger(l, 3);
    int h = (int)luaL_checkinteger(l, 4);
    int r = (int)luaL_optinteger(l, 5, 255);
    int g = (int)luaL_optinteger(l, 6, 255);
    int b = (int)luaL_optinteger(l, 7, 255);
    int a = (int)luaL_optinteger(l, 8, 200);
    DrawRectangle(x, y, w, h, (Color){(uint8_t)r,(uint8_t)g,(uint8_t)b,(uint8_t)a});
    return 0;
}

/* oas.draw_rect_lines(x, y, w, h, r, g, b, a) */
static int l_draw_rect_lines(lua_State* l) {
    int x = (int)luaL_checkinteger(l, 1);
    int y = (int)luaL_checkinteger(l, 2);
    int w = (int)luaL_checkinteger(l, 3);
    int h = (int)luaL_checkinteger(l, 4);
    int r = (int)luaL_optinteger(l, 5, 255);
    int g = (int)luaL_optinteger(l, 6, 255);
    int b = (int)luaL_optinteger(l, 7, 255);
    int a = (int)luaL_optinteger(l, 8, 255);
    DrawRectangleLines(x, y, w, h, (Color){(uint8_t)r,(uint8_t)g,(uint8_t)b,(uint8_t)a});
    return 0;
}

/* oas.measure_text(text, size) -> w */
static int l_measure_text(lua_State* l) {
    const char* text = luaL_checkstring(l, 1);
    int sz = (int)luaL_optinteger(l, 2, 20);
    lua_pushinteger(l, MeasureText(text, sz));
    return 1;
}

/* ------------------------------------------------------------------ register */

static const luaL_Reg oas_funcs[] = {
    /* Debug */
    { "log",                    l_log },
    /* Player */
    { "get_player",             l_get_player },
    { "set_player_health",      l_set_player_health },
    { "set_player_armor",       l_set_player_armor },
    { "set_player_team",        l_set_player_team },
    { "set_player_pos",         l_set_player_pos },
    { "set_player_vel",         l_set_player_vel },
    { "set_player_ammo",        l_set_player_ammo },
    { "set_player_weapon",      l_set_player_weapon },
    { "set_player_model",       l_set_player_model },
    { "damage_player",          l_damage_player },
    { "kill_player",            l_kill_player },
    { "respawn_player",         l_respawn_player },
    { "add_bot",                l_add_bot },
    { "remove_player",          l_remove_player },
    { "player_count",           l_player_count },
    /* Game state */
    { "get_mode",               l_get_mode },
    { "get_map_name",           l_get_map_name },
    { "get_round_time",         l_get_round_time },
    { "get_score",              l_get_score },
    { "set_score",              l_set_score },
    { "get_team_score",         l_get_team_score },
    { "set_team_score",         l_set_team_score },
    { "get_frag_limit",         l_get_frag_limit },
    { "set_frag_limit",         l_set_frag_limit },
    { "end_match",              l_end_match },
    { "send_chat",              l_send_chat },
    /* Entities */
    { "spawn_pickup",           l_spawn_pickup },
    { "spawn_effect",           l_spawn_effect },
    /* Weapons */
    { "register_weapon",        l_register_weapon },
    /* HUD / Render */
    { "get_time",               l_get_time },
    { "screen_size",            l_screen_size },
    { "draw_text",              l_draw_text },
    { "draw_rect",              l_draw_rect },
    { "draw_rect_lines",        l_draw_rect_lines },
    { "measure_text",           l_measure_text },
    { NULL, NULL }
};

static void register_constants(lua_State* l) {
    /* Pickup kinds */
    lua_pushinteger(l, PICKUP_ARMOR);      lua_setfield(l, -2, "PICKUP_ARMOR");
    lua_pushinteger(l, PICKUP_HEALTH);     lua_setfield(l, -2, "PICKUP_HEALTH");
    lua_pushinteger(l, PICKUP_ROCKETS);    lua_setfield(l, -2, "PICKUP_ROCKETS");
    lua_pushinteger(l, PICKUP_RAILS);      lua_setfield(l, -2, "PICKUP_RAILS");
    lua_pushinteger(l, PICKUP_SHELLS);     lua_setfield(l, -2, "PICKUP_SHELLS");
    lua_pushinteger(l, PICKUP_MG_AMMO);    lua_setfield(l, -2, "PICKUP_MG_AMMO");
    lua_pushinteger(l, PICKUP_QUAD);       lua_setfield(l, -2, "PICKUP_QUAD");
    lua_pushinteger(l, PICKUP_MEGAHEALTH); lua_setfield(l, -2, "PICKUP_MEGAHEALTH");
    /* Teams */
    lua_pushinteger(l, 0); lua_setfield(l, -2, "TEAM_NONE");
    lua_pushinteger(l, 1); lua_setfield(l, -2, "TEAM_RED");
    lua_pushinteger(l, 2); lua_setfield(l, -2, "TEAM_BLUE");
    /* Gamemodes */
    lua_pushinteger(l, OAS_MODE_ARENA);   lua_setfield(l, -2, "MODE_ARENA");
    lua_pushinteger(l, OAS_MODE_TDM);     lua_setfield(l, -2, "MODE_TDM");
    lua_pushinteger(l, OAS_MODE_CTF);     lua_setfield(l, -2, "MODE_CTF");
    lua_pushinteger(l, OAS_MODE_SANDBOX); lua_setfield(l, -2, "MODE_SANDBOX");
}

/* ------------------------------------------------------------------ public API */

bool script_init(void) {
    if (L) return true;
    L = luaL_newstate();
    if (!L) { LOG_W("[script] failed to create Lua state"); return false; }
    luaL_openlibs(L);

    /* Create oas table */
    lua_newtable(L);
    luaL_setfuncs(L, oas_funcs, 0);
    register_constants(L);
    lua_setglobal(L, "oas");

    /* Create empty oas_hooks table */
    lua_newtable(L);
    lua_setglobal(L, "oas_hooks");

    memset(s_player_model, 0, sizeof(s_player_model));
    LOG_I("[script] Lua 5.4 scripting ready");
    return true;
}

void script_shutdown(void) {
    if (!L) return;
    lua_close(L);
    L = NULL;
    s_game = NULL;
}

void script_set_game(Game* g) {
    s_game = g;
}

bool script_load(const char* path) {
    if (!L) return false;
    if (luaL_dofile(L, path) != LUA_OK) {
        LOG_W("[script] load '%s': %s", path, lua_tostring(L, -1));
        lua_pop(L, 1);
        return false;
    }
    LOG_I("[script] loaded %s", path);
    return true;
}

/* ------------------------------------------------------------------ hooks */

void script_on_map_load(Game* g, const char* map_name) {
    s_game = g;
    lua_pushstring(L ? L : NULL, map_name);
    call_hook("on_map_load", 1, 0);
}

void script_on_match_start(Game* g) {
    s_game = g;
    call_hook("on_match_start", 0, 0);
}

void script_on_match_end(Game* g, int winner_slot, int winner_team) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, winner_slot);
    lua_pushinteger(L, winner_team);
    call_hook("on_match_end", 2, 0);
}

void script_on_tick(Game* g, float dt) {
    s_game = g;
    if (!L) return;
    lua_pushnumber(L, (double)dt);
    call_hook("on_tick", 1, 0);
}

void script_on_player_connect(Game* g, int slot) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    call_hook("on_player_connect", 1, 0);
}

void script_on_player_disconnect(Game* g, int slot) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    call_hook("on_player_disconnect", 1, 0);
}

void script_on_player_spawn(Game* g, int slot) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    call_hook("on_player_spawn", 1, 0);
}

void script_on_player_death(Game* g, int victim, int attacker, int weapon) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, victim);
    lua_pushinteger(L, attacker);
    lua_pushinteger(L, weapon);
    call_hook("on_player_death", 3, 0);
}

void script_on_pickup(Game* g, int slot, int kind) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    lua_pushinteger(L, kind);
    call_hook("on_pickup", 2, 0);
}

int script_on_damage(Game* g, int victim, int attacker, int dmg, int weapon) {
    s_game = g;
    if (!L) return dmg;
    lua_pushinteger(L, victim);
    lua_pushinteger(L, attacker);
    lua_pushinteger(L, dmg);
    lua_pushinteger(L, weapon);
    if (!call_hook("on_damage", 4, 1)) return dmg;
    int result = lua_isinteger(L, -1) ? (int)lua_tointeger(L, -1) : dmg;
    lua_pop(L, 1);
    return result;
}

void script_on_flag_taken(Game* g, int slot, int team) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    lua_pushinteger(L, team);
    call_hook("on_flag_taken", 2, 0);
}

void script_on_flag_captured(Game* g, int slot, int team) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, slot);
    lua_pushinteger(L, team);
    call_hook("on_flag_captured", 2, 0);
}

void script_on_hud_draw(Game* g, int sw, int sh, int local_slot) {
    s_game = g;
    if (!L) return;
    lua_pushinteger(L, sw);
    lua_pushinteger(L, sh);
    lua_pushinteger(L, local_slot);
    call_hook("on_hud_draw", 3, 0);
}

const char* script_get_player_model(int slot) {
    if (slot < 0 || slot >= OAS_MAX_PLAYERS) return "";
    return s_player_model[slot];
}

/* ------------------------------------------------------------------ end OAS_WITH_LUA */
#else   /* !OAS_WITH_LUA — all stubs */

bool        script_init       (void)                                            { return true; }
void        script_shutdown   (void)                                            {}
void        script_set_game   (Game* g)                                         { (void)g; }
bool        script_load       (const char* path)                                { (void)path; return false; }
void        script_on_map_load(Game* g, const char* n)                          { (void)g; (void)n; }
void        script_on_match_start(Game* g)                                      { (void)g; }
void        script_on_match_end(Game* g, int a, int b)                          { (void)g;(void)a;(void)b; }
void        script_on_tick(Game* g, float dt)                                   { (void)g;(void)dt; }
void        script_on_player_connect(Game* g, int s)                            { (void)g;(void)s; }
void        script_on_player_disconnect(Game* g, int s)                         { (void)g;(void)s; }
void        script_on_player_spawn(Game* g, int s)                              { (void)g;(void)s; }
void        script_on_player_death(Game* g, int v, int a, int w)                { (void)g;(void)v;(void)a;(void)w; }
void        script_on_pickup(Game* g, int s, int k)                             { (void)g;(void)s;(void)k; }
int         script_on_damage(Game* g, int v, int a, int d, int w)               { (void)g;(void)v;(void)a;(void)w; return d; }
void        script_on_flag_taken(Game* g, int s, int t)                         { (void)g;(void)s;(void)t; }
void        script_on_flag_captured(Game* g, int s, int t)                      { (void)g;(void)s;(void)t; }
void        script_on_hud_draw(Game* g, int sw, int sh, int ls)                 { (void)g;(void)sw;(void)sh;(void)ls; }
const char* script_get_player_model(int s)                                      { (void)s; return ""; }

#endif  /* OAS_WITH_LUA */
