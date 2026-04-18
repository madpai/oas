#include "map.h"
#include "log.h"
#include "game.h"

Cell* map_cell_at(const Map* m, int x, int z) {
    if (!m || x < 0 || z < 0 || x >= m->w || z >= m->h) return NULL;
    return &m->cells[z * m->w + x];
}

bool map_cell_solid(const Map* m, int x, int z) {
    Cell* c = map_cell_at(m, x, z);
    return c && (c->flags & 0x1);
}

Map* map_load(const char* name) {
    char path[256];
    snprintf(path, sizeof(path), "assets/maps/%s.oasmap", name);
    FILE* f = fopen(path, "r");
    if (!f) {
        LOG_W("[map] cannot open %s", path);
        return NULL;
    }

    Map* m = (Map*)calloc(1, sizeof(Map));
    strncpy(m->name, name, sizeof(m->name) - 1);
    m->cell_size = 2.0f;

    char line[512];
    int reading_grid = 0, grid_row = 0;
    int spawn_cap = 32;
    m->spawns = (MapEntitySpawn*)calloc(spawn_cap, sizeof(MapEntitySpawn));

    while (fgets(line, sizeof(line), f)) {
        /* Inside the grid block, every line is grid data (walls may start with #) */
        if (reading_grid && grid_row < m->h) {
            for (int x = 0; x < m->w && line[x] && line[x] != '\n' && line[x] != '\r'; x++) {
                Cell* c = map_cell_at(m, x, grid_row);
                if (!c) continue;
                char ch = line[x];
                c->floor_h = 0.0f;
                c->ceil_h  = 4.0f;
                c->wall_tex = 1; c->floor_tex = 2; c->ceil_tex = 3;
                switch (ch) {
                    case '#': c->flags |= 0x1; break;
                    case '.': break;
                    case '^': c->ceil_h = 6.0f; break;
                    case '_': c->floor_h = -1.0f; break;
                    /* Raised floors — lets you build platforms and stairs */
                    case '1': c->floor_h = 1.0f;  break;   /* low platform */
                    case '2': c->floor_h = 2.0f;  break;   /* mid platform */
                    case '3': c->floor_h = 3.0f;  break;   /* high platform */
                    case '4': c->floor_h = 4.0f;  break;   /* upper floor */
                    /* Lowered floors — pits */
                    case '-': c->floor_h = -2.0f; break;   /* deep pit */
                    /* Tall ceilings — vaulted spaces for rocket jumps */
                    case '*': c->ceil_h = 8.0f;  break;    /* atrium */
                    default: break;
                }
            }
            grid_row++;
            if (grid_row >= m->h) reading_grid = 0;
            continue;
        }
        /* Outside the grid, skip comments and blank lines */
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
        if (strncmp(line, "size ", 5) == 0) {
            sscanf(line + 5, "%d %d", &m->w, &m->h);
            m->cells = (Cell*)calloc(m->w * m->h, sizeof(Cell));
        } else if (strncmp(line, "cellsize ", 9) == 0) {
            sscanf(line + 9, "%f", &m->cell_size);
        } else if (strncmp(line, "grid", 4) == 0) {
            reading_grid = 1;
            grid_row = 0;
        } else if (strncmp(line, "spawn ", 6) == 0) {
            MapEntitySpawn sp = {0};
            char type_s[32];
            float x, z, yaw;
            int team = 0, param = 0;
            int n = sscanf(line + 6, "%31s %f %f %f %d %d",
                           type_s, &x, &z, &yaw, &team, &param);
            if (n < 4) continue;
            if      (strcmp(type_s, "player")     == 0) { sp.type = ENT_SPAWN; }
            else if (strcmp(type_s, "pickup")     == 0) { sp.type = ENT_PICKUP; }
            else if (strcmp(type_s, "flag_red")   == 0) { sp.type = ENT_FLAG; sp.team = 1; }
            else if (strcmp(type_s, "flag_blue")  == 0) { sp.type = ENT_FLAG; sp.team = 2; }
            else continue;
            sp.pos = (Vector3){x, 0, z};
            sp.yaw = yaw;
            sp.team = (uint8_t)team;
            sp.param = (uint8_t)param;
            if (m->spawn_count >= spawn_cap) {
                spawn_cap *= 2;
                m->spawns = (MapEntitySpawn*)realloc(m->spawns, spawn_cap * sizeof(MapEntitySpawn));
            }
            m->spawns[m->spawn_count++] = sp;
        }
    }
    fclose(f);
    LOG_I("[map] loaded %s: %dx%d, %d spawns", m->name, m->w, m->h, m->spawn_count);
    return m;
}

void map_free(Map* m) {
    if (!m) return;
    free(m->cells);
    free(m->spawns);
    free(m);
}

void map_spawn_entities(const Map* m, Game* g) {
    for (int i = 0; i < m->spawn_count; i++) {
        const MapEntitySpawn* sp = &m->spawns[i];
        for (int j = 0; j < OAS_MAX_ENTITIES; j++) {
            if (!g->ents[j].active) {
                OasEntity* e = &g->ents[j];
                uint16_t id = (uint16_t)j;
                memset(e, 0, sizeof(*e));
                e->id = id;
                e->type = sp->type;
                e->active = 1;
                e->pos = sp->pos;
                e->pos.y = 0.3f;
                e->yaw = sp->yaw;
                e->team = (sp->type == ENT_PICKUP) ? sp->param : sp->team;
                e->owner = 0xFF;
                /* If this is a CTF flag, register it in game state */
                if (sp->type == ENT_FLAG && (sp->team == 1 || sp->team == 2)) {
                    e->flags = EF_FLAG_AT_BASE;
                    g->flag_home[sp->team]     = e->pos;
                    g->flag_ent_slot[sp->team] = j;
                    g->flag_carrier[sp->team]  = -1;
                }
                if (j >= g->ent_count) g->ent_count = j + 1;
                break;
            }
        }
    }
}

Vector3 map_resolve_move(const Map* m, Vector3 from, Vector3 to,
                         float radius, float height,
                         Vector3* vel, uint16_t* flags) {
    (void)height;
    if (!m) return to;
    Vector3 pos = from;
    float cs = m->cell_size;

    /* X axis with radius check */
    Vector3 tryx = { to.x, pos.y, pos.z };
    {
        int gx = (int)((tryx.x + (vel->x > 0 ? radius : -radius)) / cs);
        int gz = (int)(tryx.z / cs);
        if (map_cell_solid(m, gx, gz)) {
            tryx.x = pos.x;
            vel->x = 0;
        }
    }
    pos.x = tryx.x;

    /* Z axis with radius check */
    Vector3 tryz = { pos.x, pos.y, to.z };
    {
        int gx = (int)(tryz.x / cs);
        int gz = (int)((tryz.z + (vel->z > 0 ? radius : -radius)) / cs);
        if (map_cell_solid(m, gx, gz)) {
            tryz.z = pos.z;
            vel->z = 0;
        }
    }
    pos.z = tryz.z;

    /* Y axis (gravity / floor / ceiling) */
    pos.y = to.y;
    int gx = (int)(pos.x / cs);
    int gz = (int)(pos.z / cs);
    Cell* c = map_cell_at(m, gx, gz);
    float floor = c ? c->floor_h : 0.0f;
    float ceil  = c ? c->ceil_h  : 4.0f;
    if (pos.y <= floor) {
        pos.y = floor;
        if (vel->y < 0) vel->y = 0;
        *flags |= EF_ON_GROUND;
    } else {
        *flags &= ~EF_ON_GROUND;
    }
    if (pos.y + OAS_PLAYER_HEIGHT > ceil) {
        pos.y = ceil - OAS_PLAYER_HEIGHT;
        if (vel->y > 0) vel->y = 0;
    }

    return pos;
}

float map_trace(const Map* m, Vector3 origin, Vector3 dir, float maxdist) {
    if (!m) return maxdist;
    float cs = m->cell_size;
    float x = origin.x / cs, z = origin.z / cs;
    float dx = dir.x, dz = dir.z;
    int cx = (int)x, cz = (int)z;
    int stepx = dx > 0 ? 1 : -1;
    int stepz = dz > 0 ? 1 : -1;
    float tmaxx = (fabsf(dx) < 1e-6f) ? 1e9f : ((stepx > 0 ? (cx + 1) - x : x - cx) / fabsf(dx)) * cs;
    float tmaxz = (fabsf(dz) < 1e-6f) ? 1e9f : ((stepz > 0 ? (cz + 1) - z : z - cz) / fabsf(dz)) * cs;
    float tdx = (fabsf(dx) < 1e-6f) ? 1e9f : cs / fabsf(dx);
    float tdz = (fabsf(dz) < 1e-6f) ? 1e9f : cs / fabsf(dz);

    float t = 0.0f;
    for (int i = 0; i < 256; i++) {
        if (map_cell_solid(m, cx, cz)) return t < maxdist ? t : maxdist;
        if (tmaxx < tmaxz) { t = tmaxx; tmaxx += tdx; cx += stepx; }
        else               { t = tmaxz; tmaxz += tdz; cz += stepz; }
        if (t > maxdist) return maxdist;
    }
    return maxdist;
}
