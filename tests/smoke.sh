#!/usr/bin/env bash
# Build the layer and check that the Vulkan loader entry points are exported.
set -euo pipefail
cd "$(dirname "$0")/.."
make -j"$(nproc)" >/dev/null
SO=build/libphasmovk_overlay.so
test -f "$SO"
for symbol in phasmo_GetInstanceProcAddr phasmo_GetDeviceProcAddr vkNegotiateLoaderLayerInterfaceVersion; do
    if ! nm -D "$SO" | grep "T $symbol" >/dev/null; then
        echo "missing symbol: $symbol" >&2
        exit 1
    fi
done
echo "smoke: ok ($SO)"
