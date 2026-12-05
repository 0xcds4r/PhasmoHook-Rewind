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

// EMF interaction markers: one label per active ghost interaction, projected with
// the camera matrices and drawn with the remaining photo window.
int rasterize_emf(uint32_t screen_width, uint32_t screen_height, int *rects,
                  int max_rects) {
    if (!g_emf_visible || !g_panel_visible) {
        return 0;
    }
    if (g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    // No interaction markers while the ghost itself is off camera: they would be
    // drawn while the off-screen arrow is up, which reads as clutter.
    {
        float ghost_x = 0.0f;
        float ghost_y = 0.0f;
        float ghost_distance = 0.0f;
        int ghost_visible = 0;
        if (bridge_ghost_screen((int)screen_width, (int)screen_height, &ghost_x, &ghost_y,
                                &ghost_distance, &ghost_visible) &&
            !ghost_visible) {
            return 0;
        }
    }
    static float entries[32 * 7];
    const int count = bridge_emf_snapshot(entries, 32);
    int drawn = 0;
    for (int i = 0; i < count && drawn < max_rects; ++i) {
        const float *entry = entries + i * 7;
        const float pair[6] = {entry[0], entry[1], entry[2], entry[0], entry[1], entry[2]};
        float segment[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (bridge_project_bones(pair, 1, segment, 1, (float)screen_width,
                                 (float)screen_height) != 1) {
            continue;
        }
        if (!(segment[0] == segment[0]) || !(segment[1] == segment[1])) {
            continue;
        }
        char text[40];
        snprintf(text, sizeof(text), "EMF %.0f  %.1fs", entry[4], entry[6]);
        const int scale = 1;
        const int padding = 4;
        const int text_width = (int)strlen(text) * GLYPH_PX * scale;
        const int width = text_width + padding * 2;
        const int height = GLYPH_PX * scale + padding * 2;
        int x = (int)segment[0] - width / 2;
        int y = (int)segment[1] - height - 10;
        if (x < 2) {
            x = 2;
        }
        if (y < 2) {
            y = 2;
        }
        if (x + width > (int)screen_width - 2) {
            x = (int)screen_width - width - 2;
        }
        if (y + height > (int)screen_height - 2) {
            y = (int)screen_height - height - 2;
        }
        if (width <= 0 || height <= 0 || x < 0 || y < 0) {
            continue;
        }
        // Strength palette: green -> yellow -> orange -> red.
        const float strength = entry[4];
        uint8_t accent_r = 90, accent_g = 255, accent_b = 120;
        if (strength >= 4.5f) {
            accent_r = 255;
            accent_g = 70;
            accent_b = 70;
        } else if (strength >= 3.5f) {
            accent_r = 255;
            accent_g = 150;
            accent_b = 60;
        } else if (strength >= 2.5f) {
            accent_r = 255;
            accent_g = 220;
            accent_b = 80;
        } else if (strength >= 1.5f) {
            accent_r = 180;
            accent_g = 255;
            accent_b = 110;
        }
        for (int dy = 0; dy < height; ++dy) {
            for (int dx = 0; dx < width; ++dx) {
                const int border = (dx == 0 || dy == 0 || dx == width - 1 || dy == height - 1);
                if (border) {
                    canvas_plot(x + dx, y + dy, accent_r, accent_g, accent_b);
                } else {
                    canvas_plot(x + dx, y + dy, 12, 14, 20);
                }
            }
        }
        // Countdown bar: the real EMF timer is 5 s, so this shrinks with it.
        float ratio = entry[6] / 5.0f;
        if (ratio < 0.0f) {
            ratio = 0.0f;
        }
        if (ratio > 1.0f) {
            ratio = 1.0f;
        }
        const int bar_width = (int)((float)(width - 2) * ratio);
        for (int dx = 0; dx < bar_width; ++dx) {
            for (int dy = height - 3; dy < height - 1; ++dy) {
                canvas_plot(x + 1 + dx, y + dy, accent_r, accent_g, accent_b);
            }
        }
        for (int k = -4; k <= 4; ++k) {
            canvas_plot((int)segment[0] + k, (int)segment[1], accent_r, accent_g, accent_b);
            canvas_plot((int)segment[0], (int)segment[1] + k, accent_r, accent_g, accent_b);
        }
        canvas_text_scaled(x + padding, y + padding, text, scale, 235, 240, 245);
        rects[drawn * 4 + 0] = x;
        rects[drawn * 4 + 1] = y;
        rects[drawn * 4 + 2] = width;
        rects[drawn * 4 + 3] = height;
        ++drawn;
    }
    return drawn;
}

// The chip is staged in the panel buffer below the panel itself (the panel is at
// most 36 rows tall, the buffer is 200).
_Static_assert(GHOST_CHIP_ROW + 32 <= PANEL_MAX_HEIGHT, "chip must fit the staging buffer");

// Off-camera ghost marker: an arrow at the screen edge pointing at the ghost with
// the distance next to it. Drawn as small opaque tiles (a rectangle copy cannot
// blend, so a background plate would be visible otherwise).
int rasterize_ghost_marker(uint32_t screen_width, uint32_t screen_height, int *xs,
                           int *ys, int *sizes, int *out_count, int *chip_x, int *chip_y,
                           int *chip_w, int *chip_h) {
    // F6 off hides the whole world overlay (skeleton, EMF, arrow/distance).
    if (!g_panel_visible || !g_marker_visible) {
        return 0;
    }
    // Only inside a contract: the ghost object outlives the contract and a stale
    // marker used to stay on screen in the lobby.
    if (g_state_phase != 4 && g_state_phase != 5) {
        return 0;
    }
    float screen_x = 0.0f;
    float screen_y = 0.0f;
    float distance = 0.0f;
    int visible = 0;
    if (!bridge_ghost_screen((int)screen_width, (int)screen_height, &screen_x, &screen_y,
                             &distance, &visible)) {
        return 0;
    }
    if (visible) {
        return 0;
    }
    const int center_x = (int)screen_width / 2;
    const int center_y = (int)screen_height / 2;
    float dx = screen_x - (float)center_x;
    float dy = screen_y - (float)center_y;
    const float length = sqrtf(dx * dx + dy * dy);
    if (!(length > 0.001f)) {
        return 0;
    }
    dx /= length;
    dy /= length;
    const float perp_x = -dy;
    const float perp_y = dx;

    // Colour by proximity, red during a hunt (same scale as the mock-up).
    uint8_t color[3] = {127, 240, 224};
    if (g_state_hunting) {
        color[0] = 255;
        color[1] = 74;
        color[2] = 74;
    } else if (distance < 8.0f) {
        color[0] = 255;
        color[1] = 194;
        color[2] = 74;
    } else if (distance > 35.0f) {
        color[0] = 76;
        color[1] = 144;
        color[2] = 134;
    }
    float closeness = (distance - 3.0f) / 50.0f;
    if (closeness < 0.0f) {
        closeness = 0.0f;
    }
    if (closeness > 1.0f) {
        closeness = 1.0f;
    }
    const float scale = 1.35f - 0.5f * closeness;
    const int point_x = (int)screen_x;
    const int point_y = (int)screen_y;

    int count = 0;
    // Echoes first, so the head is drawn over them.
    for (int echo = 2; echo >= 0; --echo) {
        const float factor = echo == 0 ? 1.0f : (echo == 1 ? 0.5f : 0.28f);
        const uint8_t r = (uint8_t)((float)color[0] * factor);
        const uint8_t g = (uint8_t)((float)color[1] * factor);
        const uint8_t b = (uint8_t)((float)color[2] * factor);
        const float base_x = (float)point_x - dx * (float)(echo * 6) * scale;
        const float base_y = (float)point_y - dy * (float)(echo * 6) * scale;
        const int apex_x = (int)(base_x + dx * 4.0f * scale);
        const int apex_y = (int)(base_y + dy * 4.0f * scale);
        const int wing1_x = (int)(base_x - dx * 3.0f * scale + perp_x * 6.0f * scale);
        const int wing1_y = (int)(base_y - dy * 3.0f * scale + perp_y * 6.0f * scale);
        const int wing2_x = (int)(base_x - dx * 3.0f * scale - perp_x * 6.0f * scale);
        const int wing2_y = (int)(base_y - dy * 3.0f * scale - perp_y * 6.0f * scale);
        marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, apex_x, apex_y, wing1_x, wing1_y, r,
                    g, b, screen_width, screen_height);
        marker_line(xs, ys, sizes, &count, MARKER_MAX_TILES, apex_x, apex_y, wing2_x, wing2_y, r,
                    g, b, screen_width, screen_height);
    }

    // Chip behind the arrow (towards the screen centre) with the metres.
    char text[24];
    snprintf(text, sizeof(text), "%.0f m", distance);
    const int inner_text = (int)strlen(text) * GLYPH_PX;
    const int width = inner_text + 12;
    const int height = 17;
    const float offset = 22.0f * scale + 10.0f + fabsf(dx) * 36.0f + fabsf(dy) * 14.0f;
    int x = (int)((float)point_x - dx * offset) - width / 2;
    int y = (int)((float)point_y - dy * offset) - height / 2;
    if (x < 4) {
        x = 4;
    }
    if (y < 4) {
        y = 4;
    }
    if (x + width > (int)screen_width - 4) {
        x = (int)screen_width - width - 4;
    }
    if (y + height > (int)screen_height - 4) {
        y = (int)screen_height - height - 4;
    }

    // Body with a 6 px clipped corner, 1 px themed outline and a 2 px accent.
    // Staged at row GHOST_CHIP_ROW of the panel buffer.
    for (int row = 0; row < height; ++row) {
        const int max_x = row < 6 ? width - 6 + row : width - 1;
        for (int column = 0; column <= max_x; ++column) {
            const int border = (column == 0 || row == 0 || column == max_x || row == height - 1);
            uint8_t r = 5;
            uint8_t g = 9;
            uint8_t b = 13;
            if (border) {
                const int lit = (column == 0 || row == 0 || (row < 6 && column == max_x));
                r = lit ? color[0] : (uint8_t)(color[0] / 2);
                g = lit ? color[1] : (uint8_t)(color[1] / 2);
                b = lit ? color[2] : (uint8_t)(color[2] / 2);
            } else if ((row % 3) == 2) {
                r = 8;
                g = 11;
                b = 15;
            }
            put_pixel(column, GHOST_CHIP_ROW + row, r, g, b);
        }
    }
    for (int row = 2; row < height - 2; ++row) {
        put_pixel(1, GHOST_CHIP_ROW + row, color[0], color[1], color[2]);
        put_pixel(2, GHOST_CHIP_ROW + row, color[0], color[1], color[2]);
    }
    draw_text(7, GHOST_CHIP_ROW + 3, text, 217, 232, 236);
    // Proximity bar: closer means fuller.
    float ratio = 1.0f - distance / 60.0f;
    if (ratio < 0.06f) {
        ratio = 0.06f;
    }
    if (ratio > 1.0f) {
        ratio = 1.0f;
    }
    const int track_x = 7;
    const int track_w = width - 12;
    const int track_y = GHOST_CHIP_ROW + height - 4;
    for (int column = 0; column < track_w; ++column) {
        put_pixel(track_x + column, track_y, 35, 45, 52);
        put_pixel(track_x + column, track_y + 1, 35, 45, 52);
    }
    const int filled = (int)((float)track_w * ratio);
    for (int column = 0; column < filled; ++column) {
        put_pixel(track_x + column, track_y, color[0], color[1], color[2]);
        put_pixel(track_x + column, track_y + 1, color[0], color[1], color[2]);
    }

    *chip_x = x;
    *chip_y = y;
    *chip_w = width;
    *chip_h = height;
    *out_count = count;
    return count > 0 ? 1 : 0;
}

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
