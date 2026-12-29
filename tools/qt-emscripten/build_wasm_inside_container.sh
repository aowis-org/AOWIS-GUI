#!/bin/bash
set -euo pipefail

# The Docker environment may default to the ASCII-only C locale. Host-side Qt
# tools (particularly rcc) require UTF-8 and otherwise warn on each
# invocation during the build.
export LANG=C.UTF-8
export LC_ALL=C.UTF-8

QT_WASM_PATH="${AOWIS_QT_WASM_PATH:-/opt/qt-wasm}"
QT_CMAKE="${QT_WASM_PATH}/bin/qt-cmake"
EMSDK_ROOT="${EMSDK:-/opt/emsdk}"

echo "=== Building AOWIS for WebAssembly ==="

if [ ! -f "${EMSDK_ROOT}/emsdk_env.sh" ]; then
    echo "Emscripten SDK not found at ${EMSDK_ROOT}." >&2
    exit 1
fi

if [ ! -x "${QT_CMAKE}" ]; then
    echo "Thread-enabled Qt WebAssembly installation not found at ${QT_WASM_PATH}." >&2
    echo "Rebuild the AOWIS WASM Docker image with ./prepare_wasm_docker.sh." >&2
    exit 1
fi

source "${EMSDK_ROOT}/emsdk_env.sh"

em++ --version | head -n 1
"${QT_CMAKE}" --version | head -n 1

# The map renders with bgfx and its pre-compiled shaders: the image's Qt
# ShaderTools / qsb (built for the removed QRhi renderer) are no longer used.

if (( $# > 1 )) || [[ "${1:-}" != "" && "${1:-}" != "--clean" ]]; then
    echo "Usage: $0 [--clean]" >&2
    exit 2
fi
: "${AOWIS_WASM_TOOLCHAIN_ID:?Run ./compile_wasm.sh to identify the Docker toolchain image.}"

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd -P)
cd "$PROJECT_DIR"

# bgfx shaders are pre-compiled and committed (Render's src/map/bgfx/shaders/bin,
# cmake/aowis_bgfx_shaders.cmake): no shader compiler is built here. After
# shader changes, regenerate them with a native build
# (./compile_linux.sh --shader-tools) and commit them.
BUILD_DIR="$PROJECT_DIR/build-wasm"
if [ -L "$BUILD_DIR" ]; then
    echo "Refusing to use a symlinked WASM build directory: $BUILD_DIR" >&2
    exit 1
fi
mkdir -p "$BUILD_DIR"

TOOLCHAIN_STAMP="$BUILD_DIR/.aowis-wasm-toolchain"
TOOLCHAIN_KEY=$(printf '%s\n' "$AOWIS_WASM_TOOLCHAIN_ID" "$QT_WASM_PATH" "$EMSDK_ROOT")

# A compatible build tree keeps both its cache and all object files. An old
# unstamped tree may have been produced by a different/single-threaded SDK,
# so discard it once. Changing the actual Docker image also requires a reset.
if [ "${1:-}" = "--clean" ]; then
    RESET_REASON="explicit --clean"
elif [ ! -f "$TOOLCHAIN_STAMP" ] || [ "$(cat "$TOOLCHAIN_STAMP")" != "$TOOLCHAIN_KEY" ]; then
    RESET_REASON="new or changed toolchain"
elif [ ! -f "$BUILD_DIR/CMakeCache.txt" ]; then
    RESET_REASON="missing CMake cache"
else
    RESET_REASON=""
fi

if [ -n "$RESET_REASON" ]; then
    echo "=== Resetting WASM build tree: $RESET_REASON ==="
    # Preserve the administrator's web configuration even on a clean build.
    find "$BUILD_DIR" -mindepth 1 -maxdepth 1 ! -name aowis-server-gui.ini -exec rm -rf -- {} +
else
    echo "=== Reusing existing WASM build tree (incremental build) ==="
fi

"${QT_CMAKE}" \
    -S "$PROJECT_DIR" \
    -B "$BUILD_DIR" \
    -DCMAKE_BUILD_TYPE=Release \
    -DAOWIS_WASM_FUNCTION_NAMES="${AOWIS_WASM_FUNCTION_NAMES:-OFF}" \
    -DAOWIS_WASM_SIMD="${AOWIS_WASM_SIMD:-ON}" \
    -DCMAKE_CXX_FLAGS="-pthread" \
    -DCMAKE_EXE_LINKER_FLAGS="-lembind -pthread -sPTHREAD_POOL_SIZE=1"

# Record the image only after successful configuration, but before compiling,
# so a failed/interrupted compile can be resumed on the next invocation.
printf '%s\n' "$TOOLCHAIN_KEY" > "$TOOLCHAIN_STAMP"

cmake --build "$BUILD_DIR" --parallel "$(nproc)"

echo "=== WASM build complete ==="
