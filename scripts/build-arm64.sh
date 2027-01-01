#!/bin/sh
# Builds pocketfedi for 64-bit ARM handhelds (H700, RK3326, RK3566 ...).
#
# Needs: cmake, git, python3 with `pip install ziglang meson`, ninja.
# Zig targets glibc 2.28, so the binary also runs on older firmwares.
# SDL2 is only built as a link target: on the device the firmware's own
# libSDL2-2.0.so.0 is used. mbedTLS and libcurl are linked statically, so the
# port does not depend on the firmware's OpenSSL/curl (muOS may not ship them).
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=${WORK:-$ROOT/build-deps}
PREFIX=$WORK/arm64
SDL_VERSION=release-2.28.5
MBEDTLS_VERSION=v3.6.2
CURL_VERSION=curl-8_11_1
WEBP_VERSION=v1.4.0
DAV1D_VERSION=1.5.5
AVIF_VERSION=v1.4.2
TC="$ROOT/cmake/aarch64-zig.cmake"
J=$(nproc)
mkdir -p "$WORK" "$PREFIX"

if [ ! -f "$PREFIX/lib/libSDL2-2.0.so" ]; then
  [ -d "$WORK/SDL2" ] || git clone --depth 1 --branch $SDL_VERSION \
      https://github.com/libsdl-org/SDL.git "$WORK/SDL2"
  cmake -S "$WORK/SDL2" -B "$WORK/SDL2/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release \
    -DSDL_STATIC=OFF -DSDL_TEST=OFF -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_KMSDRM=OFF \
    -DSDL_OPENGL=OFF -DSDL_OPENGLES=OFF -DSDL_VULKAN=OFF -DSDL_ALSA=OFF \
    -DSDL_PULSEAUDIO=OFF -DSDL_PIPEWIRE=OFF -DSDL_JACK=OFF -DSDL_SNDIO=OFF \
    -DSDL_LIBUDEV=OFF -DSDL_DBUS=OFF -DSDL_IBUS=OFF -DSDL_LIBSAMPLERATE=OFF
  cmake --build "$WORK/SDL2/build-arm64" -j"$J"
  cmake --install "$WORK/SDL2/build-arm64"
fi

# The app loads from several threads at once: without the locks mbedTLS mixes
# up its keys (failed connections, even crashes). curl must see the same setting.
if ! grep -q "^#define MBEDTLS_THREADING_C" "$PREFIX/include/mbedtls/mbedtls_config.h" 2>/dev/null; then
  rm -f "$PREFIX/lib/libmbedtls.a" "$PREFIX/lib/libcurl.a"
fi
if [ ! -f "$PREFIX/lib/libmbedtls.a" ]; then
  [ -d "$WORK/mbedtls" ] || git clone --depth 1 --branch $MBEDTLS_VERSION \
      --recurse-submodules --shallow-submodules \
      https://github.com/Mbed-TLS/mbedtls.git "$WORK/mbedtls"
  for o in MBEDTLS_THREADING_C MBEDTLS_THREADING_PTHREAD; do
    python3 "$WORK/mbedtls/scripts/config.py" -f "$WORK/mbedtls/include/mbedtls/mbedtls_config.h" set $o
  done
  cmake -S "$WORK/mbedtls" -B "$WORK/mbedtls/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release \
    -DENABLE_TESTING=OFF -DENABLE_PROGRAMS=OFF -DMBEDTLS_FATAL_WARNINGS=OFF -DUSE_SHARED_MBEDTLS_LIBRARY=OFF \
    -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  cmake --build "$WORK/mbedtls/build-arm64" -j"$J"
  cmake --install "$WORK/mbedtls/build-arm64"
fi

if [ ! -f "$PREFIX/lib/libcurl.a" ]; then
  [ -d "$WORK/curl" ] || git clone --depth 1 --branch $CURL_VERSION \
      https://github.com/curl/curl.git "$WORK/curl"
  cmake -S "$WORK/curl" -B "$WORK/curl/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_STATIC_LIBS=ON -DBUILD_CURL_EXE=OFF -DBUILD_TESTING=OFF \
    -DCURL_USE_MBEDTLS=ON -DCURL_USE_OPENSSL=OFF -DMBEDTLS_INCLUDE_DIR="$PREFIX/include" \
    -DMBEDTLS_LIBRARY="$PREFIX/lib/libmbedtls.a" -DMBEDX509_LIBRARY="$PREFIX/lib/libmbedx509.a" \
    -DMBEDCRYPTO_LIBRARY="$PREFIX/lib/libmbedcrypto.a" \
    -DCURL_USE_LIBPSL=OFF -DCURL_USE_LIBSSH2=OFF -DUSE_LIBIDN2=OFF -DCURL_ZLIB=OFF \
    -DCURL_BROTLI=OFF -DCURL_ZSTD=OFF -DUSE_NGHTTP2=OFF -DCURL_DISABLE_LDAP=ON \
    -DENABLE_UNIX_SOCKETS=OFF -DCURL_CA_BUNDLE=none -DCURL_CA_PATH=none \
    -DHTTP_ONLY=ON -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  cmake --build "$WORK/curl/build-arm64" -j"$J"
  cmake --install "$WORK/curl/build-arm64"
fi

if [ ! -f "$PREFIX/lib/libwebp.a" ]; then
  [ -d "$WORK/libwebp" ] || git clone --depth 1 --branch $WEBP_VERSION \
      https://github.com/webmproject/libwebp.git "$WORK/libwebp"
  cmake -S "$WORK/libwebp" -B "$WORK/libwebp/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" \
    -DCMAKE_INSTALL_PREFIX="$PREFIX" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
    -DWEBP_BUILD_ANIM_UTILS=OFF -DWEBP_BUILD_CWEBP=OFF -DWEBP_BUILD_DWEBP=OFF \
    -DWEBP_BUILD_GIF2WEBP=OFF -DWEBP_BUILD_IMG2WEBP=OFF -DWEBP_BUILD_VWEBP=OFF \
    -DWEBP_BUILD_WEBPINFO=OFF -DWEBP_BUILD_WEBPMUX=OFF -DWEBP_BUILD_EXTRAS=OFF \
    -DWEBP_BUILD_LIBWEBPMUX=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  cmake --build "$WORK/libwebp/build-arm64" -j"$J"
  cmake --install "$WORK/libwebp/build-arm64"
fi

if [ ! -f "$PREFIX/lib/libavif.a" ]; then
  [ -d "$WORK/dav1d" ] || git clone --depth 1 --branch $DAV1D_VERSION https://github.com/videolan/dav1d.git "$WORK/dav1d"
  [ -d "$WORK/libavif" ] || git clone --depth 1 --branch $AVIF_VERSION https://github.com/AOMediaCodec/libavif.git "$WORK/libavif"
  cat > "$WORK/meson-arm64.txt" <<EOF
[binaries]
c = '$ROOT/cmake/zig/cc'
cpp = '$ROOT/cmake/zig/c++'
ar = 'ar'
strip = 'true'
[host_machine]
system = 'linux'
cpu_family = 'aarch64'
cpu = 'aarch64'
endian = 'little'
EOF
  meson setup --wipe "$WORK/dav1d/build-arm64" "$WORK/dav1d" --cross-file "$WORK/meson-arm64.txt" --prefix "$PREFIX" --libdir lib \
    --buildtype release --default-library static -Denable_tools=false -Denable_tests=false
  ninja -C "$WORK/dav1d/build-arm64" install
  cmake -S "$WORK/libavif" -B "$WORK/libavif/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" -DCMAKE_INSTALL_PREFIX="$PREFIX" \
    -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF -DAVIF_CODEC_DAV1D=SYSTEM -DAVIF_LIBYUV=OFF \
    -DAVIF_LIBSHARPYUV=OFF -DAVIF_BUILD_APPS=OFF -DAVIF_BUILD_TESTS=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
    -DDAV1D_INCLUDE_DIR="$PREFIX/include" -DDAV1D_LIBRARY="$PREFIX/lib/libdav1d.a"
  cmake --build "$WORK/libavif/build-arm64" -j"$J"
  cmake --install "$WORK/libavif/build-arm64"
fi

cmake -S "$ROOT" -B "$ROOT/build-arm64" -DCMAKE_TOOLCHAIN_FILE="$TC" \
  -DCMAKE_PREFIX_PATH="$PREFIX" -DCMAKE_BUILD_TYPE=Release -DPOCKETFEDI_STATIC_CURL=ON
cmake --build "$ROOT/build-arm64" -j"$J"

"$ROOT/scripts/package.sh" "$ROOT/build-arm64/pocketfedi"
