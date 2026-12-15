cmake_minimum_required(VERSION 3.22.1)
project(LibertyFuzzHarnesses LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(LIBERTYVR_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(LIBERTYVR_OVERLAY_DIR "${LIBERTYVR_REPO_ROOT}/overlay")
set(LIBRW_DIR "${LIBERTYVR_REPO_ROOT}/librw")

include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyBuildOptions.cmake")
libertyvr_configure_compiler_cache()
set(LIBERTYVR_THIN_LTO OFF CACHE BOOL "Disable ThinLTO for fuzz harnesses" FORCE)

option(LIBERTYVR_LIBFUZZER "Link against Clang libFuzzer (-fsanitize=fuzzer,address,undefined)" OFF)

include(CTest)

function(libertyvr_add_fuzz_target TARGET_NAME SOURCE_FILE)
	set(_extra_sources ${ARGN})
	if(LIBERTYVR_LIBFUZZER)
		add_executable(${TARGET_NAME} "${CMAKE_CURRENT_SOURCE_DIR}/${SOURCE_FILE}" ${_extra_sources})
		target_compile_options(${TARGET_NAME} PRIVATE -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer)
		target_link_options(${TARGET_NAME} PRIVATE -fsanitize=fuzzer,address,undefined)
	else()
		add_executable(${TARGET_NAME}
			"${CMAKE_CURRENT_SOURCE_DIR}/${SOURCE_FILE}"
			"${CMAKE_CURRENT_SOURCE_DIR}/fuzz_runner_main.cpp"
			${_extra_sources})
		libertyvr_apply_build_options(${TARGET_NAME})
		add_test(NAME ${TARGET_NAME} COMMAND ${TARGET_NAME})
		set_tests_properties(${TARGET_NAME} PROPERTIES TIMEOUT 30)
	endif()
	target_include_directories(${TARGET_NAME} PRIVATE
		"${LIBERTYVR_OVERLAY_DIR}/src/audio"
		"${LIBERTYVR_OVERLAY_DIR}/src/core"
		"${LIBERTYVR_OVERLAY_DIR}/src/save"
		"${LIBRW_DIR}/src/vulkan"
		"${LIBERTYVR_REPO_ROOT}/tools/modelsets/vendor/lzokay")
	target_compile_definitions(${TARGET_NAME} PRIVATE NOMINMAX)
endfunction()

libertyvr_add_fuzz_target(fuzz-hrir-loader fuzz_hrir_loader.cpp)
libertyvr_add_fuzz_target(fuzz-pipeline-cache fuzz_pipeline_cache.cpp)
libertyvr_add_fuzz_target(fuzz-lzo-decompress fuzz_lzo_decompress.cpp
	"${LIBERTYVR_REPO_ROOT}/tools/modelsets/vendor/lzokay/lzokay.cpp")
libertyvr_add_fuzz_target(fuzz-wav-decoder fuzz_wav_decoder.cpp)
libertyvr_add_fuzz_target(fuzz-save-inspect fuzz_save_inspect.cpp)
libertyvr_add_fuzz_target(fuzz-astc-bc7-cache fuzz_astc_bc7_cache.cpp)
libertyvr_add_fuzz_target(fuzz-mod-manifest-lua fuzz_mod_manifest_lua.cpp)
