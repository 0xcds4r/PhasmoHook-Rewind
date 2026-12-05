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

