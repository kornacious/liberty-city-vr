# CMake toolchain for Windows x64 builds using portable llvm-mingw (UCRT).
# Works identically on Windows (native) and Linux (cross-compiling).
#
# Usage:
#   cmake -S <src> -B <build> -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=overlay/cmake/llvm-mingw-x64.cmake \
#         -DLLVM_MINGW_ROOT=/path/to/llvm-mingw
#
# LLVM_MINGW_ROOT may also be supplied via the LLVM_MINGW_ROOT environment
# variable, or omitted if x86_64-w64-mingw32-clang is already on PATH.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR x86_64)

if(NOT LLVM_MINGW_ROOT AND DEFINED ENV{LLVM_MINGW_ROOT})
    set(LLVM_MINGW_ROOT "$ENV{LLVM_MINGW_ROOT}")
endif()

if(CMAKE_HOST_WIN32)
    set(_lcvr_host_exe ".exe")
else()
    set(_lcvr_host_exe "")
endif()

set(_lcvr_triple "x86_64-w64-mingw32")

if(LLVM_MINGW_ROOT)
    file(TO_CMAKE_PATH "${LLVM_MINGW_ROOT}" LLVM_MINGW_ROOT)
    set(_lcvr_bin "${LLVM_MINGW_ROOT}/bin")
    set(CMAKE_C_COMPILER   "${_lcvr_bin}/${_lcvr_triple}-clang${_lcvr_host_exe}")
    set(CMAKE_CXX_COMPILER "${_lcvr_bin}/${_lcvr_triple}-clang++${_lcvr_host_exe}")
    set(CMAKE_RC_COMPILER  "${_lcvr_bin}/${_lcvr_triple}-windres${_lcvr_host_exe}")
    set(CMAKE_AR           "${_lcvr_bin}/llvm-ar${_lcvr_host_exe}" CACHE FILEPATH "Archiver")
    set(CMAKE_RANLIB       "${_lcvr_bin}/llvm-ranlib${_lcvr_host_exe}" CACHE FILEPATH "Ranlib")
    set(CMAKE_NM           "${_lcvr_bin}/llvm-nm${_lcvr_host_exe}" CACHE FILEPATH "NM")
    set(CMAKE_OBJCOPY      "${_lcvr_bin}/llvm-objcopy${_lcvr_host_exe}" CACHE FILEPATH "Objcopy")
    set(CMAKE_STRIP        "${_lcvr_bin}/llvm-strip${_lcvr_host_exe}" CACHE FILEPATH "Strip")
else()
    set(CMAKE_C_COMPILER   "${_lcvr_triple}-clang${_lcvr_host_exe}")
    set(CMAKE_CXX_COMPILER "${_lcvr_triple}-clang++${_lcvr_host_exe}")
    set(CMAKE_RC_COMPILER  "${_lcvr_triple}-windres${_lcvr_host_exe}")
endif()

# Host programs (such as glslc) must always be resolved from the host environment.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
if(NOT CMAKE_HOST_WIN32)
    if(LLVM_MINGW_ROOT)
        list(APPEND CMAKE_FIND_ROOT_PATH "${LLVM_MINGW_ROOT}/${_lcvr_triple}")
    endif()
    if(LIBERTYVR_DESKTOP_PREFIX)
        list(APPEND CMAKE_FIND_ROOT_PATH "${LIBERTYVR_DESKTOP_PREFIX}")
    endif()
    if(DEFINED ENV{VULKAN_SDK})
        list(APPEND CMAKE_FIND_ROOT_PATH "$ENV{VULKAN_SDK}")
    endif()
    set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
    set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
endif()

# Statically link libc++, libunwind, and winpthreads (all permissive
# Apache-2.0-with-LLVM-Exception / MIT) so built Windows executables and
# shared libraries only depend on system UCRT + explicitly bundled DLLs.
option(LIBERTYVR_MINGW_STATIC_RUNTIME "Statically link C++/unwind/winpthread runtime in MinGW builds" ON)
if(LIBERTYVR_MINGW_STATIC_RUNTIME)
    set(_lcvr_static_rt "-static-libgcc -static-libstdc++ -Wl,-Bstatic -lwinpthread -Wl,-Bdynamic")
    set(CMAKE_EXE_LINKER_FLAGS_INIT "${CMAKE_EXE_LINKER_FLAGS_INIT} ${_lcvr_static_rt}")
    set(CMAKE_SHARED_LINKER_FLAGS_INIT "${CMAKE_SHARED_LINKER_FLAGS_INIT} ${_lcvr_static_rt}")
    set(CMAKE_MODULE_LINKER_FLAGS_INIT "${CMAKE_MODULE_LINKER_FLAGS_INIT} ${_lcvr_static_rt}")
endif()
