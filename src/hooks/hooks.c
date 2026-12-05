#define _POSIX_C_SOURCE 200809L

// Main-thread hooks: the LocalPCPlayer.Update detour, the MethodInfo pointer
// swap helpers and the job queue it drains.
#include "bridge_internal.h"

#include "phasmohook/crash.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

volatile int g_job_bones = 0;
volatile int g_job_skeleton = 0;
volatile int g_job_players = 0;

static void *g_original_update = NULL;

// Returns the original pointer of a hooked method, or NULL.
void *swap_method_pointer_argc(void *klass, const char *name, int argc, void *detour,
                               void **original_out) {
    if (klass == NULL || detour == NULL || original_out == NULL || *original_out != NULL) {
        return NULL;
    }
    void *method = (void *)win_call3(g_exports.class_get_method_from_name,
                                     (uint64_t)(uintptr_t)klass, (uint64_t)(uintptr_t)name,
                                     (uint64_t)argc);
    if (method == NULL) {
        return NULL;
    }
    void *original = NULL;
    if (!read_mem((uintptr_t)method, &original, sizeof(original)) || original == NULL) {
        return NULL;
    }
    // Publish the original before the detour can run: otherwise the very first
    // call would jump to a NULL pointer.
    *original_out = original;
    const int fd = open("/proc/self/mem", O_RDWR);
    if (fd < 0) {
        return NULL;
    }
    const ssize_t written = pwrite(fd, &detour, sizeof(detour), (off_t)(uintptr_t)method);
    close(fd);
    return written == (ssize_t)sizeof(detour) ? original : NULL;
}

void *swap_method_pointer(void *klass, const char *name, void *detour,
                          void **original_out) {
    return swap_method_pointer_argc(klass, name, 0, detour, original_out);
}

static void dump_requested_fields(void) {
    static int done = 0;
    if (done) {
        return;
    }
    done = 1;
    const char *value = getenv("PHASMO_VK_DUMP_FIELDS");
    if (value == NULL || value[0] == 0) {
        return;
    }
    char buffer[512];
    snprintf(buffer, sizeof(buffer), "%s", value);
    char *save = NULL;
    for (char *name = strtok_r(buffer, ",", &save); name != NULL;
         name = strtok_r(NULL, ",", &save)) {
        while (*name == ' ' || *name == '\t') {
            ++name;
        }
        if (*name != 0) {
            bridge_dump_fields(name);
        }
    }
}

static void run_jobs(void) {
    crash_set_phase("job-run");
    dump_requested_fields();
    if (g_job_players) {
        g_job_players = 0;
        crash_set_phase("job-player-bones");
        // Refreshes the camera cache too: player skeletons also render in the
        // lobby, where no ghost bone job runs.
        bridge_poll();
        collect_player_bones();
    }

    if (!g_job_bones) {
        return;
    }
    g_job_bones = 0;
    crash_set_phase("job-poll");
    bridge_poll();
    update_emf_positions();
    if (!g_job_skeleton) {
        return;
    }
    g_job_skeleton = 0;
    crash_set_phase("job-bones");
    float world[BONE_CACHE_FLOATS] = {0.0f};
    const int pairs = bridge_collect_bones(world, BONE_PAIR_COUNT);
    pthread_mutex_lock(&g_bone_mutex);
    memcpy(g_bone_cache, world, sizeof(world));
    g_bone_cache_count = pairs;
    ++g_bone_generation;
    pthread_mutex_unlock(&g_bone_mutex);
}

static void MS_ABI_ATTR unity_update_detour(void *self) {
    crash_set_phase("hook-update");
    run_jobs();
    if (g_original_update != NULL) {
        ((UpdateThunk)g_original_update)(self);
    }
}

// The hook is installed by swapping the function pointer inside the MethodInfo -
// a data write, no code patching, so a prologue with RIP-relative instructions
// cannot break. Unity invokes Update through this pointer.
void install_update_hook(void *klass) {
    if (klass == NULL || g_original_update != NULL) {
        return;
    }
    void *method = (void *)win_call3(g_exports.class_get_method_from_name,
                                     (uint64_t)(uintptr_t)klass, (uint64_t)(uintptr_t)"Update",
                                     0);
    if (method == NULL) {
        bridge_log("unityhook: Update MethodInfo not found");
        return;
    }
    void *original = NULL;
    if (!read_mem((uintptr_t)method, &original, sizeof(original)) || original == NULL) {
        bridge_log("unityhook: Update has no method pointer");
        return;
    }
    g_original_update = original;
    const int fd = open("/proc/self/mem", O_RDWR);
    if (fd < 0) {
        return;
    }
    void *detour = (void *)&unity_update_detour;
    const ssize_t written = pwrite(fd, &detour, sizeof(detour), (off_t)(uintptr_t)method);
    close(fd);
    if (written != (ssize_t)sizeof(detour)) {
        bridge_log("unityhook: writing the method pointer failed");
        return;
    }
    bridge_log("unityhook: Update %p -> %p (was %p)", (void *)method, detour, original);
}
