// Original field names recovered by matching the current dump against an older,
// non-obfuscated reference. Keyed by the runtime class name and the field
// offset, so it survives obfuscation of the field identifiers.
#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    const char *type;
    uint32_t offset;
    const char *name;
} FieldNameEntry;

// Original name for (runtime class, field offset), or NULL when the field is
// new in this build and the reference dump has no counterpart.
const char *field_name_lookup(const char *runtime_type, size_t offset);

// Original field offset for (runtime class, original field name).
int field_offset_lookup(const char *runtime_type, const char *original_name, size_t *offset);

size_t field_name_count(void);
