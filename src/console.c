#include "console.h"
#include "log.h"
#include "game.h"
#include "replay.h"
#include "script.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>

#define CON_INPUT_MAX  128
#define CON_HIST_LINES 12
#define CON_HIST_LEN   128

static bool  g_open = false;
static char  g_input[CON_INPUT_MAX];
static int   g_input_len = 0;
static char  g_hist[CON_HIST_LINES][CON_HIST_LEN];
static int   g_hist_next = 0;
static int   g_hist_count = 0;

/* Recent command history (up-arrow recall) */
static char  g_cmd_hist[16][CON_INPUT_MAX];
static int   g_cmd_hist_next = 0;
static int   g_cmd_hist_count = 0;
static int   g_cmd_hist_browse = -1;

static void push_output(const char* s) {
    strncpy(g_hist[g_hist_next], s, CON_HIST_LEN - 1);
    g_hist[g_hist_next][CON_HIST_LEN - 1] = '\0';
    g_hist_next = (g_hist_next + 1) % CON_HIST_LINES;
    if (g_hist_count < CON_HIST_LINES) g_hist_count++;
}

static void con_printf(const char* fmt, ...) {
    char buf[CON_HIST_LEN];
    va_list ap; va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    push_output(buf);
    LOG_D("console: %s", buf);
}

void console_init(void) {
    memset(g_hist, 0, sizeof(g_hist));
    g_hist_next = g_hist_count = 0;
    g_input[0] = '\0';
    g_input_len = 0;
    g_open = false;
    g_cmd_hist_next = g_cmd_hist_count = 0;
    g_cmd_hist_browse = -1;
    push_output("OAS console. Type 'help' for commands.");
}

void console_shutdown(void) { g_open = false; }
bool console_is_open(void) { return g_open; }

/* ---- Command implementations ---- */

static OasEntity* get_local_ent(Game* g) {
    if (g->local_player_slot < 0) return NULL;
    return game_player_entity(g, g->local_player_slot);
}

static void cmd_help(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    con_printf("commands:");
    con_printf("  help");
    con_printf("  give <pistol|shells|rockets|rails|health|armor> <n>");
    con_printf("  god / noclip (toggle)");
    con_printf("  tp <x> <y> <z>     — teleport");
    con_printf("  tp_flag <1|2>      — teleport to team flag");
    con_printf("  set fraglimit|timelimit <n>");
    con_printf("  kill               — suicide");
    con_printf("  dump               — log all entities");
    con_printf("  clear              — clear console history");
    con_printf("  loglevel <file|stderr> <debug|info|warn|error>");
    con_printf("  screenshot         — save framebuffer to PNG");
    con_printf("  record <path>      — start recording to file");
    con_printf("  stop_record        — stop recording");
    con_printf("  play <path>        — play back a replay");
    con_printf("  script load <path> — load a Lua script");
    con_printf("  script reload      — reload scripts/init.lua");
    con_printf("  quit");
}

static void cmd_give(Game* g, int argc, char** argv) {
    OasEntity* e = get_local_ent(g);
    if (!e) { con_printf("no local player"); return; }
    if (argc < 3) { con_printf("usage: give <type> <n>"); return; }
    int n = atoi(argv[2]);
    const char* what = argv[1];
    if      (strcmp(what, "pistol")  == 0) e->ammo[0] += n;
    else if (strcmp(what, "shells")  == 0) e->ammo[1] += n;
    else if (strcmp(what, "rockets") == 0) e->ammo[2] += n;
    else if (strcmp(what, "rails")   == 0) e->ammo[3] += n;
    else if (strcmp(what, "health")  == 0) {
        e->health = (int16_t)(e->health + n);
        if (e->health > 200) e->health = 200;
    }
    else if (strcmp(what, "armor")   == 0) {
        e->armor = (int16_t)(e->armor + n);
        if (e->armor > 200) e->armor = 200;
    }
    else { con_printf("unknown: %s", what); return; }
    con_printf("gave %d %s", n, what);
}

static bool g_god = false;
static bool g_noclip = false;
bool console_god_mode(void)    { return g_god; }
bool console_noclip_mode(void) { return g_noclip; }

static void cmd_god(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    g_god = !g_god;
    con_printf("god: %s", g_god ? "ON" : "OFF");
}
static void cmd_noclip(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    g_noclip = !g_noclip;
    con_printf("noclip: %s", g_noclip ? "ON" : "OFF");
}

static void cmd_tp(Game* g, int argc, char** argv) {
    OasEntity* e = get_local_ent(g);
    if (!e) { con_printf("no local player"); return; }
    if (argc < 4) { con_printf("usage: tp <x> <y> <z>"); return; }
    e->pos.x = (float)atof(argv[1]);
    e->pos.y = (float)atof(argv[2]);
    e->pos.z = (float)atof(argv[3]);
    e->vel = (Vector3){0, 0, 0};
    con_printf("tp -> %.2f %.2f %.2f", e->pos.x, e->pos.y, e->pos.z);
}

static void cmd_tp_flag(Game* g, int argc, char** argv) {
    OasEntity* e = get_local_ent(g);
    if (!e) { con_printf("no local player"); return; }
    if (argc < 2) { con_printf("usage: tp_flag <1|2>"); return; }
    int t = atoi(argv[1]);
    if (t < 1 || t > 2) { con_printf("team must be 1 or 2"); return; }
    if (g->flag_ent_slot[t] < 0) { con_printf("no flag for team %d", t); return; }
    e->pos = g->ents[g->flag_ent_slot[t]].pos;
    e->vel = (Vector3){0, 0, 0};
    con_printf("tp -> flag %d at %.2f %.2f %.2f", t, e->pos.x, e->pos.y, e->pos.z);
}

static void cmd_set(Game* g, int argc, char** argv) {
    if (argc < 3) { con_printf("usage: set <var> <n>"); return; }
    int v = atoi(argv[2]);
    if      (strcmp(argv[1], "fraglimit") == 0) { g->frag_limit = v; con_printf("frag_limit=%d", v); }
    else if (strcmp(argv[1], "timelimit") == 0) { g->time_limit = (float)v; con_printf("time_limit=%d", v); }
    else con_printf("unknown var: %s", argv[1]);
}

static void cmd_kill(Game* g, int argc, char** argv) {
    (void)argc; (void)argv;
    OasEntity* e = get_local_ent(g);
    if (!e) { con_printf("no local player"); return; }
    e->health = 0;
    e->flags |= EF_DEAD;
    e->respawn_timer = 1.5f;
    g->deaths[g->local_player_slot]++;
    con_printf("suicide.");
}

static void cmd_dump(Game* g, int argc, char** argv) {
    (void)argc; (void)argv;
    LOG_D("===== Entity dump: %d total =====", g->ent_count);
    for (int i = 0; i < g->ent_count; i++) {
        const OasEntity* e = &g->ents[i];
        if (!e->active) continue;
        LOG_D("  [%d] type=%d owner=%u team=%u pos=%.1f,%.1f,%.1f hp=%d flags=%04X",
              i, e->type, e->owner, e->team,
              e->pos.x, e->pos.y, e->pos.z, e->health, e->flags);
    }
    con_printf("dumped %d ents to log", g->ent_count);
}

static void cmd_clear(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    g_hist_count = 0;
    g_hist_next = 0;
}

static void cmd_loglevel(Game* g, int argc, char** argv) {
    (void)g;
    if (argc < 3) { con_printf("usage: loglevel <file|stderr> <debug|info|warn|error>"); return; }
    LogLevel l = LL_INFO;
    if      (strcmp(argv[2], "debug") == 0) l = LL_DEBUG;
    else if (strcmp(argv[2], "info")  == 0) l = LL_INFO;
    else if (strcmp(argv[2], "warn")  == 0) l = LL_WARN;
    else if (strcmp(argv[2], "error") == 0) l = LL_ERROR;
    else { con_printf("unknown level %s", argv[2]); return; }
    if (strcmp(argv[1], "file") == 0)   log_set_file_level(l);
    else if (strcmp(argv[1], "stderr") == 0) log_set_stderr_level(l);
    else { con_printf("unknown sink %s", argv[1]); return; }
    con_printf("%s log level -> %s", argv[1], argv[2]);
}

static void cmd_screenshot(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    log_screenshot_request("manual");
    con_printf("screenshot queued -> logs/");
}

static void cmd_autoscreenshot(Game* g, int argc, char** argv) {
    (void)g;
    if (argc < 2) {
        con_printf("autoscreenshot %s", log_get_auto_screenshot() ? "on" : "off");
        return;
    }
    if (strcmp(argv[1], "on") == 0) {
        log_set_auto_screenshot(true);
        con_printf("autoscreenshot on — events will save to logs/");
    } else if (strcmp(argv[1], "off") == 0) {
        log_set_auto_screenshot(false);
        con_printf("autoscreenshot off");
    } else {
        con_printf("usage: autoscreenshot <on|off>");
    }
}

static void cmd_log(Game* g, int argc, char** argv) {
    (void)g;
    if (argc < 2) {
        con_printf("usage: log <on|off>");
        return;
    }
    if (strcmp(argv[1], "on") == 0) {
        log_open_file("logs/oas.log");
        con_printf("file logging on -> logs/oas.log");
    } else if (strcmp(argv[1], "off") == 0) {
        log_close_file();
        con_printf("file logging off");
    } else {
        con_printf("usage: log <on|off>");
    }
}

static void cmd_script(Game* g, int argc, char** argv) {
    if (argc < 2) {
        con_printf("usage: script load <path>");
        con_printf("       script reload");
        return;
    }
    if (strcmp(argv[1], "load") == 0) {
        if (argc < 3) { con_printf("usage: script load <path>"); return; }
        script_set_game(g);
        if (script_load(argv[2]))
            con_printf("script loaded: %s", argv[2]);
        else
            con_printf("script: failed to load %s", argv[2]);
    } else if (strcmp(argv[1], "reload") == 0) {
        script_set_game(g);
        if (script_load("scripts/init.lua"))
            con_printf("scripts/init.lua reloaded");
        else
            con_printf("script: reload failed");
    } else {
        con_printf("script: unknown subcommand '%s'", argv[1]);
    }
}

static void cmd_quit(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    /* raylib's WindowShouldClose returns true on Esc or X — we have to force
     * a close by manipulating the window hint. Simplest route: just exit. */
    LOG_I("quit from console");
    log_shutdown();
    exit(0);
}

static void cmd_record(Game* g, int argc, char** argv) {
    if (argc < 2) { con_printf("usage: record <path>"); return; }
    if (replay_is_recording()) { con_printf("already recording"); return; }
    uint32_t seed = (uint32_t)time(NULL) ^ g->tick;
    if (replay_record_begin(argv[1], seed, (uint8_t)g->mode, g->map_name))
        con_printf("recording: %s", argv[1]);
    else
        con_printf("record: failed to open %s", argv[1]);
}

static void cmd_stop_record(Game* g, int argc, char** argv) {
    (void)g; (void)argc; (void)argv;
    if (!replay_is_recording()) { con_printf("not recording"); return; }
    replay_record_end();
    con_printf("recording stopped");
}

static void cmd_play(Game* g, int argc, char** argv) {
    if (argc < 2) { con_printf("usage: play <path>"); return; }
    uint32_t seed; uint8_t mode; char mapname[64];
    if (!replay_play_begin(argv[1], &seed, &mode, mapname, sizeof(mapname))) {
        con_printf("play: failed to open %s", argv[1]);
        return;
    }
    SetRandomSeed(seed);
    game_load_map(g, mapname);
    con_printf("playing: %s (map=%s)", argv[1], mapname);
}

/* Command table */
typedef struct {
    const char* name;
    void (*fn)(Game* g, int argc, char** argv);
    const char* help;
} ConCmd;

static const ConCmd g_cmds[] = {
    { "help",       cmd_help,       "list commands" },
    { "give",       cmd_give,       "give ammo/health" },
    { "god",        cmd_god,        "toggle invulnerability" },
    { "noclip",     cmd_noclip,     "toggle walk-through-walls" },
    { "tp",         cmd_tp,         "teleport x y z" },
    { "tp_flag",    cmd_tp_flag,    "teleport to flag" },
    { "set",        cmd_set,        "set game variable" },
    { "kill",       cmd_kill,       "suicide" },
    { "dump",       cmd_dump,       "dump entity list to log" },
    { "clear",      cmd_clear,      "clear console history" },
    { "loglevel",       cmd_loglevel,       "loglevel <file|stderr> <level>" },
    { "log",            cmd_log,            "log <on|off> — file logging" },
    { "screenshot",     cmd_screenshot,     "save framebuffer to logs/" },
    { "autoscreenshot", cmd_autoscreenshot, "autoscreenshot <on|off>" },
    { "record",       cmd_record,       "record <path>" },
    { "stop_record",  cmd_stop_record,  "stop recording" },
    { "play",         cmd_play,         "play <path>" },
    { "script",       cmd_script,       "script load|reload" },
    { "quit",         cmd_quit,         "exit game" },
    { NULL, NULL, NULL }
};

void console_exec(Game* g, const char* line) {
    if (!line || !*line) return;
    con_printf("> %s", line);
    /* Add to command history */
    strncpy(g_cmd_hist[g_cmd_hist_next], line, CON_INPUT_MAX - 1);
    g_cmd_hist[g_cmd_hist_next][CON_INPUT_MAX - 1] = '\0';
    g_cmd_hist_next = (g_cmd_hist_next + 1) % 16;
    if (g_cmd_hist_count < 16) g_cmd_hist_count++;
    g_cmd_hist_browse = -1;

    /* Tokenise — naive split on whitespace */
    char buf[CON_INPUT_MAX];
    strncpy(buf, line, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    char* argv[16]; int argc = 0;
    char* p = buf;
    while (*p && argc < 16) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
        if (*p) *p++ = '\0';
    }
    if (argc == 0) return;

    for (const ConCmd* c = g_cmds; c->name; c++) {
        if (strcmp(argv[0], c->name) == 0) {
            c->fn(g, argc, argv);
            return;
        }
    }
    con_printf("unknown command: %s (try 'help')", argv[0]);
}

void console_poll(Game* g) {
    /* Toggle on tilde ~ (KEY_GRAVE in raylib). Must be pressed on a frame
     * the console is not busy consuming chars to avoid eating it. */
    if (IsKeyPressed(KEY_GRAVE)) {
        g_open = !g_open;
        g_input[0] = '\0';
        g_input_len = 0;
        g_cmd_hist_browse = -1;
        LOG_D("console %s", g_open ? "open" : "closed");
        /* Consume any char that was generated by the ` key on this frame */
        while (GetCharPressed()) {}
        return;
    }
    if (!g_open) return;

    /* Capture printable chars */
    int ch;
    while ((ch = GetCharPressed()) != 0) {
        if (ch == '`' || ch == '~') continue;   /* the toggle key */
        if (ch >= 32 && ch <= 126 && g_input_len < CON_INPUT_MAX - 1) {
            g_input[g_input_len++] = (char)ch;
            g_input[g_input_len] = '\0';
        }
    }
    if (IsKeyPressed(KEY_BACKSPACE) && g_input_len > 0) {
        g_input[--g_input_len] = '\0';
    }
    if (IsKeyPressed(KEY_ENTER)) {
        if (g_input_len > 0) console_exec(g, g_input);
        g_input[0] = '\0';
        g_input_len = 0;
    }
    if (IsKeyPressed(KEY_ESCAPE)) {
        g_open = false;
    }
    /* Up/Down arrow to scroll command history */
    if (IsKeyPressed(KEY_UP) && g_cmd_hist_count > 0) {
        if (g_cmd_hist_browse < g_cmd_hist_count - 1) g_cmd_hist_browse++;
        int idx = (g_cmd_hist_next - 1 - g_cmd_hist_browse + 16) % 16;
        strncpy(g_input, g_cmd_hist[idx], CON_INPUT_MAX - 1);
        g_input_len = (int)strlen(g_input);
    }
    if (IsKeyPressed(KEY_DOWN) && g_cmd_hist_browse >= 0) {
        g_cmd_hist_browse--;
        if (g_cmd_hist_browse < 0) {
            g_input[0] = '\0'; g_input_len = 0;
        } else {
            int idx = (g_cmd_hist_next - 1 - g_cmd_hist_browse + 16) % 16;
            strncpy(g_input, g_cmd_hist[idx], CON_INPUT_MAX - 1);
            g_input_len = (int)strlen(g_input);
        }
    }
}

void console_render(void) {
    if (!g_open) return;
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    int h = 260;
    /* Panel */
    DrawRectangle(0, 0, sw, h, (Color){10, 10, 15, 230});
    DrawRectangle(0, h - 2, sw, 2, (Color){80, 255, 120, 255});

    /* History — oldest at top */
    int y = 10;
    int start = g_hist_count < CON_HIST_LINES ? 0
                : (g_hist_next);  /* oldest when full */
    int shown = g_hist_count;
    for (int i = 0; i < shown; i++) {
        int idx = (start + i) % CON_HIST_LINES;
        DrawText(g_hist[idx], 10, y, 14, (Color){200, 230, 200, 255});
        y += 16;
    }

    /* Input line at bottom of panel */
    int iy = h - 30;
    DrawRectangle(0, iy - 2, sw, 24, (Color){20, 25, 30, 240});
    DrawText("]", 8, iy + 2, 18, (Color){80, 255, 120, 255});
    DrawText(g_input, 24, iy + 2, 18, WHITE);
    /* Blinking cursor */
    if (((int)(GetTime() * 2.0f)) & 1) {
        int tw = MeasureText(g_input, 18);
        DrawRectangle(24 + tw + 2, iy + 3, 2, 18, (Color){80, 255, 120, 255});
    }
}

/* Public cheat-state accessors for other modules */
extern bool console_god_mode(void);
extern bool console_noclip_mode(void);
