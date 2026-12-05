// Buffer -> image copies for the overlay.
#include "copies.h"

#include "canvas.h"
#include "layer_internal.h"
#include "phasmohook/render.h"

void copies_flush_panel(void) {
    if (g_device.FlushMappedMemoryRanges != NULL) {
        VkMappedMemoryRange mapped = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = g_device.memory,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        g_device.FlushMappedMemoryRanges(g_device.device, 1, &mapped);
    }
}

void copies_flush_canvas(void) {
    if (g_device.FlushMappedMemoryRanges != NULL) {
        VkMappedMemoryRange canvas_range = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = g_device.canvas_memory,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
    }
}

void copies_panel(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  int panel_width, int panel_height) {
    // The panel can be wider than the current swapchain (the window starts small
    // and is resized), and an imageOffset/extent outside the image is invalid.
    if (panel_width > (int)chain->extent.width - 8) {
        panel_width = (int)chain->extent.width - 8;
    }
    if (panel_height > (int)chain->extent.height - 8) {
        panel_height = (int)chain->extent.height - 8;
    }
    if (panel_width > 0 && panel_height > 0) {
        // Bottom-left corner of the screen. The copy is split per row for the
        // clipped corner: those rows are one pixel shorter each, so the scene
        // shows through and the diagonal edge is a real cut instead of whatever
        // was left in the staging buffer.
        const int panel_x = 8;
        const int panel_y = (int)chain->extent.height - panel_height - 8;
        const int panel_fits =
            panel_y >= 0 && panel_y + panel_height <= (int)chain->extent.height;
        int row = 0;
        while (panel_fits && row < panel_height) {
            int strip_height = 1;
            int strip_width = panel_width;
            if (row < 7) {
                // +1: the diagonal outline pixel sits exactly at max_x for the
                // row and must be part of the copied strip.
                strip_width = panel_width - 6 + row;
                if (strip_width < 1) {
                    strip_width = 1;
                }
            } else {
                strip_height = panel_height - row;
            }
            if (panel_x + strip_width > (int)chain->extent.width) {
                strip_width = (int)chain->extent.width - panel_x;
            }
            VkBufferImageCopy strip = {
                .bufferOffset = (VkDeviceSize)((size_t)row * PANEL_MAX_WIDTH * 4),
                // Rows in the staging buffer are PANEL_MAX_WIDTH wide; without this
                // the copy would read them as panel_width and smear the text.
                .bufferRowLength = PANEL_MAX_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {panel_x, panel_y + row, 0},
                .imageExtent = {(uint32_t)strip_width, (uint32_t)strip_height, 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.buffer, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &strip);
            row += strip_height;
        }
    }
}

void copies_menu(VkCommandBuffer command, VkImage image, const struct Chain *chain, int menu_x,
                 int menu_y, int menu_w, int menu_h) {
    if (menu_w > 0 && menu_h > 0 && menu_x >= 0 && menu_y >= 0 &&
        menu_x + menu_w <= (int)chain->extent.width &&
        menu_y + menu_h <= (int)chain->extent.height) {
        int menu_row = 0;
        while (menu_row < menu_h) {
            int strip_height = 1;
            int strip_width = menu_w;
            if (menu_row < 16) {
                strip_width = menu_w - 15 + menu_row;
            } else {
                strip_height = menu_h - menu_row;
            }
            VkBufferImageCopy strip = {
                .bufferOffset =
                    (VkDeviceSize)((size_t)(MENU_ROW + menu_row) * PANEL_MAX_WIDTH * 4),
                .bufferRowLength = PANEL_MAX_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {menu_x, menu_y + menu_row, 0},
                .imageExtent = {(uint32_t)strip_width, (uint32_t)strip_height, 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.buffer, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &strip);
            menu_row += strip_height;
        }
    }
}

void copies_chip(VkCommandBuffer command, VkImage image, const struct Chain *chain, int chip_x,
                 int chip_y, int chip_w, int chip_h) {
    if (chip_w > 0 && chip_h > 0 && chip_x >= 0 && chip_y >= 0 &&
        chip_x + chip_w <= (int)chain->extent.width &&
        chip_y + chip_h <= (int)chain->extent.height) {
        copies_flush_panel();
        // Same trick as the panel: the first rows are one pixel shorter each
        // so the clipped corner is a real cut and not stale buffer pixels.
        int chip_row = 0;
        while (chip_row < chip_h) {
            int strip_height = 1;
            int strip_width = chip_w;
            if (chip_row < 6) {
                strip_width = chip_w - 5 + chip_row;
            } else {
                strip_height = chip_h - chip_row;
            }
            VkBufferImageCopy chip = {
                .bufferOffset =
                    (VkDeviceSize)((size_t)(GHOST_CHIP_ROW + chip_row) * PANEL_MAX_WIDTH * 4),
                .bufferRowLength = PANEL_MAX_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {chip_x, chip_y + chip_row, 0},
                .imageExtent = {(uint32_t)strip_width, (uint32_t)strip_height, 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.buffer, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &chip);
            chip_row += strip_height;
        }
    }
}

void copies_tiles(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const FrameTiles *tiles) {
    copies_flush_canvas();
    for (int i = 0; i < tiles->count; ++i) {
        const int half = tiles->sizes[i] / 2;
        const int x = tiles->xs[i] - half;
        const int y = tiles->ys[i] - half;
        if (x < 0 || y < 0 || x + tiles->sizes[i] > (int)chain->extent.width ||
            y + tiles->sizes[i] > (int)chain->extent.height) {
            continue;
        }
        VkBufferImageCopy region = {
            .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
            .bufferRowLength = CANVAS_WIDTH,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {x, y, 0},
            .imageExtent = {(uint32_t)tiles->sizes[i], (uint32_t)tiles->sizes[i], 1},
        };
        g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }
}

void copies_bones(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const FrameTiles *tiles) {
    (void)chain;
    copies_flush_canvas();
    for (int i = 0; i < tiles->count; ++i) {
        const int half = tiles->sizes[i] / 2;
        VkBufferImageCopy bone_region = {
            .bufferOffset = (VkDeviceSize)(((tiles->ys[i] - half) * CANVAS_WIDTH +
                                            (tiles->xs[i] - half)) * 4),
            .bufferRowLength = CANVAS_WIDTH,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {tiles->xs[i] - half, tiles->ys[i] - half, 0},
            .imageExtent = {(uint32_t)tiles->sizes[i], (uint32_t)tiles->sizes[i], 1},
        };
        g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bone_region);
    }
}

void copies_rects(VkCommandBuffer command, VkImage image, const struct Chain *chain,
                  const int *rects, int count) {
    copies_flush_canvas();
    for (int i = 0; i < count; ++i) {
        const int x = rects[i * 4 + 0];
        const int y = rects[i * 4 + 1];
        const int w = rects[i * 4 + 2];
        const int h = rects[i * 4 + 3];
        if (w <= 0 || h <= 0 || x + w > (int)chain->extent.width ||
            y + h > (int)chain->extent.height) {
            continue;
        }
        VkBufferImageCopy region = {
            .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
            .bufferRowLength = CANVAS_WIDTH,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {x, y, 0},
            .imageExtent = {(uint32_t)w, (uint32_t)h, 1},
        };
        g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    }
}
