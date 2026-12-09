#!/usr/bin/env bash
set -euo pipefail
export PATH="$PATH:/usr/bin"
# Usage: build-deps.sh CACHE PREFIX [linux|windows].
# Windows builds use portable llvm-mingw (UCRT) on either Windows (MSYS2 bash)
# or Linux (cross-compiling), with nasm, cmake, ninja and make on PATH.
script_path="$0"
raw_cache="${1:?cache directory required}"
raw_prefix="${2:?install prefix required}"
if command -v cygpath >/dev/null 2>&1; then
  script_path=$(cygpath -u "$script_path")
  raw_cache=$(cygpath -u "$raw_cache")
  raw_prefix=$(cygpath -u "$raw_prefix")
  if [[ -d /tmp && -w /tmp ]]; then
    export TMPDIR=/tmp
  fi
fi
script_dir=$(cd "$(dirname "$script_path")" && pwd)
repo_root=$(cd "$script_dir/../.." && pwd)
cache=$(realpath -m "$raw_cache")
prefix=$(realpath -m "$raw_prefix")
target=${3:-linux}
mkdir -p "$cache" "$prefix"
fetch() {
  local name=$1 url=$2 hash=$3
  if [[ ! -f "$cache/$name" ]]; then curl --fail --location "$url" -o "$cache/$name.partial"; mv "$cache/$name.partial" "$cache/$name"; fi
  echo "$hash  $cache/$name" | sha256sum --check --status
  tar -xf "$cache/$name" -C "$cache"
}
fetch SDL3-3.4.16.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-3.4.16/SDL3-3.4.16.tar.gz 7322236cd12090c3eb40b9728be4d49c76f66ad17d04369584d4ecad5cf77c68
fetch ffmpeg-9.0.2.tar.xz https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e

sdl_extra=()
if [[ "$target" == windows ]]; then
  if [[ -n "${LLVM_MINGW_ROOT:-}" ]]; then
    mingw_posix="$LLVM_MINGW_ROOT"
    if command -v cygpath >/dev/null 2>&1; then mingw_posix=$(cygpath -u "$LLVM_MINGW_ROOT"); fi
    export PATH="$mingw_posix/bin:$PATH"
  fi
  toolchain="$repo_root/overlay/cmake/llvm-mingw-x64.cmake"
  if command -v cygpath >/dev/null 2>&1; then
    toolchain=$(cygpath -m "$toolchain")
    sdl_prefix=$(cygpath -m "$prefix")
    sdl_src=$(cygpath -m "$cache/SDL3-3.4.16")
    sdl_build=$(cygpath -m "$cache/sdl-$target-build")
  else
    sdl_prefix="$prefix"
    sdl_src="$cache/SDL3-3.4.16"
    sdl_build="$cache/sdl-$target-build"
  fi
  sdl_extra+=(-DCMAKE_TOOLCHAIN_FILE="$toolchain")
  if [[ -n "${LLVM_MINGW_ROOT:-}" ]]; then
    mingw_cmake="$LLVM_MINGW_ROOT"
    if command -v cygpath >/dev/null 2>&1; then mingw_cmake=$(cygpath -m "$LLVM_MINGW_ROOT"); fi
    sdl_extra+=(-DLLVM_MINGW_ROOT="$mingw_cmake")
  fi
  cmake -S "$sdl_src" -B "$sdl_build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$sdl_prefix" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF "${sdl_extra[@]}"
  cmake --build "$sdl_build" --parallel 8
  cmake --install "$sdl_build"
else
  cmake -S "$cache/SDL3-3.4.16" -B "$cache/sdl-$target-build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TESTS=OFF
  cmake --build "$cache/sdl-$target-build" --parallel 8
  config="$cache/sdl-$target-build/include-config-release/build_config/SDL_build_config.h"
  grep -q '^#define SDL_VIDEO_DRIVER_X11 1' "$config" || { echo 'SDL X11 development dependencies missing.' >&2; exit 1; }
  grep -q '^#define SDL_VIDEO_DRIVER_WAYLAND 1' "$config" || { echo 'SDL Wayland/EGL development dependencies missing.' >&2; exit 1; }
  cmake --install "$cache/sdl-$target-build"
fi

rm -rf "$cache/ffmpeg-$target-build"
mkdir -p "$cache/ffmpeg-$target-build"
cd "$cache/ffmpeg-$target-build"
extra=()
make_extra=()
if [[ "$target" == windows ]]; then
  extra+=(--target-os=mingw64 --arch=x86_64
    --cc=x86_64-w64-mingw32-clang --cxx=x86_64-w64-mingw32-clang++
    --ar=llvm-ar --ranlib=llvm-ranlib --nm=llvm-nm --strip=llvm-strip
    --windres=x86_64-w64-mingw32-windres)
  make_extra+=(DLLTOOL=llvm-dlltool)
  if [[ "$(uname -s)" == Linux ]]; then
    extra+=(--enable-cross-compile --cross-prefix=x86_64-w64-mingw32-)
  fi
fi
"$cache/ffmpeg-9.0.2/configure" --prefix="$prefix" --enable-shared --disable-static --disable-autodetect --disable-programs --disable-doc --disable-debug --disable-network --disable-gpl --disable-nonfree --disable-everything --enable-avcodec --enable-avformat --enable-avutil --enable-swresample --enable-protocol=file --enable-demuxer=mp3,mov,ogg,flac,wav --enable-decoder=mp3,mp3float,aac,aac_fixed,vorbis,opus,flac,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le,pcm_u8,adpcm_ms,adpcm_ima_wav --enable-parser=mpegaudio,aac,vorbis,opus,flac "${extra[@]}"
make -j8 "${make_extra[@]}"
make install "${make_extra[@]}"
mkdir -p "$prefix/share/libertyvr-dependencies"
cp ffbuild/config.mak config.h "$prefix/share/libertyvr-dependencies/"
cp "$cache/ffmpeg-9.0.2/COPYING.LGPLv2.1" "$prefix/share/libertyvr-dependencies/FFMPEG_LICENSE.txt"
cp "$cache/SDL3-3.4.16/LICENSE.txt" "$prefix/share/libertyvr-dependencies/SDL_LICENSE.txt"
cp "$cache/SDL3-3.4.16.tar.gz" "$cache/ffmpeg-9.0.2.tar.xz" "$prefix/share/libertyvr-dependencies/"
