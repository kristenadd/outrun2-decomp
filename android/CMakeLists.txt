# Android port (android/): the Arcade1Up Ridge Racer cabinet first (MT8168, 32-bit
# armeabi-v7a, Mali-G52), any Android device later. The game is the PS5 title's
# SDL application (ps5/source: SDL display / audio / input, the game entry) with
# Android paths; the renderer is the portable software D3D9 device for now.
#
# Built by Gradle (android/app/build.gradle) with the NDK's CMake; SDL2 comes from
# its source (OR2_SDL2_SOURCE, by default the one tools fetch for the iOS build).
cmake_minimum_required(VERSION 3.20)
project(OutRunAndroid LANGUAGES C CXX)
get_filename_component(OR2_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(OR2_SDL2_SOURCE "${OR2_ROOT}/build/dependency-sources/SDL2-2.32.10" CACHE PATH "SDL2 source tree")
if(NOT EXISTS "${OR2_SDL2_SOURCE}/CMakeLists.txt")
    message(FATAL_ERROR "SDL2 source not found at ${OR2_SDL2_SOURCE} (sh ios/tools/build-dependencies.sh fetches it)")
endif()
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
add_subdirectory("${OR2_SDL2_SOURCE}" sdl2 EXCLUDE_FROM_ALL)

# Ogg / Vorbis (the music, and the menus that wait for their preview track): compiled from the
# sources the iOS dependency script fetches (OR2_OGG_SOURCE / OR2_VORBIS_SOURCE).
set(OR2_OGG_SOURCE "${OR2_ROOT}/build/dependency-sources/libogg-1.3.5" CACHE PATH "libogg source tree")
set(OR2_VORBIS_SOURCE "${OR2_ROOT}/build/dependency-sources/libvorbis-1.3.7" CACHE PATH "libvorbis source tree")
set(OR2_OGG_CONFIG "${CMAKE_CURRENT_BINARY_DIR}/ogg-config/ogg/config_types.h")
file(WRITE "${OR2_OGG_CONFIG}.new" "#ifndef __CONFIG_TYPES_H__\n#define __CONFIG_TYPES_H__\n#include <stdint.h>\n"
    "typedef int16_t ogg_int16_t;typedef uint16_t ogg_uint16_t;typedef int32_t ogg_int32_t;typedef uint32_t ogg_uint32_t;\n"
    "typedef int64_t ogg_int64_t;typedef uint64_t ogg_uint64_t;\n#endif\n")
configure_file("${OR2_OGG_CONFIG}.new" "${OR2_OGG_CONFIG}" COPYONLY)
file(GLOB OR2_VORBIS_LIB "${OR2_VORBIS_SOURCE}/lib/*.c")
list(FILTER OR2_VORBIS_LIB EXCLUDE REGEX "/(barkmel|psytune|tone|vorbisenc)\\.c$")
add_library(or2_vorbis STATIC "${OR2_OGG_SOURCE}/src/bitwise.c" "${OR2_OGG_SOURCE}/src/framing.c" ${OR2_VORBIS_LIB})
target_include_directories(or2_vorbis PUBLIC "${OR2_OGG_SOURCE}/include" "${OR2_VORBIS_SOURCE}/include" "${CMAKE_CURRENT_BINARY_DIR}/ogg-config"
    PRIVATE "${OR2_VORBIS_SOURCE}/lib")
target_compile_options(or2_vorbis PRIVATE -O2 -w)

# Tuned for the cabinet's Cortex-A53 on 32-bit builds: ARM (not Thumb) code and its divide / NEONv4
# instructions. Floating point stays strict (no contraction, no fast math): same results.
set(OR2_TUNE -O3 -fvisibility=hidden -fvisibility-inlines-hidden)
if(ANDROID_ABI STREQUAL "armeabi-v7a")
    list(APPEND OR2_TUNE -marm -mcpu=cortex-a53)
endif()
# Profile-guided optimisation: android/pgo/cabinet.profdata, recorded in races on the cabinet
# (android/tools/record-pgo.sh), tells the compiler which code is hot. Speed only, same results.
# File-local functions are named by their file name alone, not this checkout's path.
set(OR2_PGO_NAMES "SHELL:-mllvm -static-func-full-module-prefix=false")
option(OR2_PGO_RECORD "Instrumented build that records the profile" OFF)
set(OR2_PGO_DATA "${CMAKE_CURRENT_SOURCE_DIR}/pgo/cabinet.profdata")
if(OR2_PGO_RECORD)
    set(OR2_PGO_FLAGS -fprofile-generate ${OR2_PGO_NAMES})
elseif(ANDROID_ABI STREQUAL "armeabi-v7a" AND EXISTS "${OR2_PGO_DATA}")
    set(OR2_PGO_FLAGS "-fprofile-use=${OR2_PGO_DATA}" ${OR2_PGO_NAMES} -Wno-profile-instr-out-of-date -Wno-profile-instr-unprofiled -Wno-backend-plugin)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${OR2_PGO_DATA}")
endif()

find_package(ZLIB REQUIRED)
file(GLOB OR2_ENGINE_SOURCES CONFIGURE_DEPENDS "${OR2_ROOT}/src/driving/*.cpp" "${OR2_ROOT}/src/platform/*.cpp" "${OR2_ROOT}/src/system/*.cpp" "${OR2_ROOT}/src/runtime/*.cpp" "${OR2_ROOT}/src/enhancements/*.cpp")
add_library(outrun_android_engine STATIC ${OR2_ENGINE_SOURCES} "${OR2_ROOT}/src/asset_views.cpp" "${OR2_ROOT}/src/pc_pmt.cpp" "${OR2_ROOT}/src/ports/pecompact_memory.cpp")
target_include_directories(outrun_android_engine PUBLIC "${OR2_ROOT}/src")
target_compile_definitions(outrun_android_engine PUBLIC OR2_X87_FAST=1 OR2_ANDROID=1 OR2_HAVE_VORBIS=1)
target_compile_options(outrun_android_engine PRIVATE ${OR2_TUNE} ${OR2_PGO_FLAGS} -ffp-contract=off -fno-fast-math -Wall -Wno-unused-parameter)
target_link_libraries(outrun_android_engine PUBLIC ZLIB::ZLIB or2_vorbis)
# FFmpeg (the Bink intro / title movies): android/tools/build-ffmpeg.sh builds it into
# build/android-dependencies/<abi>. Without it the movies are skipped (black behind the title).
set(OR2_FFMPEG_ROOT "${OR2_ROOT}/build/android-dependencies/${ANDROID_ABI}" CACHE PATH "FFmpeg built by android/tools/build-ffmpeg.sh")
if(EXISTS "${OR2_FFMPEG_ROOT}/lib/libavformat.a")
    target_include_directories(outrun_android_engine PUBLIC "${OR2_FFMPEG_ROOT}/include")
    target_compile_definitions(outrun_android_engine PUBLIC OUTRUN_WITH_FFMPEG=1)
    foreach(lib avformat avcodec swscale swresample avutil)
        target_link_libraries(outrun_android_engine PUBLIC "${OR2_FFMPEG_ROOT}/lib/lib${lib}.a")
    endforeach()
    target_link_libraries(outrun_android_engine PUBLIC m)
    message(STATUS "FFmpeg: ${OR2_FFMPEG_ROOT}")
else()
    message(STATUS "FFmpeg not found in ${OR2_FFMPEG_ROOT}: no movies (sh android/tools/build-ffmpeg.sh)")
endif()

# SDLActivity loads libmain.so and calls SDL_main.
add_library(main SHARED
    "${OR2_ROOT}/ps5/source/main.cpp" "${OR2_ROOT}/ps5/source/platform_api.cpp" "${OR2_ROOT}/ps5/source/renderer.cpp"
    "${OR2_ROOT}/ps5/source/sdl_backend.cpp" "${OR2_ROOT}/ps5/source/audio.cpp" "${OR2_ROOT}/ps5/source/setup_display.cpp"
    "${OR2_ROOT}/src/input/dual_sense.cpp" "${OR2_ROOT}/src/input/runtime_adapter.cpp" source/android_main.cpp)
set_source_files_properties("${OR2_ROOT}/ps5/source/main.cpp" PROPERTIES COMPILE_DEFINITIONS "main=or2_android_main")
# Renderer: OpenGL ES 3.2 (the PS5 title's GL D3D9 device, ported: OR2_GLES); -DOR2_ANDROID_SOFTWARE=ON keeps the CPU one.
option(OR2_ANDROID_SOFTWARE "Software D3D9 renderer instead of GLES 3.2" OFF)
if(NOT OR2_ANDROID_SOFTWARE)
    find_package(Python3 COMPONENTS Interpreter REQUIRED)
    set(OR2_GL_HEADER "${CMAKE_CURRENT_BINARY_DIR}/generated/pc_gl_shaders.hpp")
    add_custom_command(OUTPUT "${OR2_GL_HEADER}" COMMAND "${Python3_EXECUTABLE}" "${OR2_ROOT}/tools/embed_ps5_shaders.py" "${OR2_GL_HEADER}"
        DEPENDS "${OR2_ROOT}/tools/embed_ps5_shaders.py" "${OR2_ROOT}/ps5/shaders/pc_ffp_fsh.glsl" "${OR2_ROOT}/ps5/shaders/pc_ps11_uber_fsh.glsl" "${OR2_ROOT}/ps5/shaders/pc_ps14_uber_fsh.glsl" "${OR2_ROOT}/switch/shaders/pc_vs_uber_vsh.glsl")
    target_sources(main PRIVATE "${OR2_ROOT}/ps5/source/gl_api.cpp" "${OR2_ROOT}/ps5/source/gl_display.cpp" "${OR2_ROOT}/ps5/source/gl_d3d9.cpp"
        "${OR2_ROOT}/ps5/source/gl_stream.cpp" "${OR2_GL_HEADER}")
    target_include_directories(main PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    # OR2_GL_THREADED: GL on its own render thread (gl_stream.hpp; OR2_GL_THREAD=0 at run time keeps one thread).
    target_compile_definitions(main PRIVATE OR2_PS5_OPENGL=1 OR2_GLES=1 OR2_GL_THREADED=1)
    target_link_libraries(main PRIVATE GLESv3 EGL)
endif()
target_include_directories(main PRIVATE "${OR2_ROOT}/ps5/source")
target_compile_options(main PRIVATE ${OR2_TUNE} ${OR2_PGO_FLAGS} -ffp-contract=off -fno-fast-math -Wall -Wno-unused-parameter)
target_link_libraries(main PRIVATE outrun_android_engine SDL2::SDL2 SDL2::SDL2main log android)
# Calls inside libmain.so go straight to their function, not through its jump table.
target_link_options(main PRIVATE -Wl,-Bsymbolic -Wl,--gc-sections)
if(OR2_PGO_RECORD)
    target_compile_definitions(main PRIVATE OR2_PGO_RECORD=1)
    target_link_options(main PRIVATE -fprofile-generate)
endif()
# The machine-translated files are huge and mostly cold: never instrumented.
set_source_files_properties("${OR2_ROOT}/src/platform/bulk_tr.cpp" "${OR2_ROOT}/src/platform/pc_network_tr.cpp" "${OR2_ROOT}/src/platform/race_network_cars_tr.cpp"
    PROPERTIES COMPILE_OPTIONS "$<$<BOOL:${OR2_PGO_RECORD}>:-fno-profile-generate>")
