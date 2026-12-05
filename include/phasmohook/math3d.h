// Small 3D helpers (no engine dependency).
#pragma once

#include <math.h>
#include <stdint.h>

typedef struct {
    float x;
    float y;
    float z;
} PhaVec3;

static inline int pha_finite(float value) { return isfinite(value); }

static inline int pha_finite3(const float value[3]) {
    return isfinite(value[0]) && isfinite(value[1]) && isfinite(value[2]);
}

static inline float pha_clampf(float value, float low, float high) {
    return value < low ? low : (value > high ? high : value);
}

static inline float pha_distance3(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0];
    const float dy = a[1] - b[1];
    const float dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}
