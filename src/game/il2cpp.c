#define _POSIX_C_SOURCE 200809L

// Calls into the game's il2cpp runtime from the Linux layer.
//
// Wine maps the game as an ordinary Linux process, so GameAssembly.dll's code
// is in our address space. The only obstacles are the calling convention (the
// win_call* shims in winabi.S) and finding the exports (the PE export table is
// parsed straight out of /proc/self/mem).
#include "bridge_internal.h"

#include "phasmohook/crash.h"

#include "field_names.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

Exports g_exports;
Methods g_methods;
uint64_t g_domain = 0;
int g_resolved = 0;

// MethodInfo* itself (il2cpp_runtime_invoke needs this, not the code pointer).
void *method_info(void *klass, const char *name, int argc) {
    if (klass == NULL) {
        return NULL;
    }
    return (void *)win_call3(g_exports.class_get_method_from_name, (uint64_t)klass,
                             (uint64_t)(uintptr_t)name, (uint64_t)argc);
}

void *method_pointer(void *klass, const char *name, int argc) {
    if (klass == NULL) {
        return NULL;
    }
    void *method = (void *)win_call3(g_exports.class_get_method_from_name, (uint64_t)klass,
                                     (uint64_t)(uintptr_t)name, (uint64_t)argc);
    if (method == NULL) {
        bridge_log("bridge: method %s/%d not found", name, argc);
        return NULL;
    }
    uint64_t pointer = 0;
    read_mem((uintptr_t)method, &pointer, sizeof(pointer));
    return (void *)(uintptr_t)pointer;
}

// --- runtime reflection -----------------------------------------------------

static void *assembly_csharp_image(void) {
    if (g_exports.domain_assembly_open == NULL || g_exports.assembly_get_image == NULL) {
        return NULL;
    }
    void *assembly = (void *)(uintptr_t)win_call2(
        g_exports.domain_assembly_open, 0, (uint64_t)(uintptr_t)"Assembly-CSharp.dll");
    if (assembly == NULL) {
        return NULL;
    }
    return (void *)(uintptr_t)win_call1(g_exports.assembly_get_image,
                                        (uint64_t)(uintptr_t)assembly);
}

static void *csharp_class(const char *name) {
    void *image = assembly_csharp_image();
    if (image == NULL || name == NULL || g_exports.class_from_name == NULL) {
        return NULL;
    }
    return (void *)(uintptr_t)win_call3(g_exports.class_from_name, (uint64_t)(uintptr_t)image,
                                        (uint64_t)(uintptr_t)"",
                                        (uint64_t)(uintptr_t)name);
}

static const char *field_name_of(void *field) {
    if (field == NULL || g_exports.field_get_name == NULL) {
        return NULL;
    }
    return (const char *)(uintptr_t)win_call1(g_exports.field_get_name,
                                              (uint64_t)(uintptr_t)field);
}

static size_t field_offset_of(void *field) {
    if (field == NULL || g_exports.field_get_offset == NULL) {
        return 0;
    }
    return (size_t)win_call1(g_exports.field_get_offset, (uint64_t)(uintptr_t)field);
}

static unsigned field_flags_of(void *field) {
    if (field == NULL || g_exports.field_get_flags == NULL) {
        return 0;
    }
    return (unsigned)win_call1(g_exports.field_get_flags, (uint64_t)(uintptr_t)field);
}

static const char *class_name_of_ptr(void *klass) {
    if (klass == NULL || g_exports.class_get_name == NULL) {
        return NULL;
    }
    return (const char *)(uintptr_t)win_call1(g_exports.class_get_name,
                                              (uint64_t)(uintptr_t)klass);
}

static void dump_fields_of(void *klass) {
    if (klass == NULL || g_exports.class_get_fields == NULL) {
        return;
    }
    const char *runtime_type = class_name_of_ptr(klass);
    void *iter = NULL;
    int count = 0;
    for (;;) {
        void *field = (void *)(uintptr_t)win_call2(g_exports.class_get_fields,
                                                   (uint64_t)(uintptr_t)klass,
                                                   (uint64_t)(uintptr_t)&iter);
        if (field == NULL) {
            break;
        }
        const char *raw = field_name_of(field);
        const size_t offset = field_offset_of(field);
        const unsigned flags = field_flags_of(field);
        const char *original = field_name_lookup(runtime_type, offset);
        const char *display = original != NULL ? original : (raw != NULL ? raw : "?");
        const int obfuscated = original != NULL && raw != NULL && strcmp(original, raw) != 0;
        bridge_log("fields:   +0x%04zx %-36s%s%s%s", offset, display,
                   obfuscated ? " raw=" : "", obfuscated ? raw : "",
                   (flags & 0x10u) != 0 ? " static" : "");
        if (++count > 512) {
            bridge_log("fields:   ... truncated at 512");
            break;
        }
    }
}

void bridge_dump_fields(const char *class_name) {
    if (!g_resolved || class_name == NULL || g_exports.class_get_fields == NULL ||
        g_exports.field_get_name == NULL || g_exports.field_get_offset == NULL) {
        bridge_log("fields: reflection unavailable (resolved=%d exports=%p/%p/%p)", g_resolved,
                   g_exports.class_get_fields, g_exports.field_get_name,
                   g_exports.field_get_offset);
        return;
    }
    void *klass = csharp_class(class_name);
    if (klass == NULL) {
        bridge_log("fields: class %s not found", class_name);
        return;
    }
    bridge_log("fields: %s (%p)", class_name, klass);
    // The derived class first, then the base chain. Offsets are object-relative
    // in this layout (the base sits at 0), so they line up in the dump.
    int depth = 0;
    for (void *current = klass; current != NULL && depth < 8; ++depth) {
        const char *name = g_exports.class_get_name != NULL
                               ? (const char *)(uintptr_t)win_call1(
                                     g_exports.class_get_name, (uint64_t)(uintptr_t)current)
                               : NULL;
        bridge_log("fields: class %s (%p)", name != NULL ? name : "?", current);
        dump_fields_of(current);
        if (g_exports.class_get_parent == NULL) {
            break;
        }
        current = (void *)(uintptr_t)win_call1(g_exports.class_get_parent,
                                               (uint64_t)(uintptr_t)current);
    }
}

int bridge_field_offset(const char *class_name, const char *field_name, size_t *offset) {
    if (!g_resolved || class_name == NULL || field_name == NULL || offset == NULL) {
        return 0;
    }
    void *klass = csharp_class(class_name);
    if (klass == NULL) {
        return 0;
    }
    if (g_exports.class_get_field_from_name != NULL) {
        void *field = (void *)(uintptr_t)win_call2(
            g_exports.class_get_field_from_name, (uint64_t)(uintptr_t)klass,
            (uint64_t)(uintptr_t)field_name);
        if (field != NULL) {
            *offset = field_offset_of(field);
            return 1;
        }
        return 0;
    }
    if (g_exports.class_get_fields == NULL) {
        return 0;
    }
    void *iter = NULL;
    for (;;) {
        void *field = (void *)(uintptr_t)win_call2(g_exports.class_get_fields,
                                                   (uint64_t)(uintptr_t)klass,
                                                   (uint64_t)(uintptr_t)&iter);
        if (field == NULL) {
            return 0;
        }
        const char *name = field_name_of(field);
        if (name != NULL && strcmp(name, field_name) == 0) {
            *offset = field_offset_of(field);
            return 1;
        }
    }
}

int bridge_field_name(const char *class_name, size_t offset, char *out, size_t capacity) {
    if (!g_resolved || class_name == NULL || out == NULL || capacity < 2 ||
        g_exports.class_get_fields == NULL) {
        return 0;
    }
    void *klass = csharp_class(class_name);
    if (klass == NULL) {
        return 0;
    }
    int depth = 0;
    for (void *current = klass; current != NULL && depth < 8; ++depth) {
        const char *runtime_type = class_name_of_ptr(current);
        void *iter = NULL;
        for (;;) {
            void *field = (void *)(uintptr_t)win_call2(g_exports.class_get_fields,
                                                       (uint64_t)(uintptr_t)current,
                                                       (uint64_t)(uintptr_t)&iter);
            if (field == NULL) {
                break;
            }
            if (field_offset_of(field) == offset) {
                const char *original = field_name_lookup(runtime_type, offset);
                const char *raw = field_name_of(field);
                snprintf(out, capacity, "%s",
                         original != NULL ? original : (raw != NULL ? raw : "?"));
                return 1;
            }
        }
        if (g_exports.class_get_parent == NULL) {
            break;
        }
        current = (void *)(uintptr_t)win_call1(g_exports.class_get_parent,
                                               (uint64_t)(uintptr_t)current);
    }
    return 0;
}

int bridge_field_offset_original(const char *class_name, const char *original_name,
                                 size_t *offset) {
    if (class_name == NULL || original_name == NULL || offset == NULL) {
        return 0;
    }
    if (field_offset_lookup(class_name, original_name, offset)) {
        return 1;
    }
    return 0;
}

static int resolve_il2cpp_locked(void) {
    crash_set_phase("resolve");
    g_mem = open("/proc/self/mem", O_RDONLY);
    g_module = find_module_base("GameAssembly.dll");
    if (g_mem < 0 || g_module == 0) {
        bridge_log("bridge: GameAssembly.dll not found (base %p)", (void *)g_module);
        return 0;
    }

    g_exports.domain_get = (void *)(g_module + export_rva("il2cpp_domain_get"));
    g_exports.thread_attach = (void *)(g_module + export_rva("il2cpp_thread_attach"));
    g_exports.thread_detach = (void *)(g_module + export_rva("il2cpp_thread_detach"));
    g_exports.gc_disable = (void *)(g_module + export_rva("il2cpp_gc_disable"));
    g_exports.gc_enable = (void *)(g_module + export_rva("il2cpp_gc_enable"));
    g_exports.domain_assembly_open =
        (void *)(g_module + export_rva("il2cpp_domain_assembly_open"));
    g_exports.assembly_get_image = (void *)(g_module + export_rva("il2cpp_assembly_get_image"));
    g_exports.class_from_name = (void *)(g_module + export_rva("il2cpp_class_from_name"));
    g_exports.class_get_method_from_name =
        (void *)(g_module + export_rva("il2cpp_class_get_method_from_name"));
    g_exports.runtime_invoke = (void *)(g_module + export_rva("il2cpp_runtime_invoke"));
    g_exports.class_get_type = (void *)(g_module + export_rva("il2cpp_class_get_type"));
    // Reflection is optional: the layer still works when a build strips it.
    uint32_t rva = 0;
    if ((rva = export_rva("il2cpp_class_get_fields")) != 0) {
        g_exports.class_get_fields = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_class_get_field_from_name")) != 0) {
        g_exports.class_get_field_from_name = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_class_get_parent")) != 0) {
        g_exports.class_get_parent = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_field_get_name")) != 0) {
        g_exports.field_get_name = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_field_get_offset")) != 0) {
        g_exports.field_get_offset = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_field_get_flags")) != 0) {
        g_exports.field_get_flags = (void *)(g_module + rva);
    }
    if ((rva = export_rva("il2cpp_class_get_name")) != 0) {
        g_exports.class_get_name = (void *)(g_module + rva);
    }

    if (g_exports.domain_get == NULL || g_exports.thread_attach == NULL ||
        g_exports.domain_assembly_open == NULL || g_exports.assembly_get_image == NULL ||
        g_exports.class_from_name == NULL || g_exports.class_get_method_from_name == NULL) {
        bridge_log("bridge: exports missing");
        return 0;
    }

    const uint64_t domain = win_call0(g_exports.domain_get);
    if (domain == 0) {
        bridge_log("bridge: no domain");
        return 0;
    }
    // Deliberately no thread attach: attaching the presenting thread hangs this
    // build (the Windows plugin hit the same wall). The calls used below are
    // metadata lookups and native icalls, which read the domain directly.
    g_domain = domain;
    bridge_log("bridge: domain %p (no thread attach)", (void *)domain);

    void *core = (void *)win_call2(g_exports.domain_assembly_open, 0,
                                   (uint64_t)(uintptr_t)"UnityEngine.CoreModule.dll");
    void *core_image = core != NULL
                           ? (void *)win_call1(g_exports.assembly_get_image,
                                               (uint64_t)(uintptr_t)core)
                           : NULL;
    if (core_image == NULL) {
        bridge_log("bridge: no UnityEngine.CoreModule image");
        return 0;
    }

    void *component = (void *)win_call3(g_exports.class_from_name, (uint64_t)(uintptr_t)core_image,
                                        (uint64_t)(uintptr_t)"UnityEngine",
                                        (uint64_t)(uintptr_t)"Component");
    void *transform = (void *)win_call3(g_exports.class_from_name, (uint64_t)(uintptr_t)core_image,
                                        (uint64_t)(uintptr_t)"UnityEngine",
                                        (uint64_t)(uintptr_t)"Transform");
    void *camera = (void *)win_call3(g_exports.class_from_name, (uint64_t)(uintptr_t)core_image,
                                     (uint64_t)(uintptr_t)"UnityEngine",
                                     (uint64_t)(uintptr_t)"Camera");
    if (component == NULL || transform == NULL || camera == NULL) {
        bridge_log("bridge: classes missing %p %p %p", component, transform, camera);
        return 0;
    }

    g_methods.get_transform = method_pointer(component, "get_transform", 0);
    g_methods.get_position = method_pointer(transform, "get_position_Injected", 2);
    g_methods.get_main = method_pointer(camera, "get_main", 0);
    g_methods.get_main_managed = g_methods.get_main;
    // get_main_Injected is the icall behind Camera.main and returns the native
    // camera pointer directly - no managed thread state needed, unlike get_main.
    g_methods.get_main_native = method_pointer(camera, "get_main_Injected", 0);
    // (IntPtr _unity_self, in Vector3 world, int eye, out Vector3 screen)
    g_methods.world_to_screen = method_pointer(camera, "WorldToScreenPoint_Injected", 4);

    void *animation = (void *)win_call2(g_exports.domain_assembly_open, 0,
                                        (uint64_t)(uintptr_t)"UnityEngine.AnimationModule.dll");
    void *animation_image = animation != NULL
                                ? (void *)win_call1(g_exports.assembly_get_image,
                                                    (uint64_t)(uintptr_t)animation)
                                : NULL;
    void *animator = animation_image != NULL
                         ? (void *)win_call3(g_exports.class_from_name,
                                             (uint64_t)(uintptr_t)animation_image,
                                             (uint64_t)(uintptr_t)"UnityEngine",
                                             (uint64_t)(uintptr_t)"Animator")
                         : NULL;
    g_methods.get_bone_transform = method_pointer(animator, "GetBoneTransform", 1);
    // Must be the _Injected form: the managed getters need a thread state and
    // crashed the game, exactly like ServerManager.StartGame did.
    g_methods.get_rotation = method_pointer(transform, "get_rotation_Injected", 2);

    g_methods.get_pixel_width = method_pointer(camera, "get_pixelWidth_Injected", 1);
    g_methods.get_pixel_height = method_pointer(camera, "get_pixelHeight_Injected", 1);
    bridge_log("bridge: pixel getters %p %p", g_methods.get_pixel_width,
               g_methods.get_pixel_height);
    bridge_log("bridge: animator %p, GetBoneTransform %p", animator,
               g_methods.get_bone_transform);
    {
        void *assembly = (void *)win_call2(g_exports.domain_assembly_open, 0,
                                           (uint64_t)(uintptr_t)"Assembly-CSharp.dll");
        void *image = assembly != NULL
                          ? (void *)win_call1(g_exports.assembly_get_image,
                                              (uint64_t)(uintptr_t)assembly)
                          : NULL;
        void *player_anim = image != NULL
                                ? (void *)win_call3(g_exports.class_from_name,
                                                    (uint64_t)(uintptr_t)image,
                                                    (uint64_t)(uintptr_t)"",
                                                    (uint64_t)(uintptr_t)"PlayerCharacterAnimations")
                                : NULL;
        if (player_anim != NULL) {
            g_methods.get_animator = method_pointer(player_anim, "get_Animator", 0);
        }
        bridge_log("bridge: PlayerCharacterAnimations %p get_Animator %p", player_anim,
                   g_methods.get_animator);
    }
    bridge_log("bridge: methods transform %p position %p main %p native %p project %p",
               g_methods.get_transform, g_methods.get_position, g_methods.get_main,
               g_methods.get_main_native, g_methods.world_to_screen);
    if (g_methods.get_transform == NULL || g_methods.get_position == NULL ||
        g_methods.get_main == NULL || g_methods.world_to_screen == NULL) {
        return 0;
    }
    if (g_region_count == 0) {
        load_regions();
    }
    // Resolved from here on: a detour fired during the hook installation must not
    // re-enter resolve_il2cpp and swap the pointers twice.
    g_resolved = 1;

    // Hook the main-thread update so managed calls can be queued from the render
    // thread.
    {
        void *assembly = (void *)win_call2(g_exports.domain_assembly_open, 0,
                                           (uint64_t)(uintptr_t)"Assembly-CSharp.dll");
        void *image = assembly != NULL
                          ? (void *)win_call1(g_exports.assembly_get_image,
                                              (uint64_t)(uintptr_t)assembly)
                          : NULL;
        void *klass = image != NULL
                          ? (void *)win_call3(g_exports.class_from_name,
                                              (uint64_t)(uintptr_t)image,
                                              (uint64_t)(uintptr_t)"",
                                              (uint64_t)(uintptr_t)"LocalPCPlayer")
                          : NULL;
        if (klass != NULL) {
            install_update_hook(klass);
        } else {
            bridge_log("unityhook: LocalPCPlayer class not found");
        }
        if (klass != NULL) {
            void *emf = (void *)win_call3(g_exports.class_from_name,
                                          (uint64_t)(uintptr_t)image,
                                          (uint64_t)(uintptr_t)"",
                                          (uint64_t)(uintptr_t)"EMF");
            if (emf != NULL) {
                void *original = swap_method_pointer(emf, "Update", (void *)&emf_update_detour,
                                                     &g_original_emf_update);
                if (original != NULL) {
                    bridge_log("unityhook: EMF.Update hooked (original %p)", original);
                } else {
                    bridge_log("unityhook: EMF.Update hook failed");
                }
            } else {
                bridge_log("unityhook: EMF class not found");
            }
        }
    }
    // Bone evidence: remember the DNAEvidence instance when the game spawns it.
    {
        void *assembly = (void *)win_call2(g_exports.domain_assembly_open, 0,
                                           (uint64_t)(uintptr_t)"Assembly-CSharp.dll");
        void *image = assembly != NULL
                          ? (void *)win_call1(g_exports.assembly_get_image,
                                              (uint64_t)(uintptr_t)assembly)
                          : NULL;
        if (image != NULL) {
            void *dna = (void *)win_call3(g_exports.class_from_name, (uint64_t)(uintptr_t)image,
                                          (uint64_t)(uintptr_t)"",
                                          (uint64_t)(uintptr_t)"DNAEvidence");
            if (dna != NULL) {
                void *original = swap_method_pointer_argc(dna, "Spawn", 1,
                                                          (void *)&dna_spawn_detour,
                                                          &g_original_dna_spawn);
                bridge_log("unityhook: DNAEvidence.Spawn %s", original != NULL ? "hooked"
                                                                              : "hook failed");
            } else {
                bridge_log("unityhook: DNAEvidence class not found");
            }
        }
    }
    g_resolved = 1;
    return 1;
}

static pthread_mutex_t g_resolve_mutex = PTHREAD_MUTEX_INITIALIZER;

// Serialised: resolve_il2cpp must run exactly once. A detour fired while the hooks
// are being installed used to enter it again, swap the pointers twice and call
// itself forever (the hang).
int resolve_il2cpp(void) {
    if (g_resolved) {
        return 1;
    }
    // Never block the game's Update thread behind a resolution running on the
    // presenting thread: a try-lock means this tick is simply skipped.
    if (pthread_mutex_trylock(&g_resolve_mutex) != 0) {
        return g_resolved;
    }
    if (g_resolved) {
        pthread_mutex_unlock(&g_resolve_mutex);
        return 1;
    }
    const int result = resolve_il2cpp_locked();
    pthread_mutex_unlock(&g_resolve_mutex);
    return result;
}

// Managed class name of an object, e.g. "GhostAI". Used to be sure a cached
// pointer still refers to the type the code assumes.
int class_name_contains(uint64_t object, const char *needle) {
    if (object == 0) {
        return 0;
    }
    const uint64_t klass = read_pointer((uintptr_t)object);
    if (klass == 0) {
        return 0;
    }
    const uint64_t name = read_pointer((uintptr_t)klass + 0x10);
    if (name == 0) {
        return 0;
    }
    char buffer[64] = {0};
    if (!read_mem((uintptr_t)name, buffer, sizeof(buffer) - 1)) {
        return 0;
    }
    return strstr(buffer, needle) != NULL;
}

// Managed class name of an object, for diagnostics ("GameObject", "Transform"...).
void read_il2cpp_string(uint64_t string, char *out, size_t size) {
    out[0] = '\0';
    if (string == 0 || size < 2) {
        return;
    }
    int32_t length = 0;
    if (!read_mem((uintptr_t)string + 0x10, &length, sizeof(length))) {
        return;
    }
    if (length <= 0 || length > 200) {
        return;
    }
    const size_t bytes = (size_t)length * 2;
    char buffer[512];
    if (bytes >= sizeof(buffer)) {
        return;
    }
    if (!read_mem((uintptr_t)string + 0x14, buffer, bytes)) {
        return;
    }
    size_t index = 0;
    for (int32_t i = 0; i < length && index + 1 < size; ++i) {
        const unsigned char c = (unsigned char)buffer[i * 2];
        out[index++] = (c >= 0x20 && c <= 0x7e) ? (char)c : '?';
    }
    out[index] = '\0';
}

// A managed component is only usable while its native object exists: after a
// contract ends the ghost objects stay in memory as destroyed shells, and a
// native call on one of those kills the game.
int object_alive(uint64_t object) {
    if (object == 0 || !in_region_refresh((uintptr_t)object, 0, 0)) {
        return 0;
    }
    const uint64_t klass = read_pointer((uintptr_t)object);
    if (klass == 0 || !in_region_refresh((uintptr_t)klass, 0, 0)) {
        return 0;
    }
    return read_pointer((uintptr_t)object + 0x10) != 0;
}

// Native side of a managed component: usable only while the pointer is mapped.
int native_alive(uint64_t native) {
    return native != 0 && in_region_refresh((uintptr_t)native, 0, 0) &&
           readable((uintptr_t)native, 8);
}
