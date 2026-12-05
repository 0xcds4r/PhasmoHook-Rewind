// Public bridge API.
//
// The renderer never calls into il2cpp: it asks the bridge for cached numbers and
// the bridge collects them on the game's own update thread. All functions in this
// header are thread safe unless stated otherwise.
#pragma once

// Main-thread tick. Safe to call from the presenting thread: work is queued and
// executed by the game's Update hook.
void bridge_poll(void);
void bridge_prepare(void);

// Job requests: the next Update hook drains them on the game thread.
void bridge_request_bones(void);
void bridge_request_poll(void);
void bridge_request_player_bones(void);

// Tracked objects.
void bridge_set_target(unsigned long long ghost);
void bridge_set_player(unsigned long long player);
void bridge_set_camera(unsigned long long camera);
void bridge_set_phase(int phase);

// Evidence / world props.
void bridge_set_bone_object(unsigned long long bone);
void bridge_set_bone_highlight(int enabled);
void bridge_set_cursed(const unsigned long long *objects, int count);
void bridge_cursed_flags(const unsigned char *flags, int count);
void bridge_set_cursed_highlight(int enabled);
void bridge_set_fuse_object(unsigned long long fuse);
void bridge_set_fuse_enabled(int enabled);
void bridge_set_players(const unsigned long long *objects, int count);

// Projection: converts world-space bone pairs into screen-space segments. Pure
// math over the cached camera matrices, no managed calls.
int bridge_project_bones(const float *world, int pairs, float *out, int max_segments,
                         float screen_width, float screen_height);

// Cached snapshots.
int bridge_cached_bones(float *out_world, int max_pairs, unsigned *generation);
int bridge_cached_player_bones(float *out_world, int max_pairs, unsigned *generation);
int bridge_bone_snapshot(float *out);
int bridge_fuse_snapshot(float *out);
int bridge_cursed_snapshot(float *out, int max_entries);
int bridge_emf_snapshot(float *out, int max_entries);
int bridge_player_snapshot(float *out, int max_entries);

// Off-screen indicator helpers.
int bridge_ghost_screen(int screen_width, int screen_height, float *screen_x, float *screen_y,
                        float *distance, int *visible);
float bridge_ghost_distance(void);
int bridge_ghost_speed(float *out);
