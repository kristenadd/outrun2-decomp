#!/bin/sh
# FFmpeg for the Android build (the Bink title movie and Vorbis, as the iOS build's): static
# libraries for armeabi-v7a (the Arcade1Up cabinet) or arm64-v8a, from the FFmpeg source the
# iOS dependency script fetches, into build/android-dependencies/<abi>.
#   sh android/tools/build-ffmpeg.sh [armeabi-v7a|arm64-v8a]
set -eu
abi=${1:-armeabi-v7a}
root=$(cd "$(dirname "$0")/../.." && pwd)
ndk=${ANDROID_NDK_HOME:-$HOME/Library/Android/sdk/ndk/29.0.14206865}
api=24
toolchain="$ndk/toolchains/llvm/prebuilt/darwin-x86_64"
case "$abi" in
    armeabi-v7a) arch=arm;cpu=armv7-a;cc="$toolchain/bin/armv7a-linux-androideabi$api-clang";extra="-mfpu=neon -mfloat-abi=softfp";;
    arm64-v8a) arch=aarch64;cpu=armv8-a;cc="$toolchain/bin/aarch64-linux-android$api-clang";extra="";;
    *) echo "unknown ABI $abi" >&2;exit 1;;
esac
source="$root/build/dependency-sources/ffmpeg-8.0"
[ -d "$source" ] || { echo "FFmpeg source not found at $source (sh ios/tools/build-dependencies.sh fetches it)" >&2;exit 1; }
work="$root/build/dependency-build/android-$abi/ffmpeg"
prefix="$root/build/android-dependencies/$abi"
rm -rf "$work";mkdir -p "$work" "$prefix"
cp -R "$source/." "$work"
cd "$work"
make distclean >/dev/null 2>&1 || true   # the shared source may hold another platform's objects
./configure --prefix="$prefix" \
    --enable-cross-compile --target-os=android --arch=$arch --cpu=$cpu \
    --cc="$cc" --cxx="${cc}++" --ar="$toolchain/bin/llvm-ar" --nm="$toolchain/bin/llvm-nm" --ranlib="$toolchain/bin/llvm-ranlib" \
    --strip="$toolchain/bin/llvm-strip" --extra-cflags="-fPIC $extra" \
    --disable-shared --enable-static --enable-pic \
    --disable-programs --disable-doc --disable-everything --disable-autodetect \
    --enable-decoder=bink,binkaudio_dct,binkaudio_rdft,pcm_s16le,vorbis \
    --enable-demuxer=bink,ogg --enable-protocol=file --enable-swscale --enable-swresample
make -j 8
make install
printf 'FFmpeg for %s installed in %s\n' "$abi" "$prefix"
