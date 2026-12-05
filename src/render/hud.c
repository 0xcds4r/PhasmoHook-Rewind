#include <stdint.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/font.h"
#include "phasmohook/render.h"
#include "render_internal.h"

// --- hunt notice ------------------------------------------------------------

char g_notice_text[64] = "";
double g_notice_until = 0.0;
uint8_t g_notice_r = 255, g_notice_g = 255, g_notice_b = 255;

// Hunt banner: bright letter-spaced text flanked by two rules, as in the mock-up.
// Drawn as tiles so it has no background plate.
static void notice_glyphs(int *xs, int *ys, int *sizes, int *count, int max_tiles, int origin_x,
                          int origin_y, const char *text, uint8_t r, uint8_t g, uint8_t b,
                          int scale, int spacing, int tile, uint32_t screen_width,
                          uint32_t screen_height) {
    int x = origin_x;
    for (const char *cursor = text; *cursor != 0; ++cursor) {
        const char *glyph = canvas_glyph((unsigned char)*cursor);
        for (int row = 0; row < GLYPH_PX; ++row) {
            for (int column = 0; column < GLYPH_PX; ++column) {
                if ((glyph[row] & (1 << column)) == 0) {
                    continue;
                }
                marker_tile(xs, ys, sizes, count, max_tiles,
                            x + column * scale + scale / 2,
                            origin_y + row * scale + scale / 2, tile, r, g, b, screen_width,
                            screen_height);
            }
        }
        x += GLYPH_PX * scale + spacing;
    }
}

// Fills the tile list for the current notification. Returns the tile count.
int rasterize_notice(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                     int *sizes, int *out_count) {
    if (!g_banner_visible) {
        return 0;
    }
    if (g_notice_text[0] == 0 || now_seconds() > g_notice_until) {
        return 0;
    }
    const int scale = 2;
    const int spacing = 3;
    const int length = (int)strlen(g_notice_text);
    if (length <= 0) {
        return 0;
    }
    const int text_width = length * GLYPH_PX * scale + (length - 1) * spacing;
    const int line_length = 60;
    const int gap = 14;
    const int total = text_width + 2 * (gap + line_length);
    int x = ((int)screen_width - total) / 2;
    if (x < 8) {
        x = 8;
    }
    int y = (int)screen_height * 7 / 100;
    if (y < 24) {
        y = 24;
    }
    int count = 0;
    const uint8_t r = g_notice_r;
    const uint8_t g = g_notice_g;
    const uint8_t b = g_notice_b;
    const int text_x = x + line_length + gap;
    // Dim, wider pass first: the brighter tiles are copied on top of it and the
    // leftovers read as a glow.
    notice_glyphs(xs, ys, sizes, &count, NOTICE_MAX_TILES, text_x, y, g_notice_text,
                  (uint8_t)(r / 3), (uint8_t)(g / 3), (uint8_t)(b / 3), scale, spacing, 5,
                  screen_width, screen_height);
    notice_glyphs(xs, ys, sizes, &count, NOTICE_MAX_TILES, text_x, y, g_notice_text, r, g, b,
                  scale, spacing, 3, screen_width, screen_height);
    const int line_y = y + GLYPH_PX * scale / 2;
    marker_line(xs, ys, sizes, &count, NOTICE_MAX_TILES, x, line_y, x + line_length, line_y, r, g,
                b, screen_width, screen_height);
    marker_line(xs, ys, sizes, &count, NOTICE_MAX_TILES, x + total - line_length, line_y, x + total,
                line_y, r, g, b, screen_width, screen_height);
    *out_count = count;
    return count;
}

// --- loading screen ---------------------------------------------------------
//
// While the level is loading (or the phase is still unknown) the game shows a
// black screen, so the overlay draws the boot screen from the mock-up: the title,
// a 21-cell progress bar and the boot steps. Fake progress drives the bar; the
// steps follow it.
static void loading_text(int *xs, int *ys, int *sizes, int *count, int x, int y, const char *text,
                         uint8_t r, uint8_t g, uint8_t b, int scale, int spacing, int tile,
                         uint32_t screen_width, uint32_t screen_height) {
    notice_glyphs(xs, ys, sizes, count, LOADING_MAX_TILES, x, y, text, r, g, b, scale, spacing,
                  tile, screen_width, screen_height);
}


// Fake load time of the boot screen; the bar fills over it and stays full.
#define LOADING_SECONDS 26.0

static float loading_progress(int phase) {
    static int tracked_phase = -1;
    static double since = 0.0;
    const double now = now_seconds();
    if (phase != tracked_phase) {
        tracked_phase = phase;
        since = now;
    }
    float progress = (float)((now - since) / LOADING_SECONDS);
    if (progress < 0.0f) {
        progress = 0.0f;
    }
    if (progress > 1.0f) {
        progress = 1.0f;
    }
    return progress;
}

int rasterize_loading(uint32_t screen_width, uint32_t screen_height, int phase, int *xs,
                      int *ys, int *sizes, int *out_count) {
    if (phase != 0 && phase != 3) {
        return 0;
    }
    static const uint8_t ink[3] = {217, 232, 236};
    static const uint8_t dim[3] = {126, 147, 159};

    const int title_width = 9 * GLYPH_PX * 4 + 8 * 3;
    int x = (int)screen_width / 2 - title_width / 2;
    if (x < 12) {
        x = 12;
    }
    int y = (int)screen_height / 2 - 30;
    if (y < 40) {
        y = 40;
    }
    int count = 0;
    loading_text(xs, ys, sizes, &count, x + 3, y + 3, "PhasmoHook", 20, 70, 64, 4, 3, 5,
                 screen_width, screen_height);
    loading_text(xs, ys, sizes, &count, x, y, "PhasmoHook", ink[0], ink[1], ink[2], 4, 3, 5,
                 screen_width, screen_height);
    loading_text(xs, ys, sizes, &count, x + 2, y + 44, "by 0xcds4r", dim[0], dim[1], dim[2], 1, 0,
                 1, screen_width, screen_height);

    // 21-cell load bar, filling over ~26 seconds.
    static const uint8_t on[3] = {127, 240, 224};
    static const uint8_t empty_cell[3] = {30, 36, 42};
    const float progress = loading_progress(phase);
    const int filled = (int)(progress * 21.0f + 0.5f);
    const int bar_width = 21 * 10;
    const int bar_x = (int)screen_width / 2 - bar_width / 2;
    const int bar_y = y + 70;
    for (int i = 0; i < 21; ++i) {
        const uint8_t *color = i < filled ? on : empty_cell;
        marker_tile(xs, ys, sizes, &count, LOADING_MAX_TILES, bar_x + i * 10 + 3, bar_y + 3, 5,
                    color[0], color[1], color[2], screen_width, screen_height);
    }
    *out_count = count;
    return count;
}

// --- bottom-right toggle HUD ------------------------------------------------
//
// The hotkey states, drawn without a panel background.


// One hotkey in the mock-up format:  [F6]  Info:  # ON
static int toggle_segment(int *xs, int *ys, int *sizes, int *count, int x, int y,
                          const char *text, const uint8_t color[3], uint32_t screen_width,
                          uint32_t screen_height) {
    if (text == NULL || text[0] == 0) {
        return 0;
    }
    NameTiles sink = {xs, ys, sizes, count, TOGGLE_TILE_MAX, 6, 9, 13, screen_width,
                      screen_height};
    font_emit_text(x + 1, y + 1, text, name_emit, &sink);
    sink.r = color[0];
    sink.g = color[1];
    sink.b = color[2];
    font_emit_text(x, y, text, name_emit, &sink);
    return font_width(text);
}

// The little LED: filled when on, an empty frame when off.
static void toggle_led(int *xs, int *ys, int *sizes, int *count, int x, int y,
                       const uint8_t color[3], int on, uint32_t screen_width,
                       uint32_t screen_height) {
    for (int row = 0; row < 6; ++row) {
        for (int column = 0; column < 6; ++column) {
            const int border = row == 0 || column == 0 || row == 5 || column == 5;
            if (!on && !border) {
                continue;
            }
            marker_tile(xs, ys, sizes, count, TOGGLE_TILE_MAX, x + column, y + row, 1, color[0],
                        color[1], color[2], screen_width, screen_height);
        }
    }
}

int rasterize_toggles(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                      int *sizes, int *out_count) {
    if (!g_panel_visible) {
        return 0;
    }
    if (g_state_phase == 0 || g_state_phase == 3) {
        return 0;  // boot screen owns the frame
    }
    static const char *keys[4] = {"[F6]", "[F7]", "[F8]", "[F9]"};
    static const char *names[4] = {"Info:", "Skeleton:", "Emf:", "Sprint:"};
    const int states[4] = {g_panel_visible, g_esp, g_emf_visible, g_sprint};
    static const uint8_t ink[3] = {217, 232, 236};
    static const uint8_t dim_light[3] = {126, 147, 159};
    static const uint8_t dim_dark[3] = {86, 102, 112};
    static const uint8_t off_color[3] = {102, 115, 124};
    uint8_t theme[3];
    panel_theme(g_state_phase, g_state_hunting, theme);

    const int gap = 7;
    const int item_gap = 20;
    int item_width[4];
    int total = 0;
    for (int i = 0; i < 4; ++i) {
        const int key_width = font_width(keys[i]);
        const int name_width = font_width(names[i]);
        const char *state_text = states[i] ? "ON" : "OFF";
        const int state_width = font_width(state_text);
        if (key_width <= 0 || name_width <= 0 || state_width <= 0) {
            return 0;  // no font: keep the corner clean
        }
        item_width[i] = key_width + gap + name_width + gap + 6 + gap + state_width;
        total += item_width[i] + (i > 0 ? item_gap : 0);
    }
    const int line_height = font_height();
    const int y = (int)screen_height - 10 - line_height;
    int cursor = (int)screen_width - 10 - total;
    if (cursor < 4 || y < 4) {
        return 0;
    }
    int tiles = 0;
    for (int i = 0; i < 4; ++i) {
        const int on = states[i] != 0;
        const uint8_t *state_color = on ? theme : off_color;
        cursor += toggle_segment(xs, ys, sizes, &tiles, cursor, y, keys[i],
                                 on ? ink : off_color, screen_width, screen_height);
        cursor += gap;
        cursor += toggle_segment(xs, ys, sizes, &tiles, cursor, y, names[i],
                                 on ? dim_light : dim_dark, screen_width, screen_height);
        cursor += gap;
        toggle_led(xs, ys, sizes, &tiles, cursor, y + line_height / 2 - 3, state_color, on,
                   screen_width, screen_height);
        cursor += 6 + gap;
        cursor += toggle_segment(xs, ys, sizes, &tiles, cursor, y, on ? "ON" : "OFF", state_color,
                                 screen_width, screen_height);
        cursor += item_gap;
    }
    *out_count = tiles;
    return tiles;
}
