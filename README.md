# OpenArena Sandbox (OAS)

A fast-paced, open-source, moddable arena FPS inspired by Quake, Doom, and Counter-Strike 1.6. Built in C with [raylib](https://www.raylib.com/) for maximum portability and a tiny binary.

![OAS screenshot placeholder](docs/screenshot.png)

**Current state: v0.6.4 — Observability pass (logging, F3 overlay, ~ console)** Single-player vs bots works. Multiplayer works over LAN. Community tools (maps, Lua weapons, sound files, 2D weapon sprites, 3D weapon models) are scaffolded and ready to be expanded.

### v0.6.4 patch notes — observability pass
- **Logging system** — timestamped events go to `oas.log` next to the executable. Levels: DEBUG / INFO / WARN / ERROR. Stderr echoes INFO+. Ring buffer (16 lines) backs the in-game log tail.
- **F3 debug overlay** — live view of FPS, frame time, tick, entity counts, local player state (pos, vel, yaw/pitch, HP/armor/ammo/flags/spawn_protect), mouse delta per frame (helps diagnose input issues), and a tail of recent log entries.
- **Dev console (`~` key)** — tilde opens a quake-style console with command history (up/down arrow recall). Commands: `help`, `give <type> <n>`, `god`, `noclip`, `tp x y z`, `tp_flag <team>`, `set fraglimit|timelimit <n>`, `kill`, `dump`, `clear`, `loglevel <file|stderr> <level>`, `screenshot`, `quit`.
- **God / noclip cheats actually work** — god blocks all incoming damage for the local player; noclip makes your body a free-flying camera that ignores walls and gravity (jump=up, crouch=down).
- **Floor texture anti-aliasing** — floor now uses mipmaps + trilinear filtering instead of point sampling, eliminating moire at distance.
- **Mouse delta diagnostics** — every second `game_build_local_cmd` logs the current mouse delta + sensitivity + FPS at DEBUG level, so `oas.log` captures enough data to diagnose Linux/X11 mouse roughness.
- **Replay recorder** — binary replay format (`.oasrep`). Records local OasCmd per tick + seed + map + mode. Not yet hooked to the console or launch flag — Claude Code session will finish wiring.
- **See `docs/DEBUGGING.md`** for a full debugging guide.

### v0.6.3 patch notes
- **Weapon pickups on death** — dying drops your held weapon (if it had ammo) or your best remaining stockpile. Marked with the matching pickup glyph, auto-decays after 20s, doesn't respawn. Gives kills strategic value beyond the frag point.
- **Respawn / death screen** — dark red-bordered band across the middle showing "YOU ARE DEAD", "Killed by [name] ([weapon])", and a visual countdown bar.
- **Gore polish** — kills now spawn 8 tumbling gib cubes (blood red, dark red, bone colored) with physics — gravity pulls them down, they bounce on the floor, fade out over ~1.6 seconds. More satisfying than the old flat blood square.

### v0.6.2 patch notes
- **Round time limit** — matches now also end when the time runs out (10 min for FFA/TDM, 15 min for CTF). Highest score wins on timeout; draws possible in team modes. Countdown shown at the bottom of the HUD.
- **TAB scoreboard** — hold TAB in-game to see a full scoreboard overlay: Name, Team, Score, Deaths, K/D ratio. Sorted by score. Local player highlighted gold, red/blue team colors.
- **Deaths counter** — deaths now tracked per-player for the scoreboard (previously only kills).
- **Bot chatter** — bots now trash-talk on kills (15% chance), react to being killed (8%), and call out flag captures/grabs/returns in CTF (25–40%). 20+ one-liners. Makes singleplayer and sparse servers feel less silent.

### v0.6.1 patch notes
- **Network chat works!** T/Y messages now go through the server and broadcast to all connected clients (team-filtered for Y-chat in team modes). You'll see everyone's messages in multiplayer.
- **Name propagation** — server now broadcasts a roster (names + teams) to all clients on join/leave/rename. Everyone sees your configured name in the kill feed and chat.
- **Settings name sent on connect** — the initial HELLO packet now carries `g_settings.player_name` instead of hardcoded "Player".

### v0.6.0 patch notes
- **Player name in settings** — set your name in the Settings screen (top row). Saved to `oas.cfg`. Applied to your player entity when you join a match.
- **Auto-restart + map rotation** — when a match ends, the scores reset and a new round starts after an 8-second countdown. After 2 matches on a map, the game rotates to the next map in the gamemode's pool. No disconnect between matches anymore.
- **In-game chat** — press `T` for global chat, `Y` for team chat. Movement freezes while typing. Enter sends, Esc cancels. Chat log in bottom-left shows last 8 messages, fades after 10s (persists while chat is open). Team-colored sender names (red/blue tint). Networking-wise, chat is currently local-only — messages show on your screen. Actual multi-client chat broadcast coming in v0.6.1.

### v0.5.1 patch notes
- **Team color indicators** — Team 1 is now properly RED, Team 2 is BLUE (was reversed). FFA players get per-slot varied colors so they're easy to tell apart. Colored ring at each player's feet in team modes.
- **Spawn protection** — 3 seconds of invulnerability when you respawn, visualized as a pulsing gold aura. Breaks immediately on movement, jump, or firing — so you can't camp under the shield.
- **Round-end screen** — when a team reaches the capture/frag limit, a proper match-over screen appears. Scales-in animated headline, final scores panel (ranked for FFA, color-coded for team modes), press ESC/ENTER/Space/click to return to the main menu.

### v0.5.0 patch notes
- **Three Deathmatch variants** — Free-For-All (classic arena), Team Deathmatch (red vs blue, with friendly-fire disabled and team scoring), and Capture The Flag (pick up enemy flag, return to your base to score). Selectable from the Single Player menu via the Gamemode row.
- **Capture The Flag mode complete** — flags render as red/blue poles at each team's base, pick up enemy flag by touching it, drop on death (auto-returns after 30s), capture by bringing it to your flag (if yours is still home). HUD shows each flag's state and carrier, plus big on-screen announcements for captures/returns/steals.
- **New CTF map** — `ctf_twin` — symmetric 36x22 arena with red base on the left, blue on the right, mid-field power pickups (armor, rails, rockets).
- **Team-aware spawning** — in team modes, you spawn at your team's side of the map (uses the `team` field on `spawn player` entries in .oasmap files).
- **Friendly fire disabled** — in TDM/CTF, damage from teammates is zeroed (but rocket knockback still applies, so you can still boost teammates with a carefully aimed splash).
- **Weapon balance pass** — Pistol slightly faster ROF and more damage (85 DPS, was 75). Shotgun tighter spread (was 0.08 rad, now 0.05) — lethal at 5m, useless past 12m. Rocket damage reduced 100→85 (prevented one-shot kills on full armor + HP players). Rail damage up 80→100 for a proper two-shot kill at any range.

### v0.4.0 patch notes
- **Rocket jumping is in!** Aim at your feet, fire, and jump at impact — you'll launch yourself several meters up at the cost of ~40% of your HP. Classic arena-FPS movement is now fully available.
- **New map: dm_vertigo** — a multi-level arena built around rocket jumping. Central 3m-tall pillar with an armor pickup on top (reachable only by rocket-jumping or taking the long way around). Four corner platforms at 1m and 2m heights, atrium-level ceilings, pickups placed to reward vertical play.
- **Map format extended** — cell characters `1234` for raised platforms, `-` for deep pits, `*` for atrium ceilings. See `docs/MAP_FORMAT.md`.
- **Much better pistol and shotgun sounds** — completely rewrote the synthesis. Pistol now has a proper transient click + filtered body thump + metallic ring tail (3-layer synthesis). Shotgun has an explosive broadband crack + low rumble + mid-frequency crunch + subtle pump-action clack at the end (4-layer). Should feel way more visceral.
- **Much smarter bots** — bots now seek out pickups (armor, health, ammo) when they're useful, retreat to grab health when low on HP, dodge incoming rocket projectiles by strafing perpendicular to their trajectory, and use unpredictable movement patterns instead of the old simple left-right oscillation. Weapon choice is more nuanced too.

### v0.3.0 patch notes
- **Weapon switching fixed** — number keys 1-4 now reliably swap weapons (previous bug: at 1000+ FPS, keypresses on frames between the 60Hz ticks were silently dropped). Input is now buffered per-frame and consumed per-tick.
- **Q quick-switch** to last-used weapon (classic Quake behavior).
- **Mouse wheel feels fluid** — fast scrolls now advance multiple weapon slots correctly (was capped at 1 slot per non-zero wheel event regardless of scroll speed).
- **3D weapon viewmodels** — if you drop a GLB/OBJ/GLTF/IQM model at `assets/models/weapons/pistol.glb` (or shotgun, rocket, rail), OAS now renders it as a proper first-person 3D model attached to the camera. Falls back to the 2D silhouette if no model is found. Recommended: Kenney's Blaster Kit (CC0) — https://kenney.nl/assets/blaster-kit — 35 low-poly weapons that match OAS's aesthetic.
- **Per-weapon transform table** — position/scale/rotation of each 3D model can be tuned in `src/render.c` → `VIEW_XFORMS` to line up with your specific asset.

### v0.2.1 patch notes
- **Better viewmodels** — weapon sprites in your hand now have actual per-weapon silhouettes instead of colored rectangles. Pistol has a slide, trigger guard, and wooden grip; shotgun has twin barrels and a wooden stock; rocket launcher has a big tube with rings; rail gun has a scope, energy coils, and a glowing blue muzzle.
- **Better player models** — blocky humanoids now have walking animations (swinging legs and arms), two-tone coloring with shoulder pads, belt, boots, gloves, and the held weapon in their hands color-matches their equipped weapon.
- **Custom weapon sprites** — modders can now drop `pistol.png`, `shotgun.png`, `rocket.png`, `rail.png` (or `slot4.png` through `slot7.png`) into `assets/weapons/` to replace the default silhouettes. The game loads them lazily on first weapon switch.
- **Per-weapon muzzle flashes** — rocket launcher has a big flash, shotgun medium, rail gun a compact blue flash, pistol a small yellow one.

### v0.2.0 patch notes
- **Audio is in!** 13 procedurally-synthesized sounds generated at first launch: pistol pop, shotgun boom, rocket whoosh, rocket explosion, rail gun zap, hit/pain/death sounds, jump/land thuds, pickup chime, UI click/hover. 44.1kHz/16-bit mono WAVs. Total ~300 KB, cached to `assets/sounds/` so modders can replace individual files.
- **Positional audio:** other players' gunshots and distant explosions are attenuated and panned based on their world position. Your own gun always sounds centered and loud.
- **Modding hook:** if a WAV file exists in `assets/sounds/` at startup, it's loaded instead of the procedural version. Drop in `pistol.wav` to replace the default pistol sound — no code needed.
- **Master volume slider** in settings now actually works (applies live while you drag).

### v0.1.2 patch notes
- **Settings screen** — new Settings page accessible from main menu and pause menu; sliders for mouse sensitivity and FOV, toggle for invert-Y, placeholder for master volume; settings saved to `oas.cfg` in the game directory
- **Mouse sensitivity** — default roughly 2x higher than 0.1.0/0.1.1 (was noticeably sluggish); now adjustable 0.1–3.0
- **Cursor visibility** — fixed cursor staying visible during gameplay on Windows (was caused by `EnableCursor` being called every frame in the menu, skewing Windows' ShowCursor counter); cursor now hides cleanly in game and reveals in menus/pause
- **FOV control** — field of view now adjustable 70–110 degrees (default 90)

### v0.1.1 patch notes
- **Menu input:** fixed mouse-hover permanently overriding keyboard selection (keys now work, hover only steals focus when mouse is actually moving)
- **Physics:** fixed double-tick in listen-server mode (you were getting gravity and acceleration applied twice per tick — felt like ice skating and auto-jumping)
- **Camera:** fixed slot mismatch between server's peer tracking and player-entity assignment (camera was attaching to a bot in third-person — now correctly first-person)
- **Spawning:** player now starts exactly on the floor with ground flag set, so friction works from frame 1

## Features

- **Three gamemodes** (Arena playable; Tactical and Sandbox are scaffolded)
- **Quake-style movement** with working strafe-jumping
- **Four built-in weapons** — Pistol, Shotgun, Rocket Launcher, Rail Gun
- **Bots** that pick weapons by range, strafe, and jump
- **Full HUD** — health bar, armor, weapon slots, kill feed, scoreboard, minimap-ready
- **Weapon viewmodels** with muzzle flashes and bobbing
- **Effects** — tracers, explosions, pickup visuals
- **Multiplayer** via UDP (enet) — host a server, join by IP
- **Main menu** with single-player / multiplayer / host / join screens
- **Pause menu** (Esc in-game)
- **Grid-based plain-text maps** — anyone can author one in a text editor
- **Cross-platform** — Linux, macOS, Windows, web, Android (build scripts included)

## Quick Start

### Linux / macOS (one command)
```bash
./scripts/build.sh
./oas
```

The script detects your package manager (pacman, apt, dnf, brew, etc.), offers to install raylib and enet if missing, and builds the game. Then just run `./oas`.

### Windows
Install MSYS2 from <https://www.msys2.org/>, open the "MSYS2 MinGW 64-bit" shell, then:
```bash
pacman -S --needed mingw-w64-x86_64-{gcc,make,pkg-config,raylib,enet}
./scripts/build_msys2.sh
./oas.exe
```

### Android
See `scripts/build_android.sh` for the full walkthrough. Requires the Android SDK + NDK and takes about 10 minutes of one-time setup.

## Controls

| Key | Action |
|---|---|
| `W A S D` | Move |
| `Mouse` | Look |
| `Space` | Jump |
| `Left Ctrl` | Crouch |
| `Left click` | Fire |
| `Right click` | Alt-fire (future use) |
| `1 / 2 / 3 / 4` | Switch weapon |
| `Q` | Quick-switch to last used weapon |
| `Mouse wheel` | Cycle weapons (supports fast multi-slot scrolls) |
| `E` | Use / interact |
| `Esc` | Pause menu |

### Movement tips (Quake-style)

- **Strafe-jump:** hold W + A (or W + D), jump continuously, turn gently toward the strafe direction. You accelerate past the ground speed cap.
- **Circle-jump:** start crouched, turn 90°, jump and strafe — builds speed fast.
- **Rocket-jump:** planned (self-damage needs to be enabled in config). Not yet in v0.1.

## Command-line Launch Options

```bash
./oas                                    # launch the menu
./oas +map dm_tower +bots 3              # jump straight into a match
./oas +map dm_arena +bots 5 +mode arena  # different map, more bots
./oas +connect 192.168.1.10              # join a server
./oas +connect 192.168.1.10 +port 27960  # explicit port
./oas -dedicated +map dm_tower +bots 4   # dedicated server, no window
./oas --help                             # full list of flags
```

## Multiplayer — Hosting and Joining

### Host a local-network game
1. Launch `./oas`
2. Main Menu → Multiplayer → Host Server
3. Pick mode, map, bots, port → Start Hosting
4. Share your LAN IP with friends (`ip a` on Linux, `ipconfig` on Windows)

### Join a game
1. Launch `./oas`
2. Main Menu → Multiplayer → Join Server
3. Type the host's IP → Connect

### Dedicated server
For community servers, run without a window:
```bash
./oas -dedicated +map dm_tower +bots 4 +port 27960
```
Great as a systemd service or in a screen/tmux session on a home server.

### Firewall
The default port is **27960 UDP**. Open it on the host if connecting from outside the LAN.

## Project Layout

```
oas/
├── src/
│   ├── main.c          Entry point, main loop
│   ├── common.h        Shared types and tuning constants
│   ├── game.c/.h       Game state, rules, scoring, kill feed
│   ├── player.c/.h     Movement physics (Quake-style)
│   ├── map.c/.h        .oasmap loader + collision
│   ├── weapons.c/.h    Hitscan, projectiles, explosions
│   ├── render.c/.h     3D world, HUD, viewmodel
│   ├── menu.c/.h       Main menu + pause menu
│   ├── net.c/.h        enet client/server
│   └── bot.c/.h        Bot AI
├── assets/
│   ├── maps/           *.oasmap text maps
│   ├── weapons/        Lua weapon defs (future)
│   ├── textures/       optional PNG textures
│   └── sounds/         optional sounds
├── mods/               drop-in community mods
├── scripts/
│   ├── build.sh        Linux/macOS one-command build
│   ├── build_msys2.sh  Windows native build
│   ├── build_windows.sh Cross-compile to Windows from Linux
│   └── build_android.sh Android build walkthrough
├── docs/               Contributor and modding docs
├── Makefile            Cross-platform build
└── README.md
```

## Contributing

OAS is designed to be community-driven. See `docs/CONTRIBUTING.md`.

**No code needed:**
- **Mappers** — drop `.oasmap` files in `assets/maps/`, they appear in the menu. See `docs/MAP_FORMAT.md`.
- **Artists** — PNG textures in `assets/textures/`, or the game's procedural textures work fine.
- **Sound designers** — WAV/OGG in `assets/sounds/` (audio hookup scheduled for 0.2).

**A little code:**
- **Weapon modders** — Lua weapon files, full API in `docs/MODDING.md` (hookup scheduled for 0.2).
- **Bot scripters** — bot AI in `src/bot.c` is one function and 50 lines. Make it smarter.

**Engine work:** code is intentionally flat and readable. Any file is ~15 minutes to understand.

## Roadmap

v0.2 planned:
- Audio (gunshots, impacts, footsteps, pickup sounds)
- Lua weapon system live-loading
- Client-side prediction reconciliation (rewind & replay)
- Delta-compressed snapshots (~10x bandwidth reduction)
- Lag compensation for hitscan
- LAN server discovery (UDP broadcast)
- More maps

v0.3:
- Tactical mode full round logic (buy menu, bomb timer)
- Sandbox mode prop spawning
- Proper player/weapon models (MD2 or GLTF support)
- Sound attenuation and positional audio
- Web build via WebSocket relay

## License

MIT. Do whatever you want with it.

## Credits

- Built on [raylib](https://www.raylib.com/) by Ramon Santamaria and contributors
- Network layer built on [ENet](http://enet.bespin.org/) by Lee Salzman
- Inspired by Quake 3 Arena, Doom, and Counter-Strike 1.6
