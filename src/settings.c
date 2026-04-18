#include "settings.h"

OasSettings g_settings;

void settings_reset_defaults(void) {
    g_settings.mouse_sensitivity = 1.0f;
    g_settings.fov = 90.0f;
    g_settings.invert_mouse_y = false;
    g_settings.master_volume = 80;
    strncpy(g_settings.player_name, "Player", sizeof(g_settings.player_name) - 1);
    g_settings.player_name[sizeof(g_settings.player_name) - 1] = '\0';
}

void settings_load(void) {
    settings_reset_defaults();
    FILE* f = fopen("oas.cfg", "r");
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char key[64];
        float fv; int iv;
        /* player_name supports spaces — handled specially first */
        if (strncmp(line, "player_name =", 13) == 0 ||
            strncmp(line, "player_name=",  12) == 0) {
            const char* start = strchr(line, '=');
            if (start) {
                start++;
                while (*start == ' ' || *start == '\t') start++;
                int i = 0;
                while (*start && *start != '\n' && *start != '\r' &&
                       i < (int)sizeof(g_settings.player_name) - 1) {
                    g_settings.player_name[i++] = *start++;
                }
                g_settings.player_name[i] = '\0';
                /* Trim trailing whitespace */
                while (i > 0 && (g_settings.player_name[i-1] == ' ' ||
                                 g_settings.player_name[i-1] == '\t')) {
                    g_settings.player_name[--i] = '\0';
                }
            }
            continue;
        }
        if (sscanf(line, "%63s = %f", key, &fv) == 2) {
            if      (strcmp(key, "mouse_sensitivity") == 0) g_settings.mouse_sensitivity = fv;
            else if (strcmp(key, "fov")                == 0) g_settings.fov = fv;
        }
        if (sscanf(line, "%63s = %d", key, &iv) == 2) {
            if      (strcmp(key, "invert_mouse_y") == 0) g_settings.invert_mouse_y = (iv != 0);
            else if (strcmp(key, "master_volume")  == 0) g_settings.master_volume = iv;
        }
    }
    fclose(f);

    /* Clamp to sane ranges */
    g_settings.mouse_sensitivity = oas_clampf(g_settings.mouse_sensitivity, 0.1f, 3.0f);
    g_settings.fov = oas_clampf(g_settings.fov, 70.0f, 110.0f);
    if (g_settings.master_volume < 0)   g_settings.master_volume = 0;
    if (g_settings.master_volume > 100) g_settings.master_volume = 100;
    if (g_settings.player_name[0] == '\0') {
        strncpy(g_settings.player_name, "Player", sizeof(g_settings.player_name) - 1);
    }
}

void settings_save(void) {
    FILE* f = fopen("oas.cfg", "w");
    if (!f) return;
    fprintf(f, "# OpenArena Sandbox settings\n");
    fprintf(f, "# Edit manually or use the in-game Settings menu.\n\n");
    fprintf(f, "player_name = %s\n", g_settings.player_name);
    fprintf(f, "mouse_sensitivity = %.3f\n", g_settings.mouse_sensitivity);
    fprintf(f, "fov = %.1f\n", g_settings.fov);
    fprintf(f, "invert_mouse_y = %d\n", g_settings.invert_mouse_y ? 1 : 0);
    fprintf(f, "master_volume = %d\n", g_settings.master_volume);
    fclose(f);
}
