# Shared compiler cache, ThinLTO, PCH, release optimization, and sanitizer options
# for desktop (Windows/Linux) and Android builds.

set(LIBERTYVR_COMPILER_CACHE "AUTO" CACHE STRING
	"Compiler cache launcher: AUTO (detect sccache/ccache), OFF, or executable name/path")
option(LIBERTYVR_THIN_LTO "Enable ThinLTO for Release/RelWithDebInfo builds" ON)
option(LIBERTYVR_THIN_LTO_CACHE "Enable incremental ThinLTO linker cache when supported" ON)
option(LIBERTYVR_PCH "Use precompiled headers for re3 game sources" ON)
option(LIBERTYVR_ANDROID_RELEASE_OPT "Enable -O3 and Cortex-A76 scheduling for Android arm64 Release/RelWithDebInfo" ON)
option(LIBERTYVR_ASAN "Build with AddressSanitizer" OFF)
option(LIBERTYVR_UBSAN "Build with UndefinedBehaviorSanitizer" OFF)
option(LIBERTYVR_COVERAGE "Enable LLVM/GCC source-based code coverage instrumentation" OFF)
set(LIBERTYVR_PGO_MODE "OFF" CACHE STRING
	"Opt-in Clang Profile-Guided Optimization mode: OFF, GEN (instrumented), or USE (apply merged .profdata)")
set(LIBERTYVR_PGO_PROFILE "" CACHE FILEPATH
	"Optional .profraw output directory (GEN) or merged LLVM .profdata file path (USE)")

function(libertyvr_configure_compiler_cache)
	if(CMAKE_C_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_LAUNCHER)
		return()
	endif()
	string(TOUPPER "${LIBERTYVR_COMPILER_CACHE}" _cache_mode)
	if(_cache_mode STREQUAL "OFF" OR _cache_mode STREQUAL "FALSE" OR _cache_mode STREQUAL "0" OR _cache_mode STREQUAL "")
		return()
	endif()

	set(_cache_exe "")
	if(_cache_mode STREQUAL "AUTO")
		# Desktop MSVC builds use /Z7 embedded debug info so sccache/ccache work cleanly.
		find_program(_lcvr_cache_program NAMES sccache ccache)
		if(_lcvr_cache_program)
			set(_cache_exe "${_lcvr_cache_program}")
		endif()
	else()
		if(EXISTS "${LIBERTYVR_COMPILER_CACHE}")
			set(_cache_exe "${LIBERTYVR_COMPILER_CACHE}")
		else()
			find_program(_lcvr_cache_program NAMES "${LIBERTYVR_COMPILER_CACHE}")
			if(_lcvr_cache_program)
				set(_cache_exe "${_lcvr_cache_program}")
			else()
				message(WARNING "libertyvr: requested compiler cache '${LIBERTYVR_COMPILER_CACHE}' was not found; continuing without cache")
				return()
			endif()
		endif()
	endif()

	if(_cache_exe)
		set(CMAKE_C_COMPILER_LAUNCHER "${_cache_exe}" CACHE STRING "C compiler launcher" FORCE)
		set(CMAKE_CXX_COMPILER_LAUNCHER "${_cache_exe}" CACHE STRING "CXX compiler launcher" FORCE)
		message(STATUS "libertyvr: compiler cache enabled (${_cache_exe})")
	endif()
endfunction()

function(libertyvr_resolve_thin_lto OUT_VAR)
	set(_enabled OFF)
	set(_use_lld OFF)
	if(LIBERTYVR_THIN_LTO AND NOT LIBERTYVR_ASAN AND NOT LIBERTYVR_UBSAN AND NOT LIBERTYVR_COVERAGE)
		string(TOUPPER "${CMAKE_BUILD_TYPE}" _build_type)
		# Multi-config generators (e.g. Visual Studio) have empty CMAKE_BUILD_TYPE;
		# restrict auto ThinLTO to single-config Release / RelWithDebInfo / MinSizeRel.
		if(_build_type STREQUAL "RELEASE" OR _build_type STREQUAL "RELWITHDEBINFO" OR _build_type STREQUAL "MINSIZEREL")
			if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
				if(ANDROID OR MINGW OR APPLE)
					set(_enabled ON)
				else()
					# On Linux Clang, GNU ld fails ThinLTO without LLVMgold.so.
					# Automatically select lld when available; otherwise skip cleanly.
					find_program(_lcvr_lld_program NAMES ld.lld lld)
					if(_lcvr_lld_program)
						set(_enabled ON)
						set(_use_lld ON)
					else()
						if(NOT _LIBERTYVR_THIN_LTO_NO_LLD_WARNED)
							message(STATUS "libertyvr: skipping ThinLTO on Clang because lld was not found (install lld to enable)")
							set(_LIBERTYVR_THIN_LTO_NO_LLD_WARNED TRUE CACHE INTERNAL "")
						endif()
					endif()
				endif()
			endif()
		endif()
	endif()
	set(_LIBERTYVR_THIN_LTO_USE_LLD "${_use_lld}" PARENT_SCOPE)
	set(${OUT_VAR} "${_enabled}" PARENT_SCOPE)
endfunction()

function(libertyvr_apply_build_options TARGET_NAME)
	get_target_property(_target_type ${TARGET_NAME} TYPE)
	set(_is_linkable TRUE)
	if(_target_type STREQUAL "OBJECT_LIBRARY" OR _target_type STREQUAL "STATIC_LIBRARY" OR _target_type STREQUAL "INTERFACE_LIBRARY")
		set(_is_linkable FALSE)
	endif()

	# Legacy re3 / RenderWare casts derived entity pointer addresses (CPlayerPed**,
	# CVehicle**, CPed**, etc.) to CEntity** in CReference::RegisterReference /
	# ResolveReferences and type-puns RwObject/RwV3d structs. Disable GCC/Clang
	# strict-aliasing assumptions (matching MSVC) so optimizers cannot eliminate
	# pointer restorations such as Players[PlayerInFocus].m_pPed = pPlayerPed.
	if(NOT MSVC)
		target_compile_options(${TARGET_NAME} PRIVATE -fno-strict-aliasing)
	endif()

	# Sanitizers
	if(LIBERTYVR_ASAN)
		if(MSVC)
			target_compile_options(${TARGET_NAME} PRIVATE /fsanitize=address)
		else()
			target_compile_options(${TARGET_NAME} PRIVATE -fsanitize=address -fno-omit-frame-pointer)
			if(_is_linkable)
				target_link_options(${TARGET_NAME} PRIVATE -fsanitize=address)
			endif()
		endif()
	endif()

	if(LIBERTYVR_UBSAN)
		if(MSVC)
			message(WARNING "libertyvr: LIBERTYVR_UBSAN is not supported by MSVC; ignoring")
		else()
			target_compile_options(${TARGET_NAME} PRIVATE -fsanitize=undefined -fno-omit-frame-pointer)
			if(_is_linkable)
				target_link_options(${TARGET_NAME} PRIVATE -fsanitize=undefined)
			endif()
		endif()
	endif()

	if(LIBERTYVR_COVERAGE)
		if(MSVC)
			message(WARNING "libertyvr: LIBERTYVR_COVERAGE is not supported by MSVC; ignoring")
		elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
			target_compile_options(${TARGET_NAME} PRIVATE -fprofile-instr-generate -fcoverage-mapping)
			if(_is_linkable)
				target_link_options(${TARGET_NAME} PRIVATE -fprofile-instr-generate)
			endif()
		else()
			target_compile_options(${TARGET_NAME} PRIVATE --coverage)
			if(_is_linkable)
				target_link_options(${TARGET_NAME} PRIVATE --coverage)
			endif()
		endif()
	endif()

	# Android arm64-v8a release optimization tuning (overrides NDK RelWithDebInfo -O2
	# while preserving -g debug info and the baseline ARMv8.0-A instruction floor).
	if(ANDROID AND LIBERTYVR_ANDROID_RELEASE_OPT AND NOT LIBERTYVR_ASAN AND NOT LIBERTYVR_UBSAN)
		string(TOUPPER "${CMAKE_BUILD_TYPE}" _android_build_type)
		if(_android_build_type STREQUAL "RELEASE" OR _android_build_type STREQUAL "RELWITHDEBINFO")
			if(CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a" OR CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64)")
				target_compile_options(${TARGET_NAME} PRIVATE -O3 -fno-math-errno -mtune=cortex-a76)
			endif()
		endif()
	endif()

	# ThinLTO (Clang / llvm-mingw / Android NDK) with lld + incremental ThinLTO cache.
	libertyvr_resolve_thin_lto(_use_thin_lto)
	if(_use_thin_lto)
		target_compile_options(${TARGET_NAME} PRIVATE -flto=thin)
		if(_is_linkable)
			target_link_options(${TARGET_NAME} PRIVATE -flto=thin)
			if(_LIBERTYVR_THIN_LTO_USE_LLD)
				target_link_options(${TARGET_NAME} PRIVATE -fuse-ld=lld)
			endif()
			if(LIBERTYVR_THIN_LTO_CACHE AND (ANDROID OR MINGW OR _LIBERTYVR_THIN_LTO_USE_LLD))
				set(_thinlto_cache_dir "${CMAKE_BINARY_DIR}/.thinlto-cache")
				file(MAKE_DIRECTORY "${_thinlto_cache_dir}")
				target_link_options(${TARGET_NAME} PRIVATE "-Wl,--thinlto-cache-dir=${_thinlto_cache_dir}")
			endif()
		endif()
	endif()

	# Opt-in Clang Profile-Guided Optimization (OFF by default).
	string(TOUPPER "${LIBERTYVR_PGO_MODE}" _pgo_mode)
	if(NOT (_pgo_mode STREQUAL "" OR _pgo_mode STREQUAL "OFF" OR _pgo_mode STREQUAL "FALSE" OR _pgo_mode STREQUAL "0"))
		if(LIBERTYVR_ASAN OR LIBERTYVR_UBSAN OR LIBERTYVR_COVERAGE)
			if(NOT _LIBERTYVR_PGO_SKIP_WARNED)
				message(WARNING "libertyvr: LIBERTYVR_PGO_MODE=${LIBERTYVR_PGO_MODE} skipped while sanitizers or coverage are enabled")
				set(_LIBERTYVR_PGO_SKIP_WARNED TRUE CACHE INTERNAL "")
			endif()
		elseif(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang" OR MSVC)
			if(NOT _LIBERTYVR_PGO_COMPILER_WARNED)
				message(WARNING "libertyvr: LIBERTYVR_PGO_MODE=${LIBERTYVR_PGO_MODE} requires Clang; ignoring on ${CMAKE_CXX_COMPILER_ID}")
				set(_LIBERTYVR_PGO_COMPILER_WARNED TRUE CACHE INTERNAL "")
			endif()
		elseif(_pgo_mode STREQUAL "GEN")
			if(LIBERTYVR_PGO_PROFILE)
				target_compile_options(${TARGET_NAME} PRIVATE "-fprofile-generate=${LIBERTYVR_PGO_PROFILE}")
			else()
				target_compile_options(${TARGET_NAME} PRIVATE -fprofile-generate)
			endif()
			if(_is_linkable)
				target_link_options(${TARGET_NAME} PRIVATE -fprofile-generate)
			endif()
		elseif(_pgo_mode STREQUAL "USE")
			if(NOT LIBERTYVR_PGO_PROFILE OR NOT EXISTS "${LIBERTYVR_PGO_PROFILE}")
				message(FATAL_ERROR "libertyvr: LIBERTYVR_PGO_MODE=USE requires an existing merged profile via LIBERTYVR_PGO_PROFILE (got '${LIBERTYVR_PGO_PROFILE}')")
			endif()
			target_compile_options(${TARGET_NAME} PRIVATE
				"-fprofile-use=${LIBERTYVR_PGO_PROFILE}"
				-Wno-profile-instr-unprofiled
				-Wno-profile-instr-out-of-date)
		else()
			message(FATAL_ERROR "libertyvr: unsupported LIBERTYVR_PGO_MODE '${LIBERTYVR_PGO_MODE}' (expected OFF, GEN, or USE)")
		endif()
	endif()
endfunction()

function(libertyvr_apply_re3_pch TARGET_NAME RE3_ROOT_DIR)
	if(NOT LIBERTYVR_PCH)
		return()
	endif()
	set(_pch_header "${RE3_ROOT_DIR}/src/core/common.h")
	if(NOT EXISTS "${_pch_header}")
		return()
	endif()

	# Exclude TUs that either do not include common.h or define scaling macros
	# (FORCE_PC_SCALING / NO_SWITCHABLE_SCALING) before including common.h.
	set(_skip_basenames
		TimeStep.cpp
		fake.cpp
		NativeAudioOutput.cpp
		ReleaseUpdateCheck.cpp
		QuestRenderDoc.cpp
		VrDebugCanvas.cpp
		GitSHA1.cpp
		android_main.cpp
		game_main.cpp
		render_debug_main.cpp
		platform_desktop.cpp
		platform_native.cpp
		profile_posix.cpp
		renderdoc_desktop.cpp
		streaming_desktop.cpp
		DesktopGameInput.cpp
		platform_android.cpp
		xr_vulkan_session.cpp
		xr_vulkan_setup.cpp
		xr_vulkan_input.cpp
		RenderDebugClient.cpp
		DebugWorld.cpp
		DebugVulkan.cpp
		DebugSessionServices.cpp
		Frontend.cpp
		Frontend_PS2.cpp
		FrontEndControls.cpp
		QuestVrLocalization.cpp
		TexRead.cpp)

	get_target_property(_target_sources ${TARGET_NAME} SOURCES)
	foreach(_src IN LISTS _target_sources)
		if(_src MATCHES "^\\$<")
			continue()
		endif()
		get_filename_component(_src_name "${_src}" NAME)
		list(FIND _skip_basenames "${_src_name}" _skip_idx)
		if(NOT _skip_idx EQUAL -1)
			set_source_files_properties("${_src}" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
		endif()
	endforeach()

	target_precompile_headers(${TARGET_NAME} PRIVATE "${_pch_header}")
endfunction()
