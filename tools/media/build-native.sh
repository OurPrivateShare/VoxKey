#!/usr/bin/env bash
# Source-only recipe. Working files/binaries stay in this project's directory.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
src="$here/.work/ffmpeg-7.1.6"
test -f "$src/configure" || { echo "Run fetch_source.py with GnuPG first."; exit 2; }
mkdir -p "$here/.work/native-build" "$here/bundle/media" "$here/bundle/licenses"
cd "$here/.work/native-build"
kind=()
suffix=''
case "$(uname -s)" in MINGW*|MSYS*) kind=(--target-os=mingw32 --arch=x86_64 --enable-w32threads --disable-pthreads --cc=gcc --extra-cflags=-D_WIN32_WINNT=0x0601 --extra-ldflags=-static);suffix=.exe;; Linux*) kind=(--enable-pthreads);; *) echo 'Unsupported build host'; exit 2;; esac
if ! test -f ffbuild/config.mak; then
  bash "$src/configure" "${kind[@]}" --disable-autodetect --disable-network --disable-doc --disable-debug \
    --disable-shared --enable-static --disable-asm --disable-everything --disable-programs --enable-ffmpeg \
    --disable-avdevice --disable-postproc --disable-swscale --disable-os2threads \
    --disable-gpl --disable-nonfree --disable-version3 --enable-protocol=file,pipe \
    --enable-demuxer=mov,aac,ogg,aiff,matroska,mp3,wav,flac --enable-muxer=pcm_s16le \
    --enable-decoder=aac,aac_latm,alac,opus,vorbis,flac,mp3,mp3float,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_f32le,pcm_f32be,pcm_u8 \
    --enable-encoder=pcm_s16le --enable-parser=aac,aac_latm,opus,vorbis,flac,mpegaudio \
    --enable-filter=aresample,anull,aformat,atrim,abuffer,abuffersink
fi
"${MAKE:-make}" -j"${JOBS:-2}" SHELL=sh "ffmpeg$suffix"
cp "ffmpeg$suffix" "$here/bundle/media/VoxKeyMedia$suffix"
cp "$src/COPYING.LGPLv2.1" "$here/bundle/licenses/FFmpeg-COPYING.LGPLv2.1.txt"
cp "$here/.work/ffmpeg-7.1.6.tar.xz" "$here/.work/ffmpeg-7.1.6.tar.xz.asc" "$here/.work/ffmpeg-devel.asc" "$here/bundle/licenses/"
cp "$src/LICENSE.md" "$here/bundle/licenses/FFmpeg-LICENSE.md"
cp "$here/build-native.sh" "$here/fetch_source.py" "$here/fetch_make.py" "$here/bundle/licenses/"
if test "$suffix" = '.exe'; then cp "$here/../licenses/gcc-COPYING.RUNTIME.txt" "$here/../licenses/gcc-COPYING3.txt" "$here/bundle/licenses/"; fi
cp "$here/README.md" "$here/bundle/licenses/FFmpeg-build-and-notices.md"
