cmake_minimum_required(VERSION 3.25)
project(retwilight CXX)

set(DUSK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../dusklight-src" CACHE PATH "Dusklight v2.0.0 source")
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
add_subdirectory("${DUSK_DIR}/sdk" dusk-sdk EXCLUDE_FROM_ALL)

add_mod(retwilight
    FEATURES game webgpu
    SOURCES  src/mod.cpp
    MOD_JSON mod.json
    RES_DIR  res
)

# Frame interpolation interface, so strands follow the pose the game actually draws.
target_include_directories(retwilight PRIVATE "${DUSK_DIR}/src")
