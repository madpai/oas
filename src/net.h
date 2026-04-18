#ifndef OAS_NET_H
#define OAS_NET_H

#include "common.h"

typedef struct Game Game;

bool net_server_start     (Game* g, uint16_t port);
void net_server_stop      (Game* g);
void net_server_poll      (Game* g);
void net_server_broadcast (Game* g);

bool net_client_connect   (Game* g, const char* host, uint16_t port);
void net_client_disconnect(Game* g);
void net_client_poll      (Game* g);
void net_client_send_cmd  (Game* g);
void net_client_send_chat (Game* g, bool team_only, const char* text);
bool net_client_connected (void);

bool net_available        (void);   /* true if enet was compiled in */

#endif
