#ifndef OAS_REPLAY_H
#define OAS_REPLAY_H

#include "common.h"

typedef struct Game Game;

/* Replay file format (little-endian):
 *   magic:    4 bytes "OASR"
 *   version:  uint32  (= 1)
 *   seed:     uint32  (RNG seed for SetRandomSeed on playback)
 *   mode:     uint8   (OasGamemode)
 *   map_len:  uint8
 *   map:      map_len bytes (no NUL)
 *   frames:   repeated until EOF:
 *       tick: uint32
 *       forward, strafe, yaw, pitch: 4 x float
 *       buttons: uint16
 *       weapon_select: uint8
 *
 * Note: replays are deterministic only if RNG is derived from the seeded
 * SetRandomSeed call, which covers all GetRandomValue uses (bot chatter,
 * gib spawns, etc). Network games are not deterministic and cannot be
 * replayed.
 */

bool replay_record_begin(const char* path, uint32_t seed,
                          uint8_t mode, const char* mapname);
void replay_record_cmd(uint32_t tick, const OasCmd* cmd);
void replay_record_end(void);
bool replay_is_recording(void);

bool replay_play_begin(const char* path,
                        uint32_t* out_seed,
                        uint8_t*  out_mode,
                        char*     out_mapname, int mapname_cap);
bool replay_play_next(uint32_t* out_tick, OasCmd* out_cmd);
void replay_play_end(void);
bool replay_is_playing(void);

#endif
