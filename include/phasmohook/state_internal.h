// Internal declarations shared by the state reader's components.
#pragma once

#include "phasmohook/common.h"
#include "phasmohook/math3d.h"
#include "phasmohook/state.h"
#include "phasmohook/utf.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>


#define NETWORK_LOCAL_PLAYER 0x28
#define NETWORK_LOCAL_PLAYER_CONTROLLER 0x30
#define LOCAL_PLAYER_CAMERA 0x30
#define PLAYER_CURRENT_ROOM 0x48
#define PLAYER_STATS 0x90
#define PLAYER_STATS_SETUP_PHASE 0x30
#define SETUP_PHASE_ACTIVE 0x28
#define SETUP_PHASE_TIMER 0x40
#define ROOM_TEMPERATURE 0x88
#define LOCAL_PLAYER_FIRST_PERSON 0x120
#define LEVEL_CURSED_CONTROLLER 0xa0
#define LEVEL_FUSE_BOX 0x80
#define LEVEL_ROOM_SWITCHES 0x20
#define SWITCH_IS_ON 0xd9
#define SWITCH_IGNORE_FOR_MARE 0xf0
#define LEVEL_ROOM_DOORS 0x28
#define DOOR_CLOSED 0x21
#define ARRAY_LENGTH 0x18
#define NETWORK_PLAYERS 0x38
#define PLAYER_SPOT_PLAYER 0x38
#define PLAYER_SPOT_NAME 0x48
#define LIST_ITEMS 0x10
#define LIST_SIZE 0x18
#define ARRAY_DATA 0x20
#define CURSED_ITEMS 7
#define ROOM_NAME 0x80

#define LEVEL_CURRENT_GHOST 0x40
#define LEVEL_CURRENT_GHOST_ROOM 0x38
#define GHOST_AI_INFO 0x38
#define GHOST_INFO_FAVOURITE_ROOM 0x70
#define GHOST_IDENTITY 0x28
#define GHOST_NAME 0x20
#define GHOST_AI_HUNTING 0xF3

#define CLASS_NAME_OFFSET 0x10
#define CLASS_STATIC_FIELDS 0xB8

#define STRING_LENGTH 0x10
#define STRING_CHARS 0x14


#define SCAN_CHUNK (32u * 1024u * 1024u)
#define MAX_REGIONS 4096
#define MAX_NAME_ADDRESSES 64

extern const char *kGhostNames[];
extern int gm_mem;
extern uint8_t *gm_scan_buffer;
extern uintptr_t g_network_static;
extern uintptr_t g_level_static;
extern uintptr_t g_evidence_static;
extern uintptr_t g_cursed_static;
extern int g_initialised;
extern uintptr_t g_local_player;

typedef struct {
    uintptr_t start;
    uintptr_t end;
    int writable;
    int metadata;
} Region;

extern Region gm_regions[MAX_REGIONS];
extern int gm_region_count;

int gm_read_mem(uintptr_t address, void *buffer, size_t size);
uint64_t gm_read_u64(uintptr_t address);
uint32_t gm_read_u32(uintptr_t address);
uint8_t gm_read_u8(uintptr_t address);
void gm_load_maps(void);
int name_addresses(const char *text, uintptr_t *out, int capacity);
int valid_class(uintptr_t klass, uintptr_t *static_fields);
uintptr_t resolve_class_static(const char *name);
void read_string(uintptr_t pointer, char *out, size_t capacity);
void room_name(uintptr_t room_object, char *out, size_t capacity);
const char *class_name_of(uintptr_t object);
