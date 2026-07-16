#!/usr/bin/env bash
# ──────────────────────────────────────────────────────────────────────────────
# Build script for yolov5-ds-mm on RK3588-EVB7-V11
# SDK: /home/tronlong/RK3588-EVB7-V11/rockchip_3588_linux/buildroot/
#         output/rockchip_rk3588_evb7_v11/rockchip_rk3588
#
# Usage:
#   ./scripts/build_rk3588.sh                    # Debug build (native)
#   ./scripts/build_rk3588.sh cross              # Cross-compile with Buildroot
#   ./scripts/build_rk3588.sh cross release      # Cross-compile Release
#   ./scripts/build_rk3588.sh clean              # Clean build directory
# ──────────────────────────────────────────────────────────────────────────────
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PROJECT_DIR="$(cd "${SCRIPT_DIR}/.." && pwd)"
BUILD_DIR="${PROJECT_DIR}/build"

# Check if "cross" is requested
MODE="${1:-native}"
BUILD_TYPE="${2:-release}"

case "${MODE}" in
    clean)
        echo "[Build] Cleaning ${BUILD_DIR}..."
        rm -rf "${BUILD_DIR}"
        echo "[Build] Done."
        exit 0
        ;;
    cross)
        TOOLCHAIN_FILE="${PROJECT_DIR}/cmake/toolchain_rk3588_evb7_v11.cmake"
        if [ ! -f "${TOOLCHAIN_FILE}" ]; then
            echo "[Build] ERROR: Toolchain file not found: ${TOOLCHAIN_FILE}"
            exit 1
        fi
        echo "[Build] Cross-compiling with toolchain: ${TOOLCHAIN_FILE}"

        CMAKE_OPTS=(
            -DCMAKE_TOOLCHAIN_FILE="${TOOLCHAIN_FILE}"
            -DLLAMA_CPP_FETCH=ON
            -DYOLO_FORCE_EGLFS=ON
        )

        case "${BUILD_TYPE}" in
            release|Release)
                CMAKE_OPTS+=(-DCMAKE_BUILD_TYPE=Release -DBUILD_STRIP=ON)
                ;;
            *)
                CMAKE_OPTS+=(-DCMAKE_BUILD_TYPE=Debug)
                ;;
        esac
        ;;
    native|"")
        echo "[Build] Native build (aarch64-linux-gcc)"

        CMAKE_OPTS=(
            -DCMAKE_BUILD_TYPE=Debug
            -DLLAMA_CPP_FETCH=ON
        )

        case "${BUILD_TYPE}" in
            release|Release)
                CMAKE_OPTS=(
                    -DCMAKE_BUILD_TYPE=Release
                    -DLLAMA_CPP_FETCH=OFF
                    -DBUILD_STRIP=ON
                )
                ;;
        esac
        ;;
    *)
        echo "Usage: $0 [native|cross|clean] [debug|release]"
        echo ""
        echo "  native          Build using native aarch64-linux-gcc (default)"
        echo "  cross           Cross-compile using Buildroot SDK toolchain"
        echo "  clean           Remove build directory"
        exit 1
        ;;
esac

# ── Configure ─────────────────────────────────────────────────────────────────
echo "[Build] Configuring... (${BUILD_TYPE})"
mkdir -p "${BUILD_DIR}"
cd "${BUILD_DIR}"

set -x
cmake "${PROJECT_DIR}" "${CMAKE_OPTS[@]}"
set +x

# ── Build ─────────────────────────────────────────────────────────────────────
echo "[Build] Compiling..."
cmake --build . --parallel "$(nproc)"

echo ""
echo "═══════════════════════════════════════════"
echo "  Build successful!"
echo "  Binary: ${BUILD_DIR}/yolov5-ds-mm"
echo "  Mode:   ${MODE} / ${BUILD_TYPE}"
echo "═══════════════════════════════════════════"
