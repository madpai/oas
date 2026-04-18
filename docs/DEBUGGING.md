# Debugging OpenArena Sandbox

This doc covers the observability tooling added in v0.6.4.

## The log file (`oas.log`)

Every time the game starts, `oas.log` is written in the working directory. It
contains timestamped events with level annotations:

```
14:23:01.456 INFO  OAS v0.6.4 starting (argc=1)
14:23:01.789 INFO  [net] server listening on :27666
14:23:02.012 DEBUG mouse dx=0.000 dy=0.000 sens=1.000 fps=144
14:23:15.345 INFO  [game] Player1 wins with 30 frags!
```

- **Levels:** `DEBUG` (verbose, file only by default), `INFO` (normal events),
  `WARN` (recoverable issues), `ERROR` (failures).
- **File level** defaults to DEBUG, so everything is captured.
- **Stderr level** defaults to INFO, so your terminal sees the important stuff
  only.
- Adjust at runtime with `loglevel file debug` or `loglevel stderr warn` from
  the console.
- The log is truncated on each launch — if you want to keep one, copy it before
  relaunching.

## F3 — in-game debug overlay

Press **F3** during a match to toggle an overlay in the top-left that shows:

- **FPS**, frame time (ms), current tick
- Screen size, DPI scale factor
- Entity counts broken down by type (players / pickups / projectiles /
  effects / flags)
- Local player state:
  - Position (x/y/z)
  - Velocity vector and magnitude
  - Yaw and pitch (both radians and degrees)
  - Health, armor, current weapon, ammo array, flag field
  - On-ground flag, spawn-protection remaining
- Last mouse delta in pixels (useful for diagnosing input issues)
- Current round time / time limit
- Last 8 lines of the log ring buffer

This is your first stop for "something is off" bug reports. If position or
velocity is weird, if you're stuck on something invisible, if a kill didn't
register — the overlay shows the real in-memory state.

## `~` — developer console

Press **tilde** (`` ` `` / `~`) to open a Quake-style drop-down console.
While open, movement and firing are frozen, and character input goes to the
console buffer. Press `~` again or `Esc` to close. `Enter` executes.

Use **up/down arrows** to scroll through your previous 16 commands.

### Commands

| Command | Effect |
|---|---|
| `help` | Lists all commands |
| `give pistol N` / `give shells N` / `give rockets N` / `give rails N` | Add ammo |
| `give health N` / `give armor N` | Restore HP / armor (caps at 200) |
| `god` | Toggle invulnerability for the local player |
| `noclip` | Toggle walk-through-walls, fly-anywhere mode (jump=up, crouch=down) |
| `tp x y z` | Teleport the local player to world coordinates |
| `tp_flag 1` / `tp_flag 2` | Teleport to the red / blue flag position |
| `set fraglimit N` | Change the current match's frag limit |
| `set timelimit N` | Change time limit (seconds) |
| `kill` | Suicide (respawn timer starts) |
| `dump` | Dump all active entities to the log at DEBUG level |
| `clear` | Clear console scrollback |
| `loglevel file debug` | Set file log level |
| `loglevel stderr warn` | Set stderr log level |
| `screenshot` | Save current framebuffer as `screenshot_<timestamp>.png` |
| `quit` | Exit the game immediately |

All commands are echoed to `oas.log`, so you can trace what cheats / settings
were active during a session after the fact.

## Mouse delta diagnostics

The `game_build_local_cmd` function logs the current mouse delta once per
second at DEBUG level when you're playing. Look for lines like:

```
14:23:15.010 DEBUG mouse dx=2.000 dy=-1.000 sens=1.000 fps=144
14:23:16.011 DEBUG mouse dx=0.000 dy=3.000 sens=1.000 fps=142
```

If deltas are always integers (never fractional), you're hitting X11 polling
quantization. Fixes to try:

1. `SetMousePosition(sw/2, sh/2)` every frame + compute delta manually
2. Exponential smoothing (weighted average with previous delta)
3. Enable raw mouse input if your raylib build supports it

If you see huge gaps (>60 ms between entries), frames are being dropped.
Check FPS in the same log line.

## The replay system (foundation — not fully wired yet)

`src/replay.h` / `src/replay.c` define a binary replay format (`.oasrep`)
that records the local player's `OasCmd` per tick along with the RNG seed,
map, and game mode. This is the foundation for determinism-testing and
bug reproduction.

Current state: the format and record/play API are implemented but not yet
hooked into the game loop or console. The Claude Code session will finish
wiring this up.

## Reporting bugs

When something looks wrong:

1. Press **F3** and note what the overlay shows
2. Check `oas.log` for nearby log entries
3. If reproducible, record a replay (once wired) and share the `.oasrep`
4. If a specific command causes the issue, share the console history

This makes bugs actionable without me having to play the game myself.
