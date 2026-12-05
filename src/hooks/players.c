// Remote player skeletons and their head/body snapshots.
#include "bridge_internal.h"

#include <pthread.h>
#include <stdint.h>
#include <string.h>

#define PLAYER_MAX_OBJECTS 4

static volatile uint64_t g_player_objects[PLAYER_MAX_OBJECTS];
static volatile int g_player_object_count = 0;
static pthread_mutex_t g_player_bone_mutex = PTHREAD_MUTEX_INITIALIZER;
static float g_player_bone_cache[84 * 6];
static int g_player_valid[PLAYER_MAX_OBJECTS];
static float g_player_head[PLAYER_MAX_OBJECTS][3];
static float g_player_body[PLAYER_MAX_OBJECTS][3];

static int g_player_bone_count = 0;
static unsigned g_player_bone_generation = 0;

void reset_player_bones(void) {
    pthread_mutex_lock(&g_player_bone_mutex);
    g_player_bone_count = 0;
    for (int i = 0; i < PLAYER_MAX_OBJECTS; ++i) {
        g_player_valid[i] = 0;
    }
    ++g_player_bone_generation;
    pthread_mutex_unlock(&g_player_bone_mutex);
}

void bridge_set_players(const unsigned long long *objects, int count) {
    if (objects == NULL || count < 0) {
        count = 0;
    }
    if (count > PLAYER_MAX_OBJECTS) {
        count = PLAYER_MAX_OBJECTS;
    }
    for (int i = 0; i < count; ++i) {
        g_player_objects[i] = objects[i];
    }
    g_player_object_count = count;
}

void bridge_request_player_bones(void) { g_job_players = 1; }

int bridge_cached_player_bones(float *out, int max_pairs, unsigned *generation) {
    pthread_mutex_lock(&g_player_bone_mutex);
    int count = g_player_bone_count;
    if (generation != NULL) {
        *generation = g_player_bone_generation;
    }
    if (count > max_pairs) {
        count = max_pairs;
    }
    if (out != NULL && count > 0) {
        memcpy(out, g_player_bone_cache, (size_t)count * 6 * sizeof(float));
    }
    pthread_mutex_unlock(&g_player_bone_mutex);
    return count;
}

int bridge_player_snapshot(float *out, int max_entries) {
    if (out == NULL || max_entries <= 0) {
        return 0;
    }
    pthread_mutex_lock(&g_player_bone_mutex);
    int count = 0;
    for (int i = 0; i < g_player_object_count && count < max_entries; ++i) {
        if (!g_player_valid[i]) {
            continue;
        }
        float *entry = out + count * 5;
        entry[0] = g_player_head[i][0];
        entry[1] = g_player_head[i][1];
        entry[2] = g_player_head[i][2];
        entry[3] = (float)i;
        entry[4] = 1.0f;
        ++count;
    }
    pthread_mutex_unlock(&g_player_bone_mutex);
    return count;
}

// Same pairs as the ghost, but for remote players: the animator comes from
// PlayerCharacterAnimations.get_Animator and the player transform is the sanity
// reference.
void collect_player_bones(void) {
    float collected[84 * 6];
    float heads[PLAYER_MAX_OBJECTS][3];
    float bodies[PLAYER_MAX_OBJECTS][3];
    int valid[PLAYER_MAX_OBJECTS];
    memset(heads, 0, sizeof(heads));
    memset(bodies, 0, sizeof(bodies));
    memset(valid, 0, sizeof(valid));
    int pairs = 0;
    const size_t pair_count = sizeof(kBonePairs) / sizeof(kBonePairs[0]);
    if (g_methods.get_animator == NULL || g_methods.get_bone_transform == NULL ||
        g_methods.get_position == NULL) {
        return;
    }
    for (int p = 0; p < g_player_object_count && p < PLAYER_MAX_OBJECTS && pairs < 84; ++p) {
        const uint64_t object = g_player_objects[p];
        if (object == 0 || !object_alive(object) || !class_name_contains(object, "Player")) {
            continue;
        }
        const uint64_t animations = read_pointer((uintptr_t)object + 0xf8);
        if (!object_alive(animations) ||
            !class_name_contains(animations, "PlayerCharacterAnimations")) {
            continue;
        }
        const uint64_t animator = win_call1(g_methods.get_animator, animations);
        if (!object_alive(animator)) {
            continue;
        }
        const uint64_t transform = win_call1(g_methods.get_transform, object);
        if (transform == 0) {
            continue;
        }
        const uint64_t native = read_pointer((uintptr_t)transform + 0x10);
        if (!native_alive(native)) {
            continue;
        }
        float reference[3] = {0.0f, 0.0f, 0.0f};
        win_call2(g_methods.get_position, native, (uint64_t)(uintptr_t)reference);
        if (!finite3(reference)) {
            continue;
        }
        float head_position[3] = {reference[0], reference[1] + 1.6f, reference[2]};
        {
            const uint64_t head_bone = win_call2(g_methods.get_bone_transform, animator, 10);
            if (head_bone != 0) {
                const uint64_t head_native = read_pointer((uintptr_t)head_bone + 0x10);
                if (native_alive(head_native)) {
                    float value[3] = {0.0f, 0.0f, 0.0f};
                    win_call2(g_methods.get_position, head_native, (uint64_t)(uintptr_t)value);
                    if (finite3(value)) {
                        memcpy(head_position, value, sizeof(head_position));
                    }
                }
            }
        }
        memcpy(heads[p], head_position, sizeof(head_position));
        memcpy(bodies[p], reference, sizeof(reference));
        valid[p] = 1;
        for (size_t i = 0; i < pair_count && pairs < 84; ++i) {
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
                const float dx = point[0] - reference[0];
                const float dy = point[1] - reference[1];
                const float dz = point[2] - reference[2];
                if (dx * dx + dy * dy + dz * dz > 64.0f) {
                    valid = 0;
                    break;
                }
            }
            if (!valid) {
                continue;
            }
            memcpy(collected + pairs * 6, world, sizeof(world));
            ++pairs;
        }
    }
    pthread_mutex_lock(&g_player_bone_mutex);
    memcpy(g_player_bone_cache, collected, sizeof(collected));
    memcpy(g_player_head, heads, sizeof(heads));
    memcpy(g_player_body, bodies, sizeof(bodies));
    memcpy(g_player_valid, valid, sizeof(valid));
    g_player_bone_count = pairs;
    ++g_player_bone_generation;
    pthread_mutex_unlock(&g_player_bone_mutex);
}
