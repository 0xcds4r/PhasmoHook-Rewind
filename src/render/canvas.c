#include "canvas.h"

#include <string.h>

#include "phasmohook/font8x8_basic.h"

// The staging buffers are owned by the device module and handed over once the
// Vulkan buffers are mapped.
static uint8_t *g_panel_pixels = NULL;
static uint8_t *g_canvas_pixels = NULL;

void canvas_bind(uint8_t *panel_pixels, uint8_t *canvas_pixels) {
    g_panel_pixels = panel_pixels;
    g_canvas_pixels = canvas_pixels;
}

int canvas_ready(void) { return g_canvas_pixels != NULL; }

const char *canvas_glyph(unsigned char character) {
    return font8x8_basic[character < 128 ? character : '?'];
}

void put_pixel(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= PANEL_MAX_WIDTH || y >= PANEL_MAX_HEIGHT) {
        return;
    }
    uint8_t *pixel = g_panel_pixels + ((size_t)y * PANEL_MAX_WIDTH + x) * 4;
    // B8G8R8A8_UNORM
    pixel[0] = b;
    pixel[1] = g;
    pixel[2] = r;
    pixel[3] = 255;
}

int text_width(const char *text) {
    return (int)strlen(text) * GLYPH_PX * TEXT_SCALE;
}

void draw_text(int origin_x, int origin_y, const char *text, uint8_t r, uint8_t g,
                      uint8_t b) {
    if (text == NULL) {
        return;
    }
    int x = origin_x;
    for (const char *cursor = text; *cursor != 0; ++cursor) {
        const char *glyph = canvas_glyph((unsigned char)*cursor);
        for (int row = 0; row < GLYPH_PX; ++row) {
            for (int column = 0; column < GLYPH_PX; ++column) {
                if ((glyph[row] & (1 << column)) == 0) {
                    continue;
                }
                for (int dy = 0; dy < TEXT_SCALE; ++dy) {
                    for (int dx = 0; dx < TEXT_SCALE; ++dx) {
                        put_pixel(x + column * TEXT_SCALE + dx, origin_y + row * TEXT_SCALE + dy,
                                  r, g, b);
                    }
                }
            }
        }
        x += GLYPH_PX * TEXT_SCALE;
    }
}

void canvas_plot(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= CANVAS_WIDTH || y >= CANVAS_HEIGHT) {
        return;
    }
    uint8_t *pixel = g_canvas_pixels + ((size_t)y * CANVAS_WIDTH + x) * 4;
    // The swapchain image is B8G8R8A8_UNORM; storing RGB here swapped red/blue.
    pixel[0] = b;
    pixel[1] = g;
    pixel[2] = r;
    pixel[3] = 255;
}

void overlay_canvas_pixel(int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    canvas_plot(x, y, r, g, b);
}

void canvas_line(int x0, int y0, int x1, int y1, uint8_t r, uint8_t g, uint8_t b) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    const int sx = x0 < x1 ? 1 : -1;
    const int sy = y0 < y1 ? 1 : -1;
    int error = dx - dy;
    for (;;) {
        canvas_plot(x0, y0, r, g, b);
        canvas_plot(x0 + 1, y0, r, g, b);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        const int doubled = 2 * error;
        if (doubled > -dy) {
            error -= dy;
            x0 += sx;
        }
        if (doubled < dx) {
            error += dx;
            y0 += sy;
        }
    }
}

void add_bone_tile(int *xs, int *ys, int *sizes, int *points, int max_points, int x, int y,
                   int size, uint8_t r, uint8_t g, uint8_t b, uint32_t swapchain_width,
                   uint32_t swapchain_height) {
    if (*points >= max_points) {
        return;
    }
    const int half = size / 2;
    if (x < half || y < half || x >= (int)swapchain_width - half ||
        y >= (int)swapchain_height - half) {
        return;
    }
    for (int k = 0; k < *points; ++k) {
        const int dx = xs[k] - x;
        const int dy = ys[k] - y;
        if (dx * dx + dy * dy <= 1 && sizes[k] == size) {
            return;  // already painted, the copy would be redundant
        }
    }
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            canvas_plot(x + dx, y + dy, r, g, b);
        }
    }
    xs[*points] = x;
    ys[*points] = y;
    sizes[*points] = size;
    ++*points;
}

void canvas_text_scaled(int origin_x, int origin_y, const char *value, int scale, uint8_t r,
                        uint8_t g, uint8_t b) {
    int x = origin_x;
    for (const char *cursor = value; *cursor != 0; ++cursor) {
        const char *glyph = canvas_glyph((unsigned char)*cursor);
        for (int row = 0; row < GLYPH_PX; ++row) {
            for (int column = 0; column < GLYPH_PX; ++column) {
                if ((glyph[row] & (1 << column)) == 0) {
                    continue;
                }
                for (int dy = 0; dy < scale; ++dy) {
                    for (int dx = 0; dx < scale; ++dx) {
                        canvas_plot(x + column * scale + dx, origin_y + row * scale + dy, r, g,
                                    b);
                    }
                }
            }
        }
        x += GLYPH_PX * scale;
    }
}

void marker_tile(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x, int y,
                 int size, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height) {
    if (*count >= max_tiles) {
        return;
    }
    const int half = size / 2;
    if (x < half || y < half || x >= (int)screen_width - half ||
        y >= (int)screen_height - half) {
        return;
    }
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            canvas_plot(x + dx, y + dy, r, g, b);
        }
    }
    xs[*count] = x;
    ys[*count] = y;
    sizes[*count] = size;
    ++*count;
}

void marker_line(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x0, int y0,
                 int x1, int y1, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height) {
    const int dx = x1 - x0;
    const int dy = y1 - y0;
    const int steps = (dx < 0 ? -dx : dx) > (dy < 0 ? -dy : dy) ? (dx < 0 ? -dx : dx)
                                                                : (dy < 0 ? -dy : dy);
    for (int i = 0; i <= steps; ++i) {
        const float t = steps > 0 ? (float)i / (float)steps : 0.0f;
        marker_tile(xs, ys, sizes, count, max_tiles, x0 + (int)(dx * t), y0 + (int)(dy * t), 3,
                    r, g, b, screen_width, screen_height);
    }
}

void marker_text(int *xs, int *ys, int *sizes, int *count, int max_tiles, int x, int y,
                 const char *value, uint8_t r, uint8_t g, uint8_t b, uint32_t screen_width,
                 uint32_t screen_height) {
    int cursor = x;
    for (const char *c = value; *c != 0; ++c) {
        const char *glyph = canvas_glyph((unsigned char)*c);
        for (int row = 0; row < GLYPH_PX; ++row) {
            for (int column = 0; column < GLYPH_PX; ++column) {
                if ((glyph[row] & (1 << column)) == 0) {
                    continue;
                }
                marker_tile(xs, ys, sizes, count, max_tiles, cursor + column, y + row, 2, r, g,
                            b, screen_width, screen_height);
            }
        }
        cursor += GLYPH_PX;
    }
}

void name_emit(void *context, int x, int y) {
    NameTiles *tiles = (NameTiles *)context;
    marker_tile(tiles->xs, tiles->ys, tiles->sizes, tiles->count, tiles->max, x, y, 1, tiles->r,
                tiles->g, tiles->b, tiles->screen_width, tiles->screen_height);
}
