#define _POSIX_C_SOURCE 200809L
// Player actions: sprint stamina and walk-speed writes, plus a debug dump.
#include "phasmohook/state_internal.h"
#include "phasmohook/log.h"

void gamestate_dump_player(void) {
    if (g_network_static == 0) {
        return;
    }
    const uintptr_t network = gm_read_u64(g_network_static);
    if (network == 0) {
        return;
    }
    const uintptr_t player = gm_read_u64(network + NETWORK_LOCAL_PLAYER);
    if (player == 0) {
        return;
    }
    FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
    if (file == NULL) {
        return;
    }
    fprintf(file, "graph: Player %p klass %s\n", (void *)player,
            class_name_of(player) ? class_name_of(player) : "?");
    static const int offsets[] = {0x18, 0x20, 0x28, 0x30, 0x38, 0x40, 0x48,
                                  0x50, 0x58, 0x60, 0x68, 0x70, 0x78, 0x80};
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
        const uintptr_t value = gm_read_u64(player + offsets[i]);
        const char *name = value ? class_name_of(value) : NULL;
        fprintf(file, "graph:   +0x%02x -> %p %s\n", offsets[i], (void *)value,
                name ? name : "");
    }
    fclose(file);
}

void gamestate_keep_stamina(unsigned long long player) {
    (void)player;
    // PlayerStamina lives on LocalPlayer, not on Player (Player+0x98 is the
    // FootstepController).
    if (g_local_player == 0 || gm_read_u64(g_local_player) == 0 ||
        gm_read_u64(g_local_player + 0x10) == 0) {
        return;  // LocalPlayer is gone (left the contract)
    }
    const uintptr_t stamina = gm_read_u64(g_local_player + 0x98);
    if (stamina == 0 || gm_read_u64(stamina) == 0 || gm_read_u64(stamina + 0x10) == 0) {
        return;  // destroyed PCStamina shell
    }
    // Never write into an unexpected object: a stale/wrong pointer here is a
    // memory corruption, and that is what took the game down.
    const char *name = class_name_of(stamina);
    if (name == NULL || strstr(name, "Stamina") == NULL) {
        static int logged = 0;
        if (!logged) {
            logged = 1;
            FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
            if (file != NULL) {
                fprintf(file, "stamina: unexpected class %s at %p\n", name ? name : "?",
                        (void *)stamina);
                fclose(file);
            }
        }
        return;
    }
    // PCStamina: +0x40 is the current stamina (drains 3.00 -> 0, recharges),
    // +0x3c is a timer and +0x44 stays around 2.00.
    float timer = 0.0f;
    float current = 0.0f;
    if (!gm_read_mem(stamina + 0x3c, &timer, sizeof(timer)) ||
        !gm_read_mem(stamina + 0x40, &current, sizeof(current))) {
        return;
    }
    const float maximum = 3.0f;
    static double last_log = 0.0;
    struct timespec now_ts;
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    const double now = (double)now_ts.tv_sec + now_ts.tv_nsec / 1e9;
    if (now - last_log > 1.0) {
        last_log = now;
        float extra[2] = {0.0f, 0.0f};
        gm_read_mem(stamina + 0x44, &extra[0], sizeof(float));
        gm_read_mem(stamina + 0x48, &extra[1], sizeof(float));
        unsigned char flags[10] = {0};
        gm_read_mem(stamina + 0x30, flags, sizeof(flags));
        FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
        if (file != NULL) {
            fprintf(file,
                    "stamina: timer %.2f current %.2f 44 %.2f 48 %.2f flags %u%u%u%u%u%u%u%u%u%u\n",
                    timer, current, extra[0], extra[1], flags[0], flags[1], flags[2],
                    flags[3], flags[4], flags[5], flags[6], flags[7], flags[8], flags[9]);
            fclose(file);
        }
    }
    static double last_write = 0.0;
    if (current >= 0.0f && current < maximum && now - last_write > 0.1) {
        last_write = now;
        const int fd = open("/proc/self/mem", O_RDWR);
        if (fd >= 0) {
            pwrite(fd, &maximum, sizeof(maximum), (off_t)(stamina + 0x40));
            close(fd);
        }
    }
}

// Writes FirstPersonController.currentSpeed every frame: the game recomputes it
// in its own update, so it has to be pushed continuously while enabled.
void gamestate_keep_speed(float speed) {
    if (g_local_player == 0 || gm_read_u64(g_local_player) == 0 ||
        gm_read_u64(g_local_player + 0x10) == 0) {
        return;
    }
    const uintptr_t controller = gm_read_u64(g_local_player + LOCAL_PLAYER_FIRST_PERSON);
    if (controller == 0 || gm_read_u64(controller) == 0 || gm_read_u64(controller + 0x10) == 0) {
        return;
    }
    const char *name = class_name_of(controller);
    if (name == NULL || strstr(name, "FirstPersonController") == NULL) {
        return;
    }
    unsigned char sprinting = 0;
    if (!gm_read_mem(controller + 0x22, &sprinting, 1)) {
        return;
    }
    // Same formula as the public reference: the sprint bonus is added on top.
    const float target = sprinting != 0 ? (1.40f + speed) : speed;
    static double last_write = 0.0;
    struct timespec now_ts;
    clock_gettime(CLOCK_MONOTONIC, &now_ts);
    const double now = (double)now_ts.tv_sec + now_ts.tv_nsec / 1e9;
    if (now - last_write < 0.02) {
        return;
    }
    last_write = now;
    const int fd = open("/proc/self/mem", O_RDWR);
    if (fd >= 0) {
        pwrite(fd, &target, sizeof(target), (off_t)(controller + 0x94));
        close(fd);
    }
}

