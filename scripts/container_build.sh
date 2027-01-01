#!/usr/bin/env bash
# Container build entry used by both local precheck and CI (SPEC.md §7/§8).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

ABIS="arm64-v8a armeabi-v7a x86 x86_64"

bash scripts/build_libselinux.sh

rm -rf "$ROOT/dist"
mkdir -p "$ROOT/dist"

for abi in $ABIS; do
    echo "[container_build] configuring $abi"
    cmake -S "$ROOT" -B "$ROOT/build/$abi" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${ANDROID_NDK_HOME}/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" \
        -DANDROID_PLATFORM=android-24 \
        -DANDROID_STL=c++_static \
        -DCMAKE_BUILD_TYPE=Release
    cmake --build "$ROOT/build/$abi" -j"$(nproc)"
    cp "$ROOT/build/$abi/runasx" "$ROOT/dist/runasx-$abi"
done

echo "[container_build] built:"
ls -l "$ROOT/dist"
