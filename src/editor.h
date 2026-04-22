#ifndef OAS_EDITOR_H
#define OAS_EDITOR_H

#include "common.h"

#define ED_MAX_DIM    64
#define ED_MAX_SPAWNS 128

typedef enum {
    ED_TOOL_PAINT,    /* left-click paints current cell type */
    ED_TOOL_SPAWN,    /* left-click places a spawn point */
    ED_TOOL_ERASE,    /* left-click sets cell to floor */
    ED_TOOL_COUNT
} EdTool;

typedef struct {
    char kind[16];   /* "player", "pickup", "flag_red", "flag_blue" */
    int  x, z;
    float yaw;
    int  param;      /* pickup kind for pickup spawns */
} EdSpawn;

typedef struct {
    int    w, h;
    float  cell_size;
    char   cells[ED_MAX_DIM][ED_MAX_DIM];   /* [z][x] — same chars as .oasmap */
    EdSpawn spawns[ED_MAX_SPAWNS];
    int    spawn_count;
    char   filename[256];
    bool   dirty;
} EditorMap;

typedef struct {
    EditorMap  map;

    /* Viewport: map coords at top-left of screen */
    float  cam_x, cam_z;   /* world units (map coords) */
    float  zoom;           /* pixels per cell */

    EdTool   tool;
    char     brush;        /* cell type char to paint */
    int      spawn_kind;   /* 0=player 1=pickup 2=flag_red 3=flag_blue */
    int      pickup_param; /* PICKUP_* for spawn_kind==1 */

    bool     show_help;
    char     status[128];  /* bottom status bar message */

    /* Filename input mode */
    bool     typing_name;
    char     name_buf[256];
    int      name_len;
} EditorState;

void editor_init   (EditorState* ed);
void editor_update (EditorState* ed);   /* call every frame; handles input + draws */
bool editor_active (void);              /* true while editor is running */
void editor_open   (EditorState* ed);
void editor_close  (EditorState* ed);

#endif
