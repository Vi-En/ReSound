cmake_minimum_required(VERSION 3.22.1)
project(resound_android LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(RESOUND_CORE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../../core")

if(NOT DEFINED RESOUND_DEPS_DIR)
    set(RESOUND_DEPS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../../deps")
endif()

set(DEP_PREFIX "${RESOUND_DEPS_DIR}/${ANDROID_ABI}")

if(NOT EXISTS "${DEP_PREFIX}/include/opus/opus.h" OR NOT EXISTS "${DEP_PREFIX}/include/sodium.h")
    message(FATAL_ERROR
        "Missing prebuilt Android dependencies for ABI ${ANDROID_ABI} at ${DEP_PREFIX}.\n"
        "Run scripts/build-android.sh first to cross-compile libopus and libsodium for Android NDK.")
endif()

add_library(opus STATIC IMPORTED)
set_target_properties(opus PROPERTIES IMPORTED_LOCATION "${DEP_PREFIX}/lib/libopus.a")

add_library(sodium STATIC IMPORTED)
set_target_properties(sodium PROPERTIES IMPORTED_LOCATION "${DEP_PREFIX}/lib/libsodium.a")

add_library(resound_android SHARED
    "${RESOUND_CORE_DIR}/src/lan_guard.cpp"
    "${RESOUND_CORE_DIR}/src/protocol.cpp"
    "${RESOUND_CORE_DIR}/src/crypto.cpp"
    "${RESOUND_CORE_DIR}/src/codec.cpp"
    "${RESOUND_CORE_DIR}/src/jitter_buffer.cpp"
    "${RESOUND_CORE_DIR}/src/denoiser.cpp"
    "${RESOUND_CORE_DIR}/src/pairing.cpp"
    "${RESOUND_CORE_DIR}/src/transport.cpp"
    "${RESOUND_CORE_DIR}/src/engine.cpp"
    aaudio_backend.cpp
    jni_bridge.cpp
)

target_include_directories(resound_android PRIVATE
    "${RESOUND_CORE_DIR}/include"
    "${DEP_PREFIX}/include"
)

target_compile_definitions(resound_android PRIVATE
    RESOUND_HAVE_RNNOISE=0
)

target_compile_options(resound_android PRIVATE -O3 -Wall -Wextra)

target_link_libraries(resound_android
    opus
    sodium
    aaudio
    log
)
