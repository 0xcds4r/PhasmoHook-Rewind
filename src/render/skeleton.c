#include "skeleton.h"

#include <math.h>
#include <string.h>

#include "canvas.h"
#include "phasmohook/bridge.h"
#include "render_internal.h"

// Screen-space segments written by the draw path, plus the last two world-space
// samples used to extrapolate a moving ghost.
static float g_segments[21][4];
static float g_bone_world[21 * 6];
static float g_bone_world_prev[21 * 6];
static int g_bone_world_count = 0;
static int g_bone_world_prev_count = 0;
static double g_bone_time = 0.0;
static double g_bone_time_prev = 0.0;
static unsigned g_bone_generation = 0;
static int g_segment_count = 0;
static int g_bone_count = 0;

void skeleton_clear(void) {
    pthread_mutex_lock(&g_hud_mutex);
    g_segment_count = 0;
    g_bone_count = 0;
    g_bone_world_count = 0;
    g_bone_world_prev_count = 0;
    pthread_mutex_unlock(&g_hud_mutex);
}

void skeleton_update(const float *fresh, int fresh_pairs, unsigned generation,
                     uint32_t swapchain_width, uint32_t swapchain_height) {
    float world[21 * 6];
    float previous[21 * 6];
    int pairs = 0;
    int previous_pairs = 0;
    double current_time = 0.0;
    double previous_time = 0.0;
    pthread_mutex_lock(&g_hud_mutex);
    if (generation != g_bone_generation) {
        g_bone_generation = generation;
        memcpy(g_bone_world_prev, g_bone_world, sizeof(g_bone_world_prev));
        g_bone_world_prev_count = g_bone_world_count;
        g_bone_time_prev = g_bone_time;
        memcpy(g_bone_world, fresh, sizeof(g_bone_world));
        g_bone_world_count = fresh_pairs;
        g_bone_time = now_seconds();
    }
    memcpy(world, g_bone_world, sizeof(world));
    memcpy(previous, g_bone_world_prev, sizeof(previous));
    pairs = g_bone_world_count;
    previous_pairs = g_bone_world_prev_count;
    current_time = g_bone_time;
    previous_time = g_bone_time_prev;
    pthread_mutex_unlock(&g_hud_mutex);
    // The ghost moves between two 25 Hz samples; extrapolate along the last
    // step so a sprinting ghost does not leave the skeleton behind.
    if (pairs > 0 && pairs == previous_pairs && current_time > previous_time) {
        const double span = current_time - previous_time;
        double ahead = (now_seconds() - current_time) / span;
        if (ahead < 0.0) {
            ahead = 0.0;
        }
        if (ahead > 1.0) {
            ahead = 1.0;
        }
        for (int i = 0; i < pairs * 6; ++i) {
            world[i] += (float)((world[i] - previous[i]) * ahead);
        }
    }
    float segments[21][4] = {};
    const int count = bridge_project_bones(world, pairs, &segments[0][0], 21,
                                           (float)swapchain_width,
                                           (float)swapchain_height);
    pthread_mutex_lock(&g_hud_mutex);
    memcpy(g_segments, segments, sizeof(segments));
    g_segment_count = count;
    g_bone_count = count;
    pthread_mutex_unlock(&g_hud_mutex);
}

int skeleton_segment_count(void) { return g_segment_count; }

int skeleton_copy_segments(float out[21][4]) {
    if (out == NULL) {
        return 0;
    }
    pthread_mutex_lock(&g_hud_mutex);
    int count = g_segment_count;
    if (count > 21) {
        count = 21;
    }
    memcpy(out, g_segments, sizeof(float) * 4 * 21);
    pthread_mutex_unlock(&g_hud_mutex);
    return count;
}

void skeleton_debug_stick_figure(void) {
    static const int pairs[][4] = {
        {960, 300, 960, 380}, {960, 380, 960, 460}, {960, 460, 960, 520},
        {900, 380, 860, 440}, {860, 440, 840, 500},
        {1020, 380, 1060, 440}, {1060, 440, 1080, 500},
        {930, 520, 910, 620}, {910, 620, 900, 700},
        {990, 520, 1010, 620}, {1010, 620, 1020, 700},
        {930, 300, 960, 300}, {990, 300, 960, 300},
    };
    const int count = (int)(sizeof(pairs) / sizeof(pairs[0]));
    pthread_mutex_lock(&g_hud_mutex);
    for (int i = 0; i < count && i < 21; ++i) {
        g_segments[i][0] = (float)pairs[i][0];
        g_segments[i][1] = (float)pairs[i][1];
        g_segments[i][2] = (float)pairs[i][2];
        g_segments[i][3] = (float)pairs[i][3];
    }
    g_segment_count = count;
    g_bone_count = count;
    pthread_mutex_unlock(&g_hud_mutex);
}
