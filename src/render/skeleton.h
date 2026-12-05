// Ghost skeleton cache and tiling.
//
// Bones arrive from the bridge as world-space pairs; the draw path reprojects
// them with the current camera and stores the screen segments here. The draw
// path then paints the tapered "Wraith" style: halo, outline, fill and core,
// tinted by side, with a pulse running outward from the hips. Markers that read
// the cache go through the locked accessors below.
#pragma once

#include <stdint.h>

// Bone stroke sizes, also used by the remote-player skeleton in markers.c.
#define BONE_LINE 3
#define BONE_JOINT 5
#define BONE_HALO 7
#define BONE_STEP 2
#define BONE_HALO_STEP 3
#define SKELETON_MAX_TILES 2000

// Replaces the cached ghost segments from a fresh world-space bone snapshot:
// extrapolates between the last two samples, projects with the current camera and
// stores the result under the HUD lock.
void skeleton_update(const float *fresh, int fresh_pairs, unsigned generation,
                     uint32_t swapchain_width, uint32_t swapchain_height);

// Clears the cached segments and the extrapolation history.
void skeleton_clear(void);

// Paints the cached segments into the canvas and returns the tile count.
int prepare_skeleton_points(int *xs, int *ys, int *sizes, int max_points,
                            uint32_t swapchain_width, uint32_t swapchain_height);

int skeleton_segment_count(void);

// Copies the cached screen segments (21 pairs of x0,y0,x1,y1). Returns the count.
int skeleton_copy_segments(float out[21][4]);

// Debug aid: replaces the cached segments with a synthetic stick figure so the
// glow/halo renderer can be checked without waiting for a contract. Enabled by
// PHASMO_VK_ESP_TEST; the regular contract-phase guards still apply.
void skeleton_debug_stick_figure(void);
