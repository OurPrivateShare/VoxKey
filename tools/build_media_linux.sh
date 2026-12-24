#!/bin/sh
# FFmpeg source tree from Debian's signed ffmpeg 7:5.1.9-0+deb12u1.
# Produces a standalone LGPL tool. No GPL/nonfree, external codec libraries,
# network protocols, video decoders/encoders or architecture-native flags.
set -eu
[ "$#" -eq 2 ] || { echo "usage: build_media_linux.sh FFmpeg_SOURCE NEW_BUILD_DIR" >&2; exit 2; }
src=$(cd "$1" && pwd)
work=$2
mkdir "$work"
cd "$work"
"$src/configure" --disable-autodetect --disable-everything --disable-network \
 --disable-gpl --disable-nonfree --disable-version3 --disable-doc --disable-debug \
 --disable-programs --enable-ffmpeg --disable-x86asm --disable-avdevice \
 --disable-postproc --disable-swscale --disable-shared --enable-static \
 --enable-protocol=file,pipe --enable-muxer=wav,pcm_s16le \
 --enable-demuxer=mov,ogg,matroska,avi,asf,mpegps,mpegts,flv,mp3,wav,w64,flac,aac,ac3,eac3,aiff,caf,ape,amr,ac4 \
 --enable-parser=aac,aac_latm,mpegaudio,ac3,flac,opus,vorbis \
 --enable-decoder=aac,aac_fixed,aac_latm,alac,ac3,eac3,flac,mp3float,mp3,mp2float,vorbis,opus,ape,amrnb,amrwb,wmav1,wmav2,wmapro,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_u8,pcm_f32le,pcm_f64le,pcm_alaw,pcm_mulaw \
 --enable-encoder=pcm_s16le --enable-filter=aresample,aformat,anull,atrim \
 --enable-bsf=aac_adtstoasc --enable-small
make -j"${JOBS:-3}" ffmpeg
./ffmpeg -L |grep -q 'Lesser General Public License'
./ffmpeg -hide_banner -protocols | grep -E '^  (http|https|tcp|udp|rtmp|rtsp|ftp|crypto)$' && { echo 'unsafe network protocol' >&2; exit 1; } || :
cp ffmpeg VoxKeyMedia
