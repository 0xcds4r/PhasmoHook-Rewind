# PhasmoHook-Rewind

A Linux Vulkan layer for **Phasmophobia** (Proton/Wine): it lives inside the game
process, reads the game state from memory, runs every managed call on the game's own
update thread and writes a small overlay straight into the swapchain image.

No game files are modified. Everything is read-only except the explicit sprint and
speed writes.

## Features

| | |
|---|---|
| **Status panel** (F6) | FPS graph, phase, player room, sanity, stamina; ghost type, distance, favourite/current room, base speed, HUNTING badge |
| **Ghost skeleton** (F7) | glowing bones, red during a hunt, rebuilt at 25 Hz and projected every frame |
| **EMF markers** (F8) | badges at ghost interactions with the real 5 s photo window |
| **Infinite sprint** (F9) | stamina kept full |
| **Off-screen indicator** | chevron + distance chip when the ghost leaves the frame |
| **Prop ESP** | bone, fuse box and cursed possessions with state (`*` in use, `X` broken) |
| **Player ESP** | remote player skeletons and Unicode nicknames (Cyrillic, CJK, Hangul) |
| **Escape boost** | walk speed rises above the ghost's measured speed when it hunts within 4.5 m |
| **F11 menu** | every toggle, player speed multiplier, persistent settings |

Hotkeys work through evdev (`/dev/input/event*`), so they do not fight the game's
input. Settings live in `~/.config/phasmosdk/overlay.conf`.

## Architecture

Small C11 components, each with a narrow header (roughly 100–350 lines per file):

```
include/phasmohook/    public headers
src/util/              log, UTF-8/UTF-16 helpers
src/platform/          crash reporter, evdev, scheduler, FreeType loader
src/game/              process memory, il2cpp resolution, game state
  process.c              /proc/self/mem access, PE export table, region cache
  il2cpp.c               exports, classes, MethodInfo lookup, object validation
  state.c                phase/room/ghost/player polling
  state_memory.c         metadata scan used to find classes
  actions.c              stamina and speed writes
  bridge.c               public API + main-thread poll orchestration
src/hooks/             managed calls on the game thread
  hooks.c                MethodInfo swap, Update detour, job queue
  bones.c                ghost bone collection
  players.c              remote player bones
  emf.c                  EMF.Update hook and interaction records
  camera.c               camera matrix discovery and projection
  props.c                bone / fuse / cursed state
src/render/            overlay rendering (no managed calls)
  canvas.c               pixel/line/text primitives over a staging buffer
  panel.c, menu.c, hud.c UI
  markers.c              EMF, off-screen arrow, prop and player markers
  skeleton.c             ghost skeleton cache and strokes
  settings.c, hotkeys.c  persistence and input
src/layer/             Vulkan plumbing
  entry.c                layer entry points, present hook, chaining
  device.c               device functions, staging buffers, 3-slot fence ring
  swapchain.c            swapchain tracking
  overlay.c              per-frame orchestration and buffer→image copies
arch/                  Microsoft x64 call shims
```

The renderer never calls into il2cpp: the bridge caches positions, bones and markers
and the presenting thread only reads numbers and matrices. Managed work is queued and
executed from the game's `LocalPCPlayer.Update` hook.

## Build

Requirements: `cc`, Vulkan headers, and at runtime `libfreetype` plus a system Unicode
font (`noto-fonts-cjk` recommended).

```sh
make            # build/libphasmovk_overlay.so
```

or with CMake:

```sh
cmake -B build-cmake -DCMAKE_BUILD_TYPE=Release && cmake --build build-cmake
```

## Run

```sh
./run.sh          # build and launch Phasmophobia with the layer enabled
./run.sh --log    # same, and follow /tmp/phasmosdk-vk.log
```

Manual launch:

```sh
export VK_LAYER_PATH="$PWD/build"
export VK_INSTANCE_LAYERS=VK_LAYER_PHASMO_overlay
proton run path/to/Phasmophobia.exe
```

The `VK_LAYER_PHASMO_overlay.x86_64.json` next to the library must stay in the same
directory as `libphasmovk_overlay.so`.

## Diagnostics

- runtime log: `/tmp/phasmosdk-vk.log`
- crash report (signal, fault address, registers, backtrace, last component):
  `/tmp/phasmosdk-crash.log`

## Notes

- Offsets match the current Phasmophobia build used during development; a game update
  can move them.
- `SCHED_FIFO` for the presenting thread is opt-in: `PHASMO_RT=1`.
- The layer disables itself if the swapchain is larger than its 1920×1200 staging
  canvas.

## License

GPLv3, see `LICENSE`.
