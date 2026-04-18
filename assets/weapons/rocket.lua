-- OpenArena Sandbox weapon: Rocket Launcher
-- Drop this file in assets/weapons/ and the game will load it at startup
-- (once Lua support is wired up — scheduled for 0.2).
return {
    name = "Rocket Launcher",
    slot = 3,
    fire_type = "projectile",
    damage = 100,
    rof = 0.8,
    proj_speed = 30.0,
    proj_radius = 3.5,
    ammo_per_shot = 1,
}
