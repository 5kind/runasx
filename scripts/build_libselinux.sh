#!/usr/bin/env bash
# 按 ABI 从 AOSP 源码交叉编译一份自包含的静态 libselinux.a。
# 用法: ANDROID_NDK_HOME=/path/to/ndk scripts/build_libselinux.sh <abi>
# 支持的 abi: arm64-v8a armeabi-v7a x86 x86_64
#
# 注意：本脚本是构建期依赖准备步骤，首次 CI 运行需在真实 NDK 环境下验证；
# 若上游源码布局变化，按 CI 报错调整 SOURCES_GLOB / include 路径即可。
set -euo pipefail

ABI="${1:?用法: build_libselinux.sh <abi>}"
: "${ANDROID_NDK_HOME:?需要设置 ANDROID_NDK_HOME}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="$ROOT/.build/libselinux"
AOSP_BRANCH="${AOSP_BRANCH:-android13-release}"
SELENIUM="$WORK/selinux"   # external/selinux
PCRE_SRC="$WORK/pcre"      # external/pcre (PCRE2)
CORE_SRC="$WORK/system_core" # system/core（提供 android_filesystem_config.h）
OUT="$ROOT/prebuilt/selinux/$ABI"

TOOLCHAIN="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake"
[ -f "$TOOLCHAIN" ] || { echo "找不到 NDK toolchain: $TOOLCHAIN" >&2; exit 1; }

mkdir -p "$WORK" "$OUT/lib" "$OUT/include"

clone() {
    local dir="$1" url="$2"
    if [ ! -d "$dir/.git" ]; then
        git clone --depth 1 -b "$AOSP_BRANCH" "$url" "$dir"
    fi
}
clone "$SELENIUM" https://android.googlesource.com/platform/external/selinux
clone "$PCRE_SRC" https://android.googlesource.com/platform/external/pcre
clone "$CORE_SRC" https://android.googlesource.com/platform/system/core

# 1) 静态 PCRE2（libselinux 的 seapp_contexts 正则匹配依赖）
cmake -S "$PCRE_SRC" -B "$WORK/pcre-build" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-24 \
    -DBUILD_SHARED_LIBS=OFF \
    -DPCRE2_BUILD_PCRE2GREP=OFF -DPCRE2_SUPPORT_JIT=OFF -DPCRE2_SUPPORT_UNICODE=OFF \
    -DCMAKE_INSTALL_PREFIX="$WORK/pcre-install" \
    -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$WORK/pcre-build" --target install -- -j"$(nproc 2>/dev/null || echo 4)"

# 2) 静态 libselinux（含 Android 扩展 android_platform.c）
cat > "$WORK/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.22)
project(libselinux_static C)

file(GLOB LIBSELINUX_SOURCES
    "${SEL_SRC}/libselinux/src/*.c"
    "${SEL_SRC}/libselinux/src/android/*.c")
list(FILTER LIBSELINUX_SOURCES EXCLUDE REGEX "/tests?/|/module/|/utils/")

add_library(selinux STATIC ${LIBSELINUX_SOURCES})
target_include_directories(selinux PUBLIC
    "${SEL_SRC}/libselinux/include"
    "${SEL_SRC}/libselinux/src"
    "${SEL_SRC}/libselinux/src/android"
    "${PCRE_INC}")
target_compile_definitions(selinux PRIVATE _GNU_SOURCE ANDROID)
target_link_libraries(selinux PUBLIC "${PCRE_LIB}")
install(TARGETS selinux ARCHIVE DESTINATION lib)
EOF

cmake -S "$WORK" -B "$WORK/selinux-build" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-24 \
    -DSEL_SRC="$SELENIUM" \
    -DPCRE_INC="$WORK/pcre-install/include" \
    -DPCRE_LIB="$WORK/pcre-install/lib/libpcre2-8.a" \
    -DCMAKE_INSTALL_PREFIX="$OUT"
cmake --build "$WORK/selinux-build" --target install -- -j"$(nproc 2>/dev/null || echo 4)"

# 3) 头文件随库一起交付，保证工程自包含
mkdir -p "$OUT/include/selinux" "$OUT/include/private"
cp -f "$SELENIUM/libselinux/include/selinux/"*.h "$OUT/include/selinux/" 2>/dev/null || true
cp -f "$CORE_SRC/include/private/android_filesystem_config.h" \
      "$OUT/include/private/android_filesystem_config.h"

echo "OK: $OUT/lib/libselinux.a + android_filesystem_config.h ($ABI)"
