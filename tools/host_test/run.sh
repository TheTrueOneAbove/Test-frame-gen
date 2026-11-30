#!/usr/bin/env bash
# Builds and runs the interpolator host test against a desktop Vulkan driver.
# Needs: clang++, libvulkan.so.1 and a Vulkan ICD (lavapipe works:
#   VK_ICD_FILENAMES=/path/to/lvp_icd.json tools/host_test/run.sh)
# VULKAN_INCLUDE must point at a directory containing vulkan/vulkan.h
# (the Android NDK sysroot include dir works).
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
E="$ROOT/app/src/main/cpp/engine"
OUT="${TMPDIR:-/tmp}/framegen_host_test"
VULKAN_INCLUDE="${VULKAN_INCLUDE:-/usr/include}"
LIBVULKAN="${LIBVULKAN:-$(ldconfig -p | awk '/libvulkan.so.1 /{print $NF; exit}')}"
clang++ -std=c++20 -O2 -Wall -Wno-missing-field-initializers -I"$VULKAN_INCLUDE" \
    "$ROOT/tools/host_test/main.cpp" "$E/vkctx.cpp" "$E/gpu.cpp" "$E/interp.cpp" "$E/gfx.cpp" \
    -o "$OUT" "$LIBVULKAN"
"$OUT"
