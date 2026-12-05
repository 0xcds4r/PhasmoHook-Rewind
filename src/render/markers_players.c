#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/bridge.h"
#include "phasmohook/font.h"
#include "phasmohook/render.h"
#include "render_internal.h"
#include "skeleton.h"

#define PLAYER_BONE_MAX 84
#define PLAYER_TILE_MAX 2600
#define PLAYER_NAME_TILES 6000

int rasterize_player_skeleton(uint32_t screen_width, uint32_t screen_height, int *xs,
                              int *ys, int *sizes, int *out_count) {
    if (!g_panel_visible || !g_players_esp) {
        return 0;
    }
    if (g_state_phase != 2 && g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    static float world[PLAYER_BONE_MAX * 6];
    unsigned generation = 0;
    const int pairs = bridge_cached_player_bones(world, PLAYER_BONE_MAX, &generation);
    if (pairs <= 0) {
        return 0;
    }
    static float segments[PLAYER_BONE_MAX][4];
    const int count = bridge_project_bones(world, pairs, &segments[0][0], PLAYER_BONE_MAX,
                                           (float)screen_width, (float)screen_height);
    const uint8_t r = 90;
    const uint8_t g = 170;
    const uint8_t b = 255;
    int tiles = 0;
    for (int i = 0; i < count && tiles < PLAYER_TILE_MAX; ++i) {
        const float x0f = segments[i][0];
        const float y0f = segments[i][1];
        const float x1f = segments[i][2];
        const float y1f = segments[i][3];
        if (!(x0f == x0f) || !(y0f == y0f) || !(x1f == x1f) || !(y1f == y1f) ||
            x0f < -10000.0f || x0f > 10000.0f || y0f < -10000.0f || y0f > 10000.0f ||
            x1f < -10000.0f || x1f > 10000.0f || y1f < -10000.0f || y1f > 10000.0f) {
            continue;
        }
        const float dx = x1f - x0f;
        const float dy = y1f - y0f;
        const float length = sqrtf(dx * dx + dy * dy);
        if (!(length == length) || length > 5000.0f) {
            continue;
        }
        int steps = (int)(length / (float)BONE_STEP);
        if (steps < 1) {
            steps = 1;
        }
        if (steps > 1200) {
            steps = 1200;
        }
        for (int step = 1; step < steps; ++step) {
            const float t = (float)step / (float)steps;
            add_bone_tile(xs, ys, sizes, &tiles, PLAYER_TILE_MAX, (int)(x0f + dx * t),
                          (int)(y0f + dy * t), BONE_LINE, r, g, b, screen_width, screen_height);
        }
        add_bone_tile(xs, ys, sizes, &tiles, PLAYER_TILE_MAX, (int)x0f, (int)y0f, BONE_JOINT, r, g,
                      b, screen_width, screen_height);
        add_bone_tile(xs, ys, sizes, &tiles, PLAYER_TILE_MAX, (int)x1f, (int)y1f, BONE_JOINT, r, g,
                      b, screen_width, screen_height);
    }
    *out_count = tiles;
    return tiles;
}

// Nicknames above remote players' heads.


int rasterize_player_names(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                           int *sizes, int *out_count) {
    if (!g_panel_visible || !g_players_esp) {
        return 0;
    }
    if (g_state_phase != 2 && g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    float entries[4 * 5];
    const int count = bridge_player_snapshot(entries, 4);
    if (count <= 0) {
        return 0;
    }
    char names[4][64];
    pthread_mutex_lock(&g_hud_mutex);
    memcpy(names, g_player_names, sizeof(names));
    pthread_mutex_unlock(&g_hud_mutex);
    int tiles = 0;
    for (int i = 0; i < count; ++i) {
        const float *entry = entries + i * 5;
        const int index = (int)entry[3];
        if (index < 0 || index >= 4 || names[index][0] == 0) {
            continue;
        }
        const float pair[6] = {entry[0], entry[1], entry[2], entry[0], entry[1], entry[2]};
        float segment[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (bridge_project_bones(pair, 1, segment, 1, (float)screen_width,
                                 (float)screen_height) != 1) {
            continue;
        }
        if (!(segment[0] == segment[0]) || !(segment[1] == segment[1])) {
            continue;
        }
        const int px = (int)segment[0];
        const int py = (int)segment[1] - font_height() - 6;
        if (px < 0 || py < 8 || px > (int)screen_width || py > (int)screen_height) {
            continue;
        }
        const int text_width = font_width(names[index]);
        const int text_x = px - text_width / 2;
        if (text_width > 0) {
            NameTiles sink = {xs, ys, sizes, &tiles, PLAYER_NAME_TILES, 0, 0, 0, screen_width,
                              screen_height};
            // Dark drop shadow first, then the bright text on top.
            sink.r = 6;
            sink.g = 9;
            sink.b = 13;
            font_emit_text(text_x + 1, py + 1, names[index], name_emit, &sink);
            sink.r = 200;
            sink.g = 225;
            sink.b = 255;
            font_emit_text(text_x, py, names[index], name_emit, &sink);
        } else {
            // No FreeType / no font: fall back to the bitmap font.
            marker_text(xs, ys, sizes, &tiles, PLAYER_NAME_TILES, text_x, py, names[index], 200,
                        225, 255, screen_width, screen_height);
        }
    }
    *out_count = tiles;
    return tiles;
}
