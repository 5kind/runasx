#!/usr/bin/env bash
# Cross-compile a self-contained static libselinux.a from AOSP sources per ABI.
# Usage: ANDROID_NDK_HOME=/path/to/ndk scripts/build_libselinux.sh <abi>
# Supported ABIs: arm64-v8a armeabi-v7a x86 x86_64
#
# Note: this is a build-time dependency preparation step; the first CI run must
# be validated in a real NDK environment. If the upstream source layout changes,
# adjust the source list / include paths according to the CI errors.
set -euo pipefail

ABI="${1:?用法: build_libselinux.sh <abi>}"
: "${ANDROID_NDK_HOME:?需要设置 ANDROID_NDK_HOME}"

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
WORK="$ROOT/.build/libselinux"
AOSP_BRANCH="${AOSP_BRANCH:-android13-release}"
SELENIUM="$WORK/selinux"   # external/selinux
PCRE_SRC="$WORK/pcre"      # external/pcre (PCRE2)
CORE_SRC="$WORK/system_core" # system/core (provides android_filesystem_config.h)
LOG_SRC="$WORK/system_logging" # system/logging (provides log/log.h et al.)
BUILD_INC="$WORK/build_inc" # AOSP headers missing from the NDK sysroot
OUT="$ROOT/prebuilt/selinux/$ABI"

TOOLCHAIN="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake"
[ -f "$TOOLCHAIN" ] || { echo "找不到 NDK toolchain: $TOOLCHAIN" >&2; exit 1; }

mkdir -p "$WORK" "$BUILD_INC/private" "$OUT/lib" "$OUT/include"

clone() {
    local dir="$1" url="$2"
    if [ ! -d "$dir/.git" ]; then
        git clone --depth 1 -b "$AOSP_BRANCH" "$url" "$dir"
    fi
}
clone "$SELENIUM" https://android.googlesource.com/platform/external/selinux
clone "$PCRE_SRC" https://android.googlesource.com/platform/external/pcre
clone "$CORE_SRC" https://android.googlesource.com/platform/system/core
clone "$LOG_SRC" https://android.googlesource.com/platform/system/logging

# NDK sysroot lacks AOSP private headers; stage them before compiling libselinux.
cp -f "$CORE_SRC/libcutils/include/private/android_filesystem_config.h" \
      "$BUILD_INC/private/android_filesystem_config.h"
mkdir -p "$BUILD_INC/log"
cp -f "$LOG_SRC/liblog/include/log/"*.h "$BUILD_INC/log/"

# 1) Static PCRE2 (regex matching dependency of libselinux seapp_contexts)
cmake -Wno-dev -S "$PCRE_SRC" -B "$WORK/pcre-build" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-24 \
    -DBUILD_SHARED_LIBS=OFF \
    -DPCRE2_BUILD_PCRE2GREP=OFF -DPCRE2_SUPPORT_JIT=OFF -DPCRE2_SUPPORT_UNICODE=OFF \
    -DCMAKE_INSTALL_PREFIX="$WORK/pcre-install" \
    -DCMAKE_INSTALL_LIBDIR=lib
cmake --build "$WORK/pcre-build" --target install -- -j"$(nproc 2>/dev/null || echo 4)"

# 2) Static libselinux (including the Android extension android_platform.c)
cat > "$WORK/CMakeLists.txt" <<'EOF'
cmake_minimum_required(VERSION 3.22)
project(libselinux_static C CXX)
set(CMAKE_CXX_STANDARD 11)

# Mirror the android13-release libselinux Android.bp source set. A broad glob
# pulls in legacy backends (label_db, label_media, ...) that Android never builds.
set(LIBSELINUX_SOURCES
    "${SEL_SRC}/libselinux/src/booleans.c"
    "${SEL_SRC}/libselinux/src/callbacks.c"
    "${SEL_SRC}/libselinux/src/freecon.c"
    "${SEL_SRC}/libselinux/src/label_backends_android.c"
    "${SEL_SRC}/libselinux/src/label.c"
    "${SEL_SRC}/libselinux/src/label_support.c"
    "${SEL_SRC}/libselinux/src/matchpathcon.c"
    "${SEL_SRC}/libselinux/src/setrans_client.c"
    "${SEL_SRC}/libselinux/src/sha1.c"
    "${SEL_SRC}/libselinux/src/avc.c"
    "${SEL_SRC}/libselinux/src/avc_internal.c"
    "${SEL_SRC}/libselinux/src/avc_sidtab.c"
    "${SEL_SRC}/libselinux/src/canonicalize_context.c"
    "${SEL_SRC}/libselinux/src/checkAccess.c"
    "${SEL_SRC}/libselinux/src/check_context.c"
    "${SEL_SRC}/libselinux/src/compute_av.c"
    "${SEL_SRC}/libselinux/src/compute_create.c"
    "${SEL_SRC}/libselinux/src/compute_member.c"
    "${SEL_SRC}/libselinux/src/context.c"
    "${SEL_SRC}/libselinux/src/deny_unknown.c"
    "${SEL_SRC}/libselinux/src/disable.c"
    "${SEL_SRC}/libselinux/src/enabled.c"
    "${SEL_SRC}/libselinux/src/fgetfilecon.c"
    "${SEL_SRC}/libselinux/src/fsetfilecon.c"
    "${SEL_SRC}/libselinux/src/getenforce.c"
    "${SEL_SRC}/libselinux/src/getfilecon.c"
    "${SEL_SRC}/libselinux/src/get_initial_context.c"
    "${SEL_SRC}/libselinux/src/getpeercon.c"
    "${SEL_SRC}/libselinux/src/init.c"
    "${SEL_SRC}/libselinux/src/lgetfilecon.c"
    "${SEL_SRC}/libselinux/src/load_policy.c"
    "${SEL_SRC}/libselinux/src/lsetfilecon.c"
    "${SEL_SRC}/libselinux/src/mapping.c"
    "${SEL_SRC}/libselinux/src/policyvers.c"
    "${SEL_SRC}/libselinux/src/procattr.c"
    "${SEL_SRC}/libselinux/src/reject_unknown.c"
    "${SEL_SRC}/libselinux/src/sestatus.c"
    "${SEL_SRC}/libselinux/src/setenforce.c"
    "${SEL_SRC}/libselinux/src/setfilecon.c"
    "${SEL_SRC}/libselinux/src/stringrep.c"
    "${SEL_SRC}/libselinux/src/label_file.c"
    "${SEL_SRC}/libselinux/src/regex.c"
    "${SEL_SRC}/libselinux/src/android/android.c"
    "${SEL_SRC}/libselinux/src/android/android_platform.c"
    "${CORE_SRC}/libpackagelistparser/packagelistparser.cpp")

add_library(selinux STATIC ${LIBSELINUX_SOURCES})
target_include_directories(selinux PUBLIC
    "${SEL_SRC}/libselinux/include"
    "${SEL_SRC}/libselinux/src"
    "${SEL_SRC}/libselinux/src/android"
    "${CORE_SRC}/libpackagelistparser/include"
    "${ANDROID_CONFIG_INC}"
    "${PCRE_INC}")
# Flags mirror libselinux/Android.bp on android13-release (Android target).
target_compile_definitions(selinux PRIVATE
    _GNU_SOURCE ANDROID USE_PCRE2 PCRE2_CODE_UNIT_WIDTH=8
    NO_PERSISTENTLY_STORED_PATTERNS DISABLE_SETRANS DISABLE_BOOL
    NO_MEDIA_BACKEND NO_X_BACKEND NO_DB_BACKEND
    AUDITD_LOG_TAG=1003)
target_link_libraries(selinux PUBLIC "${PCRE_LIB}" log c++_static)
install(TARGETS selinux ARCHIVE DESTINATION lib)
EOF

cmake -Wno-dev -S "$WORK" -B "$WORK/selinux-build" \
    -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
    -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-24 \
    -DSEL_SRC="$SELENIUM" \
    -DCORE_SRC="$CORE_SRC" \
    -DANDROID_CONFIG_INC="$BUILD_INC" \
    -DPCRE_INC="$WORK/pcre-install/include" \
    -DPCRE_LIB="$WORK/pcre-install/lib/libpcre2-8.a" \
    -DCMAKE_INSTALL_PREFIX="$OUT"
cmake --build "$WORK/selinux-build" --target install -- -j"$(nproc 2>/dev/null || echo 4)"

# 3) Ship headers alongside the library so the project stays self-contained
mkdir -p "$OUT/include/selinux" "$OUT/include/private"
cp -f "$SELENIUM/libselinux/include/selinux/"*.h "$OUT/include/selinux/" 2>/dev/null || true
cp -f "$BUILD_INC/private/android_filesystem_config.h" \
      "$OUT/include/private/android_filesystem_config.h"

echo "OK: $OUT/lib/libselinux.a + android_filesystem_config.h ($ABI)"
