<p align="center">
  <img src="assets/logo.png" alt="PhasmoHook logo" width="280">
</p>

<h1 align="center">PhasmoHook-Rewind</h1>

<p align="center">
  <a href="https://github.com/0xcds4r/PhasmoHook-Rewind/actions/workflows/build.yml">
    <img src="https://github.com/0xcds4r/PhasmoHook-Rewind/actions/workflows/build.yml/badge.svg" alt="build">
  </a>
</p>

A Linux **Vulkan layer** that draws a live game-state overlay into
**Phasmophobia** running under Proton/Wine.

No DLL injection, no mod loader, no patched game files. The layer is loaded by the
Vulkan loader inside the game process, reads the game state from process memory,
runs every managed (il2cpp) call on the game's own update thread, and copies a
pre-rendered frame directly into the swapchain image that is about to be
presented.

```
┌─────────────────────────── game process (Proton/Wine) ───────────────────────────┐
│                                                                                  │
│  Phasmophobia.exe ── il2cpp ──► GameState reader ──► snapshots ──► renderer      │
│         │                            ▲                               │           │
│         │ LocalPCPlayer.Update hook  │                               │           │
│         └──────── bridge job queue ──┘                               ▼           │
│                                                              canvas / panel      │
│                                                                      │           │
│  libvulkan ──► VK_LAYER_PHASMO_overlay ──► vkQueuePresentKHR ──► copy to image    │
└──────────────────────────────────────────────────────────────────────────────────┘
```

---

## Table of contents

- [Features](#features)
- [Screenshots](#screenshots)
- [Requirements](#requirements)
- [Quick start](#quick-start)
- [Building](#building)
- [Launching](#launching)
- [Controls](#controls)
- [The F11 menu](#the-f11-menu)
- [Persistent settings](#persistent-settings)
- [How it works](#how-it-works)
  - [Thread model](#thread-model)
  - [Rendering pipeline](#rendering-pipeline)
  - [Game-state reader](#game-state-reader)
  - [Managed bridge](#managed-bridge)
- [Project layout](#project-layout)
- [Environment variables](#environment-variables)
- [Diagnostics](#diagnostics)
- [Troubleshooting](#troubleshooting)
- [Development](#development)
- [Performance notes](#performance-notes)
- [Limitations and safety](#limitations-and-safety)
- [FAQ](#faq)
- [Credits](#credits)
- [License](#license)

---

## Features

Everything is drawn into the frame itself, so it works in fullscreen, borderless
and windowed modes, and it survives Alt-Tab (no separate transparent window).

| Feature | Hotkey | What it does |
|---|---|---|
| **Status panel** | `F6` | FPS counter with a 24-sample sparkline, phase name, current room, sanity, sprint stamina, room temperature, a hunt countdown, ghost type, distance to the ghost, favourite room, current ghost room, measured ghost speed. The accent colour follows the phase and turns red during a hunt. |
| **Ghost skeleton** | `F7` | Collects the ghost's bone transforms and draws a tapered, side-tinted skeleton: a dark halo, bright outline, filled body and a one-pixel core, with a pulse that travels outward from the hips. Spine/head are white-cyan, the left side teal and the right side blue; during a hunt they turn white/red/orange. Rebuilt at 25 Hz normally and 12.5 Hz during a hunt. |
| **EMF markers** | `F8` | A badge over every active ghost interaction, projected with the game camera. Shows the EMF level and the remaining 5-second photo window. Hidden while the ghost is off-screen. |
| **Infinite sprint** | `F9` | Keeps the local player's sprint stamina at its maximum. |
| **Off-screen indicator** | menu / on by default | When the ghost is outside the frustum, a chevron at the screen edge points at it and a chip shows the distance in metres. |
| **Hunt banner** | menu / on by default | A `HUNT STARTED` / `HUNT ENDED` notice for 2.5 s, and a red `HUNTING` badge in the panel for the whole hunt. |
| **Bone ESP** | menu | A pulsing diamond over spawned DNA evidence with a `BONE` label. |
| **Cursed possession ESP** | menu | Violet diamonds with names (`OUIJA`, `MUSIC`, `TAROT`, `CIRCLE`, `MIRROR`, `DOLL`, `PAW`). Red when in use (`*`), grey when broken (`X`). |
| **Fuse box ESP** | menu | A marker over the fuse box. |
| **Player skeleton ESP** | menu | Remote players drawn as blue skeletons. |
| **Unicode nicknames** | menu | Nicknames rendered through FreeType with a system font, so Cyrillic, CJK, Hangul and most emoji ranges work. |
| **Walk-speed control** | menu | Sets the local walk speed, 0.5–5.0 in 0.1 steps. |
| **Escape boost** | menu | While the ghost is hunting within 4.5 m and actually moving, raises the walk speed just above the ghost's measured speed (capped at 4.0, sprint adds more). |
| **Loading screen** | automatic | While the game is on a black boot/loading frame the layer clears the image and draws the `PhasmoHook` title and a progress bar. |
| **Hotkey HUD** | automatic | Bottom-right `[F6] Info: ON` style indicators with LEDs, built with the system font. |
| **Persistent settings** | automatic | Every toggle is written to `~/.config/PhasmoHook/overlay.conf` (debounced by 0.5 s). |

The panel roughly looks like this (two lines, growing to fit the content):

```
┌──────────────────────────────────────────────────────────────────────╮
│ FPS 144 ▁▂▃▅▂▇ contract  Room: Kitchen  Sanity 87%  Stam 3.0  T 12.4C  Hunt 0:18 │
│ Ghost: Mare (12 m)  Fav room: Basement  Room: Hallway  Spd 1.6         │
╰──────────────────────────────────────────────────────────────────────╯
```

`T` is the current room temperature in Celsius (amber at or below 0 °C).
`Hunt` is `ACTIVE` during a hunt, a `M:SS` countdown while the setup phase is
running or the post-hunt cooldown is ticking, and `READY` once a hunt can start.

---

## Screenshots

Status panel, ghost skeleton and the off-screen distance chip, in-game:

![Status panel and ghost skeleton](assets/screenshot-overlay.png)

The F11 control panel over the same scene:

![F11 control panel](assets/screenshot-menu.png)

---

## Requirements

### Build

| | |
|---|---|
| Compiler | any C11 compiler (`cc`, `gcc`, `clang`) |
| Headers | Vulkan headers (`libvulkan-dev` on Debian/Ubuntu, `vulkan-headers` on Arch) |
| Make | GNU Make (or CMake ≥ 3.20) |
| Arch | x86_64 Linux |

The build has **no C++ dependencies**, no code generation steps and no
submodules.

### Runtime

| | |
|---|---|
| Game | Phasmophobia, Steam App ID **739630**, launched through Proton |
| Loader | the Vulkan loader shipped with Proton (nothing extra to install) |
| Font | `libfreetype.so.6` + a system Unicode font. Noto Sans CJK is recommended; DejaVu/Liberation are used as fallbacks |
| Permissions | read access to `/dev/input/event*` for the evdev hotkeys (usually granted to users in the `input` group) |

`libfreetype` is loaded with `dlopen`, so the layer starts fine without it —
you just lose Unicode nicknames and the bottom-right hotkey HUD, and the panel
falls back to the built-in bitmap font.

---

## Quick start

```bash
git clone https://github.com/0xcds4r/PhasmoHook-Rewind.git
cd PhasmoHook-Rewind
./run.sh
```

`run.sh` builds the layer, copies the manifest next to the library, finds Proton,
checks the game and compatdata paths, enables the layer and launches the game.

```bash
./run.sh --log     # same, and tail /tmp/PhasmoHook-vk.log
./run.sh --build   # build only
./run.sh --print   # show the detected Proton/game/compat paths and exit
```

A successful start looks like this in the log:

```
overlay: instance ...
overlay: resources ready 1920x1080
font: /usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc at 12px (family Noto Sans CJK JP)
overlay: 144 fps
```

---

## Building

### Make

```bash
make            # -> build/libphasmovk_overlay.so
make clean
```

The Makefile auto-discovers `src/*.c` and `src/*/*.c`, compiles each file to
`build/<path>.o` and links a single shared object. It also compiles the Microsoft
x64 call shim `arch/winabi.S`.

Override the toolchain from the environment:

```bash
CC=clang make
CFLAGS="-std=c11 -O3 -march=native -fPIC -Wall -Wextra" make
```

### CMake

```bash
cmake -B build-cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake -j"$(nproc)"
```

The CMake target produces the same `libphasmovk_overlay.so` with the same
include paths and link libraries (`dl`, `pthread`, `m`).

### Smoke test and CI

```bash
./tests/smoke.sh
# smoke: ok (build/libphasmovk_overlay.so)
```

The script builds the layer and asserts that the three Vulkan loader entry points
are exported. GitHub Actions runs it on every push and pull request.

---

## Launching

### `run.sh` (recommended)

`run.sh` resolves everything itself:

1. builds (`make -j$(nproc)`);
2. copies `VK_LAYER_PHASMO_overlay.x86_64.json` into `build/` (the manifest's
   `library_path` is `./libphasmovk_overlay.so`, so they must live together);
3. finds Proton in this order: `$PHASMO_PROTON`, `proton` in `PATH`,
   `Proton - Experimental`, `Proton Hotfix`, `compatibilitytools.d/*/proton`;
4. verifies `Phasmophobia.exe` and `compatdata/739630`;
5. exports `VK_LAYER_PATH`, `VK_INSTANCE_LAYERS=VK_LAYER_PHASMO_overlay`,
   `PHASMO_VK_OVERLAY=1`, the Steam compat variables and `SteamAppId=739630`;
6. runs the game.

### Manual launch

```bash
cd PhasmoHook-Rewind
make
cp VK_LAYER_PHASMO_overlay.x86_64.json build/

export VK_LAYER_PATH="$PWD/build"
export VK_INSTANCE_LAYERS=VK_LAYER_PHASMO_overlay
export PHASMO_VK_OVERLAY=1
export STEAM_COMPAT_CLIENT_INSTALL_PATH="$HOME/.local/share/Steam"
export STEAM_COMPAT_DATA_PATH="$HOME/.local/share/Steam/steamapps/compatdata/739630"
export SteamAppId=739630
"$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/proton" run \
    "$HOME/.local/share/Steam/steamapps/common/Phasmophobia/Phasmophobia.exe"
```

### Steam launch options

```bash
VK_LAYER_PATH="/path/to/PhasmoHook-Rewind/build" \
VK_INSTANCE_LAYERS=VK_LAYER_PHASMO_overlay \
PHASMO_VK_OVERLAY=1 %command%
```

> **`VK_LAYER_PATH` matters.** The Vulkan loader resolves `library_path` relative
> to the JSON manifest, not to the loader. Keep the manifest and the `.so` in the
> same directory.

To confirm the layer is seen by the loader:

```bash
VK_LOADER_DEBUG=layer ./run.sh 2>&1 | grep -i phasmo
```

You should see `VK_LAYER_PHASMO_overlay` being inserted.

---

## Controls

Hotkeys are read from **evdev** (`/dev/input/event*`), not from the game's input
queue. That means they work in menus, do not collide with game bindings, and do
not require focus hacks. They do require read permission on the input devices.

| Key | Action |
|---|---|
| `F6` | Toggle the status panel (and with it the whole world overlay) |
| `F7` | Toggle the ghost skeleton / bone ESP |
| `F8` | Toggle EMF markers |
| `F9` | Toggle infinite sprint |
| `F11` | Open / close the control menu |
| `↑` / `↓` | Move the menu selection |
| `←` / `→` | Decrease / increase walk speed (0.5–5.0, step 0.1) |
| `Enter` | Toggle the selected setting |
| `Esc` | Close the menu |

If the hotkeys do nothing, check that your user can read the devices:

```bash
ls -l /dev/input/event*
sudo usermod -aG input "$USER"   # then log out and back in
```

---

## The F11 menu

The menu is staged in the lower half of the same panel buffer and copied out in
strips, so its clipped corner is a real cut rather than a fake overlay. It is
navigated entirely with the arrow keys and remembers nothing between sessions
except the settings themselves.

| Row | Hint | Type |
|---|---|---|
| Status panel | Info overlay (F6) | toggle |
| Ghost skeleton | Bone ESP (F7) | toggle |
| EMF markers | Interaction markers (F8) | toggle |
| Infinite sprint | Stamina lock (F9) | toggle |
| Off-screen arrow | Direction + metres | toggle |
| Hunt banner | STARTED / ENDED notice | toggle |
| Skeleton glow | Soft halo pass | toggle |
| Player speed | Walk speed, arrows adjust | value |
| Bone ESP | Highlight the DNA bone | toggle |
| Cursed ESP | Cursed possessions | toggle |
| Fuse box ESP | Highlight the fusebox | toggle |
| Player skeleton | Remote players, blue | toggle |
| Escape boost | Faster when the ghost closes in | toggle |

Up to 8 rows are visible at once; the list scrolls to keep the selection in
view. The header shows `PhasmoHook` and `CONTROL PANEL // REWIND 1.0`.

---

## Persistent settings

Written to:

```
$XDG_CONFIG_HOME/PhasmoHook/overlay.conf
# or
~/.config/PhasmoHook/overlay.conf
```

The file is plain `key=value`:

```ini
panel=1
skeleton=1
emf=1
sprint=0
arrow=1
banner=1
glow=1
bone=0
cursed=0
speed_on=0
speed=1.60
escape=0
```

| Key | Meaning |
|---|---|
| `panel` | status panel visible |
| `skeleton` | ghost skeleton |
| `emf` | EMF markers |
| `sprint` | infinite sprint |
| `arrow` | off-screen indicator |
| `banner` | hunt banner |
| `glow` | skeleton halo pass |
| `bone` | DNA bone ESP |
| `cursed` | cursed possession ESP |
| `speed_on` | walk-speed override enabled |
| `speed` | walk speed, clamped to 0.5–5.0 |
| `escape` | escape boost |

If neither `XDG_CONFIG_HOME` nor `HOME` is set, the fallback is
`/tmp/PhasmoHook-overlay.conf`.

---

## How it works

### Layer loading

`VK_LAYER_PHASMO_overlay.x86_64.json` declares a global, implicit-friendly layer:

```json
"functions": {
  "vkGetInstanceProcAddr": "phasmo_GetInstanceProcAddr",
  "vkGetDeviceProcAddr": "phasmo_GetDeviceProcAddr"
}
```

The loader calls `vkNegotiateLoaderLayerInterfaceVersion`, then
`phasmo_GetInstanceProcAddr` / `phasmo_GetDeviceProcAddr`. The layer chains to the
next layer's `GetProcAddr` and only intercepts what it needs:

| Intercepted | Purpose |
|---|---|
| `vkGetDeviceQueue` | learn the present queue and its family |
| `vkCreateSwapchainKHR` | record format, extent, images and usage |
| `vkGetSwapchainImagesKHR` | record the actual images and create views |
| `vkDestroySwapchainKHR` | drop the chain |
| `vkQueuePresentKHR` | draw and submit before the real present |

All other calls pass straight through.

### Thread model

```
┌─ background thread ───────────────┐   ┌─ game render thread ──────────────────┐
│ gamestate_init() (expensive scan) │   │ vkQueuePresentKHR                     │
│ loop every 1 s:                   │   │   overlay_update()                    │
│   gamestate_poll(&state)          │   │     hotkeys_poll()                    │
│   publish snapshot under mutex    │   │     bridge_set_*()                    │
│   retry class resolution every 5s │   │     bridge_request_*()                │
└───────────────────────────────────┘   │   rasterise into canvas/panel         │
                                        │   record + submit copies              │
┌─ game thread (il2cpp) ────────────┐   └───────────────────────────────────────┘
│ LocalPCPlayer.Update detour       │
│   drain job queue:                │
│     poll ghost / bones / players  │
│     project nothing, only cache   │
└───────────────────────────────────┘
```

Three rules keep the game alive:

1. **The renderer never calls il2cpp.** It reads numbers, matrices and cached
   bone pairs from the bridge.
2. **Managed calls happen only on the game's update thread**, inside a detour of
   `LocalPCPlayer.Update`. The presenting thread only enqueues jobs.
3. **Nothing touches il2cpp while a level is streaming.** The bridge waits until
   the ghost has existed for 4 s, and the lobby path waits 6 s after the phase
   changed; touching the runtime during "Initializing..." used to hang the game.

### Rendering pipeline

Per presented frame, `draw_overlay()` does:

1. look up the swapchain for the presented image;
2. bail out if the extent is 0 or larger than the **1920×1200** canvas;
3. refresh the game snapshot and hotkeys;
4. pick the next slot of a **3-slot command-buffer/fence ring**;
5. wait for that slot's fence, reset it, begin the command buffer;
6. barrier `PRESENT_SRC → TRANSFER_DST`;
7. `vkCmdClearColorImage` for the boot screen when the phase is unknown/loading;
8. copy the panel strips, toggle HUD, menu strips;
9. barrier `TRANSFER_DST → PRESENT_SRC`;
10. copy the ghost skeleton, player skeletons, names, notice, loading screen,
    EMF quads, off-screen chevron + chip, bone, cursed and fuse markers;
11. end and submit on the present queue, signal the fence;
12. on `VK_ERROR_DEVICE_LOST`, mark the device lost and stop drawing.

Two host-visible, persistently mapped staging buffers are used:

| Buffer | Size | Contents |
|---|---|---|
| panel | 1400 × 720 × 4 | status panel, meter chip, F11 menu (lower half) |
| canvas | 1920 × 1200 × 4 | world-space markers, HUD text, loading screen |

The copies are `vkCmdCopyBufferToImage` with **`bufferRowLength` set to the
staging width**, because the buffers are wider than the copied rectangles. Panel,
menu and chip are copied as clipped strips (7, 16 and 6 rows respectively) so a
diagonal corner is real. Marker copies are bounds-checked per tile; the skeleton
tile loop is intentionally unguarded (bones are already on screen).

There is no blending: the canvas is transparent where nothing was drawn, and
tiles are copied as opaque `VK_FORMAT_B8G8R8A8_UNORM` rectangles. That is why the
off-screen chip and EMF badges are drawn as plates instead of alpha text on top of
the game.

### Skeleton style

The ghost skeleton ("Wraith" style) is built from the same 21 `HumanBodyBones`
segments, but the stroke is tapered and layered instead of a constant-width line:

| Layer | Width | Colour |
|---|---|---|
| outer halo | bone + 6 px | side colour × 0.10 |
| inner halo | bone + 3 px | side colour × 0.18 |
| outline | bone | side colour |
| fill | bone − 2 px | side colour × 0.55, fading along the bone |
| core | 1 px | side colour mixed with white |

Per-joint widths come from a table (hips 7 px, chest 6.5, neck 3.4, hands 2,
toes 1.6, …), so limbs taper from thick to thin. The tint follows the side of the
body — spine/head `#eafffb`, left `#6ff2e4`, right `#8fb4ff` — and a hunt switches
the palette to `#ffe1e1`/`#ff4a4a`/`#ff8a4a`.

A pulse runs outward from the hips by tree depth (≈3.2 depths/s; 6 during a
hunt), boosting width by 35 % and brightness by 40–60 % on the bones it crosses.
At distance the whole stroke scales down: width ×1→0.55 and brightness ×1→0.65
between 3 m and 40 m; the outer halo disappears past 75 % and the anchor ticks
past 70 %.

Joints have three classes: anchors at the hips and head (ring, dot and four
ticks), rings at the upper legs, knees, upper arms and elbows, and simple dots
everywhere else. Each joint is still a **fully painted square**, because a
buffer→image copy cannot blend and must never copy a transparent pixel over the
game. The same constraint is why the halo is a dark solid rather than a true
translucent glow.

`PHASMO_VK_ESP_TEST=1` replaces the collected bones with a synthetic stick figure
so the whole stroke can be inspected without a contract.

### Game-state reader

`gamestate_init()` opens `/proc/self/mem` (read-only) and resolves il2cpp classes
**without calling into il2cpp**: it scans the writable memory regions for
`global-metadata.dat`, finds class-name strings, follows the klass → static-fields
chain and validates the result.

Classes resolved this way:

| Class | Used for |
|---|---|
| `Network` | local player, player list |
| `LevelController` | ghost, ghost room, cursed controller, fuse box, doors/switches |
| `EvidenceController` | DNA evidence |
| `CursedItemsController` | the 7 cursed possessions |

`gamestate_poll()` is the cheap path (a few dozen reads) and fills one snapshot:

```c
typedef struct {
    int phase;                       // see below
    char player_room[48];
    char ghost[128];                 // localised name
    char ghost_room[48];             // favourite room
    char ghost_current_room[48];
    int hunting, journal_open;
    int have_interaction; float interaction[3];
    int have_player, have_ghost, ready;
    unsigned long long ghost_object, bone_object, fuse_object;
    unsigned long long players[4];
    char player_names[4][64];
    int player_count;
    unsigned long long cursed[7];
    unsigned char cursed_flags[7];   // bit0 in use, bit1 broken
    float sanity, stamina, ghost_speed;
    float temperature;              // current room, Celsius
    int have_temperature;
    int in_setup;                   // SetupPhaseController.isSetupPhase
    float setup_remaining;          // seconds left in the setup phase
    unsigned long long player_object, camera;
} GameState;
```

Phases:

| Value | Name | Meaning |
|---:|---|---|
| 0 | unknown | nothing resolved yet, boot screen |
| 1 | menu | no `Network` singleton |
| 2 | lobby | `Network` up, no `LevelController` |
| 3 | loading | level exists, ghost not spawned |
| 4 | contract | level + ghost present |
| 5 | dead | `player.isDead` inside a contract |

The room temperature comes straight from `LevelRoom.temperature` (0x88) of the
player's current room; it is the same value the thermometer smooths. The setup
clock is read through `Player.playerStats` (0x90) → `PlayerStats.setupPhaseController`
(0x30) → `setupPhaseTimer` (0x40), so no managed call is needed for either.

The post-hunt countdown is an estimate. `Hunt` shows the setup clock while the
level is warming up, then a 25-second cooldown measured from the last hunt end.
Phasmophobia rolls hunts by sanity chance once that cooldown is over, so `READY`
means "a hunt can start", not "a hunt is guaranteed right now".

The reader also knows all ghost names, including the newer ones:

```
Spirit, Wraith, Phantom, Poltergeist, Banshee, Jinn, Mare, Revenant,
Shade, Demon, Yurei, Oni, Yokai, Hantu, Goryo, Myling, Onryo,
The Twins, Raiju, Obake, Mimic, Moroi, Deogen, Thaye, None,
Gallu, Dayan, Obambo, Kormos, Aswang, Deildegast
```

Offsets live in `include/phasmohook/state_internal.h` and are ordinary
`#define`s so a game update only needs one file edited:

```c
NETWORK_LOCAL_PLAYER             0x28
NETWORK_LOCAL_PLAYER_CONTROLLER  0x30
LOCAL_PLAYER_CAMERA              0x30
PLAYER_CURRENT_ROOM              0x48
PLAYER_STATS                     0x90
PLAYER_STATS_SETUP_PHASE         0x30
SETUP_PHASE_ACTIVE               0x28
SETUP_PHASE_TIMER                0x40
ROOM_TEMPERATURE                 0x88
LEVEL_CURRENT_GHOST              0x40
LEVEL_CURRENT_GHOST_ROOM         0x38
GHOST_AI_INFO                    0x38
GHOST_INFO_FAVOURITE_ROOM        0x70
GHOST_AI_HUNTING                 0xF3
CLASS_NAME_OFFSET                0x10
CLASS_STATIC_FIELDS              0xB8
STRING_LENGTH                    0x10
STRING_CHARS                     0x14
/* ... plus doors, switches, lists, arrays, cursed items ... */
```

### Managed bridge

`include/phasmohook/bridge.h` is deliberately small. The renderer asks for
cached data; the bridge does the il2cpp work on the game thread:

| Group | Functions |
|---|---|
| orchestration | `bridge_prepare`, `bridge_poll`, `bridge_request_bones`, `bridge_request_poll`, `bridge_request_player_bones` |
| tracked objects | `bridge_set_target`, `bridge_set_player`, `bridge_set_camera`, `bridge_set_phase` |
| props | `bridge_set_bone_object`, `bridge_set_cursed`, `bridge_cursed_flags`, `bridge_set_fuse_object`, `bridge_set_players` and the `*_highlight` / `*_enabled` switches |
| projection | `bridge_project_bones`, `bridge_ghost_screen`, `bridge_ghost_distance`, `bridge_ghost_speed` |
| snapshots | `bridge_cached_bones`, `bridge_cached_player_bones`, `bridge_bone_snapshot`, `bridge_fuse_snapshot`, `bridge_cursed_snapshot`, `bridge_emf_snapshot`, `bridge_player_snapshot` |

Job execution is a small ring: the present thread sets a request bit, the
`Update` detour drains it, writes the result into a mutex-protected cache and
bumps a generation counter. Snapshots copy under the mutex and never block on
il2cpp.

The EMF hook detours `EMF.Update`: when the game component's 5-second timer jumps
back to 5.00, a new interaction is recorded with its world position, level and
expiry. The layer keeps at most 32 records.

---

## Project layout

```
include/phasmohook/          public headers (no .c here)
  bridge.h                   curated renderer <-> game-thread API
  state.h                    GameState snapshot and reader API
  render.h                   rasterizer interface (panel/menu/markers)
  overlay.h                  layer helpers
  common.h, math3d.h, utf.h
  font.h                     FreeType-backed Unicode text
  crash.h, evdev.h, perf.h, log.h, winabi.h

src/util/
  log.c                      shared log file
  utf.c                      UTF-8 ↔ UTF-16 / codepoint helpers

src/platform/
  crash.c                    signal handler, registers + backtrace dump
  evdev.c                    hotkey device watcher
  perf.c                     affinity, nice, optional SCHED_FIFO

src/game/
  process.c                  /proc/self/mem, PE export table, region cache
  il2cpp.c                   exports, classes, MethodInfo, object validation
  state_memory.c             metadata scan and class resolution
  state.c                    phase/room/ghost/player polling
  actions.c                  stamina/speed writes, debug dump
  bridge.c                   main-thread poll orchestration
  field_names.c/.inc         recovered field names and (class, offset) lookup
  bridge_internal.h

src/hooks/
  hooks.c                    MethodInfo swap and the Update detour
  bones.c                    ghost bone collection
  players.c                  remote player bones
  emf.c                      EMF.Update hook and interaction records
  camera.c                   camera cache and off-screen projection helpers
  projection.c               pure matrix math
  props.c                    bone / fuse / cursed state

src/render/
  canvas.c                   pixels, lines, bitmap text, glyphs
  panel.c                    status panel
  menu.c                     F11 control panel
  hud.c                      loading screen, notice, toggle HUD
  markers_emf.c              EMF badges
  markers_ghost.c            off-screen chevron and distance chip
  markers_props.c            bone, fuse and cursed markers
  markers_players.c          player skeletons and nicknames
  skeleton.c                 ghost skeleton cache and reprojection
  skeleton_style.c           Wraith-style tapered, layered skeleton painter
  settings.c                 load/save/debounce
  hotkeys.c                  evdev key handling
  font.c                     FreeType loader and glyph cache

src/layer/
  entry.c                    loader entry points, present hook, chaining
  device.c                   device function table, staging buffers, fence ring
  swapchain.c                swapchain registry
  overlay.c                  per-frame orchestration
  frame.c                    rasterize one overlay element
  copies.c                   buffer→image copies, clipped strips
  update.c                   per-frame polling
  state_thread.c             background state reader
  layer_internal.h

arch/winabi.S                Microsoft x64 calling-convention shim
tests/smoke.sh               build + exported-symbol check
Makefile, CMakeLists.txt     two build systems
run.sh, VK_LAYER_*.json      launch wrapper and layer manifest
```

Roughly 9k lines across 60+ files; most files stay in the 100–300 range, with the
skeleton painter and the font loader around 400. Each component owns one concern
and includes a narrow header.

---

## Environment variables

| Variable | Default | Effect |
|---|---|---|
| `PHASMO_VK_OVERLAY` | unset | manifest `enable_environment`; `1` enables, `0` disables the layer |
| `PHASMO_VK_DRAW` | `1` | `0` keeps the present hook but skips drawing |
| `PHASMO_VK_BRIDGE` | `1` | `0` disables all il2cpp bridge work (panel still shows the memory-read state) |
| `PHASMO_VK_TRACE` | unset | set to log swapchain/queue tracing for the first frames |
| `PHASMO_PERF` | `1` | `0` disables affinity/nice tuning |
| `PHASMO_RT` | unset | `1` moves the presenting thread to `SCHED_FIFO` (opt-in) |
| `PHASMO_NOTICE_TEST` | unset | spams a fake `HUNT STARTED` every second for UI testing |
| `PHASMO_VK_ESP_TEST` | unset | draws a synthetic stick figure through the real skeleton renderer (halo + core), for checking the glow without a contract |
| `PHASMO_VK_DUMP_FIELDS` | unset | comma-separated class names; logs their runtime field names and offsets once, on the game thread (`GhostAI,LevelRoom,Player`) |
| `PHA_LOG_PATH` | `/tmp/PhasmoHook-vk.log` | alternative log path |
| `XDG_CONFIG_HOME` | `~/.config` | settings location |
| `PHASMO_PROTON` | auto | Proton binary for `run.sh` |
| `PHASMO_GAME` | Steam default | Phasmophobia install directory |
| `PHASMO_COMPAT` | `compatdata/739630` | Wine prefix |
| `PHASMO_VK_EXTRA_LAYER_PATH` | unset | extra `VK_LAYER_PATH` entry |
| `PHASMO_VK_EXTRA_LAYERS` | unset | extra layers prepended to `VK_INSTANCE_LAYERS` |

`PHASMO_RT` is off by default on purpose: real-time scheduling can turn a
driver/GC hiccup into a full system stall.

---

## Diagnostics

### Logs

```
/tmp/PhasmoHook-vk.log       runtime log (fps, resources, font, notices)
/tmp/PhasmoHook-crash.log    signal dump: phase, thread, fault address, registers, backtrace
```

The log is appended to and truncated only by you. Periodic lines include:

```
overlay: 144 fps
present: swapchain=0x... found=0x... chains=3
overlay: resources ready 1920x1080
font: /usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc at 12px (family Noto Sans CJK JP)
notice: HUNT STARTED
perf: affinity widened from 8 to 32 CPUs
```

### Crash reporter

`crash.c` installs handlers for `SIGSEGV`, `SIGBUS`, `SIGILL`, `SIGFPE`,
`SIGABRT` and `SIGTRAP`. Each handler writes:

- the phase string last set by the crashing thread (`present`, `state`, `panel`,
  `skeleton`, `hook-update`, `job-bones`, ...),
- the faulting address and the full register set,
- a `backtrace_symbols_fd` stack,
- and then chains to the previous (Wine's) handler so the usual Wine crash dump
  still appears.

If the game dies with a black screen and no Wine dialog, check
`/tmp/PhasmoHook-crash.log` first.

### Verifying the layer is loaded

```bash
VK_LOADER_DEBUG=layer ./run.sh 2>&1 | grep -i -A2 phasmo
nm -D build/libphasmovk_overlay.so | grep -E 'phasmo_Get|vkNegotiate'
```

---

## Troubleshooting

| Symptom | Likely cause | Fix |
|---|---|---|
| Nothing is drawn, log file not created | layer not loaded | check `VK_LAYER_PATH` points at the directory containing **both** the JSON and the `.so`; check `VK_INSTANCE_LAYERS` |
| `overlay: swapchain 2560x1440 exceeds the 1920x1200 canvas, overlay disabled` | render resolution above the canvas | lower the resolution or raise `CANVAS_WIDTH`/`CANVAS_HEIGHT` in `src/render/canvas.h` and the staging sizes |
| Panel shows but no ghost data | offsets moved after a game update, or the bridge is disabled | try `PHASMO_VK_BRIDGE=1`, check the log for `resolve`, update the offsets in `state_internal.h` |
| Hotkeys do nothing | evdev permission | add the user to `input`, re-login; keys are read from `/dev/input/event*`, not from the game |
| Network names show as `?` | FreeType or a Unicode font is missing | install `freetype2` and `noto-fonts-cjk` |
| FPS drops while the skeleton is on | bone collection is managed work | it is rate-limited to 12.5–25 Hz; turning off `F7` or `F6` removes it entirely |
| Game hangs on "Initializing..." | il2cpp touched too early | this build has explicit 4 s / 6 s settle guards; if you change them, expect exactly this |
| `run.sh` says "Proton not found" | non-standard Steam install | `PHASMO_PROTON=/path/to/proton ./run.sh` |
| Wine crash dialog but the layer log stops mid-phase | use the crash log | the recorded phase tells you which component was running |

The layer disables itself for one frame if the swapchain extent is zero and
permanently (until restart) if the extent exceeds the canvas.

---

## Development

### Adding a toggle

1. declare the flag in `src/render/settings.c` (`volatile int g_*`);
2. add a row to `kMenuNames`, `kMenuHints`, `kMenuTargets`, `kMenuKinds` in
   `src/render/menu.c`;
3. handle it where it matters (renderer or `hotkeys_poll`);
4. add a `key=` line to `settings_save` and `settings_load`.

### Adding a marker

1. write `rasterize_*` in `src/render/markers_*.c`, returning screen tiles via
   `marker_tile` / `marker_line`;
2. expose the prototype in `include/phasmohook/render.h`;
3. call it from `frame.c` and copy the returned tiles in `overlay.c`;
4. keep the canvas bounds check (`x < 0 || y < 0 || x + size > W || y + size > H`).

### Adding game data

1. add the offset to `include/phasmohook/state_internal.h`;
2. read and validate it in `src/game/state.c`, add the field to `GameState`;
3. publish it from `state_thread.c`;
4. add it to the bridge only if the renderer needs it.

### Looking up a field at runtime (deobfuscation)

The bridge exposes the il2cpp metadata reflection API on the game thread and
translates `(runtime class, offset)` through a recovered-name table:

```c
size_t offset;
if (bridge_field_offset("GhostAI", "defaultSpeed", &offset)) {
    // offset == 0xc8 in the build this layer targets
}

char name[64];
if (bridge_field_name("GhostAI", 0xc8, name, sizeof(name))) {
    // name == "defaultSpeed", even though the game stores an obfuscated name
}

if (bridge_field_offset_original("GhostAI", "isHunting", &offset)) {
    // offset == 0xf3
}

bridge_dump_fields("GhostAI");  // offsets + original names to the log
```

The same dump is available without code changes:

```bash
PHASMO_VK_DUMP_FIELDS=GhostAI,LevelRoom,Player ./run.sh --log
```

It runs once from `LocalPCPlayer.Update`, so no presenter-thread il2cpp calls.
For an obfuscated field the log prints both names, e.g.
`+0x00f3 isHunting raw=ടഩഺഥമരയപട`.

#### Where the original names come from

`src/game/field_names.inc` is generated by
`tools/generate_field_names.py` from
`.latest_dumps/deobfuscated/mapping.json`. The mapper aligns the current
0.20.0.0 dump with an older, non-obfuscated reference by type layout, method
signatures and offsets. It currently recovers **5267 fields across 683 types**
(79.8% of the reference fields). The table is keyed by the *runtime* class name
and the field offset, so it keeps working when the identifiers themselves are
obfuscated:

```c
const char *original = field_name_lookup(runtime_class, offset);
```

Limits, honestly:

- fields that only exist in 0.20.0.0 have no reference name and fall back to the
  raw metadata string;
- adjacent fields of the same type can be reordered between builds, so an
  order-based match can be off. Validated slots carry a manual override in
  `field_names.c` (for example `GhostAI 0xF3 → isHunting`);
- the friendly names in `src/game/types` remain the authority for the SDK; this
  table is for runtime tooling and logging.

#### Hook or lookup?

No game hook is installed for this. Hooking `il2cpp_field_get_name` and returning
the recovered strings would change what the *game* sees, and il2cpp field names
are used for reflection and serialization; that can break behaviour. The plugin
resolves names on demand, only for its own logging/tools, and leaves the runtime
metadata untouched. An opt-in debug hook can be added later if a specific tool
needs the game itself to see the renamed strings.

### House rules

- C11 only, no C++, no compiler extensions beyond `__attribute__` and inline asm
  where already used.
- One responsibility per translation unit; headers stay narrow.
- Public names: `phasmohook` include path, `pha_` for shared utilities,
  `bridge_`/`gamestate_`/`rasterize_`/`overlay_` per subsystem.
- `static` for everything that is not in a header.
- Keep the renderer free of il2cpp calls.
- `_POSIX_C_SOURCE=200809L` before includes when using `pread`/`pwrite`.
- Build warning-free with `-Wall -Wextra`.

### Verification before a commit

```bash
make clean && make -j"$(nproc)"
./tests/smoke.sh
```

---

## Performance notes

- The overlay costs one extra command buffer and a handful of buffer→image
  copies per frame. The heavy work (bone collection) is rate-limited and only
  runs when the ghost exists.
- The two staging buffers are persistently mapped; no per-frame allocation.
- `settings_save` is debounced by 0.5 s, so holding a key does not hammer the
  disk.
- All game data is cached under a mutex; the render thread never waits on
  il2cpp.
- `perf_apply_process` widens the CPU affinity mask and lowers the nice value;
  `perf_apply_thread` optionally uses `SCHED_FIFO`.
- The FPS graph is 24 samples taken once per presented second.

---

## Limitations and safety

- **Linux + Proton only**, x86_64. There is no Windows build.
- Offsets are tied to the game build used during development. A game update can
  move every class and field.
- The layer reads `/proc/self/mem` and performs **two kinds of writes**: sprint
  stamina and walk speed. Nothing else is written to the game.
- It does not bypass anti-cheat, and it is not intended for online play beyond
  the normal co-op sessions the game already offers. Use at your own risk.
- The canvas is fixed at 1920×1200. Higher render resolutions disable the
  overlay instead of reading out of bounds.
- The layer is not affiliated with Kinetic Games. Phasmophobia is their
  property.

---

## FAQ

**Is this a mod?**
It is a Vulkan layer loaded into the game process. It does not modify game files
and does not use a mod loader.

**Does it work in multiplayer?**
It reads the same state the game does and draws locally. It does not send
anything to other players. Be considerate.

**Why a Vulkan layer instead of an overlay window?**
A separate window has to fight for focus, breaks in fullscreen and adds input
lag. Copying into the presented image means it always aligns with the game and
works in every display mode.

**Why does the panel disappear on the loading screen?**
Phases 0 and 3 own the frame: the layer clears the image and draws the boot title
instead.

**Can I move the panel?**
Not yet; positions are layout constants in `panel.c` / `menu.c`.

**Does it support 1440p/4K?**
Raise `CANVAS_WIDTH`/`CANVAS_HEIGHT` in `src/render/canvas.h` and rebuild. The
staging buffers are sized from it.

**Where is the config?**
`~/.config/PhasmoHook/overlay.conf` (or under `$XDG_CONFIG_HOME`).

---

## Credits

- **0xcds4r** — author.
- Built on the il2cpp runtime layout and the Phasmophobia object graph.
- Unicode text via [FreeType](https://freetype.org/); font: Noto Sans CJK.
- Vulkan layer plumbing follows the Khronos loader/layer interface.

---

## License

GNU General Public License v3.0 — see [LICENSE](LICENSE).
