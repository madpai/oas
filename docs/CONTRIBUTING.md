# Contributing to OAS

Welcome! OAS is built to be community-driven. Here's how you can help.

## Report bugs or suggest features

Open a GitHub issue. For bugs, include:
- OS and version
- Build command used (e.g. `./scripts/build.sh --nonet`)
- What you did, what you expected, what happened
- `oas.log` if one was produced

## Contribute content (no code)

**Maps** — see `docs/MAP_FORMAT.md`. Drop `.oasmap` files in `assets/maps/` and open a PR.

**Weapon tuning** — try adjusting values in `src/weapons.c` (`weapons_init` function). Once the Lua system is live in v0.2, you'll just drop a `.lua` file.

**Textures** — 64x64 or 128x128 PNG, in `assets/textures/`. The renderer uses procedurally generated textures by default, but will prefer files if you put them in the textures folder (hookup in 0.2).

**Sounds** — WAV or OGG under 500 KB, in `assets/sounds/` (audio hookup in 0.2).

## Contribute code

Code is intentionally kept flat, readable, and under-engineered. Any source file should be understandable in ~15 minutes.

### Style

- C99, 4-space indent, K&R braces.
- No heap allocations in the hot path. Use fixed-size arrays (`OAS_MAX_*` constants).
- Functions that modify `Game*` take it as first arg.
- No globals except clearly scoped static file-locals (e.g. `g_srv` in net.c).

### Pull request checklist

- Builds with both `./scripts/build.sh` and `./scripts/build.sh --nonet` without warnings (`-Wall -Wextra`).
- No new *required* dependencies. Optional ones gated behind `#ifdef` are fine.
- No new external assets larger than 1 MB without a discussion first.
- New weapons ship with a `.lua` file + a line in README.
- New maps include at least 4 spawns and 2+ pickups.

### Good first issues

- Smarter bot pathfinding (a* on the grid)
- More weapons (grenade launcher, plasma gun, lightning gun, BFG)
- More maps (CTF-style layouts, vertical maps with `^`/`_`)
- Audio hookup in `src/sound.c` (new module — scaffolding welcome)
- Particle system for explosions and blood
- Minimap in the HUD
- Chat messages (both in-game text chat and kill-feed customization)
- Server browser (UDP broadcast + list of found servers)

## License

By contributing you agree your code is licensed under MIT, the same as the project.
