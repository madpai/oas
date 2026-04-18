#define _POSIX_C_SOURCE 200809L
#include "replay.h"
#include "log.h"
#include <stdio.h>
#include <string.h>

#define REPLAY_MAGIC "OASR"
#define REPLAY_VERSION 1

static FILE* g_rec = NULL;
static FILE* g_play = NULL;

static void w_u8 (FILE* f, uint8_t  v) { fwrite(&v, 1, 1, f); }
static void w_u16(FILE* f, uint16_t v) { uint8_t b[2] = { v & 0xFF, (v >> 8) & 0xFF }; fwrite(b, 1, 2, f); }
static void w_u32(FILE* f, uint32_t v) { uint8_t b[4] = { v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, (v >> 24) & 0xFF }; fwrite(b, 1, 4, f); }
static void w_f32(FILE* f, float v)    { union { float f; uint32_t u; } u; u.f = v; w_u32(f, u.u); }

static uint8_t  r_u8 (FILE* f) { uint8_t v = 0; fread(&v, 1, 1, f); return v; }
static uint16_t r_u16(FILE* f) { uint8_t b[2]; if (fread(b, 1, 2, f) != 2) return 0; return (uint16_t)(b[0] | (b[1] << 8)); }
static uint32_t r_u32(FILE* f) { uint8_t b[4]; if (fread(b, 1, 4, f) != 4) return 0; return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24); }
static float    r_f32(FILE* f) { union { uint32_t u; float f; } u; u.u = r_u32(f); return u.f; }

bool replay_record_begin(const char* path, uint32_t seed,
                          uint8_t mode, const char* mapname) {
    if (g_rec) fclose(g_rec);
    g_rec = fopen(path, "wb");
    if (!g_rec) { LOG_E("replay: cannot open %s for writing", path); return false; }
    fwrite(REPLAY_MAGIC, 1, 4, g_rec);
    w_u32(g_rec, REPLAY_VERSION);
    w_u32(g_rec, seed);
    w_u8 (g_rec, mode);
    uint8_t mapl = (uint8_t)strnlen(mapname, 255);
    w_u8(g_rec, mapl);
    fwrite(mapname, 1, mapl, g_rec);
    fflush(g_rec);
    LOG_I("replay: recording to %s (seed=%u mode=%u map=%s)", path, seed, mode, mapname);
    return true;
}

void replay_record_cmd(uint32_t tick, const OasCmd* cmd) {
    if (!g_rec || !cmd) return;
    w_u32(g_rec, tick);
    w_f32(g_rec, cmd->forward);
    w_f32(g_rec, cmd->strafe);
    w_f32(g_rec, cmd->yaw);
    w_f32(g_rec, cmd->pitch);
    w_u16(g_rec, cmd->buttons);
    w_u8 (g_rec, cmd->weapon_select);
}

void replay_record_end(void) {
    if (g_rec) { fflush(g_rec); fclose(g_rec); g_rec = NULL; LOG_I("replay: recording ended"); }
}

bool replay_is_recording(void) { return g_rec != NULL; }

bool replay_play_begin(const char* path,
                        uint32_t* out_seed,
                        uint8_t*  out_mode,
                        char*     out_mapname, int mapname_cap) {
    if (g_play) fclose(g_play);
    g_play = fopen(path, "rb");
    if (!g_play) { LOG_E("replay: cannot open %s for reading", path); return false; }
    char magic[4];
    if (fread(magic, 1, 4, g_play) != 4 || memcmp(magic, REPLAY_MAGIC, 4) != 0) {
        LOG_E("replay: bad magic in %s", path);
        fclose(g_play); g_play = NULL; return false;
    }
    uint32_t ver = r_u32(g_play);
    if (ver != REPLAY_VERSION) {
        LOG_E("replay: version mismatch (got %u, expected %u)", ver, REPLAY_VERSION);
        fclose(g_play); g_play = NULL; return false;
    }
    uint32_t seed = r_u32(g_play);
    uint8_t mode = r_u8(g_play);
    uint8_t mapl = r_u8(g_play);
    char buf[256];
    if (mapl > 0) fread(buf, 1, mapl, g_play);
    buf[mapl] = '\0';
    if (out_seed)    *out_seed = seed;
    if (out_mode)    *out_mode = mode;
    if (out_mapname && mapname_cap > 0) {
        int n = mapl < mapname_cap - 1 ? mapl : mapname_cap - 1;
        memcpy(out_mapname, buf, n);
        out_mapname[n] = '\0';
    }
    LOG_I("replay: playing %s (seed=%u mode=%u map=%s)", path, seed, mode, buf);
    return true;
}

bool replay_play_next(uint32_t* out_tick, OasCmd* out_cmd) {
    if (!g_play || !out_cmd) return false;
    uint8_t peek;
    if (fread(&peek, 1, 1, g_play) != 1) return false;
    ungetc(peek, g_play);
    uint32_t tick = r_u32(g_play);
    if (feof(g_play)) return false;
    memset(out_cmd, 0, sizeof(*out_cmd));
    out_cmd->tick    = tick;
    out_cmd->forward = r_f32(g_play);
    out_cmd->strafe  = r_f32(g_play);
    out_cmd->yaw     = r_f32(g_play);
    out_cmd->pitch   = r_f32(g_play);
    out_cmd->buttons = r_u16(g_play);
    out_cmd->weapon_select = r_u8(g_play);
    if (out_tick) *out_tick = tick;
    return !feof(g_play) ? true : (out_cmd->tick != 0 || out_cmd->buttons != 0);
}

void replay_play_end(void) {
    if (g_play) { fclose(g_play); g_play = NULL; LOG_I("replay: playback ended"); }
}

bool replay_is_playing(void) { return g_play != NULL; }
