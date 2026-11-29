#!/bin/bash
set -euo pipefail

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
BUILD_DIR="${PROJECT_DIR}/build-linux-debug"

usage()
{
    cat <<'HELP'
Usage: ./compile_linux_debug.sh [--gdb] [--shader-tools]

  Builds and runs the GUI with CMake Debug configuration (unoptimized,
  debug symbols and enabled standard assertions) in build-linux-debug.
  The normal build-linux directory is left untouched.

  --gdb           Run under GDB and print all-thread backtraces when
                  execution stops. GDB stays interactive for inspection.
  --shader-tools  Also build the bgfx shader compiler and regenerate the
                  committed shader binaries (the dx11 family needs Wine).

Environment:
  AOWIS_LINUX_LINKER  lld (default), or system for the compiler default.
HELP
}

SHADER_TOOLS=OFF
RUN_GDB=false
for argument in "$@"; do
    case "${argument}" in
        --shader-tools) SHADER_TOOLS=ON ;;
        --gdb) RUN_GDB=true ;;
        --help|-h) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done

if "${RUN_GDB}" && ! command -v gdb >/dev/null 2>&1; then
    printf '%s\n' 'ERROR: --gdb requires GDB. Install gdb and try again.' >&2
    exit 1
fi

source "${PROJECT_DIR}/tools/linux_linker.sh"
LINKER_FLAGS="$(aowis_linux_executable_linker_flags)"

cd "${PROJECT_DIR}"

if [ "${SHADER_TOOLS}" = "ON" ] && { [ ! -d external/bgfx/tools/shaderc ] \
    || [ ! -f external/bgfx/tools/bin/windows/d3d4linux.exe ]; }; then
    tools/bgfx_sparse_checkout.sh --shader-tools
fi

printf '=== AOWIS Linux Debug build: %s ===\n' "${BUILD_DIR}"
cmake -S "${PROJECT_DIR}" -B "${BUILD_DIR}" -G Ninja \
    -DCMAKE_BUILD_TYPE=Debug \
    -DCMAKE_EXE_LINKER_FLAGS="${LINKER_FLAGS}" \
    -DAOWIS_BGFX_SHADER_TOOLS="${SHADER_TOOLS}" \
    -DBUILD_TESTING=OFF
cmake --build "${BUILD_DIR}" --target aowis-server-gui --parallel

# Apply only to the soft limit and preserve the inherited hard limit.
if ! ulimit -Sc unlimited 2>/dev/null; then
    if ! ulimit -Sc "$(ulimit -Hc)" 2>/dev/null; then
        printf '%s\n' 'WARNING: could not raise the core dump limit.' >&2
    fi
fi
CORE_LIMIT=$(ulimit -Sc)
printf 'Core dump soft limit: %s\n' "${CORE_LIMIT}"
if [ "${CORE_LIMIT}" != unlimited ]; then
    printf '%s\n' 'WARNING: core dumps may be disabled or truncated; consider --gdb.' >&2
fi

if "${RUN_GDB}"; then
    exec gdb -q -ex 'set pagination off' -ex run \
        -ex 'thread apply all bt full' --args "${BUILD_DIR}/aowis-server-gui"
fi

"${BUILD_DIR}/aowis-server-gui"
