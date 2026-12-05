// Buffer -> image copies for the overlay.
//
// Everything here records CmdCopyBufferToImage work (plus the host-side staging
// flushes) exactly once per element, in the order draw_overlay calls it. The
// buffer offsets, row strides and bounds guards are the contract with the
// rasterisers in frame.c/canvas.c.
#pragma once

#include <vulkan/vulkan.h>

#include "frame.h"

struct Chain;

// Flush the whole mapped staging buffer that the rasterisers just wrote.
void copies_flush_panel(void);
void copies_flush_canvas(void);

// Status panel, bottom-left corner. Clips the panel to the swapchain and copies
// the first rows one pixel shorter each for the clipped corner.
void copies_panel(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  int panel_width, int panel_height);

// F11 menu strip loop (clipped corner, PANEL_MAX_WIDTH row stride).
void copies_menu(VkCommandBuffer command, VkImage image, const struct Chain *chain, int menu_x,
                 int menu_y, int menu_w, int menu_h);

// Ghost marker chip strip loop (clipped corner).
void copies_chip(VkCommandBuffer command, VkImage image, const struct Chain *chain, int chip_x,
                 int chip_y, int chip_w, int chip_h);

// Per-tile canvas copies with the swapchain bounds guard.
void copies_tiles(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const FrameTiles *tiles);

// Ghost skeleton tiles: already clipped by prepare_skeleton_points, no guard.
void copies_bones(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const FrameTiles *tiles);

// EMF rectangles (x, y, w, h quads) with the swapchain bounds guard.
void copies_rects(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const int *rects, int count);
