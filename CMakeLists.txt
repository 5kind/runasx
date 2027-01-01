cmake_minimum_required(VERSION 3.22)
project(runasx C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "runasx must be built with the Android NDK toolchain")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(RUNASX_PREBUILT "${CMAKE_SOURCE_DIR}/prebuilt/selinux/${ANDROID_ABI}")
set(RUNASX_LIB_DIR "${RUNASX_PREBUILT}/lib")
set(RUNASX_INCLUDE_DIR "${RUNASX_PREBUILT}/include")

foreach(f
        "${RUNASX_LIB_DIR}/libselinux.a"
        "${RUNASX_LIB_DIR}/libpackagelistparser.a"
        "${RUNASX_LIB_DIR}/libpcre2-8.a")
    if(NOT EXISTS "${f}")
        message(FATAL_ERROR "Missing prebuilt library: ${f}. Run scripts/build_libselinux.sh first.")
    endif()
endforeach()

add_executable(runasx
    src/main.c
    src/util.c
    src/packages.c
    src/groups.c
    src/aid.c
    src/identity.c
    src/cli.c
    src/envplan.c
    src/exec.c
    src/report.c
    src/compat.c
)

target_include_directories(runasx PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${RUNASX_INCLUDE_DIR}"
)

target_compile_definitions(runasx PRIVATE _GNU_SOURCE)
target_compile_options(runasx PRIVATE -Wall -Wextra -O2)

target_link_directories(runasx PRIVATE "${RUNASX_LIB_DIR}")
target_link_libraries(runasx PRIVATE
    "${RUNASX_LIB_DIR}/libselinux.a"
    "${RUNASX_LIB_DIR}/libpackagelistparser.a"
    "${RUNASX_LIB_DIR}/libpcre2-8.a"
    log
    dl
    m
)

set_target_properties(runasx PROPERTIES LINKER_LANGUAGE CXX)
target_link_options(runasx PRIVATE "-Wl,--wrap=setcon")
