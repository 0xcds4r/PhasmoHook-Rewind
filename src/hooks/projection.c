// Pure-math camera projection: matrix discovery, point projection and the
// bone batch used by the renderers. The cache itself is owned by camera.c.
#include "camera_internal.h"

#include "bridge_internal.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The native Camera keeps its worldToCameraMatrix and projectionMatrix inline;
// both are found once by shape and then re-read per frame (they change with the
// camera). Pure memory reads - no managed call is involved in projecting a
// joint, which is what made WorldToScreenPoint unreliable from this thread.
int camera_matrix_offsets(uint64_t native, size_t *view_offset, size_t *projection_offset,
                          const float camera_position[3]) {
    uint8_t *data = malloc(0x4000);
    if (data == NULL) {
        return 0;
    }
    if (!read_mem((uintptr_t)native, data, 0x4000)) {
        free(data);
        return 0;
    }
    int found_view = 0;
    int found_projection = 0;
    size_t view = 0;
    size_t projection = 0;
    for (size_t off = 0; off + 64 <= 0x4000; off += 4) {
        float m[16];
        memcpy(m, data + off, sizeof(m));
        if (!found_view && fabsf(m[15] - 1.0f) < 0.001f) {
            const float *r0 = m, *r1 = m + 4, *r2 = m + 8;
            const float l0 = r0[0] * r0[0] + r0[1] * r0[1] + r0[2] * r0[2];
            const float l1 = r1[0] * r1[0] + r1[1] * r1[1] + r1[2] * r1[2];
            const float l2 = r2[0] * r2[0] + r2[1] * r2[1] + r2[2] * r2[2];
            const float d01 = r0[0] * r1[0] + r0[1] * r1[1] + r0[2] * r1[2];
            const float d02 = r0[0] * r2[0] + r0[1] * r2[1] + r0[2] * r2[2];
            const float d12 = r1[0] * r2[0] + r1[1] * r2[1] + r1[2] * r2[2];
            const int orthonormal = fabsf(l0 - 1.0f) < 0.01f && fabsf(l1 - 1.0f) < 0.01f &&
                                    fabsf(l2 - 1.0f) < 0.01f && fabsf(d01) < 0.02f &&
                                    fabsf(d02) < 0.02f && fabsf(d12) < 0.02f;
            if (orthonormal) {
                // Row-vector form: the translation lives in the last row. The
                // camera's own position must satisfy p * R + t = 0.
                const float px = -(m[0] * camera_position[0] + m[4] * camera_position[1] +
                                   m[8] * camera_position[2]);
                const float py = -(m[1] * camera_position[0] + m[5] * camera_position[1] +
                                   m[9] * camera_position[2]);
                const float pz = -(m[2] * camera_position[0] + m[6] * camera_position[1] +
                                   m[10] * camera_position[2]);
                const int matches = fabsf(px - m[12]) < 0.5f && fabsf(py - m[13]) < 0.5f &&
                                    fabsf(pz - m[14]) < 0.5f;
                if (matches) {
                    found_view = 1;
                    view = off;
                }
            }
        }
        if (!found_projection && fabsf(m[15]) < 0.001f && fabsf(m[11] + 1.0f) < 0.01f &&
            fabsf(m[14]) > 0.0001f && m[0] > 0.01f && m[5] > 0.01f) {
            found_projection = 1;
            projection = off;
        }
    }
    free(data);
    if (!found_view || !found_projection) {
        return 0;
    }
    *view_offset = view;
    *projection_offset = projection;
    return 1;
}

// Projects a world point through the camera's own matrices (row-vector form,
// exactly how Unity builds them). Returns 0 when the point is behind the camera.
int project_with_matrices(const float view[16], const float projection[16],
                          float pixel_width, float pixel_height,
                          const float point[3], float *screen_x, float *screen_y) {
    const float vx = view[0] * point[0] + view[4] * point[1] + view[8] * point[2] + view[12];
    const float vy = view[1] * point[0] + view[5] * point[1] + view[9] * point[2] + view[13];
    const float vz = view[2] * point[0] + view[6] * point[1] + view[10] * point[2] + view[14];
    if (vz > -0.05f) {
        return 0;  // Unity camera space looks down -Z
    }
    const float clip_x = projection[0] * vx + projection[4] * vy + projection[8] * vz +
                         projection[12];
    const float clip_y = projection[1] * vx + projection[5] * vy + projection[9] * vz +
                         projection[13];
    const float clip_w = projection[3] * vx + projection[7] * vy + projection[11] * vz +
                         projection[15];
    if (clip_w <= 0.0001f) {
        return 0;
    }
    const float ndc_x = clip_x / clip_w;
    const float ndc_y = clip_y / clip_w;
    *screen_x = (ndc_x * 0.5f + 0.5f) * pixel_width;
    *screen_y = (1.0f - (ndc_y * 0.5f + 0.5f)) * pixel_height;
    return 1;
}

int bridge_project_bones(const float *world, int pairs, float *out, int max_segments,
                         float screen_width, float screen_height) {
    if (!g_resolved || world == NULL || out == NULL || pairs <= 0 || max_segments <= 0) {
        return 0;
    }
    if (!(screen_width >= 1.0f) || !(screen_height >= 1.0f) || !isfinite(screen_width) ||
        !isfinite(screen_height)) {
        return 0;
    }
    pthread_mutex_lock(&g_camera_cache.mutex);
    const uint64_t camera_native = g_camera_cache.native;
    const size_t view_offset = g_camera_cache.view_offset;
    const size_t projection_offset = g_camera_cache.projection_offset;
    const float pixel_width = g_camera_cache.pixel_width;
    const float pixel_height = g_camera_cache.pixel_height;
    const int ready = g_camera_cache.ready;
    pthread_mutex_unlock(&g_camera_cache.mutex);
    if (!ready || !native_alive(camera_native)) {
        return 0;
    }
    float view_matrix[16];
    float projection_matrix[16];
    if (!read_mem((uintptr_t)camera_native + view_offset, view_matrix, sizeof(view_matrix)) ||
        !read_mem((uintptr_t)camera_native + projection_offset, projection_matrix,
                  sizeof(projection_matrix))) {
        return 0;
    }

    int written = 0;
    for (int i = 0; i < pairs && written < max_segments; ++i) {
        const float *pair = world + i * 6;
        if (!finite3(pair) || !finite3(pair + 3)) {
            continue;
        }
        float screen[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        int valid = 1;
        for (int endpoint = 0; endpoint < 2; ++endpoint) {
            float pixel_x = 0.0f;
            float pixel_y = 0.0f;
            if (!project_with_matrices(view_matrix, projection_matrix, pixel_width,
                                       pixel_height, pair + endpoint * 3, &pixel_x,
                                       &pixel_y)) {
                valid = 0;
                break;
            }
            const float projected_x = pixel_x * (screen_width / pixel_width);
            const float projected_y = pixel_y * (screen_height / pixel_height);
            if (!isfinite(projected_x) || !isfinite(projected_y) ||
                projected_x < -10000.0f || projected_x > 10000.0f ||
                projected_y < -10000.0f || projected_y > 10000.0f) {
                valid = 0;
                break;
            }
            screen[endpoint * 2] = projected_x;
            screen[endpoint * 2 + 1] = projected_y;
        }
        if (!valid) {
            continue;
        }
        memcpy(out + written * 4, screen, sizeof(screen));
        ++written;
    }
    return written;
}
