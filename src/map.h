#ifndef OAS_MAP_H
#define OAS_MAP_H

#include "common.h"

typedef struct Game Game;

typedef struct Cell {
    float floor_h;
    float ceil_h;
    uint8_t wall_tex;
    uint8_t floor_tex;
    uint8_t ceil_tex;
    uint8_t flags;       /* 0x1 solid */
} Cell;

typedef struct MapEntitySpawn {
    uint8_t type;
    Vector3 pos;
    float   yaw;
    uint8_t team;
    uint8_t param;
} MapEntitySpawn;

typedef struct Map {
    int w, h;
    float cell_size;
    Cell* cells;
    MapEntitySpawn* spawns;
    int spawn_count;
    char name[64];
} Map;

Map*   map_load(const char* name);
void   map_free(Map* m);
void   map_spawn_entities(const Map* m, Game* g);
Vector3 map_resolve_move(const Map* m, Vector3 from, Vector3 to,
                         float radius, float height,
                         Vector3* vel, uint16_t* flags);
float  map_trace(const Map* m, Vector3 origin, Vector3 dir, float maxdist);
bool   map_cell_solid(const Map* m, int x, int z);
Cell*  map_cell_at(const Map* m, int x, int z);
/* BFS grid pathfinding. Fills out_path with world-space cell-centre waypoints.
 * Returns waypoint count (0 = unreachable, 1 = straight-line fallback). */
int    map_find_path(const Map* m, Vector3 from, Vector3 to,
                     Vector3* out_path, int max_wp);

#endif
