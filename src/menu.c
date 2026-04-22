#include "menu.h"
#include "game.h"
#include "render.h"
#include "settings.h"
#include "sound.h"

static MenuScreen current_screen;
static int selected;

/* Config values across screens. sel_mode_disp is a display index (0..DISPLAY_MODE_COUNT-1)
 * which may exceed OAS_MODE_COUNT when "Horde" is selected. */
static int sel_mode_disp;
static int sel_map;
static int sel_bots;
static char host_ip[64];
static int  host_ip_cursor;
static int  sel_port;

/* One extra display mode beyond OAS_MODE_COUNT: "Horde" maps to SANDBOX + horde.lua */
#define DISPLAY_MODE_COUNT (OAS_MODE_COUNT + 1)
#define DISPLAY_MODE_HORDE OAS_MODE_COUNT
static const char* MODE_NAMES[DISPLAY_MODE_COUNT] = {
    "Free-For-All",
    "Team Deathmatch",
    "Capture The Flag",
    "Sandbox",
    "Horde (wave survival)"
};

static int sel_difficulty = 1;  /* 0=Easy 1=Medium 2=Hard */
static int sel_frag_idx   = 3;  /* index into frag_options[] */
static const int  frag_options[]      = { 10, 15, 20, 30, 50, 100 };
static const char* frag_option_str[]  = { "10", "15", "20", "30", "50", "100" };
static const char* diff_names[]       = { "Easy", "Medium", "Hard" };
#define FRAG_OPT_COUNT 6
/* Dynamic map list — populated by menu_refresh_maps() */
#define MAP_MAX 64
static char  s_map_names[MAP_MAX][64];
static int   s_map_count = 0;

static void menu_refresh_maps(void) {
    s_map_count = 0;
    /* Built-in fallbacks so the menu works even if assets/ is missing */
    static const char* builtins[] = {
        "dm_highrise", "dm_bunker", "dm_tower", "dm_arena",
        "dm_vertigo",  "ctf_twin",  "sandbox_flat"
    };
    FilePathList fpl = LoadDirectoryFilesEx("assets/maps", ".oasmap", false);
    if (fpl.count > 0) {
        for (unsigned int i = 0; i < fpl.count && s_map_count < MAP_MAX; i++) {
            /* Extract stem (filename without path and extension) */
            const char* base = GetFileName(fpl.paths[i]);
            int len = (int)strlen(base);
            if (len > 7 && strcmp(base + len - 7, ".oasmap") == 0) len -= 7;
            if (len >= (int)sizeof(s_map_names[0])) len = (int)sizeof(s_map_names[0]) - 1;
            strncpy(s_map_names[s_map_count], base, (size_t)len);
            s_map_names[s_map_count][len] = '\0';
            s_map_count++;
        }
    }
    UnloadDirectoryFiles(fpl);
    /* If scan found nothing, fall back to built-ins */
    if (s_map_count == 0) {
        int nb = (int)(sizeof(builtins) / sizeof(builtins[0]));
        for (int i = 0; i < nb && i < MAP_MAX; i++) {
            strncpy(s_map_names[i], builtins[i], sizeof(s_map_names[0]) - 1);
            s_map_names[i][sizeof(s_map_names[0]) - 1] = '\0';
        }
        s_map_count = nb;
    }
}
#define MAP_COUNT s_map_count

static int pause_selected;

/* Track selection changes across frames to trigger hover sound */
static int last_selected = -1;
static MenuScreen last_screen = -1;
static void play_hover_if_changed(void) {
    if (selected != last_selected || current_screen != last_screen) {
        if (last_selected != -1 && last_screen == current_screen) {
            snd_play(SND_UI_HOVER);
        }
        last_selected = selected;
        last_screen = current_screen;
    }
}

/* Mouse-move detection: we only let the mouse set `selected` when the user
 * actually moves the cursor. Otherwise the cursor's static position
 * permanently overrides keyboard navigation. */
static Vector2 last_mouse_pos;
static bool mouse_moved;
static bool menu_first_frame = true;

/* When set, settings screen's Back button should return-to-game instead of
 * going back to main menu. Set by main.c when opening settings from pause. */
bool g_settings_came_from_pause = false;

void menu_init(void) {
    menu_refresh_maps();
    current_screen = MENU_MAIN;
    selected = 0;
    sel_mode_disp = 0;
    sel_map = 0;
    sel_bots = 3;
    strcpy(host_ip, "127.0.0.1");
    host_ip_cursor = (int)strlen(host_ip);
    sel_port = OAS_DEFAULT_PORT;
    pause_selected = 0;
    menu_first_frame = true;
    mouse_moved = false;
    last_mouse_pos = (Vector2){0, 0};
}

MenuScreen menu_current(void) { return current_screen; }
void menu_go_to(MenuScreen s) { current_screen = s; selected = 0; }

static bool draw_button(int x, int y, int w, int h, const char* text, bool is_selected) {
    Color bg = is_selected ? (Color){80, 80, 40, 220} : (Color){30, 30, 40, 200};
    Color border = is_selected ? (Color){255, 220, 80, 255} : (Color){120, 120, 140, 160};
    Color fg = is_selected ? (Color){255, 240, 120, 255} : WHITE;
    DrawRectangle(x, y, w, h, bg);
    DrawRectangleLines(x, y, w, h, border);
    int tw = MeasureText(text, 22);
    DrawText(text, x + w/2 - tw/2, y + h/2 - 11, 22, fg);
    /* Mouse click detection */
    Vector2 m = GetMousePosition();
    bool hover = m.x >= x && m.x <= x + w && m.y >= y && m.y <= y + h;
    bool clicked = hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    if (clicked) snd_play(SND_UI_CLICK);
    return clicked;
}

static bool draw_row(int x, int y, int w, int h, const char* label, const char* value,
                     bool is_selected, int* out_click_dir) {
    Color bg = is_selected ? (Color){80, 80, 40, 220} : (Color){30, 30, 40, 200};
    Color border = is_selected ? (Color){255, 220, 80, 255} : (Color){120, 120, 140, 160};
    DrawRectangle(x, y, w, h, bg);
    DrawRectangleLines(x, y, w, h, border);
    DrawText(label, x + 16, y + h/2 - 10, 20, WHITE);
    /* Value centered-right with < > */
    const char* lt = "<";
    const char* rt = ">";
    DrawText(lt, x + w - 180, y + h/2 - 11, 22, (Color){200, 200, 220, 255});
    int vw = MeasureText(value, 20);
    DrawText(value, x + w - 160 + (140 - vw) / 2, y + h/2 - 10, 20, (Color){255, 220, 100, 255});
    DrawText(rt, x + w - 30, y + h/2 - 11, 22, (Color){200, 200, 220, 255});

    *out_click_dir = 0;
    Vector2 m = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (m.x >= x + w - 180 && m.x <= x + w - 160 && m.y >= y && m.y <= y + h) *out_click_dir = -1;
        else if (m.x >= x + w - 30 && m.x <= x + w - 10 && m.y >= y && m.y <= y + h) *out_click_dir = 1;
    }
    return m.x >= x && m.x <= x + w && m.y >= y && m.y <= y + h;
}

static void draw_bg(void) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    DrawRectangleGradientV(0, 0, sw, sh, (Color){20, 20, 35, 255}, (Color){10, 10, 20, 255});
    /* Title */
    const char* title = "OpenArena Sandbox";
    DrawText(title, sw/2 - MeasureText(title, 56)/2, 60, 56, (Color){255, 220, 80, 255});
    DrawText("v" OAS_VERSION, sw/2 - 20, 120, 16, (Color){150, 150, 170, 200});
}

static MenuResult screen_main(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    const char* items[] = { "Single Player", "Multiplayer", "Level Editor", "Settings", "Quit" };
    const int N = 5;

    if (IsKeyPressed(KEY_UP)   || IsKeyPressed(KEY_W)) selected = (selected + N - 1) % N;
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) selected = (selected + 1) % N;

    for (int i = 0; i < N; i++) {
        int bw = 360, bh = 54;
        int bx = sw/2 - bw/2, by = 200 + i * 72;
        bool clicked = draw_button(bx, by, bw, bh, items[i], i == selected);
        Vector2 m = GetMousePosition();
        bool hover = m.x >= bx && m.x <= bx + bw && m.y >= by && m.y <= by + bh;
        if (hover && mouse_moved) selected = i;
        if (clicked || ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) && selected == i)) {
            if      (i == 0) menu_go_to(MENU_SINGLEPLAYER);
            else if (i == 1) menu_go_to(MENU_MULTIPLAYER);
            else if (i == 2) { r.action = MENU_ACTION_OPEN_EDITOR; return r; }
            else if (i == 3) menu_go_to(MENU_SETTINGS);
            else if (i == 4) { r.action = MENU_ACTION_QUIT; return r; }
        }
    }
    DrawText("Use mouse or W/S + Enter", sw/2 - 120, sh - 40, 16, (Color){160, 160, 180, 200});
    return r;
}

static MenuResult screen_singleplayer(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth();

    const char* title = "Single Player";
    DrawText(title, sw/2 - MeasureText(title, 32)/2, 160, 32, WHITE);

    int rw = 480, rh = 54;
    int rx = sw/2 - rw/2;
    int ry = 220;

    int dir;
    /* Gamemode */
    bool hov0 = draw_row(rx, ry, rw, rh, "Gamemode", MODE_NAMES[sel_mode_disp], selected == 0, &dir);
    if (hov0 && mouse_moved) selected = 0;
    if (selected == 0) {
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) dir = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1;
    }
    if (dir) sel_mode_disp = (sel_mode_disp + DISPLAY_MODE_COUNT + dir) % DISPLAY_MODE_COUNT;

    /* Map */
    ry += 70;
    bool hov1 = draw_row(rx, ry, rw, rh, "Map", s_map_names[sel_map], selected == 1, &dir);
    if (hov1 && mouse_moved) selected = 1;
    if (selected == 1) {
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) dir = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1;
    }
    if (dir) sel_map = (sel_map + MAP_COUNT + dir) % MAP_COUNT;

    /* Bots */
    ry += 70;
    char bots_str[16]; snprintf(bots_str, sizeof(bots_str), "%d", sel_bots);
    bool hov2 = draw_row(rx, ry, rw, rh, "Bots", bots_str, selected == 2, &dir);
    if (hov2 && mouse_moved) selected = 2;
    if (selected == 2) {
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) dir = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1;
    }
    if (dir) { sel_bots += dir; if (sel_bots < 0) sel_bots = 0; if (sel_bots > 15) sel_bots = 15; }

    /* Bot Difficulty */
    ry += 70;
    bool hov3 = draw_row(rx, ry, rw, rh, "Bot Difficulty", diff_names[sel_difficulty], selected == 3, &dir);
    if (hov3 && mouse_moved) selected = 3;
    if (selected == 3) {
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) dir = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1;
    }
    if (dir) sel_difficulty = (sel_difficulty + 3 + dir) % 3;

    /* Frag Limit */
    ry += 70;
    bool hov4 = draw_row(rx, ry, rw, rh, "Frag Limit", frag_option_str[sel_frag_idx], selected == 4, &dir);
    if (hov4 && mouse_moved) selected = 4;
    if (selected == 4) {
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) dir = -1;
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1;
    }
    if (dir) sel_frag_idx = (sel_frag_idx + FRAG_OPT_COUNT + dir) % FRAG_OPT_COUNT;

    /* Buttons */
    ry += 90;
    bool start = draw_button(rx,            ry, 230, 50, "Start Match", selected == 5);
    bool back  = draw_button(rx + rw - 230, ry, 230, 50, "Back",        selected == 6);
    Vector2 m = GetMousePosition();
    if (m.x >= rx && m.x <= rx + 230 && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 5;
    else if (m.x >= rx + rw - 230 && m.x <= rx + rw && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 6;

    if (IsKeyPressed(KEY_UP)   || IsKeyPressed(KEY_W)) selected = (selected + 6) % 7;
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) selected = (selected + 1) % 7;
    if (IsKeyPressed(KEY_ESCAPE)) { menu_go_to(MENU_MAIN); return r; }

    if (start || (IsKeyPressed(KEY_ENTER) && selected == 5)) {
        r.action = MENU_ACTION_START_LOCAL;
        if (sel_mode_disp == DISPLAY_MODE_HORDE) {
            r.mode = OAS_MODE_SANDBOX;
            r.bots = 0;
            r.frag_limit = 0;
            strncpy(r.script, "scripts/gamemodes/horde.lua", sizeof(r.script) - 1);
        } else {
            r.mode       = (OasGamemode)sel_mode_disp;
            r.bots       = sel_bots;
            r.frag_limit = frag_options[sel_frag_idx];
        }
        strncpy(r.map, s_map_names[sel_map], sizeof(r.map) - 1);
        r.bot_difficulty = sel_difficulty;
        return r;
    }
    if (back || (IsKeyPressed(KEY_ENTER) && selected == 6)) menu_go_to(MENU_MAIN);
    return r;
}

static MenuResult screen_multiplayer(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth();

    const char* title = "Multiplayer";
    DrawText(title, sw/2 - MeasureText(title, 32)/2, 160, 32, WHITE);

    const char* items[] = { "Host Server", "Join Server", "Back" };
    for (int i = 0; i < 3; i++) {
        int bw = 360, bh = 54;
        int bx = sw/2 - bw/2, by = 230 + i * 72;
        bool clicked = draw_button(bx, by, bw, bh, items[i], i == selected);
        Vector2 m = GetMousePosition();
        if (m.x >= bx && m.x <= bx + bw && m.y >= by && m.y <= by + bh && mouse_moved) selected = i;
        if (clicked || ((IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) && selected == i)) {
            if (i == 0) menu_go_to(MENU_HOST);
            else if (i == 1) menu_go_to(MENU_JOIN);
            else menu_go_to(MENU_MAIN);
        }
    }
    if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) selected = (selected + 2) % 3;
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) selected = (selected + 1) % 3;
    if (IsKeyPressed(KEY_ESCAPE)) menu_go_to(MENU_MAIN);
    return r;
}

static MenuResult screen_host(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth();

    const char* title = "Host Server";
    DrawText(title, sw/2 - MeasureText(title, 32)/2, 160, 32, WHITE);
    DrawText("Others on your network can join via your IP.",
             sw/2 - 200, 200, 16, (Color){180, 180, 200, 200});

    int rw = 480, rh = 54;
    int rx = sw/2 - rw/2;
    int ry = 240;
    int dir;

    bool hov0 = draw_row(rx, ry, rw, rh, "Gamemode", MODE_NAMES[sel_mode_disp], selected == 0, &dir);
    if (hov0 && mouse_moved) selected = 0;
    if (selected == 0) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) sel_mode_disp = (sel_mode_disp + DISPLAY_MODE_COUNT + dir) % DISPLAY_MODE_COUNT;

    ry += 70;
    bool hov1 = draw_row(rx, ry, rw, rh, "Map", s_map_names[sel_map], selected == 1, &dir);
    if (hov1 && mouse_moved) selected = 1;
    if (selected == 1) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) sel_map = (sel_map + MAP_COUNT + dir) % MAP_COUNT;

    ry += 70;
    char bots_str[16]; snprintf(bots_str, sizeof(bots_str), "%d", sel_bots);
    bool hov2 = draw_row(rx, ry, rw, rh, "Bots to add", bots_str, selected == 2, &dir);
    if (hov2 && mouse_moved) selected = 2;
    if (selected == 2) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) { sel_bots += dir; if (sel_bots < 0) sel_bots = 0; if (sel_bots > 15) sel_bots = 15; }

    ry += 70;
    bool hov3 = draw_row(rx, ry, rw, rh, "Bot Difficulty", diff_names[sel_difficulty], selected == 3, &dir);
    if (hov3 && mouse_moved) selected = 3;
    if (selected == 3) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) sel_difficulty = (sel_difficulty + 3 + dir) % 3;

    ry += 70;
    bool hov4 = draw_row(rx, ry, rw, rh, "Frag Limit", frag_option_str[sel_frag_idx], selected == 4, &dir);
    if (hov4 && mouse_moved) selected = 4;
    if (selected == 4) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) sel_frag_idx = (sel_frag_idx + FRAG_OPT_COUNT + dir) % FRAG_OPT_COUNT;

    ry += 70;
    char port_str[16]; snprintf(port_str, sizeof(port_str), "%d", sel_port);
    bool hov5 = draw_row(rx, ry, rw, rh, "Port", port_str, selected == 5, &dir);
    if (hov5 && mouse_moved) selected = 5;
    if (selected == 5) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) { sel_port += dir; if (sel_port < 1024) sel_port = 1024; if (sel_port > 65535) sel_port = 65535; }

    ry += 90;
    bool start = draw_button(rx,            ry, 230, 50, "Start Hosting", selected == 6);
    bool back  = draw_button(rx + rw - 230, ry, 230, 50, "Back",          selected == 7);
    Vector2 m = GetMousePosition();
    if (m.x >= rx && m.x <= rx + 230 && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 6;
    else if (m.x >= rx + rw - 230 && m.x <= rx + rw && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 7;

    if (IsKeyPressed(KEY_UP)   || IsKeyPressed(KEY_W)) selected = (selected + 7) % 8;
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) selected = (selected + 1) % 8;
    if (IsKeyPressed(KEY_ESCAPE)) { menu_go_to(MENU_MULTIPLAYER); return r; }

    if (start || (IsKeyPressed(KEY_ENTER) && selected == 6)) {
        r.action = MENU_ACTION_HOST_SERVER;
        r.mode = (sel_mode_disp == DISPLAY_MODE_HORDE) ? OAS_MODE_SANDBOX : (OasGamemode)sel_mode_disp;
        strncpy(r.map, s_map_names[sel_map], sizeof(r.map) - 1);
        r.bots = sel_bots;
        r.port = sel_port;
        r.bot_difficulty = sel_difficulty;
        r.frag_limit     = frag_options[sel_frag_idx];
        return r;
    }
    if (back || (IsKeyPressed(KEY_ENTER) && selected == 7)) menu_go_to(MENU_MULTIPLAYER);
    return r;
}

static MenuResult screen_join(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth();

    const char* title = "Join Server";
    DrawText(title, sw/2 - MeasureText(title, 32)/2, 160, 32, WHITE);

    int rw = 480;
    int rx = sw/2 - rw/2;
    int ry = 220;

    DrawText("Server IP Address", rx, ry, 20, (Color){200, 200, 220, 255});
    ry += 28;
    DrawRectangle(rx, ry, rw, 44, (Color){30, 30, 40, 220});
    DrawRectangleLines(rx, ry, rw, 44, (Color){255, 220, 80, 255});
    DrawText(host_ip, rx + 12, ry + 10, 24, WHITE);
    /* Blinking cursor */
    if ((int)(GetTime() * 2) % 2 == 0 && selected == 0) {
        int cx = rx + 12 + MeasureText(host_ip, 24);
        DrawRectangle(cx, ry + 10, 2, 24, WHITE);
    }

    /* Keyboard text input */
    if (selected == 0) {
        int ch = GetCharPressed();
        while (ch > 0 && host_ip_cursor < 63) {
            if ((ch >= '0' && ch <= '9') || ch == '.') {
                host_ip[host_ip_cursor++] = (char)ch;
                host_ip[host_ip_cursor] = 0;
            }
            ch = GetCharPressed();
        }
        if (IsKeyPressed(KEY_BACKSPACE) && host_ip_cursor > 0) {
            host_ip[--host_ip_cursor] = 0;
        }
    }

    ry += 70;
    DrawText("Port", rx, ry, 20, (Color){200, 200, 220, 255});
    ry += 28;
    int dir;
    char port_str[16]; snprintf(port_str, sizeof(port_str), "%d", sel_port);
    bool hovp = draw_row(rx, ry, rw, 44, "Port", port_str, selected == 1, &dir);
    if (hovp) selected = 1;
    if (selected == 1) { if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) dir = -1;
                         if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) dir = 1; }
    if (dir) { sel_port += dir; if (sel_port < 1024) sel_port = 1024; if (sel_port > 65535) sel_port = 65535; }

    ry += 90;
    bool connect = draw_button(rx,             ry, 230, 50, "Connect", selected == 2);
    bool back    = draw_button(rx + rw - 230,  ry, 230, 50, "Back", selected == 3);
    Vector2 m = GetMousePosition();
    if (m.x >= rx && m.x <= rx + rw && m.y >= 248 && m.y <= 292 && mouse_moved) selected = 0;
    else if (m.x >= rx && m.x <= rx + 230 && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 2;
    else if (m.x >= rx + rw - 230 && m.x <= rx + rw && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 3;

    if (IsKeyPressed(KEY_TAB)) selected = (selected + 1) % 4;
    if (IsKeyPressed(KEY_ESCAPE)) { menu_go_to(MENU_MULTIPLAYER); return r; }

    if (connect || (IsKeyPressed(KEY_ENTER) && selected != 3)) {
        if (host_ip[0]) {
            r.action = MENU_ACTION_JOIN_SERVER;
            strncpy(r.host, host_ip, sizeof(r.host) - 1);
            r.port = sel_port;
            return r;
        }
    }
    if (back || (IsKeyPressed(KEY_ENTER) && selected == 3)) menu_go_to(MENU_MULTIPLAYER);
    return r;
}

/* Horizontal slider widget. Returns true if value was changed this frame.
 * Supports: left-click-and-drag on the track, clicking anywhere to jump,
 * keyboard A/D or Left/Right when focused (selected). */
static bool draw_slider(int x, int y, int w, int h, const char* label,
                        float* value, float min_v, float max_v,
                        bool is_selected, int line_idx) {
    Color bg     = is_selected ? (Color){80, 80, 40, 220} : (Color){30, 30, 40, 200};
    Color border = is_selected ? (Color){255, 220, 80, 255} : (Color){120, 120, 140, 160};
    DrawRectangle(x, y, w, h, bg);
    DrawRectangleLines(x, y, w, h, border);

    /* Label on left */
    DrawText(label, x + 16, y + h/2 - 10, 20, WHITE);

    /* Slider track on right half */
    int track_x = x + w - 260;
    int track_y = y + h/2 - 4;
    int track_w = 180;
    int track_h = 8;
    DrawRectangle(track_x, track_y, track_w, track_h, (Color){60, 60, 70, 255});
    DrawRectangleLines(track_x, track_y, track_w, track_h, (Color){130, 130, 150, 200});

    /* Filled portion */
    float t = (*value - min_v) / (max_v - min_v);
    t = oas_clampf(t, 0.0f, 1.0f);
    int fill_w = (int)(track_w * t);
    DrawRectangle(track_x, track_y, fill_w, track_h, (Color){255, 220, 80, 255});

    /* Handle (knob) */
    int knob_x = track_x + fill_w;
    DrawRectangle(knob_x - 4, track_y - 6, 8, track_h + 12, (Color){255, 240, 140, 255});
    DrawRectangleLines(knob_x - 4, track_y - 6, 8, track_h + 12, BLACK);

    /* Value readout */
    DrawText(TextFormat("%.2f", *value), x + w - 70, y + h/2 - 10, 20,
             (Color){255, 220, 100, 255});

    bool changed = false;
    Vector2 m = GetMousePosition();
    bool over_track = m.x >= track_x - 10 && m.x <= track_x + track_w + 10 &&
                      m.y >= y && m.y <= y + h;

    /* Click-and-drag on track */
    static int dragging_line = -1;
    if (over_track && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) dragging_line = line_idx;
    if (!IsMouseButtonDown(MOUSE_BUTTON_LEFT)) dragging_line = -1;
    if (dragging_line == line_idx) {
        float new_t = (m.x - track_x) / (float)track_w;
        new_t = oas_clampf(new_t, 0.0f, 1.0f);
        float nv = min_v + new_t * (max_v - min_v);
        if (nv != *value) { *value = nv; changed = true; }
    }

    /* Keyboard nudge when this row is focused */
    if (is_selected) {
        float step = (max_v - min_v) / 20.0f;
        if (IsKeyPressed(KEY_LEFT)  || IsKeyPressed(KEY_A)) { *value -= step; changed = true; }
        if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) { *value += step; changed = true; }
        if (IsKeyDown(KEY_LEFT)  || IsKeyDown(KEY_A))  { *value -= step * 0.05f; changed = true; }
        if (IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D))  { *value += step * 0.05f; changed = true; }
        *value = oas_clampf(*value, min_v, max_v);
    }

    return changed;
}

static bool draw_toggle(int x, int y, int w, int h, const char* label,
                        bool* value, bool is_selected) {
    Color bg     = is_selected ? (Color){80, 80, 40, 220} : (Color){30, 30, 40, 200};
    Color border = is_selected ? (Color){255, 220, 80, 255} : (Color){120, 120, 140, 160};
    DrawRectangle(x, y, w, h, bg);
    DrawRectangleLines(x, y, w, h, border);
    DrawText(label, x + 16, y + h/2 - 10, 20, WHITE);

    /* Toggle pill on right */
    int tw_w = 80, tw_h = 30;
    int tw_x = x + w - tw_w - 20;
    int tw_y = y + h/2 - tw_h/2;
    Color fg = *value ? (Color){80, 200, 120, 255} : (Color){120, 70, 70, 255};
    DrawRectangle(tw_x, tw_y, tw_w, tw_h, fg);
    DrawRectangleLines(tw_x, tw_y, tw_w, tw_h, BLACK);
    const char* label_on  = "ON";
    const char* label_off = "OFF";
    const char* t = *value ? label_on : label_off;
    int tw = MeasureText(t, 18);
    DrawText(t, tw_x + tw_w/2 - tw/2, tw_y + tw_h/2 - 9, 18, WHITE);

    bool changed = false;
    Vector2 m = GetMousePosition();
    bool hover = m.x >= x && m.x <= x + w && m.y >= y && m.y <= y + h;
    if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        *value = !*value;
        changed = true;
    }
    if (is_selected && (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_RIGHT) ||
                        IsKeyPressed(KEY_A)    || IsKeyPressed(KEY_D) ||
                        IsKeyPressed(KEY_SPACE))) {
        *value = !*value;
        changed = true;
    }
    return changed;
}

/* Text input row. Click to focus, type to edit, backspace to delete.
 * Returns true if the text changed this frame. */
static bool g_text_input_focused_row = -1;   /* which row currently has focus */
static bool draw_text_input(int x, int y, int w, int h, const char* label,
                            char* value, int max_len,
                            bool is_selected, int row_id) {
    Color bg     = is_selected ? (Color){80, 80, 40, 220} : (Color){30, 30, 40, 200};
    Color border = is_selected ? (Color){255, 220, 80, 255} : (Color){120, 120, 140, 160};
    DrawRectangle(x, y, w, h, bg);
    DrawRectangleLines(x, y, w, h, border);
    DrawText(label, x + 16, y + h/2 - 10, 20, WHITE);

    /* Input field on right */
    int in_w = 260;
    int in_x = x + w - in_w - 20;
    int in_y = y + h/2 - 16;
    int in_h = 32;
    bool focused = (g_text_input_focused_row == row_id);
    Color in_bg = focused ? (Color){40, 40, 55, 255} : (Color){20, 20, 30, 255};
    Color in_border = focused ? (Color){255, 220, 80, 255} : (Color){80, 80, 100, 200};
    DrawRectangle(in_x, in_y, in_w, in_h, in_bg);
    DrawRectangleLines(in_x, in_y, in_w, in_h, in_border);

    /* Draw current text + blinking cursor if focused */
    int tx = in_x + 8;
    int ty = in_y + 7;
    DrawText(value, tx, ty, 20, WHITE);
    if (focused) {
        int text_w = MeasureText(value, 20);
        if (((int)(GetTime() * 2.0f)) & 1) {
            DrawRectangle(tx + text_w + 2, ty, 2, 20, (Color){255, 220, 80, 255});
        }
    }

    bool changed = false;

    /* Mouse click: focus toggle */
    Vector2 m = GetMousePosition();
    bool in_field = (m.x >= in_x && m.x <= in_x + in_w &&
                     m.y >= in_y && m.y <= in_y + in_h);
    bool in_row = (m.x >= x && m.x <= x + w && m.y >= y && m.y <= y + h);
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        if (in_field) {
            g_text_input_focused_row = row_id;
        } else if (!in_row) {
            if (focused) g_text_input_focused_row = -1;
        }
    }

    /* Keyboard focus toggle when selected row */
    if (is_selected && IsKeyPressed(KEY_ENTER)) {
        g_text_input_focused_row = focused ? -1 : row_id;
    }

    /* If focused, consume text input */
    if (focused) {
        int cur_len = (int)strlen(value);
        /* Backspace */
        if (IsKeyPressed(KEY_BACKSPACE) && cur_len > 0) {
            value[cur_len - 1] = '\0';
            changed = true;
        }
        /* Printable characters from raylib's queued input */
        int ch;
        while ((ch = GetCharPressed()) != 0) {
            if (ch >= 32 && ch <= 126 && cur_len < max_len - 1) {
                value[cur_len++] = (char)ch;
                value[cur_len] = '\0';
                changed = true;
            }
        }
        /* Escape unfocuses */
        if (IsKeyPressed(KEY_ESCAPE)) {
            g_text_input_focused_row = -1;
        }
    }

    return changed;
}

static MenuResult screen_settings(Game* g) {
    (void)g;
    MenuResult r = {0};
    int sw = GetScreenWidth();

    const char* title = "Settings";
    DrawText(title, sw/2 - MeasureText(title, 32)/2, 150, 32, WHITE);
    DrawText("Changes save automatically when you press Back.",
             sw/2 - 220, 200, 16, (Color){180, 180, 200, 220});

    int rw = 560, rh = 54;
    int rx = sw/2 - rw/2;
    int ry = 240;

    bool any_changed = false;
    /* Row 0: player name */
    if (draw_text_input(rx, ry, rw, rh, "Player Name",
                        g_settings.player_name,
                        sizeof(g_settings.player_name),
                        selected == 0, 0)) any_changed = true;
    {
        Vector2 m = GetMousePosition();
        bool hover = m.x >= rx && m.x <= rx + rw && m.y >= ry && m.y <= ry + rh;
        if (hover && mouse_moved) selected = 0;
    }

    /* Row 1: mouse sensitivity */
    ry += 70;
    if (draw_slider(rx, ry, rw, rh, "Mouse Sensitivity",
                    &g_settings.mouse_sensitivity, 0.1f, 3.0f,
                    selected == 1, 1)) any_changed = true;
    {
        Vector2 m = GetMousePosition();
        bool hover = m.x >= rx && m.x <= rx + rw && m.y >= ry && m.y <= ry + rh;
        if (hover && mouse_moved) selected = 1;
    }

    /* Row 2: FOV */
    ry += 70;
    if (draw_slider(rx, ry, rw, rh, "Field of View",
                    &g_settings.fov, 70.0f, 110.0f,
                    selected == 2, 2)) any_changed = true;
    {
        Vector2 m = GetMousePosition();
        bool hover = m.x >= rx && m.x <= rx + rw && m.y >= ry && m.y <= ry + rh;
        if (hover && mouse_moved) selected = 2;
    }

    /* Row 3: invert mouse Y */
    ry += 70;
    if (draw_toggle(rx, ry, rw, rh, "Invert Mouse Y",
                    &g_settings.invert_mouse_y, selected == 3)) any_changed = true;
    {
        Vector2 m = GetMousePosition();
        bool hover = m.x >= rx && m.x <= rx + rw && m.y >= ry && m.y <= ry + rh;
        if (hover && mouse_moved) selected = 3;
    }

    /* Row 4: master volume */
    ry += 70;
    float volf = (float)g_settings.master_volume;
    if (draw_slider(rx, ry, rw, rh, "Master Volume",
                    &volf, 0.0f, 100.0f, selected == 4, 4)) {
        g_settings.master_volume = (int)volf;
        snd_set_master_volume((float)g_settings.master_volume / 100.0f);
        any_changed = true;
    }
    {
        Vector2 m = GetMousePosition();
        bool hover = m.x >= rx && m.x <= rx + rw && m.y >= ry && m.y <= ry + rh;
        if (hover && mouse_moved) selected = 4;
    }

    /* Row 5/6: Defaults and Back buttons */
    ry += 90;
    bool defaults = draw_button(rx, ry, 230, 50, "Restore Defaults", selected == 5);
    bool back     = draw_button(rx + rw - 230, ry, 230, 50, "Back (save)", selected == 6);
    Vector2 m = GetMousePosition();
    if (m.x >= rx && m.x <= rx + 230 && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 5;
    else if (m.x >= rx + rw - 230 && m.x <= rx + rw && m.y >= ry && m.y <= ry + 50 && mouse_moved) selected = 6;

    /* Navigation — but don't consume W/S keys when typing in the name field */
    bool text_input_active = (g_text_input_focused_row >= 0);
    if (!text_input_active) {
        if (IsKeyPressed(KEY_UP)   || IsKeyPressed(KEY_W)) selected = (selected + 6) % 7;
        if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) selected = (selected + 1) % 7;
    }

    if (defaults || (!text_input_active && IsKeyPressed(KEY_ENTER) && selected == 5)) {
        settings_reset_defaults();
        snd_set_master_volume((float)g_settings.master_volume / 100.0f);
        any_changed = true;
    }
    if (back || (!text_input_active && IsKeyPressed(KEY_ENTER) && selected == 6) ||
        (!text_input_active && IsKeyPressed(KEY_ESCAPE))) {
        g_text_input_focused_row = -1;  /* defocus anything */
        settings_save();
        if (g_settings_came_from_pause) {
            g_settings_came_from_pause = false;
            r.action = MENU_ACTION_NONE;
            r.action = MENU_ACTION_OPEN_SETTINGS;
        } else {
            menu_go_to(MENU_MAIN);
        }
        return r;
    }
    if (any_changed) settings_save();

    return r;
}

MenuResult menu_update_and_draw(Game* g) {
    MenuResult r = {0};

    /* Detect whether the mouse has moved since last frame. If not, keyboard
     * navigation should dominate — otherwise a static cursor permanently
     * overrides selected. On the very first frame we also ignore mouse position
     * so the window's initial cursor location doesn't clobber our default. */
    Vector2 cur = GetMousePosition();
    if (menu_first_frame) {
        mouse_moved = false;
        last_mouse_pos = cur;
        menu_first_frame = false;
    } else {
        float dx = cur.x - last_mouse_pos.x;
        float dy = cur.y - last_mouse_pos.y;
        mouse_moved = (dx*dx + dy*dy) > 1.0f;
        last_mouse_pos = cur;
    }

    draw_bg();

    switch (current_screen) {
        case MENU_MAIN:          r = screen_main(g); break;
        case MENU_SINGLEPLAYER:  r = screen_singleplayer(g); break;
        case MENU_MULTIPLAYER:   r = screen_multiplayer(g); break;
        case MENU_HOST:          r = screen_host(g); break;
        case MENU_JOIN:          r = screen_join(g); break;
        case MENU_SETTINGS:      r = screen_settings(g); break;
        default: break;
    }
    play_hover_if_changed();
    return r;
}

/* Pause menu — simple 3-item overlay returned as an action */
MenuAction pause_menu_update(Game* g) {
    (void)g;
    int N = 4;

    /* Same mouse-movement gating as main menu */
    static Vector2 last_pause_mouse;
    static bool pause_first_frame = true;
    Vector2 cur = GetMousePosition();
    bool pause_mouse_moved;
    if (pause_first_frame) {
        pause_mouse_moved = false;
        last_pause_mouse = cur;
        pause_first_frame = false;
    } else {
        float dx = cur.x - last_pause_mouse.x;
        float dy = cur.y - last_pause_mouse.y;
        pause_mouse_moved = (dx*dx + dy*dy) > 1.0f;
        last_pause_mouse = cur;
    }

    if (IsKeyPressed(KEY_UP)   || IsKeyPressed(KEY_W)) pause_selected = (pause_selected + N - 1) % N;
    if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) pause_selected = (pause_selected + 1) % N;

    render_pause_menu(g, pause_selected);

    /* Mouse interaction */
    int sw = GetScreenWidth();
    for (int i = 0; i < N; i++) {
        int y = 240 + i * 50;
        Vector2 m = GetMousePosition();
        bool hover = (m.x >= sw/2 - 100 && m.x <= sw/2 + 100 && m.y >= y - 4 && m.y <= y + 36);
        if (hover && pause_mouse_moved) pause_selected = i;
        if (hover && IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (i == 0) return MENU_ACTION_NONE;
            if (i == 1) return MENU_ACTION_OPEN_SETTINGS;
            if (i == 2) return MENU_ACTION_RETURN_TO_MENU;
            if (i == 3) return MENU_ACTION_QUIT;
        }
    }

    if (IsKeyPressed(KEY_ESCAPE)) return MENU_ACTION_NONE;  /* close */
    if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE)) {
        if (pause_selected == 0) return MENU_ACTION_NONE;
        if (pause_selected == 1) return MENU_ACTION_OPEN_SETTINGS;
        if (pause_selected == 2) return MENU_ACTION_RETURN_TO_MENU;
        if (pause_selected == 3) return MENU_ACTION_QUIT;
    }
    return (MenuAction)-1;  /* still paused, no action */
}
