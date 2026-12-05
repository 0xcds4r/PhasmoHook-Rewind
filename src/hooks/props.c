// Evidence and world props: bone object, fuse box and cursed possessions.
#include "bridge_internal.h"

#include <pthread.h>
#include <stdint.h>
#include <string.h>

// Bone evidence: DNAEvidence.Spawn is hooked, the position is resolved on our
// own main-thread tick.
volatile uint64_t g_bone_instance = 0;
volatile int g_bone_enabled = 0;
volatile int g_bone_have = 0;
float g_bone_world[3] = {0.0f, 0.0f, 0.0f};

// Cursed possessions: object pointers from the state reader, positions resolved
// here on the main thread.
volatile uint64_t g_cursed_objects[CURSED_MAX];
volatile int g_cursed_count = 0;
float g_cursed_world[CURSED_MAX][3];
int g_cursed_have[CURSED_MAX];
volatile int g_cursed_enabled = 0;
unsigned char g_cursed_flags[CURSED_MAX];

// Fuse box: pointer from the state reader, position resolved here.
volatile uint64_t g_fuse_object = 0;
float g_fuse_world[3] = {0.0f, 0.0f, 0.0f};
volatile int g_fuse_have = 0;
volatile int g_fuse_enabled = 0;

void bridge_set_bone_highlight(int enabled) { g_bone_enabled = enabled; }

void bridge_set_cursed_highlight(int enabled) { g_cursed_enabled = enabled; }

void bridge_set_fuse_enabled(int enabled) { g_fuse_enabled = enabled; }

void bridge_set_fuse_object(unsigned long long object) {
    pthread_mutex_lock(&g_world_mutex);
    if (object == 0) {
        g_fuse_object = 0;
        g_fuse_have = 0;
    } else if ((uint64_t)object != g_fuse_object) {
        g_fuse_object = (uint64_t)object;
        g_fuse_have = 0;
    }
    pthread_mutex_unlock(&g_world_mutex);
}

int bridge_fuse_snapshot(float *out) {
    if (out == NULL || !g_fuse_enabled) {
        return 0;
    }
    pthread_mutex_lock(&g_world_mutex);
    const int have = g_fuse_have;
    if (have) {
        memcpy(out, g_fuse_world, sizeof(g_fuse_world));
    }
    pthread_mutex_unlock(&g_world_mutex);
    return have;
}

void bridge_set_cursed(const unsigned long long *objects, int count) {
    if (count < 0) {
        count = 0;
    }
    if (count > CURSED_MAX) {
        count = CURSED_MAX;
    }
    pthread_mutex_lock(&g_world_mutex);
    int changed = count != g_cursed_count;
    for (int i = 0; i < count; ++i) {
        if (objects[i] == 0) {
            count = i;
            changed = 1;
            break;
        }
        if (g_cursed_objects[i] != objects[i]) {
            changed = 1;
        }
        g_cursed_objects[i] = objects[i];
    }
    if (changed) {
        memset((void *)g_cursed_have, 0, sizeof(g_cursed_have));
        g_cursed_count = count;
    }
    pthread_mutex_unlock(&g_world_mutex);
}

void bridge_cursed_flags(const unsigned char *flags, int count) {
    if (flags == NULL || count <= 0) {
        return;
    }
    if (count > CURSED_MAX) {
        count = CURSED_MAX;
    }
    pthread_mutex_lock(&g_world_mutex);
    memcpy(g_cursed_flags, flags, (size_t)count);
    pthread_mutex_unlock(&g_world_mutex);
}

int bridge_cursed_snapshot(float *out, int max_entries) {
    if (out == NULL || !g_cursed_enabled || max_entries <= 0) {
        return 0;
    }
    int count = 0;
    pthread_mutex_lock(&g_world_mutex);
    for (int i = 0; i < g_cursed_count && count < max_entries; ++i) {
        if (!g_cursed_have[i]) {
            continue;
        }
        float *entry = out + count * 5;
        entry[0] = g_cursed_world[i][0];
        entry[1] = g_cursed_world[i][1];
        entry[2] = g_cursed_world[i][2];
        entry[3] = (float)i;
        entry[4] = (float)g_cursed_flags[i];
        ++count;
    }
    pthread_mutex_unlock(&g_world_mutex);
    return count;
}

// Fallback source: the bone object read from EvidenceController.instance (+0x38).
// Called from the background state thread, so it only stores the pointer.
void bridge_set_bone_object(unsigned long long object) {
    // Zero means "there is no bone right now"; a stale pointer must not keep the
    // marker alive after the pickup.
    pthread_mutex_lock(&g_world_mutex);
    if (object == 0) {
        g_bone_instance = 0;
        g_bone_have = 0;
    } else if ((uint64_t)object != g_bone_instance) {
        g_bone_instance = (uint64_t)object;
        g_bone_have = 0;
    }
    pthread_mutex_unlock(&g_world_mutex);
}

int bridge_bone_snapshot(float *out) {
    if (out == NULL || !g_bone_enabled) {
        return 0;
    }
    pthread_mutex_lock(&g_world_mutex);
    const int have = g_bone_have;
    if (have) {
        memcpy(out, g_bone_world, sizeof(g_bone_world));
    }
    pthread_mutex_unlock(&g_world_mutex);
    return have;
}
