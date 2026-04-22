#define _POSIX_C_SOURCE 200112L

#include "common.h"
#include "game.h"
#include "render.h"
#include "net.h"
#include "menu.h"
#include "bot.h"
#include "settings.h"
#include "sound.h"
#include "log.h"
#include "console.h"
#include "replay.h"
#include "script.h"
#include "editor.h"

#include <time.h>

#ifdef _WIN32
/* Don't include windows.h — it collides with raylib (DrawText, CloseWindow).
 * We only need Sleep(), which we forward-declare here. */
__declspec(dllimport) void __stdcall Sleep(unsigned long dwMilliseconds);
#endif

typedef struct {
    bool dedicated;
    bool connect;
    char connect_addr[128];
    char start_map[64];
    int  port;
    int  bots;
    OasGamemode mode;
    bool has_map;
    char replay_path[256];
    bool has_replay;
} LaunchOpts;

typedef enum {
    STATE_MENU,
    STATE_INGAME,
    STATE_PAUSED,
    STATE_END,    /* match over: show final scoreboard, wait for input or auto-restart */
    STATE_EDITOR  /* in-game level editor */
} AppState;

static LaunchOpts parse_args(int argc, char** argv) {
    LaunchOpts o = {0};
    o.mode = OAS_MODE_ARENA;
    o.port = OAS_DEFAULT_PORT;
    o.bots = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "-dedicated") == 0) o.dedicated = true;
        else if (strcmp(argv[i], "+connect") == 0 && i + 1 < argc) {
            o.connect = true;
            strncpy(o.connect_addr, argv[++i], sizeof(o.connect_addr) - 1);
        }
        else if (strcmp(argv[i], "+map") == 0 && i + 1 < argc) {
            strncpy(o.start_map, argv[++i], sizeof(o.start_map) - 1);
            o.has_map = true;
        }
        else if (strcmp(argv[i], "+bots") == 0 && i + 1 < argc) {
            o.bots = atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "+port") == 0 && i + 1 < argc) {
            o.port = atoi(argv[++i]);
        }
        else if (strcmp(argv[i], "+mode") == 0 && i + 1 < argc) {
            const char* m = argv[++i];
            if      (strcmp(m, "arena")    == 0) o.mode = OAS_MODE_ARENA;
            else if (strcmp(m, "sandbox")  == 0) o.mode = OAS_MODE_SANDBOX;
        }
        else if (strcmp(argv[i], "+replay") == 0 && i + 1 < argc) {
            strncpy(o.replay_path, argv[++i], sizeof(o.replay_path) - 1);
            o.has_replay = true;
        }
        else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            printf("OpenArena Sandbox v%s\n", OAS_VERSION);
            printf("Usage: oas [options]\n");
            printf("  -dedicated              Run as a dedicated server (no window)\n");
            printf("  +connect <ip>           Connect to a server\n");
            printf("  +map <name>             Start directly on a map\n");
            printf("  +bots <n>               Add N bots (local/host only)\n");
            printf("  +port <n>               Use port N (default %d)\n", OAS_DEFAULT_PORT);
            printf("  +mode <arena|tactical|sandbox>\n");
            printf("  +replay <file>          Play back a .oasrep replay file\n");
            printf("\nExamples:\n");
            printf("  oas                                    # Launch menu\n");
            printf("  oas +map dm_tower +bots 3              # Jump straight into a match\n");
            printf("  oas +connect 192.168.1.10              # Join a server\n");
            printf("  oas -dedicated +map dm_tower           # Host a dedicated server\n");
            exit(0);
        }
    }
    return o;
}

/* Helper: fully reset game state (tearing down server/client if needed) */
static void reset_to_menu(Game* g) {
    if (g->is_host) net_server_stop(g);
    net_client_disconnect(g);
    game_shutdown(g);
    game_init(g, OAS_MODE_ARENA);
    menu_go_to(MENU_MAIN);
}

/* Cursor state tracker — only flip raylib's cursor lock when the desired
 * state actually changes. Calling EnableCursor/DisableCursor every frame
 * (especially EnableCursor, which increments Windows' ShowCursor counter)
 * leaves the cursor visibly stuck even when we ask it to be hidden. */
static int g_cursor_state = -1;   /* -1 = unknown, 0 = hidden+locked, 1 = visible */
static void set_cursor_mode(int visible) {
    if (g_cursor_state == visible) return;
    g_cursor_state = visible;
    if (visible) EnableCursor();
    else         DisableCursor();
}

int main(int argc, char** argv) {
    LaunchOpts opts = parse_args(argc, argv);
    settings_load();   /* populate g_settings from oas.cfg (or defaults) */
    log_init("logs/oas.log");
    LOG_I("OAS v%s starting (argc=%d)", OAS_VERSION, argc);
    console_init();

    /* ===== Dedicated server path ===== */
    if (opts.dedicated) {
        printf("OAS dedicated server v%s\n", OAS_VERSION);
        printf("  map:  %s\n", opts.has_map ? opts.start_map : "dm_tower");
        printf("  mode: %d\n", opts.mode);
        printf("  port: %d\n", opts.port);

        Game g; game_init(&g, opts.mode);
        game_load_map(&g, opts.has_map ? opts.start_map : "dm_highrise");
        for (int i = 0; i < opts.bots; i++) game_add_bot(&g);

        if (!net_server_start(&g, (uint16_t)opts.port)) {
            fprintf(stderr, "failed to start server\n");
            return 1;
        }

        double last = 0.0;
        double acc  = 0.0;
        /* Simple tick-accurate loop without raylib window */
        /* We still use raylib's GetTime() which works without a window on most platforms,
         * but for safety on headless systems, we fall back to a manual time source. */
#ifdef _WIN32
        (void)last;
#endif
        last = (double)clock() / CLOCKS_PER_SEC;
        while (!g.shutdown) {
            double now = (double)clock() / CLOCKS_PER_SEC;
            double dt = now - last;
            last = now;
            if (dt > 0.25) dt = 0.25;
            acc += dt;
            while (acc >= OAS_TICK_DT) {
                net_server_poll(&g);
                game_tick(&g);
                net_server_broadcast(&g);
                acc -= OAS_TICK_DT;
            }
            /* Tiny sleep to avoid burning CPU */
#ifdef _WIN32
            Sleep(1);
#else
            struct timespec ts;
            ts.tv_sec = 0;
            ts.tv_nsec = 1 * 1000 * 1000;
            nanosleep(&ts, NULL);
#endif
        }
        net_server_stop(&g);
        game_shutdown(&g);
        return 0;
    }

    /* ===== Client / windowed path ===== */
    SetTraceLogLevel(LOG_WARNING);  /* quieter raylib */
    InitWindow(1280, 720, "OpenArena Sandbox");
    SetExitKey(0);  /* we handle ESC ourselves */
    SetTargetFPS(250);
    InitAudioDevice();

    render_init();
    snd_init();
    snd_music_start();
    menu_init();
    script_init();
    script_load("scripts/init.lua");   /* optional — no error if missing */

    Game g; game_init(&g, opts.mode);
    EditorState ed_state; editor_init(&ed_state);

    AppState state = STATE_MENU;

    /* Handle direct-launch args: bypass the menu if user gave us +map or +connect */
    if (opts.has_replay) {
        uint32_t rseed; uint8_t rmode; char rmap[64];
        if (replay_play_begin(opts.replay_path, &rseed, &rmode, rmap, sizeof(rmap))) {
            game_shutdown(&g);
            game_init(&g, (OasGamemode)rmode);
            game_load_map(&g, rmap);
            if (!net_server_start(&g, (uint16_t)opts.port)) goto launch_menu;
            if (!net_client_connect(&g, "127.0.0.1", (uint16_t)opts.port)) goto launch_menu;
            SetRandomSeed(rseed);
            set_cursor_mode(0);
            state = STATE_INGAME;
        } else {
            LOG_E("+replay: failed to open %s", opts.replay_path);
        }
    } else if (opts.has_map) {
        game_load_map(&g, opts.start_map);
        for (int i = 0; i < opts.bots; i++) game_add_bot(&g);
        if (!net_server_start(&g, (uint16_t)opts.port)) goto launch_menu;
        if (!net_client_connect(&g, "127.0.0.1", (uint16_t)opts.port)) goto launch_menu;
        set_cursor_mode(0);
        state = STATE_INGAME;
    } else if (opts.connect) {
        if (!net_client_connect(&g, opts.connect_addr, (uint16_t)opts.port)) goto launch_menu;
        set_cursor_mode(0);
        state = STATE_INGAME;
    }
    launch_menu:;

    double last = GetTime();
    double acc  = 0.0;

    while (!WindowShouldClose() && !g.shutdown) {
        double now = GetTime();
        double frame_dt = now - last;
        last = now;
        if (frame_dt > 0.25) frame_dt = 0.25;
        acc += frame_dt;

        /* Poll per-frame input once per frame (outside the tick loop).
         * IsKeyPressed / GetMouseWheelMove are frame-scoped; if we only
         * checked them inside the tick loop, keypresses on frames between
         * ticks would be silently dropped. game_poll_input buffers them. */
        if (state == STATE_INGAME) {
            /* Console: poll every frame. ~ opens/closes. While open, all
             * game input is suppressed. */
            console_poll(&g);

            /* Chat input handling — must run every frame so IsKeyPressed
             * is caught reliably even between ticks. When chat is open,
             * suppress game_poll_input so typing WASD doesn't move you. */
            if (console_is_open()) {
                /* Console swallows all input this frame */
            } else if (g.chat_open) {
                /* Capture printable chars */
                int ch;
                while ((ch = GetCharPressed()) != 0) {
                    if (ch >= 32 && ch <= 126 &&
                        g.chat_input_len < (int)sizeof(g.chat_input) - 1) {
                        g.chat_input[g.chat_input_len++] = (char)ch;
                        g.chat_input[g.chat_input_len] = '\0';
                    }
                }
                /* Backspace */
                if (IsKeyPressed(KEY_BACKSPACE) && g.chat_input_len > 0) {
                    g.chat_input[--g.chat_input_len] = '\0';
                }
                /* Enter: send via server (which echoes back to all clients).
                 * In singleplayer listen-server, we're connected to localhost
                 * so the round-trip works the same way. If we have no
                 * connection at all, fall back to local echo. */
                if (IsKeyPressed(KEY_ENTER)) {
                    if (g.chat_input_len > 0) {
                        if (net_client_connected()) {
                            net_client_send_chat(&g, g.chat_team_only, g.chat_input);
                        } else {
                            const char* name = (g.local_player_slot >= 0)
                                ? g.player_names[g.local_player_slot]
                                : "Player";
                            uint8_t team = (g.local_player_slot >= 0)
                                ? g.player_teams[g.local_player_slot]
                                : 0;
                            game_chat_push(&g, name, team, g.chat_input);
                        }
                    }
                    g.chat_input[0] = '\0';
                    g.chat_input_len = 0;
                    g.chat_open = false;
                    g.chat_team_only = false;
                    set_cursor_mode(0);
                }
                /* Escape cancels without sending */
                if (IsKeyPressed(KEY_ESCAPE)) {
                    g.chat_input[0] = '\0';
                    g.chat_input_len = 0;
                    g.chat_open = false;
                    g.chat_team_only = false;
                    set_cursor_mode(0);
                }
            } else {
                /* Normal input polling — and open chat if T/Y pressed */
                if (IsKeyPressed(KEY_T)) {
                    g.chat_open = true;
                    g.chat_team_only = false;
                }
                if (IsKeyPressed(KEY_Y)) {
                    g.chat_open = true;
                    g.chat_team_only = true;
                }
                if (!g.chat_open && !replay_is_playing()) {
                    game_poll_input(&g);
                }
            }
        }

        /* ---- Fixed-tick simulation ---- */
        while (acc >= OAS_TICK_DT) {
            if (state == STATE_INGAME) {
                if (g.is_host) {
                    net_server_poll(&g);
                    game_tick(&g);
                    net_server_broadcast(&g);
                }
                net_client_poll(&g);
                if (replay_is_playing()) {
                    uint32_t rtick;
                    if (!replay_play_next(&rtick, &g.local_cmd)) {
                        replay_play_end();
                        LOG_I("replay: playback complete at tick %u", g.tick);
                    }
                } else {
                    game_build_local_cmd(&g);
                    if (replay_is_recording())
                        replay_record_cmd(g.tick, &g.local_cmd);
                }
                net_client_send_cmd(&g);
                game_predict_local(&g);
            } else if (state == STATE_PAUSED) {
                /* Paused: still pump the network so we don't time out */
                if (g.is_host) net_server_poll(&g);
                net_client_poll(&g);
            } else if (state == STATE_END) {
                /* End screen: keep ticking so match_end_timer advances */
                if (g.is_host) {
                    net_server_poll(&g);
                    game_tick(&g);
                    net_server_broadcast(&g);
                }
                net_client_poll(&g);
            }
            acc -= OAS_TICK_DT;
        }

        float alpha = (float)(acc / OAS_TICK_DT);

        /* ---- Render ---- */
        BeginDrawing();
        ClearBackground((Color){22, 20, 18, 255});

        if (state == STATE_MENU) {
            set_cursor_mode(1);
            MenuResult mr = menu_update_and_draw(&g);
            if (mr.action == MENU_ACTION_QUIT) {
                g.shutdown = true;
            } else if (mr.action == MENU_ACTION_START_LOCAL) {
                /* Host a listen server locally + add bots + connect self */
                game_shutdown(&g);
                game_init(&g, mr.mode);
                if (mr.frag_limit > 0) g.frag_limit = mr.frag_limit;
                bot_set_difficulty(mr.bot_difficulty);
                game_load_map(&g, mr.map);
                for (int i = 0; i < mr.bots; i++) game_add_bot(&g);
                if (!net_server_start(&g, OAS_DEFAULT_PORT)) {
                    fprintf(stderr, "[main] local server start failed\n");
                } else if (!net_client_connect(&g, "127.0.0.1", OAS_DEFAULT_PORT)) {
                    fprintf(stderr, "[main] local client connect failed\n");
                } else {
                    script_set_game(&g);
                    if (mr.script[0]) script_load(mr.script);
                    script_on_match_start(&g);
                    set_cursor_mode(0);
                    state = STATE_INGAME;
                }
            } else if (mr.action == MENU_ACTION_HOST_SERVER) {
                game_shutdown(&g);
                game_init(&g, mr.mode);
                if (mr.frag_limit > 0) g.frag_limit = mr.frag_limit;
                bot_set_difficulty(mr.bot_difficulty);
                game_load_map(&g, mr.map);
                for (int i = 0; i < mr.bots; i++) game_add_bot(&g);
                if (!net_server_start(&g, (uint16_t)mr.port)) {
                    fprintf(stderr, "[main] server start failed\n");
                } else if (!net_client_connect(&g, "127.0.0.1", (uint16_t)mr.port)) {
                    fprintf(stderr, "[main] local client connect failed\n");
                } else {
                    script_set_game(&g);
                    script_on_match_start(&g);
                    set_cursor_mode(0);
                    state = STATE_INGAME;
                }
            } else if (mr.action == MENU_ACTION_JOIN_SERVER) {
                game_shutdown(&g);
                game_init(&g, OAS_MODE_ARENA);
                if (!net_client_connect(&g, mr.host, (uint16_t)mr.port)) {
                    fprintf(stderr, "[main] client connect failed\n");
                } else {
                    set_cursor_mode(0);
                    state = STATE_INGAME;
                }
            } else if (mr.action == MENU_ACTION_OPEN_EDITOR) {
                editor_open(&ed_state);
                set_cursor_mode(1);
                state = STATE_EDITOR;
            } else if (mr.action == MENU_ACTION_OPEN_SETTINGS) {
                /* Sentinel: settings Back was pressed, and we originally came
                 * from the pause menu. Return to gameplay in paused state so
                 * the user gets back to the pause menu. */
                state = STATE_PAUSED;
                g.paused = true;
                /* cursor stays visible — pause menu needs it */
            }
        } else if (state == STATE_INGAME) {
            render_world(&g, alpha);
            render_hud(&g);
            /* Scoreboard overlay while TAB held */
            if (!g.chat_open && IsKeyDown(KEY_TAB)) {
                render_scoreboard(&g);
            }
            /* F3 toggles the debug overlay */
            static bool g_dbg_overlay = false;
            static Vector2 g_last_md = {0};
            if (IsKeyPressed(KEY_F3)) {
                g_dbg_overlay = !g_dbg_overlay;
                LOG_I("debug overlay %s", g_dbg_overlay ? "ON" : "OFF");
            }
            if (g_dbg_overlay) {
                g_last_md = GetMouseDelta();
                render_debug_overlay(&g, g_last_md.x, g_last_md.y);
            }
            /* Console panel draws on top of everything */
            console_render();

            /* Connecting overlay if we haven't gotten our welcome yet */
            if (g.local_player_slot < 0) {
                int sw = GetScreenWidth(), sh = GetScreenHeight();
                DrawRectangle(0, 0, sw, sh, (Color){0, 0, 0, 180});
                const char* msg = "Connecting to server...";
                DrawText(msg, sw/2 - MeasureText(msg, 28)/2, sh/2 - 14, 28, WHITE);
            }

            /* Transition to end screen once match finishes */
            if (g.match_ended) {
                state = STATE_END;
                set_cursor_mode(1);
            } else {
                set_cursor_mode(0);
                if (IsKeyPressed(KEY_ESCAPE)) {
                    state = STATE_PAUSED;
                    g.paused = true;
                    set_cursor_mode(1);
                }
            }
        } else if (state == STATE_PAUSED) {
            /* Draw the world dim in the background */
            render_world(&g, alpha);
            render_hud(&g);
            MenuAction pa = pause_menu_update(&g);
            if (pa == MENU_ACTION_NONE) {
                /* Resume */
                state = STATE_INGAME;
                g.paused = false;
                set_cursor_mode(0);
            } else if (pa == MENU_ACTION_OPEN_SETTINGS) {
                /* Jump to the settings screen, but remember to come back here */
                g_settings_came_from_pause = true;
                menu_go_to(MENU_SETTINGS);
                state = STATE_MENU;
                /* cursor stays visible — set_cursor_mode(1) is called in MENU branch */
            } else if (pa == MENU_ACTION_RETURN_TO_MENU) {
                reset_to_menu(&g);
                state = STATE_MENU;
            } else if (pa == MENU_ACTION_QUIT) {
                g.shutdown = true;
            }
            /* pa == (MenuAction)-1 means "still paused, no action"; keep waiting */
        } else if (state == STATE_END) {
            /* World keeps ticking so match_end_timer advances and auto-restarts. */
            render_world(&g, alpha);
            render_hud(&g);
            /* ENTER: restart immediately. ESC: back to menu. */
            if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
                game_restart_match(&g);
                set_cursor_mode(0);
                state = STATE_INGAME;
            } else if (IsKeyPressed(KEY_ESCAPE)) {
                reset_to_menu(&g);
                state = STATE_MENU;
            }
            /* Auto-restart: game_tick sets match_ended=false when timer expires */
            if (!g.match_ended) {
                set_cursor_mode(0);
                state = STATE_INGAME;
            }
        } else if (state == STATE_EDITOR) {
            set_cursor_mode(1);
            editor_update(&ed_state);
            if (!editor_active()) {
                state = STATE_MENU;
                menu_go_to(MENU_MAIN);
            }
        }

        EndDrawing();
    }

    if (g.is_host) net_server_stop(&g);
    net_client_disconnect(&g);
    game_shutdown(&g);
    script_shutdown();
    render_shutdown();
    snd_shutdown();
    CloseAudioDevice();
    CloseWindow();
    LOG_I("OAS exiting cleanly");
    log_shutdown();
    return 0;
}
