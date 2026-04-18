# OAS Map Format (.oasmap)

Plain text, line-based. Editable in any text editor. Saves losslessly with a future GUI editor.

## Sections

### `size <w> <h>`
Grid dimensions (cells). Typical: 16x16 to 32x32.

### `cellsize <meters>`
World-space size of one cell. Default 2.0.

### `grid`
A `<h>`-line block follows. Each line has `<w>` characters:

| Char | Meaning |
|---|---|
| `.` | floor (default ceiling height 4m) |
| `#` | solid wall cell |
| `^` | high-ceiling floor cell (6m) |
| `_` | pit (floor at -1m) |

### `spawn <kind> <x> <z> <yaw> [team] [param]`

`kind`:
- `player`  — player spawn point
- `pickup`  — pickup (see table below)

`x` and `z` are in **world units** (not grid cells). `yaw` is in radians (0 = facing -Z).

### Pickup kinds (`param` column)
| param | item |
|---|---|
| 1 | Armor (+50) |
| 2 | Health (+25) |
| 3 | Rockets (+5) |
| 4 | Rail slugs (+3) |
| 5 | Shotgun shells (+10) |

## Example

```
# A tiny 8x8 room
size 8 8
cellsize 2.0

grid
########
#......#
#......#
#..##..#
#..##..#
#......#
#......#
########

# Two spawns
spawn player 4  4 0.0 0 0
spawn player 12 12 3.14 0 0

# One armor in the middle
spawn pickup 8 8 0.0 0 1
```

## Tips for good maps

- **Four spawns minimum** — prevents "nobody has room to spawn" edge cases.
- **Pickups drive flow.** Place the big armor in a spot that costs something to hold.
- **Verticality matters.** Use `^` and `_` for interesting sightlines.
- **Scale:** 2m cells means a 20x20 grid is a 40m x 40m arena. Smaller is faster fights.

## Placing things on the grid

The grid is at integer positions (0, 0), (0, 2), (0, 4)... with `cellsize 2.0`. For a clean feel, place spawns and pickups at `cell_index * cellsize + 1.0` — right in the middle of a cell. Example: row 3, col 5 → `x = 5 * 2 + 1 = 11, z = 3 * 2 + 1 = 7`.
