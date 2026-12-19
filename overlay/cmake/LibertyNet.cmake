# Reusable zero-dependency networking + AEAD crypto library for Liberty City VR.
# Compiles identically across Linux x64, Windows (llvm-mingw / MSVC), and Android ARM64 NDK.

if(TARGET libertyvr-net)
	return()
endif()

if(NOT DEFINED LIBERTYVR_OVERLAY_DIR)
	get_filename_component(LIBERTYVR_OVERLAY_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
endif()

find_package(Threads REQUIRED)

set(LIBERTYVR_ENET_DIR "${LIBERTYVR_OVERLAY_DIR}/vendor/enet-1.3.18")
set(LIBERTYVR_MONOCYPHER_DIR "${LIBERTYVR_OVERLAY_DIR}/vendor/monocypher-4.0.2")
set(LIBERTYVR_NET_SRC_DIR "${LIBERTYVR_OVERLAY_DIR}/src/net")

set(LIBERTYVR_ENET_SOURCES
	"${LIBERTYVR_ENET_DIR}/callbacks.c"
	"${LIBERTYVR_ENET_DIR}/compress.c"
	"${LIBERTYVR_ENET_DIR}/host.c"
	"${LIBERTYVR_ENET_DIR}/list.c"
	"${LIBERTYVR_ENET_DIR}/packet.c"
	"${LIBERTYVR_ENET_DIR}/peer.c"
	"${LIBERTYVR_ENET_DIR}/protocol.c"
	"${LIBERTYVR_ENET_DIR}/unix.c"
	"${LIBERTYVR_ENET_DIR}/win32.c"
)

add_library(libertyvr-net STATIC
	${LIBERTYVR_ENET_SOURCES}
	"${LIBERTYVR_MONOCYPHER_DIR}/src/monocypher.c"
	"${LIBERTYVR_NET_SRC_DIR}/NetDiscovery.cpp"
	"${LIBERTYVR_NET_SRC_DIR}/NetRoomBroker.cpp"
	"${LIBERTYVR_NET_SRC_DIR}/NetTransportEnet.cpp"
	"${LIBERTYVR_NET_SRC_DIR}/NetCoordinator.cpp"
)

target_compile_features(libertyvr-net PUBLIC cxx_std_17)
set_target_properties(libertyvr-net PROPERTIES POSITION_INDEPENDENT_CODE ON)

target_include_directories(libertyvr-net
	PUBLIC
		"${LIBERTYVR_NET_SRC_DIR}"
		"${LIBERTYVR_ENET_DIR}/include"
		"${LIBERTYVR_MONOCYPHER_DIR}/src"
		"${LIBERTYVR_OVERLAY_DIR}/src/control"
)

if(UNIX)
	include(CheckFunctionExists)
	include(CheckStructHasMember)
	include(CheckTypeSize)

	check_function_exists("fcntl" LIBERTYVR_ENET_HAS_FCNTL)
	check_function_exists("poll" LIBERTYVR_ENET_HAS_POLL)
	check_function_exists("getaddrinfo" LIBERTYVR_ENET_HAS_GETADDRINFO)
	check_function_exists("getnameinfo" LIBERTYVR_ENET_HAS_GETNAMEINFO)
	check_function_exists("gethostbyname_r" LIBERTYVR_ENET_HAS_GETHOSTBYNAME_R)
	check_function_exists("gethostbyaddr_r" LIBERTYVR_ENET_HAS_GETHOSTBYADDR_R)
	check_function_exists("inet_pton" LIBERTYVR_ENET_HAS_INET_PTON)
	check_function_exists("inet_ntop" LIBERTYVR_ENET_HAS_INET_NTOP)
	check_struct_has_member("struct msghdr" "msg_flags" "sys/types.h;sys/socket.h" LIBERTYVR_ENET_HAS_MSGHDR_FLAGS)
	set(CMAKE_EXTRA_INCLUDE_FILES "sys/types.h" "sys/socket.h")
	check_type_size("socklen_t" LIBERTYVR_ENET_HAS_SOCKLEN_T BUILTIN_TYPES_ONLY)
	unset(CMAKE_EXTRA_INCLUDE_FILES)

	target_compile_definitions(libertyvr-net PRIVATE
		$<$<BOOL:${LIBERTYVR_ENET_HAS_FCNTL}>:HAS_FCNTL=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_POLL}>:HAS_POLL=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_GETADDRINFO}>:HAS_GETADDRINFO=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_GETNAMEINFO}>:HAS_GETNAMEINFO=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_GETHOSTBYNAME_R}>:HAS_GETHOSTBYNAME_R=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_GETHOSTBYADDR_R}>:HAS_GETHOSTBYADDR_R=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_INET_PTON}>:HAS_INET_PTON=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_INET_NTOP}>:HAS_INET_NTOP=1>
		$<$<BOOL:${LIBERTYVR_ENET_HAS_MSGHDR_FLAGS}>:HAS_MSGHDR_FLAGS=1>
		HAS_SOCKLEN_T=1
	)
endif()

if(WIN32)
	target_compile_definitions(libertyvr-net PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
	target_link_libraries(libertyvr-net PUBLIC ws2_32 winmm)
endif()

target_link_libraries(libertyvr-net PUBLIC Threads::Threads)

# Suppress third-party C warnings in vendored ENet/Monocypher without weakening C++ checks.
if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
	set_source_files_properties(
		${LIBERTYVR_ENET_SOURCES}
		"${LIBERTYVR_MONOCYPHER_DIR}/src/monocypher.c"
		PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-sign-compare"
	)
	# Upstream ENet 1.3.18 protocol.c uses pre-C99 `&((ENetProtocolHeader *)0)->sentTime`
	# as an offsetof idiom; silence only the null-member UBSan check on that third-party TU.
	if(LIBERTYVR_UBSAN)
		set_source_files_properties(
			"${LIBERTYVR_ENET_DIR}/protocol.c"
			PROPERTIES COMPILE_OPTIONS "-Wno-unused-parameter;-Wno-sign-compare;-fno-sanitize=null"
		)
	endif()
endif()

if(COMMAND libertyvr_apply_build_options)
	libertyvr_apply_build_options(libertyvr-net)
endif()
