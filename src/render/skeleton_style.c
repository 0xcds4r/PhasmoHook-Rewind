// Wraith-style rasteriser for the ghost skeleton: tapered, side-tinted layers
// and a pulse that runs outward from the hips. Kept apart from the cache in
// skeleton.c so the projection path and the paint path stay independent.
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/bridge.h"
#include "render_internal.h"
#include "skeleton.h"

// --- Wraith style -----------------------------------------------------------
//
// Tapered bones tinted by side, a three-layer halo, downward fade along each
// bone and a pulse that runs outward from the hips. Everything still goes
// through fully covered squares, because a buffer->image copy cannot blend and
// must never copy a transparent pixel over the game.

typedef struct {
    uint8_t r, g, b;
} Rgb;

// Same order as kBonePairs in src/hooks/bones.c.
static const int kSegments[21][2] = {
    {10, 9},  {9, 54},  {54, 8}, {8, 7},  {7, 0},
    {8, 11},  {11, 13}, {13, 15}, {15, 17},
    {8, 12},  {12, 14}, {14, 16}, {16, 18},
    {0, 1},   {1, 3},   {3, 5},  {5, 19},
    {0, 2},   {2, 4},   {4, 6},  {6, 20},
};

// Stroke width per joint in pixels (1080p), matching the Wraith mock-up.
static const float kNodeWidth[64] = {
    [0] = 7.0f,   [7] = 6.0f,   [8] = 6.5f,  [54] = 5.5f,
    [9] = 3.4f,   [10] = 2.4f,  [11] = 3.2f, [12] = 3.2f,
    [13] = 3.8f,  [14] = 3.8f,  [15] = 3.0f, [16] = 3.0f,
    [17] = 2.0f,  [18] = 2.0f,  [1] = 5.2f,  [2] = 5.2f,
    [3] = 4.0f,   [4] = 4.0f,   [5] = 2.8f,  [6] = 2.8f,
    [19] = 1.6f,  [20] = 1.6f,
};

static int g_depth[64];
static float g_max_depth = 1.0f;
static int g_depth_ready = 0;

static void build_depth(void) {
    if (g_depth_ready) {
        return;
    }
    g_depth_ready = 1;
    for (int i = 0; i < 64; ++i) {
        g_depth[i] = -1;
    }
    int queue[64];
    int head = 0;
    int tail = 0;
    g_depth[0] = 0;
    queue[tail++] = 0;
    while (head < tail) {
        const int node = queue[head++];
        for (int i = 0; i < 21; ++i) {
            const int a = kSegments[i][0];
            const int b = kSegments[i][1];
            if (a == node && g_depth[b] < 0) {
                g_depth[b] = g_depth[node] + 1;
                queue[tail++] = b;
            } else if (b == node && g_depth[a] < 0) {
                g_depth[a] = g_depth[node] + 1;
                queue[tail++] = a;
            }
        }
    }
    g_max_depth = 1.0f;
    for (int i = 0; i < 64; ++i) {
        if (g_depth[i] < 0) {
            g_depth[i] = 0;
        } else if ((float)g_depth[i] > g_max_depth) {
            g_max_depth = (float)g_depth[i];
        }
    }
}

static int group_of(int node) {
    switch (node) {
        case 1:
        case 3:
        case 5:
        case 19:
        case 11:
        case 13:
        case 15:
        case 17:
            return 1;  // left
        case 2:
        case 4:
        case 6:
        case 20:
        case 12:
        case 14:
        case 16:
        case 18:
            return 2;  // right
        default:
            return 0;  // spine/head
    }
}

static Rgb side_outline(int group, int hunting) {
    if (hunting) {
        if (group == 1) {
            return (Rgb){255, 74, 74};
        }
        if (group == 2) {
            return (Rgb){255, 138, 74};
        }
        return (Rgb){255, 225, 225};
    }
    if (group == 1) {
        return (Rgb){111, 242, 228};
    }
    if (group == 2) {
        return (Rgb){143, 180, 255};
    }
    return (Rgb){234, 255, 251};
}

static float clampf(float value, float low, float high) {
    if (value < low) {
        return low;
    }
    if (value > high) {
        return high;
    }
    return value;
}

static Rgb rgb_scale(Rgb color, float factor) {
    Rgb out;
    out.r = (uint8_t)clampf((float)color.r * factor, 0.0f, 255.0f);
    out.g = (uint8_t)clampf((float)color.g * factor, 0.0f, 255.0f);
    out.b = (uint8_t)clampf((float)color.b * factor, 0.0f, 255.0f);
    return out;
}

static Rgb rgb_mix(Rgb a, Rgb b, float t) {
    Rgb out;
    out.r = (uint8_t)((float)a.r + ((float)b.r - (float)a.r) * t);
    out.g = (uint8_t)((float)a.g + ((float)b.g - (float)a.g) * t);
    out.b = (uint8_t)((float)a.b + ((float)b.b - (float)a.b) * t);
    return out;
}

static int odd_size(int value) {
    if (value < 1) {
        value = 1;
    }
    if ((value & 1) == 0) {
        ++value;
    }
    return value;
}

static void paint_square(int x, int y, int size, Rgb color) {
    const int half = size / 2;
    for (int dy = -half; dy <= half; ++dy) {
        for (int dx = -half; dx <= half; ++dx) {
            canvas_plot(x + dx, y + dy, color.r, color.g, color.b);
        }
    }
}

static void emit_tile(int *xs, int *ys, int *sizes, int *points, int max_points, int x, int y,
                      int size, uint32_t width, uint32_t height) {
    if (*points >= max_points) {
        return;
    }
    const int half = size / 2;
    if (x - half < 0 || y - half < 0 || x + half >= (int)width || y + half >= (int)height) {
        return;
    }
    for (int k = 0; k < *points; ++k) {
        const int dx = xs[k] - x;
        const int dy = ys[k] - y;
        if (sizes[k] == size && dx * dx + dy * dy <= 1) {
            return;
        }
    }
    xs[*points] = x;
    ys[*points] = y;
    sizes[*points] = size;
    ++*points;
}

int prepare_skeleton_points(int *xs, int *ys, int *sizes, int max_points,
                            uint32_t swapchain_width, uint32_t swapchain_height) {
    float segments[21][4];
    const int count = skeleton_copy_segments(segments);
    if (count <= 0 || !canvas_ready()) {
        return 0;
    }
    build_depth();

    // Distance LOD: far ghosts get thinner and dimmer, and lose the outer halo
    // and the anchor ticks before they lose the body.
    float distance = bridge_ghost_distance();
    if (!(distance > 0.0f) || !isfinite(distance)) {
        distance = 6.0f;
    }
    const float lod = clampf((distance - 3.0f) / 37.0f, 0.0f, 1.0f);
    const float width_scale = 1.0f + (0.55f - 1.0f) * lod;
    const float alpha_scale = 1.0f + (0.65f - 1.0f) * lod;
    const float joint_scale = 1.0f + (0.72f - 1.0f) * lod;
    const int glow = g_skeleton_glow && lod < 0.75f;
    const int ticks = lod < 0.70f;
    const int hunting = g_state_hunting;

    // One wave per frame, running outward by tree depth from the hips.
    const float wave =
        fmodf((float)now_seconds() * (hunting ? 6.0f : 3.2f), g_max_depth + 4.0f) - 1.5f;
    const Rgb white = (Rgb){255, 255, 255};

    int points = 0;
    float node_x[64];
    float node_y[64];
    unsigned char node_have[64] = {0};

    // First collect the joint positions from every valid projected segment.
    for (int i = 0; i < count; ++i) {
        const float x0f = segments[i][0];
        const float y0f = segments[i][1];
        const float x1f = segments[i][2];
        const float y1f = segments[i][3];
        if (!(x0f == x0f) || !(y0f == y0f) || !(x1f == x1f) || !(y1f == y1f) ||
            x0f < -10000.0f || x0f > 10000.0f || y0f < -10000.0f || y0f > 10000.0f ||
            x1f < -10000.0f || x1f > 10000.0f || y1f < -10000.0f || y1f > 10000.0f) {
            continue;
        }
        const int a = kSegments[i][0];
        const int b = kSegments[i][1];
        node_x[a] = x0f;
        node_y[a] = y0f;
        node_x[b] = x1f;
        node_y[b] = y1f;
        node_have[a] = 1;
        node_have[b] = 1;
    }

    // Paint one layer across every bone before starting the next, otherwise the
    // dark halo of the next segment would cover the bright fill of the previous
    // one at the shared joint and leave a band there.
    const int passes = glow ? 5 : 3;
    for (int pass = 0; pass < passes; ++pass) {
        for (int i = 0; i < count; ++i) {
            const float x0f = segments[i][0];
            const float y0f = segments[i][1];
            const float x1f = segments[i][2];
            const float y1f = segments[i][3];
            if (!(x0f == x0f) || !(y0f == y0f) || !(x1f == x1f) || !(y1f == y1f) ||
                x0f < -10000.0f || x0f > 10000.0f || y0f < -10000.0f || y0f > 10000.0f ||
                x1f < -10000.0f || x1f > 10000.0f || y1f < -10000.0f || y1f > 10000.0f) {
                continue;
            }
            const float dx = x1f - x0f;
            const float dy = y1f - y0f;
            const float length = sqrtf(dx * dx + dy * dy);
            if (!(length == length) || length > 5000.0f || length < 0.001f) {
                continue;
            }

            const int a = kSegments[i][0];
            const int b = kSegments[i][1];
            const int far = g_depth[a] >= g_depth[b] ? a : b;
            const Rgb outline = side_outline(group_of(far), hunting);
            const Rgb fill = rgb_scale(outline, 0.55f);
            const Rgb core = rgb_mix(outline, white, 0.65f);
            const Rgb glow_outer = rgb_scale(outline, 0.10f);
            const Rgb glow_inner = rgb_scale(outline, 0.18f);

            // Pulse: a soft wave travelling outwards from the hips.
            const float depth = (float)(g_depth[a] > g_depth[b] ? g_depth[a] : g_depth[b]);
            const float offset = depth - wave;
            const float boost = expf(-(offset * offset) / 1.3f);
            const float width_boost = 1.0f + 0.35f * boost;
            float wa = kNodeWidth[a] * width_scale * width_boost;
            float wb = kNodeWidth[b] * width_scale * width_boost;
            if (wa < 2.0f) {
                wa = 2.0f;
            }
            if (wb < 2.0f) {
                wb = 2.0f;
            }

            // Two-pixel spacing keeps the tapered chain continuous all the way
            // to the thin end; the tile budget caps the total.
            int steps = (int)(length * 0.5f);
            if (steps < 1) {
                steps = 1;
            }
            if (steps > 300) {
                steps = 300;
            }

            for (int s = 0; s <= steps; ++s) {
                const float t = (float)s / (float)steps;
                int base = (int)(wa + (wb - wa) * t + 0.5f);
                if (base < 2) {
                    base = 2;
                }
                const int x = (int)(x0f + dx * t + 0.5f);
                const int y = (int)(y0f + dy * t + 0.5f);
                if (pass == 0 && glow) {
                    const int outer = odd_size(base + 6);
                    paint_square(x, y, outer,
                                 rgb_scale(glow_outer, alpha_scale * (1.0f + 0.40f * boost)));
                    emit_tile(xs, ys, sizes, &points, max_points, x, y, outer, swapchain_width,
                              swapchain_height);
                } else if (pass == 1 && glow) {
                    const int outer = odd_size(base + 3);
                    paint_square(x, y, outer,
                                 rgb_scale(glow_inner, alpha_scale * (1.0f + 0.50f * boost)));
                } else if (pass == (glow ? 2 : 0)) {
                    const int outer = odd_size(base);
                    paint_square(x, y, outer,
                                 rgb_scale(outline, alpha_scale * (1.0f + 0.25f * boost) *
                                                       (1.0f - 0.20f * t)));
                    if (!glow) {
                        emit_tile(xs, ys, sizes, &points, max_points, x, y, outer,
                                  swapchain_width, swapchain_height);
                    }
                } else if (pass == (glow ? 3 : 1)) {
                    if (base <= 4) {
                        paint_square(x, y, base,
                                     rgb_scale(outline, alpha_scale * (1.0f + 0.60f * boost) *
                                                           (0.80f - 0.10f * t)));
                    } else {
                        const int inner = odd_size(base - 2);
                        paint_square(x, y, inner,
                                     rgb_scale(fill, alpha_scale * (1.0f + 0.60f * boost) *
                                                        (0.95f - 0.20f * t)));
                    }
                } else if (pass == (glow ? 4 : 2)) {
                    if (base >= 6) {
                        paint_square(x, y, 1,
                                     rgb_scale(core, alpha_scale * (1.0f + 0.50f * boost)));
                    }
                }
            }
        }
    }

    // Joints: anchors (hips, head) get a ring and ticks, knees/elbows get a ring,
    // everything else a dot. Each joint is a fully painted square so its copy is
    // safe.
    for (int n = 0; n < 64; ++n) {
        if (!node_have[n]) {
            continue;
        }
        const int x = (int)(node_x[n] + 0.5f);
        const int y = (int)(node_y[n] + 0.5f);
        const Rgb outline = side_outline(group_of(n), hunting);
        const Rgb fill = rgb_scale(outline, 0.55f);
        const Rgb glow_dark = rgb_scale(outline, 0.10f);
        const float jm = joint_scale;
        if (n == 0 || n == 10) {
            const int size = odd_size((int)(kNodeWidth[n] * 1.5f * width_scale * jm + 0.5f));
            const int ring = odd_size(size - 2);
            paint_square(x, y, size, rgb_scale(glow_dark, alpha_scale));
            paint_square(x, y, ring, rgb_scale(outline, alpha_scale));
            paint_square(x, y, odd_size(ring - 2), rgb_scale(fill, alpha_scale));
            paint_square(x, y, 1, rgb_scale(outline, alpha_scale));
            if (ticks) {
                const int r = size / 2 - 1;
                static const int dirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
                for (int d = 0; d < 4; ++d) {
                    for (int k = 0; k < 2; ++k) {
                        canvas_plot(x + dirs[d][0] * (r - k), y + dirs[d][1] * (r - k),
                                    outline.r, outline.g, outline.b);
                    }
                }
            }
            emit_tile(xs, ys, sizes, &points, max_points, x, y, size, swapchain_width,
                      swapchain_height);
        } else if (n == 1 || n == 2 || n == 3 || n == 4 || n == 13 || n == 14 || n == 15 ||
                   n == 16) {
            const int size = odd_size((int)(kNodeWidth[n] * 0.90f * width_scale * jm + 0.5f));
            paint_square(x, y, size, rgb_scale(outline, alpha_scale));
            paint_square(x, y, odd_size(size - 2), rgb_scale(fill, alpha_scale * 0.5f));
            emit_tile(xs, ys, sizes, &points, max_points, x, y, size, swapchain_width,
                      swapchain_height);
        } else {
            const int size = odd_size((int)(kNodeWidth[n] * 0.55f * width_scale * jm + 0.5f));
            paint_square(x, y, size, rgb_scale(outline, alpha_scale));
            emit_tile(xs, ys, sizes, &points, max_points, x, y, size, swapchain_width,
                      swapchain_height);
        }
    }

    return points;
}

