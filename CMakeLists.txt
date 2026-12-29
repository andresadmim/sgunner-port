cmake_minimum_required(VERSION 3.20)
project(sgunner_port VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(SGUNNER_BIN_DIR ${CMAKE_SOURCE_DIR}/build/bin)
foreach(config IN ITEMS "" _DEBUG _RELEASE _RELWITHDEBINFO _MINSIZEREL)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY${config} ${SGUNNER_BIN_DIR})
endforeach()

if(MSVC)
    add_compile_options(/W3 /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
endif()

# Reuse the SDL3 3.4.20 source tarball from ../build/downloads/sdl3-source if available
set(SGUNNER_SDL_VERSION 3.4.20)
set(SGUNNER_SDL_SHA256 f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f)
set(SGUNNER_SDL_ARCHIVE SDL3-${SGUNNER_SDL_VERSION}.tar.gz)
set(SGUNNER_SDL_URL
    https://github.com/libsdl-org/SDL/releases/download/release-${SGUNNER_SDL_VERSION}/${SGUNNER_SDL_ARCHIVE})

if(EXISTS ${CMAKE_SOURCE_DIR}/build/downloads/sdl3-source/${SGUNNER_SDL_ARCHIVE})
    set(SGUNNER_SDL_URL ${CMAKE_SOURCE_DIR}/build/downloads/sdl3-source/${SGUNNER_SDL_ARCHIVE})
elseif(EXISTS ${CMAKE_SOURCE_DIR}/../build/downloads/sdl3-source/${SGUNNER_SDL_ARCHIVE})
    set(SGUNNER_SDL_URL ${CMAKE_SOURCE_DIR}/../build/downloads/sdl3-source/${SGUNNER_SDL_ARCHIVE})
endif()

include(FetchContent)
FetchContent_Declare(SDL3 URL ${SGUNNER_SDL_URL} URL_HASH SHA256=${SGUNNER_SDL_SHA256})
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(SDL3)

# Core runtime: ZIP/ROM loader, Namco System 2 hardware (68k master+slave, 6809 sound,
# HD63705 MCU, C148/C116/C123/C355/C140/YM2151), and the Steel Gunner machine glue
add_library(sgunner_runtime STATIC
    runtime/src/inflate.c
    runtime/src/rom_set.c
    runtime/src/machine.c
    runtime/src/video.c
    runtime/src/sound.c
    runtime/src/c140.c
    runtime/src/ym2151.c
    runtime/src/cpu6809.c
    runtime/src/m6805.c
    runtime/src/m68k_glue.c
    runtime/third_party/musashi/m68kcpu.c
    runtime/third_party/musashi/m68kdasm.c
    runtime/third_party/musashi/m68kops.c
    runtime/third_party/musashi/softfloat/softfloat.c
)
target_include_directories(sgunner_runtime PUBLIC
    runtime/include
    runtime/third_party/musashi
    runtime/third_party/musashi/softfloat
)
if(NOT MSVC)
    target_link_libraries(sgunner_runtime PUBLIC m)
endif()

# CLI tool: inspect sgunner.zip, verify ROM CRCs, run headless frames
add_executable(sgunner_inspect
    tools/sgunner_inspect.c
)
target_link_libraries(sgunner_inspect PRIVATE sgunner_runtime)

# SDL3 native port: runs the whole board, audio, gamepads, CRT filter & light-gun input
add_executable(sgunner_port WIN32
    ports/sdl/main.c
)
target_link_libraries(sgunner_port PRIVATE sgunner_runtime SDL3::SDL3-static)
if(NOT MSVC)
    target_link_libraries(sgunner_port PRIVATE m)
endif()
set_target_properties(sgunner_port PROPERTIES OUTPUT_NAME "SteelGunner")
