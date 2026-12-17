#!/bin/bash
set -euo pipefail

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
cd "${PROJECT_DIR}"

if (( $# > 1 )); then
    echo "Usage: $0 [--clean]" >&2
    exit 2
fi
case "${1:-}" in
    "") ;;
    --clean) ;;
    -h|--help)
        echo "Usage: $0 [--clean]"
        echo "Build incrementally by default; --clean discards compiled output but preserves configuration."
        exit 0
        ;;
    *)
        echo "Usage: $0 [--clean]" >&2
        exit 2
        ;;
esac

source tools/qt-emscripten/toolchain_versions.sh

echo "=== Starting WASM build using AOWIS Docker toolchain ==="

CONFIG_TEMPLATE="tools/qt-emscripten/aowis-server-gui.ini"
BUILD_CONFIG="build-wasm/aowis-server-gui.ini"
DIST_CONFIG="build-wasm-dist/aowis-server-gui.ini"
PRESERVED_DIST_CONFIG=""

cleanup()
{
    if [ -n "$PRESERVED_DIST_CONFIG" ] && [ -f "$PRESERVED_DIST_CONFIG" ]; then
        rm -f "$PRESERVED_DIST_CONFIG"
    fi
}
trap cleanup EXIT

if [ -f "$DIST_CONFIG" ]; then
    PRESERVED_DIST_CONFIG=$(mktemp)
    cp "$DIST_CONFIG" "$PRESERVED_DIST_CONFIG"
fi

# Use the immutable image ID, not just its tag: rebuilding the same tag can
# change compiler or library contents while keeping the version string.
if ! WASM_IMAGE_ID=$(docker image inspect --format '{{.Id}}' "${AOWIS_WASM_IMAGE}" 2>/dev/null); then
    echo "=== AOWIS WASM toolchain image not found; preparing it first ==="
    ./prepare_wasm_docker.sh
    WASM_IMAGE_ID=$(docker image inspect --format '{{.Id}}' "${AOWIS_WASM_IMAGE}")
fi
if [ -z "$WASM_IMAGE_ID" ]; then
    echo "Unable to identify the WASM toolchain image." >&2
    exit 1
fi

echo "Toolchain image: ${AOWIS_WASM_IMAGE} (${WASM_IMAGE_ID})"

# Two containers cannot safely write to the same CMake build directory.
# A name based on the canonical checkout path lets Docker reject a second build
# while permitting independent checkouts to build in parallel.
WASM_CONTAINER_NAME="aowis-gui-wasm-$(printf '%s' "$(pwd -P)" | sha256sum | cut -c1-24)"

docker run --rm --name "$WASM_CONTAINER_NAME" \
    -v "$(pwd)":/project \
    -w /project \
    -e AOWIS_WASM_FUNCTION_NAMES="${AOWIS_WASM_FUNCTION_NAMES:-OFF}" \
    -e AOWIS_WASM_SIMD="${AOWIS_WASM_SIMD:-ON}" \
    -e AOWIS_WASM_TOOLCHAIN_ID="$WASM_IMAGE_ID" \
    "$WASM_IMAGE_ID" \
    /bin/bash /project/tools/qt-emscripten/build_wasm_inside_container.sh "$@"

# Qt's default HTML wrapper does not work with setShortcut and keyPressEvents reliably.
# Replace it with the project wrapper.
cp tools/qt-emscripten/index.html build-wasm/
cp tools/qt-emscripten/.htaccess build-wasm/
cp tools/qt-emscripten/aowis-bgfx-map.js build-wasm/

# The WASM configuration is administered in the webroot. Never overwrite an existing
# administrator-edited build configuration with the source template.
if [ ! -f "$BUILD_CONFIG" ]; then
    cp "$CONFIG_TEMPLATE" "$BUILD_CONFIG"
fi

BGFX_MAP_JS_VERSION=$(sha256sum tools/qt-emscripten/aowis-bgfx-map.js | cut -c1-16)
sed -i "s|__AOWIS_BGFX_MAP_JS_VERSION__|${BGFX_MAP_JS_VERSION}|g" build-wasm/index.html

# The SVG and PNG icon folders were only loaded by the removed JavaScript map.
# Icons now come from the Qt resources inside the WASM binary.
rm -rf build-wasm/svg build-wasm/map-editor-icons

cp assets/img/favicon.ico build-wasm/.
cp assets/img/aowis.png build-wasm/.

echo "=== Creating cleaned up, ready for distribution directory build-wasm-dist ==="

rm -rf build-wasm-dist
mkdir -p build-wasm-dist

cp build-wasm/*.js build-wasm/*.wasm build-wasm/*.html build-wasm/favicon.ico build-wasm/aowis.png build-wasm/index.html build-wasm-dist 2>/dev/null || true
cp build-wasm/.htaccess build-wasm-dist/

# Preserve an administrator-edited distribution config across rebuilds. On the first
# build, initialize it from build-wasm, which itself is only initialized once.
if [ -n "$PRESERVED_DIST_CONFIG" ]; then
    cp "$PRESERVED_DIST_CONFIG" "$DIST_CONFIG"
else
    cp "$BUILD_CONFIG" "$DIST_CONFIG"
fi

echo "=== WASM build finished ==="
