// Generated-table lookup for the deobfuscated field names.
#include "field_names.h"

#include <string.h>

#include "field_names.inc"

#define FIELD_NAME_COUNT (sizeof(kFieldNameEntries) / sizeof(kFieldNameEntries[0]))

// Values verified in game that the order-based reference mapping gets wrong.
// 0.20.0.0 reordered some adjacent bools, so the generated table put
// delayedBySmudgeStick at 0xF3; the field the layer watches for hunting is
// there, as confirmed by the in-game hunt banner.
static const FieldNameEntry kFieldNameOverrides[] = {
    {"GhostAI", 0x00f3, "isHunting"},
    // The reference mapper missed the LevelRoom temperature block; these names
    // are the old layout shifted by the same 0x20 as roomName/isBasementOrAttic.
    {"LevelRoom", 0x0088, "temperature"},
    {"LevelRoom", 0x008c, "maximumTemperature"},
    {"LevelRoom", 0x0090, "minimumTemperature"},
    {"LevelRoom", 0x0094, "currentPlayerInRoomTimer"},
};
#define FIELD_NAME_OVERRIDE_COUNT \
    (sizeof(kFieldNameOverrides) / sizeof(kFieldNameOverrides[0]))

// First entry whose type is >= `type` in byte order (the table is sorted the
// same way by the generator).
static size_t lower_bound_type(const char *type) {
    size_t low = 0;
    size_t high = FIELD_NAME_COUNT;
    while (low < high) {
        const size_t middle = low + (high - low) / 2;
        if (strcmp(kFieldNameEntries[middle].type, type) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

const char *field_name_lookup(const char *runtime_type, size_t offset) {
    if (runtime_type == NULL || offset > 0xFFFFFFu) {
        return NULL;
    }
    for (size_t i = 0; i < FIELD_NAME_OVERRIDE_COUNT; ++i) {
        if (strcmp(kFieldNameOverrides[i].type, runtime_type) == 0 &&
            kFieldNameOverrides[i].offset == (uint32_t)offset) {
            return kFieldNameOverrides[i].name;
        }
    }
    size_t index = lower_bound_type(runtime_type);
    for (; index < FIELD_NAME_COUNT && strcmp(kFieldNameEntries[index].type, runtime_type) == 0;
         ++index) {
        if (kFieldNameEntries[index].offset == (uint32_t)offset) {
            return kFieldNameEntries[index].name;
        }
    }
    return NULL;
}

int field_offset_lookup(const char *runtime_type, const char *original_name, size_t *offset) {
    if (runtime_type == NULL || original_name == NULL || offset == NULL) {
        return 0;
    }
    for (size_t i = 0; i < FIELD_NAME_OVERRIDE_COUNT; ++i) {
        if (strcmp(kFieldNameOverrides[i].type, runtime_type) == 0 &&
            strcmp(kFieldNameOverrides[i].name, original_name) == 0) {
            *offset = kFieldNameOverrides[i].offset;
            return 1;
        }
    }
    size_t index = lower_bound_type(runtime_type);
    for (; index < FIELD_NAME_COUNT && strcmp(kFieldNameEntries[index].type, runtime_type) == 0;
         ++index) {
        if (strcmp(kFieldNameEntries[index].name, original_name) == 0) {
            *offset = kFieldNameEntries[index].offset;
            return 1;
        }
    }
    return 0;
}

size_t field_name_count(void) { return FIELD_NAME_COUNT; }
