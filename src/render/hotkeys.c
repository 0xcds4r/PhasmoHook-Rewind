#include <stdint.h>

#include "phasmohook/bridge.h"
#include "phasmohook/evdev.h"
#include "phasmohook/state.h"
#include "render_internal.h"

static int g_hotkey_ready = 0;

void hotkeys_poll(void) {
    if (!g_hotkey_ready) {
        g_hotkey_ready = evdevinput_init();
        if (g_hotkey_ready) {
            evdevinput_watch(64);  // KEY_F6
            evdevinput_watch(65);  // KEY_F7
            evdevinput_watch(67);  // KEY_F9
            evdevinput_watch(66);  // KEY_F8
            evdevinput_watch(87);   // KEY_F11
            evdevinput_watch(103);  // KEY_UP
            evdevinput_watch(108);  // KEY_DOWN
            evdevinput_watch(28);   // KEY_ENTER
            evdevinput_watch(1);    // KEY_ESC
            evdevinput_watch(105);  // KEY_LEFT
            evdevinput_watch(106);  // KEY_RIGHT

        }
    }
    if (!g_hotkey_ready) {
        return;
    }
    if (evdevinput_take(64)) {
        g_panel_visible = !g_panel_visible;
        g_settings_dirty = 1;
    }
    if (evdevinput_take(65)) {
        g_esp = !g_esp;
        g_settings_dirty = 1;
    }
    if (evdevinput_take(67)) {
        g_sprint = !g_sprint;
        g_settings_dirty = 1;
    }
    if (evdevinput_take(66)) {
        g_emf_visible = !g_emf_visible;
        g_settings_dirty = 1;
    }
    if (evdevinput_take(87)) {
        g_menu_open = !g_menu_open;
    }
    if (g_menu_open) {
        if (evdevinput_take(103)) {
            g_menu_selected = (g_menu_selected + MENU_ITEMS - 1) % MENU_ITEMS;
        }
        if (evdevinput_take(108)) {
            g_menu_selected = (g_menu_selected + 1) % MENU_ITEMS;
        }
        if (kMenuKinds[g_menu_selected] == MENU_KIND_VALUE) {
            if (evdevinput_take(105)) {
                g_settings_dirty = 1;
                g_speed_value -= 0.1f;
                if (g_speed_value < 0.5f) {
                    g_speed_value = 0.5f;
                }
            }
            if (evdevinput_take(106)) {
                g_settings_dirty = 1;
                g_speed_value += 0.1f;
                if (g_speed_value > 5.0f) {
                    g_speed_value = 5.0f;
                }
            }
        } else {
            // Keep the arrows from queuing adjustments for the value row.
            evdevinput_take(105);
            evdevinput_take(106);
        }
        if (evdevinput_take(28)) {
            if (kMenuTargets[g_menu_selected] != NULL) {
                *kMenuTargets[g_menu_selected] = !*kMenuTargets[g_menu_selected];
            }
            g_settings_dirty = 1;
        }
        if (evdevinput_take(1)) {
            g_menu_open = 0;
        }
        // Keep the selected row inside the visible window.
        if (g_menu_selected < g_menu_scroll) {
            g_menu_scroll = g_menu_selected;
        }
        if (g_menu_selected >= g_menu_scroll + MENU_VISIBLE) {
            g_menu_scroll = g_menu_selected - MENU_VISIBLE + 1;
        }
        if (g_menu_scroll > MENU_ITEMS - MENU_VISIBLE) {
            g_menu_scroll = MENU_ITEMS - MENU_VISIBLE;
        }
        if (g_menu_scroll < 0) {
            g_menu_scroll = 0;
        }
    }
    if (g_sprint) {
        gamestate_keep_stamina(g_player_object);
    }
    if (g_speed_enabled || g_escape_boost) {
        float target_speed = g_speed_enabled ? g_speed_value : 1.6f;
        if (g_escape_boost && g_state_hunting) {
            float ghost_speed = 0.0f;
            const float distance = bridge_ghost_distance();
            // Only when the ghost is actually closing in and moving.
            if (distance > 0.0f && distance < 4.5f && bridge_ghost_speed(&ghost_speed) &&
                ghost_speed > 0.1f) {
                const float needed = ghost_speed + 0.8f;
                if (needed > target_speed) {
                    target_speed = needed;
                }
                if (target_speed > 4.0f) {
                    target_speed = 4.0f;  // walking; sprinting adds another 1.4
                }
            }
        }
        gamestate_keep_speed(target_speed);
    }
    bridge_set_bone_highlight(g_bone_highlight);
    bridge_set_cursed_highlight(g_cursed_highlight);
    bridge_set_fuse_enabled(g_fuse_highlight);
}
