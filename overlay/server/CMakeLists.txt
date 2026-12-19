cmake_minimum_required(VERSION 3.22.1)

get_filename_component(LIBERTYVR_OVERLAY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyVersion.cmake")
	libertyvr_load_version()
	project(LibertyVRServer VERSION ${LIBERTYVR_VERSION_NUMERIC} LANGUAGES C CXX)
	set(CMAKE_CXX_STANDARD 17)
	set(CMAKE_CXX_STANDARD_REQUIRED ON)
	set(CMAKE_CXX_EXTENSIONS OFF)
	include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyBuildOptions.cmake")
	libertyvr_configure_compiler_cache()
endif()

include("${LIBERTYVR_OVERLAY_DIR}/cmake/LibertyNet.cmake")

add_executable(libertyvr-server
	"${CMAKE_CURRENT_SOURCE_DIR}/server_main.cpp"
)

target_compile_features(libertyvr-server PRIVATE cxx_std_17)
target_link_libraries(libertyvr-server PRIVATE libertyvr-net Threads::Threads)

if(COMMAND libertyvr_apply_build_options)
	libertyvr_apply_build_options(libertyvr-server)
endif()
