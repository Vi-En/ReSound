#!/usr/bin/env bash
set -euo pipefail

# Builds libsodium and libopus for Android NDK ABIs, then builds the ReSound APK via Gradle.
# Requirements:
#   - ANDROID_SDK_ROOT (or ANDROID_HOME) with platform 35 & build-tools
#   - ANDROID_NDK_HOME pointing to NDK r27+
#   - cmake, ninja, curl/git, JDK 17+

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
DEPS_DIR="${RESOUND_DEPS_DIR:-${ROOT_DIR}/android/deps}"
WORK_DIR="${ROOT_DIR}/build/android-deps-src"
NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-}}"

OPUS_VER="1.5.2"
SODIUM_VER="1.0.20"

if [[ -z "${NDK}" || ! -d "${NDK}" ]]; then
    echo "Error: Set ANDROID_NDK_HOME to your Android NDK r27+ directory."
    echo "On Arch/CachyOS: install android-ndk or use Android Studio SDK Manager,"
    echo "or push this repo to GitHub to build the APK automatically via .github/workflows/build-android.yml."
    exit 1
fi

mkdir -p "${WORK_DIR}" "${DEPS_DIR}"

if [[ ! -d "${WORK_DIR}/opus-${OPUS_VER}" ]]; then
    curl -fsSL "https://downloads.xiph.org/releases/opus/opus-${OPUS_VER}.tar.gz" | tar -xz -C "${WORK_DIR}"
fi

if [[ ! -d "${WORK_DIR}/libsodium-${SODIUM_VER}" ]]; then
    curl -fsSL "https://download.libsodium.org/libsodium/releases/libsodium-${SODIUM_VER}.tar.gz" | tar -xz -C "${WORK_DIR}"
fi

build_opus_abi() {
    local abi="$1"
    local out="${DEPS_DIR}/${abi}"
    if [[ -f "${out}/lib/libopus.a" ]]; then
        echo "[opus] ${abi} already built."
        return
    fi
    echo "[opus] Building ${abi}..."
    cmake -S "${WORK_DIR}/opus-${OPUS_VER}" -B "${WORK_DIR}/opus-build-${abi}" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="${NDK}/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="${abi}" \
        -DANDROID_PLATFORM=android-26 \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_INSTALL_PREFIX="${out}" \
        -DOPUS_BUILD_TESTING=OFF \
        -DOPUS_BUILD_PROGRAMS=OFF \
        -DBUILD_SHARED_LIBS=OFF
    cmake --build "${WORK_DIR}/opus-build-${abi}" --target install
}

build_sodium_abi() {
    local abi="$1"
    local script_name="$2"
    local out="${DEPS_DIR}/${abi}"
    if [[ -f "${out}/lib/libsodium.a" ]]; then
        echo "[sodium] ${abi} already built."
        return
    fi
    echo "[sodium] Building ${abi}..."
    (
        cd "${WORK_DIR}/libsodium-${SODIUM_VER}"
        export ANDROID_NDK_HOME="${NDK}"
        export NDK_PLATFORM="android-26"
        sed -i 's/android-19/android-26/g; s/android-21/android-26/g' dist-build/android-*.sh
        ./dist-build/"${script_name}"
        mkdir -p "${out}/lib" "${out}/include"
        case "${abi}" in
            arm64-v8a)   cp -r libsodium-android-armv8-a+crypto/* "${out}/" ;;
            armeabi-v7a) cp -r libsodium-android-armv7-a/* "${out}/" ;;
            x86_64)      cp -r libsodium-android-westmere/* "${out}/" ;;
        esac
    )
}

build_opus_abi "arm64-v8a"
build_opus_abi "armeabi-v7a"
build_opus_abi "x86_64"

build_sodium_abi "arm64-v8a" "android-armv8-a.sh"
build_sodium_abi "armeabi-v7a" "android-armv7-a.sh"
build_sodium_abi "x86_64" "android-x86_64.sh"

echo "[gradle] Building ReSound Android APK..."
cd "${ROOT_DIR}/android"
export RESOUND_DEPS_DIR="${DEPS_DIR}"
if [[ -x "./gradlew" ]]; then
    ./gradlew assembleDebug
else
    gradle assembleDebug
fi

echo "Done! APK output under android/app/build/outputs/apk/debug/"
