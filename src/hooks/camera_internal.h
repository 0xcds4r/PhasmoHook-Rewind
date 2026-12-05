// Camera cache shared between camera.c (owner) and projection.c.
//
// camera.c fills the cache from the main thread; projection.c and the ghost
// marker read a snapshot of it under `mutex`. The instance lives in camera.c.
#pragma once

#include <pthread.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    pthread_mutex_t mutex;
    uint64_t native;
    size_t view_offset;
    size_t projection_offset;
    float pixel_width;
    float pixel_height;
    int ready;
} CameraCache;

extern CameraCache g_camera_cache;

// Pure-math helpers shared with projection.c.
int camera_matrix_offsets(uint64_t native, size_t *view_offset, size_t *projection_offset,
                          const float camera_position[3]);
int project_with_matrices(const float view[16], const float projection[16],
                          float pixel_width, float pixel_height, const float point[3],
                          float *screen_x, float *screen_y);
