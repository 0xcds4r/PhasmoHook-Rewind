#define _POSIX_C_SOURCE 200809L
// Game-state polling: phases, rooms, ghost, players, props. Read-only.
#include "phasmohook/state_internal.h"
#include "phasmohook/log.h"

uintptr_t g_network_static = 0;
uintptr_t g_level_static = 0;
uintptr_t g_evidence_static = 0;
uintptr_t g_cursed_static = 0;
int g_initialised = 0;
uintptr_t g_local_player = 0;
const char *kGhostNames[] = {
    "Spirit", "Wraith", "Phantom", "Poltergeist", "Banshee", "Jinn", "Mare", "Revenant",
    "Shade", "Demon", "Yurei", "Oni", "Yokai", "Hantu", "Goryo", "Myling", "Onryo",
    "The Twins", "Raiju", "Obake", "Mimic", "Moroi", "Deogen", "Thaye", "None",
    "Gallu", "Dayan", "Obambo", "Kormos", "Aswang", "Deildegast",
};

void gamestate_init(void) {
    if (g_initialised) {
        return;
    }
    gm_mem = open("/proc/self/mem", O_RDONLY);
    if (gm_mem < 0) {
        return;
    }
    gm_scan_buffer = (uint8_t *)malloc(SCAN_CHUNK);
    if (gm_scan_buffer == NULL) {
        return;
    }
    gm_load_maps();
    for (int attempt = 0; attempt < 3 && g_network_static == 0; ++attempt) {
        g_network_static = resolve_class_static("Network");
        if (g_network_static == 0) {
            sleep(1);
        }
    }
    for (int attempt = 0; attempt < 3 && g_level_static == 0; ++attempt) {
        g_level_static = resolve_class_static("LevelController");
        if (g_level_static == 0) {
            sleep(1);
        }
    }
    g_initialised = 1;
}

// Dumps the player's object graph with the class name of every field target:
// pure memory reads, so it is safe inside the running game. The classifier is

void gamestate_tick(void) {
    if (!g_initialised) {
        return;
    }
    if (g_network_static == 0) {
        g_network_static = resolve_class_static("Network");
    }
    if (g_level_static == 0) {
        g_level_static = resolve_class_static("LevelController");
    }
    if (g_evidence_static == 0) {
        g_evidence_static = resolve_class_static("EvidenceController");
    }
    if (g_cursed_static == 0) {
        g_cursed_static = resolve_class_static("CursedItemsController");
    }
}


void gamestate_poll(GameState *state) {
    memset(state, 0, sizeof(*state));
    if (!g_initialised) {
        return;
    }
    snprintf(state->player_room, sizeof(state->player_room), "-");
    snprintf(state->ghost, sizeof(state->ghost), "-");
    snprintf(state->ghost_room, sizeof(state->ghost_room), "-");
    snprintf(state->ghost_current_room, sizeof(state->ghost_current_room), "-");

    state->phase = PHASE_UNKNOWN;
    uintptr_t player = 0;
    uintptr_t network = 0;
    if (g_network_static != 0) {
        network = gm_read_u64(g_network_static);
        // A destroyed Network leaves a stale static; its fields would be garbage.
        if (network != 0 && (gm_read_u64(network) == 0 || gm_read_u64(network + 0x10) == 0)) {
            network = 0;
        }
        if (network != 0) {
            player = gm_read_u64(network + NETWORK_LOCAL_PLAYER);
            if (player != 0 && (gm_read_u64(player) == 0 || gm_read_u64(player + 0x10) == 0)) {
                player = 0;
            }
            state->phase = PHASE_LOBBY;
        }
    }
    if (network == 0) {
        state->phase = PHASE_MENU;
    }
    state->player_object = (unsigned long long)player;
    const uintptr_t local_player =
        g_network_static != 0 ? gm_read_u64(gm_read_u64(g_network_static) + NETWORK_LOCAL_PLAYER_CONTROLLER)
                              : 0;
    g_local_player = local_player;
    if (local_player != 0) {
        state->camera = (unsigned long long)gm_read_u64(local_player + LOCAL_PLAYER_CAMERA);
        // Diagnostic: LocalPlayer object graph with class names.
        {
            static uintptr_t logged_local = 0;
            if (local_player != logged_local) {
                logged_local = local_player;
                FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
                if (file != NULL) {
                    fprintf(file, "local: %p\n", (void *)local_player);
                    for (unsigned off = 0x18; off <= 0x80; off += 8) {
                        const uintptr_t value = gm_read_u64(local_player + off);
                        const char *name = value != 0 ? class_name_of(value) : NULL;
                        fprintf(file, "local:   +0x%02x -> %p %s\n", off, (void *)value,
                                name != NULL ? name : "");
                    }
                    fclose(file);
                }
            }
        }
        const uintptr_t journal = gm_read_u64(local_player + 0x28);
        if (journal != 0) {
            state->journal_open = gm_read_u8(journal + 0xb0) != 0;
        }
    }
    // Remote players: Network.playersData is a List<PlayerSpot>, each with the
    // Player object at +0x38.
    if (network != 0) {
        const uintptr_t list = gm_read_u64(network + NETWORK_PLAYERS);
        if (list != 0 && gm_read_u64(list) != 0) {
            const uintptr_t items = gm_read_u64(list + LIST_ITEMS);
            const uint32_t size = gm_read_u32(list + LIST_SIZE);
            if (items != 0 && size < 64) {
                for (uint32_t i = 0; i < size && state->player_count < 4; ++i) {
                    const uintptr_t spot = gm_read_u64(items + ARRAY_DATA + (uintptr_t)i * 8);
                    if (spot == 0 || gm_read_u64(spot) == 0) {
                        continue;
                    }
                    const uintptr_t other = gm_read_u64(spot + PLAYER_SPOT_PLAYER);
                    if (other == 0 || other == player || gm_read_u64(other) == 0 ||
                        gm_read_u64(other + 0x10) == 0) {
                        continue;
                    }
                    char nickname[64];
                    nickname[0] = '\0';
                    read_string(gm_read_u64(spot + PLAYER_SPOT_NAME), nickname, sizeof(nickname));
                    if (nickname[0] == '\0') {
                        snprintf(nickname, sizeof(nickname), "player %u", (unsigned)(i + 1));
                    }
                    snprintf(state->player_names[state->player_count],
                             sizeof(state->player_names[0]), "%s", nickname);
                    state->players[state->player_count++] = (unsigned long long)other;
                }
            }
        }
    }

    if (player != 0) {
        const uintptr_t player_room = gm_read_u64(player + PLAYER_CURRENT_ROOM);
        room_name(player_room, state->player_room, sizeof(state->player_room));
        state->have_player = 1;
        // LevelRoom.temperature is Celsius; the thermometer smooths the same
        // field before drawing it.
        if (player_room != 0) {
            float temperature = 0.0f;
            if (gm_read_mem(player_room + ROOM_TEMPERATURE, &temperature, sizeof(temperature)) &&
                temperature > -100.0f && temperature < 200.0f) {
                state->temperature = temperature;
                state->have_temperature = 1;
            }
        }
        // Player -> PlayerStats -> SetupPhaseController: exact memory path, no
        // managed call. The setup timer is the countdown to the first possible
        // hunt (and the truck clock).
        const uintptr_t stats = gm_read_u64(player + PLAYER_STATS);
        if (stats != 0 && gm_read_u64(stats) != 0 && gm_read_u64(stats + 0x10) != 0) {
            const uintptr_t setup = gm_read_u64(stats + PLAYER_STATS_SETUP_PHASE);
            if (setup != 0 && gm_read_u64(setup) != 0 && gm_read_u64(setup + 0x10) != 0) {
                state->in_setup = gm_read_u8(setup + SETUP_PHASE_ACTIVE) != 0;
                float remaining = 0.0f;
                if (gm_read_mem(setup + SETUP_PHASE_TIMER, &remaining, sizeof(remaining)) &&
                    remaining > -1.0f && remaining < 86400.0f) {
                    state->setup_remaining = remaining > 0.0f ? remaining : 0.0f;
                }
            }
        }
        // PlayerSanity.insanity at +0x30: 0 is sane, 100 is insane.
        const uintptr_t sanity = gm_read_u64(player + 0x88);
        if (sanity != 0 && gm_read_u64(sanity) != 0 && gm_read_u64(sanity + 0x10) != 0) {
            float insanity = 0.0f;
            if (gm_read_mem(sanity + 0x30, &insanity, sizeof(insanity)) && insanity >= -1.0f &&
                insanity <= 200.0f) {
                float sane = 100.0f - insanity;
                if (sane < 0.0f) {
                    sane = 0.0f;
                }
                if (sane > 100.0f) {
                    sane = 100.0f;
                }
                state->sanity = sane;
                state->have_sanity = 1;
            }
        }
    }
    if (g_local_player != 0) {
        const uintptr_t stamina = gm_read_u64(g_local_player + 0x98);
        if (stamina != 0 && gm_read_u64(stamina) != 0 && gm_read_u64(stamina + 0x10) != 0) {
            float current = 0.0f;
            if (gm_read_mem(stamina + 0x40, &current, sizeof(current)) && current >= 0.0f &&
                current <= 10.0f) {
                state->stamina = current;
                state->have_stamina = 1;
            }
        }
    }

    if (player != 0 && gm_read_u8(player + 0x28) != 0) {
        state->phase = PHASE_DEAD;
    }
    if (g_level_static == 0) {
        return;
    }
    uintptr_t level = gm_read_u64(g_level_static);
    if (level != 0 && (gm_read_u64(level) == 0 || gm_read_u64(level + 0x10) == 0)) {
        level = 0;
    }
    if (level == 0) {
        return;
    }
    if (state->phase != PHASE_DEAD) {
        state->phase = PHASE_LOADING;
    }
    const uintptr_t ghost_room_object = gm_read_u64(level + LEVEL_CURRENT_GHOST_ROOM);
    room_name(ghost_room_object, state->ghost_current_room, sizeof(state->ghost_current_room));
    const uintptr_t ghost_ai = gm_read_u64(level + LEVEL_CURRENT_GHOST);
    if (ghost_ai == 0 || gm_read_u64(ghost_ai + 0x10) == 0) {
        // Destroyed shell from the previous contract, or not spawned yet.
        return;
    }
    state->hunting = gm_read_u8(ghost_ai + GHOST_AI_HUNTING) != 0;
    {
        float speed = 0.0f;
        if (gm_read_mem(ghost_ai + 0xc8, &speed, sizeof(speed)) && speed > 0.0f && speed < 50.0f) {
            state->ghost_speed = speed;
            state->have_ghost_speed = 1;
        }
    }
    // GhostAI.lastInteractionPoint is an inline Vector3 at +0x124.
    if (gm_read_mem(ghost_ai + 0x124, state->interaction, sizeof(state->interaction))) {
        state->have_interaction = 1;
    }
    const uintptr_t info = gm_read_u64(ghost_ai + GHOST_AI_INFO);
    if (info == 0) {
        return;
    }
    // The panel's "Fav room" is GhostInfo.favouriteRoom, not the room the ghost
    // currently wanders through (LevelController.currentGhostRoom at level+0x38).
    room_name(gm_read_u64(info + GHOST_INFO_FAVOURITE_ROOM), state->ghost_room,
              sizeof(state->ghost_room));
    const uintptr_t identity = info + GHOST_IDENTITY;
    const uint32_t primary = gm_read_u32(identity);
    const uint32_t secondary = gm_read_u32(identity + 4);
    char name[64];
    read_string(gm_read_u64(identity + GHOST_NAME), name, sizeof(name));

    const char *type = primary < sizeof(kGhostNames) / sizeof(kGhostNames[0])
                           ? kGhostNames[primary]
                           : "?";
    if (secondary != primary && secondary < sizeof(kGhostNames) / sizeof(kGhostNames[0])) {
        snprintf(state->ghost, sizeof(state->ghost), "%s/%s", type, kGhostNames[secondary]);
    } else if (name[0] != '\0') {
        snprintf(state->ghost, sizeof(state->ghost), "%s (%s)", type, name);
    } else {
        snprintf(state->ghost, sizeof(state->ghost), "%s", type);
    }
    state->have_ghost = 1;
    state->ghost_object = (unsigned long long)ghost_ai;
    if (state->phase != PHASE_DEAD) {
        state->phase = PHASE_CONTRACT;
    }
    state->ready = 1;

    // EvidenceController.instance -> bone (DNAEvidence* at +0x38). Kept in the
    // state so the bridge can resolve its world position on the main thread.
    if (g_evidence_static != 0) {
        const uintptr_t evidence = gm_read_u64(g_evidence_static);
        if (evidence != 0 && gm_read_u64(evidence) != 0 && gm_read_u64(evidence + 0x10) != 0) {

        }
        if (evidence != 0 && gm_read_u64(evidence) != 0 && gm_read_u64(evidence + 0x10) != 0) {
            const uintptr_t bone = gm_read_u64(evidence + 0x38);
            // m_CachedPtr at +0x10 becomes 0 once the object is destroyed; the
            // field itself stays as a stale pointer (or a disabled object) after
            // the pickup, so the Collectable's hasFound flag is checked too.
            if (bone != 0 && gm_read_u64(bone) != 0 && gm_read_u64(bone + 0x10) != 0) {
                const uintptr_t collectable = gm_read_u64(bone + 0x60);
                int collected = 0;
                if (collectable != 0 && gm_read_u64(collectable) != 0 &&
                    gm_read_u64(collectable + 0x10) != 0) {
                    unsigned char found = 0;
                    if (gm_read_mem(collectable + 0x9c, &found, 1)) {
                        collected = found != 0;
                    }
                }
                if (!collected) {
                    state->bone_object = (unsigned long long)bone;
                }
            }
        }
    }

    // Fuse box: LevelController.fuseBox at +0x80.
    const uintptr_t fuse = gm_read_u64(level + LEVEL_FUSE_BOX);
    if (fuse != 0 && gm_read_u64(fuse) != 0 && gm_read_u64(fuse + 0x10) != 0) {
        const char *fuse_name = class_name_of(fuse);
        if (fuse_name == NULL || strstr(fuse_name, "FuseBox") != NULL) {
            state->fuse_object = (unsigned long long)fuse;
        }
    }

    // Cursed possessions: CursedItemsController holds one pointer per item kind.
    // CursedItemsController.instance is the reliable handle; LevelController's
    // private field is often still null in this build.
    uintptr_t cursed_controller = g_cursed_static != 0 ? gm_read_u64(g_cursed_static) : 0;
    if (cursed_controller == 0) {
        cursed_controller = gm_read_u64(level + LEVEL_CURSED_CONTROLLER);
    }
    if (cursed_controller != 0 && gm_read_u64(cursed_controller) != 0 &&
        gm_read_u64(cursed_controller + 0x10) != 0) {
        for (int i = 0; i < CURSED_ITEMS; ++i) {
            const uintptr_t item = gm_read_u64(cursed_controller + 0x20 + (uintptr_t)i * 8);
            if (item == 0 || gm_read_u64(item) == 0 || gm_read_u64(item + 0x10) == 0) {
                continue;
            }
            unsigned char in_use = 0;
            unsigned char broken = 0;
            gm_read_mem(item + 0x3d8, &in_use, 1);
            gm_read_mem(item + 0x3d9, &broken, 1);
            state->cursed_flags[state->cursed_count] =
                (unsigned char)((in_use != 0 ? 1 : 0) | (broken != 0 ? 2 : 0));
            state->cursed[state->cursed_count++] = (unsigned long long)item;
        }
        // Throttled diagnostic: which slots are populated / alive.
        static double last_cursed_log = 0.0;
        struct timespec cursed_ts;
        clock_gettime(CLOCK_MONOTONIC, &cursed_ts);
        const double cursed_now = (double)cursed_ts.tv_sec + cursed_ts.tv_nsec / 1e9;
        if (state->cursed_count == 0 && cursed_now - last_cursed_log > 3.0) {
            last_cursed_log = cursed_now;
            char dump[512];
            int used = snprintf(dump, sizeof(dump), "cursed: controller %p",
                                (void *)cursed_controller);
            for (int i = 0; i < CURSED_ITEMS && used > 0 && used < (int)sizeof(dump) - 32; ++i) {
                const uintptr_t item = gm_read_u64(cursed_controller + 0x20 + (uintptr_t)i * 8);
                used += snprintf(dump + used, sizeof(dump) - (size_t)used, " %d:%p/%d", i,
                                 (void *)item, item != 0 ? (int)(gm_read_u64(item + 0x10) != 0) : 0);
            }
            FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
            if (file != NULL) {
                fprintf(file, "%s\n", dump);
                fclose(file);
            }
        }
    } else {
        static double last_null_log = 0.0;
        struct timespec null_ts;
        clock_gettime(CLOCK_MONOTONIC, &null_ts);
        const double null_now = (double)null_ts.tv_sec + null_ts.tv_nsec / 1e9;
        if (null_now - last_null_log > 3.0) {
            last_null_log = null_now;
            FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
            if (file != NULL) {
                fprintf(file, "cursed: controller null (%p) level %p\n",
                        (void *)cursed_controller, (void *)level);
                fclose(file);
            }
        }
    }
}
