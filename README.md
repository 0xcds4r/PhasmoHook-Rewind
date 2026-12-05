# PhasmoHook-Rewind

Linux Vulkan layer for Phasmophobia: status panel, ghost skeleton, EMF markers,
prop ESP and player skeletons with Unicode nicknames.

## Architecture

The layer is a small C11 project. Every component lives in its own file with a
narrow header, so a change to one feature rarely touches another:

```
include/phasmohook/   public headers (bridge, state, render, font, ...)
src/util/             log, UTF-8/UTF-16, math
src/platform/         crash handler, evdev hotkeys, scheduler, FreeType loader
src/game/             process memory, il2cpp runtime resolution, game state reader
src/hooks/            game-thread hooks and the jobs they run (bones, props, EMF)
src/render/           canvas, panel, menu, HUD, markers
src/layer/            Vulkan device/swapchain plumbing and the layer entry points
arch/                 Microsoft x64 call shims
```

## Build

```
make
```

Produces `build/libphasmovk_overlay.so`. Load it with the provided layer JSON in
`VK_LAYER_PATH` and `VK_INSTANCE_LAYERS=VK_LAYER_PHASMO_overlay` (or the
`run.sh` wrapper).

## Hotkeys

`F6` panel, `F7` skeleton, `F8` EMF markers, `F9` sprint, `F11` menu.
All toggles persist in `~/.config/PhasmoHook/overlay.conf`.

## License

MIT (see LICENSE).
