#!/usr/bin/env bash
# Build the layer and launch Phasmophobia with it enabled.
#
#   ./run.sh           build + play
#   ./run.sh --build   build only
#   ./run.sh --log     build + play, then follow the layer log
#   ./run.sh --print   print the resolved paths and exit
#
# Override anything from the environment:
#   PHASMO_PROTON=/path/to/proton  PHASMO_GAME=/path/to/Phasmophobia
#   PHASMO_COMPAT=/path/to/compatdata/739630
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="${1:-run}"

make -C "$ROOT" -j"$(nproc)"
# Vulkan resolves library_path relative to the JSON, so both live in build/.
cp "$ROOT/VK_LAYER_PHASMO_overlay.x86_64.json" "$ROOT/build/"
echo "layer: $ROOT/build/libphasmovk_overlay.so"

if [[ "$MODE" == "--build" ]]; then
    exit 0
fi

find_proton() {
    if [[ -n "${PHASMO_PROTON:-}" ]]; then
        printf '%s\n' "$PHASMO_PROTON"
        return 0
    fi
    if command -v proton >/dev/null 2>&1; then
        command -v proton
        return 0
    fi
    local candidate
    for candidate in \
        "$HOME/.local/share/Steam/steamapps/common/Proton - Experimental/proton" \
        "$HOME/.steam/steam/steamapps/common/Proton - Experimental/proton" \
        "$HOME/.local/share/Steam/steamapps/common/Proton Hotfix/proton" \
        "$HOME/.steam/steam/steamapps/common/Proton Hotfix/proton"; do
        if [[ -x "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    for candidate in "$HOME/.local/share/Steam/compatibilitytools.d"/*/proton; do
        if [[ -x "$candidate" ]]; then
            printf '%s\n' "$candidate"
            return 0
        fi
    done
    return 1
}

PROTON="$(find_proton)" || {
    echo "error: Proton not found. Set PHASMO_PROTON=/path/to/proton" >&2
    exit 1
}
GAME="${PHASMO_GAME:-$HOME/.local/share/Steam/steamapps/common/Phasmophobia}"
COMPAT="${PHASMO_COMPAT:-$HOME/.local/share/Steam/steamapps/compatdata/739630}"

if [[ ! -f "$GAME/Phasmophobia.exe" ]]; then
    echo "error: Phasmophobia not found at $GAME (set PHASMO_GAME)" >&2
    exit 1
fi
if [[ ! -d "$COMPAT" ]]; then
    echo "warning: compatdata not found at $COMPAT, creating it" >&2
    mkdir -p "$COMPAT"
fi

if [[ "$MODE" == "--print" ]]; then
    echo "proton: $PROTON"
    echo "game:   $GAME"
    echo "compat: $COMPAT"
    exit 0
fi

export VK_LAYER_PATH="$ROOT/build${PHASMO_VK_EXTRA_LAYER_PATH:+:$PHASMO_VK_EXTRA_LAYER_PATH}"
export VK_INSTANCE_LAYERS="${PHASMO_VK_EXTRA_LAYERS:+$PHASMO_VK_EXTRA_LAYERS:}VK_LAYER_PHASMO_overlay"
export PHASMO_VK_OVERLAY=1
export STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_COMPAT_CLIENT_INSTALL_PATH:-$HOME/.local/share/Steam}"
export STEAM_COMPAT_DATA_PATH="$COMPAT"
export SteamAppId=739630
export SteamGameId=739630

echo "log: /tmp/PhasmoHook-vk.log"
"$PROTON" run "$GAME/Phasmophobia.exe" >/dev/null 2>&1 &
GAME_PID=$!

if [[ "$MODE" == "--log" ]]; then
    sleep 3
    tail -n +1 -f /tmp/PhasmoHook-vk.log &
fi
wait "$GAME_PID"
