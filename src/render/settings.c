#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "render_internal.h"

// --- toggle state -----------------------------------------------------------

int g_panel_visible = 1;
volatile int g_esp = 1;
volatile int g_emf_visible = 1;
volatile int g_sprint = 0;
volatile int g_marker_visible = 1;
volatile int g_banner_visible = 1;
volatile int g_skeleton_glow = 1;
volatile int g_bone_highlight = 0;
volatile int g_cursed_highlight = 0;
volatile int g_fuse_highlight = 0;
volatile int g_players_esp = 0;
volatile int g_escape_boost = 0;
volatile int g_speed_enabled = 0;
float g_speed_value = 1.6f;

// --- persistent settings ---------------------------------------------------

int g_settings_dirty = 0;
static int g_settings_loaded = 0;
static double g_settings_saved_at = 0.0;

static void settings_path(char *out, size_t size) {
    const char *xdg = getenv("XDG_CONFIG_HOME");
    const char *home = getenv("HOME");
    if (xdg != NULL && xdg[0] != 0) {
        snprintf(out, size, "%s/PhasmoHook/overlay.conf", xdg);
    } else if (home != NULL && home[0] != 0) {
        snprintf(out, size, "%s/.config/PhasmoHook/overlay.conf", home);
    } else {
        snprintf(out, size, "/tmp/PhasmoHook-overlay.conf");
    }
}

static void settings_load(void) {
    char path[512];
    settings_path(path, sizeof(path));
    FILE *file = fopen(path, "r");
    if (file == NULL) {
        return;
    }
    char line[128];
    while (fgets(line, sizeof(line), file) != NULL) {
        char key[64];
        char value[64];
        if (sscanf(line, "%63[^=]=%63s", key, value) != 2) {
            continue;
        }
        const int on = strcmp(value, "1") == 0;
        if (strcmp(key, "panel") == 0) {
            g_panel_visible = on;
        } else if (strcmp(key, "skeleton") == 0) {
            g_esp = on;
        } else if (strcmp(key, "emf") == 0) {
            g_emf_visible = on;
        } else if (strcmp(key, "sprint") == 0) {
            g_sprint = on;
        } else if (strcmp(key, "arrow") == 0) {
            g_marker_visible = on;
        } else if (strcmp(key, "banner") == 0) {
            g_banner_visible = on;
        } else if (strcmp(key, "glow") == 0) {
            g_skeleton_glow = on;
        } else if (strcmp(key, "bone") == 0) {
            g_bone_highlight = on;
        } else if (strcmp(key, "cursed") == 0) {
            g_cursed_highlight = on;
        } else if (strcmp(key, "speed_on") == 0) {
            g_speed_enabled = on;
        } else if (strcmp(key, "escape") == 0) {
            g_escape_boost = on;

        } else if (strcmp(key, "speed") == 0) {
            const float value_speed = (float)atof(value);
            if (value_speed >= 0.5f && value_speed <= 5.0f) {
                g_speed_value = value_speed;
            }
        }
    }
    fclose(file);
}

static void settings_save(void) {
    char path[512];
    settings_path(path, sizeof(path));
    // Create the parent directory (ignoring "already exists").
    char directory[512];
    snprintf(directory, sizeof(directory), "%s", path);
    char *slash = strrchr(directory, '/');
    if (slash != NULL) {
        *slash = 0;
        char partial[512];
        snprintf(partial, sizeof(partial), "%s", directory);
        for (char *cursor = partial + 1; *cursor != 0; ++cursor) {
            if (*cursor != '/') {
                continue;
            }
            *cursor = 0;
            mkdir(partial, 0755);
            *cursor = '/';
        }
        mkdir(partial, 0755);
    }
    FILE *file = fopen(path, "w");
    if (file == NULL) {
        return;
    }
    fprintf(file, "panel=%d\nskeleton=%d\nemf=%d\nsprint=%d\narrow=%d\nbanner=%d\nglow=%d\n",
            g_panel_visible ? 1 : 0, g_esp ? 1 : 0, g_emf_visible ? 1 : 0, g_sprint ? 1 : 0,
            g_marker_visible ? 1 : 0, g_banner_visible ? 1 : 0, g_skeleton_glow ? 1 : 0);
    fprintf(file,
            "bone=%d\ncursed=%d\nspeed_on=%d\nspeed=%.2f\nescape=%d\n",
            g_bone_highlight ? 1 : 0, g_cursed_highlight ? 1 : 0, g_speed_enabled ? 1 : 0,
            (double)g_speed_value, g_escape_boost ? 1 : 0);
    fclose(file);
}

void settings_tick(void) {
    if (!g_settings_loaded) {
        g_settings_loaded = 1;
        settings_load();
        g_settings_dirty = 0;
        return;
    }
    if (g_settings_dirty && now_seconds() - g_settings_saved_at > 0.5) {
        g_settings_saved_at = now_seconds();
        g_settings_dirty = 0;
        settings_save();
    }
}
