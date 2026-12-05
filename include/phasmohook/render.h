// Public interface of the overlay renderer.
//
// The layer (src/layer) only needs this header plus overlay.h: it hands the
// current game snapshot to the rasterizers, gets back tile/rectangle lists and
// copies the painted buffers into the swapchain image.
#pragma once

#include <stdint.h>

// --- status panel -----------------------------------------------------------

// Theme colour for a phase/hunt state.
void panel_theme(int phase, int hunting, uint8_t out[3]);
// Filled rectangle in the panel staging buffer.
void panel_rect(int x, int y, int w, int h, const uint8_t color[3]);

void rasterize_panel(int *width, int *height, int fps, int phase, const char *room,
                     const char *ghost, float distance, const char *favourite, int hunting,
                     const char *ghost_room, float sanity, int have_sanity,
                     float stamina, int have_stamina, float temperature,
                     int have_temperature, float hunt_eta, int hunt_eta_known,
                     float ghost_speed, int have_speed);

// Rolls the FPS sparkline; call once per presented frame.
void panel_fps_sample(int fps);

// --- F11 control menu -------------------------------------------------------

#define MENU_ROW 300
#define MENU_WIDTH 560
#define MENU_HEIGHT 344

void rasterize_menu(int *out_x, int *out_y, int *out_w, int *out_h, uint32_t screen_width,
                    uint32_t screen_height);

// --- HUD --------------------------------------------------------------------

#define NOTICE_MAX_TILES 6000
#define LOADING_MAX_TILES 4096
#define TOGGLE_TILE_MAX 4000

int rasterize_toggles(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                      int *sizes, int *out_count);
int rasterize_notice(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                     int *sizes, int *out_count);
int rasterize_loading(uint32_t screen_width, uint32_t screen_height, int phase, int *xs,
                      int *ys, int *sizes, int *out_count);

// --- markers ----------------------------------------------------------------

#define MARKER_MAX_TILES 1400
#define GHOST_CHIP_ROW 160
#define PLAYER_TILE_MAX 2600
#define PLAYER_NAME_TILES 6000

int rasterize_emf(uint32_t screen_width, uint32_t screen_height, int *rects, int max_rects);
int rasterize_ghost_marker(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                           int *sizes, int *out_count, int *chip_x, int *chip_y,
                           int *chip_w, int *chip_h);
int rasterize_bone_marker(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                          int *sizes, int *out_count);
int rasterize_cursed(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                     int *sizes, int *out_count);
int rasterize_fuse(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                   int *sizes, int *out_count);
int rasterize_player_skeleton(uint32_t screen_width, uint32_t screen_height, int *xs,
                              int *ys, int *sizes, int *out_count);
int rasterize_player_names(uint32_t screen_width, uint32_t screen_height, int *xs, int *ys,
                           int *sizes, int *out_count);

// --- settings / hotkeys -----------------------------------------------------

void settings_tick(void);
void hotkeys_poll(void);
