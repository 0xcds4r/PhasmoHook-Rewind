#!/usr/bin/env bash
# Build the layer and launch Phasmophobia with it enabled.
#
#   ./run.sh            build + play
#   ./run.sh --build    build only
#   ./run.sh --log      build + play, then follow the log
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
MODE="${1:-run}"

make -C "$ROOT" -j"$(nproc)"
# Vulkan resolves library_path relative to the JSON, so both live in build/.
cp "$ROOT/VK_LAYER_PHASMO_overlay.x86_64.json" "$ROOT/build/"

if [[ "$MODE" == "--build" ]]; then
    echo "built: $ROOT/build/libphasmovk_overlay.so"
    exit 0
fi

# Proton/Steam paths can be overridden from the environment.
GAME="${PHASMO_GAME:-$HOME/.local/share/Steam/steamapps/common/Phasmophobia}"
PROTON="${PHASMO_PROTON:-proton}"
COMPAT="${PHASMO_COMPAT:-$HOME/.local/share/Steam/steamapps/compatdata/739630}"

export VK_LAYER_PATH="$ROOT/build${PHASMO_VK_EXTRA_LAYER_PATH:+:$PHASMO_VK_EXTRA_LAYER_PATH}"
export VK_INSTANCE_LAYERS="${PHASMO_VK_EXTRA_LAYERS:+$PHASMO_VK_EXTRA_LAYERS:}VK_LAYER_PHASMO_overlay"
export STEAM_COMPAT_CLIENT_INSTALL_PATH="${STEAM_COMPAT_CLIENT_INSTALL_PATH:-$HOME/.local/share/Steam}"
export STEAM_COMPAT_DATA_PATH="$COMPAT"
export SteamAppId=739630
export SteamGameId=739630

echo "log: /tmp/phasmosdk-vk.log"
"$PROTON" run "$GAME/Phasmophobia.exe" >/dev/null 2>&1 &
GAME_PID=$!

if [[ "$MODE" == "--log" ]]; then
    sleep 3
    tail -n +1 -f /tmp/phasmosdk-vk.log &
fi
wait "$GAME_PID"
