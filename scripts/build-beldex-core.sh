#!/usr/bin/env bash
# Builds Beldex core's wallet library (libwallet_merged.a) for beldex-gui.
#
#   ./scripts/build-beldex-core.sh                       # for this machine
#   JOBS=4 ./scripts/build-beldex-core.sh
#   BELDEX_TARGET=win64 ./scripts/build-beldex-core.sh    # Windows x64, cross-compiled on Linux (needs
#                                                          # g++-mingw-w64-x86-64-posix); output in build/win64
#
# BELDEX_ARCH sets the CPU target (-march). The default, "default", builds for any CPU of the architecture:
# core's own default is "native", which ties the binaries to the build machine's CPU and makes them crash
# ("illegal instruction") on older ones. BELDEX_ARCH=native only for a build that stays on this machine.
#
# BUILD_STATIC_DEPS downloads and statically builds Beldex's dependencies (boost, openssl,
# sodium, zmq, sqlite, curl, …) so the GUI binary has no runtime dependency on them. The
# first run takes a while; later runs are incremental.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
SRC="${BELDEX_SOURCE_DIR:-$ROOT/external/beldex}"
TARGET="${BELDEX_TARGET:-native}"
case "$TARGET" in
    native) BUILD="${BELDEX_BUILD_DIR:-$SRC/build/release}" ;;
    win64)  BUILD="${BELDEX_BUILD_DIR:-$SRC/build/win64}" ;;   # core's supported Windows route: MinGW cross build
    *) echo "unknown BELDEX_TARGET=$TARGET (native, win64)" >&2; exit 1 ;;
esac
JOBS="${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu)}"

if [ ! -f "$SRC/src/wallet/api/wallet2_api.h" ]; then
    echo "Beldex core not found at $SRC — run: git submodule update --init --recursive" >&2
    exit 1
fi

# Host tools the static dependency builds need (eudev needs gperf on Linux).
missing=()
for tool in cmake make git autoreconf libtoolize pkg-config gperf; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done
[ "$TARGET" = win64 ] && ! command -v x86_64-w64-mingw32-g++-posix >/dev/null && missing+=("x86_64-w64-mingw32-g++-posix (apt: g++-mingw-w64-x86-64-posix)")
if [ "$(uname)" = "Linux" ] && [ ${#missing[@]} -gt 0 ]; then
    echo "Missing build tools: ${missing[*]}" >&2
    echo "Debian/Ubuntu: sudo apt install build-essential cmake git autoconf automake libtool pkg-config gperf" >&2
    exit 1
fi

# CMake caches absolute paths. If the checkout was moved, the old build dir cannot be reused;
# the GUI only needs the finished libraries, so keep them unless asked to rebuild.
CACHE="$BUILD/CMakeCache.txt"
if [ -f "$CACHE" ] && ! grep -qx "CMAKE_HOME_DIRECTORY:INTERNAL=$SRC" "$CACHE"; then
    if [ -f "$BUILD/src/wallet/api/libwallet_merged.a" ] && [ "${FORCE_REBUILD:-0}" != 1 ]; then
        echo "==> $BUILD was configured in another location but libwallet_merged.a is already built; reusing it."
        echo "    (FORCE_REBUILD=1 $0 rebuilds Beldex core from scratch.)"
        exit 0
    fi
    echo "==> Build dir was configured elsewhere; starting a clean Beldex core build"
    rm -rf "$BUILD"
fi

echo "==> Initialising Beldex core submodules"
git -C "$SRC" submodule update --init --recursive --depth 1

# Local fixes to Beldex core that beldex-gui relies on (each one is also meant for upstream).
# They stack: a later one may change lines an earlier one added, and then only the newest applied patch can be
# recognised by reversing it. So look for that one from the end; it and everything before it are in place.
PATCHES=("$ROOT"/scripts/patches/*.patch)
applied=0
for ((i = ${#PATCHES[@]}; i > 0; --i)); do
    if git -C "$SRC" apply --reverse --check "${PATCHES[i-1]}" 2>/dev/null; then applied=$i; break; fi
done
for ((i = 0; i < ${#PATCHES[@]}; ++i)); do
    if [ "$i" -lt "$applied" ]; then
        echo "==> Patch already applied: $(basename "${PATCHES[i]}")"
    else
        echo "==> Applying patch: $(basename "${PATCHES[i]}")"
        git -C "$SRC" apply "${PATCHES[i]}"
    fi
done

# Beldex's static curl build auto-detects the host's zstd; programs linking it (beldexd) then need -lzstd.
EXTRA_LIBS_ARG=""
if [ "$TARGET" = native ] && [ "$(uname)" = "Linux" ] && { [ -e /usr/lib/x86_64-linux-gnu/libzstd.so ] || [ -e /usr/lib/libzstd.so ] || ldconfig -p 2>/dev/null | grep -q libzstd; }; then
    EXTRA_LIBS_ARG="-DCMAKE_CXX_STANDARD_LIBRARIES=-lzstd"
fi

# CMake 4 (Homebrew, MSYS2) refuses projects declaring cmake_minimum_required < 3.5, which Beldex core's
# bundled libuv still does. The env var also reaches the static-deps sub-builds; CMake 3 ignores it.
export CMAKE_POLICY_VERSION_MINIMUM=3.5

# macOS: core's static deps pass -isysroot ${CMAKE_OSX_SYSROOT}; when that is empty the next flag is taken as
# the sysroot and the C++ headers vanish ("'cstddef' file not found"). Give it the SDK explicitly.
SYSROOT_ARG=""
JIT_ARG=""
if [ "$TARGET" = native ] && [ "$(uname)" = "Darwin" ]; then
    SYSROOT_ARG="-DCMAKE_OSX_SYSROOT=$(xcrun --sdk macosx --show-sdk-path)"
    # RandomX's arm64 JIT assembly lacks macOS's leading-underscore symbol names, so it can't link on Apple
    # Silicon. Use RandomX's interpreter there (same results; core's release-full-static does the same).
    [ "$(uname -m)" = "arm64" ] && JIT_ARG="-DRANDOMX_ENABLE_JIT=OFF"
fi

# Windows (MSYS2): Ninja runs the static-deps build steps through cmd.exe, where "autoreconf && ./configure"
# can't run. MSYS Makefiles run every step through sh, like on Linux and macOS.
GEN_ARG=""
[ "$TARGET" = win64 ] && GEN_ARG="-DCMAKE_TOOLCHAIN_FILE=$SRC/cmake/64-bit-toolchain.cmake"
case "$(uname -s)" in
    MINGW*|MSYS*) GEN_ARG="-GMSYS Makefiles" ;;
esac

echo "==> Configuring $BUILD"
cmake -S "$SRC" -B "$BUILD" ${GEN_ARG:+"$GEN_ARG"} \
    -DCMAKE_BUILD_TYPE=Release \
    -DARCH="${BELDEX_ARCH:-default}" \
    -DBUILD_STATIC_DEPS=ON \
    -DSTATIC=ON \
    -DBUILD_TESTS=OFF \
    -DBUILD_DOCUMENTATION=OFF \
    -DUSE_LTO=OFF \
    -DUSE_READLINE=OFF \
    -DWITH_SYSTEMD=OFF \
    -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
    ${EXTRA_LIBS_ARG:+"$EXTRA_LIBS_ARG"} \
    ${SYSROOT_ARG:+"$SYSROOT_ARG"} \
    ${JIT_ARG:+"$JIT_ARG"} \
    ${BELDEX_CMAKE_ARGS:-}

echo "==> Building wallet_merged and beldexd with $JOBS jobs"
cmake --build "$BUILD" --target wallet_merged -j "$JOBS"
cmake --build "$BUILD" --target daemon -j "$JOBS"   # local node the GUI can run (Settings › Node)

LIB="$(find "$BUILD" -name 'libwallet_merged.a' | head -n1)"
if [ -z "$LIB" ]; then
    echo "libwallet_merged.a was not produced" >&2
    exit 1
fi
echo "==> Done: $LIB"
echo "    Now: cmake -S . -B build -DCMAKE_PREFIX_PATH=<Qt 6.8>/gcc_64 -DBELDEX_GUI_DAEMON_HINT_FROM_BUILD=ON && cmake --build build"
