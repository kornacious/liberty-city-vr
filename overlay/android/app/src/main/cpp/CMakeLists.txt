cmake_minimum_required(VERSION 3.22.1)

# Repository root, from android/app/src/main/cpp
get_filename_component(RE3_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
set(REVC_ROOT "${RE3_ROOT}")
set(LIBRW_DIR "${RE3_ROOT}/vendor/librw")
set(LIBERTYVR_OVERLAY_DIR "${RE3_ROOT}")

include("${RE3_ROOT}/cmake/LibertyVersion.cmake")
libertyvr_load_version()
project(libertyvr VERSION ${LIBERTYVR_VERSION_NUMERIC} LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include("${RE3_ROOT}/cmake/LibertyBuildOptions.cmake")
libertyvr_configure_compiler_cache()

# Optional OpenXR/Vulkan-only target for toolchain diagnostics.
option(LIBERTYVR_BRINGUP "Build only the OpenXR/Vulkan bring-up target" OFF)
option(MIAMIVR_BRINGUP "Alias for LIBERTYVR_BRINGUP" OFF)
if(MIAMIVR_BRINGUP)
	set(LIBERTYVR_BRINGUP ON)
endif()

# Explicit opt-in; neither Gradle debug nor RelWithDebInfo enables tools.
# Keep C++ and every shader on the same definition because the debug scene
# uniform and draw tint do not exist in player builds.
option(LIBERTYVR_DEV_TOOLS "Include developer-only diagnostics and test tools" OFF)
option(LIBERTYVR_VEHICLE_CAPTURE "Include opt-in vehicle capture/replay diagnostics" OFF)
option(LIBERTYVR_ENABLE_UPDATE_CHECK "Enable in-game GitHub release update check" OFF)
option(MIAMIVR_DEV_TOOLS "Alias for LIBERTYVR_DEV_TOOLS" OFF)
if(MIAMIVR_DEV_TOOLS)
	set(LIBERTYVR_DEV_TOOLS ON)
endif()

# Optional AddressSanitizer / UndefinedBehaviorSanitizer instrumentation for native diagnostics.
option(MIAMIVR_ASAN "Alias for LIBERTYVR_ASAN" OFF)
if(MIAMIVR_ASAN)
	set(LIBERTYVR_ASAN ON)
endif()
if(LIBERTYVR_ASAN)
	message(STATUS "libertyvr: AddressSanitizer enabled")
endif()
if(LIBERTYVR_UBSAN)
	message(STATUS "libertyvr: UndefinedBehaviorSanitizer enabled")
endif()

# The AAR is published as org.khronos.openxr:openxr_loader_for_android, but the
# prefab package it exposes is named OpenXR, with targets OpenXR::openxr_loader
# and OpenXR::headers.
find_package(OpenXR REQUIRED CONFIG)

# ---------------------------------------------------------------------------
# Shaders: GLSL -> SPIR-V, embedded as C arrays.
# ---------------------------------------------------------------------------
include("${RE3_ROOT}/cmake/LibertyVulkan.cmake")
libertyvr_apply_build_options(librw)
libertyvr_resolve_thin_lto(_lcvr_android_thin_lto)
message(STATUS "libertyvr: Android build options (version=${LIBERTYVR_VERSION_NAME}/${LIBERTYVR_VERSION_CODE}, ThinLTO=${_lcvr_android_thin_lto}, ThinLTOCache=${LIBERTYVR_THIN_LTO_CACHE}, PCH=${LIBERTYVR_PCH}, AndroidReleaseOpt=${LIBERTYVR_ANDROID_RELEASE_OPT}, PGO=${LIBERTYVR_PGO_MODE}, ASan=${LIBERTYVR_ASAN}, UBSan=${LIBERTYVR_UBSAN})")

# ---------------------------------------------------------------------------
# native_app_glue
# ---------------------------------------------------------------------------
add_library(native_app_glue STATIC
	"${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_include_directories(native_app_glue PUBLIC
	"${ANDROID_NDK}/sources/android/native_app_glue")
set_target_properties(native_app_glue PROPERTIES COMPILE_FLAGS "-Wno-unused-parameter")

# ---------------------------------------------------------------------------
# Main shared library loaded by NativeActivity (android.app.lib_name=libertyvr)
# ---------------------------------------------------------------------------
set(LIBERTYVR_SHARED_PLATFORM_SOURCES
	xr_vulkan_session.cpp
	xr_vulkan_setup.cpp
	xr_vulkan_input.cpp
	platform_android.cpp)
set(LIBERTYVR_SOURCES
	android_main.cpp)

if(NOT LIBERTYVR_BRINGUP)
	message(STATUS "libertyvr: full game build selected")

	set(LIBERTYVR_APP_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
	include("${RE3_ROOT}/cmake/LibertyGameSources.cmake")

	# Move config.h/LCVR_UPSTATE_ENGINE-independent helper TUs to the shared OBJECT
	# library so they are compiled once rather than once per engine variant.
	set(_lcvr_variant_independent_sources
		"${RE3_ROOT}/src/audio/NativeAudioOutput.cpp"
		"${RE3_ROOT}/src/core/ReleaseUpdateCheck.cpp"
		"${CMAKE_CURRENT_BINARY_DIR}/GitSHA1.cpp")
	foreach(_src IN LISTS _lcvr_variant_independent_sources)
		list(FIND LIBERTYVR_SOURCES "${_src}" _idx)
		if(NOT _idx EQUAL -1)
			list(REMOVE_ITEM LIBERTYVR_SOURCES "${_src}")
			list(APPEND LIBERTYVR_SHARED_PLATFORM_SOURCES "${_src}")
		endif()
	endforeach()
endif()

# Compile platform/XR/helper sources that do not depend on LCVR_UPSTATE_ENGINE once
# and share their object files across libertyvr_classic and libertyvr_upstate.
add_library(libertyvr_shared_objects OBJECT ${LIBERTYVR_SHARED_PLATFORM_SOURCES})
set_target_properties(libertyvr_shared_objects PROPERTIES POSITION_INDEPENDENT_CODE ON)
add_dependencies(libertyvr_shared_objects libertyvr_shaders)
target_include_directories(libertyvr_shared_objects PRIVATE
	"${RE3_ROOT}/src/xr"
	"${CMAKE_CURRENT_SOURCE_DIR}"
	"${SPIRV_OUT_DIR}"
	"${LIBRW_DIR}"
	${GAME_INCLUDES})
target_compile_definitions(libertyvr_shared_objects PRIVATE
	LIBERTYVR_VEHICLE_CAPTURE=$<BOOL:${LIBERTYVR_VEHICLE_CAPTURE}>
	LIBERTYVR_DEV_TOOLS=$<BOOL:${LIBERTYVR_DEV_TOOLS}>
	LIBERTYVR_ENABLE_UPDATE_CHECK=$<BOOL:${LIBERTYVR_ENABLE_UPDATE_CHECK}>
	XR_USE_PLATFORM_ANDROID
	XR_USE_GRAPHICS_API_VULKAN
	VK_USE_PLATFORM_ANDROID_KHR)
libertyvr_apply_version_definitions(libertyvr_shared_objects)
if(NOT LIBERTYVR_BRINGUP)
	target_compile_definitions(libertyvr_shared_objects PRIVATE
		LIBRW RW_VULKAN AUDIO_ANDROID GTA_VR_WEAPONS)
else()
	target_compile_definitions(libertyvr_shared_objects PRIVATE LIBERTYVR_BRINGUP=1 MIAMIVR_BRINGUP=1)
endif()
target_link_libraries(libertyvr_shared_objects PRIVATE native_app_glue librw OpenXR::headers)
libertyvr_apply_build_options(libertyvr_shared_objects)

if(LIBERTYVR_BRINGUP)
    set(QUEST_ENGINE_TARGETS libertyvr)
else()
    set(QUEST_ENGINE_TARGETS libertyvr_classic libertyvr_upstate)
endif()
foreach(QUEST_ENGINE ${QUEST_ENGINE_TARGETS})
add_library(${QUEST_ENGINE} SHARED ${LIBERTYVR_SOURCES} $<TARGET_OBJECTS:libertyvr_shared_objects>)
add_dependencies(${QUEST_ENGINE} libertyvr_shaders)

target_include_directories(${QUEST_ENGINE} PRIVATE
    "${RE3_ROOT}/src/xr"
	"${CMAKE_CURRENT_SOURCE_DIR}"
	"${SPIRV_OUT_DIR}"
	"${LIBRW_DIR}"
	${GAME_INCLUDES})

target_compile_definitions(${QUEST_ENGINE} PRIVATE
	LIBERTYVR_VEHICLE_CAPTURE=$<BOOL:${LIBERTYVR_VEHICLE_CAPTURE}>
	LIBERTYVR_DEV_TOOLS=$<BOOL:${LIBERTYVR_DEV_TOOLS}>
	LIBERTYVR_ENABLE_UPDATE_CHECK=$<BOOL:${LIBERTYVR_ENABLE_UPDATE_CHECK}>
	XR_USE_PLATFORM_ANDROID
	XR_USE_GRAPHICS_API_VULKAN
	VK_USE_PLATFORM_ANDROID_KHR)
libertyvr_apply_version_definitions(${QUEST_ENGINE})
libertyvr_apply_build_options(${QUEST_ENGINE})

if(NOT LIBERTYVR_BRINGUP)
	target_compile_definitions(${QUEST_ENGINE} PRIVATE
		LIBRW RW_VULKAN AUDIO_ANDROID GTA_VR_WEAPONS)
	# 2003-era C++ read by a 2024 clang. These are style diagnostics, not
	# defects, and at this volume they bury the errors that matter.
	target_compile_options(${QUEST_ENGINE} PRIVATE
		-Wno-invalid-offsetof
		-Wno-writable-strings
		-Wno-unused-value
		-Wno-parentheses
		-Wno-switch
		-Wno-format-security)
endif()

if(LIBERTYVR_BRINGUP)
	target_compile_definitions(${QUEST_ENGINE} PRIVATE LIBERTYVR_BRINGUP=1 MIAMIVR_BRINGUP=1)
endif()

target_link_libraries(${QUEST_ENGINE}
	native_app_glue
	librw
	OpenXR::openxr_loader
	vulkan
	android
	aaudio
	mediandk
	dl
	log)

# NativeActivity resolves ANativeActivity_onCreate from the glue; without this
# the linker drops it as unreferenced and the app dies at startup.
target_link_options(${QUEST_ENGINE} PRIVATE "-u" "ANativeActivity_onCreate")
if(QUEST_ENGINE STREQUAL "libertyvr_upstate")
    target_compile_definitions(${QUEST_ENGINE} PRIVATE LCVR_UPSTATE_ENGINE=1)
endif()
if(NOT LIBERTYVR_BRINGUP)
    libertyvr_apply_re3_pch(${QUEST_ENGINE} "${RE3_ROOT}")
endif()
endforeach()

if(NOT LIBERTYVR_BRINGUP)
    add_library(libertyvr SHARED quest_engine_selector.cpp)
    target_include_directories(libertyvr PRIVATE "${RE3_ROOT}/src")
    target_compile_definitions(libertyvr PRIVATE LCVR_UPSTATE_ADAPTER_READY=1)
    libertyvr_apply_version_definitions(libertyvr)
    libertyvr_apply_build_options(libertyvr)
    target_link_libraries(libertyvr android dl log)
    add_dependencies(libertyvr libertyvr_classic libertyvr_upstate)
endif()
