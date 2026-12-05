// Canvas and panel staging primitives.
//
// The overlay is painted into two mapped buffers: the panel buffer (the status
// panel, the menu and the meter chip) and the full-screen canvas (skeletons,
// markers and every other tile). Both are plain BGRA pixels; nothing here knows
// about Vulkan beyond the buffer sizes.
#pragma once

#include <stdint.h>

#define TEXT_SCALE 1
#define GLYPH_PX 8
#define CHAR_W (GLYPH_PX * TEXT_SCALE)
#define LINE_HEIGHT (GLYPH_PX * TEXT_SCALE + 2)
#define PANEL_PADDING 8
// Absolute screen coordinates for the coral: the swapchain is at most 1920x1200
// here, so the canvas matches that and the copies need no offset math.
#define CANVAS_WIDTH 1920
#define CANVAS_HEIGHT 1200
#define PANEL_MAX_WIDTH 1400
#define PANEL_MAX_HEIGHT 720

// Mapped staging buffers. `canvas_bind` is called by the device code once the
// buffers are mapped (and with NULL when they are destroyed).
void canvas_bind(uint8_t *panel_pixels, uint8_t *canvas_pixels);
int canvas_ready(void);

// Bitmap glyph for an ASCII character; out-of-range bytes map to '?'.
const char *canvas_glyph(unsigned char character);

// Panel buffer primitives (bounded by PANEL_MAX_WIDTH/HEIGHT).
void put_pixel(int x, int y, uint8_t r, uint8_t g, uint8_t b);
int text_width(const char *text);
void draw_text(int origin_x, int origin_y, const char *text, uint8_t r, uint8_t g, uint8_t b);

// Full-screen canvas primitives (bounded by CANVAS_WIDTH/HEIGHT).
void canvas_plot(int x, int y, uint8_t r, uint8_t g, uint8_t b);
void overlay_canvas_pixel(int x, int y, uint8_t r, uint8_t g, uint8_t b);
void canvas_line(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b);
void canvas_text_scaled(int origin_x, int origin_y, const char *value, int scale, uint8_t r,
                        uint8_t g, uint8_t b);

// Tile helpers: every copied square must be fully covered by the stroke, so
// markers are painted as small opaque tiles and recorded for the copy pass.
void add_bone_tile(int *xs, int *ys, int *sizes, int *points, int max_points, int x, int y,
                   int size, uint8_t r, uint8_t g, uint8_t b, uint32_t swapchain_width,
                   uint32_t swapchain_height);
void marker_tile(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x, int y,
                 int size, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height);
void marker_line(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x0, int y0,
                 int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height);
void marker_text(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x, int y,
                 const char *value, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height);

// Context used by the FreeType fallback callbacks (nicknames, toggles).
typedef struct {
    int *xs;
    int *ys;
    int *sizes;
    int *count;
    int max;
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint32_t screen_width;
    uint32_t screen_height;
} NameTiles;

void name_emit(void *context, int x, int y);
