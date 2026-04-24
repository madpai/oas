# OpenArena Sandbox — Architecture & Modding Reference

> **Audience:** AI coding agents, modders, and contributors.  
> This document is the authoritative reference for how the engine works and how to extend it with Lua scripts or C code. Keep it up-to-date when you change core systems.

---

## Table of Contents

1. [Project Overview](#1-project-overview)
2. [Directory Layout](#2-directory-layout)
3. [Build System](#3-build-system)
4. [Core Architecture](#4-core-architecture)
   - 4.1 [Game Loop](#41-game-loop)
   - 4.2 [Entity System](#42-entity-system)
   - 4.3 [Coordinate System](#43-coordinate-system)
   - 4.4 [Tick vs Frame](#44-tick-vs-frame)
5. [Module Reference](#5-module-reference)
   - 5.1 [common.h — shared constants & types](#51-commonh--shared-constants--types)
   - 5.2 [game.c / game.h — simulation](#52-gamec--gameh--simulation)
   - 5.3 [player.c — movement physics](#53-playerc--movement-physics)
   - 5.4 [weapons.c / weapons.h — weapon system](#54-weaponsc--weaponsh--weapon-system)
   - 5.5 [map.c / map.h — map loading & collision](#55-mapc--maph--map-loading--collision)
   - 5.6 [render.c / render.h — renderer](#56-renderc--renderh--renderer)
   - 5.7 [bot.c / bot.h — AI bots](#57-botc--both--ai-bots)
   - 5.8 [net.c / net.h — networking](#58-netc--neth--networking)
   - 5.9 [sound.c / sound.h — audio](#59-soundc--soundh--audio)
   - 5.10 [console.c / console.h — dev console](#510-consolec--consoleh--dev-console)
   - 5.11 [menu.c / menu.h — menus](#511-menuc--menuh--menus)
   - 5.12 [editor.c / editor.h — level editor](#512-editorc--editorh--level-editor)
   - 5.13 [script.c / script.h — Lua scripting](#513-scriptc--scripth--lua-scripting)
   - 5.14 [replay.c / replay.h — replay system](#514-replayc--replayh--replay-system)
   - 5.15 [main.c — entry point & app state machine](#515-mainc--entry-point--app-state-machine)
6. [Map Format (.oasmap)](#6-map-format-oasmap)
   - 6.1 [Cell Types](#61-cell-types)
   - 6.2 [Spawn Directives](#62-spawn-directives)
   - 6.3 [Example Map Snippet](#63-example-map-snippet)
7. [Adding a New Weapon in C](#7-adding-a-new-weapon-in-c)
8. [Adding a New Gamemode in C](#8-adding-a-new-gamemode-in-c)
9. [Lua Scripting Guide](#9-lua-scripting-guide)
   - 9.1 [How Scripts Are Loaded](#91-how-scripts-are-loaded)
   - 9.2 [The Hook Table](#92-the-hook-table)
   - 9.3 [Full Hook Reference](#93-full-hook-reference)
   - 9.4 [Full API Reference (oas.*)](#94-full-api-reference-oas)
   - 9.5 [Constants](#95-constants)
   - 9.6 [Player Table Fields](#96-player-table-fields)
   - 9.7 [HUD Drawing](#97-hud-drawing)
   - 9.8 [Registering Custom Weapons](#98-registering-custom-weapons)
   - 9.9 [Hot-reloading Scripts](#99-hot-reloading-scripts)
10. [Complete Lua Script Examples](#10-complete-lua-script-examples)
    - 10.1 [Minimal gamemode skeleton](#101-minimal-gamemode-skeleton)
    - 10.2 [Horde mode (wave survival)](#102-horde-mode-wave-survival)
    - 10.3 [Custom weapon registration](#103-custom-weapon-registration)
    - 10.4 [Custom HUD widget](#104-custom-hud-widget)
11. [Common Pitfalls](#11-common-pitfalls)
12. [Engine Limits Reference](#12-engine-limits-reference)

---

## 1. Project Overview

OpenArena Sandbox (OAS) is a fast-paced arena shooter written in C99 using **raylib** for graphics/audio and **ENet** for UDP networking. It is designed to be extended: maps are plain-text grid files, weapons and gamemodes can be defined in **Lua 5.4** without recompiling, and the engine exposes a clean hook system for every significant game event.

The design philosophy is Quake-like: the simulation is authoritative, deterministic, and tick-based. The renderer is purely cosmetic and never touches game state.

**Version at the time of writing:** `v0.11.1`

---

## 2. Directory Layout

```
oas/
├── src/                   C source and headers
│   ├── common.h           Shared constants, types, math helpers
│   ├── game.c / game.h    Core simulation
│   ├── player.c / .h      Movement physics (Quake-style CPM)
│   ├── weapons.c / .h     Weapon definitions and fire logic
│   ├── map.c / .h         Map loading, cell lookup, pathfinding, collision
│   ├── render.c / .h      3D renderer (raycasting-inspired, raylib Draw3D)
│   ├── bot.c / .h         AI bot think loop + BFS pathfinding
│   ├── net.c / .h         ENet UDP client/server
│   ├── sound.c / .h       Procedural synth audio (no asset files)
│   ├── console.c / .h     In-game developer console (~)
│   ├── menu.c / .h        All menu screens + pause menu
│   ├── editor.c / .h      In-game level editor
│   ├── script.c / .h      Lua 5.4 scripting bridge
│   ├── replay.c / .h      Input-record/playback replay system
│   ├── settings.c / .h    Persistent settings (oas.cfg)
│   ├── log.c / .h         Multi-sink logger (file + stderr)
│   └── main.c             Entry point, app state machine, game loop
├── assets/
│   ├── maps/              .oasmap text files
│   └── models/
│       ├── weapons/       Optional GLB/OBJ first-person weapon models
│       └── players/       Optional GLB/OBJ custom player models
├── scripts/
│   ├── init.lua           Auto-loaded at startup — entry point for all mods
│   ├── gamemodes/
│   │   └── horde.lua      Wave-survival example gamemode
│   └── weapons/
│       └── plasma.lua     Plasma rifle example weapon
├── Makefile
└── ARCHITECTURE.md        This file
```

---

## 3. Build System

```bash
make                   # native Linux/macOS build
make NONET=1           # disable networking (no ENet required)
make PLATFORM=windows  # cross-compile with mingw-w64
make PLATFORM=web      # Emscripten (WASM)
make clean
make run
```

**Auto-detected optional dependencies (native only):**

| Library | Flag | Effect |
|---------|------|--------|
| libenet | `OAS_WITH_ENET=1` | UDP multiplayer |
| lua5.4  | `OAS_WITH_LUA=1`  | Lua scripting |

If either is missing the game builds without it — networking or scripting is just disabled at runtime. Detection is via `pkg-config`.

**Adding a new source file:** drop a `.c` file in `src/`. The Makefile uses `$(wildcard src/*.c)` so it is picked up automatically.

---

## 4. Core Architecture

### 4.1 Game Loop

```
main() ─── windowed client path
           │
           ├─ InitWindow / render_init / snd_init / menu_init / script_init
           │
           └─ while !WindowShouldClose():
                  │
                  ├─ Per-frame input: game_poll_input / console_poll / chat
                  │
                  ├─ Fixed-tick loop (60 Hz, accumulator pattern):
                  │     while acc >= OAS_TICK_DT (1/60 s):
                  │         net_server_poll   (if host)
                  │         game_tick         (authoritative simulation)
                  │         net_server_broadcast
                  │         net_client_poll
                  │         game_predict_local (client-side prediction)
                  │         acc -= OAS_TICK_DT
                  │
                  └─ Render (uncapped, up to 250 FPS):
                        BeginDrawing
                        render_world(alpha)  ← interpolation alpha
                        render_hud           ← includes script_on_hud_draw
                        EndDrawing
```

The simulation always runs at exactly **60 ticks/second** regardless of display framerate. The renderer interpolates entity positions between ticks using `alpha = acc / OAS_TICK_DT`.

### 4.2 Entity System

All game objects live in `Game.ents[OAS_MAX_ENTITIES]` (2048 slots). An entity is "active" when `e->active == 1`. Slots are reused when freed.

```c
typedef struct {
    uint16_t id;       // slot index
    uint8_t  type;     // OasEntityType enum
    uint8_t  owner;    // player slot (0xFF = none)
    uint8_t  active;
    uint8_t  weapon;   // current or spawned weapon slot
    uint8_t  team;     // 0=none 1=red 2=blue  (or PICKUP_* for pickups)
    uint8_t  pad_;

    Vector3  pos, vel;
    float    yaw, pitch;

    int16_t  health, armor;
    uint16_t ammo[OAS_MAX_WEAPONS];  // 16 weapon slots

    float    lifetime;        // ENT_EFFECT / dropped pickups
    float    respawn_timer;
    float    fire_anim;
    float    spawn_protect;   // seconds of spawn invulnerability
    uint16_t flags;           // EF_* bits
} OasEntity;
```

**Entity types (`OasEntityType`):**

| Constant | Value | Description |
|----------|-------|-------------|
| `ENT_NONE` | 0 | Unused slot |
| `ENT_PLAYER` | 1 | Human or bot player |
| `ENT_PROJECTILE` | 2 | Rocket / projectile in flight |
| `ENT_PICKUP` | 3 | Armor, health, ammo, powerups |
| `ENT_SPAWN` | 4 | Spawn point (placed by map loader, invisible) |
| `ENT_EFFECT` | 5 | Short-lived visual: explosion, gib, flash |
| `ENT_FLAG` | 6 | CTF flag |

**Entity flag bits (`EF_*`):**

| Bit | Constant | Meaning |
|-----|----------|---------|
| 0 | `EF_ON_GROUND` | Player is touching the floor |
| 1 | `EF_CROUCHING` | Player is crouched |
| 2 | `EF_FIRING` | Fire button held |
| 3 | `EF_JUST_FIRED` | Fired this tick |
| 4 | `EF_DEAD` | Player is dead (waiting to respawn) |
| 5 | `EF_PICKED_UP` | Pickup was collected, on respawn timer |
| 6 | `EF_FLAG_AT_BASE` | CTF flag is at its home position |
| 7 | `EF_FLAG_CARRIED` | CTF flag is being carried |
| 8 | `EF_FLAG_DROPPED` | CTF flag was dropped, pending return |
| 9 | `EF_AIR_JUMPED` | Double jump used this airborne phase |

### 4.3 Coordinate System

- **X** = East (+X right when looking from above)
- **Y** = Up
- **Z** = South (+Z toward "bottom" of map grid)
- **Yaw** = radians, 0 = facing -Z (north), increases clockwise
- **Cell units:** each map cell is `cell_size` world units wide (default **2.0 m**)
- **Player height:** `OAS_PLAYER_HEIGHT = 1.80 m`, eye at `OAS_EYE_HEIGHT = 1.65 m`
- **Default ceiling height:** 6.0 m (tall enough that a double-jump cannot see over a wall)

To convert between cell coordinates and world coordinates:

```c
// cell → world center
float world_x = (cell_x + 0.5f) * map->cell_size;
float world_z = (cell_z + 0.5f) * map->cell_size;

// world → cell
int cell_x = (int)(world_x / map->cell_size);
int cell_z = (int)(world_z / map->cell_size);
```

### 4.4 Tick vs Frame

| Category | Runs at | Notes |
|----------|---------|-------|
| Simulation (`game_tick`) | 60 Hz | Deterministic. Same result on server and client. |
| Input polling | Per frame | `IsKeyPressed` etc. are frame-scoped; game_poll_input buffers them. |
| Rendering | Uncapped (max 250) | Never touches simulation state. Read-only access to `Game`. |
| Script `on_tick` | 60 Hz | Called inside `game_tick`, before entity updates. |
| Script `on_hud_draw` | Per render frame | Only place scripts may call `oas.draw_*`. |

---

## 5. Module Reference

### 5.1 `common.h` — shared constants & types

The single header included by everything. Defines:
- All `#define` constants (`OAS_TICK_HZ`, `OAS_MAX_PLAYERS`, `OAS_MAX_ENTITIES`, etc.)
- `OasEntity`, `OasCmd`, `OasGamemode` enum
- `EF_*` flag bits, `PICKUP_*` constants, `CMD_*` button bits
- `oas_clampf()` inline helper

**Key constants:**

```c
OAS_TICK_HZ         60      // simulation rate
OAS_MAX_PLAYERS     16      // player slots
OAS_MAX_ENTITIES    2048    // total entity pool
OAS_MAX_WEAPONS     16      // weapon slots per player
OAS_PLAYER_HEIGHT   1.80f   // m
OAS_EYE_HEIGHT      1.65f   // m — camera height
OAS_GRAVITY         22.0f   // m/s²
OAS_JUMP_VELOCITY   8.5f    // m/s initial jump
OAS_GROUND_ACCEL    80.0f
OAS_MAX_GROUND_SPEED 6.0f   // m/s
```

### 5.2 `game.c / game.h` — simulation

The authoritative simulation. All public functions take `Game*`.

**`Game` struct key fields:**

```c
OasGamemode mode;              // ARENA/TDM/CTF/SANDBOX
OasEntity   ents[2048];        // all game objects
int         local_player_slot; // -1 = spectating / not yet joined
Map*        map;
char        map_name[64];

int   score[16];               // per-player kill score
int   deaths[16];
int   team_score[3];           // [1]=red [2]=blue
float round_time;              // seconds since match start
int   frag_limit;              // score to win (0 = unlimited)
float time_limit;              // seconds (0 = unlimited)

// CTF state
Vector3 flag_home[3];
int     flag_carrier[3];       // player slot, -1 = free
int     flag_ent_slot[3];      // entity index of flag (-1 = none)

bool  match_ended;
int   winner_slot;             // -1 for team/no-winner modes
int   winner_team;             // 0 = no team winner
float match_end_timer;

char  player_names[16][32];
uint8_t player_teams[16];
bool  player_connected[16];
bool  player_is_bot[16];

float quad_time[16];           // seconds of Quad Damage remaining
float megahealth_decay[16];    // 150→100 HP decay timer
```

**Important functions:**

```c
void game_init(Game* g, OasGamemode mode);
void game_shutdown(Game* g);
void game_tick(Game* g);                          // one 1/60s simulation step
void game_load_map(Game* g, const char* name);    // loads assets/maps/<name>.oasmap
int  game_add_player(Game* g, const char* name);  // returns slot or -1
int  game_add_bot(Game* g);                       // returns slot or -1
void game_remove_player(Game* g, int slot);
void game_respawn_player(Game* g, int slot);
void game_damage_player(Game* g, int victim, int attacker, int dmg, int weapon);
void game_apply_cmd(Game* g, int slot, const OasCmd* cmd);
void game_spawn_effect(Game* g, Vector3 pos, float lifetime, int kind);
void game_announce(Game* g, const char* text, Color color, bool big);
OasEntity* game_player_entity(Game* g, int slot);
OasEntity* game_find_spawn(Game* g, int team);
```

**Announcer system:**

`game_announce` displays a large centered HUD message for 2.5 seconds with a pop-in / fade-out animation. It also plays `SND_ANNOUNCER` or `SND_ANNOUNCER_BIG` depending on the `big` flag. Called automatically from `game_damage_player` on the local player's kills:

| Trigger | Text | Color | Big |
|---------|------|-------|-----|
| First kill of match | `FIRST BLOOD!` | Red | No |
| 2nd kill within 3s | `DOUBLE KILL!` | Yellow | No |
| 3rd kill within 3s | `TRIPLE KILL!` | Yellow | Yes |
| 4th+ kill within 3s | `ULTRA KILL!` / `MONSTER KILL!` | Yellow | Yes |
| 3 kill streak | `KILLING SPREE!` | Orange | No |
| 5 kill streak | `RAMPAGE!` | Orange | No |
| 7 kill streak | `DOMINATING!` | Orange | Yes |
| 10 kill streak | `UNSTOPPABLE!` | Orange | Yes |
| 15 kill streak | `GODLIKE!` | Orange | Yes |
| 20 kill streak | `WICKED SICK!` | Orange | Yes |
| Match restart | `FIGHT!` | Green | Yes |

**Damage flow in `game_damage_player`:**

1. Reject if victim is dead, god-moded, spawn-protected, or friendly fire in team modes.
2. Call `script_on_damage` — scripts may return a modified damage value.
3. Apply Quad Damage multiplier (×4 if attacker has powerup).
4. Armor absorbs 2/3 of damage.
5. Subtract from health.
6. If health ≤ 0: set `EF_DEAD`, run `script_on_player_death`, update scores, drop flag if CTF, drop weapon pickup, set respawn timer.

### 5.3 `player.c` — movement physics

Implements Quake-style CPM movement via `player_move(Game*, OasEntity*, OasCmd*, float dt)`.

- **Ground movement:** `OAS_GROUND_ACCEL` (80) toward wish direction, friction `OAS_GROUND_FRICTION` (6.0), capped at `OAS_MAX_GROUND_SPEED` (6 m/s).
- **Air movement:** `OAS_AIR_ACCEL` (15), `OAS_MAX_AIR_SPEED` (1.2 m/s additive), no friction — allows strafe-jumping.
- **Jump:** `OAS_JUMP_VELOCITY` (8.5 m/s upward); double jump clears `EF_AIR_JUMPED` on landing.
- **Gravity:** `OAS_GRAVITY` (22 m/s²) applied every tick while airborne.
- **Noclip mode:** fly freely, bypasses all collision (console cheat, local player only).
- Collision resolved by `map_resolve_move` in map.c.

### 5.4 `weapons.c / weapons.h` — weapon system

**Built-in weapons (slot 0–4):**

| Slot | Name | Type | Damage | ROF (s) | Pellets | Spread | Notes |
|------|------|------|--------|---------|---------|--------|-------|
| 0 | Pistol | hitscan | 17 | 0.28 | 1 | 0.012 | Infinite ammo |
| 1 | Shotgun | hitscan | 9×10 | 0.85 | 10 | 0.05 | ~90 DPS in-face |
| 2 | Rocket Launcher | projectile | 100 | 0.85 | — | — | AOE r=4m |
| 3 | Rail Gun | hitscan | 100 | 1.5 | 1 | 0.0 | Instant hit |
| 4 | Machinegun | hitscan | 14 | 0.09 | 1 | 0.03 | ~155 DPS |

**`WeaponDef` struct:**

```c
typedef struct WeaponDef {
    char     name[32];
    uint8_t  slot;
    WpnFireType fire_type;    // WPN_FIRE_HITSCAN or WPN_FIRE_PROJECTILE
    int      damage;
    float    rof;             // seconds between shots (1/fire_rate)
    int      pellets;         // 1 for most, 10 for shotgun
    float    spread;          // radians cone half-angle
    float    proj_speed;      // m/s, projectile only
    float    proj_radius;     // AOE radius m, projectile only
    int      ammo_per_shot;
    Color    tracer_color;    // raylib Color
} WeaponDef;
```

**Registering a new weapon:**

```c
WeaponDef def = {
    "BFG", 0, WPN_FIRE_PROJECTILE,
    200,   // damage
    2.0f,  // rof (0.5 shots/sec)
    0,     // pellets
    0,     // spread
    20.0f, // proj_speed
    8.0f,  // proj_radius
    1,
    PURPLE
};
int slot = weapons_register(g, &def);
// Returns slot index. Give ammo to a player: e->ammo[slot] = 10;
```

**Projectile lifecycle:** `spawn_projectile` creates an `ENT_PROJECTILE`. Each tick, `weapons_tick` moves all active projectiles, runs sphere vs sphere collision against players, and calls `game_damage_player` + `game_spawn_effect` on hit or on reaching max range. Self-damage applies to rockets (rocket jumping is intentional).

### 5.5 `map.c / map.h` — map loading & collision

**Loading:** `map_load("dm_highrise")` opens `assets/maps/dm_highrise.oasmap`. Returns heap-allocated `Map*`.

**`Map` struct:**

```c
typedef struct Map {
    char   name[64];
    int    w, h;
    float  cell_size;      // world units per cell (default 2.0)
    Cell*  cells;          // w*h flat array, row-major [z*w+x]
    MapEntitySpawn* spawns;
    int    spawn_count;
} Map;
```

**`Cell` struct:**

```c
typedef struct {
    uint32_t flags;      // bit 0: solid; bit 1: ramp; bits 2-3: ramp dir
    float    floor_h;    // floor Y world units
    float    ceil_h;     // ceiling Y world units
    uint8_t  wall_tex, floor_tex, ceil_tex;  // texture indices
} Cell;
```

**Key functions:**

```c
Cell* map_cell_at(const Map* m, int x, int z);
bool  map_cell_solid(const Map* m, int x, int z);
// Returns modified position after resolving AABB vs map collision:
Vector3 map_resolve_move(const Map* m, Vector3 from, Vector3 to,
                         float radius, float height,
                         Vector3* vel, uint16_t* flags);
// BFS pathfinding — fills out_path with up to max_wp waypoints:
int   map_find_path(const Map* m, Vector3 from, Vector3 to,
                    Vector3* out_path, int max_wp);
// DDA ray cast — returns distance to first solid cell:
float map_trace(const Map* m, Vector3 origin, Vector3 dir, float maxdist);
```

**Ramp cells:** flags bit 1 = is ramp; bits 2-3 encode direction (0=+X, 1=-X, 2=+Z, 3=-Z). `map_resolve_move` interpolates floor height linearly across the cell.

### 5.6 `render.c / render.h` — renderer

Purely cosmetic. Never modifies `Game` state. Called once per frame.

**Main entry points:**

```c
void render_init(void);
void render_shutdown(void);
void render_world(const Game* g, float alpha);   // 3D world + entities
void render_hud(const Game* g);                  // 2D HUD overlay
void render_scoreboard(const Game* g);           // TAB overlay
void render_debug_overlay(const Game* g, float mdx, float mdy);
```

**What `render_world` draws:**
1. All solid cells as textured cubes (wall height = ceil_h, floor drawn as `DrawPlane`) — wrapped in exponential-squared distance fog shader
2. Player capsules (or custom GLB models if present in `assets/models/players/`)
3. Projectiles as colored spheres
4. Pickups as distinct 3D shapes (per-type geometry: shield stack, health cross, rocket cylinder, rail crystal, shell cartridge, quad cube, megahealth orb, ammo box) with bright glow halos sized for visibility in dark environments
5. CTF flags as colored vertical poles
6. Explosion / gib effects

**Distance fog:** `render_world` enables a GLSL exponential-squared fog shader (`BeginShaderMode` / `EndShaderMode`) around all world and entity draws, but NOT around the viewmodel. Fog density and color are set per map to match each palette. Viewmodel is explicitly excluded (fog at arm's length looks wrong). The fog shader is compiled from embedded GLSL strings in `render.c`; if compilation fails, the game runs without fog.

**What `render_hud` draws:**
1. Weapon viewmodel (PNG or GLB from `assets/models/weapons/`, falls back to procedural silhouette)
2. HP / armor progress bars with color coding (green→yellow→red HP, blue armor)
3. Crosshair (animated gap based on player speed)
4. Ammo counter
5. Powerup timers (Quad / Mega)
6. Kill feed (attacker [weapon] victim, color-coded), CTF announcements, directional damage indicator
7. Death / respawn screen
8. Match end scoreboard
9. **Script HUD overlay** — `script_on_hud_draw` is called last, on top of everything

**Per-map wall tints:** `render_world` checks `g->map_name` and sets `g_map_wall_tint`, `g_map_floor_tint`, `g_map_ceil_tint` before drawing. To add a tint for a new map, add an `else if` block in `render_world`.

**Custom player models:** `render.c` calls `script_get_player_model(slot)` for each player entity. If the path is non-empty, `get_player_model(slot)` lazy-loads the file (any format raylib supports: `.glb`, `.obj`, `.gltf`, `.iqm`, etc.) and calls `DrawModelEx` at the entity's foot position with a Y-axis rotation matching `entity.yaw + 180°`. The default procedural humanoid is skipped. The cache is per-slot and invalidated whenever the script sets a different path. Team ring and spawn-protection shimmer effects are still drawn on top.

Scripts set paths via `oas.set_player_model(slot, path)`, e.g. `oas.set_player_model(0, "assets/models/players/marine.glb")`. Models should be ~1.8 world units tall and authored facing +Z.

### 5.7 `bot.c / bot.h` — AI bots

`bot_think(Game* g, int slot)` is called once per tick per bot player. Returns an `OasCmd` that `game_apply_cmd` then processes exactly like a human input.

**`BotState` struct (static array indexed by slot):**

```c
typedef struct {
    Vector3 wp[32];         // current BFS waypoints
    int     wp_count;
    int     target_slot;    // player slot being hunted
    float   aim_yaw, aim_pitch;
    float   react_timer;    // time until bot "notices" target
    float   strafe_dir;     // +1/-1 lateral dodge
    float   strafe_change_timer;
    int     pickup_desire;  // PICKUP_* being sought
    BotRole role;           // BOT_ROLE_NONE / ATTACKER / DEFENDER (CTF)
    // Stuck recovery
    Vector3 last_move_pos;
    float   stuck_check_timer;
    float   unstuck_timer;
    float   unstuck_yaw;
} BotState;
```

**Bot difficulty** (set via `bot_set_difficulty(0|1|2)`):

| Level | Reaction time | Aim error | Notes |
|-------|---------------|-----------|-------|
| Easy (0) | 0.80s | ±0.24 rad | Misses constantly |
| Medium (1) | 0.18s | ±0.044 rad | Default — feels like a real player |
| Hard (2) | 0.08s | ±0.016 rad | Near-perfect aim |

**Bot decision tree (simplified):**
1. If no enemy visible or within react_timer: navigate toward nearest pickup of `pickup_desire` type, or wander.
2. If enemy visible and react_timer expired: aim toward enemy with jitter, fire, strafe perpendicular.
3. **CTF role override** (overrides step 1 entirely): see below.
4. Stuck detection: if moved < 0.5m in 0.9s and has waypoints, trigger 0.55s escape maneuver (jump + turn).

**CTF roles (`BotRole`):**

Roles are assigned once per `BotState` lifetime (reset by `bot_map_changed`). The bot counts how many same-team bots have lower slot indices — every 3rd one (0-indexed) is a `BOT_ROLE_DEFENDER`; the rest are `BOT_ROLE_ATTACKER`. Assignment is deterministic and stable.

| Role | Goal when carrying enemy flag | Goal otherwise |
|------|-------------------------------|----------------|
| Attacker | Own base (cap point) | Enemy flag position |
| Defender | Own base (cap point) | Own dropped flag → enemy carrier → own base |

Both roles also engage enemies normally when the CTF goal isn't actively set (e.g. enemy flag is already at base).

### 5.8 `net.c / net.h` — networking

ENet-based client/server UDP. Server is authoritative (runs full `game_tick`). Clients run client-side prediction via `game_predict_local` but accept server corrections.

```c
bool net_server_start(Game* g, uint16_t port);
void net_server_stop(Game* g);
void net_server_poll(Game* g);          // process incoming packets
void net_server_broadcast(Game* g);     // send snapshot to all clients

bool net_client_connect(Game* g, const char* host, uint16_t port);
void net_client_disconnect(Game* g);
void net_client_poll(Game* g);          // receive updates from server
void net_client_send_cmd(Game* g);      // send local OasCmd
bool net_client_connected(void);
```

When `OAS_WITH_ENET` is not defined all functions are no-ops that return `false`/`true` appropriately so the game runs in local-only mode.

Snapshot rate: `OAS_SNAPSHOT_HZ` (20 Hz) — server sends a full entity snapshot 20 times/second.

### 5.9 `sound.c / sound.h` — audio

Sounds are synthesized procedurally on first run and cached as WAV files in `assets/sounds/`. If the WAV file is already present on disk (including user-replaced files), it is loaded directly — no synthesis occurs. This makes every sound moddable: just drop a replacement WAV at the same path.

```c
void snd_play(SoundId id);                                     // centered 2D
void snd_play_at(SoundId id, Vector3 src, Vector3 ear, float yaw); // positional
```

**Sound IDs:**

```c
SND_PISTOL, SND_SHOTGUN, SND_ROCKET_FIRE, SND_ROCKET_EXPLODE,
SND_RAIL_FIRE, SND_HIT, SND_PAIN, SND_DEATH,
SND_JUMP, SND_LAND, SND_PICKUP, SND_DOUBLE_JUMP,
SND_FOOTSTEP, SND_WEAPON_SWITCH, SND_MACHINEGUN,
SND_QUAD_PICKUP,      // rising electrical whine — Quad Damage pickup
SND_MEGA_PICKUP,      // deep resonant pulse — Mega Health pickup
SND_KILL_CONFIRM,     // clean bell ding — you scored a kill
SND_ANNOUNCER,        // punchy 3-note arpeggio — mid-tier announcements
SND_ANNOUNCER_BIG,    // orchestral power hit — major announcements (GODLIKE, FIGHT!)
SND_UI_CLICK, SND_UI_HOVER
```

### 5.10 `console.c / console.h` — dev console

Opened with the **`~` (tilde/grave)** key in-game. All commands take a `Game*` and a tokenised `argv[]`.

**Built-in commands:**

| Command | Description |
|---------|-------------|
| `help` | List all commands |
| `give <type> <n>` | Give ammo/health/armor |
| `god` | Toggle invulnerability |
| `noclip` | Toggle noclip |
| `tp <x> <y> <z>` | Teleport local player |
| `tp_flag <1\|2>` | Teleport to CTF flag |
| `set fraglimit\|timelimit <n>` | Change game variables |
| `kill` | Suicide |
| `dump` | Log all active entities |
| `clear` | Clear console output |
| `loglevel <file\|stderr> <debug\|info\|warn\|error>` | Change log verbosity |
| `screenshot` | Save PNG to disk |
| `record <path>` | Start replay recording |
| `stop_record` | Stop recording |
| `play <path>` | Play back a replay |
| `script load <path>` | Load a Lua script at runtime |
| `script reload` | Reload `scripts/init.lua` |
| `quit` | Exit the game |

**Adding a new console command:**

```c
static void cmd_mycommand(Game* g, int argc, char** argv) {
    if (argc < 2) { con_printf("usage: mycommand <arg>"); return; }
    // ... implementation
    con_printf("done: %s", argv[1]);
}

// Add to g_cmds[] table in console.c:
{ "mycommand", cmd_mycommand, "description" },
```

### 5.11 `menu.c / menu.h` — menus

Stateful screen system. `menu_update_and_draw(Game*)` is called every render frame and returns a `MenuResult`.

**Screens:** `MENU_MAIN`, `MENU_SINGLEPLAYER`, `MENU_MULTIPLAYER`, `MENU_HOST`, `MENU_JOIN`, `MENU_SETTINGS`

**`MenuResult` fields used by `main.c`:**

```c
MenuAction action;        // what the user chose
OasGamemode mode;
char map[64];             // selected map name
int  bots;
int  bot_difficulty;      // 0=easy 1=medium 2=hard
int  frag_limit;
int  port;
char host[128];           // IP for join
char script[128];         // Lua script to auto-load (e.g. horde mode)
```

**Horde Mode** is triggered from the Single Player screen. It sets `mode=SANDBOX`, `bots=0`, and `script="scripts/gamemodes/horde.lua"`. The script then manages all bot spawning and wave logic itself.

### 5.12 `editor.c / editor.h` — level editor

Accessed via **"Level Editor"** on the main menu. Full `STATE_EDITOR` app state — nothing else runs while the editor is open.

**Controls:**

| Input | Action |
|-------|--------|
| LMB | Paint cell / place spawn / erase |
| MMB drag | Pan viewport |
| Scroll | Zoom (6–80 px/cell) |
| Arrow / WASD | Pan viewport |
| `P` | Switch to Paint tool |
| `V` | Switch to Spawn tool |
| `E` | Switch to Erase tool |
| `[` / `]` | Cycle brush type |
| `S` | Save map |
| `N` | New map (prompts W H) |
| `O` | Open map (prompts path) |
| `R` | Rename save path |
| `Ctrl+Z` | Undo last stroke |
| `Del` | Remove spawn under cursor |
| `H` | Toggle keyboard reference |
| `ESC` | Return to main menu |

Saves standard `.oasmap` text files readable by the engine.

**`EditorMap` struct:**

```c
typedef struct {
    int    w, h;
    float  cell_size;
    char   cells[64][64];      // [z][x] — same chars as .oasmap grid
    EdSpawn spawns[128];
    int    spawn_count;
    char   filename[256];
    bool   dirty;
} EditorMap;
```

### 5.13 `script.c / script.h` — Lua scripting

See [Section 9](#9-lua-scripting-guide) for the full scripting guide.

**C-side responsibilities:**
- `script_init()` creates the Lua state, opens all standard libs, registers the `oas.*` table and `oas_hooks` table.
- `script_load(path)` runs a `.lua` file. Returns false on parse/runtime error (logged, does not crash).
- `script_set_game(g)` updates the internal `Game*` pointer — must be called before any hooks fire if the Game was recreated.
- All `script_on_*` functions check if Lua is available and the corresponding hook function exists in `oas_hooks` before calling. Errors in hooks are logged and swallowed — a bad script cannot crash the engine.
- When `OAS_WITH_LUA` is not defined, all functions compile to no-ops.

### 5.14 `replay.c / replay.h` — replay system

Records/plays back the stream of `OasCmd` inputs. Deterministic simulation means identical inputs produce identical output.

```c
bool replay_record_begin(const char* path, uint32_t seed, uint8_t mode, const char* map);
void replay_record_cmd(uint32_t tick, const OasCmd* cmd);
void replay_record_end(void);

bool replay_play_begin(const char* path, uint32_t* seed, uint8_t* mode, char* map, int map_len);
bool replay_play_next(uint32_t* tick, OasCmd* cmd);
void replay_play_end(void);
```

Replay files are saved as `.oasrep` (binary). Launch with `oas +replay <file>`.

### 5.15 `main.c` — entry point & app state machine

**App states (`AppState` enum):**

| State | Description |
|-------|-------------|
| `STATE_MENU` | Menu screens active |
| `STATE_INGAME` | Playing, simulation running |
| `STATE_PAUSED` | Pause menu, simulation halted |
| `STATE_END` | Match over, score screen, waiting for restart |
| `STATE_EDITOR` | Level editor open |

**Script lifecycle in `main.c`:**
```
script_init()             ← once, after render_init
script_load("scripts/init.lua")  ← once, optional
... menu ...
[game start] →  script_set_game(&g)
                if (mr.script[0]) script_load(mr.script)   // e.g. horde.lua
                script_on_match_start(&g)
... gameplay ...
[exit] → script_shutdown()
```

---

## 6. Map Format (.oasmap)

Plain UTF-8 text. Lines starting with `#` outside the grid block are comments.

```
size <width> <height>
cellsize <float>          # default 2.0 — world units per cell
grid
<w characters per row, h rows>
spawn <type> <x> <y> <z> <team> <param>
```

### 6.1 Cell Types

| Char | Name | floor_h | ceil_h | Notes |
|------|------|---------|--------|-------|
| `#` | Wall | — | — | Solid, blocks movement and sight |
| `.` | Floor | 0.0 | 6.0 | Standard walkable floor |
| `^` | Vaulted | 0.0 | 8.0 | Extra tall room |
| `_` | Sunken | -1.0 | 6.0 | Slightly lowered |
| `-` | Pit | -2.0 | 6.0 | Deep pit |
| `1` | Platform low | 1.0 | 6.0 | |
| `2` | Platform mid | 2.0 | 6.0 | |
| `3` | Platform high | 3.0 | 6.0 | |
| `4` | Upper floor | 4.0 | 6.0 | |
| `a` | Ledge a | 1.0 | 8.0 | Raised + vaulted |
| `b` | Ledge b | 2.0 | 8.0 | Raised + vaulted |
| `*` | Atrium | 0.0 | 10.0 | Very tall open space |
| `e` | Ramp +X | 0→1 | 6.0 | Floor rises toward east |
| `w` | Ramp -X | 0→1 | 6.0 | Floor rises toward west |
| `s` | Ramp +Z | 0→1 | 6.0 | Floor rises toward south |
| `n` | Ramp -Z | 0→1 | 6.0 | Floor rises toward north |

**Ramps** linearly interpolate `floor_h` from 0 to 1 meter across the cell in the indicated direction. Chain several ramp cells to make longer slopes.

### 6.2 Spawn Directives

```
spawn <type> <wx> <wy> <wz> <team> <param>
```

- `wx`, `wz` are **world coordinates** (not cell indices). `wy` is ignored (always placed at floor).
- `yaw` in some parsers — see actual format: `spawn <type> <wx> 0.0 <wz> <team-or-0> <yaw-float> 0 <param>`

| Type | team | param | Notes |
|------|------|-------|-------|
| `player` | 0/1/2 | — | Spawn point. team 0 = FFA, 1 = red, 2 = blue |
| `pickup` | — | `PICKUP_*` | Pickup entity. param = kind (see constants) |
| `flag_red` | auto (1) | — | CTF red flag base position |
| `flag_blue` | auto (2) | — | CTF blue flag base position |

### 6.3 Example Map Snippet

```
# dm_simple — 10x10 arena
size 10 10
cellsize 2.0
grid
##########
#........#
#.1....1.#
#........#
#...##...#
#...##...#
#........#
#.1....1.#
#........#
##########

spawn player  3.0 0.0  3.0 0 0.0 0 0
spawn player 17.0 0.0  3.0 0 3.14 0 0
spawn player  3.0 0.0 17.0 0 0.0 0 0
spawn player 17.0 0.0 17.0 0 3.14 0 0
spawn pickup  9.0 0.0  9.0 0 0.0 0 3
```

---

## 7. Adding a New Weapon in C

1. **Define the weapon** in `weapons_init` in `weapons.c`:
   ```c
   WeaponDef bfg = { "BFG 9000", 0, WPN_FIRE_PROJECTILE,
                     200, 2.0f, 0, 0.0f, 20.0f, 8.0f, 1, PURPLE };
   weapons_register(g, &bfg);
   ```

2. **Give players ammo** in `game_add_player` and `game_respawn_player`:
   ```c
   e->ammo[5] = 3;   // slot 5 = first custom weapon
   ```

3. **Add a pickup** for it by adding a `PICKUP_BFG_AMMO` constant to `common.h` and handling it in `game_apply_cmd`'s pickup switch statement.

4. **Optional: add a spawn to a map** with `spawn pickup <wx> 0 <wz> 0 0 0 <PICKUP_BFG_AMMO>`.

---

## 8. Adding a New Gamemode in C

1. **Add to the enum** in `common.h`:
   ```c
   typedef enum {
       OAS_MODE_ARENA = 0, OAS_MODE_TDM, OAS_MODE_CTF,
       OAS_MODE_SANDBOX, OAS_MODE_MYMODE,   // ← add here
       OAS_MODE_COUNT
   } OasGamemode;
   ```

2. **Add to `MODE_NAMES[]`** in `menu.c`.

3. **Add time limit** in `game_init` switch.

4. **Add win condition** in `game_tick`'s match-end section.

5. **Add map rotation** in `game_restart_match` if needed.

> **Prefer Lua scripting** over adding a C gamemode unless you need performance-critical tick logic. The `on_tick` hook runs at 60 Hz and is fast enough for almost anything.

---

## 9. Lua Scripting Guide

### 9.1 How Scripts Are Loaded

At startup, `main.c` calls:
```lua
script_load("scripts/init.lua")   -- auto-loaded if the file exists
```

`scripts/init.lua` is the **mod entry point**. Load additional scripts from it:

```lua
-- scripts/init.lua
local ok, err = pcall(dofile, "scripts/gamemodes/mygamemode.lua")
if not ok then oas.log("Error: " .. err) end
```

At runtime you can reload scripts from the console:
```
script load scripts/myscript.lua    -- load and execute a file
script reload                        -- re-execute scripts/init.lua
```

### 9.2 The Hook Table

All event callbacks live in the global `oas_hooks` table. Assign functions to it from any loaded script:

```lua
oas_hooks.on_tick = function(dt)
    -- called 60 times per second
end

oas_hooks.on_player_death = function(victim, attacker, weapon)
    oas.log(string.format("slot %d killed by slot %d", victim, attacker))
end
```

Only one function per hook is active at a time — the last script to assign a hook wins. To compose multiple scripts, save the previous hook and chain:

```lua
local prev_tick = oas_hooks.on_tick
oas_hooks.on_tick = function(dt)
    if prev_tick then prev_tick(dt) end
    -- your code here
end
```

### 9.3 Full Hook Reference

#### `oas_hooks.on_match_start()`
Called when a match begins (after `game_load_map` and all players are connected). Good place to set initial state, adjust frag limits, spawn extra pickups.

#### `oas_hooks.on_match_end(winner_slot, winner_team)`
Called the tick the match ends. `winner_slot` is -1 for team/no-winner modes. `winner_team` is 1 (red), 2 (blue), or 0 (no winner / FFA).

#### `oas_hooks.on_tick(dt)`
Called every simulation tick (60 Hz). `dt` is always `1/60` seconds. Avoid heavy computation — this is on the hot path.

#### `oas_hooks.on_player_connect(slot)`
Called when a player (human or bot) joins the match and their entity is created.

#### `oas_hooks.on_player_disconnect(slot)`
Called before a player slot is freed.

#### `oas_hooks.on_player_spawn(slot)`
Called each time a player respawns (including initial spawn). Good place to give custom loadouts.

#### `oas_hooks.on_player_death(victim, attacker, weapon)`
Called when a player dies. `attacker` equals `victim` on suicide. `weapon` is the weapon slot index.

#### `oas_hooks.on_pickup(slot, kind)`
Called when a player picks up an item. `kind` is one of the `PICKUP_*` constants.

#### `oas_hooks.on_damage(victim, attacker, dmg, weapon) → integer`
Called before damage is applied. **Must return the final damage value.** Return 0 to cancel damage, return `dmg` to pass through unchanged, or return a different value to modify it.

```lua
oas_hooks.on_damage = function(victim, attacker, dmg, weapon)
    if weapon == 2 then return dmg * 2 end  -- rockets do double damage
    return dmg
end
```

#### `oas_hooks.on_flag_taken(slot, team)`
CTF only. Called when a player picks up a flag. `team` is the flag's team (1=red, 2=blue).

#### `oas_hooks.on_flag_captured(slot, team)`
CTF only. Called when a player scores a capture. `team` is the capturing player's team.

#### `oas_hooks.on_map_load(map_name)`
Called after a new map is loaded and all spawn entities are placed.

#### `oas_hooks.on_hud_draw(sw, sh, local_slot)`
Called every **render frame** (not every tick). This is the **only** hook where `oas.draw_*` functions may be called. `sw`/`sh` are screen dimensions. `local_slot` is the local player's slot (-1 if spectating).

### 9.4 Full API Reference (`oas.*`)

#### Logging
```lua
oas.log(msg)                    -- prints to log file and console
```

#### Player Queries and Modifications
```lua
p = oas.get_player(slot)        -- returns player table (see §9.6) or nil
oas.set_player_health(slot, hp) -- set HP (no max enforced by API)
oas.set_player_armor(slot, ar)
oas.set_player_team(slot, team) -- 0=none 1=red 2=blue
oas.set_player_pos(slot, {x=, y=, z=})
oas.set_player_vel(slot, {x=, y=, z=})
oas.set_player_ammo(slot, weapon_slot, amount)
oas.set_player_weapon(slot, weapon_slot)
oas.set_player_model(slot, path)  -- path relative to assets/models/players/
oas.damage_player(victim, attacker, dmg, weapon)
oas.kill_player(slot)
oas.respawn_player(slot)
oas.add_bot()                   -- returns slot or -1
oas.remove_player(slot)
oas.player_count()              -- returns number of connected players
```

#### Game State
```lua
oas.get_mode()                  -- returns OAS_MODE_* int
oas.get_map_name()              -- returns string e.g. "dm_highrise"
oas.get_round_time()            -- seconds since match start (float)
oas.get_score(slot)             -- player's frag score
oas.set_score(slot, value)
oas.get_team_score(team)        -- team=1 or 2
oas.set_team_score(team, value)
oas.get_frag_limit()
oas.set_frag_limit(n)
oas.end_match(winner_slot, winner_team)  -- force match end
oas.send_chat(name, text)       -- broadcast a chat message
```

#### World Interaction
```lua
oas.spawn_pickup(kind, x, y, z)  -- kind = PICKUP_* constant
oas.spawn_effect(x, y, z, lifetime, kind)  -- visual only
```

#### Weapon Registration
```lua
slot = oas.register_weapon({
    name          = "Plasma Rifle",
    damage        = 18,
    rof           = 0.08,           -- seconds between shots
    fire_mode     = "hitscan",      -- "hitscan" or "projectile"
    spread        = 0.025,          -- radians cone half-angle
    pellets       = 1,
    proj_speed    = 0.0,            -- m/s (projectile only)
    proj_radius   = 0.0,            -- AOE radius m (projectile only)
    ammo_per_shot = 1,
    color         = {r=60, g=120, b=255},
})
-- slot is the weapon slot index; give ammo with oas.set_player_ammo(slot, weapon_slot, n)
```

#### Timing
```lua
oas.get_time()                  -- wall clock seconds (float, raylib GetTime)
```

### 9.5 Constants

```lua
-- Pickup kinds (used with spawn_pickup and on_pickup)
oas.PICKUP_ARMOR        -- 1
oas.PICKUP_HEALTH       -- 2
oas.PICKUP_ROCKETS      -- 3
oas.PICKUP_RAILS        -- 4
oas.PICKUP_SHELLS       -- 5
oas.PICKUP_MG_AMMO      -- 6
oas.PICKUP_QUAD         -- 7  (4× damage for 30s)
oas.PICKUP_MEGAHEALTH   -- 8  (150 HP, decays to 100)

-- Teams
oas.TEAM_NONE           -- 0
oas.TEAM_RED            -- 1
oas.TEAM_BLUE           -- 2

-- Gamemodes
oas.MODE_ARENA          -- 0  free-for-all
oas.MODE_TDM            -- 1  team deathmatch
oas.MODE_CTF            -- 2  capture the flag
oas.MODE_SANDBOX        -- 3  no scoring
```

### 9.6 Player Table Fields

`oas.get_player(slot)` returns a table with these read-only fields (reflect state at the time of the call):

```lua
p.slot      -- int: player slot index
p.name      -- string: player name
p.team      -- int: 0/1/2
p.is_bot    -- bool
p.health    -- int
p.armor     -- int
p.weapon    -- int: current weapon slot
p.ammo      -- NOT included (query separately if needed)
p.pos       -- table: {x, y, z} world position
p.vel       -- table: {x, y, z} velocity m/s
p.dead      -- bool: true if EF_DEAD flag set
p.score     -- int: frag count
p.deaths    -- int
```

> The table is a snapshot. Modifying its fields has no effect — use `oas.set_player_*` to change state.

### 9.7 HUD Drawing

Drawing functions are only valid inside `oas_hooks.on_hud_draw`. Calling them outside that hook will call raylib's draw functions outside a `BeginDrawing` block, which is undefined behavior.

```lua
oas_hooks.on_hud_draw = function(sw, sh, local_slot)
    -- Screen size
    local w, h = oas.screen_size()   -- same as sw, sh

    -- Draw a filled rectangle
    oas.draw_rect(x, y, width, height, r, g, b, a)

    -- Draw an outline rectangle
    oas.draw_rect_lines(x, y, width, height, r, g, b, a)

    -- Draw text (raylib default font)
    oas.draw_text(text, x, y, font_size, r, g, b, a)

    -- Measure text width (for centering)
    local tw = oas.measure_text(text, font_size)

    -- Current wall-clock time (for animations)
    local t = oas.get_time()
end
```

All color channels are 0–255 integers. Alpha is the last argument and defaults to 255 if omitted.

### 9.8 Registering Custom Weapons

Weapons registered via `oas.register_weapon` occupy slots 5 and up (slots 0–4 are the built-in weapons). The returned slot index is stable for the session.

To give a player the custom weapon:
```lua
local plasma_slot = oas.register_weapon({ name = "Plasma", ... })

oas_hooks.on_player_spawn = function(slot)
    oas.set_player_ammo(slot, plasma_slot, 50)
end
```

The weapon fires using the engine's built-in fire logic (hitscan or projectile) based on the `fire_mode` field. There is currently no hook for custom projectile behavior — projectiles use the C-side `weapons_tick` loop.

### 9.9 Hot-reloading Scripts

```
~ (tilde)                 open console
script reload             re-run scripts/init.lua
script load scripts/gamemodes/horde.lua   load a specific file
```

Hot-reloading re-executes the file in the existing Lua state. Variables and tables from previous runs persist unless explicitly cleared. To reset state cleanly, either:
- Store all mutable state in a local table that you initialize at the top of the script, or
- Restart the match (which calls `script_on_match_start` again).

---

## 10. Complete Lua Script Examples

### 10.1 Minimal gamemode skeleton

```lua
-- scripts/gamemodes/mymode.lua
-- Load from init.lua: dofile("scripts/gamemodes/mymode.lua")

local M = {}   -- module state

oas_hooks.on_match_start = function()
    oas.set_frag_limit(0)   -- unlimited — we manage end condition
    oas.send_chat("SERVER", "MyMode active!")
    M.timer = 0
end

oas_hooks.on_tick = function(dt)
    M.timer = M.timer + dt
    -- end match after 3 minutes
    if M.timer >= 180 then
        oas.end_match(-1, 0)
    end
end

oas_hooks.on_player_death = function(victim, attacker, weapon)
    local p = oas.get_player(victim)
    if p then
        oas.log(p.name .. " died")
    end
end

oas_hooks.on_hud_draw = function(sw, sh, local_slot)
    local remaining = math.max(0, 180 - M.timer)
    local label = string.format("Time: %d:%02d",
        math.floor(remaining / 60), math.floor(remaining) % 60)
    local w = oas.measure_text(label, 24)
    oas.draw_text(label, sw/2 - w/2, 8, 24, 255, 255, 255, 255)
end

return M
```

### 10.2 Horde mode (wave survival)

See `scripts/gamemodes/horde.lua`. Key design points:
- Uses `MODE_SANDBOX` so built-in frag/time limit logic doesn't fire.
- Sets `oas.set_frag_limit(9999)` to prevent the engine from ending the match.
- Tracks `bots_alive` by counting non-dead bot players in `on_tick`.
- Calls `oas.add_bot()` + `oas.set_player_health(slot, hp)` to spawn scaled waves.
- Calls `oas.end_match(-1, 0)` when all human players are dead.
- Uses `on_hud_draw` to show wave number and remaining bot count at the top of the screen.

### 10.3 Custom weapon registration

```lua
-- scripts/weapons/plasma.lua
local plasma_slot

oas_hooks.on_match_start = function()
    plasma_slot = oas.register_weapon({
        name          = "Plasma Rifle",
        damage        = 18,
        rof           = 0.08,
        fire_mode     = "hitscan",
        spread        = 0.025,
        pellets       = 1,
        ammo_per_shot = 1,
        color         = { r = 60, g = 120, b = 255 },
    })
    oas.log("Plasma Rifle registered as slot " .. plasma_slot)
end

oas_hooks.on_player_spawn = function(slot)
    if plasma_slot then
        oas.set_player_ammo(slot, plasma_slot, 60)
    end
end
```

### 10.4 Custom HUD widget

```lua
-- Draws a centered message that fades out after 3 seconds
local msg_text  = ""
local msg_timer = 0

local function show_message(text, duration)
    msg_text  = text
    msg_timer = duration or 3.0
end

oas_hooks.on_tick = function(dt)
    if msg_timer > 0 then msg_timer = msg_timer - dt end
end

oas_hooks.on_flag_captured = function(slot, team)
    local p = oas.get_player(slot)
    local name = p and p.name or "Someone"
    local color = team == oas.TEAM_RED and "RED" or "BLUE"
    show_message(name .. " captured for " .. color .. "!", 4.0)
end

oas_hooks.on_hud_draw = function(sw, sh, local_slot)
    if msg_timer <= 0 then return end
    local alpha = math.min(1.0, msg_timer) * 255
    local a = math.floor(alpha)
    local w = oas.measure_text(msg_text, 32)
    oas.draw_rect(sw/2 - w/2 - 12, sh/2 - 26, w + 24, 44, 0, 0, 0, a // 2)
    oas.draw_text(msg_text, sw/2 - w/2, sh/2 - 18, 32, 255, 220, 80, a)
end
```

---

## 11. Common Pitfalls

**Script state persists across `script_load` calls.**  
Re-loading a script does not reset its globals. Use local module tables and initialize them in `on_match_start`.

**`on_hud_draw` runs every render frame, not every tick.**  
Don't do heavy logic in `on_hud_draw`. Update state in `on_tick`, read it in `on_hud_draw`.

**`on_damage` must always return an integer.**  
If you forget a `return` statement, the C side receives `nil`, treats it as 0, and the target takes no damage. Always return `dmg` as the default.

**Player slots are not sequential.**  
Bots and players occupy the first available slot. Slot 0 is typically the host/local player but this is not guaranteed. Always iterate 0–15 and check `oas.get_player(slot) ~= nil`.

**`oas.register_weapon` must be called while the game is active.**  
Weapons registered before `game_init` is called, or after `weapons_shutdown`, are lost. Call it from `on_match_start`.

**Map coordinates vs cell coordinates.**  
Spawn directives in `.oasmap` use **world coordinates** (meters). Cell indices are `floor(world / cell_size)`. A 24×24 map with `cellsize 2.0` covers 48×48 world units.

**Custom player models.**  
`oas.set_player_model(slot, path)` sets a path relative to `assets/models/players/`. The renderer will attempt to load `assets/models/players/<path>.glb` the first frame it renders that slot. Supported formats: GLB, GLTF, OBJ (raylib `LoadModel`).

**Hooks are global, not per-script.**  
If two scripts both assign `oas_hooks.on_tick`, the second one overwrites the first. Use the chaining pattern described in §9.2 when combining scripts.

---

## 12. Engine Limits Reference

| Constant | Value | Notes |
|----------|-------|-------|
| `OAS_MAX_PLAYERS` | 16 | Slots 0–15 |
| `OAS_MAX_ENTITIES` | 2048 | All entity types share this pool |
| `OAS_MAX_WEAPONS` | 16 | Slots 0–4 built-in, 5–15 for scripts |
| `OAS_TICK_HZ` | 60 | Simulation rate |
| `OAS_SNAPSHOT_HZ` | 20 | Network snapshot rate |
| `OAS_DEFAULT_PORT` | 27960 | UDP |
| `ED_MAX_DIM` | 64 | Max map dimension in the level editor |
| `ED_MAX_SPAWNS` | 128 | Max spawn points per map |
| Map file max size | 64×64 cells | Hard-coded in `map.c` nav arrays |
| `NAV_MAX_DIM` | 128 | BFS pathfinder grid cap |
| Weapon slots | 0–15 | Slot 0 = pistol (always registered) |
| Ammo per slot | `uint16_t` | 0–65535 |
| Chat message length | 128 chars | `Game.chat_input` |
| Player name length | 32 chars | `Game.player_names[slot]` |
| Console history | 12 lines | `CON_HIST_LINES` |

---

*Last updated: v0.11.1 — distance fog shader, pickup glow visibility pass, sci-fi dark visual overhaul.*
