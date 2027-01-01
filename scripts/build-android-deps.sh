#!/bin/sh
# Builds SDL2, mbedTLS, libcurl and libwebp for the Android app into
# android/deps/<abi>. Needs the Android NDK (ANDROID_NDK_HOME), cmake, git.
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NDK=${ANDROID_NDK_HOME:?set ANDROID_NDK_HOME}
D=$ROOT/android/deps
SRC=$D/src
mkdir -p "$SRC"
get() { [ -d "$SRC/$1" ] || git clone -q --depth 1 --branch "$2" --recurse-submodules --shallow-submodules "$3" "$SRC/$1"; }
get SDL release-2.32.10 https://github.com/libsdl-org/SDL.git
get mbedtls "${MBEDTLS:-v3.6.8}" https://github.com/Mbed-TLS/mbedtls.git
# The app loads from several threads at once: without the locks mbedTLS mixes
# up its keys (failed connections, even crashes). curl must see the same setting.
for o in MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD; do python3 "$SRC/mbedtls/scripts/config.py" -f "$SRC/mbedtls/include/mbedtls/mbedtls_config.h" set $o; done
get curl "${CURL:-curl-8_24_0}" https://github.com/curl/curl.git
get libwebp v1.6.0 https://github.com/webmproject/libwebp.git
get dav1d 1.5.5 https://github.com/videolan/dav1d.git
get libavif v1.4.2 https://github.com/AOMediaCodec/libavif.git
for ABI in ${ABIS:-arm64-v8a x86_64}; do
  P=$D/$ABI
  build() { # name, options...
    n=$1; shift
    cmake -S "$SRC/$n" -B "$SRC/build-$n-$ABI" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
      -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON \
      -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$P" -DCMAKE_FIND_ROOT_PATH="$P" -DCMAKE_PREFIX_PATH="$P" \
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON "$@" > "$D/$n-$ABI.log" 2>&1 || { tail -40 "$D/$n-$ABI.log"; exit 1; }
    cmake --build "$SRC/build-$n-$ABI" >> "$D/$n-$ABI.log" 2>&1 || { tail -60 "$D/$n-$ABI.log"; exit 1; }
    cmake --install "$SRC/build-$n-$ABI" >> "$D/$n-$ABI.log" 2>&1
    echo "$n $ABI ok"
  }
  build SDL -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_TEST=OFF -DCMAKE_SHARED_LINKER_FLAGS=-Wl,-z,max-page-size=16384
  build mbedtls -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF
  build curl -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF -DBUILD_LIBCURL_DOCS=OFF \
    -DBUILD_MISC_DOCS=OFF -DENABLE_CURL_MANUAL=OFF -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DMBEDTLS_INCLUDE_DIR="$P/include" \
    -DMBEDTLS_LIBRARY="$P/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$P/lib/libmbedx509.a" -DMBEDCRYPTO_LIBRARY="$P/lib/libmbedcrypto.a" \
    -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_LIBIDN2=OFF -DCURL_ZLIB=ON -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF \
    -DUSE_NGHTTP2=OFF -DHTTP_ONLY=ON -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none
  build libwebp -DBUILD_SHARED_LIBS=OFF -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF -DWEBP_BUILD_GIF2WEBP=OFF \
    -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF
  # AVIF pictures: dav1d (meson) + libavif
  T=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin
  case $ABI in arm64-v8a) A=aarch64; F=aarch64;; x86_64) A=x86_64; F=x86_64;; esac
  cat > "$D/meson-$ABI.txt" <<EOF
[binaries]
c = '$T/$A-linux-android26-clang'
cpp = '$T/$A-linux-android26-clang++'
ar = '$T/llvm-ar'
strip = '$T/llvm-strip'
nasm = 'nasm'
[host_machine]
system = 'android'
cpu_family = '$F'
cpu = '$F'
endian = 'little'
EOF
  meson setup --wipe "$SRC/build-dav1d-$ABI" "$SRC/dav1d" --cross-file "$D/meson-$ABI.txt" --prefix "$P" --libdir lib --buildtype release \
    --default-library static -Denable_tools=false -Denable_tests=false > "$D/dav1d-$ABI.log" 2>&1 \
    && ninja -C "$SRC/build-dav1d-$ABI" install >> "$D/dav1d-$ABI.log" 2>&1 || { tail -40 "$D/dav1d-$ABI.log"; exit 1; }
  echo "dav1d $ABI ok"
  build libavif -DBUILD_SHARED_LIBS=OFF -DAVIF_CODEC_DAV1D=SYSTEM -DAVIF_LIBYUV=OFF -DAVIF_LIBSHARPYUV=OFF -DAVIF_BUILD_APPS=OFF -DAVIF_BUILD_TESTS=OFF \
    -DDAV1D_INCLUDE_DIR="$P/include" -DDAV1D_LIBRARY="$P/lib/libdav1d.a"
done
