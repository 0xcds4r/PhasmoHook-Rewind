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

// Bone evidence marker: a pulsing diamond over the spawned DNA evidence plus a
// label. The position is resolved by the main-thread bridge, never here.
int rasterize_bone_marker(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                          int *sizes, int *out_count) {
    if (!g_panel_visible || !g_bone_highlight) {
        return 0;
    }
    if (g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    float world[3] = {0.0f, 0.0f, 0.0f};
    if (!bridge_bone_snapshot(world)) {
        return 0;
    }
    const float pair[6] = {world[0], world[1], world[2], world[0], world[1], world[2]};
    float segment[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (bridge_project_bones(pair, 1, segment, 1, (float)screen_width, (float)screen_height) != 1) {
        return 0;
    }
    if (!(segment[0] == segment[0]) || !(segment[1] == segment[1])) {
        return 0;
    }
    const int point_x = (int)segment[0];
    const int point_y = (int)segment[1];
    if (point_x < 4 || point_y < 4 || point_x > (int)screen_width - 4 ||
        point_y > (int)screen_height - 4) {
        return 0;
    }
    const float pulse = 0.5f + 0.5f * sinf((float)now_seconds() * 4.0f);
    const int radius = 7 + (int)(3.0f * pulse);
    const uint8_t r = 255;
    const uint8_t g = (uint8_t)(170 + 50 * pulse);
    const uint8_t b = 70;
    int count = 0;
    marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, point_x, point_y - radius, point_x + radius,
                point_y, r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, point_x + radius, point_y, point_x,
                point_y + radius, r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, point_x, point_y + radius,
                point_x - radius, point_y, r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, point_x - radius, point_y, point_x,
                point_y - radius, r, g, b, screen_width, screen_height);
    marker_text(xs, ys, sizes, &count, MARKER_MAX_TILES, point_x - 16, point_y + radius + 5,
                "BONE", 255, 210, 120, screen_width, screen_height);
    *out_count = count;
    return count;
}

// Cursed possessions: a violet diamond per item with its name underneath.
static const char *kCursedNames[7] = {"OUIJA", "MUSIC", "TAROT", "CIRCLE", "MIRROR", "DOLL",
                                      "PAW"};

int rasterize_cursed(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                     int *sizes, int *out_count) {
    if (!g_panel_visible || !g_cursed_highlight) {
        return 0;
    }
    if (g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    float entries[7 * 5];
    const int count = bridge_cursed_snapshot(entries, 7);
    int tiles = 0;
    const float pulse = 0.5f + 0.5f * sinf((float)now_seconds() * 4.0f);
    const int radius = 6 + (int)(2.0f * pulse);
    for (int i = 0; i < count; ++i) {
        const float *entry = entries + i * 5;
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
        const int py = (int)segment[1];
        if (px < 6 || py < 6 || px > (int)screen_width - 6 || py > (int)screen_height - 6) {
            continue;
        }
        const int index = (int)entry[3];
        const int flags = (int)entry[4];
        const char *label =
            index >= 0 && index < 7 ? kCursedNames[index] : "CURSED";
        uint8_t r = 196;
        uint8_t g = (uint8_t)(120 + 40 * pulse);
        uint8_t b = 255;
        if ((flags & 2) != 0) {
            // Broken: grey it out.
            r = 120;
            g = 120;
            b = 132;
        } else if ((flags & 1) != 0) {
            // In use: red so it stands out.
            r = 255;
            g = 90;
            b = 110;
        }
        marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px, py - radius, px + radius, py, r, g,
                    b, screen_width, screen_height);
        marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px + radius, py, px, py + radius, r, g,
                    b, screen_width, screen_height);
        marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px, py + radius, px - radius, py, r, g,
                    b, screen_width, screen_height);
        marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px - radius, py, px, py - radius, r, g,
                    b, screen_width, screen_height);
        char text[24];
        snprintf(text, sizeof(text), "%s%s", label,
                 (flags & 2) != 0 ? " X" : ((flags & 1) != 0 ? " *" : ""));
        const int label_x = px - (int)strlen(text) * GLYPH_PX / 2;
        marker_text(xs, ys, sizes, &tiles, MARKER_MAX_TILES, label_x, py + radius + 5, text,
                    (uint8_t)(r / 1), (uint8_t)(g + 60 > 255 ? 255 : g + 60), 255, screen_width,
                    screen_height);
    }
    *out_count = tiles;
    return tiles;
}

// Fuse box marker.
int rasterize_fuse(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                   int *sizes, int *out_count) {
    if (!g_panel_visible || !g_fuse_highlight) {
        return 0;
    }
    if (g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    float world[3] = {0.0f, 0.0f, 0.0f};
    if (!bridge_fuse_snapshot(world)) {
        return 0;
    }
    const float pair[6] = {world[0], world[1], world[2], world[0], world[1], world[2]};
    float segment[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (bridge_project_bones(pair, 1, segment, 1, (float)screen_width, (float)screen_height) != 1) {
        return 0;
    }
    if (!(segment[0] == segment[0]) || !(segment[1] == segment[1])) {
        return 0;
    }
    const int px = (int)segment[0];
    const int py = (int)segment[1];
    if (px < 6 || py < 6 || px > (int)screen_width - 6 || py > (int)screen_height - 6) {
        return 0;
    }
    const float pulse = 0.5f + 0.5f * sinf((float)now_seconds() * 4.0f);
    const int half = 6 + (int)(2.0f * pulse);
    const uint8_t r = 120;
    const uint8_t g = (uint8_t)(220 + 35 * pulse);
    const uint8_t b = 90;
    int tiles = 0;
    // Square outline.
    marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px - half, py - half, px + half, py - half,
                r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px + half, py - half, px + half, py + half,
                r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px + half, py + half, px - half, py + half,
                r, g, b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px - half, py + half, px - half, py - half,
                r, g, b, screen_width, screen_height);
    marker_text(xs, ys, sizes, &tiles, MARKER_MAX_TILES, px - 16, py + half + 5, "FUSE", r, g, b,
                screen_width, screen_height);
    *out_count = tiles;
    return tiles;
}

// Remote player skeletons, drawn blue. The bridge hands over the world pairs that
// were collected on the main thread.
#define PLAYER_BONE_MAX 84
