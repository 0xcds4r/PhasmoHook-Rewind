#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/render.h"
#include "render_internal.h"

// --- status panel -----------------------------------------------------------
//
// Layout follows the overlay mock-up: a clipped top-right corner, a 2 px accent
// bar on the left, a dark scanlined body and segments separated by hairlines.
// Everything is drawn with the 8 px bitmap font, so values are laid out by hand.

typedef struct {
    int x;
    int y;
    int draw;  // 0 = measure only
} PanelCursor;

static const uint8_t PANEL_INK[3] = {217, 232, 236};
static const uint8_t PANEL_DIM[3] = {126, 147, 159};
static const uint8_t PANEL_AMBER[3] = {255, 194, 74};

// FPS sparkline shown next to the counter: one bar per sample.
#define PANEL_FPS_SAMPLES 24
static int g_fps_history[PANEL_FPS_SAMPLES];
static int g_fps_history_count = 0;
static double g_fps_history_time = 0.0;

static const char *phase_name(int phase) {
    static const char *names[] = {"unknown", "menu", "lobby", "loading", "contract", "dead"};
    if (phase < 0 || phase >= (int)(sizeof(names) / sizeof(names[0]))) {
        return "unknown";
    }
    return names[phase];
}

void panel_theme(int phase, int hunting, uint8_t out[3]) {
    if (hunting) {
        out[0] = 255;
        out[1] = 74;
        out[2] = 74;
        return;
    }
    switch (phase) {
        case 1:  // menu
            out[0] = 154;
            out[1] = 167;
            out[2] = 178;
            break;
        case 2:  // lobby
            out[0] = 127;
            out[1] = 182;
            out[2] = 255;
            break;
        case 3:  // loading
            out[0] = 255;
            out[1] = 194;
            out[2] = 74;
            break;
        case 5:  // dead
            out[0] = 181;
            out[1] = 139;
            out[2] = 255;
            break;
        default:  // contract / unknown
            out[0] = 127;
            out[1] = 240;
            out[2] = 224;
            break;
    }
}

void panel_rect(int x, int y, int w, int h, const uint8_t color[3]) {
    for (int dy = 0; dy < h; ++dy) {
        for (int dx = 0; dx < w; ++dx) {
            put_pixel(x + dx, y + dy, color[0], color[1], color[2]);
        }
    }
}

static void panel_text(PanelCursor *cursor, const char *text, const uint8_t color[3]) {
    if (cursor->draw) {
        draw_text(cursor->x, cursor->y, text, color[0], color[1], color[2]);
    }
    cursor->x += text_width(text);
}

static void panel_divider(PanelCursor *cursor, int height, int y_offset) {
    static const uint8_t line[3] = {27, 38, 48};
    cursor->x += 6;
    if (cursor->draw) {
        panel_rect(cursor->x, cursor->y + y_offset, 1, height, line);
    }
    cursor->x += 1 + 6;
}

static void panel_sparkline(PanelCursor *cursor, const uint8_t theme[3]) {
    const int height = 8;
    if (cursor->draw) {
        for (int i = 0; i < PANEL_FPS_SAMPLES; ++i) {
            int value = g_fps_history[i];
            if (value < 1) {
                value = 1;
            }
            if (value > 120) {
                value = 120;
            }
            int bar = (value * height + 119) / 120;
            if (bar < 1) {
                bar = 1;
            }
            panel_rect(cursor->x + i, cursor->y + height - bar, 1, bar, theme);
        }
    }
    cursor->x += PANEL_FPS_SAMPLES;
}

static void panel_proximity(PanelCursor *cursor, float distance, const uint8_t theme[3]) {
    static const uint8_t track[3] = {35, 45, 52};
    const int width = 22;
    const int height = 3;
    const int y = cursor->y + (8 - height) / 2;
    if (cursor->draw) {
        panel_rect(cursor->x, y, width, height, track);
        float ratio = 1.0f - distance / 40.0f;
        if (ratio < 0.18f) {
            ratio = 0.18f;  // never an empty bar
        }
        if (ratio > 1.0f) {
            ratio = 1.0f;
        }
        panel_rect(cursor->x, y, (int)((float)width * ratio), height, theme);
    }
    cursor->x += width;
}


static void panel_hunt_tag(PanelCursor *cursor, const uint8_t red[3]) {
    static const uint8_t ink[3] = {22, 9, 10};
    const char *text = "HUNTING";
    const int width = text_width(text) + 8;
    const int height = 10;
    if (cursor->draw) {
        panel_rect(cursor->x, cursor->y - 1, width, height, red);
        draw_text(cursor->x + 4, cursor->y, text, ink[0], ink[1], ink[2]);
    }
    cursor->x += width;
}

static void panel_countdown(char *out, size_t size, float seconds) {
    int total = (int)(seconds + 0.5f);
    if (total < 0) {
        total = 0;
    }
    snprintf(out, size, "%d:%02d", total / 60, total % 60);
}

static void panel_row_state(PanelCursor *cursor, int fps, int phase, const char *room,
                            float sanity, int have_sanity, float stamina, int have_stamina,
                            float temperature, int have_temperature, float hunt_eta,
                            int hunt_eta_known, int hunting, int show_room,
                            const uint8_t theme[3]) {
    char buffer[64];
    panel_text(cursor, "FPS", PANEL_DIM);
    cursor->x += 4;
    snprintf(buffer, sizeof(buffer), "%d", fps);
    panel_text(cursor, buffer, PANEL_INK);
    cursor->x += 4;
    panel_sparkline(cursor, theme);

    panel_divider(cursor, 8, 0);
    if (cursor->draw) {
        panel_rect(cursor->x, cursor->y + 2, 4, 4, theme);
    }
    cursor->x += 4 + 4;
    panel_text(cursor, phase_name(phase), theme);

    // Everything about the player stays on this line.
    if (show_room) {
        panel_divider(cursor, 8, 0);
        panel_text(cursor, "Room:", PANEL_DIM);
        cursor->x += 4;
        panel_text(cursor, room, PANEL_INK);
    }
    if (have_sanity) {
        panel_divider(cursor, 8, 0);
        panel_text(cursor, "Sanity", PANEL_DIM);
        cursor->x += 4;
        snprintf(buffer, sizeof(buffer), "%.0f%%", (double)sanity);
        panel_text(cursor, buffer, PANEL_INK);
    }
    if (have_stamina) {
        panel_divider(cursor, 8, 0);
        panel_text(cursor, "Stam", PANEL_DIM);
        cursor->x += 4;
        snprintf(buffer, sizeof(buffer), "%.1f", (double)stamina);
        panel_text(cursor, buffer, PANEL_INK);
    }
    if (have_temperature) {
        panel_divider(cursor, 8, 0);
        panel_text(cursor, "T", PANEL_DIM);
        cursor->x += 4;
        snprintf(buffer, sizeof(buffer), "%.1fC", (double)temperature);
        panel_text(cursor, buffer, temperature <= 0.0f ? PANEL_AMBER : PANEL_INK);
    }
    if (phase == 4 || phase == 5) {
        panel_divider(cursor, 8, 0);
        panel_text(cursor, "Hunt", PANEL_DIM);
        cursor->x += 4;
        if (hunting) {
            panel_text(cursor, "ACTIVE", theme);
        } else if (hunt_eta_known && hunt_eta > 0.5f) {
            panel_countdown(buffer, sizeof(buffer), hunt_eta);
            panel_text(cursor, buffer, hunt_eta <= 5.0f ? PANEL_AMBER : PANEL_INK);
        } else if (hunt_eta_known) {
            panel_text(cursor, "READY", PANEL_INK);
        } else {
            panel_text(cursor, "--", PANEL_DIM);
        }
    }
}

static void panel_row_info(PanelCursor *cursor, const char *ghost, float distance,
                           const char *favourite, const char *ghost_room, float ghost_speed,
                           int have_speed, int hunting, int show_ghost, const uint8_t theme[3]) {
    char buffer[64];
    // Everything about the ghost lives on the second line.
    if (show_ghost) {
        panel_divider(cursor, 12, 0);
        panel_text(cursor, "Ghost:", PANEL_DIM);
        cursor->x += 4;
        panel_text(cursor, ghost, PANEL_INK);
        if (distance >= 0.0f) {
            cursor->x += 4;
            snprintf(buffer, sizeof(buffer), "(%d m)", (int)(distance + 0.5f));
            panel_text(cursor, buffer, theme);
            cursor->x += 6;
            panel_proximity(cursor, distance, theme);
        }
        panel_divider(cursor, 12, 0);
        panel_text(cursor, "Fav room:", PANEL_DIM);
        cursor->x += 4;
        panel_text(cursor, favourite, PANEL_INK);
    }
    if (ghost_room != NULL && ghost_room[0] != '-' && ghost_room[0] != 0) {
        panel_divider(cursor, 12, 0);
        panel_text(cursor, "Room:", PANEL_DIM);
        cursor->x += 4;
        panel_text(cursor, ghost_room, PANEL_AMBER);
    }
    if (have_speed) {
        panel_divider(cursor, 12, 0);
        panel_text(cursor, "Spd", PANEL_DIM);
        cursor->x += 4;
        snprintf(buffer, sizeof(buffer), "%.1f", (double)ghost_speed);
        panel_text(cursor, buffer, PANEL_AMBER);
    }
    if (hunting) {
        cursor->x += 8;
        panel_hunt_tag(cursor, theme);
    }
}

// The outline is a rectangle with the top-right corner cut at 45 degrees.
static int panel_max_x(int width, int y) {
    if (y < 7) {
        return width - 7 + y;
    }
    return width - 1;
}

static int panel_inside(int width, int height, int x, int y) {
    return x >= 0 && y >= 0 && y < height && x <= panel_max_x(width, y);
}

// Fills the panel for the current state and returns its size.
void rasterize_panel(int *width, int *height, int fps, int phase, const char *room,
                     const char *ghost, float distance, const char *favourite, int hunting,
                     const char *ghost_room, float sanity, int have_sanity,
                     float stamina, int have_stamina, float temperature,
                     int have_temperature, float hunt_eta, int hunt_eta_known,
                     float ghost_speed, int have_speed) {
    uint8_t theme[3];
    panel_theme(phase, hunting, theme);
    const int show_room = phase == 4 || phase == 5;
    const int show_ghost = phase == 4 || phase == 5;

    PanelCursor measure = {0, 0, 0};
    panel_row_state(&measure, fps, phase, room, sanity, have_sanity, stamina, have_stamina,
                    temperature, have_temperature, hunt_eta, hunt_eta_known, hunting, show_room,
                    theme);
    const int state_width = measure.x;
    PanelCursor measure_keys = {0, 0, 0};
    panel_row_info(&measure_keys, ghost, distance, favourite, ghost_room, ghost_speed, have_speed,
                   hunting, show_ghost, theme);
    const int key_width = measure_keys.x;

    int content_width = state_width > key_width ? state_width : key_width;
    if (content_width > PANEL_MAX_WIDTH - 16) {
        content_width = PANEL_MAX_WIDTH - 16;
    }
    const int panel_width = content_width + 6 + 7 + 1;
    const int panel_height = 36;

    // Body: near-black with a faint scanline every third row.
    static const uint8_t body[3] = {5, 9, 13};
    static const uint8_t scanline[3] = {8, 11, 15};
    for (int y = 0; y < panel_height; ++y) {
        const int max_x = panel_max_x(panel_width, y);
        for (int x = 0; x <= max_x; ++x) {
            put_pixel(x, y, body[0], body[1], body[2]);
        }
        if (y % 3 == 2) {
            for (int x = 0; x <= max_x; ++x) {
                put_pixel(x, y, scanline[0], scanline[1], scanline[2]);
            }
        }
    }
    // Hairline outline: the lit edges take the theme colour, the far ones fade out.
    uint8_t edge_dark[3] = {(uint8_t)(theme[0] / 2), (uint8_t)(theme[1] / 2),
                            (uint8_t)(theme[2] / 2)};
    for (int y = 0; y < panel_height; ++y) {
        for (int x = 0; x <= panel_max_x(panel_width, y); ++x) {
            if (!panel_inside(panel_width, panel_height, x, y)) {
                continue;
            }
            const int left = !panel_inside(panel_width, panel_height, x - 1, y);
            const int right = !panel_inside(panel_width, panel_height, x + 1, y);
            const int top = !panel_inside(panel_width, panel_height, x, y - 1);
            const int bottom = !panel_inside(panel_width, panel_height, x, y + 1);
            if (!left && !right && !top && !bottom) {
                continue;
            }
            // The clipped corner is a lit diagonal, not the dim right edge.
            const int diagonal = right && y < 7;
            const uint8_t *color = (left || top || diagonal) ? theme : edge_dark;
            put_pixel(x, y, color[0], color[1], color[2]);
        }
    }
    // 2 px accent bar on the left, inset from the outline.
    for (int y = 2; y < panel_height - 2; ++y) {
        put_pixel(1, y, theme[0], theme[1], theme[2]);
        put_pixel(2, y, theme[0], theme[1], theme[2]);
    }

    PanelCursor state = {6, 6, 1};
    panel_row_state(&state, fps, phase, room, sanity, have_sanity, stamina, have_stamina,
                    temperature, have_temperature, hunt_eta, hunt_eta_known, hunting, show_room,
                    theme);
    PanelCursor keys = {6, 18, 1};
    panel_row_info(&keys, ghost, distance, favourite, ghost_room, ghost_speed, have_speed, hunting,
                   show_ghost, theme);

    *width = panel_width;
    *height = panel_height;
}

// One sparkline sample every ~450 ms, like a rolling FPS graph.
void panel_fps_sample(int fps) {
    const double now = now_seconds();
    if (fps > 0 && now - g_fps_history_time > 0.45) {
        g_fps_history_time = now;
        if (g_fps_history_count < PANEL_FPS_SAMPLES) {
            g_fps_history[g_fps_history_count++] = fps;
        } else {
            memmove(g_fps_history, g_fps_history + 1,
                    (PANEL_FPS_SAMPLES - 1) * sizeof(g_fps_history[0]));
            g_fps_history[PANEL_FPS_SAMPLES - 1] = fps;
        }
    }
}
