#!/usr/bin/env bash
set -euo pipefail

# Run in the pinned FFmpeg source directory with MSYS2 MINGW64 in PATH.
./configure --target-os=mingw32 --arch=x86_64 --extra-version=zbox-d7643a0fe3 \
  --enable-shared --disable-static --enable-version3 --disable-everything \
  --disable-autodetect --disable-debug --disable-doc --disable-network \
  --disable-avdevice --enable-mediafoundation --enable-d3d11va \
  --extra-ldflags='-static-libgcc -Wl,--no-insert-timestamp' \
  --enable-protocol=file,pipe \
  --enable-demuxer=rawvideo,mov,pcm_f32le,image2,bmp_pipe,gif \
  --enable-muxer=mov,mp4,image2,gif,null \
  --enable-decoder=rawvideo,h264,hevc,aac,pcm_f32le,bmp,gif,wrapped_avframe \
  --enable-encoder=h264_mf,hevc_mf,aac,bmp,gif,wrapped_avframe,pcm_s16le \
  --enable-parser=h264,hevc,aac \
  --enable-filter=scale,format,aresample,aformat,apad,palettegen,paletteuse,trim,atrim,null,anull
make -r -j 8
