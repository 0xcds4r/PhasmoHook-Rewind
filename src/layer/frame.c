// Rasterisation of every overlay element into the mapped staging buffers.
#include "frame.h"

#include <stdint.h>
#include <string.h>

#include "layer_internal.h"
#include "phasmohook/bridge.h"
#include "phasmohook/crash.h"
#include "phasmohook/render.h"
#include "render_internal.h"
#include "skeleton.h"

void frame_render_panel(FrameContext *ctx, int *out_width, int *out_height) {
    int panel_width = 0;
    int panel_height = 0;
    if (!ctx->panel_visible || ctx->phase == 0 || ctx->phase == 3) {
        // The boot screen is up: no status panel on top of it.
        panel_width = 0;
        panel_height = 0;
    } else {
        crash_set_phase("panel");
        // Sanity, stamina and the ghost speed only make sense inside a contract.
        const int in_contract = ctx->phase == 4 || ctx->phase == 5;
        float ghost_speed = ctx->ghost_speed;
        int have_speed = ctx->have_speed;
        float agent_speed = 0.0f;
        if (bridge_ghost_speed(&agent_speed)) {
            ghost_speed = agent_speed;
            have_speed = 1;
        }
        rasterize_panel(&panel_width, &panel_height, ctx->fps > 0 ? ctx->fps : 0, ctx->phase,
                        ctx->room, ctx->ghost[0] == '-' ? "-" : ctx->ghost,
                        ctx->phase == 4 ? bridge_ghost_distance() : -1.0f, ctx->ghost_room,
                        ctx->hunting, ctx->ghost_current, ctx->sanity,
                        in_contract ? ctx->have_sanity : 0, ctx->stamina,
                        in_contract ? ctx->have_stamina : 0, ctx->temperature,
                        in_contract ? ctx->have_temperature : 0, ctx->hunt_eta,
                        in_contract ? ctx->hunt_eta_known : 0, ghost_speed,
                        in_contract ? have_speed : 0);
    }
    *out_width = panel_width;
    *out_height = panel_height;
}

void frame_render_menu(const FrameContext *ctx, int *out_x, int *out_y, int *out_w,
                       int *out_h) {
    int menu_x = 0;
    int menu_y = 0;
    int menu_w = 0;
    int menu_h = 0;
    if (ctx->menu_open) {
        rasterize_menu(&menu_x, &menu_y, &menu_w, &menu_h, ctx->width, ctx->height);
    }
    *out_x = menu_x;
    *out_y = menu_y;
    *out_w = menu_w;
    *out_h = menu_h;
}

void frame_render_boot_screen(VkCommandBuffer command, VkImage image) {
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
}

int frame_render_toggles(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("toggles");
    static int toggle_xs[TOGGLE_TILE_MAX];
    static int toggle_ys[TOGGLE_TILE_MAX];
    static int toggle_sizes[TOGGLE_TILE_MAX];
    int toggle_count = 0;
    const int painted = rasterize_toggles(ctx->width, ctx->height, toggle_xs, toggle_ys,
                                          toggle_sizes, &toggle_count);
    out->xs = toggle_xs;
    out->ys = toggle_ys;
    out->sizes = toggle_sizes;
    out->count = toggle_count;
    return painted;
}

void frame_render_skeleton(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("skeleton");
    // Skeleton: one small copy per joint.
    if (!ctx->esp || !ctx->panel_visible || (ctx->phase != 4 && ctx->phase != 5)) {
        // F7 off (or the whole overlay hidden with F6): clear the cached bones,
        // otherwise the last projected skeleton keeps being copied every frame.
        skeleton_clear();
    } else {
        // Re-project the cached bone pairs with this frame's camera so the
        // skeleton tracks the view at full frame rate.
        float fresh[21 * 6] = {};
        unsigned generation = 0;
        const int fresh_pairs = bridge_cached_bones(fresh, 21, &generation);
        skeleton_update(fresh, fresh_pairs, generation, ctx->width, ctx->height);
    }
    static int bone_x[SKELETON_MAX_TILES];
    static int bone_y[SKELETON_MAX_TILES];
    static int bone_size[SKELETON_MAX_TILES];
    const int bone_raw = prepare_skeleton_points(bone_x, bone_y, bone_size,
                                                 SKELETON_MAX_TILES, ctx->width, ctx->height);
    const int bone_count = bone_raw & 0x3FFF;
    static int bone_trace = 0;
    if (bone_trace++ < 5) {
        log_line("bones: %d tiles of %d segments, extent %ux%u, canvas %p, first %d,%d",
                 bone_count, skeleton_segment_count(), ctx->width, ctx->height,
                 (void *)g_device.canvas_pixels, bone_count > 0 ? bone_x[0] : -1,
                 bone_count > 0 ? bone_y[0] : -1);
    }
    out->xs = bone_x;
    out->ys = bone_y;
    out->sizes = bone_size;
    out->count = bone_count;
}

int frame_render_player_skeleton(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("player-skeleton");
    static int player_xs[PLAYER_TILE_MAX];
    static int player_ys[PLAYER_TILE_MAX];
    static int player_sizes[PLAYER_TILE_MAX];
    int player_count = 0;
    const int painted = rasterize_player_skeleton(ctx->width, ctx->height, player_xs,
                                                  player_ys, player_sizes, &player_count);
    out->xs = player_xs;
    out->ys = player_ys;
    out->sizes = player_sizes;
    out->count = player_count;
    return painted;
}

int frame_render_player_names(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("player-names");
    static int name_xs[PLAYER_NAME_TILES];
    static int name_ys[PLAYER_NAME_TILES];
    static int name_sizes[PLAYER_NAME_TILES];
    int name_count = 0;
    const int painted = rasterize_player_names(ctx->width, ctx->height, name_xs, name_ys,
                                               name_sizes, &name_count);
    out->xs = name_xs;
    out->ys = name_ys;
    out->sizes = name_sizes;
    out->count = name_count;
    return painted;
}

int frame_render_notice(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("notice");
    static int notice_xs[NOTICE_MAX_TILES];
    static int notice_ys[NOTICE_MAX_TILES];
    static int notice_sizes[NOTICE_MAX_TILES];
    int notice_count = 0;
    const int painted = rasterize_notice(ctx->width, ctx->height, notice_xs, notice_ys,
                                         notice_sizes, &notice_count);
    out->xs = notice_xs;
    out->ys = notice_ys;
    out->sizes = notice_sizes;
    out->count = notice_count;
    return painted;
}

int frame_render_loading(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("loading");
    static int load_xs[LOADING_MAX_TILES];
    static int load_ys[LOADING_MAX_TILES];
    static int load_sizes[LOADING_MAX_TILES];
    int load_count = 0;
    const int painted = rasterize_loading(ctx->width, ctx->height, ctx->phase, load_xs,
                                          load_ys, load_sizes, &load_count);
    out->xs = load_xs;
    out->ys = load_ys;
    out->sizes = load_sizes;
    out->count = load_count;
    return painted;
}

int frame_render_emf(const FrameContext *ctx, int *rects, int max_rects) {
    crash_set_phase("emf");
    return rasterize_emf(ctx->width, ctx->height, rects, max_rects);
}

int frame_render_ghost_marker(const FrameContext *ctx, FrameTiles *out, int *chip_x,
                              int *chip_y, int *chip_w, int *chip_h) {
    crash_set_phase("ghost-marker");
    static int ghost_xs[MARKER_MAX_TILES];
    static int ghost_ys[MARKER_MAX_TILES];
    static int ghost_sizes[MARKER_MAX_TILES];
    int ghost_count = 0;
    int local_x = 0;
    int local_y = 0;
    int local_w = 0;
    int local_h = 0;
    const int painted = rasterize_ghost_marker(ctx->width, ctx->height, ghost_xs, ghost_ys,
                                               ghost_sizes, &ghost_count, &local_x, &local_y,
                                               &local_w, &local_h);
    out->xs = ghost_xs;
    out->ys = ghost_ys;
    out->sizes = ghost_sizes;
    out->count = ghost_count;
    *chip_x = local_x;
    *chip_y = local_y;
    *chip_w = local_w;
    *chip_h = local_h;
    return painted;
}

int frame_render_bone(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("bone");
    static int bone_xs[MARKER_MAX_TILES];
    static int bone_ys[MARKER_MAX_TILES];
    static int bone_sizes[MARKER_MAX_TILES];
    int bone_count = 0;
    const int painted = rasterize_bone_marker(ctx->width, ctx->height, bone_xs, bone_ys,
                                              bone_sizes, &bone_count);
    out->xs = bone_xs;
    out->ys = bone_ys;
    out->sizes = bone_sizes;
    out->count = bone_count;
    return painted;
}

int frame_render_cursed(const FrameContext *ctx, FrameTiles *out) {
    crash_set_phase("cursed");
    static int cursed_xs[MARKER_MAX_TILES];
    static int cursed_ys[MARKER_MAX_TILES];
    static int cursed_sizes[MARKER_MAX_TILES];
    int cursed_count = 0;
    const int painted = rasterize_cursed(ctx->width, ctx->height, cursed_xs, cursed_ys,
                                         cursed_sizes, &cursed_count);
    out->xs = cursed_xs;
    out->ys = cursed_ys;
    out->sizes = cursed_sizes;
    out->count = cursed_count;
    return painted;
}

int frame_render_fuse(const FrameContext *ctx, FrameTiles *out) {
    static int fuse_xs[MARKER_MAX_TILES];
    static int fuse_ys[MARKER_MAX_TILES];
    static int fuse_sizes[MARKER_MAX_TILES];
    int fuse_count = 0;
    const int painted = rasterize_fuse(ctx->width, ctx->height, fuse_xs, fuse_ys,
                                       fuse_sizes, &fuse_count);
    out->xs = fuse_xs;
    out->ys = fuse_ys;
    out->sizes = fuse_sizes;
    out->count = fuse_count;
    return painted;
}
