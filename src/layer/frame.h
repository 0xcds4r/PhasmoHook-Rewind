// Per-frame rasterisation of every overlay element.
//
// Each helper paints its element into the mapped staging buffers (the panel
// buffer or the full-screen canvas) and hands back the tile/rectangle lists that
// the layer copies into the presented image. Nothing here records Vulkan work.
#pragma once

#include <stdint.h>

#include <vulkan/vulkan.h>

struct Chain;

// Per-frame values shared by the element helpers. `width`/`height` are the
// frozen swapchain extent the rasterisers have always been given.
typedef struct {
    uint32_t width;
    uint32_t height;
    int fps;
    int phase;
    int hunting;
    const char *room;
    const char *ghost;
    const char *ghost_room;
    const char *ghost_current;
    float sanity;
    int have_sanity;
    float stamina;
    int have_stamina;
    float temperature;
    int have_temperature;
    float hunt_eta;   // seconds until a hunt can start; -1 while hunting
    int hunt_eta_known;
    float ghost_speed;
    int have_speed;
    int panel_visible;
    int menu_open;
    int esp;
} FrameContext;

// Tile lists produced by the rasterisers. The arrays stay owned by frame.c and
// are valid until the next call for the same element.
typedef struct {
    const int *xs;
    const int *ys;
    const int *sizes;
    int count;
} FrameTiles;

// Status panel; returns the clipped-to-canvas size it painted (0x0 when hidden).
void frame_render_panel(FrameContext *ctx, int *out_width, int *out_height);

// F11 menu; leaves the rectangle zeroed when the menu is closed.
void frame_render_menu(const FrameContext *ctx, int *out_x, int *out_y, int *out_w,
                       int *out_h);

// Clears the presented image and paints the boot title on top of it.
void frame_render_boot_screen(VkCommandBuffer command, VkImage image);

int frame_render_toggles(const FrameContext *ctx, FrameTiles *out);
void frame_render_skeleton(const FrameContext *ctx, FrameTiles *out);
int frame_render_player_skeleton(const FrameContext *ctx, FrameTiles *out);
int frame_render_player_names(const FrameContext *ctx, FrameTiles *out);
int frame_render_notice(const FrameContext *ctx, FrameTiles *out);
int frame_render_loading(const FrameContext *ctx, FrameTiles *out);
int frame_render_emf(const FrameContext *ctx, int *rects, int max_rects);
int frame_render_ghost_marker(const FrameContext *ctx, FrameTiles *out, int *chip_x,
                              int *chip_y, int *chip_w, int *chip_h);
int frame_render_bone(const FrameContext *ctx, FrameTiles *out);
int frame_render_cursed(const FrameContext *ctx, FrameTiles *out);
int frame_render_fuse(const FrameContext *ctx, FrameTiles *out);
