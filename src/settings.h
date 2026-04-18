#ifndef OAS_SETTINGS_H
#define OAS_SETTINGS_H

#include "common.h"

typedef struct OasSettings {
    float mouse_sensitivity;   /* 0.1 .. 3.0, default 1.0 */
    float fov;                 /* degrees, 70-110, default 90 */
    bool  invert_mouse_y;
    int   master_volume;       /* 0-100 */
    char  player_name[24];     /* display name in-game */
} OasSettings;

extern OasSettings g_settings;

void settings_load(void);          /* loads from oas.cfg or sets defaults */
void settings_save(void);          /* writes oas.cfg */
void settings_reset_defaults(void);

#endif
