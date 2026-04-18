# Modding OAS

## Current state (v0.1)

Weapon tuning lives in `src/weapons.c`, in `weapons_init()`. To add or tweak a weapon, edit that function and rebuild. Every weapon is one struct literal.

Lua-driven weapon loading is scaffolded (there's a `mod.c` hook) and scheduled for v0.2. The spec below describes the **upcoming** Lua API so map makers / weapon authors can start experimenting.

## Weapon Lua schema (upcoming v0.2)

Each `.lua` file in `assets/weapons/` returns a single table:

```lua
return {
    name = "My Weapon",     -- shown in HUD
    slot = 5,                -- 1..9, the number key for selection
    fire_type = "hitscan",   -- or "projectile"
    damage = 25,
    rof = 0.5,               -- seconds between shots
    ammo_per_shot = 1,

    -- hitscan-only:
    pellets = 1,             -- number of rays per shot
    spread = 0.02,           -- cone half-angle, radians

    -- projectile-only:
    proj_speed = 25.0,       -- muzzle speed, m/s
    proj_radius = 2.0,       -- splash radius, 0 = no splash

    -- optional hooks (future):
    on_fire    = function(shooter) end,
    on_hit     = function(shooter, victim, damage) end,
    on_explode = function(shooter, pos, radius) end,
}
```

## Full gamemode mods (upcoming)

Planned layout:

```
mods/
  my_gamemode/
    mode.lua
    maps/       (optional, mode-specific maps)
    weapons/    (optional, mode-specific weapons)
```

`mode.lua` will define these callbacks:

- `on_match_start()`
- `on_round_start()`
- `on_player_spawn(slot)`
- `on_player_death(victim, attacker, weapon)`
- `on_match_tick(dt)`
- `rules` table: frag_limit, time_limit, respawn_delay, friendly_fire

## What's stable, what's not

**Stable (safe to build on):**
- `.oasmap` file format
- Entity type IDs in `common.h`
- Weapon slot numbers 1–4 (pistol, shotgun, rocket, rail)

**Evolving (expect breakage):**
- Lua API surface (versioned once locked down)
- Network protocol (will bump `OAS_PROTOCOL_VERSION`)
- Bot AI function signatures
