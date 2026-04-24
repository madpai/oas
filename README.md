# OpenArena Sandbox (OAS)

A fast-paced, open-source arena FPS built in C with [raylib](https://www.raylib.com/). Inspired by Quake 3, Doom, and Half-Life. Single-player vs bots works out of the box. Multiplayer runs over LAN/internet via UDP. Everything is procedural — no external textures, models, or sounds required to build and run.

**v1.0.0**

---

## Features

### Gameplay
- **5 weapons** — Pistol, Shotgun, Rocket Launcher, Rail Gun, Machinegun, each with distinct feel and role
- **Rocket jumping** — aim at your feet, fire and jump; classic arena movement at full cost
- **3 game modes** — Free-For-All, Team Deathmatch, Capture the Flag
- **6 maps** — `dm_arena`, `dm_bunker`, `dm_highrise`, `dm_tower`, `dm_vertigo`, `ctf_twin`
- **Powerups** — Quad Damage (4× damage, 30s) and Mega Health (150 HP, decays to 100)
- **Announcer** — FIRST BLOOD, KILLING SPREE, RAMPAGE, DOUBLE KILL, MONSTER KILL, etc.
- **Bots** — pathfinding, weapon selection by range, strafe dodge, CTF attacker/defender roles, pickup-seeking, stuck recovery

### Visuals
- Dark sci-fi aesthetic — procedural panel textures, per-map color palettes (Doom red, cold blue-steel, alien purple, industrial teal)
- Distance fog shader (GLSL, per-map tuned density and color)
- Distinct 3D pickup shapes with glow halos (shield stack, health cross, rocket, crystal, ammo box, etc.)
- 3D first-person weapon viewmodels (GLB/OBJ from `assets/models/weapons/`) with muzzle flash and bobbing
- Directional damage indicator, death free-look camera, animated crosshair, HP/armor bars
- Kill feed: attacker `[Weapon]` victim, color-coded

### Audio
- All sounds procedurally synthesized at first run and cached to `assets/sounds/` as standard WAV files — replace any file to override
- Positional audio — distant gunshots attenuate and pan based on world position
- Footsteps, weapon switch, announcer hits, powerup pickups, pain/death

### Engine
- **Lua 5.4 scripting** — custom weapons, gamemodes, HUD overlays, event hooks (`on_tick`, `on_kill`, `on_damage`, `on_flag_captured`, `on_hud_draw`, and more)
- **In-game level editor** — grid painter, live tile placement, save/load `.oasmap`
- **Replay system** — record and play back matches (`.oasrep`)
- **Dev console** (`~` key) — full command set including `give`, `god`, `noclip`, `tp`, `script load`, `log on/off`, `autoscreenshot on/off`
- **F3 debug overlay** — FPS, entity counts, player state, log tail
- **Multiplayer** via ENet UDP — host or join by IP, dedicated server mode supported
- Settings saved to `oas.cfg` (sensitivity, FOV, name, volume)

---

## Building

### Linux / macOS
```bash
make
./oas
```

Dependencies: `raylib`, `enet`, `lua5.4`. Install them first:

```bash
# Arch / CachyOS
sudo pacman -S raylib enet lua

# Ubuntu / Debian
sudo apt install libraylib-dev libenet-dev liblua5.4-dev

# macOS (Homebrew)
brew install raylib enet lua
```

### Windows (MSYS2)
```bash
# In the MSYS2 MinGW 64-bit shell:
pacman -S --needed mingw-w64-x86_64-{gcc,make,pkg-config,raylib,enet,lua}
make
./oas.exe
```

---

## Controls

| Key | Action |
|---|---|
| `W A S D` | Move |
| `Mouse` | Look |
| `Space` | Jump |
| `Left Ctrl` | Crouch |
| `Left click` | Fire |
| `1 / 2 / 3 / 4 / 5` | Switch weapon |
| `Q` | Quick-switch to last weapon |
| `Mouse wheel` | Cycle weapons |
| `T` | Global chat |
| `Y` | Team chat |
| `Tab` | Scoreboard |
| `F3` | Debug overlay |
| `~` | Dev console |
| `Esc` | Pause |

**Rocket jump:** fire the rocket launcher at your feet while jumping. Costs ~40% HP, gains big height.  
**Strafe jump:** hold `W + A` (or `W + D`), jump repeatedly, turn gently toward the strafe — accelerates past the ground speed cap.

---

## Launch Options

```bash
./oas                                  # open the menu
./oas +map dm_tower +bots 3            # jump straight into a match
./oas +map ctf_twin +mode ctf +bots 4  # CTF with bots
./oas +connect 192.168.1.10            # join a LAN server
./oas -dedicated +map dm_highrise +bots 4 +port 27960  # headless server
```

Default port: **27960 UDP**.

---

## Modding

### Custom sounds
Drop a WAV file into `assets/sounds/` with the matching name (e.g. `pistol.wav`, `rail.wav`). The game loads it instead of the synthesized version.

### Custom weapon and player models
Drop a GLB/OBJ into `assets/models/weapons/` (e.g. `pistol.glb`). Player models are set via Lua: `oas.set_player_model(slot, "assets/models/players/marine.glb")`.

### Custom maps
Maps are plain-text `.oasmap` files in `assets/maps/`. Edit them in any text editor or use the in-game editor (main menu → Editor). The map format is documented in `ARCHITECTURE.md`.

### Lua scripting
Drop a script in `scripts/` and load it with `script load scripts/myscript.lua` from the dev console, or add it to `scripts/init.lua` for auto-load on startup.

```lua
-- Simple example: double all damage
oas_hooks.on_damage = function(victim, attacker, dmg, weapon)
    return dmg * 2
end
```

Full API and hook reference in `ARCHITECTURE.md`.

---

## Project Layout

```
oas/
├── src/
│   ├── main.c          Entry point, main loop, app state machine
│   ├── common.h        Shared types, constants, version
│   ├── game.c/.h       Simulation, rules, scoring, announcer
│   ├── player.c/.h     Movement physics (Quake-style)
│   ├── weapons.c/.h    Hitscan, projectiles, explosions
│   ├── map.c/.h        .oasmap loader + collision
│   ├── render.c/.h     3D world, fog shader, HUD, viewmodels
│   ├── bot.c/.h        Bot AI (nav, combat, CTF roles)
│   ├── net.c/.h        ENet client/server networking
│   ├── sound.c/.h      Procedural synthesis + playback
│   ├── editor.c/.h     In-game level editor
│   ├── script.c/.h     Lua 5.4 scripting bridge
│   ├── replay.c/.h     Match recording/playback
│   ├── console.c/.h    Dev console
│   ├── menu.c/.h       Main menu / pause menu
│   ├── settings.c/.h   Settings load/save (oas.cfg)
│   └── log.c/.h        Logging + screenshot capture
├── assets/
│   ├── maps/           *.oasmap text maps
│   ├── sounds/         Synthesized WAV files (auto-generated, replaceable)
│   └── models/
│       ├── weapons/    GLB first-person weapon models
│       └── players/    GLB player models (optional, set via script)
├── scripts/
│   ├── init.lua        Auto-loaded on startup
│   ├── gamemodes/      horde.lua and other scriptable modes
│   └── weapons/        plasma.lua and other custom weapon examples
├── ARCHITECTURE.md     Full engine reference for modders and contributors
├── Makefile
└── README.md
```

---

## Contributing

The codebase is intentionally flat — each module is one `.c` file, no frameworks, no inheritance. `ARCHITECTURE.md` documents every system in detail and is kept in sync with the code.

**No code needed:**
- **Mappers** — author `.oasmap` files in a text editor or the in-game editor
- **Sound designers** — drop WAV replacements into `assets/sounds/`
- **Modelers** — drop GLB/OBJ weapon or player models into `assets/models/`

**Lua only:**
- Custom weapons, gamemodes, HUD widgets, event hooks — full API in `ARCHITECTURE.md`

**C:**
- New weapons, maps, bot behaviors, rendering effects — the engine is ~8000 lines across 16 files

---

## License

MIT. Do whatever you want with it.

## Credits

- Built on [raylib](https://www.raylib.com/) by Ramon Santamaria and contributors
- Network layer: [ENet](http://enet.bespin.org/) by Lee Salzman
- Scripting: [Lua 5.4](https://www.lua.org/)
- Inspired by Quake 3 Arena, Doom, and Half-Life
