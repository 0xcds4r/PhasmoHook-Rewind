#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/render.h"
#include "render_internal.h"

// --- F11 control menu -------------------------------------------------------
//
// Staged in the lower half of the panel buffer (the panel uses the first rows,
// the meter chip row 160) and copied out in strips so its clipped corner is real.

// The staging buffer is shared by the panel, the meter chip and the menu; these
// catch a future layout change at build time instead of corrupting memory.
_Static_assert(MENU_ROW + MENU_HEIGHT <= PANEL_MAX_HEIGHT, "menu must fit the staging buffer");
_Static_assert(MENU_WIDTH <= PANEL_MAX_WIDTH, "menu must fit the staging buffer width");

volatile int g_menu_open = 0;
int g_menu_selected = 0;
int g_menu_scroll = 0;

static const char *kMenuNames[MENU_ITEMS] = {"Status panel", "Ghost skeleton", "EMF markers",
                                             "Infinite sprint", "Off-screen arrow",
                                             "Hunt banner", "Skeleton glow", "Player speed",
                                             "Bone ESP", "Cursed ESP", "Fuse box ESP",
                                             "Player skeleton", "Escape boost"};
static const char *kMenuHints[MENU_ITEMS] = {"Info overlay (F6)", "Bone ESP (F7)",
                                             "Interaction markers (F8)", "Stamina lock (F9)",
                                             "Direction + metres", "STARTED / ENDED notice",
                                             "Soft halo pass", "Walk speed, arrows adjust",
                                             "Highlight the DNA bone",
                                             "Cursed possessions", "Highlight the fusebox",
                                             "Remote players, blue",
                                             "Faster when the ghost closes in"};
volatile int *kMenuTargets[MENU_ITEMS] = {&g_panel_visible, &g_esp, &g_emf_visible,
                                          &g_sprint, &g_marker_visible,
                                          &g_banner_visible, &g_skeleton_glow,
                                          &g_speed_enabled, &g_bone_highlight,
                                          &g_cursed_highlight, &g_fuse_highlight,
                                          &g_players_esp, &g_escape_boost};
const int kMenuKinds[MENU_ITEMS] = {
    MENU_KIND_TOGGLE, MENU_KIND_TOGGLE, MENU_KIND_TOGGLE, MENU_KIND_TOGGLE, MENU_KIND_TOGGLE,
    MENU_KIND_TOGGLE, MENU_KIND_TOGGLE, MENU_KIND_VALUE,  MENU_KIND_TOGGLE, MENU_KIND_TOGGLE,
    MENU_KIND_TOGGLE, MENU_KIND_TOGGLE, MENU_KIND_TOGGLE};

static void menu_text_scaled(int x, int y, const char *text, int scale, uint8_t r, uint8_t g,
                             uint8_t b) {
    int cursor = x;
    for (const char *c = text; *c != 0; ++c) {
        const char *glyph = canvas_glyph((unsigned char)*c);
        for (int row = 0; row < GLYPH_PX; ++row) {
            for (int column = 0; column < GLYPH_PX; ++column) {
                if ((glyph[row] & (1 << column)) == 0) {
                    continue;
                }
                for (int dy = 0; dy < scale; ++dy) {
                    for (int dx = 0; dx < scale; ++dx) {
                        put_pixel(cursor + column * scale + dx, y + row * scale + dy, r, g, b);
                    }
                }
            }
        }
        cursor += GLYPH_PX * scale + scale;
    }
}

void rasterize_menu(int *out_x, int *out_y, int *out_w, int *out_h, uint32_t screen_width,
                    uint32_t screen_height) {
    static const uint8_t theme[3] = {127, 240, 224};
    static const uint8_t ink[3] = {217, 232, 236};
    static const uint8_t dim[3] = {126, 147, 159};
    static const uint8_t line[3] = {27, 38, 48};
    static const uint8_t body[3] = {5, 9, 13};
    static const uint8_t selected_bg[3] = {13, 27, 31};
    static const uint8_t switch_off[3] = {83, 99, 107};
    static const uint8_t knob_off[3] = {102, 115, 124};

    // Body with the 16 px clipped corner and the themed hairline.
    for (int row = 0; row < MENU_HEIGHT; ++row) {
        const int max_x = row < 16 ? MENU_WIDTH - 16 + row : MENU_WIDTH - 1;
        for (int column = 0; column <= max_x; ++column) {
            uint8_t r = body[0];
            uint8_t g = body[1];
            uint8_t b = body[2];
            if (column == 0 || row == 0 || column == max_x || row == MENU_HEIGHT - 1) {
                const int lit = (column == 0 || row == 0 || (row < 16 && column == max_x));
                r = lit ? theme[0] : (uint8_t)(theme[0] / 2);
                g = lit ? theme[1] : (uint8_t)(theme[1] / 2);
                b = lit ? theme[2] : (uint8_t)(theme[2] / 2);
            } else if ((row % 3) == 2) {
                r = 8;
                g = 11;
                b = 15;
            }
            put_pixel(column, MENU_ROW + row, r, g, b);
        }
    }
    // 3 px accent on the left.
    panel_rect(1, MENU_ROW + 2, 3, MENU_HEIGHT - 4, theme);

    menu_text_scaled(16, MENU_ROW + 14, "PhasmoHook", 3, theme[0], theme[1], theme[2]);
    draw_text(18, MENU_ROW + 48, "CONTROL PANEL // REWIND 1.0", dim[0], dim[1], dim[2]);
    const char *status = "STATUS: ACTIVE";
    const char *profile = "PROFILE: DEFAULT";
    draw_text(MENU_WIDTH - 14 - text_width(status), MENU_ROW + 16, status, theme[0], theme[1],
              theme[2]);
    draw_text(MENU_WIDTH - 14 - text_width(profile), MENU_ROW + 28, profile, dim[0], dim[1],
              dim[2]);
    panel_rect(10, MENU_ROW + 64, MENU_WIDTH - 20, 1, line);

    for (int visible = 0; visible < MENU_VISIBLE; ++visible) {
        const int i = g_menu_scroll + visible;
        if (i >= MENU_ITEMS) {
            break;
        }
        if (kMenuNames[i] == NULL || kMenuHints[i] == NULL) {
            continue;  // a table entry is missing; never feed NULL to draw_text
        }
        const int item_y = MENU_ROW + 72 + visible * 34;
        if (i == g_menu_selected) {
            panel_rect(8, item_y, MENU_WIDTH - 16, 32, selected_bg);
            panel_rect(8, item_y, 2, 32, theme);
        }
        draw_text(18, item_y + 6, kMenuNames[i], ink[0], ink[1], ink[2]);
        draw_text(18, item_y + 18, kMenuHints[i], dim[0], dim[1], dim[2]);

        const int on = kMenuTargets[i] != NULL ? *kMenuTargets[i] != 0 : 0;
        const int sx = MENU_WIDTH - 48;
        const int sy = item_y + 9;
        for (int row = 0; row < 14; ++row) {
            for (int column = 0; column < 28; ++column) {
                const int border = (row == 0 || row == 13 || column == 0 || column == 27);
                if (border) {
                    const uint8_t *color = on ? theme : switch_off;
                    put_pixel(sx + column, MENU_ROW + sy + row, color[0], color[1], color[2]);
                } else if (on) {
                    put_pixel(sx + column, MENU_ROW + sy + row, 24, 60, 56);
                } else {
                    put_pixel(sx + column, MENU_ROW + sy + row, body[0], body[1], body[2]);
                }
            }
        }
        const uint8_t *knob = on ? theme : knob_off;
        panel_rect(sx + (on ? 16 : 3), MENU_ROW + sy + 3, 8, 8, knob);
        // Current value, right-aligned just before the switch.
        char value_text[16];
        if (kMenuKinds[i] == MENU_KIND_VALUE) {
            snprintf(value_text, sizeof(value_text), "%.1fx", (double)g_speed_value);
        } else {
            snprintf(value_text, sizeof(value_text), "%s", on ? "ON" : "OFF");
        }
        const int state_x = sx - 10 - text_width(value_text);
        const uint8_t *state_color = on ? theme : knob_off;
        draw_text(state_x, item_y + 13, value_text, state_color[0], state_color[1],
                  state_color[2]);
    }
    // Scrollbar: only when the list does not fit.
    if (MENU_ITEMS > MENU_VISIBLE) {
        const int track_y = MENU_ROW + 72;
        const int track_h = MENU_VISIBLE * 34 - 4;
        panel_rect(MENU_WIDTH - 8, track_y, 2, track_h, line);
        int thumb_h = track_h * MENU_VISIBLE / MENU_ITEMS;
        if (thumb_h < 12) {
            thumb_h = 12;
        }
        const int max_scroll = MENU_ITEMS - MENU_VISIBLE;
        const int thumb_y = track_y + (track_h - thumb_h) * g_menu_scroll / (max_scroll > 0 ? max_scroll : 1);
        panel_rect(MENU_WIDTH - 8, thumb_y, 2, thumb_h, theme);
    }

    const int footer_y = MENU_ROW + MENU_HEIGHT - 32;
    panel_rect(10, footer_y, MENU_WIDTH - 20, 1, line);
    draw_text(16, footer_y + 9, "UP/DOWN  NAVIGATE    ENTER  TOGGLE    F11/ESC  CLOSE",
              dim[0], dim[1], dim[2]);

    int x = ((int)screen_width - MENU_WIDTH) / 2;
    int y = ((int)screen_height - MENU_HEIGHT) / 2;
    if (x < 4) {
        x = 4;
    }
    if (y < 4) {
        y = 4;
    }
    if (x + MENU_WIDTH > (int)screen_width - 4) {
        x = (int)screen_width - MENU_WIDTH - 4;
    }
    if (y + MENU_HEIGHT > (int)screen_height - 4) {
        y = (int)screen_height - MENU_HEIGHT - 4;
    }
    *out_x = x;
    *out_y = y;
    *out_w = MENU_WIDTH;
    *out_h = MENU_HEIGHT;
}
