#!/usr/bin/env bash
# Cross-builds the OpenCASCADE modules TabCAD uses as static libraries.
# Usage: build-occt-android.sh <abi> <install prefix>
# Based on android/scripts/setup-deps.sh from Materializr (GPL-3.0),
# https://github.com/materializr-cad/materializr
set -euo pipefail
ABI="$1"; PREFIX="$2"
NDK="${ANDROID_NDK_ROOT:?ANDROID_NDK_ROOT is not set}"
TAG=V7_9_3
SHA=5ecf094ec6b12d5413dfb851d8c3590c354058aee556e32e408bdfbf8c357d57
WORK="$(mktemp -d)"; trap 'rm -rf "$WORK"' EXIT
curl -fsSL --retry 3 -o "$WORK/occt.tar.gz" "https://github.com/Open-Cascade-SAS/OCCT/archive/refs/tags/$TAG.tar.gz"
echo "$SHA  $WORK/occt.tar.gz" | sha256sum -c -
tar -xzf "$WORK/occt.tar.gz" -C "$WORK"
cmake -S "$WORK/OCCT-${TAG#V}" -B "$WORK/build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI="$ABI" -DANDROID_PLATFORM=android-28 -DANDROID_STL=c++_shared \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
  -DCMAKE_CXX_FLAGS="-ffunction-sections -fdata-sections" -DBUILD_LIBRARY_TYPE=Static \
  -DBUILD_RELEASE_DISABLE_EXCEPTIONS=OFF \
  -DBUILD_MODULE_FoundationClasses=ON -DBUILD_MODULE_ModelingData=ON -DBUILD_MODULE_ModelingAlgorithms=ON \
  -DBUILD_MODULE_Visualization=OFF -DBUILD_MODULE_ApplicationFramework=OFF \
  -DBUILD_MODULE_DataExchange=OFF -DBUILD_MODULE_DETools=OFF -DBUILD_MODULE_Draw=OFF \
  -DUSE_FREETYPE=OFF -DUSE_TK=OFF -DUSE_TCL=OFF -DUSE_TBB=OFF -DUSE_OPENGL=OFF -DUSE_GLES2=OFF -DUSE_XLIB=OFF
cmake --build "$WORK/build" --target install -j"$(nproc)"
ls "$PREFIX/lib"/libTKFillet.a "$PREFIX/include/opencascade/Standard.hxx"
