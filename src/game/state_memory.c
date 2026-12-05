#define _POSIX_C_SOURCE 200809L
// Raw process-memory access and the il2cpp metadata scan used to find classes.
#include "phasmohook/state_internal.h"

int gm_mem = -1;
Region gm_regions[MAX_REGIONS];
int gm_region_count = 0;
uint8_t *gm_scan_buffer = NULL;

int gm_read_mem(uintptr_t address, void *buffer, size_t size) {
    if (gm_mem < 0 || address == 0) {
        return 0;
    }
    const ssize_t read = pread(gm_mem, buffer, size, (off_t)address);
    return read == (ssize_t)size;
}

uint64_t gm_read_u64(uintptr_t address) {
    uint64_t value = 0;
    gm_read_mem(address, &value, sizeof(value));
    return value;
}

uint32_t gm_read_u32(uintptr_t address) {
    uint32_t value = 0;
    gm_read_mem(address, &value, sizeof(value));
    return value;
}

uint8_t gm_read_u8(uintptr_t address) {
    uint8_t value = 0;
    gm_read_mem(address, &value, sizeof(value));
    return value;
}


// --- maps -------------------------------------------------------------------

#define MAX_REGIONS 4096

void gm_load_maps(void) {
    FILE *file = fopen("/proc/self/maps", "r");
    if (file == NULL) {
        return;
    }
    char line[1024];
    gm_region_count = 0;
    while (fgets(line, sizeof(line), file) != NULL && gm_region_count < MAX_REGIONS) {
        unsigned long start = 0;
        unsigned long end = 0;
        char perms[8] = "";
        if (sscanf(line, "%lx-%lx %7s", &start, &end, perms) != 3) {
            continue;
        }
        Region *region = &gm_regions[gm_region_count++];
        region->start = start;
        region->end = end;
        region->writable = strchr(perms, 'w') != NULL;
        region->metadata = strstr(line, "global-metadata.dat") != NULL;
    }
    fclose(file);
}

// --- class resolution -------------------------------------------------------

#define MAX_NAME_ADDRESSES 64
#define SCAN_CHUNK (32u * 1024u * 1024u)


// Addresses of `text` inside the mapped metadata (all occurrences).

int name_addresses(const char *text, uintptr_t *out, int capacity) {
    const size_t length = strlen(text) + 1;
    int found = 0;
    for (int i = 0; i < gm_region_count && found < capacity; ++i) {
        if (!gm_regions[i].metadata) {
            continue;
        }
        for (uintptr_t position = gm_regions[i].start;
             position < gm_regions[i].end && found < capacity;) {
            const size_t size = (gm_regions[i].end - position) < SCAN_CHUNK
                                    ? (size_t)(gm_regions[i].end - position)
                                    : SCAN_CHUNK;
            if (!gm_read_mem(position, gm_scan_buffer, size)) {
                break;
            }
            for (size_t offset = 0; offset + length <= size; ++offset) {
                if (gm_scan_buffer[offset] == (uint8_t)text[0] &&
                    memcmp(gm_scan_buffer + offset, text, length) == 0) {
                    if (found < capacity) {
                        out[found++] = position + offset;
                    }
                }
            }
            position += size;
        }
    }
    return found;
}

// Validates a candidate Il2CppClass: static_fields must exist and hold an
// object of that very class.
int valid_class(uintptr_t klass, uintptr_t *static_fields) {
    const uintptr_t fields = gm_read_u64(klass + CLASS_STATIC_FIELDS);
    if (fields == 0) {
        return 0;
    }
    const uintptr_t instance = gm_read_u64(fields);
    if (instance == 0 || gm_read_u64(instance) != klass) {
        return 0;
    }
    *static_fields = fields;
    return 1;
}

uintptr_t resolve_class_static(const char *name) {
    uintptr_t addresses[MAX_NAME_ADDRESSES];
    const int count = name_addresses(name, addresses, MAX_NAME_ADDRESSES);
    if (count == 0) {
        return 0;
    }

    for (int i = 0; i < gm_region_count; ++i) {
        if (!gm_regions[i].writable) {
            continue;
        }
        for (uintptr_t position = gm_regions[i].start; position < gm_regions[i].end;) {
            const size_t size = (gm_regions[i].end - position) < SCAN_CHUNK
                                    ? (size_t)(gm_regions[i].end - position)
                                    : SCAN_CHUNK;
            if (!gm_read_mem(position, gm_scan_buffer, size)) {
                break;
            }
            const size_t words = size / 8;
            const uint64_t *values = (const uint64_t *)gm_scan_buffer;
            for (size_t word = 0; word < words; ++word) {
                for (int j = 0; j < count; ++j) {
                    if (values[word] != (uint64_t)addresses[j]) {
                        continue;
                    }
                    const uintptr_t field_pointer = position + word * 8;
                    const uintptr_t klass = field_pointer - CLASS_NAME_OFFSET;
                    uintptr_t static_fields = 0;
                    if (valid_class(klass, &static_fields)) {
                        return static_fields;
                    }
                }
            }
            position += size;
        }
    }
    return 0;
}

// --- state ------------------------------------------------------------------


void read_string(uintptr_t pointer, char *out, size_t capacity) {
    out[0] = '\0';
    if (pointer == 0 || capacity < 2) {
        return;
    }
    const uint32_t length = gm_read_u32(pointer + STRING_LENGTH);
    if (length == 0 || length > 256) {
        return;
    }
    uint16_t characters[257];
    if (!gm_read_mem(pointer + STRING_CHARS, characters, length * 2)) {
        return;
    }
    // Il2Cpp strings are UTF-16: convert to UTF-8, surrogate pairs included, so
    // Cyrillic, CJK and Hangul nicknames survive instead of becoming '?'.
    size_t written = 0;
    for (uint32_t i = 0; i < length && written + 4 < capacity; ++i) {
        uint32_t codepoint = characters[i];
        if (codepoint >= 0xD800 && codepoint <= 0xDBFF && i + 1 < length &&
            characters[i + 1] >= 0xDC00 && characters[i + 1] <= 0xDFFF) {
            codepoint = 0x10000 + ((codepoint - 0xD800) << 10) + (characters[i + 1] - 0xDC00);
            ++i;
        }
        if (codepoint < 0x20) {
            out[written++] = ' ';
            continue;
        }
        if (codepoint < 0x80) {
            out[written++] = (char)codepoint;
        } else if (codepoint < 0x800) {
            out[written++] = (char)(0xC0 | (codepoint >> 6));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        } else if (codepoint < 0x10000) {
            out[written++] = (char)(0xE0 | (codepoint >> 12));
            out[written++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        } else {
            out[written++] = (char)(0xF0 | (codepoint >> 18));
            out[written++] = (char)(0x80 | ((codepoint >> 12) & 0x3F));
            out[written++] = (char)(0x80 | ((codepoint >> 6) & 0x3F));
            out[written++] = (char)(0x80 | (codepoint & 0x3F));
        }
    }
    out[written] = '\0';
}

void room_name(uintptr_t room_object, char *out, size_t capacity) {
    out[0] = '\0';
    if (room_object == 0) {
        return;
    }
    read_string(gm_read_u64(room_object + ROOM_NAME), out, capacity);
}


const char* class_name_of(uintptr_t object) {
    // Thread-local: the state thread and the render thread both validate classes
    // and a shared buffer could hand one thread another object's name.
    static __thread char buffer[64];
    if (object == 0) {
        return NULL;
    }
    const uintptr_t klass = gm_read_u64(object);
    if (klass == 0) {
        return NULL;
    }
    const uintptr_t name = gm_read_u64(klass + 0x10);
    if (name == 0 || !gm_read_mem(name, buffer, sizeof(buffer) - 1)) {
        return NULL;
    }
    buffer[sizeof(buffer) - 1] = '\0';
    return buffer;
}

