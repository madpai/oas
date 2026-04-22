#define _POSIX_C_SOURCE 200809L

/* raylib + Windows API have colliding function names (CloseWindow, ShowCursor,
 * DrawText, etc.). On Windows we rename the Win32 versions before any header
 * declares them, so raylib's versions win. enet pulls in windows.h so we must
 * do this before including enet. */
#ifdef _WIN32
#define CloseWindow    Win32CloseWindow
#define ShowCursor     Win32ShowCursor
#define DrawText       Win32DrawText
#define DrawTextEx     Win32DrawTextEx
#define PlaySound      Win32PlaySound
#define LoadImage      Win32LoadImage
#define LoadImageA     Win32LoadImageA
#define Rectangle      Win32Rectangle
#endif

#ifdef OAS_WITH_ENET
#include <enet/enet.h>
#endif

#ifdef _WIN32
/* Now release the names so raylib's declarations can use them */
#undef CloseWindow
#undef ShowCursor
#undef DrawText
#undef DrawTextEx
#undef PlaySound
#undef LoadImage
#undef LoadImageA
#undef Rectangle
#endif

#include "net.h"
#include "log.h"
#include "game.h"
#include "settings.h"

#include <string.h>

#ifdef OAS_WITH_ENET

enum {
    MSG_HELLO = 1, MSG_WELCOME = 2, MSG_CMD = 3, MSG_SNAPSHOT = 4, MSG_BYE = 7,
    MSG_CHAT = 8,       /* server <-> client: chat message */
    MSG_NAME = 9,       /* client -> server: request name change */
    MSG_NAMES = 10      /* server -> all clients: full roster of names+teams */
};

#define OAS_CHAN_RELIABLE 0
#define OAS_CHAN_STATE    1

typedef struct {
    ENetHost* host;
    ENetPeer* peers[OAS_MAX_PLAYERS];
    bool      started;
} NetServer;

typedef struct {
    ENetHost* host;
    ENetPeer* peer;
    bool      connected;
    int       assigned_slot;
} NetClient;

static NetServer g_srv;
static NetClient g_cli;
static bool g_enet_inited = false;

static bool enet_ensure(void) {
    if (g_enet_inited) return true;
    if (enet_initialize() != 0) {
        LOG_W("[net] enet_initialize failed");
        return false;
    }
    g_enet_inited = true;
    atexit(enet_deinitialize);
    return true;
}

typedef struct { uint8_t* p; uint8_t* end; } W;
typedef struct { const uint8_t* p; const uint8_t* end; } R;

static void w_u8 (W* w, uint8_t  v) { if (w->p < w->end) *w->p++ = v; }
static void w_u16(W* w, uint16_t v) { w_u8(w, v & 0xFF); w_u8(w, (v >> 8) & 0xFF); }
static void w_u32(W* w, uint32_t v) { w_u16(w, v & 0xFFFF); w_u16(w, (v >> 16) & 0xFFFF); }
static void w_f32(W* w, float    v) { union { float f; uint32_t u; } u; u.f = v; w_u32(w, u.u); }
static void w_v3 (W* w, Vector3  v) { w_f32(w, v.x); w_f32(w, v.y); w_f32(w, v.z); }
static void w_str(W* w, const char* s) {
    uint8_t n = (uint8_t)strnlen(s, 255);
    w_u8(w, n); for (int i = 0; i < n; i++) w_u8(w, s[i]);
}

static uint8_t  r_u8 (R* r) { return (r->p < r->end) ? *r->p++ : 0; }
static uint16_t r_u16(R* r) { uint16_t lo = r_u8(r), hi = r_u8(r); return (uint16_t)(lo | (hi << 8)); }
static uint32_t r_u32(R* r) { uint32_t lo = r_u16(r), hi = r_u16(r); return lo | (hi << 16); }
static float    r_f32(R* r) { union { uint32_t u; float f; } u; u.u = r_u32(r); return u.f; }
static Vector3  r_v3 (R* r) { Vector3 v; v.x = r_f32(r); v.y = r_f32(r); v.z = r_f32(r); return v; }
static void     r_str(R* r, char* out, size_t outsz) {
    uint8_t n = r_u8(r);
    size_t take = n < outsz - 1 ? n : outsz - 1;
    for (size_t i = 0; i < take; i++) out[i] = (char)r_u8(r);
    out[take] = 0;
    for (size_t i = take; i < n; i++) r_u8(r);
}

bool net_available(void) { return true; }
bool net_client_connected(void) { return g_cli.connected; }

bool net_server_start(Game* g, uint16_t port) {
    if (!enet_ensure()) return false;
    ENetAddress addr = { .host = ENET_HOST_ANY, .port = port };
    g_srv.host = enet_host_create(&addr, OAS_MAX_PLAYERS, 2, 0, 0);
    if (!g_srv.host) {
        LOG_W("[net] server failed to bind port %u", port);
        return false;
    }
    memset(g_srv.peers, 0, sizeof(g_srv.peers));
    g_srv.started = true;
    g->is_host = true;
    LOG_I("[net] server listening on :%u", port);
    return true;
}

void net_server_stop(Game* g) {
    if (!g_srv.started) return;
    enet_host_destroy(g_srv.host);
    memset(&g_srv, 0, sizeof(g_srv));
    g->is_host = false;
}

static void srv_send_welcome(Game* g, ENetPeer* peer, int slot) {
    uint8_t buf[128]; W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_WELCOME);
    w_u8(&w, (uint8_t)slot);
    w_str(&w, g->map_name);
    w_u8(&w, (uint8_t)g->mode);
    ENetPacket* pk = enet_packet_create(buf, w.p - buf, ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(peer, OAS_CHAN_RELIABLE, pk);
}

/* Server → all clients: broadcast the current roster (names + teams). */
static void srv_broadcast_names(Game* g) {
    if (!g_srv.started) return;
    static uint8_t buf[4096];
    W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_NAMES);
    /* Count connected */
    uint8_t n = 0;
    for (int i = 0; i < OAS_MAX_PLAYERS; i++) if (g->player_connected[i]) n++;
    w_u8(&w, n);
    for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
        if (!g->player_connected[i]) continue;
        w_u8(&w, (uint8_t)i);
        w_u8(&w, g->player_teams[i]);
        w_str(&w, g->player_names[i]);
    }
    ENetPacket* pk = enet_packet_create(buf, w.p - buf, ENET_PACKET_FLAG_RELIABLE);
    enet_host_broadcast(g_srv.host, OAS_CHAN_RELIABLE, pk);
}

/* Server → clients: broadcast a chat message. If team_only, only send to
 * players on the same team as the sender. */
static void srv_broadcast_chat(Game* g, int sender_slot, bool team_only,
                               const char* text) {
    if (!g_srv.started || !text) return;
    uint8_t sender_team = (sender_slot >= 0 && sender_slot < OAS_MAX_PLAYERS)
        ? g->player_teams[sender_slot] : 0;
    uint8_t buf[256];
    W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_CHAT);
    w_u8(&w, (uint8_t)sender_slot);
    w_u8(&w, team_only ? 1 : 0);
    w_u8(&w, sender_team);
    w_str(&w, text);
    size_t len = w.p - buf;

    if (!team_only) {
        ENetPacket* pk = enet_packet_create(buf, len, ENET_PACKET_FLAG_RELIABLE);
        enet_host_broadcast(g_srv.host, OAS_CHAN_RELIABLE, pk);
    } else {
        /* Send only to peers whose slot is on sender's team */
        for (int i = 0; i < OAS_MAX_PLAYERS; i++) {
            if (!g_srv.peers[i]) continue;
            if (g->player_teams[i] != sender_team) continue;
            ENetPacket* pk = enet_packet_create(buf, len, ENET_PACKET_FLAG_RELIABLE);
            enet_peer_send(g_srv.peers[i], OAS_CHAN_RELIABLE, pk);
        }
    }
    /* Also echo into the server's own game state (for listen-server hosts) */
    if (g->is_host) {
        const char* name = (sender_slot >= 0 && sender_slot < OAS_MAX_PLAYERS)
            ? g->player_names[sender_slot] : "?";
        /* Skip the local echo when sender IS the local host player,
         * because main.c already pushed it. */
        if (sender_slot != g->local_player_slot) {
            game_chat_push(g, name, sender_team, text);
        }
    }
}

void net_server_poll(Game* g) {
    if (!g_srv.started) return;
    ENetEvent ev;
    while (enet_host_service(g_srv.host, &ev, 0) > 0) {
        switch (ev.type) {
            case ENET_EVENT_TYPE_CONNECT: {
                /* Let game_add_player pick a free slot (skipping bots).
                 * Use that same slot as the peer index so the client's
                 * WELCOME message points to the actual player entity. */
                char tmp[32]; snprintf(tmp, sizeof(tmp), "Player");
                int slot = game_add_player(g, tmp);
                if (slot < 0 || slot >= OAS_MAX_PLAYERS) {
                    enet_peer_disconnect(ev.peer, 0);
                    break;
                }
                g_srv.peers[slot] = ev.peer;
                ev.peer->data = (void*)(intptr_t)slot;
                /* Rename with final slot number */
                snprintf(g->player_names[slot], sizeof(g->player_names[slot]),
                         "Player%d", slot + 1);
                srv_send_welcome(g, ev.peer, slot);
                srv_broadcast_names(g);   /* sync new roster to everyone */
                LOG_I("[net] client connected, slot=%d", slot);
                break;
            }
            case ENET_EVENT_TYPE_RECEIVE: {
                int slot = (int)(intptr_t)ev.peer->data;
                R r = { ev.packet->data, ev.packet->data + ev.packet->dataLength };
                uint8_t msg = r_u8(&r);
                if (msg == MSG_HELLO) {
                    char name[32];
                    r_str(&r, name, sizeof(name));
                    uint32_t proto = r_u32(&r);
                    if (proto != OAS_PROTOCOL_VERSION) {
                        enet_peer_disconnect(ev.peer, 0);
                    } else {
                        strncpy(g->player_names[slot], name, 31);
                        g->player_names[slot][31] = '\0';
                        /* Let everyone know the new name */
                        srv_broadcast_names(g);
                    }
                } else if (msg == MSG_CHAT) {
                    uint8_t team_only = r_u8(&r);
                    char text[160];
                    r_str(&r, text, sizeof(text));
                    /* Sanitize: strip non-printable */
                    for (int i = 0; text[i]; i++) {
                        if ((unsigned char)text[i] < 32) text[i] = ' ';
                    }
                    srv_broadcast_chat(g, slot, team_only != 0, text);
                } else if (msg == MSG_CMD) {
                    OasCmd c;
                    c.tick    = r_u32(&r);
                    c.forward = r_f32(&r);
                    c.strafe  = r_f32(&r);
                    c.yaw     = r_f32(&r);
                    c.pitch   = r_f32(&r);
                    c.buttons = r_u16(&r);
                    c.weapon_select = r_u8(&r);
                    game_apply_cmd(g, slot, &c);
                } else if (msg == MSG_BYE) {
                    enet_peer_disconnect(ev.peer, 0);
                }
                enet_packet_destroy(ev.packet);
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT: {
                int slot = (int)(intptr_t)ev.peer->data;
                g_srv.peers[slot] = NULL;
                game_remove_player(g, slot);
                srv_broadcast_names(g);
                LOG_I("[net] client slot=%d disconnected", slot);
                break;
            }
            default: break;
        }
    }
}

void net_server_broadcast(Game* g) {
    if (!g_srv.started) return;
    static uint32_t last_snap_tick = 0;
    if (g->tick - last_snap_tick < (uint32_t)(OAS_TICK_HZ / OAS_SNAPSHOT_HZ)) return;
    last_snap_tick = g->tick;

    static uint8_t buf[32768];
    W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_SNAPSHOT);
    w_u32(&w, g->tick);

    uint16_t n = 0;
    for (int i = 0; i < g->ent_count; i++) if (g->ents[i].active) n++;
    w_u16(&w, n);

    for (int i = 0; i < g->ent_count; i++) {
        OasEntity* e = &g->ents[i];
        if (!e->active) continue;
        w_u16(&w, e->id);
        w_u8 (&w, e->type);
        w_u8 (&w, e->owner);
        w_u8 (&w, e->weapon);
        w_u8 (&w, e->team);
        w_v3 (&w, e->pos);
        w_v3 (&w, e->vel);
        w_f32(&w, e->yaw);
        w_f32(&w, e->pitch);
        w_u16(&w, (uint16_t)e->health);
        w_u16(&w, (uint16_t)e->armor);
        w_u16(&w, e->flags);
    }

    ENetPacket* pk = enet_packet_create(buf, w.p - buf, 0);
    enet_host_broadcast(g_srv.host, OAS_CHAN_STATE, pk);
}

bool net_client_connect(Game* g, const char* host, uint16_t port) {
    (void)g;
    if (!enet_ensure()) return false;
    g_cli.host = enet_host_create(NULL, 1, 2, 0, 0);
    if (!g_cli.host) return false;
    ENetAddress addr = {0};
    enet_address_set_host(&addr, host);
    addr.port = port;
    g_cli.peer = enet_host_connect(g_cli.host, &addr, 2, 0);
    if (!g_cli.peer) return false;
    uint8_t buf[96]; W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_HELLO);
    w_str(&w, g_settings.player_name[0] ? g_settings.player_name : "Player");
    w_u32(&w, OAS_PROTOCOL_VERSION);
    ENetPacket* pk = enet_packet_create(buf, w.p - buf, ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(g_cli.peer, OAS_CHAN_RELIABLE, pk);
    LOG_I("[net] connecting to %s:%u", host, port);
    return true;
}

void net_client_disconnect(Game* g) {
    (void)g;
    if (g_cli.peer) enet_peer_disconnect(g_cli.peer, 0);
    if (g_cli.host) {
        /* Drain for clean disconnect */
        ENetEvent ev;
        for (int i = 0; i < 30; i++) {
            if (enet_host_service(g_cli.host, &ev, 10) > 0) {
                if (ev.type == ENET_EVENT_TYPE_DISCONNECT) break;
                if (ev.type == ENET_EVENT_TYPE_RECEIVE) enet_packet_destroy(ev.packet);
            }
        }
        enet_host_destroy(g_cli.host);
    }
    memset(&g_cli, 0, sizeof(g_cli));
}

void net_client_send_cmd(Game* g) {
    if (!g_cli.peer || !g_cli.connected) return;
    uint8_t buf[64]; W w = { buf, buf + sizeof(buf) };
    w_u8 (&w, MSG_CMD);
    w_u32(&w, g->local_cmd.tick);
    w_f32(&w, g->local_cmd.forward);
    w_f32(&w, g->local_cmd.strafe);
    w_f32(&w, g->local_cmd.yaw);
    w_f32(&w, g->local_cmd.pitch);
    w_u16(&w, g->local_cmd.buttons);
    w_u8 (&w, g->local_cmd.weapon_select);
    ENetPacket* pk = enet_packet_create(buf, w.p - buf, 0);
    enet_peer_send(g_cli.peer, OAS_CHAN_STATE, pk);
}

void net_client_send_chat(Game* g, bool team_only, const char* text) {
    (void)g;
    if (!g_cli.peer || !g_cli.connected || !text || !text[0]) return;
    uint8_t buf[256]; W w = { buf, buf + sizeof(buf) };
    w_u8(&w, MSG_CHAT);
    w_u8(&w, team_only ? 1 : 0);
    w_str(&w, text);
    ENetPacket* pk = enet_packet_create(buf, w.p - buf, ENET_PACKET_FLAG_RELIABLE);
    enet_peer_send(g_cli.peer, OAS_CHAN_RELIABLE, pk);
}

void net_client_poll(Game* g) {
    if (!g_cli.host) return;
    ENetEvent ev;
    while (enet_host_service(g_cli.host, &ev, 0) > 0) {
        switch (ev.type) {
            case ENET_EVENT_TYPE_CONNECT:
                g_cli.connected = true;
                LOG_I("[net] client connected");
                break;
            case ENET_EVENT_TYPE_RECEIVE: {
                R r = { ev.packet->data, ev.packet->data + ev.packet->dataLength };
                uint8_t msg = r_u8(&r);
                if (msg == MSG_WELCOME) {
                    g_cli.assigned_slot = r_u8(&r);
                    g->local_player_slot = g_cli.assigned_slot;
                    char mapname[64];
                    r_str(&r, mapname, sizeof(mapname));
                    g->mode = (OasGamemode)r_u8(&r);
                    if (!g->is_host) game_load_map(g, mapname);
                    /* Apply the user's configured name to our player slot.
                     * (TODO: in multiplayer, send this to server so other
                     * clients see the correct name in kill feed etc.) */
                    if (g->local_player_slot >= 0 && g->local_player_slot < OAS_MAX_PLAYERS) {
                        strncpy(g->player_names[g->local_player_slot],
                                g_settings.player_name,
                                sizeof(g->player_names[0]) - 1);
                        g->player_names[g->local_player_slot]
                            [sizeof(g->player_names[0]) - 1] = '\0';
                    }
                    LOG_I("[net] welcomed as slot %d on map %s", g_cli.assigned_slot, mapname);
                } else if (msg == MSG_SNAPSHOT) {
                    /* Listen-server hosts run the authoritative simulation
                     * directly — applying a stale snapshot would overwrite
                     * fresh game state (e.g. clear EF_DEAD the tick a player
                     * dies, causing a second kill event next tick). */
                    if (g->is_host) { enet_packet_destroy(ev.packet); break; }
                    uint32_t tick = r_u32(&r);
                    (void)tick;
                    uint16_t n = r_u16(&r);
                    for (uint16_t i = 0; i < n; i++) {
                        uint16_t id = r_u16(&r);
                        uint8_t type = r_u8(&r);
                        uint8_t owner = r_u8(&r);
                        uint8_t weapon = r_u8(&r);
                        uint8_t team = r_u8(&r);
                        Vector3 pos = r_v3(&r);
                        Vector3 vel = r_v3(&r);
                        float yaw = r_f32(&r);
                        float pitch = r_f32(&r);
                        int16_t health = (int16_t)r_u16(&r);
                        int16_t armor  = (int16_t)r_u16(&r);
                        uint16_t flags = r_u16(&r);
                        if (id >= OAS_MAX_ENTITIES) continue;
                        OasEntity* e = &g->ents[id];
                        if (e->type == ENT_PLAYER && e->owner == g->local_player_slot) {
                            e->health = health;
                            e->armor  = armor;
                            e->flags  = flags;
                        } else {
                            e->id = id;
                            e->type = type;
                            e->owner = owner;
                            e->weapon = weapon;
                            e->team = team;
                            e->pos = pos;
                            e->vel = vel;
                            e->yaw = yaw;
                            e->pitch = pitch;
                            e->health = health;
                            e->armor  = armor;
                            e->flags  = flags;
                            e->active = 1;
                            if ((int)id >= g->ent_count) g->ent_count = id + 1;
                        }
                    }
                } else if (msg == MSG_CHAT) {
                    uint8_t sender = r_u8(&r);
                    uint8_t team_only = r_u8(&r);
                    uint8_t sender_team = r_u8(&r);
                    char text[160];
                    r_str(&r, text, sizeof(text));
                    (void)team_only;
                    const char* name = (sender < OAS_MAX_PLAYERS &&
                                        g->player_names[sender][0])
                        ? g->player_names[sender] : "?";
                    game_chat_push(g, name, sender_team, text);
                } else if (msg == MSG_NAMES) {
                    uint8_t n = r_u8(&r);
                    for (uint8_t i = 0; i < n; i++) {
                        uint8_t slot = r_u8(&r);
                        uint8_t team = r_u8(&r);
                        char name[32];
                        r_str(&r, name, sizeof(name));
                        if (slot < OAS_MAX_PLAYERS) {
                            strncpy(g->player_names[slot], name,
                                    sizeof(g->player_names[0]) - 1);
                            g->player_names[slot]
                                [sizeof(g->player_names[0]) - 1] = '\0';
                            g->player_teams[slot] = team;
                            g->player_connected[slot] = true;
                        }
                    }
                }
                enet_packet_destroy(ev.packet);
                break;
            }
            case ENET_EVENT_TYPE_DISCONNECT:
                g_cli.connected = false;
                LOG_I("[net] client disconnected");
                break;
            default: break;
        }
    }
}

#else  /* No enet — single-machine-only fallback */

bool net_available(void) { return false; }
bool net_client_connected(void) { return true; }  /* we're always "connected" locally */
bool net_server_start(Game* g, uint16_t port) { (void)port; g->is_host = true; return true; }
void net_server_stop(Game* g) { g->is_host = false; }
void net_server_poll(Game* g) { (void)g; }
void net_server_broadcast(Game* g) { (void)g; }
bool net_client_connect(Game* g, const char* host, uint16_t port) { (void)g; (void)host; (void)port; return true; }
void net_client_disconnect(Game* g) { (void)g; }
void net_client_poll(Game* g) { (void)g; }
void net_client_send_cmd(Game* g) { (void)g; }
void net_client_send_chat(Game* g, bool team_only, const char* text) { (void)g; (void)team_only; (void)text; }

#endif
