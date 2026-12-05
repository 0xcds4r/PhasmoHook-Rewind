// Shared basics for the PhasmoHook-Rewind Vulkan layer.
//
// The layer is plain C11 split into small components: platform utilities,
// game-memory readers, il2cpp hooks and the overlay renderer. Nothing here
// depends on the game's headers, so the whole tree builds with a stock cc.
#pragma once

#include <stddef.h>
#include <stdint.h>

#if defined(_WIN32)
#define PHA_MS_ABI __attribute__((ms_abi))
#else
#define PHA_MS_ABI __attribute__((ms_abi))
#endif

#define PHA_ARRAY_COUNT(array) (sizeof(array) / sizeof((array)[0]))

// Buffer sizes shared by several components.
#define PHA_ROOM_NAME_MAX 64
#define PHA_GHOST_NAME_MAX 128
#define PHA_PLAYER_NAME_MAX 64
#define PHA_MAX_PLAYERS 4
#define PHA_MAX_CURSED 7
