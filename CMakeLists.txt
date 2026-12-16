cmake_minimum_required(VERSION 3.22)
project(runasx C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)

add_compile_options(-Wall -Wextra -Wno-unused-parameter)

add_executable(runasx src/main.c)

# libselinux static library is prebuilt per ABI; see scripts/build_libselinux.sh.
set(SELINUX_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/prebuilt/selinux/${ANDROID_ABI}")
if(NOT EXISTS "${SELINUX_ROOT}/lib/libselinux.a")
    message(FATAL_ERROR
        "缺少 ${ANDROID_ABI} 的静态库: ${SELINUX_ROOT}/lib/libselinux.a\n"
        "请先运行: scripts/build_libselinux.sh ${ANDROID_ABI}")
endif()

set_target_properties(runasx PROPERTIES OUTPUT_NAME "runasx-${ANDROID_ABI}")

target_include_directories(runasx PRIVATE "${SELINUX_ROOT}/include")

add_library(libselinux_static STATIC IMPORTED GLOBAL)
set_target_properties(libselinux_static PROPERTIES
    IMPORTED_LOCATION "${SELINUX_ROOT}/lib/libselinux.a")
# libselinux Android extensions call __android_log_* from liblog. The C++
# packagelistparser helper also needs the C++ ABI and unwind runtime.
target_link_libraries(runasx PRIVATE libselinux_static log c++_static c++abi unwind)
