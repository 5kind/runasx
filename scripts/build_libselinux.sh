#!/usr/bin/env bash
# Build self-contained static libselinux/libpackagelistparser/libpcre2 for all
# Android ABIs into prebuilt/selinux/<abi>/ (SPEC.md §7.2 / D6).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
AOSP_TAG="${AOSP_TAG:-android-14.0.0_r67}"
PCRE2_VERSION="${PCRE2_VERSION:-10.44}"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"
if [ -z "$NDK" ]; then
    NDK="/opt/android-ndk-${ANDROID_NDK_VERSION:-r26d}"
fi
DEPS_DIR="${RUNASX_DEPS_DIR:-/tmp/runasx-deps}"
OUT_ROOT="$ROOT/prebuilt/selinux"
ABIS="${RUNASX_ABIS:-arm64-v8a armeabi-v7a x86 x86_64}"

log() { printf '[build_libselinux] %s\n' "$*"; }
die() { printf '[build_libselinux] error: %s\n' "$*" >&2; exit 1; }

[ -d "$NDK" ] || die "NDK not found at $NDK (set ANDROID_NDK_HOME)"
TOOLCHAIN="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
[ -x "$TOOLCHAIN/bin/clang" ] || die "NDK clang not found under $TOOLCHAIN"
[ -f "$NDK/build/cmake/android.toolchain.cmake" ] || die "NDK CMake toolchain file missing"

SRC_DIR="$DEPS_DIR/src/${AOSP_TAG}"
DL_DIR="$DEPS_DIR/downloads"
BUILD_DIR="$ROOT/build/libselinux"
mkdir -p "$SRC_DIR" "$DL_DIR" "$BUILD_DIR"

fetch_tar() {
    local name="$1" url="$2" dest="$3" strip="${4:-0}"
    local tar="$DL_DIR/${name}.tar.gz"
    if [ ! -f "$tar" ]; then
        log "downloading $name"
        curl -fsSL --retry 5 --retry-all-errors --retry-delay 2 --connect-timeout 20 "$url" -o "$tar.tmp"
        mv "$tar.tmp" "$tar"
    fi
    rm -rf "$dest"
    mkdir -p "$dest"
    tar -xzf "$tar" -C "$dest" --exclude='.clang-format*' --strip-components="$strip"
}

fetch_raw() {
    local url="$1" dest="$2"
    mkdir -p "$(dirname "$dest")"
    if [ ! -s "$dest" ]; then
        curl -fsSL --retry 5 --retry-all-errors --retry-delay 2 --connect-timeout 20 "$url" | base64 -d > "$dest"
    fi
}

log "preparing AOSP $AOSP_TAG and PCRE2 $PCRE2_VERSION sources"
fetch_tar selinux "https://android.googlesource.com/platform/external/selinux/+archive/refs/tags/${AOSP_TAG}/libselinux.tar.gz" "$SRC_DIR/selinux"
fetch_tar libpackagelistparser "https://android.googlesource.com/platform/system/core/+archive/refs/tags/${AOSP_TAG}/libpackagelistparser.tar.gz" "$SRC_DIR/plparser"
fetch_tar liblog "https://android.googlesource.com/platform/system/logging/+archive/refs/tags/${AOSP_TAG}/liblog.tar.gz" "$SRC_DIR/liblog"
fetch_tar "pcre2-${PCRE2_VERSION}" "https://github.com/PCRE2Project/pcre2/releases/download/pcre2-${PCRE2_VERSION}/pcre2-${PCRE2_VERSION}.tar.gz" "$SRC_DIR/pcre2" 1

BASE="https://android.googlesource.com/platform"
fetch_raw "${BASE}/system/core/+/refs/tags/${AOSP_TAG}/libcutils/include/private/android_filesystem_config.h?format=TEXT" \
    "$SRC_DIR/headers/private/android_filesystem_config.h"
fetch_raw "${BASE}/bionic/+/refs/tags/${AOSP_TAG}/libc/include/sys/_system_properties.h?format=TEXT" \
    "$SRC_DIR/headers/sys/_system_properties.h"

[ -d "$SRC_DIR/selinux/src" ] || die "missing libselinux sources after extraction"
[ -d "$SRC_DIR/plparser/include" ] || die "missing libpackagelistparser sources"
[ -d "$SRC_DIR/liblog/include" ] || die "missing liblog headers"
[ -f "$SRC_DIR/pcre2/CMakeLists.txt" ] || die "missing PCRE2 sources"
[ -s "$SRC_DIR/headers/private/android_filesystem_config.h" ] || die "missing android_filesystem_config.h"
[ -s "$SRC_DIR/headers/sys/_system_properties.h" ] || die "missing _system_properties.h"

# Source list and flags mirrored from AOSP external/selinux libselinux/Android.bp
# android target at the pinned tag (legacy backend excluded).
SELINUX_SRCS=(
    src/android/android.c
    src/android/android_device.c
    src/android/android_seapp.c
    src/avc.c
    src/avc_internal.c
    src/avc_sidtab.c
    src/booleans.c
    src/callbacks.c
    src/canonicalize_context.c
    src/checkAccess.c
    src/check_context.c
    src/compute_av.c
    src/compute_create.c
    src/compute_member.c
    src/context.c
    src/deny_unknown.c
    src/disable.c
    src/enabled.c
    src/fgetfilecon.c
    src/freecon.c
    src/fsetfilecon.c
    src/get_initial_context.c
    src/getenforce.c
    src/getfilecon.c
    src/getpeercon.c
    src/init.c
    src/label.c
    src/label_backends_android.c
    src/label_file.c
    src/label_support.c
    src/lgetfilecon.c
    src/load_policy.c
    src/lsetfilecon.c
    src/mapping.c
    src/matchpathcon.c
    src/policyvers.c
    src/procattr.c
    src/regex.c
    src/reject_unknown.c
    src/selinux_internal.c
    src/sestatus.c
    src/setenforce.c
    src/setfilecon.c
    src/setrans_client.c
    src/sha1.c
    src/stringrep.c
)
for s in "${SELINUX_SRCS[@]}"; do
    [ -f "$SRC_DIR/selinux/$s" ] || die "missing source file: $s (AOSP tag layout changed?)"
done

COMMON_CFLAGS=(
    -std=gnu11 -O2 -fPIC -fstack-protector-strong -DANDROID
    -DNO_PERSISTENTLY_STORED_PATTERNS
    -DDISABLE_SETRANS
    -DDISABLE_BOOL
    -D_GNU_SOURCE
    -DNO_MEDIA_BACKEND
    -DNO_X_BACKEND
    -DNO_DB_BACKEND
    -DUSE_PCRE2
    -DPCRE2_CODE_UNIT_WIDTH=8
    -DAUDITD_LOG_TAG=1003
    -DHAVE_STRLCPY
    -Wall -Werror -Wno-error=missing-noreturn -Wno-error=unused-function -Wno-error=unused-variable
    -Wno-nullability-completeness
)

abi_tools() {
    case "$1" in
        arm64-v8a)   CC_BIN=aarch64-linux-android24-clang;      CXX_BIN=aarch64-linux-android24-clang++ ;;
        armeabi-v7a) CC_BIN=armv7a-linux-androideabi24-clang;   CXX_BIN=armv7a-linux-androideabi24-clang++ ;;
        x86)         CC_BIN=i686-linux-android24-clang;         CXX_BIN=i686-linux-android24-clang++ ;;
        x86_64)      CC_BIN=x86_64-linux-android24-clang;       CXX_BIN=x86_64-linux-android24-clang++ ;;
        *) die "unsupported ABI: $1" ;;
    esac
    CC="$TOOLCHAIN/bin/$CC_BIN"
    CXX="$TOOLCHAIN/bin/$CXX_BIN"
    [ -x "$CC" ] || die "missing compiler for $1: $CC"
    [ -x "$CXX" ] || die "missing compiler for $1: $CXX"
}

build_abi() {
    local abi="$1"
    log "building $abi"
    abi_tools "$abi"
    local prefix="$OUT_ROOT/$abi"
    local inc="$prefix/include"
    local objdir="$BUILD_DIR/$abi"
    rm -rf "$prefix" "$objdir"
    mkdir -p "$prefix/lib" "$inc/log" "$inc/private" "$inc/sys" "$inc/packagelistparser" "$inc/android" "$objdir"

    # PCRE2 static library via NDK CMake toolchain.
    local pcre_build="$BUILD_DIR/pcre2-$abi"
    rm -rf "$pcre_build"
    cmake -S "$SRC_DIR/pcre2" -B "$pcre_build" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="$abi" \
        -DANDROID_PLATFORM=android-24 \
        -DANDROID_STL=c++_static \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF \
        -DPCRE2_BUILD_PCRE2_8=ON \
        -DPCRE2_BUILD_PCRE2_16=OFF \
        -DPCRE2_BUILD_PCRE2_32=OFF \
        -DPCRE2_BUILD_PCRE2GREP=OFF \
        -DPCRE2_BUILD_TESTS=OFF \
        -DPCRE2_SUPPORT_JIT=OFF >/dev/null
    cmake --build "$pcre_build" --target pcre2-8-static -j"$(nproc)" >/dev/null
    local pcre_lib pcre_hdr
    pcre_lib="$(find "$pcre_build" -name 'libpcre2-8.a' -print -quit)"
    pcre_hdr="$(find "$pcre_build" -name 'pcre2.h' -print -quit)"
    [ -n "$pcre_lib" ] || die "PCRE2 static library not found for $abi"
    [ -n "$pcre_hdr" ] || die "generated pcre2.h not found for $abi"
    cp "$pcre_lib" "$prefix/lib/libpcre2-8.a"
    cp "$pcre_hdr" "$inc/pcre2.h"

    # Stage headers for the target and for main program compilation.
    cp -R "$SRC_DIR/selinux/include/." "$inc/"
    cp -R "$SRC_DIR/liblog/include/." "$inc/"
    cp "$SRC_DIR/plparser/include/packagelistparser/packagelistparser.h" "$inc/packagelistparser/"
    cp "$SRC_DIR/headers/private/android_filesystem_config.h" "$inc/private/"
    cp "$SRC_DIR/headers/sys/_system_properties.h" "$inc/sys/"

    local cflags=("${COMMON_CFLAGS[@]}" -I"$inc" -I"$SRC_DIR/selinux/include" -I"$SRC_DIR/selinux/src")
    local objs=()
    for s in "${SELINUX_SRCS[@]}"; do
        local obj="$objdir/$(printf '%s' "$s" | tr '/' '_').o"
        "$CC" "${cflags[@]}" -c "$SRC_DIR/selinux/$s" -o "$obj"
        objs+=("$obj")
    done
    "$TOOLCHAIN/bin/llvm-ar" rcs "$prefix/lib/libselinux.a" "${objs[@]}"

    "$CXX" -std=c++17 -O2 -fPIC -fstack-protector-strong -DANDROID \
        -I"$inc" -c "$SRC_DIR/plparser/packagelistparser.cpp" -o "$objdir/packagelistparser.o"
    "$TOOLCHAIN/bin/llvm-ar" rcs "$prefix/lib/libpackagelistparser.a" "$objdir/packagelistparser.o"

    local defined
    defined="$("$TOOLCHAIN/bin/llvm-nm" -g --defined-only "$prefix/lib/libselinux.a")"
    for sym in selinux_android_setcontext setcon getcon freecon; do
        printf '%s\n' "$defined" | grep -q " [A-Za-z] ${sym}\$" || die "$abi: symbol $sym missing from libselinux.a"
    done
    log "$abi done: $(ls "$prefix/lib" | tr '\n' ' ')"
}

for abi in $ABIS; do
    build_abi "$abi"
done
log "all ABIs built under $OUT_ROOT"
