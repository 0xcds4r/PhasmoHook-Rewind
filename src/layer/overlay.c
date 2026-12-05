// Frame orchestration: the background state reader and the per-frame draw.
//
// draw_overlay is called from vkQueuePresentKHR. It refreshes the game snapshot,
// rasterises every overlay layer into the two mapped staging buffers and records
// a single command buffer that copies them into the presented image.
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "canvas.h"
#include "copies.h"
#include "frame.h"
#include "layer_internal.h"
#include "phasmohook/bridge.h"
#include "phasmohook/crash.h"
#include "phasmohook/overlay.h"
#include "phasmohook/perf.h"
#include "phasmohook/render.h"
#include "phasmohook/state.h"
#include "render_internal.h"
#include "skeleton.h"

// --- live game snapshot -----------------------------------------------------

pthread_mutex_t g_hud_mutex = PTHREAD_MUTEX_INITIALIZER;

// Object tracked by the il2cpp bridge (ghost when present, otherwise player).
unsigned long long g_bridge_target = 0;
unsigned long long g_bridge_ghost = 0;
unsigned long long g_player_camera = 0;
unsigned long long g_player_object = 0;
char g_state_room[64] = "-";
char g_state_ghost[128] = "-";
char g_state_ghost_room[64] = "-";
char g_state_ghost_current[64] = "-";
float g_state_sanity = 0.0f;
int g_state_have_sanity = 0;
float g_state_stamina = 0.0f;
int g_state_have_stamina = 0;
float g_state_temperature = 0.0f;
int g_state_have_temperature = 0;
float g_state_hunt_eta = 0.0f;
int g_state_hunt_eta_known = 0;
float g_state_ghost_speed = 0.0f;
char g_player_names[4][64];
int g_state_have_speed = 0;
int g_state_hunting = 0;
int g_state_phase = 0;
float g_state_interaction[3];
int g_state_have_interaction = 0;

// --- per-frame game polling -------------------------------------------------

static bool tracing(void) {
    static int enabled = -1;
    if (enabled < 0) {
        enabled = getenv("PHASMO_VK_TRACE") != NULL ? 1 : 0;
    }
    return enabled == 1;
}

// --- draw -------------------------------------------------------------------

void overlay_update(uint32_t screen_width, uint32_t screen_height);

void draw_overlay(VkQueue queue, struct Chain *chain, uint32_t image_index, int fps) {
    crash_set_phase("present");
    start_state_thread();
    perf_apply_thread();
    if (chain != NULL && (chain->extent.width <= 0 || chain->extent.height <= 0)) {
        return;
    }
    // Every copy source is the fixed canvas; a larger swapchain would read past it.
    if (chain != NULL && (chain->extent.width > CANVAS_WIDTH ||
                          chain->extent.height > CANVAS_HEIGHT)) {
        static int logged = 0;
        if (!logged) {
            logged = 1;
            log_line("overlay: swapchain %ux%u exceeds the %dx%d canvas, overlay disabled",
                     chain->extent.width, chain->extent.height, CANVAS_WIDTH, CANVAS_HEIGHT);
        }
        return;
    }
    if (chain != NULL) {
        overlay_update(chain->extent.width, chain->extent.height);
    }
    static int trace_budget = 20;
    const bool trace = tracing() && trace_budget-- > 0;
    if (trace) {
        log_line("draw: chain=%p index=%u family=%u", (void *)chain, image_index,
                 g_device.queue_family);
    }
    const uint32_t family = family_for_queue(queue);
    if (chain == NULL || image_index >= chain->image_count) {
        return;
    }
    if (family != g_device.queue_family) {
        // The queue used for presentation belongs to another family than the
        // ones seen so far: rebuild the pool for it.
        g_device.queue_family = family;
        if (g_device.buffer != NULL) {
            destroy_resources();
        }
    }
    if (!create_resources()) {
        return;
    }
    if (family != g_pool_family) {
        if (g_device.DestroyCommandPool != NULL && g_device.pool != NULL) {
            g_device.DestroyCommandPool(g_device.device, g_device.pool, NULL);
            g_device.pool = NULL;
            memset(g_device.commands, 0, sizeof(g_device.commands));
            memset(g_device.fences, 0, sizeof(g_device.fences));
            g_device.frame_index = 0;
            create_resources();
        }
    }
    if (g_device.CmdPipelineBarrier == NULL || g_device.CmdCopyBufferToImage == NULL ||
        g_device.QueueSubmit == NULL || g_device.pixels == NULL) {
        if (trace) {
            log_line("draw: missing functions");
        }
        return;
    }
    if (trace) {
        log_line("draw: resources ok, image %p", (void *)chain->images[image_index]);
    }
    VkImage image = chain->images[image_index];
    if (image == VK_NULL_HANDLE) {
        return;
    }

    int panel_width = 0;
    int panel_height = 0;
    char room[64];
    char ghost_name[128];
    char ghost_room[64];
    char ghost_current[64];
    int hunting = 0;
    int phase = 0;
    pthread_mutex_lock(&g_hud_mutex);
    snprintf(room, sizeof(room), "%s", g_state_room);
    snprintf(ghost_name, sizeof(ghost_name), "%s", g_state_ghost);
    snprintf(ghost_room, sizeof(ghost_room), "%s", g_state_ghost_room);
    snprintf(ghost_current, sizeof(ghost_current), "%s", g_state_ghost_current);
    hunting = g_state_hunting;
    phase = g_state_phase;
    pthread_mutex_unlock(&g_hud_mutex);
    panel_fps_sample(fps);
    settings_tick();
    hotkeys_poll();
    bridge_set_phase(phase);

    FrameContext ctx = {
        .width = chain->extent.width,
        .height = chain->extent.height,
        .fps = fps,
        .phase = phase,
        .hunting = hunting,
        .room = room,
        .ghost = ghost_name,
        .ghost_room = ghost_room,
        .ghost_current = ghost_current,
        .sanity = g_state_sanity,
        .have_sanity = g_state_have_sanity,
        .stamina = g_state_stamina,
        .have_stamina = g_state_have_stamina,
        .temperature = g_state_temperature,
        .have_temperature = g_state_have_temperature,
        .hunt_eta = g_state_hunt_eta,
        .hunt_eta_known = g_state_hunt_eta_known,
        .ghost_speed = g_state_ghost_speed,
        .have_speed = g_state_have_speed,
        .panel_visible = g_panel_visible,
        .menu_open = g_menu_open,
        .esp = g_esp,
    };
    frame_render_panel(&ctx, &panel_width, &panel_height);
    int menu_x = 0;
    int menu_y = 0;
    int menu_w = 0;
    int menu_h = 0;
    frame_render_menu(&ctx, &menu_x, &menu_y, &menu_w, &menu_h);
    copies_flush_panel();

    // A command buffer may only be re-recorded once the GPU has finished with it.
    // Submitting one buffer every frame without ever checking the fence reused an
    // in-flight buffer, which corrupts the command stream (the driver then reports
    // an invalid push buffer and the display hangs). Three slots, and a busy slot
    // is skipped for this frame instead of waiting - waiting in Present deadlocks.
    static int device_lost = 0;
    if (device_lost) {
        return;
    }
    if (!g_device.resources_complete) {
        return;
    }
    uint32_t slot = g_device.frame_index % OVERLAY_FRAMES;
    if (g_device.GetFenceStatus != NULL && g_device.ResetFences != NULL &&
        g_device.GetFenceStatus(g_device.device, g_device.fences[slot]) != VK_SUCCESS) {
        return;
    }
    if (g_device.ResetFences == NULL ||
        g_device.ResetFences(g_device.device, 1, &g_device.fences[slot]) != VK_SUCCESS) {
        return;
    }
    ++g_device.frame_index;
    const VkCommandBuffer command = g_device.commands[slot];

    VkCommandBufferBeginInfo begin_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    if (g_device.BeginCommandBuffer(command, &begin_info) != VK_SUCCESS) {
        if (trace) {
            log_line("draw: begin failed");
        }
        return;
    }

    VkImageSubresourceRange range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageMemoryBarrier to_transfer = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_MEMORY_READ_BIT,
        .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = image,
        .subresourceRange = range,
    };
    g_device.CmdPipelineBarrier(command, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                                VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                                &to_transfer);
    frame_render_boot_screen(command, image);
    copies_panel(command, image, chain, panel_width, panel_height);

    FrameTiles tiles;
    if (frame_render_toggles(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }

    crash_set_phase("menu-copy");
    copies_menu(command, image, chain, menu_x, menu_y, menu_w, menu_h);

    VkImageMemoryBarrier to_present = to_transfer;
    to_present.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_present.dstAccessMask = 0;
    to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    g_device.CmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1,
                                &to_present);

    frame_render_skeleton(&ctx, &tiles);
    if (tiles.count > 0) {
        copies_bones(command, image, chain, &tiles);
    }
    if (frame_render_player_skeleton(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }
    if (frame_render_player_names(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }
    if (frame_render_notice(&ctx, &tiles) > 0) {
        copies_tiles(command, image, chain, &tiles);
    }
    if (frame_render_loading(&ctx, &tiles) > 0) {
        copies_tiles(command, image, chain, &tiles);
    }
    int emf_rects[32 * 4];
    const int emf_count = frame_render_emf(&ctx, emf_rects, 32);
    if (emf_count > 0) {
        copies_rects(command, image, chain, emf_rects, emf_count);
    }
    int chip_x = 0;
    int chip_y = 0;
    int chip_w = 0;
    int chip_h = 0;
    if (frame_render_ghost_marker(&ctx, &tiles, &chip_x, &chip_y, &chip_w, &chip_h)) {
        copies_tiles(command, image, chain, &tiles);
        copies_chip(command, image, chain, chip_x, chip_y, chip_w, chip_h);
    }
    if (frame_render_bone(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }
    if (frame_render_cursed(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }
    if (frame_render_fuse(&ctx, &tiles)) {
        copies_tiles(command, image, chain, &tiles);
    }

    if (g_device.EndCommandBuffer(command) != VK_SUCCESS) {
        return;
    }
    if (trace) {
        log_line("draw: recorded");
    }

    crash_set_phase("submit");
    VkSubmitInfo submit_info = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &command,
    };
    if (trace) {
        log_line("draw: submitting to queue %p cb %p", (void *)queue, (void *)command);
    }
    VkResult submit_result = g_device.QueueSubmit(queue, 1, &submit_info, g_device.fences[slot]);
    if (trace) {
        log_line("draw: submit returned %d", (int)submit_result);
    }
    if (submit_result == VK_ERROR_DEVICE_LOST) {
        device_lost = 1;
        log_line("overlay: device lost, overlay disabled");
        return;
    }
    if (submit_result != VK_SUCCESS) {
        return;
    }
    // Waiting for the fence inside Present deadlocks against the present path
    // in DXVK, so the copy is submitted asynchronously. The GPU executes it in
    // queue order, before the present that follows.
    if (trace) {
        log_line("draw: submitted");
    }
}
