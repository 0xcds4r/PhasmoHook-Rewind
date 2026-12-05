// Camera cache and projection: the native Camera keeps its worldToCamera and
// projection matrices inline, so the presenting thread only reads them out.
#include "bridge_internal.h"

#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static pthread_mutex_t g_camera_mutex = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_camera_native = 0;
static size_t g_camera_view_offset = 0;
static size_t g_camera_projection_offset = 0;
static float g_camera_pixel_width = 0.0f;
static float g_camera_pixel_height = 0.0f;
static int g_camera_ready = 0;

// The native Camera keeps its worldToCameraMatrix and projectionMatrix inline;
// both are found once by shape and then re-read per frame (they change with the
// camera). Pure memory reads - no managed call is involved in projecting a
// joint, which is what made WorldToScreenPoint unreliable from this thread.
static int camera_matrix_offsets(uint64_t native, size_t *view_offset,
                                 size_t *projection_offset, const float camera_position[3]) {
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
static int project_with_matrices(const float view[16], const float projection[16],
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

// Main thread only. Cheap when the camera did not change.
void update_camera_cache(void) {
    const uint64_t camera_object = g_camera_override;
    if (camera_object == 0 || !object_alive(camera_object)) {
        pthread_mutex_lock(&g_camera_mutex);
        g_camera_ready = 0;
        pthread_mutex_unlock(&g_camera_mutex);
        return;
    }
    const uint64_t native = read_pointer((uintptr_t)camera_object + 0x10);
    if (!native_alive(native)) {
        pthread_mutex_lock(&g_camera_mutex);
        g_camera_ready = 0;
        pthread_mutex_unlock(&g_camera_mutex);
        return;
    }
    static uint64_t cached_native = 0;
    static size_t view_offset = 0;
    static size_t projection_offset = 0;
    static float pixel_width = 0.0f;
    static float pixel_height = 0.0f;
    static int have_offsets = 0;
    if ((native != cached_native || !have_offsets || pixel_width < 1.0f) &&
        g_methods.get_transform != NULL) {
        have_offsets = 0;
        cached_native = native;
        pixel_width = 0.0f;
        pixel_height = 0.0f;
        const uint64_t transform = win_call1(g_methods.get_transform, camera_object);
        if (transform != 0) {
            const uint64_t transform_native = read_pointer((uintptr_t)transform + 0x10);
            if (native_alive(transform_native)) {
                float position[3] = {0.0f, 0.0f, 0.0f};
                win_call2(g_methods.get_position, transform_native,
                          (uint64_t)(uintptr_t)position);
                if (finite3(position) && camera_matrix_offsets(native, &view_offset,
                                                               &projection_offset, position)) {
                    have_offsets = 1;
                }
            }
        }
        if (have_offsets && g_methods.get_pixel_width != NULL &&
            g_methods.get_pixel_height != NULL) {
            const float width = (float)(int32_t)win_call1(g_methods.get_pixel_width, native);
            const float height = (float)(int32_t)win_call1(g_methods.get_pixel_height, native);
            if (width >= 1.0f && height >= 1.0f && width < 16384.0f && height < 16384.0f) {
                pixel_width = width;
                pixel_height = height;
            }
        }
        bridge_log("camera: matrices at view +0x%zx proj +0x%zx, pixel %.0fx%.0f",
                   view_offset, projection_offset, pixel_width, pixel_height);
    }
    pthread_mutex_lock(&g_camera_mutex);
    g_camera_native = native;
    g_camera_view_offset = view_offset;
    g_camera_projection_offset = projection_offset;
    g_camera_pixel_width = pixel_width;
    g_camera_pixel_height = pixel_height;
    g_camera_ready = have_offsets && pixel_width >= 1.0f && pixel_height >= 1.0f ? 1 : 0;
    pthread_mutex_unlock(&g_camera_mutex);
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
    pthread_mutex_lock(&g_camera_mutex);
    const uint64_t camera_native = g_camera_native;
    const size_t view_offset = g_camera_view_offset;
    const size_t projection_offset = g_camera_projection_offset;
    const float pixel_width = g_camera_pixel_width;
    const float pixel_height = g_camera_pixel_height;
    const int ready = g_camera_ready;
    pthread_mutex_unlock(&g_camera_mutex);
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

// Projects the tracked ghost for the off-screen marker. Returns 1 when a marker
// should be drawn: `visible` tells whether the point is inside the frame, the
// coordinates are in screen pixels either way, and `distance` is in metres.
int bridge_ghost_screen(int screen_width, int screen_height, float *screen_x,
                        float *screen_y, float *distance, int *visible) {
    if (!g_resolved || g_target == 0 || screen_x == NULL || screen_y == NULL) {
        return 0;
    }
    float world[3];
    int have_screen = 0;
    float world_distance = 0.0f;
    pthread_mutex_lock(&g_world_mutex);
    have_screen = g_have_screen;
    world[0] = g_world[0];
    world[1] = g_world[1];
    world[2] = g_world[2];
    world_distance = g_target_distance;
    pthread_mutex_unlock(&g_world_mutex);
    if (!have_screen) {
        return 0;
    }
    // The cached target survives a return to the lobby; without these guards the
    // arrow stayed on screen using stale coordinates.
    if (now_seconds() - g_world_time > 1.0 || !object_alive(g_target) ||
        !class_name_contains(g_target, "Ghost")) {
        return 0;
    }
    pthread_mutex_lock(&g_camera_mutex);
    const uint64_t camera_native = g_camera_native;
    const size_t view_offset = g_camera_view_offset;
    const size_t projection_offset = g_camera_projection_offset;
    const float pixel_width = g_camera_pixel_width;
    const float pixel_height = g_camera_pixel_height;
    const int camera_ready = g_camera_ready;
    pthread_mutex_unlock(&g_camera_mutex);
    if (!camera_ready || !native_alive(camera_native)) {
        return 0;
    }
    float view[16];
    float projection[16];
    if (!read_mem((uintptr_t)camera_native + view_offset, view, sizeof(view)) ||
        !read_mem((uintptr_t)camera_native + projection_offset, projection,
                  sizeof(projection))) {
        return 0;
    }
    const float vx = view[0] * world[0] + view[4] * world[1] + view[8] * world[2] + view[12];
    const float vy = view[1] * world[0] + view[5] * world[1] + view[9] * world[2] + view[13];
    const float vz = view[2] * world[0] + view[6] * world[1] + view[10] * world[2] + view[14];
    if (!isfinite(vx) || !isfinite(vy) || !isfinite(vz)) {
        return 0;
    }
    if (distance != NULL) {
        *distance = world_distance;
    }
    const float half_w = screen_width * 0.5f;
    const float half_h = screen_height * 0.5f;
    int is_visible = 0;
    float pixel_x = 0.0f;
    float pixel_y = 0.0f;

    // Yaw/pitch of the target in view space. The normalised perspective
    // direction saturates as soon as the point leaves the frame, which made the
    // arrow stand still while the player was still turning. The angles keep
    // changing all the way to the sides and behind.
    const float horizontal = sqrtf(vx * vx + vz * vz);
    // When the target is almost straight above or below, the horizontal yaw is
    // degenerate. Treating that as "behind" used to point the arrow down while
    // the ghost was up: keep it in the front hemisphere so the pitch decides.
    const int degenerate = horizontal <= 0.0001f;
    const float yaw_side = degenerate ? 0.0f : vx / horizontal;
    const float yaw_forward = degenerate ? 1.0f : -vz / horizontal;
    const float pitch = degenerate ? (vy >= 0.0f ? 1.5707964f : -1.5707964f)
                                   : atan2f(vy, horizontal);

    if (vz < -0.05f) {
        const float clip_x = projection[0] * vx + projection[4] * vy + projection[8] * vz +
                             projection[12];
        const float clip_y = projection[1] * vx + projection[5] * vy + projection[9] * vz +
                             projection[13];
        const float clip_w = projection[3] * vx + projection[7] * vy + projection[11] * vz +
                             projection[15];
        if (clip_w > 0.0001f) {
            const float ndc_x = clip_x / clip_w;
            const float ndc_y = clip_y / clip_w;
            if (ndc_x >= -1.0f && ndc_x <= 1.0f && ndc_y >= -1.0f && ndc_y <= 1.0f) {
                is_visible = 1;
                pixel_x = (ndc_x * 0.5f + 0.5f) * pixel_width;
                pixel_y = (1.0f - (ndc_y * 0.5f + 0.5f)) * pixel_height;
                pixel_x *= screen_width / pixel_width;
                pixel_y *= screen_height / pixel_height;
            }
        }
    }

    float direction_x = yaw_side;
    float direction_y = -sinf(pitch);
    if (yaw_forward < 0.0f) {
        // Behind the player: blend the vertical towards "down" as the target goes
        // to the back, so the marker slides along the bottom edge instead of
        // flipping. The blend fades out when the target is steeply above or below:
        // a ghost on the upper floor must still point up.
        const float blend = (-yaw_forward) * fabsf(cosf(pitch));
        direction_y = direction_y * (1.0f - blend) + 1.0f * blend;
    }

    if (!is_visible) {
        // Off screen or behind: place the marker where the ray towards the target
        // crosses the screen border, so the arrow and its position agree.
        float dx = direction_x;
        float dy = direction_y;
        const float length = sqrtf(dx * dx + dy * dy);
        if (!(length > 0.001f)) {
            dx = 0.0f;
            dy = -1.0f;
        } else {
            dx /= length;
            dy /= length;
        }
        const float limit_x = half_w - 90.0f;
        const float limit_y = half_h - 120.0f;
        float scale = 1.0e9f;
        if (fabsf(dx) > 0.0001f) {
            const float candidate = limit_x / fabsf(dx);
            if (candidate < scale) {
                scale = candidate;
            }
        }
        if (fabsf(dy) > 0.0001f) {
            const float candidate = limit_y / fabsf(dy);
            if (candidate < scale) {
                scale = candidate;
            }
        }
        if (!(scale < 1.0e8f)) {
            scale = 0.0f;
        }
        pixel_x = half_w + dx * scale;
        pixel_y = half_h + dy * scale;
    }

    if (visible != NULL) {
        *visible = is_visible;
    }
    *screen_x = pixel_x;
    *screen_y = pixel_y;
    return 1;
}
