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
    SOURCES  src/mod.cpp src/dl.cpp
    MOD_JSON mod.json
    RES_DIR  res
)

# Vulkan headers for the RT cores mode; the library itself is loaded at runtime.
if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(FetchContent)
    FetchContent_Declare(vulkan_headers
        GIT_REPOSITORY https://github.com/KhronosGroup/Vulkan-Headers.git
        GIT_TAG v1.3.290
        GIT_SHALLOW TRUE
        SOURCE_SUBDIR none)
    FetchContent_MakeAvailable(vulkan_headers)
    target_include_directories(retwilight PRIVATE "${vulkan_headers_SOURCE_DIR}/include")
endif ()
