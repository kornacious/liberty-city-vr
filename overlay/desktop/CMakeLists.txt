cmake_minimum_required(VERSION 3.22.1)
get_filename_component(LIBERTYVR_OVERLAY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyVersion.cmake")
libertyvr_load_version()
project(LibertyVRDesktop VERSION ${LIBERTYVR_VERSION_NUMERIC} LANGUAGES C CXX)
include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyBuildOptions.cmake")
libertyvr_configure_compiler_cache()
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8 OR (NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    message(FATAL_ERROR "This bring-up target requires Windows or Linux x64.")
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
option(LIBERTYVR_DEV_TOOLS "Compile renderer diagnostics" OFF)
option(LIBERTYVR_BUILD_RENDER_DEBUG "Build desktop renderer debug viewer executable" ON)
option(LIBERTYVR_BUILD_VEHICLE_EDITOR "Build desktop vehicle placement editor executable" ON)
option(LIBERTYVR_BUILD_DEDICATED_SERVER "Build zero-game-data V3 dedicated server executable" ON)
option(LIBERTYVR_BUILD_FLAT_CLIENT "Build non-VR flatscreen multiplayer testing client executable" ON)
option(LIBERTYVR_PORTABLE_SETUP "Build the portable PCVR Setup payload (user/configs routing, omit dev-only tools)" OFF)
option(LIBERTYVR_STRIP_RELEASE_DEBUG "Split DWARF debug info out of Linux Release/MinSizeRel binaries into separate .debug files" ON)
option(LIBERTYVR_GPU_TESTS "Run offscreen tests requiring a working Vulkan GPU" OFF)
option(LIBERTYVR_AUDIO_TESTS "Run additional SDL platform test requiring an audio output device" OFF)
set(LIBERTYVR_RE3_ROOT "" CACHE PATH "Manager-assembled patched re3 tree for the experimental game")
set(LIBERTYVR_VEHICLE_EDITOR_DIR "${LIBERTYVR_OVERLAY_DIR}/../tools/vehicle-editor" CACHE PATH "Vehicle placement editor source directory")
set(LIBERTYVR_SERVER_MAP_MENU_TXD "" CACHE FILEPATH "Optional menu.txd used at build time to bake Classic wireframe map into libertyvr-server")
set(LIBERTYVR_SERVER_MAP_UL_DIR "" CACHE FILEPATH "Optional Upstate Liberty ul.dir used at build time to bake Upstate wireframe map into libertyvr-server")
set(LIBERTYVR_SERVER_MAP_UL_IMG "" CACHE FILEPATH "Optional Upstate Liberty ul.img used at build time to bake Upstate wireframe map into libertyvr-server")

set(_lcvr_enable_render_debug OFF)
if(LIBERTYVR_BUILD_RENDER_DEBUG AND NOT LIBERTYVR_PORTABLE_SETUP)
    set(_lcvr_enable_render_debug ON)
endif()
set(_lcvr_enable_vehicle_editor OFF)
if(LIBERTYVR_BUILD_VEHICLE_EDITOR AND NOT LIBERTYVR_PORTABLE_SETUP AND EXISTS "${LIBERTYVR_VEHICLE_EDITOR_DIR}/main.cpp")
    set(_lcvr_enable_vehicle_editor ON)
endif()

find_program(LIBERTYVR_OBJCOPY NAMES llvm-objcopy objcopy)
function(libertyvr_split_linux_release_debug TARGET_NAME)
    if(WIN32 OR NOT LIBERTYVR_STRIP_RELEASE_DEBUG OR NOT LIBERTYVR_OBJCOPY)
        return()
    endif()
    string(TOUPPER "${CMAKE_BUILD_TYPE}" _bt)
    if(_bt STREQUAL "RELEASE" OR _bt STREQUAL "MINSIZEREL")
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND "${LIBERTYVR_OBJCOPY}" --only-keep-debug "$<TARGET_FILE:${TARGET_NAME}>" "$<TARGET_FILE:${TARGET_NAME}>.debug"
            COMMAND "${LIBERTYVR_OBJCOPY}" --strip-debug "$<TARGET_FILE:${TARGET_NAME}>"
            COMMAND "${LIBERTYVR_OBJCOPY}" --add-gnu-debuglink="$<TARGET_FILE:${TARGET_NAME}>.debug" "$<TARGET_FILE:${TARGET_NAME}>"
            COMMENT "Splitting debug symbols for ${TARGET_NAME}")
    endif()
endfunction()

find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)
set(LIBERTYVR_DESKTOP_PREFIX "" CACHE PATH "Pinned SDL3/FFmpeg installation prefix")
if(LIBERTYVR_DESKTOP_PREFIX)
  list(PREPEND CMAKE_PREFIX_PATH "${LIBERTYVR_DESKTOP_PREFIX}")
endif()
find_package(SDL3 3.4.16 EXACT REQUIRED CONFIG)
add_library(libertyvr-media INTERFACE)
find_path(FFMPEG_INCLUDE_DIR libavformat/avformat.h HINTS "${LIBERTYVR_DESKTOP_PREFIX}/include" REQUIRED)
target_include_directories(libertyvr-media INTERFACE "${FFMPEG_INCLUDE_DIR}")
foreach(component avformat avcodec avutil swresample)
  find_library(FFMPEG_${component} NAMES ${component} HINTS "${LIBERTYVR_DESKTOP_PREFIX}/lib" "${LIBERTYVR_DESKTOP_PREFIX}/bin" REQUIRED)
  target_link_libraries(libertyvr-media INTERFACE "${FFMPEG_${component}}")
endforeach()
set(CMAKE_INSTALL_RPATH "$ORIGIN")
set(CMAKE_BUILD_RPATH "$ORIGIN;${LIBERTYVR_DESKTOP_PREFIX}/lib")
find_package(OpenXR QUIET CONFIG)
if(NOT TARGET OpenXR::openxr_loader)
    # Source contains generated loader files; Python is not required.
    # FETCHCONTENT_SOURCE_DIR_OPENXR_SDK supports an existing offline checkout.
    include(FetchContent)
    set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
    set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
    set(BUILD_LOADER ON CACHE BOOL "" FORCE)
    set(DYNAMIC_LOADER ON CACHE BOOL "" FORCE)
    FetchContent_Declare(openxr_sdk
        URL https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.58.zip
        URL_HASH SHA256=43d75ce00e31be8f662b58e8c74af8c04156bcaa7acbfc19112aa2880f3a3669)
    FetchContent_MakeAvailable(openxr_sdk)
    if(MINGW AND TARGET openxr_loader)
        set_target_properties(openxr_loader PROPERTIES PREFIX "")
        get_target_property(_oxr_link_flags openxr_loader LINK_FLAGS)
        if(_oxr_link_flags)
            string(REGEX REPLACE "-Wl,--version-script=[^ ]+" "" _oxr_link_flags "${_oxr_link_flags}")
            set_target_properties(openxr_loader PROPERTIES LINK_FLAGS "${_oxr_link_flags}")
        endif()
    endif()
endif()
set(LIBRW_DIR "${LIBERTYVR_OVERLAY_DIR}/../librw" CACHE PATH "Bundled librw source")
if(NOT EXISTS "${LIBRW_DIR}/rw.h")
    # Also support a manager-assembled source tree.
    set(LIBRW_DIR "${LIBERTYVR_OVERLAY_DIR}/vendor/librw")
endif()
include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyVulkan.cmake")
include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyNet.cmake")
set(SHADER_OUTPUTS "")
foreach(shader "mirror.vert" "mirror.frag" "desktop_ui.vert" "desktop_ui.frag" "desktop_overlay.frag")
    get_filename_component(stage "${shader}" LAST_EXT)
    if(stage STREQUAL ".vert")
        set(stage vertex)
    else()
        set(stage fragment)
    endif()
    string(REPLACE "." "_" symbol "${shader}")
    if(symbol MATCHES "^mirror")
        set(symbol "desktop_${symbol}")
    endif()
    compile_shader("${CMAKE_CURRENT_SOURCE_DIR}/shaders/${shader}" ${stage} ${symbol}
        "${SPIRV_OUT_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
endforeach()
add_custom_target(desktop_shaders DEPENDS ${SHADER_OUTPUTS})
set(DESKTOP_IMGUI "${LIBRW_DIR}/skeleton/imgui")
libertyvr_apply_build_options(librw)
if(MINGW AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(librw PRIVATE -g -gcodeview)
    target_compile_options(libertyvr-net PRIVATE -g -gcodeview)
endif()

# Shared variant-independent runtime library (librw + desktop SDL/Vulkan/audio/ImGui + libertyvr-net)
# linked by libertyvr-engine-classic, libertyvr-engine-upstate, libertyvr-server, and libertyvr-pcvr.
add_library(libertyvr-common SHARED
    DesktopCheckpoint.cpp DesktopWindow.cpp DesktopGpu.cpp DesktopAudio.cpp
    "${DESKTOP_IMGUI}/imgui.cpp" "${DESKTOP_IMGUI}/imgui_draw.cpp" "${DESKTOP_IMGUI}/imgui_demo.cpp")
add_dependencies(libertyvr-common desktop_shaders librw libertyvr-net)
set_target_properties(libertyvr-common PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET default)
target_include_directories(libertyvr-common
    PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${LIBERTYVR_OVERLAY_DIR}/src/xr"
        "${LIBERTYVR_OVERLAY_DIR}/src/core"
        "${LIBRW_DIR}"
        "${LIBRW_DIR}/src"
        "${LIBERTYVR_OVERLAY_DIR}/src/net"
        "${LIBERTYVR_OVERLAY_DIR}/vendor/enet-1.3.18/include"
        "${LIBERTYVR_OVERLAY_DIR}/vendor/monocypher-4.0.2/src"
        "${LIBERTYVR_OVERLAY_DIR}/src/control"
    PRIVATE
        "${DESKTOP_IMGUI}"
        "${SPIRV_OUT_DIR}"
        "${LIBERTYVR_OVERLAY_DIR}/src/audio"
        "${LIBERTYVR_OVERLAY_DIR}/android/app/src/main/cpp")
target_compile_definitions(libertyvr-common
    PUBLIC RW_VULKAN LIBERTYVR_DEV_TOOLS=$<BOOL:${LIBERTYVR_DEV_TOOLS}>
    PRIVATE NOMINMAX)
target_link_libraries(libertyvr-common
    PRIVATE -Wl,--whole-archive $<TARGET_FILE:librw> $<TARGET_FILE:libertyvr-net> -Wl,--no-whole-archive
    PUBLIC Vulkan::Vulkan SDL3::SDL3 libertyvr-media Threads::Threads)
if(WIN32)
    target_link_libraries(libertyvr-common PUBLIC winhttp ws2_32 winmm)
endif()
if(MINGW)
    include(CheckLinkerFlag)
    check_linker_flag(CXX "-Wl,--exclude-libs,ALL" LIBERTYVR_LINKER_SUPPORTS_EXCLUDE_LIBS)
    target_link_options(libertyvr-common PRIVATE -Wl,--export-all-symbols)
    if(LIBERTYVR_LINKER_SUPPORTS_EXCLUDE_LIBS)
        target_link_options(libertyvr-common PRIVATE
            -Wl,--exclude-libs,libc++.a:libstdc++.a:libunwind.a:libgcc.a:libgcc_eh.a:libwinpthread.a:libpthread.a)
    endif()
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(libertyvr-common PRIVATE -g -gcodeview)
        target_link_options(libertyvr-common PRIVATE -Wl,--pdb=)
    endif()
else()
    target_compile_options(libertyvr-common PRIVATE -g)
    if(NOT LIBERTYVR_ASAN AND NOT LIBERTYVR_UBSAN)
        target_link_options(libertyvr-common PRIVATE -Wl,--no-undefined)
    endif()
endif()
libertyvr_apply_build_options(libertyvr-common)
libertyvr_split_linux_release_debug(libertyvr-common)

libertyvr_resolve_thin_lto(_lcvr_desktop_thin_lto)
message(STATUS "libertyvr: desktop build options (version=${LIBERTYVR_VERSION_NAME}/${LIBERTYVR_VERSION_CODE}, ThinLTO=${_lcvr_desktop_thin_lto}, ThinLTOCache=${LIBERTYVR_THIN_LTO_CACHE}, PCH=${LIBERTYVR_PCH}, Portable=${LIBERTYVR_PORTABLE_SETUP}, StripReleaseDebug=${LIBERTYVR_STRIP_RELEASE_DEBUG}, ASan=${LIBERTYVR_ASAN}, UBSan=${LIBERTYVR_UBSAN})")

if(LIBERTYVR_RE3_ROOT)
    set(RE3_ROOT "${LIBERTYVR_RE3_ROOT}")
    set(LIBERTYVR_APP_DIR "${LIBERTYVR_OVERLAY_DIR}/android/app/src/main/cpp")
    set(LIBERTYVR_SOURCES "")
    include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyGameSources.cmake")

    # Shared helper to configure common compile definitions, includes, flags, and options
    # for both OBJECT libraries and final engine targets.
    function(libertyvr_configure_desktop_engine_target TARGET_NAME)
        add_dependencies(${TARGET_NAME} libertyvr_shaders)
        target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}"
            "${LIBERTYVR_OVERLAY_DIR}/src/audio" "${LIBERTYVR_OVERLAY_DIR}/src/xr"
            "${LIBERTYVR_OVERLAY_DIR}/src/core" "${LIBERTYVR_APP_DIR}" "${SPIRV_OUT_DIR}" ${GAME_INCLUDES})
        target_compile_definitions(${TARGET_NAME} PRIVATE LIBRW RW_VULKAN GTA_VR_WEAPONS
            AUDIO_ANDROID LIBERTYVR_DESKTOP XR_USE_GRAPHICS_API_VULKAN
            LIBERTYVR_ENABLE_UPDATE_CHECK=1
            LIBERTYVR_SHARED_ENGINE=1
            LIBERTYVR_DEV_TOOLS=$<BOOL:${LIBERTYVR_DEV_TOOLS}>
            LIBERTYVR_VEHICLE_CAPTURE=0 CMAKE_NO_AUTOLINK NOMINMAX WIN32_LEAN_AND_MEAN)
        if(LIBERTYVR_PORTABLE_SETUP)
            target_compile_definitions(${TARGET_NAME} PRIVATE LIBERTYVR_PORTABLE_ENGINE=1)
        endif()
        libertyvr_apply_version_definitions(${TARGET_NAME})
        if(WIN32)
            target_compile_definitions(${TARGET_NAME} PRIVATE WITHWINDOWS)
        endif()
        if(MINGW)
            target_compile_options(${TARGET_NAME} PRIVATE
                "$<$<COMPILE_LANGUAGE:CXX>:-include;${LIBERTYVR_OVERLAY_DIR}/windows/compat/MinGwCompat.h>"
                -g -Wno-invalid-offsetof)
            if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                target_compile_options(${TARGET_NAME} PRIVATE -gcodeview)
            endif()
        else()
            target_compile_options(${TARGET_NAME} PRIVATE -g -Wno-invalid-offsetof)
        endif()
        libertyvr_apply_build_options(${TARGET_NAME})
    endfunction()

    # OpenXR Vulkan session does not depend on LCVR_UPSTATE_ENGINE;
    # compile it once and share across libertyvr-engine-classic and libertyvr-engine-upstate.
    add_library(libertyvr-xr-session-objects OBJECT
        "${LIBERTYVR_APP_DIR}/xr_vulkan_session.cpp"
        "${LIBERTYVR_APP_DIR}/xr_vulkan_setup.cpp"
        "${LIBERTYVR_APP_DIR}/xr_vulkan_input.cpp")
    libertyvr_configure_desktop_engine_target(libertyvr-xr-session-objects)
    target_link_libraries(libertyvr-xr-session-objects PRIVATE libertyvr-common OpenXR::headers Vulkan::Vulkan)

    set(LIBERTYVR_DESKTOP_SHARED_SOURCES
        platform_desktop.cpp platform_native.cpp profile_posix.cpp
        renderdoc_desktop.cpp streaming_desktop.cpp DesktopGameInput.cpp
        ${LIBERTYVR_SOURCES})

    set(LIBERTYVR_ENGINE_EXTRA_SOURCES "")
    if(LIBERTYVR_BUILD_FLAT_CLIENT)
        list(APPEND LIBERTYVR_ENGINE_EXTRA_SOURCES flat_client_main.cpp FlatClientApp.cpp)
    endif()
    if(_lcvr_enable_render_debug)
        list(APPEND LIBERTYVR_ENGINE_EXTRA_SOURCES render_debug_main.cpp RenderDebugClient.cpp DebugWorld.cpp)
    endif()
    if(LIBERTYVR_BUILD_FLAT_CLIENT OR _lcvr_enable_render_debug)
        list(APPEND LIBERTYVR_ENGINE_EXTRA_SOURCES DebugVulkan.cpp)
    endif()

    # Unified engine shared libraries (classic + upstate) loaded by thin launchers
    # (libertyvr-game, libertyvr-flat-client, libertyvr-render-debug).
    set(engine_targets libertyvr-engine-classic libertyvr-engine-upstate)
    foreach(engine_target IN LISTS engine_targets)
        add_library(${engine_target} SHARED
            game_main.cpp
            "${LIBERTYVR_APP_DIR}/android_main.cpp"
            ${LIBERTYVR_DESKTOP_SHARED_SOURCES}
            ${LIBERTYVR_ENGINE_EXTRA_SOURCES}
            $<TARGET_OBJECTS:libertyvr-xr-session-objects>)
        set_target_properties(${engine_target} PROPERTIES PREFIX "" CXX_VISIBILITY_PRESET hidden)
        libertyvr_configure_desktop_engine_target(${engine_target})
        if(LIBERTYVR_BUILD_FLAT_CLIENT OR _lcvr_enable_render_debug)
            target_include_directories(${engine_target} PRIVATE "${DESKTOP_IMGUI}")
        endif()
        if(WIN32)
            target_link_libraries(${engine_target} PRIVATE dbghelp shell32)
        endif()
        if(MINGW)
            if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
                target_link_options(${engine_target} PRIVATE -Wl,--pdb=)
            endif()
            target_link_libraries(${engine_target} PRIVATE Threads::Threads)
        else()
            target_link_libraries(${engine_target} PRIVATE ${CMAKE_DL_LIBS} Threads::Threads)
            if(NOT LIBERTYVR_ASAN AND NOT LIBERTYVR_UBSAN)
                target_link_options(${engine_target} PRIVATE -Wl,--no-undefined)
            endif()
        endif()
        target_link_libraries(${engine_target} PRIVATE libertyvr-common OpenXR::openxr_loader)
        if(TARGET openxr_loader)
            add_custom_command(TARGET ${engine_target} POST_BUILD COMMAND ${CMAKE_COMMAND} -E
                copy_if_different $<TARGET_FILE:openxr_loader> $<TARGET_FILE_DIR:${engine_target}>)
        endif()
        if(engine_target STREQUAL "libertyvr-engine-upstate")
            target_compile_definitions(${engine_target} PRIVATE LCVR_UPSTATE_ENGINE=1)
        endif()
        libertyvr_apply_re3_pch(${engine_target} "${RE3_ROOT}")
        libertyvr_split_linux_release_debug(${engine_target})
    endforeach()

    # Helper for thin launcher executables (variant selection via mods/upstate-liberty.enabled
    # gated by pcvr-mod-capabilities.txt).
    function(libertyvr_add_thin_launcher TARGET_NAME SOURCE_FILE)
        add_executable(${TARGET_NAME} "${SOURCE_FILE}")
        add_dependencies(${TARGET_NAME} libertyvr-common libertyvr-engine-classic libertyvr-engine-upstate)
        target_include_directories(${TARGET_NAME} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
        target_compile_definitions(${TARGET_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        libertyvr_apply_version_definitions(${TARGET_NAME})
        libertyvr_apply_build_options(${TARGET_NAME})
        if(WIN32)
            target_link_libraries(${TARGET_NAME} PRIVATE shell32)
        else()
            target_link_libraries(${TARGET_NAME} PRIVATE ${CMAKE_DL_LIBS})
        endif()
        libertyvr_split_linux_release_debug(${TARGET_NAME})
    endfunction()

    libertyvr_add_thin_launcher(libertyvr-game portable_main.cpp)
    if(LIBERTYVR_BUILD_FLAT_CLIENT)
        libertyvr_add_thin_launcher(libertyvr-flat-client flat_client_launcher.cpp)
    endif()
    if(_lcvr_enable_render_debug)
        libertyvr_add_thin_launcher(libertyvr-render-debug render_debug_launcher.cpp)
    endif()

    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/pcvr-mod-capabilities.txt"
        "upstate-liberty/1\ntri-pack-iii/1\nportable-engine/1\n")
endif()

if(TARGET libertyvr-game)
    set(game_icon_dir "${CMAKE_CURRENT_SOURCE_DIR}/assets")
    configure_file("${game_icon_dir}/libertyvr-game.png" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/libertyvr-game.png" COPYONLY)
    install(FILES "${game_icon_dir}/libertyvr-game.png" DESTINATION .)
    if(WIN32)
        enable_language(RC)
        set(game_icon_resource "${game_icon_dir}/libertyvr-game.rc")
        set_source_files_properties("${game_icon_resource}" PROPERTIES OBJECT_DEPENDS "${game_icon_dir}/libertyvr-game.ico")
        target_sources(libertyvr-game PRIVATE "${game_icon_resource}")
    endif()
endif()

include(CTest)
if(NOT LIBERTYVR_PORTABLE_SETUP OR BUILD_TESTING)
    add_executable(libertyvr-pcvr main.cpp)
    target_compile_definitions(libertyvr-pcvr PRIVATE
        XR_USE_GRAPHICS_API_VULKAN NOMINMAX WIN32_LEAN_AND_MEAN)
    libertyvr_apply_version_definitions(libertyvr-pcvr)
    libertyvr_apply_build_options(libertyvr-pcvr)
    target_include_directories(libertyvr-pcvr PRIVATE "${LIBERTYVR_OVERLAY_DIR}/src/xr")
    target_link_libraries(libertyvr-pcvr PRIVATE libertyvr-common OpenXR::openxr_loader)
    libertyvr_split_linux_release_debug(libertyvr-pcvr)
    if(TARGET openxr_loader)
        add_custom_command(TARGET libertyvr-pcvr POST_BUILD COMMAND ${CMAKE_COMMAND} -E
            copy_if_different $<TARGET_FILE:openxr_loader> $<TARGET_FILE_DIR:libertyvr-pcvr>)
    endif()
    if(openxr_sdk_SOURCE_DIR)
        set(_notices "$<TARGET_FILE_DIR:libertyvr-pcvr>/openxr-notices")
        add_custom_command(TARGET libertyvr-pcvr POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${_notices}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${openxr_sdk_SOURCE_DIR}/LICENSE" "${openxr_sdk_SOURCE_DIR}/COPYING.adoc" "${_notices}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${openxr_sdk_SOURCE_DIR}/.reuse/dep5" "${_notices}/copyright-dep5"
            COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${openxr_sdk_SOURCE_DIR}/LICENSES" "${_notices}/LICENSES"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${openxr_sdk_SOURCE_DIR}/src/external/jsoncpp/LICENSE" "${_notices}/JsonCpp-LICENSE")
    endif()
endif()

if(LIBERTYVR_BUILD_DEDICATED_SERVER)
    # Build-time wireframe map generation: bakes compact vector coastlines (islands/bridges)
    # and road centerlines into a generated header so libertyvr-server needs zero game data
    # at runtime.
    set(_lcvr_wireframe_inc "${CMAKE_CURRENT_BINARY_DIR}/ServerWireframeMapData.inc")
    set(_lcvr_wireframe_menu_txd "${LIBERTYVR_SERVER_MAP_MENU_TXD}")
    if(NOT _lcvr_wireframe_menu_txd AND LIBERTYVR_RE3_ROOT AND EXISTS "${LIBERTYVR_RE3_ROOT}/gamefiles/models/menu.txd")
        set(_lcvr_wireframe_menu_txd "${LIBERTYVR_RE3_ROOT}/gamefiles/models/menu.txd")
    endif()
    set(_lcvr_wireframe_args --output "${_lcvr_wireframe_inc}")
    set(_lcvr_wireframe_deps "${CMAKE_CURRENT_SOURCE_DIR}/gen_server_wireframe_map.cpp")
    if(_lcvr_wireframe_menu_txd AND EXISTS "${_lcvr_wireframe_menu_txd}")
        list(APPEND _lcvr_wireframe_args --menu-txd "${_lcvr_wireframe_menu_txd}")
        list(APPEND _lcvr_wireframe_deps "${_lcvr_wireframe_menu_txd}")
    endif()
    if(LIBERTYVR_SERVER_MAP_UL_DIR AND LIBERTYVR_SERVER_MAP_UL_IMG AND
       EXISTS "${LIBERTYVR_SERVER_MAP_UL_DIR}" AND EXISTS "${LIBERTYVR_SERVER_MAP_UL_IMG}")
        list(APPEND _lcvr_wireframe_args --ul-dir "${LIBERTYVR_SERVER_MAP_UL_DIR}" --ul-img "${LIBERTYVR_SERVER_MAP_UL_IMG}")
        list(APPEND _lcvr_wireframe_deps "${LIBERTYVR_SERVER_MAP_UL_DIR}" "${LIBERTYVR_SERVER_MAP_UL_IMG}")
    endif()

    set(_lcvr_wireframe_gen_cmd "")
    # llvm-mingw-x64.cmake sets CMAKE_SYSTEM_NAME=Windows, which causes CMake to set
    # CMAKE_CROSSCOMPILING=TRUE even on a native Windows x64 host. Only treat it as
    # cross-compiling when host and target OS actually differ.
    if(NOT CMAKE_CROSSCOMPILING OR (CMAKE_HOST_WIN32 AND WIN32))
        add_executable(gen-server-wireframe-map gen_server_wireframe_map.cpp)
        target_compile_features(gen-server-wireframe-map PRIVATE cxx_std_17)
        if(NOT MSVC)
            target_compile_options(gen-server-wireframe-map PRIVATE -O2)
        endif()
        set(_lcvr_wireframe_gen_cmd gen-server-wireframe-map)
        list(APPEND _lcvr_wireframe_deps gen-server-wireframe-map)
    else()
        find_program(LIBERTYVR_HOST_CXX NAMES c++ g++ clang++)
        if(LIBERTYVR_HOST_CXX)
            set(_lcvr_wireframe_gen_bin "${CMAKE_CURRENT_BINARY_DIR}/gen-server-wireframe-map-host")
            add_custom_command(
                OUTPUT "${_lcvr_wireframe_gen_bin}"
                COMMAND "${LIBERTYVR_HOST_CXX}" -std=c++17 -O2
                    "${CMAKE_CURRENT_SOURCE_DIR}/gen_server_wireframe_map.cpp"
                    -o "${_lcvr_wireframe_gen_bin}"
                DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/gen_server_wireframe_map.cpp"
                COMMENT "Building host server wireframe map generator")
            set(_lcvr_wireframe_gen_cmd "${_lcvr_wireframe_gen_bin}")
            list(APPEND _lcvr_wireframe_deps "${_lcvr_wireframe_gen_bin}")
        endif()
    endif()

    if(_lcvr_wireframe_gen_cmd)
        add_custom_command(
            OUTPUT "${_lcvr_wireframe_inc}"
            COMMAND ${_lcvr_wireframe_gen_cmd} ${_lcvr_wireframe_args}
            DEPENDS ${_lcvr_wireframe_deps}
            COMMENT "Generating data-free server wireframe map header")
    else()
        message(STATUS "libertyvr: no host C++ compiler found during cross-compile; emitting empty server wireframe map header")
        file(WRITE "${_lcvr_wireframe_inc}"
            "// Fallback empty wireframe header\n#pragma once\n#include <cstdint>\n"
            "namespace ServerWireframeMap {\n"
            "struct MapPoint { int16_t x; int16_t y; };\n"
            "struct MapPolyline { uint32_t offset; uint16_t count; uint8_t closed; };\n"
            "struct MapDataset { const MapPoint *points; uint32_t pointCount; const MapPolyline *coastlines; uint32_t coastlineCount; const MapPolyline *roads; uint32_t roadCount; };\n"
            "inline constexpr bool kHasStockWireframe = false;\n"
            "inline constexpr MapDataset kStockWireframe{ nullptr, 0u, nullptr, 0u, nullptr, 0u };\n"
            "inline constexpr bool kHasUpstateWireframe = false;\n"
            "inline constexpr MapDataset kUpstateWireframe{ nullptr, 0u, nullptr, 0u, nullptr, 0u };\n"
            "}\n")
    endif()
    add_custom_target(server_wireframe_map DEPENDS "${_lcvr_wireframe_inc}")

    # Zero-re3, zero-game-data V3 dedicated server (supports both Classic and Upstate
    # via --engine / GUI selector / pcvr-mod-capabilities.txt auto-default).
    add_executable(libertyvr-server server_desktop_main.cpp ServerPanelApp.cpp)
    add_dependencies(libertyvr-server server_wireframe_map)
    target_compile_features(libertyvr-server PRIVATE cxx_std_17)
    target_include_directories(libertyvr-server PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}" "${DESKTOP_IMGUI}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
    target_link_libraries(libertyvr-server PRIVATE libertyvr-common Vulkan::Vulkan SDL3::SDL3 Threads::Threads)
    if(WIN32)
        target_link_libraries(libertyvr-server PRIVATE shell32)
    endif()
    libertyvr_apply_build_options(libertyvr-server)
    libertyvr_split_linux_release_debug(libertyvr-server)
endif()

if(_lcvr_enable_vehicle_editor)
    # Zero-re3 desktop Vehicle Placement Editor linking shared libertyvr-common (Vulkan librw + SDL3 + ImGui).
    add_executable(liberty-vehicle-editor
        "${LIBERTYVR_VEHICLE_EDITOR_DIR}/main.cpp"
        "${LIBERTYVR_VEHICLE_EDITOR_DIR}/EditorModel.cpp"
        "${LIBERTYVR_VEHICLE_EDITOR_DIR}/EditorRender.cpp"
        "${LIBERTYVR_VEHICLE_EDITOR_DIR}/EditorUi.cpp"
        "${DESKTOP_IMGUI}/ImGuizmo.cpp")
    target_compile_features(liberty-vehicle-editor PRIVATE cxx_std_17)
    target_include_directories(liberty-vehicle-editor PRIVATE
        "${LIBERTYVR_VEHICLE_EDITOR_DIR}"
        "${LIBERTYVR_OVERLAY_DIR}/src/vr"
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${LIBERTYVR_OVERLAY_DIR}/src/xr"
        "${LIBERTYVR_OVERLAY_DIR}/src/core"
        "${DESKTOP_IMGUI}")
    target_compile_definitions(liberty-vehicle-editor PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(liberty-vehicle-editor PRIVATE libertyvr-common OpenXR::headers Vulkan::Vulkan SDL3::SDL3 Threads::Threads)
    if(WIN32)
        target_link_libraries(liberty-vehicle-editor PRIVATE comdlg32)
        if(MINGW)
            enable_language(RC)
            set_source_files_properties("${LIBERTYVR_VEHICLE_EDITOR_DIR}/utf8.rc"
                PROPERTIES OBJECT_DEPENDS "${LIBERTYVR_VEHICLE_EDITOR_DIR}/utf8.manifest")
            target_sources(liberty-vehicle-editor PRIVATE "${LIBERTYVR_VEHICLE_EDITOR_DIR}/utf8.rc")
        endif()
    endif()
    libertyvr_apply_build_options(liberty-vehicle-editor)
    libertyvr_split_linux_release_debug(liberty-vehicle-editor)
endif()

if(BUILD_TESTING)
    add_executable(desktop-save-directory-tests tests/save_directory_tests.cpp)
    target_include_directories(desktop-save-directory-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/save")
    libertyvr_apply_build_options(desktop-save-directory-tests)
    add_test(NAME desktop-save-directory COMMAND desktop-save-directory-tests)
    add_executable(render-debug-core-tests tests/render_debug_tests.cpp)
    target_include_directories(render-debug-core-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core" "${LIBERTYVR_OVERLAY_DIR}/src/xr" "${LIBERTYVR_OVERLAY_DIR}/src/renderer")
    libertyvr_apply_build_options(render-debug-core-tests)
    add_test(NAME render-debug-core COMMAND render-debug-core-tests)
    add_executable(desktop-startup-tests tests/startup_tests.cpp)
    target_include_directories(desktop-startup-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
    if(WIN32)
        target_link_libraries(desktop-startup-tests PRIVATE shell32)
    else()
        target_link_libraries(desktop-startup-tests PRIVATE ${CMAKE_DL_LIBS})
    endif()
    libertyvr_apply_build_options(desktop-startup-tests)
    add_test(NAME desktop-startup COMMAND desktop-startup-tests)
endif()

install(TARGETS libertyvr-common RUNTIME DESTINATION . LIBRARY DESTINATION .)
if(TARGET libertyvr-game)
    install(TARGETS libertyvr-game libertyvr-engine-classic libertyvr-engine-upstate
        RUNTIME DESTINATION . LIBRARY DESTINATION .)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/pcvr-mod-capabilities.txt" DESTINATION .)
    if(TARGET libertyvr-flat-client)
        install(TARGETS libertyvr-flat-client RUNTIME DESTINATION .)
    endif()
    if(TARGET libertyvr-render-debug)
        install(TARGETS libertyvr-render-debug RUNTIME DESTINATION .)
        install(FILES RENDER_DEBUG.md render-debug-example.json DESTINATION render-debug-docs)
    endif()
endif()
if(TARGET libertyvr-server)
    install(TARGETS libertyvr-server RUNTIME DESTINATION .)
endif()
if(TARGET liberty-vehicle-editor)
    install(TARGETS liberty-vehicle-editor RUNTIME DESTINATION .)
    install(FILES "${DESKTOP_IMGUI}/LICENSE_imguizmo.txt" DESTINATION .)
endif()
if(NOT LIBERTYVR_PORTABLE_SETUP AND TARGET libertyvr-pcvr)
    install(TARGETS libertyvr-pcvr RUNTIME DESTINATION .)
endif()
if(TARGET openxr_loader)
    install(TARGETS openxr_loader RUNTIME DESTINATION . LIBRARY DESTINATION .)
endif()
if(openxr_sdk_SOURCE_DIR)
    install(FILES "${openxr_sdk_SOURCE_DIR}/LICENSE" "${openxr_sdk_SOURCE_DIR}/COPYING.adoc"
        DESTINATION openxr-notices)
    install(FILES "${openxr_sdk_SOURCE_DIR}/.reuse/dep5" DESTINATION openxr-notices RENAME copyright-dep5)
    install(DIRECTORY "${openxr_sdk_SOURCE_DIR}/LICENSES" DESTINATION openxr-notices)
    install(FILES "${openxr_sdk_SOURCE_DIR}/src/external/jsoncpp/LICENSE" DESTINATION openxr-notices RENAME JsonCpp-LICENSE)
endif()
install(FILES "${LIBRW_DIR}/LICENSE" DESTINATION . RENAME LIBRW_LICENSE.txt)
install(FILES "${DESKTOP_IMGUI}/LICENSE_imgui.txt" DESTINATION . RENAME IMGUI_LICENSE.txt)

if(BUILD_TESTING)
    add_executable(text-token-tests tests/text_token_tests.cpp)
    target_compile_features(text-token-tests PRIVATE cxx_std_17)
    target_compile_options(text-token-tests PRIVATE -UNDEBUG)
    target_include_directories(text-token-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
    libertyvr_apply_build_options(text-token-tests)
    add_test(NAME text-tokens COMMAND text-token-tests)
    add_executable(asset-variant-tests tests/asset_variant_tests.cpp)
    target_compile_features(asset-variant-tests PRIVATE cxx_std_17)
    target_include_directories(asset-variant-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
    libertyvr_apply_build_options(asset-variant-tests)
    add_test(NAME asset-variants COMMAND asset-variant-tests)
    add_executable(desktop-settings-path-tests tests/settings_path_tests.cpp)
    target_compile_features(desktop-settings-path-tests PRIVATE cxx_std_17)
    target_include_directories(desktop-settings-path-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core" "${LIBERTYVR_OVERLAY_DIR}/src/xr")
    libertyvr_apply_build_options(desktop-settings-path-tests)
    add_test(NAME desktop-settings-paths COMMAND desktop-settings-path-tests)
    add_executable(release-update-tests tests/release_update_tests.cpp)
    target_compile_features(release-update-tests PRIVATE cxx_std_17)
    target_include_directories(release-update-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/core")
    libertyvr_apply_build_options(release-update-tests)
    add_test(NAME release-update COMMAND release-update-tests)
    if(TARGET libertyvr-engine-upstate)
        add_executable(desktop-streaming-tests tests/streaming_tests.cpp streaming_desktop.cpp)
        target_compile_definitions(desktop-streaming-tests PRIVATE LIBRW RW_VULKAN)
        target_include_directories(desktop-streaming-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" ${GAME_INCLUDES} "${LIBERTYVR_OVERLAY_DIR}/src/core")
        target_link_libraries(desktop-streaming-tests PRIVATE libertyvr-common SDL3::SDL3 Threads::Threads)
        libertyvr_apply_build_options(desktop-streaming-tests)
        add_test(NAME desktop-streaming COMMAND desktop-streaming-tests)
        set_tests_properties(desktop-streaming PROPERTIES TIMEOUT 30)
        add_test(NAME pcvr-game-help COMMAND libertyvr-game --help)
        add_test(NAME pcvr-upstate-reject-package COMMAND libertyvr-game
            --check-upstate-archive
            --game-data "${CMAKE_CURRENT_BINARY_DIR}/missing-upstate-data"
            --user-data "${CMAKE_CURRENT_BINARY_DIR}/unused-upstate-user")
        set_tests_properties(pcvr-upstate-reject-package PROPERTIES WILL_FAIL TRUE)
        if(TARGET libertyvr-render-debug)
            add_test(NAME render-debug-help COMMAND libertyvr-render-debug --help)
        endif()
        if(TARGET libertyvr-server)
            add_test(NAME server-help COMMAND libertyvr-server --help)
            add_test(NAME server-selftest COMMAND libertyvr-server --self-test)
        endif()
        if(TARGET gen-server-wireframe-map)
            add_test(NAME server-wireframe-gen-selftest COMMAND gen-server-wireframe-map --self-test)
        endif()
        if(TARGET libertyvr-flat-client)
            add_test(NAME flat-client-help COMMAND libertyvr-flat-client --help)
        endif()
        if(TARGET liberty-vehicle-editor)
            add_test(NAME vehicle-editor-help COMMAND liberty-vehicle-editor --help)
        endif()
    endif()
    add_executable(desktop-audio-tests tests/audio_tests.cpp)
    target_include_directories(desktop-audio-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/audio" "${LIBERTYVR_OVERLAY_DIR}/android/app/src/main/cpp")
    target_link_libraries(desktop-audio-tests PRIVATE libertyvr-common)
    libertyvr_apply_build_options(desktop-audio-tests)
    add_test(NAME desktop-audio COMMAND desktop-audio-tests)
    set_tests_properties(desktop-audio PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=dummy" TIMEOUT 30)
    add_test(NAME desktop-audio-unavailable COMMAND desktop-audio-tests --unavailable)
    set_tests_properties(desktop-audio-unavailable PROPERTIES ENVIRONMENT "SDL_AUDIO_DRIVER=libertyvr-nonexistent-driver" TIMEOUT 30)
    if(LIBERTYVR_AUDIO_TESTS)
        add_test(NAME desktop-audio-output COMMAND desktop-audio-tests --hardware)
        set_tests_properties(desktop-audio-output PROPERTIES TIMEOUT 30)
    endif()
    add_executable(pcvr-core-tests tests/tests.cpp)
    target_include_directories(pcvr-core-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/xr"
        "${LIBRW_DIR}/src/vulkan")
    target_link_libraries(pcvr-core-tests PRIVATE Vulkan::Vulkan OpenXR::headers)
    libertyvr_apply_build_options(pcvr-core-tests)
    add_test(NAME pcvr-core COMMAND pcvr-core-tests)
    add_executable(vr-input-profiles-tests tests/vr_input_profiles_tests.cpp)
    target_compile_features(vr-input-profiles-tests PRIVATE cxx_std_17)
    target_compile_definitions(vr-input-profiles-tests PRIVATE NOMINMAX)
    target_include_directories(vr-input-profiles-tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${LIBERTYVR_OVERLAY_DIR}/src/xr")
    libertyvr_apply_build_options(vr-input-profiles-tests)
    add_test(NAME vr-input-profiles COMMAND vr-input-profiles-tests)
    add_test(NAME pcvr-cli-help COMMAND libertyvr-pcvr --help)
    add_test(NAME pcvr-cli-invalid COMMAND libertyvr-pcvr --invalid)
    set_tests_properties(pcvr-cli-invalid PROPERTIES WILL_FAIL TRUE)
    if(LIBERTYVR_GPU_TESTS)
        add_test(NAME pcvr-renderer COMMAND libertyvr-pcvr --renderer-probe)
        add_test(NAME pcvr-colour COMMAND libertyvr-pcvr --colour-probe)
        add_test(NAME pcvr-texture COMMAND libertyvr-pcvr --texture-probe)
        add_test(NAME pcvr-upload-burst COMMAND libertyvr-pcvr --upload-burst-probe)
        set_tests_properties(pcvr-upload-burst PROPERTIES TIMEOUT 60)
        add_test(NAME pcvr-mirror COMMAND libertyvr-pcvr --mirror-probe)
        set_tests_properties(pcvr-mirror PROPERTIES TIMEOUT 60)
        add_test(NAME pcvr-depth-tier COMMAND libertyvr-pcvr --depth-tier-probe)
        set_tests_properties(pcvr-depth-tier PROPERTIES ENVIRONMENT "LIBERTYVR_VK_VALIDATION=1" TIMEOUT 60)
    endif()
endif()

# Install only our pinned dependency libraries, never the host Vulkan driver.
if(WIN32)
  install(DIRECTORY "${LIBERTYVR_DESKTOP_PREFIX}/bin/" DESTINATION . FILES_MATCHING PATTERN "*.dll")
else()
  install(DIRECTORY "${LIBERTYVR_DESKTOP_PREFIX}/lib/" DESTINATION . FILES_MATCHING PATTERN "*.so*")
endif()
install(DIRECTORY "${LIBERTYVR_DESKTOP_PREFIX}/share/libertyvr-dependencies/" DESTINATION dependency-notices)
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/desktop-backend.txt" "sdl3-ffmpeg/1\n")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/desktop-backend.txt" DESTINATION .)
if(WIN32)
  file(GLOB DESKTOP_RUNTIME_LIBRARIES "${LIBERTYVR_DESKTOP_PREFIX}/bin/*.dll")
  foreach(executable libertyvr-common libertyvr-pcvr libertyvr-game libertyvr-render-debug libertyvr-server libertyvr-flat-client liberty-vehicle-editor desktop-audio-tests desktop-streaming-tests)
    if(TARGET ${executable})
      add_custom_command(TARGET ${executable} POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${DESKTOP_RUNTIME_LIBRARIES} $<TARGET_FILE_DIR:${executable}>)
    endif()
  endforeach()
endif()
