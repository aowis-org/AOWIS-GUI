#!/usr/bin/env bash
set -euo pipefail

# Exercise the real host/container scripts without downloading Qt or using Docker.
source_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)"
fixture="$(mktemp -d)"
trap 'rm -rf -- "$fixture"' EXIT
project="$fixture/project"
mkdir -p "$project/tools/qt-emscripten" "$project/assets/img" \
    "$fixture/bin" "$fixture/qt/bin" "$fixture/emsdk"
cp "$source_root/compile_wasm.sh" "$project/"
for file in build_wasm_inside_container.sh toolchain_versions.sh aowis-server-gui.ini \
    index.html .htaccess aowis-bgfx-map.js; do
    cp "$source_root/tools/qt-emscripten/$file" "$project/tools/qt-emscripten/"
done
touch "$project/assets/img/favicon.ico" "$project/assets/img/aowis.png"
touch "$fixture/emsdk/emsdk_env.sh"
export PATH="$fixture/bin:$PATH"
export AOWIS_QT_WASM_PATH="$fixture/qt" EMSDK="$fixture/emsdk"
export MOCK_IMAGE_ID=sha256:fixture-image-1
export MOCK_PROJECT="$project"

cat > "$fixture/bin/docker" <<'MOCK'
#!/bin/bash
set -euo pipefail
case "$1" in
    image)
        [[ "$2" == inspect && "$3" == --format && "$4" == '{{.Id}}' ]]
        printf '%s\n' "$MOCK_IMAGE_ID"
        ;;
    run)
        shift
        [[ "$1" == --rm && "$2" == --name && "$3" == aowis-gui-wasm-* ]]
        printf '%s\n' "$3" > "$MOCK_PROJECT/container-name"
        shift 3
        while [[ "$1" == -* ]]; do
            case "$1" in
                -e) export "$2"; shift 2 ;;
                -v|-w) shift 2 ;;
                *) exit 2 ;;
            esac
        done
        [[ "$1" == "$MOCK_IMAGE_ID" && "$AOWIS_WASM_TOOLCHAIN_ID" == "$MOCK_IMAGE_ID" ]]
        shift
        [[ "$1" == /bin/bash && "$2" == /project/tools/qt-emscripten/build_wasm_inside_container.sh ]]
        shift 2
        exec bash "$MOCK_PROJECT/tools/qt-emscripten/build_wasm_inside_container.sh" "$@"
        ;;
    *) exit 2 ;;
esac
MOCK
cat > "$fixture/bin/em++" <<'MOCK'
#!/bin/bash
echo 'mock Emscripten'
MOCK
cat > "$fixture/qt/bin/qt-cmake" <<'MOCK'
#!/bin/bash
set -euo pipefail
if [[ "$1" == --version ]]; then echo 'mock CMake'; exit 0; fi
[[ "$1" == -S && "$2" == "$MOCK_PROJECT" && "$3" == -B && "$4" == "$MOCK_PROJECT/build-wasm" ]]
build="$4"
printf '%s\n' "$@" > "$build/configure-args"
mkdir -p "$build/CMakeFiles" "$build/subproject"
# Simulate CMake retaining its cache, as opposed to unconditional cache deletion.
if [[ ! -f "$build/CMakeCache.txt" ]]; then printf 'configured\n' > "$build/CMakeCache.txt"; fi
MOCK
cat > "$fixture/bin/cmake" <<'MOCK'
#!/bin/bash
set -euo pipefail
[[ "$1" == --build && "$2" == "$MOCK_PROJECT/build-wasm" ]]
build="$2"
if [[ ! -f "$build/CMakeFiles/gui.o" ]]; then printf 'compiled\n' > "$build/CMakeFiles/gui.o"; fi
if [[ "${MOCK_FAIL_COMPILE:-0}" == 1 ]]; then exit 42; fi
touch "$build/app.js" "$build/app.wasm"
MOCK
chmod +x "$fixture/bin/"* "$fixture/qt/bin/qt-cmake"

cd "$project"
build=build-wasm
dist=build-wasm-dist
run() { bash ./compile_wasm.sh "$@" > "$fixture/build.log" 2>&1 || { cat "$fixture/build.log" >&2; return 1; }; }
check_config() {
    [[ "$(cat "$build/aowis-server-gui.ini")" == build-admin ]]
    [[ "$(cat "$dist/aowis-server-gui.ini")" == dist-admin ]]
}

# Migrate an unstamped legacy tree exactly once, preserving both config files.
mkdir -p "$build/subproject" "$dist"
echo build-admin > "$build/aowis-server-gui.ini"
echo dist-admin > "$dist/aowis-server-gui.ini"
echo stale > "$build/subproject/old.o"
echo old-cache > "$build/CMakeCache.txt"
run
grep -q 'Resetting WASM build tree: new or changed toolchain' "$fixture/build.log"
[[ ! -e "$build/subproject/old.o" && "$(cat "$build/CMakeCache.txt")" == configured ]]
check_config
container_name="$(cat container-name)"

# Identical image: retain even nested object files and the existing cache.
echo cached-gui > "$build/CMakeFiles/gui.o"
echo cached-library > "$build/subproject/lib.o"
echo retained-cache > "$build/CMakeCache.txt"
run
grep -q 'Reusing existing WASM build tree' "$fixture/build.log"
[[ "$(cat "$build/CMakeFiles/gui.o")" == cached-gui ]]
[[ "$(cat "$build/subproject/lib.o")" == cached-library ]]
[[ "$(cat "$build/CMakeCache.txt")" == retained-cache ]]
[[ "$(cat container-name)" == "$container_name" ]]
check_config

# Changed CMake flags are forwarded while the compatible tree remains intact.
AOWIS_WASM_SIMD=OFF AOWIS_WASM_FUNCTION_NAMES=ON run
grep -Fxq -- '-DAOWIS_WASM_SIMD=OFF' "$build/configure-args"
grep -Fxq -- '-DAOWIS_WASM_FUNCTION_NAMES=ON' "$build/configure-args"
[[ -f "$build/subproject/lib.o" ]]

# Explicit clean discards all generated output but keeps both INI files.
run --clean
grep -q 'Resetting WASM build tree: explicit --clean' "$fixture/build.log"
[[ ! -e "$build/subproject/lib.o" && "$(cat "$build/CMakeFiles/gui.o")" == compiled ]]
check_config

# A changed image ID under the same tag invalidates the old build tree.
touch "$build/subproject/obsolete.o"
export MOCK_IMAGE_ID=sha256:fixture-image-2
run
grep -q 'Resetting WASM build tree: new or changed toolchain' "$fixture/build.log"
[[ ! -e "$build/subproject/obsolete.o" ]]
check_config

# A missing cache recovers from an incomplete or manually removed CMake tree.
touch "$build/subproject/obsolete.o"
rm "$build/CMakeCache.txt"
run
grep -q 'Resetting WASM build tree: missing CMake cache' "$fixture/build.log"
[[ ! -e "$build/subproject/obsolete.o" ]]
check_config

# A failed compile retains successfully configured output, even on a clean run.
if MOCK_FAIL_COMPILE=1 bash ./compile_wasm.sh --clean > "$fixture/build.log" 2>&1; then
    echo 'Expected simulated compiler failure' >&2
    exit 1
fi
echo partial-progress > "$build/CMakeFiles/gui.o"
run
grep -q 'Reusing existing WASM build tree' "$fixture/build.log"
[[ "$(cat "$build/CMakeFiles/gui.o")" == partial-progress ]]
check_config

# Invalid usage must not start Docker or touch the existing tree.
if bash ./compile_wasm.sh --invalid >/dev/null 2>&1; then exit 1; fi
[[ "$(cat "$build/CMakeFiles/gui.o")" == partial-progress ]]
bash ./compile_wasm.sh --help > /dev/null

echo 'PASS: WASM incremental builds, clean/reset, image identity, resume and config preservation.'
