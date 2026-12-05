// Internal bridge declarations shared by the game/hook components.
#pragma once

#include "phasmohook/bridge.h"
#include "phasmohook/common.h"
#include "phasmohook/log.h"
#include "phasmohook/winabi.h"

#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__x86_64__)
#define MS_ABI_ATTR __attribute__((ms_abi))
#else
#define MS_ABI_ATTR
#endif

#define CURSED_MAX 7

// --- process.c --------------------------------------------------------------

void bridge_log(const char *format, ...) __attribute__((format(printf, 1, 2)));

extern int g_mem;
extern uintptr_t g_module;

int read_mem(uintptr_t address, void *buffer, size_t size);
uint32_t read_u32(uintptr_t address);
uint64_t read_pointer(uintptr_t address);
uint16_t read_u16(uintptr_t address);

extern int g_region_count;
void load_regions(void);
int in_region(uintptr_t address, int want_executable, int want_writable);
int in_region_refresh(uintptr_t address, int want_executable, int want_writable);
int readable(uintptr_t address, size_t size);
int looks_like_object(uintptr_t candidate, void *klass);
uintptr_t find_module_base(const char *needle);
uint32_t export_rva(const char *name);
int find_instances_of(void *klass, uintptr_t *out, int capacity);
double now_seconds(void);

// --- il2cpp.c ---------------------------------------------------------------

typedef struct {
    void *domain_get;
    void *thread_attach;
    void *thread_detach;
    void *gc_disable;
    void *gc_enable;
    void *domain_assembly_open;
    void *assembly_get_image;
    void *class_from_name;
    void *class_get_method_from_name;
    void *runtime_invoke;
    void *class_get_type;
    void *class_get_fields;
    void *class_get_field_from_name;
    void *class_get_parent;
    void *field_get_name;
    void *field_get_offset;
    void *field_get_flags;
    void *class_get_name;
} Exports;

typedef struct {
    void *get_transform;
    void *get_position;
    void *get_main;
    void *world_to_screen;
    void *get_bone_transform;
    void *get_animator;
    void *get_main_managed;
    void *get_main_native;
    void *get_rotation;
    void *gameobject_get_transform;
    void *get_pixel_width;
    void *get_pixel_height;
    void *cursor_set_lock;
    void *cursor_set_visible;
    void *input_key_down;
    void *input_mouse_down;
    void *input_key;
    void *input_mouse;
    void *get_child_count;
    void *get_child;
    void *get_parent;
    void *get_game_object;
    void *get_name;
    void *get_component_fast;
    void *light_get_intensity;
    void *light_set_intensity;
    void *light_set_range;
    void *light_set_enabled;
    void *input_mouse_position;
} Methods;

extern Exports g_exports;
extern Methods g_methods;
extern uint64_t g_domain;
extern int g_resolved;

void *method_info(void *klass, const char *name, int argc);
void *method_pointer(void *klass, const char *name, int argc);

// Runtime reflection over the il2cpp metadata. All three must run on the game
// thread (the Update hook job queue), like the method lookups. Field names come
// from the game's metadata: in 0.20.0.0 many of them are obfuscated, so the
// friendly names in src/game/types are an offset-keyed mapping, not the runtime
// strings.
void bridge_dump_fields(const char *class_name);
int bridge_field_offset(const char *class_name, const char *field_name, size_t *offset);
int bridge_field_name(const char *class_name, size_t offset, char *out, size_t capacity);
// Looks a field up by its recovered original name instead of the runtime one.
int bridge_field_offset_original(const char *class_name, const char *original_name,
                                 size_t *offset);
void read_il2cpp_string(uint64_t string, char *out, size_t size);
int resolve_il2cpp(void);
int class_name_contains(uint64_t object, const char *needle);
int object_alive(uint64_t object);
int native_alive(uint64_t native);

static inline int finite3(const float *value) {
    return isfinite(value[0]) && isfinite(value[1]) && isfinite(value[2]);
}

// --- shared state (bridge_state.c) ------------------------------------------

extern pthread_mutex_t g_world_mutex;

// --- bridge.c ---------------------------------------------------------------

extern volatile unsigned long long g_target;
extern volatile unsigned long long g_camera_override;
extern volatile unsigned long long g_player;
extern float g_world[3];
extern volatile int g_have_screen;
extern volatile float g_target_distance;
extern volatile double g_world_time;
extern volatile float g_ghost_agent_speed;
extern volatile int g_ghost_agent_speed_valid;

// --- hooks.c ----------------------------------------------------------------

typedef void(MS_ABI_ATTR *UpdateThunk)(void *self);
typedef void(MS_ABI_ATTR *SpawnThunk)(void *self, int32_t arg);

extern volatile int g_job_bones;
extern volatile int g_job_skeleton;
extern volatile int g_job_players;

void *swap_method_pointer(void *klass, const char *name, void *detour,
                          void **original_out);
void *swap_method_pointer_argc(void *klass, const char *name, int argc, void *detour,
                               void **original_out);
void install_update_hook(void *klass);

// --- emf.c ------------------------------------------------------------------

extern void *g_original_emf_update;
extern void *g_original_dna_spawn;

void update_emf_positions(void);
void MS_ABI_ATTR emf_update_detour(void *self);
void MS_ABI_ATTR dna_spawn_detour(void *self, int32_t arg);

// --- camera.c ---------------------------------------------------------------

void update_camera_cache(void);

// --- bones.c ----------------------------------------------------------------

#define BONE_PAIR_COUNT 21
#define BONE_CACHE_FLOATS (BONE_PAIR_COUNT * 6)

extern const int kBonePairs[BONE_PAIR_COUNT][2];
extern float g_bone_cache[BONE_CACHE_FLOATS];
extern int g_bone_cache_count;
extern unsigned g_bone_generation;
extern pthread_mutex_t g_bone_mutex;

int bridge_collect_bones(float *out_world, int max_pairs);

// --- players.c --------------------------------------------------------------

void collect_player_bones(void);
void reset_player_bones(void);

// --- props.c ----------------------------------------------------------------

extern volatile uint64_t g_bone_instance;
extern volatile int g_bone_enabled;
extern volatile int g_bone_have;
extern float g_bone_world[3];

extern volatile uint64_t g_fuse_object;
extern float g_fuse_world[3];
extern volatile int g_fuse_have;
extern volatile int g_fuse_enabled;

extern volatile uint64_t g_cursed_objects[CURSED_MAX];
extern volatile int g_cursed_count;
extern float g_cursed_world[CURSED_MAX][3];
extern int g_cursed_have[CURSED_MAX];
extern volatile int g_cursed_enabled;
extern unsigned char g_cursed_flags[CURSED_MAX];
