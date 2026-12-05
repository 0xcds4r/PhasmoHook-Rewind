// Ghost skeleton: world-space bone pairs collected on the game's update thread
// and cached for the renderer.
#include "bridge_internal.h"

#include <pthread.h>
#include <stdint.h>
#include <string.h>

// HumanBodyBones pairs drawn as the skeleton, same table the public cheat uses.
const int kBonePairs[BONE_PAIR_COUNT][2] = {
    // HumanBodyBones as this Unity build numbers them: UpperChest = 54,
    // Neck = 9, Head = 10, shoulders from 11. Arms, legs, head and spine only -
    // the old table connected unrelated bones (hand to toes, jaw to neck) and
    // the ESP looked like a green blob.
    {10, 9},   // head - neck
    {9, 54},   // neck - upper chest
    {54, 8},   // upper chest - chest
    {8, 7},    // chest - spine
    {7, 0},    // spine - hips
    {8, 11},   // chest - left shoulder
    {11, 13},  // left shoulder - left upper arm
    {13, 15},  // left upper arm - left lower arm
    {15, 17},  // left lower arm - left hand
    {8, 12},   // chest - right shoulder
    {12, 14},  // right shoulder - right upper arm
    {14, 16},  // right upper arm - right lower arm
    {16, 18},  // right lower arm - right hand
    {0, 1},    // hips - left upper leg
    {1, 3},    // left upper leg - left lower leg
    {3, 5},    // left lower leg - left foot
    {5, 19},   // left foot - left toes
    {0, 2},    // hips - right upper leg
    {2, 4},    // right upper leg - right lower leg
    {4, 6},    // right lower leg - right foot
    {6, 20},   // right foot - right toes
};

float g_bone_cache[BONE_CACHE_FLOATS];
int g_bone_cache_count = 0;
unsigned g_bone_generation = 0;
pthread_mutex_t g_bone_mutex = PTHREAD_MUTEX_INITIALIZER;

static void log_object(const char *label, uint64_t object) {
    char name[80];
    memset(name, 0, sizeof(name));
    uint64_t cached = 0;
    if (object != 0) {
        const uint64_t klass = read_pointer((uintptr_t)object);
        if (klass != 0) {
            const uint64_t klass_name = read_pointer((uintptr_t)klass + 0x10);
            if (klass_name != 0) {
                read_mem((uintptr_t)klass_name, name, sizeof(name) - 1);
            }
        }
        cached = read_pointer((uintptr_t)object + 0x10);
    }
    bridge_log("bones:   %s %p (%s) cached %p", label, (void *)object, name,
               (void *)cached);
}

static void bone_fail(const char *reason) {
    static double last = 0.0;
    const double now = now_seconds();
    if (now - last < 2.0) {
        return;
    }
    last = now;
    bridge_log("bones: %s", reason);
}

int bridge_collect_bones(float *out_world, int max_pairs) {
    if (!g_resolved || g_target == 0 || g_methods.get_bone_transform == NULL) {
        bone_fail("bridge not resolved or no target");
        return 0;
    }
    if (out_world == NULL || max_pairs <= 0) {
        return 0;
    }
    if (!object_alive(g_target) || !object_alive(g_player)) {
        bone_fail("target or player is a dead object");
        return 0;
    }
    if (!class_name_contains(g_target, "Ghost")) {
        bone_fail("target is not a ghost");
        return 0;  // the cached target is the player, not a ghost
    }
    // +0x60 is the assigned GhostModel. +0x70/+0x78 are GhostModel[] arrays (the
    // male/female pools), not models: using them here only produced garbage.
    const uint64_t model = read_pointer((uintptr_t)g_target + 0x60);
    if (!object_alive(model)) {
        static double last_dump = 0.0;
        const double dump_now = now_seconds();
        if (dump_now - last_dump > 5.0) {
            last_dump = dump_now;
            log_object("ghost", g_target);
            log_object("ghost+0x38", read_pointer((uintptr_t)g_target + 0x38));
            log_object("ghost+0x50", read_pointer((uintptr_t)g_target + 0x50));
            log_object("ghost+0x58", read_pointer((uintptr_t)g_target + 0x58));
            log_object("ghost+0x60", read_pointer((uintptr_t)g_target + 0x60));
            log_object("ghost+0x70", read_pointer((uintptr_t)g_target + 0x70));
            log_object("ghost+0x78", read_pointer((uintptr_t)g_target + 0x78));
        }
        bone_fail("no live ghost model");
        return 0;
    }
    const uint64_t animator = read_pointer((uintptr_t)model + 0x50);
    if (!object_alive(animator)) {
        bone_fail("ghost model has no live animator");
        return 0;
    }
    // The ghost's own transform is the reference point: a bone that is not within a
    // few metres of it is a stale or wrong bone and must not be drawn.
    const uint64_t ghost_transform = win_call1(g_methods.get_transform, g_target);
    if (ghost_transform == 0) {
        bone_fail("ghost has no transform");
        return 0;
    }
    const uint64_t ghost_native = read_pointer((uintptr_t)ghost_transform + 0x10);
    if (!native_alive(ghost_native)) {
        bone_fail("ghost transform is not native");
        return 0;
    }
    float ghost_position[3] = {0.0f, 0.0f, 0.0f};
    win_call2(g_methods.get_position, ghost_native, (uint64_t)(uintptr_t)ghost_position);
    if (!finite3(ghost_position)) {
        return 0;
    }
    const size_t pair_count = sizeof(kBonePairs) / sizeof(kBonePairs[0]);
    int pairs = 0;
    for (size_t i = 0; i < pair_count && pairs < max_pairs; ++i) {
        float world[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        int valid = 1;
        for (int endpoint = 0; endpoint < 2; ++endpoint) {
            const uint64_t bone = win_call2(g_methods.get_bone_transform, animator,
                                            (uint64_t)kBonePairs[i][endpoint]);
            if (bone == 0) {
                valid = 0;
                break;
            }
            const uint64_t bone_native = read_pointer((uintptr_t)bone + 0x10);
            if (!native_alive(bone_native)) {
                valid = 0;
                break;
            }
            win_call2(g_methods.get_position, bone_native,
                      (uint64_t)(uintptr_t)&world[endpoint * 3]);
            const float *point = &world[endpoint * 3];
            if (!finite3(point)) {
                valid = 0;
                break;
            }
            const float dx = point[0] - ghost_position[0];
            const float dy = point[1] - ghost_position[1];
            const float dz = point[2] - ghost_position[2];
            if (dx * dx + dy * dy + dz * dz > 64.0f) {
                valid = 0;  // more than 8 m from the ghost: not this skeleton
                break;
            }
        }
        if (!valid) {
            continue;
        }
        memcpy(out_world + pairs * 6, world, sizeof(world));
        ++pairs;
    }
    if (pairs == 0) {
        bone_fail("no valid bone pairs");
    }
    return pairs;
}

int bridge_cached_bones(float *out, int max_pairs, unsigned *generation) {
    pthread_mutex_lock(&g_bone_mutex);
    int count = g_bone_cache_count;
    if (generation != NULL) {
        *generation = g_bone_generation;
    }
    if (count > max_pairs) {
        count = max_pairs;
    }
    if (out != NULL && count > 0) {
        memcpy(out, g_bone_cache, (size_t)count * 6 * sizeof(float));
    }
    pthread_mutex_unlock(&g_bone_mutex);
    return count;
}

void bridge_request_bones(void) {
    g_job_skeleton = 1;
    g_job_bones = 1;
}
