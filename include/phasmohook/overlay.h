// Layer side of the overlay: the entry points call these.
#pragma once

#include <stdint.h>

#include <vulkan/vulkan.h>

struct Chain;

// Starts the background game-state reader (idempotent).
void start_state_thread(void);

// Draws the overlay into the presented swapchain image.
void draw_overlay(VkQueue queue, struct Chain *chain, uint32_t image_index, int fps);
