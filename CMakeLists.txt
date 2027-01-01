cmake_minimum_required(VERSION 3.16)
project(pocketfedi VERSION 0.8.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# ON for the handheld build: libcurl + mbedTLS + libwebp linked statically
# from CMAKE_PREFIX_PATH (see scripts/build-arm64.sh).
option(POCKETFEDI_STATIC_CURL "Link static libcurl/mbedTLS/libwebp from the prefix" OFF)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED IMPORTED_TARGET sdl2)
find_package(Threads REQUIRED)

add_executable(pocketfedi
  src/main.cpp
  src/App.cpp
  src/Config.cpp
  src/Http.cpp
  src/Images.cpp
  src/ImageUtil.cpp
  src/Jobs.cpp
  src/Model.cpp
  src/RichTextParse.cpp
  src/Sources.cpp
  src/Text.cpp
  src/Views.cpp
  src/Cards.cpp
  src/Icons.cpp
  src/Touch.cpp
  src/Accounts.cpp
  src/Search.cpp
  src/Random.cpp
  src/Media.cpp
  src/MediaList.cpp
  src/Order.cpp
  src/Loading.cpp
  src/Platform.cpp
  src/Compose.cpp
  src/Video.cpp
  src/VideoView.cpp
  src/stb_write_impl.c
  src/tests.cpp
)
target_include_directories(pocketfedi PRIVATE src third_party)
target_compile_definitions(pocketfedi PRIVATE POCKETFEDI_VERSION="${PROJECT_VERSION}")
target_link_libraries(pocketfedi PRIVATE PkgConfig::SDL2 Threads::Threads m ${CMAKE_DL_LIBS})

if(POCKETFEDI_STATIC_CURL)
  set(P ${CMAKE_PREFIX_PATH})
  target_include_directories(pocketfedi PRIVATE ${P}/include)
  target_link_libraries(pocketfedi PRIVATE
    ${P}/lib/libcurl.a ${P}/lib/libmbedtls.a ${P}/lib/libmbedx509.a ${P}/lib/libmbedcrypto.a
    ${P}/lib/libwebpdemux.a ${P}/lib/libwebp.a ${P}/lib/libsharpyuv.a)
  foreach(extra everest p256m)
    if(EXISTS ${P}/lib/lib${extra}.a)
      target_link_libraries(pocketfedi PRIVATE ${P}/lib/lib${extra}.a)
    endif()
  endforeach()
  target_compile_definitions(pocketfedi PRIVATE CURL_STATICLIB POCKETFEDI_WEBP)
  if(EXISTS ${P}/lib/libavif.a)
    target_link_libraries(pocketfedi PRIVATE ${P}/lib/libavif.a ${P}/lib/libdav1d.a)
    target_compile_definitions(pocketfedi PRIVATE POCKETFEDI_AVIF)
  endif()
else()
  pkg_check_modules(CURL REQUIRED IMPORTED_TARGET libcurl)
  target_link_libraries(pocketfedi PRIVATE PkgConfig::CURL)
  pkg_check_modules(WEBP IMPORTED_TARGET libwebpdemux libwebp)
  if(WEBP_FOUND)
    target_link_libraries(pocketfedi PRIVATE PkgConfig::WEBP)
    target_compile_definitions(pocketfedi PRIVATE POCKETFEDI_WEBP)
  endif()
  pkg_check_modules(AVIF IMPORTED_TARGET libavif)
  if(AVIF_FOUND)
    target_link_libraries(pocketfedi PRIVATE PkgConfig::AVIF)
    target_compile_definitions(pocketfedi PRIVATE POCKETFEDI_AVIF)
  endif()
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(pocketfedi PRIVATE -Wall -Wextra -Wno-unused-parameter)
  set_source_files_properties(src/ImageUtil.cpp src/Text.cpp src/stb_write_impl.c
    PROPERTIES COMPILE_OPTIONS "-Wno-unused-function;-Wno-missing-field-initializers;-Wno-sign-compare")
endif()

# Small binaries for handhelds: strip symbols in release builds.
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_link_options(pocketfedi PRIVATE -s)
endif()
