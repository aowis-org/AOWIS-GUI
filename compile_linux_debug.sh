#!/bin/bash
set -euo pipefail

PROJECT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
BUILD_DIR="${PROJECT_DIR}/build-linux-debug"

usage()
{
    cat <<'HELP'
Usage: ./compile_linux_debug.sh [--no-gdb] [--shader-tools]

  Builds and runs the GUI with CMake Debug configuration (unoptimized,
  debug symbols and enabled standard assertions) in build-linux-debug.
  The normal build-linux directory is left untouched.

  By default, GDB runs automatically, reports unexpected stops, and records
  the complete runtime terminal session in build-linux-debug/crash-reports/.
  GDB remains interactive after a stop; normal application exit closes GDB.

  --no-gdb        Launch directly without GDB or a session log.
  --gdb           Retained for compatibility; already the default.
  --shader-tools  Also build the bgfx shader compiler and regenerate the
                  committed shader binaries (the dx11 family needs Wine).

Environment:
  AOWIS_LINUX_LINKER  lld (default), or system for the compiler default.
HELP
}

SHADER_TOOLS=OFF
RUN_GDB=true
for argument in "$@"; do
    case "${argument}" in
        --shader-tools) SHADER_TOOLS=ON ;;
        --gdb) RUN_GDB=true ;;
        --no-gdb) RUN_GDB=false ;;
        --help|-h) usage; exit 0 ;;
        *) usage >&2; exit 2 ;;
    esac
done

if "${RUN_GDB}"; then
    for tool in gdb script; do
        if ! command -v "${tool}" >/dev/null 2>&1; then
            printf 'ERROR: %s is required for automatic crash reporting.\n' "${tool}" >&2
            printf '%s\n' 'Install gdb and util-linux (on Arch: sudo pacman -S gdb util-linux).' >&2
            exit 1
        fi
    done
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
    printf '%s\n' 'WARNING: core dumps may be disabled or truncated; GDB can still capture live stops.' >&2
fi

if "${RUN_GDB}"; then
    REPORT_ROOT="${BUILD_DIR}/crash-reports"
    mkdir -p -- "${REPORT_ROOT}"
    # Unique per launch, including simultaneous launches and repeated crashes.
    REPORT_DIR=$(mktemp -d -- "${REPORT_ROOT}/session-$(date +%Y%m%d-%H%M%S)-XXXXXX")
    REPORT_FILE="${REPORT_DIR}/terminal.log"
    GDB_COMMAND_FILE="${REPORT_DIR}/debug.gdb"

    cat > "${GDB_COMMAND_FILE}" <<'GDB'
set pagination off
set confirm off
set height 0
set width 0
set style enabled off
set print frame-arguments all
# These signals can be routine in the embedded Go/network runtime.
handle SIGURG SIGPIPE nostop noprint pass
run
# An exited inferior has no live threads to inspect. Do not leave a GDB
# prompt after a normal application exit; preserve its exit status.
if !$_isvoid($_exitcode)
    quit $_exitcode
end
if !$_isvoid($_exitsignal)
    quit 1
end
printf "\n=== AOWIS DEBUG STOP: faulting thread ===\n"
info program
info threads
bt full
info registers
printf "\n=== AOWIS DEBUG STOP: all threads ===\n"
thread apply all bt full
printf "\n=== AOWIS DEBUG STOP: end of automatic report ===\n"
printf "The inferior is stopped. Inspect it or type quit to exit GDB.\n"
GDB

    # Early options must precede symbol loading (before the command file).
    # Do not allow a local .gdbinit or a debuginfod prompt to interrupt capture.
    printf -v GDB_COMMAND '%q ' gdb -nx -q \
        -iex 'set pagination off' \
        -iex 'set height 0' \
        -iex 'set style enabled off' \
        -iex 'set debuginfod enabled off' \
        -x "${GDB_COMMAND_FILE}" --args "${BUILD_DIR}/aowis-server-gui"

    printf '\n=== AOWIS automatic GDB session ===\n'
    printf 'Session log (upload this file after a crash): %s\n' "${REPORT_FILE}"
    printf '%s\n' 'Review the log for sensitive application data before sharing.'
    # util-linux script uses a PTY, keeping GDB and the application interactive
    # while recording both stdout and stderr. Do not log terminal input.
    # Flush each write, so the report is available while GDB is still stopped.
    if SHELL=/bin/bash script --quiet --flush --return --command "${GDB_COMMAND}" "${REPORT_FILE}"; then
        SESSION_STATUS=0
    else
        SESSION_STATUS=$?
    fi
    printf '\nAOWIS session log: %s\n' "${REPORT_FILE}"
    exit "${SESSION_STATUS}"
fi

exec "${BUILD_DIR}/aowis-server-gui"
