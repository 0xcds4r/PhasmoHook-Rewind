#define _POSIX_C_SOURCE 200809L

// Reading the game's memory: /proc/self/maps, /proc/self/mem and the PE export
// table. Nothing here calls into the game.
#include "bridge_internal.h"

#include "phasmohook/log.h"

#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

void bridge_log(const char *format, ...) {
    char buffer[1024];
    va_list args;
    va_start(args, format);
    vsnprintf(buffer, sizeof(buffer), format, args);
    va_end(args);
    pha_log("%s", buffer);
}

// --- reading the game's memory ---------------------------------------------

int read_mem(uintptr_t address, void *buffer, size_t size) {
    if (g_mem < 0 || address == 0) {
        return 0;
    }
    return pread(g_mem, buffer, size, (off_t)address) == (ssize_t)size;
}

uint32_t read_u32(uintptr_t address) {
    uint32_t value = 0;
    read_mem(address, &value, sizeof(value));
    return value;
}

uint64_t read_pointer(uintptr_t address) {
    uint64_t value = 0;
    read_mem(address, &value, sizeof(value));
    return value;
}

uint16_t read_u16(uintptr_t address) {
    uint16_t value = 0;
    read_mem(address, &value, sizeof(value));
    return value;
}

// --- locating the module and its exports ------------------------------------

// --- mapped regions: a candidate must point inside one before we touch it ---

typedef struct {
    uintptr_t start;
    uintptr_t end;
    int executable;
    int writable;
} BridgeRegion;

#define MAX_BRIDGE_REGIONS 65536
static BridgeRegion g_regions[MAX_BRIDGE_REGIONS];
int g_region_count = 0;

void load_regions(void) {
    FILE *maps = fopen("/proc/self/maps", "r");
    if (maps == NULL) {
        return;
    }
    char line[512];
    g_region_count = 0;
    while (fgets(line, sizeof(line), maps) != NULL && g_region_count < MAX_BRIDGE_REGIONS) {
        unsigned long start = 0;
        unsigned long end = 0;
        char perms[8] = "";
        if (sscanf(line, "%lx-%lx %7s", &start, &end, perms) != 3) {
            continue;
        }
        BridgeRegion *region = &g_regions[g_region_count++];
        region->start = start;
        region->end = end;
        region->writable = strchr(perms, 'w') != NULL;
        region->executable = strchr(perms, 'x') != NULL;
    }
    fclose(maps);
}

// The region snapshot is taken once at resolve time. A managed object can live in
// a mapping created later (or past the old entry cap), and then object_alive lied
// about a perfectly good object. Reload the maps on a miss, at most once a second.
int in_region(uintptr_t address, int want_executable, int want_writable) {
    for (int i = 0; i < g_region_count; ++i) {
        if (address < g_regions[i].start || address >= g_regions[i].end) {
            continue;
        }
        if (want_executable && !g_regions[i].executable) {
            return 0;
        }
        if (want_writable && !g_regions[i].writable) {
            return 0;
        }
        return 1;
    }
    return 0;
}

int in_region_refresh(uintptr_t address, int want_executable, int want_writable) {
    if (in_region(address, want_executable, want_writable)) {
        return 1;
    }
    static double last = 0.0;
    const double now = now_seconds();
    if (now - last < 1.0) {
        return 0;
    }
    last = now;
    load_regions();
    return in_region(address, want_executable, want_writable);
}

int readable(uintptr_t address, size_t size) {
    uint8_t probe[8];
    if (size > sizeof(probe) || address == 0) {
        size = sizeof(probe);
    }
    return read_mem(address, probe, size);
}

// A managed object start: klass here, monitor NULL, native pointer into a
// mapped, readable region. Random qwords equal to a class pointer usually fail
// one of these.
int looks_like_object(uintptr_t candidate, void *klass) {
    if (read_pointer(candidate) != (uint64_t)(uintptr_t)klass) {
        return 0;
    }
    if (read_pointer(candidate + 0x08) != 0) {
        return 0;
    }
    const uintptr_t native = read_pointer(candidate + 0x10);
    if (native == 0 || !in_region(native, 0, 0) || !readable(native, 8)) {
        return 0;
    }
    // Unity's native objects do not always start with a plain vtable pointer,
    // so the vtable check is only advisory: the klass + native checks are what
    // make a candidate plausible.
    return 1;
}

uintptr_t find_module_base(const char *needle) {
    FILE *maps = fopen("/proc/self/maps", "r");
    if (maps == NULL) {
        return 0;
    }
    char line[1024];
    uintptr_t base = 0;
    while (fgets(line, sizeof(line), maps) != NULL) {
        if (strstr(line, needle) == NULL) {
            continue;
        }
        unsigned long start = 0;
        if (sscanf(line, "%lx-", &start) == 1) {
            base = start;
            break;
        }
    }
    fclose(maps);
    return base;
}

// RVA of an export from the PE export directory.
uint32_t export_rva(const char *name) {
    const uintptr_t base = g_module;
    uint32_t pe_offset = read_u32(base + 0x3C);
    if (pe_offset == 0) {
        return 0;
    }
    const uintptr_t nt = base + pe_offset;
    if (read_u32(nt) != 0x00004550) {  // "PE\0\0"
        return 0;
    }
    const uint16_t optional_size = read_u16(nt + 20);
    (void)optional_size;
    const uintptr_t optional = nt + 24;
    if (read_u16(optional) != 0x20B) {  // PE32+
        return 0;
    }
    const uint32_t export_rva = read_u32(optional + 112);
    if (export_rva == 0) {
        return 0;
    }
    const uintptr_t directory = base + export_rva;
    const uint32_t name_count = read_u32(directory + 24);
    const uint32_t names_rva = read_u32(directory + 32);
    const uint32_t ordinals_rva = read_u32(directory + 36);
    const uint32_t functions_rva = read_u32(directory + 28);

    for (uint32_t i = 0; i < name_count; ++i) {
        const uint32_t name_rva = read_u32(base + names_rva + i * 4);
        char candidate[128] = "";
        if (!read_mem(base + name_rva, candidate, sizeof(candidate) - 1)) {
            continue;
        }
        if (strcmp(candidate, name) != 0) {
            continue;
        }
        const uint16_t ordinal = read_u16(base + ordinals_rva + i * 2);
        return read_u32(base + functions_rva + ordinal * 4);
    }
    return 0;
}

// Collects managed objects of class `klass` that own a live native object.
int find_instances_of(void *klass, uintptr_t *out, int capacity) {
    if (g_mem < 0 || klass == NULL || out == NULL) {
        return 0;
    }
    uint8_t *buffer = malloc(32u * 1024u * 1024u);
    if (buffer == NULL) {
        return 0;
    }
    int found = 0;
    FILE *maps = fopen("/proc/self/maps", "r");
    if (maps != NULL) {
        char line[512];
        while (found < capacity && fgets(line, sizeof(line), maps) != NULL) {
            unsigned long start = 0;
            unsigned long end = 0;
            char perms[8] = "";
            if (sscanf(line, "%lx-%lx %7s", &start, &end, perms) != 3 || strchr(perms, 'w') == NULL) {
                continue;
            }
            for (uintptr_t position = start; position < end && found < capacity;) {
                const size_t size = (end - position) < (32u * 1024u * 1024u)
                                        ? (size_t)(end - position)
                                        : (32u * 1024u * 1024u);
                if (!read_mem(position, buffer, size)) {
                    break;
                }
                const uint64_t wanted = (uint64_t)(uintptr_t)klass;
                for (size_t offset = 0; offset + 8 <= size; offset += 8) {
                    uint64_t value = 0;
                    memcpy(&value, buffer + offset, sizeof(value));
                    if (value != wanted) {
                        continue;
                    }
                    const uintptr_t candidate = position + offset;
                    if (looks_like_object(candidate, klass)) {
                        out[found++] = candidate;
                        if (found >= capacity) {
                            break;
                        }
                    }
                }
                position += size;
            }
        }
        fclose(maps);
    }
    free(buffer);
    return found;
}

double now_seconds(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}
