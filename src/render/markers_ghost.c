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

