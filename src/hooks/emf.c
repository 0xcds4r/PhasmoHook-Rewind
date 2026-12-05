// EMF interaction markers and the DNAEvidence.Spawn hook.
#include "bridge_internal.h"

#include "phasmohook/crash.h"

#include <stdint.h>
#include <string.h>

void *g_original_emf_update;
void *g_original_dna_spawn;

typedef struct {
    uint64_t instance;
    double timestamp;
    double first_seen;
    double position_time;
    float position[3];
    int strength;
    float last_d0;
} EmfRecord;

static EmfRecord g_emf_records[32];
static int g_emf_record_count = 0;
static pthread_mutex_t g_emf_mutex = PTHREAD_MUTEX_INITIALIZER;

static void record_emf(uint64_t instance, double now) {
    if (instance == 0) {
        return;
    }
    pthread_mutex_lock(&g_emf_mutex);
    int slot = -1;
    for (int i = 0; i < g_emf_record_count; ++i) {
        if (g_emf_records[i].instance == instance) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        // Reuse a stale slot: otherwise the table filled up after 32 distinct EMF
        // components and no new interaction was ever recorded again.
        for (int i = 0; i < g_emf_record_count; ++i) {
            if (now - g_emf_records[i].timestamp > 1.0) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        if (g_emf_record_count >= 32) {
            pthread_mutex_unlock(&g_emf_mutex);
            return;
        }
        slot = g_emf_record_count++;
    }
    if (g_emf_records[slot].instance != instance) {
        memset(&g_emf_records[slot], 0, sizeof(EmfRecord));
        g_emf_records[slot].instance = instance;
        g_emf_records[slot].first_seen = now;
    }
    // Only bookkeeping here: this runs inside EMF.Update, and calling back into
    // Unity from there deadlocked. The position is resolved later from our own
    // Update hook.
    g_emf_records[slot].timestamp = now;
    pthread_mutex_unlock(&g_emf_mutex);
}

// Resolves the positions of active EMF records. Runs from LocalPCPlayer.Update,
// not from inside EMF.Update.
void update_emf_positions(void) {
    uint64_t pending[32];
    int pending_count = 0;
    const double now = now_seconds();
    pthread_mutex_lock(&g_emf_mutex);
    for (int i = 0; i < g_emf_record_count && pending_count < 32; ++i) {
        EmfRecord *record = &g_emf_records[i];
        if (now - record->timestamp > 20.0) {
            continue;
        }
        // The interaction point does not move: resolve it once per interaction.
        if (record->position_time != 0.0) {
            continue;
        }
        record->position_time = now;
        pending[pending_count++] = record->instance;
        if (pending_count >= 4) {
            break;
        }
    }
    pthread_mutex_unlock(&g_emf_mutex);
    for (int i = 0; i < pending_count; ++i) {
        const uint64_t instance = pending[i];
        const uint64_t transform = win_call1(g_methods.get_transform, instance);
        if (transform == 0) {
            continue;
        }
        const uint64_t native = read_pointer((uintptr_t)transform + 0x10);
        if (!native_alive(native)) {
            continue;
        }
        float position[3] = {0.0f, 0.0f, 0.0f};
        win_call2(g_methods.get_position, native, (uint64_t)(uintptr_t)position);
        if (!finite3(position)) {
            continue;
        }
        int strength = 0;
        read_mem((uintptr_t)instance + 0x28, &strength, sizeof(strength));
        float timer_cc = 0.0f;
        float timer_d0 = 0.0f;
        read_mem((uintptr_t)instance + 0xcc, &timer_cc, sizeof(timer_cc));
        read_mem((uintptr_t)instance + 0xd0, &timer_d0, sizeof(timer_d0));
        bridge_log("emf: strength %d cc %.2f d0 %.2f", strength, timer_cc, timer_d0);
        pthread_mutex_lock(&g_emf_mutex);
        for (int k = 0; k < g_emf_record_count; ++k) {
            if (g_emf_records[k].instance == instance) {
                memcpy(g_emf_records[k].position, position, sizeof(position));
                g_emf_records[k].strength = strength;
                break;
            }
        }
        pthread_mutex_unlock(&g_emf_mutex);
    }
}

void MS_ABI_ATTR emf_update_detour(void *self) {
    crash_set_phase("hook-emf");
    record_emf((uint64_t)self, now_seconds());
    if (g_original_emf_update != NULL) {
        ((UpdateThunk)g_original_emf_update)(self);
    }
}

void MS_ABI_ATTR dna_spawn_detour(void *self, int32_t arg) {
    // Called on the main thread when a bone is spawned; only store the instance.
    if (self != NULL) {
        g_bone_instance = (uint64_t)self;
        g_bone_have = 0;
        bridge_log("bone: DNAEvidence.Spawn instance %p", self);
    }
    if (g_original_dna_spawn != NULL) {
        ((SpawnThunk)g_original_dna_spawn)(self, arg);
    }
}

// Snapshot for the renderer: 7 floats per entry
// (x, y, z, remaining, strength, timer_cc, timer_d0).
int bridge_emf_snapshot(float *out, int max_entries) {
    if (out == NULL || max_entries <= 0) {
        return 0;
    }
    const double now = now_seconds();
    int count = 0;
    pthread_mutex_lock(&g_emf_mutex);
    for (int i = 0; i < g_emf_record_count && count < max_entries; ++i) {
        const double age = now - g_emf_records[i].timestamp;
        // The EMF.Update hook refreshes the timestamp every frame while the
        // component is alive; a stale record is a destroyed/pooled instance and
        // must not keep a marker on screen.
        if (age < 0.0 || age > 1.0 || g_emf_records[i].position_time == 0.0) {
            continue;
        }
        float *entry = out + count * 7;
        entry[0] = g_emf_records[i].position[0];
        entry[1] = g_emf_records[i].position[1];
        entry[2] = g_emf_records[i].position[2];
        entry[3] = (float)(20.0 - age);
        entry[4] = (float)g_emf_records[i].strength;
        float timer_cc = 0.0f;
        float timer_d0 = 0.0f;
        read_mem((uintptr_t)g_emf_records[i].instance + 0xcc, &timer_cc, sizeof(timer_cc));
        read_mem((uintptr_t)g_emf_records[i].instance + 0xd0, &timer_d0, sizeof(timer_d0));
        // A jump back to 5.00 means a new interaction on a reused component.
        if (timer_d0 > g_emf_records[i].last_d0 + 1.0f) {
            g_emf_records[i].first_seen = now;
            g_emf_records[i].position_time = 0.0;
        }
        g_emf_records[i].last_d0 = timer_d0;
        // +0xD0 is the game's own countdown (5 s). Our own age is used as a
        // fallback: if the game value stalls, the marker must still expire.
        float remaining = timer_d0;
        const float own = (float)(5.0 - (now - g_emf_records[i].first_seen));
        if (own < remaining) {
            remaining = own;
        }
        if (remaining <= 0.0f) {
            continue;
        }
        entry[5] = timer_cc;
        entry[6] = remaining;
        ++count;
    }
    pthread_mutex_unlock(&g_emf_mutex);
    return count;
}
