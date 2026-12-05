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
#include "phasmohook/state.h"
#include "render_internal.h"
#include "skeleton.h"

// --- background state reader ------------------------------------------------

// Standard cooldown after a hunt ends; the game rolls the next hunt by sanity
// chance once this has elapsed.
#define HUNT_COOLDOWN_SECONDS 25.0

static void *state_thread(void *argument) {
    (void)argument;
    gamestate_init();
    int retry_in = 0;
    int dumps = 0;
    int test_notice = getenv("PHASMO_NOTICE_TEST") != NULL ? 1 : 0;
    for (;;) {
        crash_set_phase("state");
        GameState state;
        gamestate_poll(&state);
        bridge_set_bone_object(state.bone_object);
        bridge_set_cursed(state.cursed, state.cursed_count);
        bridge_cursed_flags(state.cursed_flags, state.cursed_count);
        bridge_set_fuse_object(state.fuse_object);
        bridge_set_players(state.players, state.player_count);
        pthread_mutex_lock(&g_hud_mutex);
        for (int i = 0; i < 4; ++i) {
            snprintf(g_player_names[i], sizeof(g_player_names[i]), "%s",
                     i < state.player_count ? state.player_names[i] : "");
        }
        pthread_mutex_unlock(&g_hud_mutex);
        if (dumps < 2 && state.have_player) {
            gamestate_dump_player();
            ++dumps;
        }
        if (test_notice && state.have_player) {
            snprintf(g_notice_text, sizeof(g_notice_text), "%s", "HUNT STARTED");
            g_notice_r = 255;
            g_notice_g = 90;
            g_notice_b = 90;
            g_notice_until = now_seconds() + 10.0;
        }
        if (!state.ready && retry_in-- <= 0) {
            // The level controller only exists inside a contract; keep looking
            // until it shows up, but do not scan every second.
            gamestate_tick();
            retry_in = 5;
        }
        pthread_mutex_lock(&g_hud_mutex);
        snprintf(g_state_room, sizeof(g_state_room), "%s",
                 state.have_player ? state.player_room : "-");
        snprintf(g_state_ghost, sizeof(g_state_ghost), "%s",
                 state.have_ghost ? state.ghost : "-");
        snprintf(g_state_ghost_room, sizeof(g_state_ghost_room), "%s",
                 state.have_ghost ? state.ghost_room : "-");
        snprintf(g_state_ghost_current, sizeof(g_state_ghost_current), "%s",
                 state.have_ghost ? state.ghost_current_room : "-");
        g_state_sanity = state.sanity;
        g_state_have_sanity = state.have_sanity;
        g_state_stamina = state.stamina;
        g_state_have_stamina = state.have_stamina;
        g_state_ghost_speed = state.ghost_speed;
        g_state_have_speed = state.have_ghost_speed;
        static int previous_hunting = 0;
        static int previous_phase = -1;
        static double last_hunt_end = 0.0;
        if (state.phase != previous_phase) {
            previous_phase = state.phase;
            if (state.phase != PHASE_CONTRACT && state.phase != PHASE_DEAD) {
                previous_hunting = 0;
                last_hunt_end = 0.0;
            }
        }
        if (state.hunting != previous_hunting) {
            previous_hunting = state.hunting;
            if (!state.hunting) {
                last_hunt_end = now_seconds();
            }
            snprintf(g_notice_text, sizeof(g_notice_text), "%s",
                     state.hunting ? "HUNT STARTED" : "HUNT ENDED");
            g_notice_r = state.hunting ? 255 : 127;
            g_notice_g = state.hunting ? 90 : 240;
            g_notice_b = state.hunting ? 90 : 224;
            g_notice_until = now_seconds() + 2.5;
            log_line("notice: %s", state.hunting ? "HUNT STARTED" : "HUNT ENDED");
        }
        // Countdown to when a hunt can start again: the setup clock while the
        // level is still warming up, then the standard 25 s post-hunt cooldown.
        float hunt_eta = 0.0f;
        int hunt_eta_known = 0;
        if (state.phase == PHASE_CONTRACT || state.phase == PHASE_DEAD) {
            hunt_eta_known = 1;
            if (state.hunting) {
                hunt_eta = -1.0f;  // a hunt is running
            } else if (state.in_setup && state.setup_remaining > 0.0f) {
                hunt_eta = state.setup_remaining;
            } else if (last_hunt_end > 0.0) {
                const double remaining =
                    HUNT_COOLDOWN_SECONDS - (now_seconds() - last_hunt_end);
                hunt_eta = remaining > 0.0 ? (float)remaining : 0.0f;
            }
        }
        static int setup_logged = 0;
        if (state.in_setup && !setup_logged) {
            setup_logged = 1;
            log_line("setup: %.0f s remaining", (double)state.setup_remaining);
        } else if (!state.in_setup) {
            setup_logged = 0;
        }
        g_state_temperature = state.temperature;
        g_state_have_temperature = state.have_temperature;
        g_state_hunt_eta = hunt_eta;
        g_state_hunt_eta_known = hunt_eta_known;
        g_state_hunting = state.hunting;
        g_state_phase = state.phase;
        if (state.have_interaction) {
            g_state_interaction[0] = state.interaction[0];
            g_state_interaction[1] = state.interaction[1];
            g_state_interaction[2] = state.interaction[2];
            g_state_have_interaction = 1;
        }
        pthread_mutex_unlock(&g_hud_mutex);
        pthread_mutex_lock(&g_hud_mutex);
        g_bridge_target = state.ghost_object != 0 ? state.ghost_object : state.player_object;
        g_bridge_ghost = state.ghost_object;
        g_player_camera = state.camera;
        g_player_object = state.player_object;
        pthread_mutex_unlock(&g_hud_mutex);
        sleep(1);
    }
    return NULL;
}

void start_state_thread(void) {
    static int started = 0;
    if (started) {
        return;
    }
    started = 1;

    pthread_t thread;
    if (pthread_create(&thread, NULL, state_thread, NULL) == 0) {
        pthread_detach(thread);
    }
}

