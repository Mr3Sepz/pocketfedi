cmake_minimum_required(VERSION 3.18)
project(pocketfedi_android C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../../../..)
set(P ${ROOT}/android/deps/${ANDROID_ABI}) # built by scripts/build-android-deps.sh

file(READ ${ROOT}/CMakeLists.txt TOP)
string(REGEX MATCH "project\\(pocketfedi VERSION ([0-9.]+)" _ "${TOP}")
set(VERSION ${CMAKE_MATCH_1})

add_library(SDL2 SHARED IMPORTED)
set_target_properties(SDL2 PROPERTIES IMPORTED_LOCATION ${P}/lib/libSDL2.so)

file(GLOB SRC ${ROOT}/src/*.cpp ${ROOT}/src/*.c)
add_library(main SHARED ${SRC})
target_include_directories(main PRIVATE ${ROOT}/src ${ROOT}/third_party ${P}/include ${P}/include/SDL2)
target_compile_definitions(main PRIVATE CURL_STATICLIB POCKETFEDI_WEBP POCKETFEDI_AVIF POCKETFEDI_VERSION="${VERSION}")
target_compile_options(main PRIVATE -fexceptions -frtti -Wno-unused-parameter)
target_link_libraries(main PRIVATE SDL2 ${P}/lib/libcurl.a ${P}/lib/libmbedtls.a ${P}/lib/libmbedx509.a ${P}/lib/libmbedcrypto.a
    ${P}/lib/libwebpdemux.a ${P}/lib/libwebp.a ${P}/lib/libsharpyuv.a ${P}/lib/libavif.a ${P}/lib/libdav1d.a z android log dl m)
foreach(extra everest p256m)
  if(EXISTS ${P}/lib/lib${extra}.a)
    target_link_libraries(main PRIVATE ${P}/lib/lib${extra}.a)
  endif()
endforeach()
target_link_options(main PRIVATE -Wl,-z,max-page-size=16384)
# libSDL2.so goes into the APK
add_custom_command(TARGET main POST_BUILD COMMAND ${CMAKE_COMMAND} -E copy_if_different ${P}/lib/libSDL2.so $<TARGET_FILE_DIR:main>/libSDL2.so)
