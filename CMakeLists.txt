cmake_minimum_required(VERSION 3.25)
project(retwilight CXX)

if (NOT DEFINED CMAKE_BUILD_TYPE AND NOT DEFINED ENV{CMAKE_BUILD_TYPE})
    set(CMAKE_BUILD_TYPE "RelWithDebInfo" CACHE STRING "Build type")
endif ()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Dusklight release to build against; -DDUSKLIGHT_DIR= uses an existing checkout instead.
if (NOT DUSKLIGHT_VERSION)
    set(DUSKLIGHT_VERSION "v2.0.0")
endif ()
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FetchDusklight.cmake")
add_subdirectory("${DUSKLIGHT_DIR}/sdk" dusk-sdk EXCLUDE_FROM_ALL)

add_mod(retwilight
    FEATURES game webgpu
    SOURCES  src/mod.cpp
    MOD_JSON mod.json
    RES_DIR  res
)

target_include_directories(retwilight PRIVATE "${DUSKLIGHT_DIR}/src")
