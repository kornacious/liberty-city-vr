cmake_minimum_required(VERSION 3.22.1)
project(LibertyHostTests LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(LIBERTYVR_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(LIBERTYVR_OVERLAY_DIR "${LIBERTYVR_REPO_ROOT}/overlay")
set(LIBRW_DIR "${LIBERTYVR_REPO_ROOT}/librw")

include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyBuildOptions.cmake")
libertyvr_configure_compiler_cache()
# Host tests default to ThinLTO=OFF for fastest compile-and-run iteration unless explicitly requested.
set(LIBERTYVR_THIN_LTO OFF CACHE BOOL "Enable ThinLTO for Release/RelWithDebInfo builds" FORCE)

include(CTest)

set(LIBERTY_HOST_TEST_INCLUDES
	"${CMAKE_CURRENT_SOURCE_DIR}"
	"${LIBERTYVR_OVERLAY_DIR}/desktop"
	"${LIBERTYVR_OVERLAY_DIR}/src"
	"${LIBERTYVR_OVERLAY_DIR}/src/audio"
	"${LIBERTYVR_OVERLAY_DIR}/src/control"
	"${LIBERTYVR_OVERLAY_DIR}/src/core"
	"${LIBERTYVR_OVERLAY_DIR}/src/entities"
	"${LIBERTYVR_OVERLAY_DIR}/src/net"
	"${LIBERTYVR_OVERLAY_DIR}/src/peds"
	"${LIBERTYVR_OVERLAY_DIR}/src/renderer"
	"${LIBERTYVR_OVERLAY_DIR}/src/save"
	"${LIBERTYVR_OVERLAY_DIR}/src/skel/android"
	"${LIBERTYVR_OVERLAY_DIR}/src/vehicles"
	"${LIBERTYVR_OVERLAY_DIR}/src/vr"
	"${LIBERTYVR_OVERLAY_DIR}/src/xr"
	"${LIBERTYVR_OVERLAY_DIR}/android/app/src/main/cpp"
	"${LIBERTYVR_OVERLAY_DIR}/vendor/openxr-1.1.58/include"
	"${LIBRW_DIR}/src"
	"${LIBRW_DIR}/src/vulkan"
)

function(libertyvr_add_host_test TEST_NAME SOURCE_FILE)
	add_executable(${TEST_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/${SOURCE_FILE}")
	target_include_directories(${TEST_NAME} PRIVATE ${LIBERTY_HOST_TEST_INCLUDES})
	target_compile_definitions(${TEST_NAME} PRIVATE NOMINMAX ${ARGN})
	target_compile_options(${TEST_NAME} PRIVATE -UNDEBUG)
	libertyvr_apply_build_options(${TEST_NAME})
	add_test(NAME ${TEST_NAME} COMMAND ${TEST_NAME})
	set_tests_properties(${TEST_NAME} PROPERTIES TIMEOUT 30)
endfunction()

# Standalone header-only / self-contained C++17 host unit tests (no .inc extraction or game data required).
set(LIBERTY_STANDALONE_HOST_TESTS
	test-ambient-camera
	test-audio-dsp
	test-autosave
	test-bindless-table
	test-body-posture
	test-cd-stream-sync
	test-damaged-hood
	test-drawcall-budget
	test-flat-overlay-settings
	test-gta3-ragdoll-rig
	test-hrtf-profiles
	test-minimal-profiler
	test-mip-queue-policy
	test-music-order
	test-native-stream-mixer
	test-neo-rim
	test-opaque-order
	test-particle-frame
	test-pda-layout
	test-ped-ground-probe
	test-perf-capture
	test-phase1-optimizations
	test-phase2-optimizations
	test-phase3-optimizations
	test-phase4-optimizations
	test-pipeline-cache-io
	test-player-rig
	test-portable-audio
	test-postfx-native
	test-postfx-texels
	test-quest-crouch
	test-quest-surrender
	test-radio-music
	test-radio-ui
	test-ragdoll-anatomy
	test-ragdoll-brake
	test-ragdoll-col
	test-ragdoll-contacts
	test-ragdoll-hood
	test-ragdoll-impact
	test-ragdoll-motion
	test-ragdoll-physics
	test-ragdoll-pose
	test-ragdoll-ray
	test-ragdoll-reaction
	test-ragdoll-self-contact
	test-ragdoll-support-reaction
	test-ragdoll-torque
	test-ragdoll-vehicle-impact
	test-ragdoll-world
	test-renderdoc-frame
	test-replay-benchmark-view
	test-save-compatibility
	test-scope-overlay-stereo
	test-siren-input
	test-standalone-device-profile
	test-static-instances
	test-static-reuse-audit
	test-stick-response
	test-traffic-visibility
	test-upstate-package
	test-vehicle-capture-off
	test-visualization-debug
	test-vr-batch-b
	test-vr-batch-c
	test-vr-batch-d
	test-vr-batch-e
	test-vr-comfort-presets
	test-vr-crouch-view
	test-vr-frame-clock
	test-vr-gameplay-polish
	test-vr-haptic-profiles
	test-vr-sandbox-immersion
	test-vulkan-suballocator
	test-vulkan-surface-pack
	test-world-backface
	test-world-billboards
	test-world-occlusion
	test-xr-compositor
	vehicle-contact-tests
)

foreach(_test IN LISTS LIBERTY_STANDALONE_HOST_TESTS)
	libertyvr_add_host_test(${_test} "unit/${_test}.cpp")
endforeach()
target_sources(test-pda-layout PRIVATE "${LIBERTYVR_OVERLAY_DIR}/src/core/QuestVrLocalization.cpp")

# Ambient camera also has Android-specific policy branches; exercise both desktop and Android defines.
libertyvr_add_host_test(test-ambient-camera-android "unit/test-ambient-camera.cpp" __ANDROID__=1)

# Vehicle placement editor core, speedometer, and production seat-placement C++ unit tests.
libertyvr_add_host_test(test-vehicle-placement "../vehicle-editor/tests.cpp")
libertyvr_add_host_test(test-vehicle-speedometer "../vehicle-editor/speedometer-tests.cpp")
libertyvr_add_host_test(test-vehicle-view-placement "../vehicle-editor/runtime-tests.cpp")
libertyvr_add_host_test(bench-audio-dsp "bench/bench-audio-dsp.cpp")

# Multiplayer Phase 1A NetCore library, data-free headless server, and host unit/loopback tests.
include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyNet.cmake")
add_subdirectory("${LIBERTYVR_OVERLAY_DIR}/server" "${CMAKE_CURRENT_BINARY_DIR}/server")
set_target_properties(libertyvr-server PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
add_test(NAME libertyvr-server-help COMMAND libertyvr-server --help)
add_test(NAME libertyvr-server-selftest COMMAND libertyvr-server --self-test)
set_tests_properties(libertyvr-server-help libertyvr-server-selftest PROPERTIES TIMEOUT 30)

set(LIBERTY_NET_HOST_TESTS
	test-coop-difficulty
	test-coop-downed
	test-coop-saves
	test-mp-menu-model
	test-net-story-coop
	test-net-quantize
	test-net-manifest
	test-net-ownership
	test-net-coordinator-loopback
	test-net-phase1b
	test-net-phase2
	test-net-phase3
	test-net-spawn-resolver
	test-net-v3-distributed
	test-net-wanted
)
foreach(_net_test IN LISTS LIBERTY_NET_HOST_TESTS)
	libertyvr_add_host_test(${_net_test} "unit/${_net_test}.cpp")
	target_link_libraries(${_net_test} PRIVATE libertyvr-net)
endforeach()

# Pure Python host tests (no game data required).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
	add_test(NAME test-tripack-particles-py
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/extracted/test-tripack-particles.py")
	add_test(NAME test-pcvr-bridge-py
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../vehicle-editor/test_pcvr_bridge.py")
	add_test(NAME test-car-windows-py
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/extracted/test-car-windows.py")
	add_test(NAME test-cutscene-cameras-py
		COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/extracted/test-cutscene-cameras.py")
	set_tests_properties(test-car-windows-py test-cutscene-cameras-py PROPERTIES
		ENVIRONMENT "CXX=${CMAKE_CXX_COMPILER}"
		TIMEOUT 60)
endif()
