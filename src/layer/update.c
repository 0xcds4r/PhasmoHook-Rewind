#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "layer_internal.h"
#include "phasmohook/bridge.h"
#include "phasmohook/crash.h"
#include "phasmohook/log.h"
#include "phasmohook/render.h"
#include "phasmohook/state.h"
#include "render_internal.h"
#include "skeleton.h"

void overlay_update(uint32_t screen_width, uint32_t screen_height) {
    (void)screen_width;
    (void)screen_height;
    static int started = -1;
    if (started < 0) {
        const char *value = getenv("PHASMO_VK_BRIDGE");
        started = (value == NULL || value[0] != '0') ? 1 : 0;  // on by default
        if (!started) {
            return;
        }
    }
    if (!started) {
        return;
    }
    // Debug: synthesise a stick figure so the bone renderer (halo + core) can be
    // checked without waiting for a contract. Same draw path as real bones.
    static int test_mode = -1;
    if (test_mode < 0) {
        test_mode = getenv("PHASMO_VK_ESP_TEST") != NULL ? 1 : 0;
    }
    if (test_mode) {
        skeleton_debug_stick_figure();
        return;
    }
    pthread_mutex_lock(&g_hud_mutex);
    const unsigned long long ghost = g_bridge_ghost;
    const unsigned long long target = g_bridge_target;
    pthread_mutex_unlock(&g_hud_mutex);

    // Only touch il2cpp once the ghost exists. Doing it for the player as soon
    // as the lobby loads made the game hang on the "Initializing..." screen.
    if (g_player_camera != 0) {
        bridge_set_camera(g_player_camera);
    }
    pthread_mutex_lock(&g_hud_mutex);
    const unsigned long long player_object = g_player_object;
    pthread_mutex_unlock(&g_hud_mutex);
    if (player_object != 0) {
        bridge_set_player(player_object);
    }
    hotkeys_poll();
    // Give the scene a few seconds to settle: resolving il2cpp and calling into
    // it while a level is still streaming is what this build does not survive.
    static double ghost_seen = 0.0;
    if (ghost == 0) {
        ghost_seen = 0.0;
    } else if (ghost_seen == 0.0) {
        ghost_seen = now_seconds();
    }
    const int settled = ghost != 0 && ghost_seen != 0.0 && now_seconds() - ghost_seen > 4.0;
    static double last_players = 0.0;
    static int last_players_phase = -1;
    static double players_phase_since = 0.0;
    const int players_phase_now = g_state_phase;
    if (players_phase_now != last_players_phase) {
        last_players_phase = players_phase_now;
        players_phase_since = now_seconds();
    }
    // The lobby needs a few seconds after load before il2cpp can be touched: doing
    // it during "Initializing..." used to wedge the game.
    const int lobby_ready =
        players_phase_now == 2 && now_seconds() - players_phase_since > 6.0;
    const int players_phase =
        players_phase_now == 4 || players_phase_now == 5 || lobby_ready;
    if (players_phase && g_players_esp && g_panel_visible &&
        now_seconds() - last_players > 0.1) {
        last_players = now_seconds();
        bridge_prepare();
        bridge_request_player_bones();
    }
    // The skeleton is rebuilt at 25 Hz: each bone is a managed call from the
    // presenting thread, and 70 times a second occasionally wedged the game.
    static double last_skeleton = 0.0;
    static double last_poll = 0.0;
    const double skeleton_now = now_seconds();
    if (!settled || !g_panel_visible) {
        // F6 off disables the whole world overlay; the F7/F8/F9 states are kept
        // and nothing needs to be fetched while hidden.
        skeleton_clear();
    } else if (g_esp) {
        if (skeleton_now - last_skeleton > (g_state_hunting ? 0.08 : 0.04)) {
            last_skeleton = skeleton_now;
            bridge_set_target(target);
            // First call resolves the runtime and installs the update hook; the hook
            // then performs the poll and the bone collection on the main thread.
            bridge_prepare();
            bridge_request_bones();
        }
    } else {
        skeleton_clear();
        // F7 off: still poll the ghost every 200 ms so the panel distance lives.
        if (skeleton_now - last_poll > 0.2) {
            last_poll = skeleton_now;
            bridge_set_target(target);
            bridge_prepare();
            bridge_request_poll();
        }
    }
}

