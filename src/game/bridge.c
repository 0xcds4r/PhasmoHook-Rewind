// The target/world cache and the public setters/poll entry point.
#include "bridge_internal.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <string.h>

// Written by the bridge thread, read by the presenting thread.
volatile unsigned long long g_target = 0;
volatile unsigned long long g_camera_override = 0;
volatile unsigned long long g_player = 0;
float g_world[3] = {0.0f, 0.0f, 0.0f};
volatile int g_have_screen = 0;
volatile float g_target_distance = 0.0f;
volatile double g_world_time = 0.0;
volatile float g_ghost_agent_speed = 0.0f;
volatile int g_ghost_agent_speed_valid = 0;

static volatile int g_phase_hint = 0;

// Everything below runs on the presenting thread, exactly like the hooks in
// the public Phasmophobia cheat do: attach that thread once (it is a Wine
// thread with a TEB, created by the game), then call the game's own APIs from
// the present callback. No foreign thread, no GC surprises: the existing
// PhasmoHook-Black does precisely this (UnityResolve::ThreadAttach in
// initializeImGui, game queries in GlobalDraw).
void bridge_poll(void) {
    static int attached = 0;
    if (!attached) {
        if (!resolve_il2cpp()) {
            return;
        }
        attached = 1;
    }

    static double last = 0.0;
    const double now = now_seconds();
    if (now - last < 0.1) {
        return;
    }
    last = now;
    update_camera_cache();

    const unsigned long long target = g_target;
    if (target == 0 || !object_alive(target)) {
        // Left the contract, or the ghost object is gone: nothing to point at.
        pthread_mutex_lock(&g_world_mutex);
        g_have_screen = 0;
        g_target_distance = 0.0f;
        pthread_mutex_unlock(&g_world_mutex);
        return;
    }

    const uint64_t transform = win_call1(g_methods.get_transform, (uint64_t)(uintptr_t)target);
    if (transform == 0) {
        return;
    }
    const uint64_t transform_native = read_pointer((uintptr_t)transform + 0x10);
    if (!native_alive(transform_native)) {
        return;
    }
    float position[3] = {0.0f, 0.0f, 0.0f};
    win_call2(g_methods.get_position, transform_native, (uint64_t)(uintptr_t)position);

    // No camera calls here: Camera.main is garbage without a thread attach and
    // passing it to WorldToScreenPoint crashed the game when the player left
    // the truck. The projection is done by hand from the head transform.
    pthread_mutex_lock(&g_world_mutex);
    g_world[0] = position[0];
    g_world[1] = position[1];
    g_world[2] = position[2];
    g_have_screen = 1;
    g_world_time = now;
    pthread_mutex_unlock(&g_world_mutex);

    // Ghost speed, measured from successive positions: no managed calls (the
    // NavMeshAgent get_speed icall is not callable through a MethodInfo pointer in
    // this build and faulted). Teleports are ignored.
    {
        static float last_position[3];
        static int have_last = 0;
        static double last_time = 0.0;
        static float smoothed = 0.0f;
        if (!have_last) {
            memcpy(last_position, position, sizeof(last_position));
            last_time = now;
            have_last = 1;
        } else {
            const double dt = now - last_time;
            if (dt > 0.02) {
                const float dx = position[0] - last_position[0];
                const float dy = position[1] - last_position[1];
                const float dz = position[2] - last_position[2];
                const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
                const float instant = distance / (float)dt;
                if (isfinite(instant) && instant >= 0.0f && instant < 20.0f) {
                    smoothed = g_ghost_agent_speed_valid ? (0.6f * smoothed + 0.4f * instant)
                                                         : instant;
                    g_ghost_agent_speed = smoothed;
                    g_ghost_agent_speed_valid = 1;
                }
                memcpy(last_position, position, sizeof(last_position));
                last_time = now;
            }
        }
    }

    // Distance to the local player, computed here because this is the main thread.
    if (g_player != 0 && object_alive(g_player)) {
        const uint64_t player_transform = win_call1(g_methods.get_transform, g_player);
        if (player_transform != 0) {
            const uint64_t player_native = read_pointer((uintptr_t)player_transform + 0x10);
            if (native_alive(player_native)) {
                float player_position[3] = {0.0f, 0.0f, 0.0f};
                win_call2(g_methods.get_position, player_native,
                          (uint64_t)(uintptr_t)player_position);
                const float dx = position[0] - player_position[0];
                const float dy = position[1] - player_position[1];
                const float dz = position[2] - player_position[2];
                if (isfinite(dx) && isfinite(dy) && isfinite(dz)) {
                    const float distance = sqrtf(dx * dx + dy * dy + dz * dz);
                    pthread_mutex_lock(&g_world_mutex);
                    g_target_distance = distance;
                    pthread_mutex_unlock(&g_world_mutex);
                }
            }
        }
    }

    // Bone evidence position, resolved here because managed calls are only safe
    // on the game's own thread.
    if (g_bone_enabled) {
        static double last_bone_log = 0.0;
        const int log_now = now_seconds() - last_bone_log > 2.0;
        if (g_bone_instance == 0) {
            g_bone_have = 0;
            if (log_now) {
                last_bone_log = now_seconds();
                bridge_log("bone: highlight on, no bone known yet");
            }
        } else if (!object_alive(g_bone_instance)) {
            // Picked up or destroyed: forget the marker in the same tick.
            g_bone_have = 0;
            if (log_now) {
                last_bone_log = now_seconds();
                bridge_log("bone: instance %p is gone", (void *)g_bone_instance);
            }
        } else if (!class_name_contains(g_bone_instance, "DNAEvidence")) {
            g_bone_have = 0;
            if (log_now) {
                last_bone_log = now_seconds();
                bridge_log("bone: instance %p is not DNAEvidence", (void *)g_bone_instance);
            }
        } else {
        const uint64_t bone = g_bone_instance;
        {
            const uint64_t bone_transform = win_call1(g_methods.get_transform, bone);
            if (bone_transform != 0) {
                const uint64_t bone_native = read_pointer((uintptr_t)bone_transform + 0x10);
                if (native_alive(bone_native)) {
                    float bone_position[3] = {0.0f, 0.0f, 0.0f};
                    win_call2(g_methods.get_position, bone_native,
                              (uint64_t)(uintptr_t)bone_position);
                    if (finite3(bone_position)) {
                        pthread_mutex_lock(&g_world_mutex);
                        g_bone_world[0] = bone_position[0];
                        g_bone_world[1] = bone_position[1];
                        g_bone_world[2] = bone_position[2];
                        g_bone_have = 1;
                        pthread_mutex_unlock(&g_world_mutex);
                        if (log_now) {
                            last_bone_log = now_seconds();
                            bridge_log("bone: world %.2f %.2f %.2f", (double)bone_position[0],
                                       (double)bone_position[1], (double)bone_position[2]);
                        }
                    }
                }
            }
        }
        }
    }

    // Cursed possessions: resolve each world position on the main thread.
    if (g_cursed_enabled) {
        for (int i = 0; i < g_cursed_count; ++i) {
            const uint64_t item = g_cursed_objects[i];
            if (item == 0 || !object_alive(item)) {
                pthread_mutex_lock(&g_world_mutex);
                g_cursed_have[i] = 0;
                pthread_mutex_unlock(&g_world_mutex);
                continue;
            }
            const uint64_t item_transform = win_call1(g_methods.get_transform, item);
            if (item_transform == 0) {
                g_cursed_have[i] = 0;
                continue;
            }
            const uint64_t item_native = read_pointer((uintptr_t)item_transform + 0x10);
            if (!native_alive(item_native)) {
                g_cursed_have[i] = 0;
                continue;
            }
            float item_position[3] = {0.0f, 0.0f, 0.0f};
            win_call2(g_methods.get_position, item_native, (uint64_t)(uintptr_t)item_position);
            if (!finite3(item_position)) {
                g_cursed_have[i] = 0;
                continue;
            }
            pthread_mutex_lock(&g_world_mutex);
            g_cursed_world[i][0] = item_position[0];
            g_cursed_world[i][1] = item_position[1];
            g_cursed_world[i][2] = item_position[2];
            g_cursed_have[i] = 1;
            pthread_mutex_unlock(&g_world_mutex);
        }
    }

    // Fuse box position.
    if (g_fuse_enabled && g_fuse_object != 0) {
        const uint64_t fuse = g_fuse_object;
        if (object_alive(fuse) && class_name_contains(fuse, "FuseBox")) {
            const uint64_t fuse_transform = win_call1(g_methods.get_transform, fuse);
            if (fuse_transform != 0) {
                const uint64_t fuse_native = read_pointer((uintptr_t)fuse_transform + 0x10);
                if (native_alive(fuse_native)) {
                    float fuse_position[3] = {0.0f, 0.0f, 0.0f};
                    win_call2(g_methods.get_position, fuse_native,
                              (uint64_t)(uintptr_t)fuse_position);
                    if (finite3(fuse_position)) {
                        pthread_mutex_lock(&g_world_mutex);
                        memcpy(g_fuse_world, fuse_position, sizeof(g_fuse_world));
                        g_fuse_have = 1;
                        pthread_mutex_unlock(&g_world_mutex);
                    }
                }
            }
        } else {
            pthread_mutex_lock(&g_world_mutex);
            g_fuse_have = 0;
            pthread_mutex_unlock(&g_world_mutex);
        }
    }

    static int probes = 0;
    if (probes++ < 5) {
        bridge_log("bridge: world %.2f %.2f %.2f", position[0], position[1], position[2]);
    }
}

void bridge_set_phase(int phase) {
    const int previous = g_phase_hint;
    g_phase_hint = phase;
    if (phase != previous) {
        // Any phase change invalidates the remote player skeletons: the lobby ->
        // loading -> contract transition destroys the old avatars, and a stale
        // skeleton must not survive it.
        reset_player_bones();
    }
    if (phase != 4 && previous == 4) {
        // Left the contract: forget everything that belonged to it.
        pthread_mutex_lock(&g_world_mutex);
        g_have_screen = 0;
        g_target_distance = 0.0f;
        g_bone_have = 0;
        g_fuse_have = 0;
        g_ghost_agent_speed_valid = 0;
        memset((void *)g_cursed_have, 0, sizeof(g_cursed_have));
        g_cursed_count = 0;
        pthread_mutex_unlock(&g_world_mutex);
        reset_player_bones();
    }
}

// Poll only: refreshes the ghost position/distance without collecting the bones.
void bridge_request_poll(void) { g_job_bones = 1; }

// Resolves the runtime and installs the main-thread hook. Called once from the
// presenting thread at the first skeleton request; afterwards every managed call
// happens on the hooked thread.
void bridge_prepare(void) {
    if (!g_resolved) {
        resolve_il2cpp();
    }
}

int bridge_ghost_speed(float *out) {
    if (out == NULL || !g_ghost_agent_speed_valid) {
        return 0;
    }
    *out = g_ghost_agent_speed;
    return 1;
}

float bridge_ghost_distance(void) {
    pthread_mutex_lock(&g_world_mutex);
    const float distance = g_target_distance;
    pthread_mutex_unlock(&g_world_mutex);
    return distance;
}

void bridge_set_target(unsigned long long object) {
    if (object != g_target) {
        g_ghost_agent_speed_valid = 0;
        g_ghost_agent_speed = 0.0f;
    }
    g_target = object;
}

// UnionOf: the player's own camera. Camera.main is not the rendering camera in
// this build (its projection put the ghost 9000 px off a 1850 px image).
void bridge_set_camera(unsigned long long camera) { g_camera_override = camera; }

void bridge_set_player(unsigned long long player) { g_player = player; }
