// Shared state and helpers between the render modules.
//
// Everything here is written by one module and read by another: the live game
// snapshot comes from the layer's state thread, the toggles come from settings
// and hotkeys, and the menu tables are shared by the menu and the hotkey code.
#pragma once

#include <pthread.h>
#include <stdint.h>

#include "canvas.h"

// Monotonic seconds, provided by the game/process component.
double now_seconds(void);

#define MENU_ITEMS 13
#define MENU_VISIBLE 7
#define MENU_KIND_TOGGLE 0
#define MENU_KIND_VALUE 1
#define MENU_KIND_ACTION 2

// Lock around every g_state_* / g_player_names snapshot below.
extern pthread_mutex_t g_hud_mutex;

// Filled by the background state thread (src/layer/overlay.c).
extern unsigned long long g_bridge_target;
extern unsigned long long g_bridge_ghost;
extern unsigned long long g_player_camera;
extern unsigned long long g_player_object;
extern char g_state_room[64];
extern char g_state_ghost[128];
extern char g_state_ghost_room[64];
extern char g_state_ghost_current[64];
extern float g_state_sanity;
extern int g_state_have_sanity;
extern float g_state_stamina;
extern int g_state_have_stamina;
extern float g_state_temperature;
extern int g_state_have_temperature;
extern float g_state_hunt_eta;
extern int g_state_hunt_eta_known;
extern float g_state_ghost_speed;
extern int g_state_have_speed;
extern int g_state_hunting;
extern int g_state_phase;
extern float g_state_interaction[3];
extern int g_state_have_interaction;
extern char g_player_names[4][64];

// Settings module: toggle state and the debounced save flag.
extern int g_panel_visible;
extern volatile int g_esp;
extern volatile int g_emf_visible;
extern volatile int g_sprint;
extern volatile int g_marker_visible;
extern volatile int g_banner_visible;
extern volatile int g_skeleton_glow;
extern volatile int g_bone_highlight;
extern volatile int g_cursed_highlight;
extern volatile int g_fuse_highlight;
extern volatile int g_players_esp;
extern volatile int g_escape_boost;
extern volatile int g_speed_enabled;
extern float g_speed_value;
extern int g_settings_dirty;

// Menu module: open state, selection and the item tables the hotkeys act on.
extern volatile int g_menu_open;
extern int g_menu_selected;
extern int g_menu_scroll;
extern const int kMenuKinds[MENU_ITEMS];
extern volatile int *kMenuTargets[MENU_ITEMS];

// HUD module: transient hunt/boot notice.
extern char g_notice_text[64];
extern double g_notice_until;
extern uint8_t g_notice_r;
extern uint8_t g_notice_g;
extern uint8_t g_notice_b;
