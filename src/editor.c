#include "editor.h"
#include "log.h"
#include <stdio.h>
#include <string.h>

static bool s_active = false;

bool editor_active(void) { return s_active; }
void editor_open (EditorState* ed) { s_active = true; (void)ed; }
void editor_close(EditorState* ed) { s_active = false; (void)ed; }

/* ------------------------------------------------------------------ map I/O */

static void ed_new_map(EditorMap* m, int w, int h) {
    memset(m, 0, sizeof(*m));
    m->w = (w > 0 && w <= ED_MAX_DIM) ? w : 24;
    m->h = (h > 0 && h <= ED_MAX_DIM) ? h : 24;
    m->cell_size = 2.0f;
    /* Fill with floor */
    for (int z = 0; z < m->h; z++)
        for (int x = 0; x < m->w; x++)
            m->cells[z][x] = '.';
    /* Border walls */
    for (int x = 0; x < m->w; x++) { m->cells[0][x] = '#'; m->cells[m->h-1][x] = '#'; }
    for (int z = 0; z < m->h; z++) { m->cells[z][0] = '#'; m->cells[z][m->w-1] = '#'; }
    strcpy(m->filename, "assets/maps/untitled.oasmap");
    m->dirty = true;
}

static bool ed_save(EditorMap* m) {
    FILE* f = fopen(m->filename, "w");
    if (!f) {
        LOG_W("[editor] cannot write %s", m->filename);
        return false;
    }
    fprintf(f, "# OAS map — saved by level editor\n");
    fprintf(f, "size %d %d\n", m->w, m->h);
    fprintf(f, "cellsize %.1f\n", m->cell_size);
    fprintf(f, "grid\n");
    for (int z = 0; z < m->h; z++) {
        for (int x = 0; x < m->w; x++) fputc(m->cells[z][x], f);
        fputc('\n', f);
    }
    for (int i = 0; i < m->spawn_count; i++) {
        const EdSpawn* sp = &m->spawns[i];
        fprintf(f, "spawn %s %.1f 0.0 %.1f 0 %.2f 0 %d\n",
                sp->kind,
                (sp->x + 0.5f) * m->cell_size,
                (sp->z + 0.5f) * m->cell_size,
                sp->yaw, sp->param);
    }
    fclose(f);
    m->dirty = false;
    LOG_I("[editor] saved %s (%dx%d, %d spawns)", m->filename, m->w, m->h, m->spawn_count);
    return true;
}

static bool ed_load(EditorMap* m, const char* path) {
    FILE* f = fopen(path, "r");
    if (!f) { LOG_W("[editor] cannot open %s", path); return false; }

    EditorMap tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.cell_size = 2.0f;
    snprintf(tmp.filename, sizeof(tmp.filename), "%s", path);

    char line[512];
    int reading_grid = 0, grid_row = 0;
    while (fgets(line, sizeof(line), f)) {
        if (reading_grid && grid_row < tmp.h) {
            for (int x = 0; x < tmp.w && line[x] && line[x] != '\n' && line[x] != '\r'; x++)
                tmp.cells[grid_row][x] = line[x];
            grid_row++;
            if (grid_row >= tmp.h) reading_grid = 0;
            continue;
        }
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (strncmp(line, "size ", 5) == 0) {
            sscanf(line + 5, "%d %d", &tmp.w, &tmp.h);
            /* Fill unspecified cells with floor */
            for (int z = 0; z < tmp.h; z++)
                for (int x = 0; x < tmp.w; x++)
                    tmp.cells[z][x] = '.';
        } else if (strncmp(line, "cellsize ", 9) == 0) {
            sscanf(line + 9, "%f", &tmp.cell_size);
        } else if (strncmp(line, "grid", 4) == 0) {
            reading_grid = 1; grid_row = 0;
        } else if (strncmp(line, "spawn ", 6) == 0) {
            if (tmp.spawn_count >= ED_MAX_SPAWNS) continue;
            EdSpawn* sp = &tmp.spawns[tmp.spawn_count];
            float wx, wz, yaw;
            int team, param;
            int n = sscanf(line + 6, "%15s %f %*f %f %*f %f %d %d",
                           sp->kind, &wx, &wz, &yaw, &team, &param);
            if (n < 3) continue;
            sp->x   = (int)(wx / tmp.cell_size);
            sp->z   = (int)(wz / tmp.cell_size);
            sp->yaw = (n >= 4) ? yaw : 0.0f;
            sp->param = (n >= 6) ? param : 0;
            tmp.spawn_count++;
        }
    }
    fclose(f);
    if (tmp.w <= 0 || tmp.h <= 0) { LOG_W("[editor] bad map: %s", path); return false; }
    *m = tmp;
    LOG_I("[editor] loaded %s (%dx%d)", path, m->w, m->h);
    return true;
}

/* ------------------------------------------------------------------ coord helpers */

/* Map cell under screen pixel (px, py), given cam and zoom. Returns false if OOB. */
static bool screen_to_cell(const EditorState* ed, int px, int py, int* cx, int* cz) {
    float z_offset = 60.0f;  /* toolbar height */
    float mx = (px - ed->cam_x) / ed->zoom;
    float mz = (py - ed->cam_z - z_offset) / ed->zoom;
    *cx = (int)floorf(mx);
    *cz = (int)floorf(mz);
    return (*cx >= 0 && *cx < ed->map.w && *cz >= 0 && *cz < ed->map.h);
}

/* Top-left screen pixel of cell (cx,cz) */
static void cell_to_screen(const EditorState* ed, int cx, int cz, int* px, int* py) {
    float z_offset = 60.0f;
    *px = (int)(ed->cam_x + cx * ed->zoom);
    *py = (int)(ed->cam_z + z_offset + cz * ed->zoom);
}

/* ------------------------------------------------------------------ cell color */

static Color cell_color(char c) {
    switch (c) {
        case '#': return (Color){90,  90,  100, 255};   /* wall — dark grey */
        case '.': return (Color){50,  60,  50,  255};   /* floor — dark green */
        case '*': return (Color){70,  50,  80,  255};   /* atrium — purple */
        case '^': return (Color){60,  70,  90,  255};   /* vaulted — blue-grey */
        case '_': return (Color){30,  30,  60,  255};   /* pit — dark blue */
        case '-': return (Color){20,  20,  50,  255};   /* deep pit */
        case '1': return (Color){60,  80,  50,  255};
        case '2': return (Color){70,  95,  55,  255};
        case '3': return (Color){80, 110,  60,  255};
        case '4': return (Color){90, 125,  65,  255};
        case 'a': return (Color){60,  80,  60,  255};
        case 'b': return (Color){70,  95,  65,  255};
        case 'e': return (Color){80,  70,  40,  255};
        case 'w': return (Color){80,  70,  40,  255};
        case 'n': return (Color){80,  70,  40,  255};
        case 's': return (Color){80,  70,  40,  255};
        default:  return (Color){40,  40,  40,  255};
    }
}

static const char* cell_label(char c) {
    switch (c) {
        case '#': return "#";
        case '*': return "*";
        case '^': return "^";
        case '_': return "_";
        case '-': return "-";
        case '1': return "1"; case '2': return "2";
        case '3': return "3"; case '4': return "4";
        case 'a': return "a"; case 'b': return "b";
        case 'e': return "e>"; case 'w': return "<w";
        case 'n': return "^n"; case 's': return "vs";
        default:  return "";
    }
}

/* ------------------------------------------------------------------ spawn color */

static Color spawn_color(const char* kind) {
    if (strcmp(kind, "player")    == 0) return (Color){100, 220, 100, 255};
    if (strcmp(kind, "flag_red")  == 0) return (Color){220,  80,  80, 255};
    if (strcmp(kind, "flag_blue") == 0) return (Color){ 80, 120, 220, 255};
    if (strcmp(kind, "pickup")    == 0) return (Color){220, 200,  60, 255};
    return WHITE;
}

/* ------------------------------------------------------------------ toolbar */

/* Brush palette entries */
static const struct { char c; const char* label; } BRUSHES[] = {
    { '#', "Wall" },
    { '.', "Floor" },
    { '*', "Atrium" },
    { '^', "Vaulted" },
    { '_', "Pit" },
    { '-', "Deep Pit" },
    { '1', "Platform 1" },
    { '2', "Platform 2" },
    { '3', "Platform 3" },
    { '4', "Platform 4" },
    { 'a', "Ledge a" },
    { 'b', "Ledge b" },
    { 'e', "Ramp +X" },
    { 'w', "Ramp -X" },
    { 's', "Ramp +Z" },
    { 'n', "Ramp -Z" },
};
#define BRUSH_COUNT ((int)(sizeof(BRUSHES)/sizeof(BRUSHES[0])))

static const struct { const char* kind; const char* label; } SPAWN_KINDS[] = {
    { "player",    "Player Spawn" },
    { "pickup",    "Pickup" },
    { "flag_red",  "Flag Red" },
    { "flag_blue", "Flag Blue" },
};
#define SPAWN_KIND_COUNT 4

static const struct { int param; const char* label; } PICKUP_TYPES[] = {
    { 1, "Armor" },
    { 2, "Health" },
    { 3, "Rockets" },
    { 4, "Rails" },
    { 5, "Shells" },
    { 6, "MG Ammo" },
    { 7, "Quad" },
    { 8, "Mega HP" },
};
#define PICKUP_TYPE_COUNT 8

static void draw_toolbar(EditorState* ed) {
    int sw = GetScreenWidth();
    DrawRectangle(0, 0, sw, 60, (Color){25, 25, 35, 255});
    DrawLine(0, 60, sw, 60, (Color){80, 80, 100, 255});

    int x = 8;
    /* Tool buttons */
    const char* tool_names[] = { "Paint[P]", "Spawn[V]", "Erase[E]" };
    for (int i = 0; i < ED_TOOL_COUNT; i++) {
        bool sel = (ed->tool == (EdTool)i);
        Color bg = sel ? (Color){80, 80, 40, 255} : (Color){40, 40, 55, 255};
        Color fg = sel ? (Color){255, 220, 80, 255} : (Color){180, 180, 200, 255};
        DrawRectangle(x, 8, 90, 44, bg);
        DrawRectangleLines(x, 8, 90, 44, sel ? (Color){255, 220, 80, 200} : (Color){60, 60, 80, 200});
        DrawText(tool_names[i], x + 6, 20, 16, fg);
        Vector2 m = GetMousePosition();
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
            m.x >= x && m.x <= x + 90 && m.y >= 8 && m.y <= 52) {
            ed->tool = (EdTool)i;
        }
        x += 98;
    }

    x += 12;
    /* Brush selector (paint mode) */
    if (ed->tool == ED_TOOL_PAINT) {
        DrawText("Brush:", x, 20, 16, (Color){160, 160, 180, 255});
        x += 60;
        for (int i = 0; i < BRUSH_COUNT; i++) {
            bool sel = (ed->brush == BRUSHES[i].c);
            Color bg = cell_color(BRUSHES[i].c);
            if (sel) { bg.r += 40; bg.g += 40; bg.b += 40; }
            DrawRectangle(x, 8, 38, 44, bg);
            DrawRectangleLines(x, 8, 38, 44, sel ? (Color){255, 220, 80, 255} : (Color){60, 60, 80, 120});
            int tw = MeasureText(BRUSHES[i].label[0] == '\0' ? "." : BRUSHES[i].label, 13);
            /* Show first char large, label on hover */
            char ch[2] = { BRUSHES[i].c, 0 };
            int cw = MeasureText(ch, 20);
            DrawText(ch, x + 19 - cw/2, 18, 20, WHITE);
            Vector2 m = GetMousePosition();
            bool hover = m.x >= x && m.x <= x + 38 && m.y >= 8 && m.y <= 52;
            if (hover) {
                /* Tooltip */
                int lw = MeasureText(BRUSHES[i].label, 14);
                DrawRectangle(x, 55, lw + 8, 20, (Color){0,0,0,200});
                DrawText(BRUSHES[i].label, x + 4, 57, 14, WHITE);
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) ed->brush = BRUSHES[i].c;
            }
            (void)tw;
            x += 42;
        }
    } else if (ed->tool == ED_TOOL_SPAWN) {
        DrawText("Spawn:", x, 20, 16, (Color){160, 160, 180, 255});
        x += 65;
        for (int i = 0; i < SPAWN_KIND_COUNT; i++) {
            bool sel = (ed->spawn_kind == i);
            Color bg = sel ? (Color){60, 70, 40, 255} : (Color){40, 40, 55, 255};
            DrawRectangle(x, 8, 80, 44, bg);
            DrawRectangleLines(x, 8, 80, 44, sel ? (Color){255,220,80,255} : (Color){60,60,80,200});
            int lw = MeasureText(SPAWN_KINDS[i].label, 13);
            DrawText(SPAWN_KINDS[i].label, x + 40 - lw/2, 22, 13, spawn_color(SPAWN_KINDS[i].kind));
            Vector2 m = GetMousePosition();
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                m.x >= x && m.x <= x + 80 && m.y >= 8 && m.y <= 52) {
                ed->spawn_kind = i;
            }
            x += 86;
        }
        /* Pickup type sub-selector */
        if (ed->spawn_kind == 1) {
            x += 8;
            DrawText("Type:", x, 20, 14, (Color){160,160,180,255});
            x += 44;
            for (int i = 0; i < PICKUP_TYPE_COUNT; i++) {
                bool sel = (ed->pickup_param == PICKUP_TYPES[i].param);
                Color bg = sel ? (Color){80,70,30,255} : (Color){40,40,55,255};
                DrawRectangle(x, 12, 54, 36, bg);
                DrawRectangleLines(x, 12, 54, 36, sel ? (Color){255,200,60,255} : (Color){60,60,80,200});
                int lw = MeasureText(PICKUP_TYPES[i].label, 12);
                DrawText(PICKUP_TYPES[i].label, x + 27 - lw/2, 24, 12, WHITE);
                Vector2 m = GetMousePosition();
                if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
                    m.x >= x && m.x <= x + 54 && m.y >= 12 && m.y <= 48) {
                    ed->pickup_param = PICKUP_TYPES[i].param;
                }
                x += 58;
            }
        }
    }

    /* Right-side: filename + save */
    const char* fname = ed->map.filename[0] ? ed->map.filename : "(unsaved)";
    int fw = MeasureText(fname, 14);
    DrawText(fname, sw - fw - 140, 14, 14,
             ed->map.dirty ? (Color){255,180,80,255} : (Color){140,220,140,255});
    /* Save button */
    bool save_hover = false;
    {
        Vector2 m = GetMousePosition();
        save_hover = m.x >= sw - 128 && m.x <= sw - 8 && m.y >= 28 && m.y <= 52;
    }
    DrawRectangle(sw - 128, 28, 120, 26, save_hover ? (Color){60,80,40,255} : (Color){40,50,30,255});
    DrawRectangleLines(sw - 128, 28, 120, 26, (Color){100,200,80,200});
    DrawText("Save [S]", sw - 116, 33, 16, (Color){140,220,100,255});
    Vector2 m2 = GetMousePosition();
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) &&
        m2.x >= sw - 128 && m2.x <= sw - 8 && m2.y >= 28 && m2.y <= 52) {
        if (ed_save(&ed->map))
            snprintf(ed->status, sizeof(ed->status), "Saved (%dx%d, %d spawns)", ed->map.w, ed->map.h, ed->map.spawn_count);
        else
            snprintf(ed->status, sizeof(ed->status), "Save FAILED — check path");
    }
}

/* ------------------------------------------------------------------ grid render */

static void draw_grid(EditorState* ed) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    float z_offset = 60.0f;

    for (int cz = 0; cz < ed->map.h; cz++) {
        for (int cx = 0; cx < ed->map.w; cx++) {
            int px, py;
            cell_to_screen(ed, cx, cz, &px, &py);
            if (px + (int)ed->zoom < 0 || px > sw) continue;
            if (py + (int)ed->zoom < (int)z_offset || py > sh) continue;

            char c = ed->map.cells[cz][cx];
            Color bg = cell_color(c);
            DrawRectangle(px, py, (int)ed->zoom - 1, (int)ed->zoom - 1, bg);

            /* Cell label if zoom is large enough */
            if (ed->zoom >= 24) {
                const char* lbl = cell_label(c);
                if (lbl[0]) {
                    int lw = MeasureText(lbl, 13);
                    DrawText(lbl, px + (int)ed->zoom/2 - lw/2,
                             py + (int)ed->zoom/2 - 7, 13, (Color){200,200,200,160});
                }
            }
        }
    }

    /* Grid lines */
    if (ed->zoom >= 10) {
        Color gl = (Color){60, 60, 80, 80};
        for (int cz = 0; cz <= ed->map.h; cz++) {
            int px, py;
            cell_to_screen(ed, 0, cz, &px, &py);
            DrawLine(px, py, px + (int)(ed->map.w * ed->zoom), py, gl);
        }
        for (int cx = 0; cx <= ed->map.w; cx++) {
            int px, py;
            cell_to_screen(ed, cx, 0, &px, &py);
            DrawLine(px, py, px, py + (int)(ed->map.h * ed->zoom), gl);
        }
    }

    /* Map border highlight */
    {
        int px, py;
        cell_to_screen(ed, 0, 0, &px, &py);
        DrawRectangleLines(px, py,
                           (int)(ed->map.w * ed->zoom),
                           (int)(ed->map.h * ed->zoom),
                           (Color){180, 180, 220, 180});
    }

    /* Spawn markers */
    for (int i = 0; i < ed->map.spawn_count; i++) {
        const EdSpawn* sp = &ed->map.spawns[i];
        int px, py;
        cell_to_screen(ed, sp->x, sp->z, &px, &py);
        int sz = (int)ed->zoom - 2;
        if (sz < 4) sz = 4;
        int cx2 = px + (int)ed->zoom / 2;
        int cy2 = py + (int)ed->zoom / 2;
        Color sc = spawn_color(sp->kind);

        /* Draw as a colored circle + letter */
        DrawCircle(cx2, cy2, (float)sz * 0.35f, (Color){sc.r, sc.g, sc.b, 180});
        if (ed->zoom >= 18) {
            char lbl[2] = { sp->kind[0], 0 };
            DrawText(lbl, cx2 - 4, cy2 - 7, 14, WHITE);
        }
    }

    /* Cursor highlight */
    {
        Vector2 m = GetMousePosition();
        int cx2, cz2;
        if (screen_to_cell(ed, (int)m.x, (int)m.y, &cx2, &cz2)) {
            int px, py;
            cell_to_screen(ed, cx2, cz2, &px, &py);
            DrawRectangleLines(px, py, (int)ed->zoom, (int)ed->zoom,
                               (Color){255, 220, 80, 200});
        }
    }
}

/* ------------------------------------------------------------------ status bar */

static void draw_statusbar(EditorState* ed) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    DrawRectangle(0, sh - 28, sw, 28, (Color){20, 20, 30, 255});
    DrawLine(0, sh - 28, sw, sh - 28, (Color){60, 60, 80, 255});

    Vector2 m = GetMousePosition();
    int cx, cz;
    char coord[64] = "";
    if (screen_to_cell(ed, (int)m.x, (int)m.y, &cx, &cz)) {
        snprintf(coord, sizeof(coord), "cell %d,%d", cx, cz);
    }

    char info[256];
    snprintf(info, sizeof(info), "%s  |  map %dx%d  |  zoom %.0fpx  |  spawns:%d  |  %s  |  ESC=menu  H=help",
             coord, ed->map.w, ed->map.h, ed->zoom, ed->map.spawn_count, ed->status);
    DrawText(info, 8, sh - 22, 14, (Color){160, 160, 180, 255});
}

/* ------------------------------------------------------------------ help overlay */

static void draw_help(void) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    int pw = 500, ph = 420;
    int px = sw/2 - pw/2, py = sh/2 - ph/2;
    DrawRectangle(px, py, pw, ph, (Color){15, 15, 25, 240});
    DrawRectangleLines(px, py, pw, ph, (Color){255, 220, 80, 200});
    DrawText("Level Editor — Keyboard Reference", px + 20, py + 16, 18, (Color){255, 220, 80, 255});

    const char* lines[] = {
        "P / V / E     Switch to Paint / Spawn / Erase tool",
        "LMB           Paint / place spawn / erase cell",
        "MMB drag      Pan the viewport",
        "Scroll        Zoom in / out",
        "Arrow keys    Pan (also W A S D)",
        "[ / ]         Cycle brush type",
        "Ctrl+S        Save (prompts name if untitled)",
        "N             New map (prompts size)",
        "O             Open map (type path)",
        "R             Resize map",
        "Del           Remove spawn under cursor",
        "Ctrl+Z        Undo last paint stroke",
        "H             Toggle this help",
        "ESC           Return to main menu",
        "",
        "Cell types:  # wall  . floor  * atrium  ^ vaulted",
        "             _ pit  - deep pit  1-4 platforms",
        "             e/w/n/s ramps  a/b ledges",
    };
    int n = (int)(sizeof(lines)/sizeof(lines[0]));
    for (int i = 0; i < n; i++)
        DrawText(lines[i], px + 20, py + 50 + i * 20, 15, (Color){200, 200, 220, 255});
}

/* ------------------------------------------------------------------ undo */

#define UNDO_MAX 64
typedef struct { int x, z; char c; } UndoEntry;
static UndoEntry s_undo_buf[UNDO_MAX];
static int       s_undo_head = 0;
static int       s_undo_count = 0;
static bool      s_stroke_started = false;

static void undo_push(EditorMap* m, int x, int z) {
    /* Only record first change per cell per stroke */
    s_undo_buf[s_undo_head % UNDO_MAX] = (UndoEntry){ x, z, m->cells[z][x] };
    s_undo_head++;
    if (s_undo_count < UNDO_MAX) s_undo_count++;
}

static void undo_apply(EditorMap* m) {
    if (s_undo_count == 0) return;
    s_undo_head = (s_undo_head - 1 + UNDO_MAX) % UNDO_MAX;
    UndoEntry* e = &s_undo_buf[s_undo_head];
    m->cells[e->z][e->x] = e->c;
    s_undo_count--;
    m->dirty = true;
}

/* ------------------------------------------------------------------ resize / new prompts */

typedef enum { PROMPT_NONE, PROMPT_NEW, PROMPT_OPEN, PROMPT_RENAME } EdPrompt;

static EdPrompt s_prompt = PROMPT_NONE;
static char     s_prompt_buf[256];
static int      s_prompt_len = 0;
static bool     s_save_after_rename = false;

static void draw_prompt(EditorState* ed, const char* title) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();
    int pw = 480, ph = 110;
    int px = sw/2 - pw/2, py = sh/2 - ph/2;
    DrawRectangle(px, py, pw, ph, (Color){20,20,35,245});
    DrawRectangleLines(px, py, pw, ph, (Color){255,220,80,200});
    DrawText(title, px + 16, py + 14, 18, WHITE);
    /* Input box */
    DrawRectangle(px + 16, py + 46, pw - 32, 36, (Color){30,30,45,255});
    DrawRectangleLines(px + 16, py + 46, pw - 32, 36, (Color){255,220,80,200});
    DrawText(s_prompt_buf, px + 24, py + 56, 20, WHITE);
    /* Blinking cursor */
    if ((int)(GetTime() * 2) % 2 == 0) {
        int cx = px + 24 + MeasureText(s_prompt_buf, 20);
        DrawRectangle(cx, py + 58, 2, 20, WHITE);
    }
    DrawText("[Enter] confirm  [Esc] cancel", px + 16, py + 88, 14, (Color){160,160,180,200});

    /* Text input handling */
    int ch;
    while ((ch = GetCharPressed()) != 0) {
        if (ch >= 32 && ch <= 126 && s_prompt_len < 255) {
            s_prompt_buf[s_prompt_len++] = (char)ch;
            s_prompt_buf[s_prompt_len] = '\0';
        }
    }
    if (IsKeyPressed(KEY_BACKSPACE) && s_prompt_len > 0)
        s_prompt_buf[--s_prompt_len] = '\0';

    if (IsKeyPressed(KEY_ESCAPE)) {
        s_prompt = PROMPT_NONE;
        s_save_after_rename = false;
    } else if (IsKeyPressed(KEY_ENTER)) {
        if (s_prompt == PROMPT_NEW) {
            int w = 24, h = 24;
            sscanf(s_prompt_buf, "%d %d", &w, &h);
            if (w < 4) w = 4;
            if (h < 4) h = 4;
            if (w > ED_MAX_DIM) w = ED_MAX_DIM;
            if (h > ED_MAX_DIM) h = ED_MAX_DIM;
            ed_new_map(&ed->map, w, h);
            snprintf(ed->status, sizeof(ed->status), "New map %dx%d", w, h);
        } else if (s_prompt == PROMPT_OPEN) {
            if (ed_load(&ed->map, s_prompt_buf)) {
                snprintf(ed->status, sizeof(ed->status), "Opened map (%dx%d)", ed->map.w, ed->map.h);
                ed->cam_x = 60.0f;
                ed->cam_z = 0.0f;
            } else {
                snprintf(ed->status, sizeof(ed->status), "Failed to open file");
            }
        } else if (s_prompt == PROMPT_RENAME) {
            /* Append .oasmap if the user didn't type it */
            size_t blen = strlen(s_prompt_buf);
            if (blen < 7 || strcmp(s_prompt_buf + blen - 7, ".oasmap") != 0) {
                strncat(s_prompt_buf, ".oasmap", sizeof(s_prompt_buf) - blen - 1);
            }
            strncpy(ed->map.filename, s_prompt_buf, sizeof(ed->map.filename) - 1);
            ed->map.filename[sizeof(ed->map.filename) - 1] = '\0';
            if (s_save_after_rename) {
                s_save_after_rename = false;
                if (ed_save(&ed->map))
                    snprintf(ed->status, sizeof(ed->status), "Saved (%dx%d, %d spawns)",
                             ed->map.w, ed->map.h, ed->map.spawn_count);
            } else {
                snprintf(ed->status, sizeof(ed->status), "Filename updated");
            }
        }
        s_prompt = PROMPT_NONE;
    }
}

/* ------------------------------------------------------------------ main update */

void editor_init(EditorState* ed) {
    memset(ed, 0, sizeof(*ed));
    ed->zoom = 28.0f;
    ed->cam_x = 60.0f;
    ed->cam_z = 0.0f;
    ed->tool = ED_TOOL_PAINT;
    ed->brush = '#';
    ed->spawn_kind = 0;
    ed->pickup_param = 2;   /* health */
    ed->show_help = false;
    ed_new_map(&ed->map, 24, 24);
    snprintf(ed->status, sizeof(ed->status), "New map. Press H for help.");
    s_undo_head = s_undo_count = 0;
    s_prompt = PROMPT_NONE;
}

void editor_update(EditorState* ed) {
    int sw = GetScreenWidth(), sh = GetScreenHeight();

    /* Background */
    DrawRectangleGradientV(0, 0, sw, sh, (Color){12, 12, 18, 255}, (Color){8, 8, 14, 255});

    /* Zoom — scroll wheel, clamped */
    float scroll = GetMouseWheelMove();
    if (scroll != 0.0f) {
        /* Zoom toward cursor */
        Vector2 m = GetMousePosition();
        float old_zoom = ed->zoom;
        ed->zoom *= (scroll > 0) ? 1.15f : (1.0f / 1.15f);
        if (ed->zoom < 6.0f)  ed->zoom = 6.0f;
        if (ed->zoom > 80.0f) ed->zoom = 80.0f;
        float scale = ed->zoom / old_zoom;
        ed->cam_x = m.x - (m.x - ed->cam_x) * scale;
        ed->cam_z = m.y - (m.y - ed->cam_z) * scale;
    }

    /* Pan — middle mouse drag */
    static Vector2 s_pan_start = {0};
    static float   s_pan_cam_x = 0, s_pan_cam_z = 0;
    if (IsMouseButtonPressed(MOUSE_BUTTON_MIDDLE)) {
        s_pan_start = GetMousePosition();
        s_pan_cam_x = ed->cam_x;
        s_pan_cam_z = ed->cam_z;
    }
    if (IsMouseButtonDown(MOUSE_BUTTON_MIDDLE)) {
        Vector2 m = GetMousePosition();
        ed->cam_x = s_pan_cam_x + (m.x - s_pan_start.x);
        ed->cam_z = s_pan_cam_z + (m.y - s_pan_start.y);
    }

    /* Pan — arrow keys / WASD */
    float pan_speed = 200.0f * GetFrameTime();
    if (IsKeyDown(KEY_LEFT)  || IsKeyDown(KEY_A)) ed->cam_x += pan_speed;
    if (IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D)) ed->cam_x -= pan_speed;
    if (IsKeyDown(KEY_UP)    || IsKeyDown(KEY_W)) ed->cam_z += pan_speed;
    if (IsKeyDown(KEY_DOWN)  || IsKeyDown(KEY_S)) ed->cam_z -= pan_speed;

    /* Keyboard shortcuts (not while prompting) */
    if (s_prompt == PROMPT_NONE) {
        if (IsKeyPressed(KEY_P)) ed->tool = ED_TOOL_PAINT;
        if (IsKeyPressed(KEY_V)) ed->tool = ED_TOOL_SPAWN;
        if (IsKeyPressed(KEY_E)) ed->tool = ED_TOOL_ERASE;
        if (IsKeyPressed(KEY_H)) ed->show_help = !ed->show_help;

        /* Cycle brush with [ ] */
        if (IsKeyPressed(KEY_LEFT_BRACKET)) {
            for (int i = 0; i < BRUSH_COUNT; i++) {
                if (BRUSHES[i].c == ed->brush) {
                    ed->brush = BRUSHES[(i - 1 + BRUSH_COUNT) % BRUSH_COUNT].c;
                    break;
                }
            }
        }
        if (IsKeyPressed(KEY_RIGHT_BRACKET)) {
            for (int i = 0; i < BRUSH_COUNT; i++) {
                if (BRUSHES[i].c == ed->brush) {
                    ed->brush = BRUSHES[(i + 1) % BRUSH_COUNT].c;
                    break;
                }
            }
        }

        /* Save — Ctrl+S. If the filename is still the default placeholder, prompt
         * for a name first; confirming the rename prompt will trigger the save. */
        if (IsKeyPressed(KEY_S) && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))) {
            if (strstr(ed->map.filename, "untitled")) {
                s_prompt = PROMPT_RENAME;
                strcpy(s_prompt_buf, "assets/maps/");
                s_prompt_len = (int)strlen(s_prompt_buf);
                s_save_after_rename = true;
            } else {
                if (ed_save(&ed->map))
                    snprintf(ed->status, sizeof(ed->status), "Saved (%dx%d, %d spawns)",
                             ed->map.w, ed->map.h, ed->map.spawn_count);
            }
        }

        /* New map */
        if (IsKeyPressed(KEY_N)) {
            s_prompt = PROMPT_NEW;
            strcpy(s_prompt_buf, "24 24");
            s_prompt_len = (int)strlen(s_prompt_buf);
        }
        /* Open */
        if (IsKeyPressed(KEY_O)) {
            s_prompt = PROMPT_OPEN;
            strcpy(s_prompt_buf, "assets/maps/");
            s_prompt_len = (int)strlen(s_prompt_buf);
        }
        /* Rename filename */
        if (IsKeyPressed(KEY_R)) {
            s_prompt = PROMPT_RENAME;
            strncpy(s_prompt_buf, ed->map.filename, sizeof(s_prompt_buf) - 1);
            s_prompt_buf[sizeof(s_prompt_buf) - 1] = '\0';
            s_prompt_len = (int)strlen(s_prompt_buf);
        }

        /* Undo Ctrl+Z */
        if (IsKeyPressed(KEY_Z) && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))) {
            undo_apply(&ed->map);
            snprintf(ed->status, sizeof(ed->status), "Undo");
        }

        /* Delete spawn under cursor */
        if (IsKeyPressed(KEY_DELETE) || IsKeyPressed(KEY_BACKSPACE)) {
            Vector2 m = GetMousePosition();
            int cx, cz;
            if (screen_to_cell(ed, (int)m.x, (int)m.y, &cx, &cz)) {
                int removed = 0;
                int w = 0;
                for (int i = 0; i < ed->map.spawn_count; i++) {
                    if (ed->map.spawns[i].x == cx && ed->map.spawns[i].z == cz) {
                        removed++;
                    } else {
                        ed->map.spawns[w++] = ed->map.spawns[i];
                    }
                }
                ed->map.spawn_count = w;
                if (removed) {
                    ed->map.dirty = true;
                    snprintf(ed->status, sizeof(ed->status), "Removed %d spawn(s)", removed);
                }
            }
        }
    }

    /* Painting (left-click in grid) */
    if (s_prompt == PROMPT_NONE && !ed->show_help) {
        Vector2 m = GetMousePosition();
        if (m.y > 60) {  /* below toolbar */
            bool lmb = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
            bool lmb_press = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
            if (!lmb) s_stroke_started = false;

            int cx, cz;
            if (screen_to_cell(ed, (int)m.x, (int)m.y, &cx, &cz)) {
                if (ed->tool == ED_TOOL_PAINT && lmb) {
                    if (!s_stroke_started) s_stroke_started = true;
                    if (ed->map.cells[cz][cx] != ed->brush) {
                        undo_push(&ed->map, cx, cz);
                        ed->map.cells[cz][cx] = ed->brush;
                        ed->map.dirty = true;
                    }
                } else if (ed->tool == ED_TOOL_ERASE && lmb) {
                    if (ed->map.cells[cz][cx] != '.') {
                        undo_push(&ed->map, cx, cz);
                        ed->map.cells[cz][cx] = '.';
                        ed->map.dirty = true;
                    }
                } else if (ed->tool == ED_TOOL_SPAWN && lmb_press) {
                    if (ed->map.spawn_count < ED_MAX_SPAWNS) {
                        EdSpawn* sp = &ed->map.spawns[ed->map.spawn_count++];
                        strncpy(sp->kind, SPAWN_KINDS[ed->spawn_kind].kind, sizeof(sp->kind)-1);
                        sp->x = cx; sp->z = cz;
                        sp->yaw = 0.0f;
                        sp->param = (ed->spawn_kind == 1) ? ed->pickup_param : 0;
                        ed->map.dirty = true;
                        snprintf(ed->status, sizeof(ed->status),
                                 "Placed %s at %d,%d", sp->kind, cx, cz);
                    }
                }
            }
        }
    }

    /* Draw */
    draw_grid(ed);
    draw_toolbar(ed);
    draw_statusbar(ed);

    if (ed->show_help) draw_help();
    if (s_prompt == PROMPT_NEW)    draw_prompt(ed, "New map — enter width height (e.g. 32 32):");
    if (s_prompt == PROMPT_OPEN)   draw_prompt(ed, "Open map — enter file path:");
    if (s_prompt == PROMPT_RENAME) draw_prompt(ed, "Save filename:");

    /* ESC: close (unless prompt is open) */
    if (s_prompt == PROMPT_NONE && !ed->show_help && IsKeyPressed(KEY_ESCAPE)) {
        editor_close(ed);
    }
}
