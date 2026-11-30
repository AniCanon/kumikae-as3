#!/bin/sh
# Build the optional compiler-free AS3 debugger used by tagged Android ARM64 debug exports.
set -eu
if [ "$#" -ne 1 ] || [ ! -f "${ANDROID_NDK_HOME:-}/build/cmake/android.toolchain.cmake" ]; then
	echo "usage: ANDROID_NDK_HOME=<installed NDK> $0 <godot-cpp checkout>" >&2
	exit 2
fi
here=$(cd "$(dirname "$0")/.." && pwd)
build="$here/build-android-debugger"
out="$here/tests/godot_project/bin/debug/android/arm64-v8a"
cmake -S "$here" -B "$build" -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" \
	-DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static -DCMAKE_BUILD_TYPE=Release \
	-DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG -g0" -DKAS3_GODOT_CPP="$1" -DGODOTCPP_API_VERSION=4.7 \
	-DKAS3_RUNTIME_ONLY=ON -DKAS3_MOBILE_SOURCE_DEBUGGER=ON -DKAS3_GODOT_OUTPUT="$out"
cmake --build "$build" --target kas3_godot -j"${KAS3_JOBS:-8}"
