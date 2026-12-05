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
float g_state_ghost_speed = 0.0f;
char g_player_names[4][64];
int g_state_have_speed = 0;
int g_state_hunting = 0;
int g_state_phase = 0;
float g_state_interaction[3];
int g_state_have_interaction = 0;

// --- background state reader ------------------------------------------------

static void *state_thread(void *argument) {
    (void)argument;
    gamestate_init();
    int retry_in = 0;
    int dumps = 0;
    int test_notice = getenv("PHASMO_NOTICE_TEST") != NULL ? 1 : 0;
    for (;;) {
        crash_set_phase("state");
        GameState state;
        gamestate_poll(&state);
        bridge_set_bone_object(state.bone_object);
        bridge_set_cursed(state.cursed, state.cursed_count);
        bridge_cursed_flags(state.cursed_flags, state.cursed_count);
        bridge_set_fuse_object(state.fuse_object);
        bridge_set_players(state.players, state.player_count);
        pthread_mutex_lock(&g_hud_mutex);
        for (int i = 0; i < 4; ++i) {
            snprintf(g_player_names[i], sizeof(g_player_names[i]), "%s",
                     i < state.player_count ? state.player_names[i] : "");
        }
        pthread_mutex_unlock(&g_hud_mutex);
        if (dumps < 2 && state.have_player) {
            gamestate_dump_player();
            ++dumps;
        }
        if (test_notice && state.have_player) {
            snprintf(g_notice_text, sizeof(g_notice_text), "%s", "HUNT STARTED");
            g_notice_r = 255;
            g_notice_g = 90;
            g_notice_b = 90;
            g_notice_until = now_seconds() + 10.0;
        }
        if (!state.ready && retry_in-- <= 0) {
            // The level controller only exists inside a contract; keep looking
            // until it shows up, but do not scan every second.
            gamestate_tick();
            retry_in = 5;
        }
        pthread_mutex_lock(&g_hud_mutex);
        snprintf(g_state_room, sizeof(g_state_room), "%s",
                 state.have_player ? state.player_room : "-");
        snprintf(g_state_ghost, sizeof(g_state_ghost), "%s",
                 state.have_ghost ? state.ghost : "-");
        snprintf(g_state_ghost_room, sizeof(g_state_ghost_room), "%s",
                 state.have_ghost ? state.ghost_room : "-");
        snprintf(g_state_ghost_current, sizeof(g_state_ghost_current), "%s",
                 state.have_ghost ? state.ghost_current_room : "-");
        g_state_sanity = state.sanity;
        g_state_have_sanity = state.have_sanity;
        g_state_stamina = state.stamina;
        g_state_have_stamina = state.have_stamina;
        g_state_ghost_speed = state.ghost_speed;
        g_state_have_speed = state.have_ghost_speed;
        static int previous_hunting = 0;
        if (state.hunting != previous_hunting) {
            previous_hunting = state.hunting;
            snprintf(g_notice_text, sizeof(g_notice_text), "%s",
                     state.hunting ? "HUNT STARTED" : "HUNT ENDED");
            g_notice_r = state.hunting ? 255 : 127;
            g_notice_g = state.hunting ? 90 : 240;
            g_notice_b = state.hunting ? 90 : 224;
            g_notice_until = now_seconds() + 2.5;
            log_line("notice: %s", state.hunting ? "HUNT STARTED" : "HUNT ENDED");
        }
        g_state_hunting = state.hunting;
        g_state_phase = state.phase;
        if (state.have_interaction) {
            g_state_interaction[0] = state.interaction[0];
            g_state_interaction[1] = state.interaction[1];
            g_state_interaction[2] = state.interaction[2];
            g_state_have_interaction = 1;
        }
        pthread_mutex_unlock(&g_hud_mutex);
        pthread_mutex_lock(&g_hud_mutex);
        g_bridge_target = state.ghost_object != 0 ? state.ghost_object : state.player_object;
        g_bridge_ghost = state.ghost_object;
        g_player_camera = state.camera;
        g_player_object = state.player_object;
        pthread_mutex_unlock(&g_hud_mutex);
        sleep(1);
    }
    return NULL;
}

void start_state_thread(void) {
    static int started = 0;
    if (started) {
        return;
    }
    started = 1;

    pthread_t thread;
    if (pthread_create(&thread, NULL, state_thread, NULL) == 0) {
        pthread_detach(thread);
    }
}

// --- per-frame game polling -------------------------------------------------

static bool tracing(void) {
    static int enabled = -1;
    if (enabled < 0) {
        enabled = getenv("PHASMO_VK_TRACE") != NULL ? 1 : 0;
    }
    return enabled == 1;
}

static void overlay_update(uint32_t screen_width, uint32_t screen_height) {
    (void)screen_width;
    (void)screen_height;
    static int started = -1;
    if (started < 0) {
        const char *value = getenv("PHASMO_VK_BRIDGE");
        started = (value == NULL || value[0] != '0') ? 1 : 0;  // on by default
        if (!started) {
            return;
        }
    }
    if (!started) {
        return;
    }
    pthread_mutex_lock(&g_hud_mutex);
    const unsigned long long ghost = g_bridge_ghost;
    const unsigned long long target = g_bridge_target;
    pthread_mutex_unlock(&g_hud_mutex);

    // Only touch il2cpp once the ghost exists. Doing it for the player as soon
    // as the lobby loads made the game hang on the "Initializing..." screen.
    if (g_player_camera != 0) {
        bridge_set_camera(g_player_camera);
    }
    pthread_mutex_lock(&g_hud_mutex);
    const unsigned long long player_object = g_player_object;
    pthread_mutex_unlock(&g_hud_mutex);
    if (player_object != 0) {
        bridge_set_player(player_object);
    }
    hotkeys_poll();
    // Give the scene a few seconds to settle: resolving il2cpp and calling into
    // it while a level is still streaming is what this build does not survive.
    static double ghost_seen = 0.0;
    if (ghost == 0) {
        ghost_seen = 0.0;
    } else if (ghost_seen == 0.0) {
        ghost_seen = now_seconds();
    }
    const int settled = ghost != 0 && ghost_seen != 0.0 && now_seconds() - ghost_seen > 4.0;
    static double last_players = 0.0;
    static int last_players_phase = -1;
    static double players_phase_since = 0.0;
    const int players_phase_now = g_state_phase;
    if (players_phase_now != last_players_phase) {
        last_players_phase = players_phase_now;
        players_phase_since = now_seconds();
    }
    // The lobby needs a few seconds after load before il2cpp can be touched: doing
    // it during "Initializing..." used to wedge the game.
    const int lobby_ready =
        players_phase_now == 2 && now_seconds() - players_phase_since > 6.0;
    const int players_phase =
        players_phase_now == 4 || players_phase_now == 5 || lobby_ready;
    if (players_phase && g_players_esp && g_panel_visible &&
        now_seconds() - last_players > 0.1) {
        last_players = now_seconds();
        bridge_prepare();
        bridge_request_player_bones();
    }
    // The skeleton is rebuilt at 25 Hz: each bone is a managed call from the
    // presenting thread, and 70 times a second occasionally wedged the game.
    static double last_skeleton = 0.0;
    static double last_poll = 0.0;
    const double skeleton_now = now_seconds();
    if (!settled || !g_panel_visible) {
        // F6 off disables the whole world overlay; the F7/F8/F9 states are kept
        // and nothing needs to be fetched while hidden.
        skeleton_clear();
    } else if (g_esp) {
        if (skeleton_now - last_skeleton > (g_state_hunting ? 0.08 : 0.04)) {
            last_skeleton = skeleton_now;
            bridge_set_target(target);
            // First call resolves the runtime and installs the update hook; the hook
            // then performs the poll and the bone collection on the main thread.
            bridge_prepare();
            bridge_request_bones();
        }
    } else {
        skeleton_clear();
        // F7 off: still poll the ghost every 200 ms so the panel distance lives.
        if (skeleton_now - last_poll > 0.2) {
            last_poll = skeleton_now;
            bridge_set_target(target);
            bridge_prepare();
            bridge_request_poll();
        }
    }
}

// --- draw -------------------------------------------------------------------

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
    if (!g_panel_visible || phase == 0 || phase == 3) {
        // The boot screen is up: no status panel on top of it.
        panel_width = 0;
        panel_height = 0;
    } else {
        crash_set_phase("panel");
        // Sanity, stamina and the ghost speed only make sense inside a contract.
        const int in_contract = phase == 4 || phase == 5;
        float ghost_speed = g_state_ghost_speed;
        int have_speed = g_state_have_speed;
        float agent_speed = 0.0f;
        if (bridge_ghost_speed(&agent_speed)) {
            ghost_speed = agent_speed;
            have_speed = 1;
        }
        rasterize_panel(&panel_width, &panel_height, fps > 0 ? fps : 0, phase, room,
                        ghost_name[0] == '-' ? "-" : ghost_name,
                        phase == 4 ? bridge_ghost_distance() : -1.0f, ghost_room, hunting,
                        ghost_current, g_state_sanity,
                        in_contract ? g_state_have_sanity : 0, g_state_stamina,
                        in_contract ? g_state_have_stamina : 0, ghost_speed,
                        in_contract ? have_speed : 0);
    }
    int menu_x = 0;
    int menu_y = 0;
    int menu_w = 0;
    int menu_h = 0;
    if (g_menu_open) {
        rasterize_menu(&menu_x, &menu_y, &menu_w, &menu_h, chain->extent.width,
                       chain->extent.height);
    }
    if (g_device.FlushMappedMemoryRanges != NULL) {
        VkMappedMemoryRange mapped = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = g_device.memory,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        g_device.FlushMappedMemoryRanges(g_device.device, 1, &mapped);
    }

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
    // Boot screen: the game is black here, so clear the whole frame and only draw
    // the title on top of it.
    if ((g_state_phase == 0 || g_state_phase == 3) && g_device.CmdClearColorImage != NULL) {
        VkClearColorValue black;
        memset(&black, 0, sizeof(black));
        black.float32[0] = 0.0235f;  // #06080b
        black.float32[1] = 0.0314f;
        black.float32[2] = 0.0431f;
        black.float32[3] = 1.0f;
        const VkImageSubresourceRange clear_range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        g_device.CmdClearColorImage(command, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &black,
                                    1, &clear_range);
    }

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
        const int panel_fits = panel_y >= 0 && panel_y + panel_height <= (int)chain->extent.height;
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

    crash_set_phase("toggles");
    {
        static int toggle_xs[TOGGLE_TILE_MAX];
        static int toggle_ys[TOGGLE_TILE_MAX];
        static int toggle_sizes[TOGGLE_TILE_MAX];
        int toggle_count = 0;
        if (rasterize_toggles(chain->extent.width, chain->extent.height, toggle_xs, toggle_ys,
                              toggle_sizes, &toggle_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < toggle_count; ++i) {
                const int half = toggle_sizes[i] / 2;
                const int x = toggle_xs[i] - half;
                const int y = toggle_ys[i] - half;
                if (x < 0 || y < 0 || x + toggle_sizes[i] > (int)chain->extent.width ||
                    y + toggle_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)toggle_sizes[i], (uint32_t)toggle_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
    }

    crash_set_phase("menu-copy");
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

    VkImageMemoryBarrier to_present = to_transfer;
    to_present.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    to_present.dstAccessMask = 0;
    to_present.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    to_present.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    g_device.CmdPipelineBarrier(command, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1,
                                &to_present);

    crash_set_phase("skeleton");
    // Skeleton: one small copy per joint.
    if (!g_esp || !g_panel_visible || (g_state_phase != 4 && g_state_phase != 5)) {
        // F7 off (or the whole overlay hidden with F6): clear the cached bones,
        // otherwise the last projected skeleton keeps being copied every frame.
        skeleton_clear();
    } else {
        // Re-project the cached bone pairs with this frame's camera so the
        // skeleton tracks the view at full frame rate.
        float fresh[21 * 6] = {};
        unsigned generation = 0;
        const int fresh_pairs = bridge_cached_bones(fresh, 21, &generation);
        skeleton_update(fresh, fresh_pairs, generation, chain->extent.width,
                        chain->extent.height);
    }
    int bone_x[SKELETON_MAX_TILES];
    int bone_y[SKELETON_MAX_TILES];
    int bone_size[SKELETON_MAX_TILES];
    const int bone_raw = prepare_skeleton_points(bone_x, bone_y, bone_size, SKELETON_MAX_TILES,
                                                 chain->extent.width, chain->extent.height);
    const int bone_count = bone_raw & 0x3FFF;
    if (bone_count > 0 && g_device.FlushMappedMemoryRanges != NULL) {
        VkMappedMemoryRange canvas_range = {
            .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
            .memory = g_device.canvas_memory,
            .offset = 0,
            .size = VK_WHOLE_SIZE,
        };
        g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
    }
    static int bone_trace = 0;
    if (bone_trace++ < 5) {
        log_line("bones: %d tiles of %d segments, extent %ux%u, canvas %p, first %d,%d",
                 bone_count, skeleton_segment_count(), chain->extent.width, chain->extent.height,
                 (void *)g_device.canvas_pixels, bone_count > 0 ? bone_x[0] : -1,
                 bone_count > 0 ? bone_y[0] : -1);
    }
    for (int i = 0; i < bone_count; ++i) {
        const int half = bone_size[i] / 2;
        VkBufferImageCopy bone_region = {
            .bufferOffset = (VkDeviceSize)(((bone_y[i] - half) * CANVAS_WIDTH +
                                            (bone_x[i] - half)) * 4),
            .bufferRowLength = CANVAS_WIDTH,
            .bufferImageHeight = 0,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .imageOffset = {bone_x[i] - half, bone_y[i] - half, 0},
            .imageExtent = {(uint32_t)bone_size[i], (uint32_t)bone_size[i], 1},
        };
        g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                      VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bone_region);
    }

    crash_set_phase("player-skeleton");
    {
        static int player_xs[PLAYER_TILE_MAX];
        static int player_ys[PLAYER_TILE_MAX];
        static int player_sizes[PLAYER_TILE_MAX];
        int player_count = 0;
        if (rasterize_player_skeleton(chain->extent.width, chain->extent.height, player_xs,
                                      player_ys, player_sizes, &player_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < player_count; ++i) {
                const int half = player_sizes[i] / 2;
                const int x = player_xs[i] - half;
                const int y = player_ys[i] - half;
                if (x < 0 || y < 0 || x + player_sizes[i] > (int)chain->extent.width ||
                    y + player_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)player_sizes[i], (uint32_t)player_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
    }

    crash_set_phase("player-names");
    {
        static int name_xs[PLAYER_NAME_TILES];
        static int name_ys[PLAYER_NAME_TILES];
        static int name_sizes[PLAYER_NAME_TILES];
        int name_count = 0;
        if (rasterize_player_names(chain->extent.width, chain->extent.height, name_xs, name_ys,
                                   name_sizes, &name_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < name_count; ++i) {
                const int half = name_sizes[i] / 2;
                const int x = name_xs[i] - half;
                const int y = name_ys[i] - half;
                if (x < 0 || y < 0 || x + name_sizes[i] > (int)chain->extent.width ||
                    y + name_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)name_sizes[i], (uint32_t)name_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
    }

    crash_set_phase("notice");
    static int notice_xs[NOTICE_MAX_TILES];
    static int notice_ys[NOTICE_MAX_TILES];
    static int notice_sizes[NOTICE_MAX_TILES];
    int notice_count = 0;
    if (rasterize_notice(chain->extent.width, chain->extent.height, notice_xs, notice_ys,
                         notice_sizes, &notice_count) > 0) {
        if (g_device.FlushMappedMemoryRanges != NULL) {
            VkMappedMemoryRange canvas_range = {
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = g_device.canvas_memory,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
        }
        for (int i = 0; i < notice_count; ++i) {
            const int half = notice_sizes[i] / 2;
            const int x = notice_xs[i] - half;
            const int y = notice_ys[i] - half;
            if (x < 0 || y < 0 || x + notice_sizes[i] > (int)chain->extent.width ||
                y + notice_sizes[i] > (int)chain->extent.height) {
                continue;
            }
            VkBufferImageCopy notice_region = {
                .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                .bufferRowLength = CANVAS_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {x, y, 0},
                .imageExtent = {(uint32_t)notice_sizes[i], (uint32_t)notice_sizes[i], 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1,
                                          &notice_region);
        }
    }

    crash_set_phase("loading");
    static int load_xs[LOADING_MAX_TILES];
    static int load_ys[LOADING_MAX_TILES];
    static int load_sizes[LOADING_MAX_TILES];
    int load_count = 0;
    if (rasterize_loading(chain->extent.width, chain->extent.height, phase, load_xs, load_ys,
                          load_sizes, &load_count) > 0) {
        if (g_device.FlushMappedMemoryRanges != NULL) {
            VkMappedMemoryRange canvas_range = {
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = g_device.canvas_memory,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
        }
        for (int i = 0; i < load_count; ++i) {
            const int half = load_sizes[i] / 2;
            const int x = load_xs[i] - half;
            const int y = load_ys[i] - half;
            if (x < 0 || y < 0 || x + load_sizes[i] > (int)chain->extent.width ||
                y + load_sizes[i] > (int)chain->extent.height) {
                continue;
            }
            VkBufferImageCopy load_region = {
                .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                .bufferRowLength = CANVAS_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {x, y, 0},
                .imageExtent = {(uint32_t)load_sizes[i], (uint32_t)load_sizes[i], 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &load_region);
        }
    }

    crash_set_phase("emf");
    int emf_rects[32 * 4];
    const int emf_count = rasterize_emf(chain->extent.width, chain->extent.height, emf_rects,
                                        32);
    if (emf_count > 0) {
        if (g_device.FlushMappedMemoryRanges != NULL) {
            VkMappedMemoryRange canvas_range = {
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = g_device.canvas_memory,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
        }
        for (int i = 0; i < emf_count; ++i) {
            const int x = emf_rects[i * 4 + 0];
            const int y = emf_rects[i * 4 + 1];
            const int w = emf_rects[i * 4 + 2];
            const int h = emf_rects[i * 4 + 3];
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

    crash_set_phase("ghost-marker");
    int ghost_xs[MARKER_MAX_TILES];
    int ghost_ys[MARKER_MAX_TILES];
    int ghost_sizes[MARKER_MAX_TILES];
    int ghost_count = 0;
    int chip_x = 0;
    int chip_y = 0;
    int chip_w = 0;
    int chip_h = 0;
    if (rasterize_ghost_marker(chain->extent.width, chain->extent.height, ghost_xs, ghost_ys,
                               ghost_sizes, &ghost_count, &chip_x, &chip_y, &chip_w, &chip_h)) {
        if (g_device.FlushMappedMemoryRanges != NULL) {
            VkMappedMemoryRange canvas_range = {
                .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                .memory = g_device.canvas_memory,
                .offset = 0,
                .size = VK_WHOLE_SIZE,
            };
            g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
        }
        for (int i = 0; i < ghost_count; ++i) {
            const int half = ghost_sizes[i] / 2;
            const int x = ghost_xs[i] - half;
            const int y = ghost_ys[i] - half;
            if (x < 0 || y < 0 || x + ghost_sizes[i] > (int)chain->extent.width ||
                y + ghost_sizes[i] > (int)chain->extent.height) {
                continue;
            }
            VkBufferImageCopy region = {
                .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                .bufferRowLength = CANVAS_WIDTH,
                .bufferImageHeight = 0,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                .imageOffset = {x, y, 0},
                .imageExtent = {(uint32_t)ghost_sizes[i], (uint32_t)ghost_sizes[i], 1},
            };
            g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        }
        if (chip_w > 0 && chip_h > 0 && chip_x >= 0 && chip_y >= 0 &&
            chip_x + chip_w <= (int)chain->extent.width &&
            chip_y + chip_h <= (int)chain->extent.height) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange chip_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &chip_range);
            }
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

    crash_set_phase("bone");
    {
        int bone_xs[MARKER_MAX_TILES];
        int bone_ys[MARKER_MAX_TILES];
        int bone_sizes[MARKER_MAX_TILES];
        int bone_count = 0;
        if (rasterize_bone_marker(chain->extent.width, chain->extent.height, bone_xs, bone_ys,
                                  bone_sizes, &bone_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < bone_count; ++i) {
                const int half = bone_sizes[i] / 2;
                const int x = bone_xs[i] - half;
                const int y = bone_ys[i] - half;
                if (x < 0 || y < 0 || x + bone_sizes[i] > (int)chain->extent.width ||
                    y + bone_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)bone_sizes[i], (uint32_t)bone_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
    }

    crash_set_phase("cursed");
    {
        int cursed_xs[MARKER_MAX_TILES];
        int cursed_ys[MARKER_MAX_TILES];
        int cursed_sizes[MARKER_MAX_TILES];
        int cursed_count = 0;
        if (rasterize_cursed(chain->extent.width, chain->extent.height, cursed_xs, cursed_ys,
                             cursed_sizes, &cursed_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < cursed_count; ++i) {
                const int half = cursed_sizes[i] / 2;
                const int x = cursed_xs[i] - half;
                const int y = cursed_ys[i] - half;
                if (x < 0 || y < 0 || x + cursed_sizes[i] > (int)chain->extent.width ||
                    y + cursed_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)cursed_sizes[i], (uint32_t)cursed_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
    }

    {
        int fuse_xs[MARKER_MAX_TILES];
        int fuse_ys[MARKER_MAX_TILES];
        int fuse_sizes[MARKER_MAX_TILES];
        int fuse_count = 0;
        if (rasterize_fuse(chain->extent.width, chain->extent.height, fuse_xs, fuse_ys,
                           fuse_sizes, &fuse_count)) {
            if (g_device.FlushMappedMemoryRanges != NULL) {
                VkMappedMemoryRange canvas_range = {
                    .sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE,
                    .memory = g_device.canvas_memory,
                    .offset = 0,
                    .size = VK_WHOLE_SIZE,
                };
                g_device.FlushMappedMemoryRanges(g_device.device, 1, &canvas_range);
            }
            for (int i = 0; i < fuse_count; ++i) {
                const int half = fuse_sizes[i] / 2;
                const int x = fuse_xs[i] - half;
                const int y = fuse_ys[i] - half;
                if (x < 0 || y < 0 || x + fuse_sizes[i] > (int)chain->extent.width ||
                    y + fuse_sizes[i] > (int)chain->extent.height) {
                    continue;
                }
                VkBufferImageCopy region = {
                    .bufferOffset = (VkDeviceSize)((y * CANVAS_WIDTH + x) * 4),
                    .bufferRowLength = CANVAS_WIDTH,
                    .bufferImageHeight = 0,
                    .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                    .imageOffset = {x, y, 0},
                    .imageExtent = {(uint32_t)fuse_sizes[i], (uint32_t)fuse_sizes[i], 1},
                };
                g_device.CmdCopyBufferToImage(command, g_device.canvas, image,
                                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            }
        }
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
