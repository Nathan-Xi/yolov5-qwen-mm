# ═════════════════════════════════════════════════════════════════════════════
# CMake toolchain file for RK3588-EVB7-V11 Buildroot SDK
#
# Usage:
#   cmake -DCMAKE_TOOLCHAIN_FILE=cmake/toolchain_rk3588_evb7_v11.cmake ..
#
# SDK root (set BUILDROOT_SDK or edit the path below):
#   /home/tronlong/RK3588-EVB7-V11/rockchip_3588_linux/buildroot/
#       output/rockchip_rk3588_evb7_v11/rockchip_rk3588
#
# Verified packages in sysroot:
#   - Qt5 (Core, Gui, Widgets, Multimedia, MultimediaWidgets)
#   - GStreamer (core, video, allocators, app, mpp, rga)
#   - RKNN (librknnrt.so, rknn_api.h)
#   - RGA (librga.so, rga.h)
# ═════════════════════════════════════════════════════════════════════════════

# Target architecture
set(CMAKE_SYSTEM_NAME       Linux)
set(CMAKE_SYSTEM_PROCESSOR  aarch64)

# ── SDK root ──────────────────────────────────────────────────────────────────
# Override by setting the env var BUILDROOT_SDK or editing the default below.
if(DEFINED ENV{BUILDROOT_SDK})
    set(SDK_ROOT "$ENV{BUILDROOT_SDK}")
else()
    set(SDK_ROOT
        "/home/tronlong/RK3588-EVB7-V11/rockchip_3588_linux/buildroot/output/rockchip_rk3588_evb7_v11/rockchip_rk3588"
    )
endif()

message(STATUS "[Toolchain] SDK root: ${SDK_ROOT}")

# ── Toolchain programs ────────────────────────────────────────────────────────
set(TOOLCHAIN_BIN "${SDK_ROOT}/host/bin")

set(CMAKE_C_COMPILER   "${TOOLCHAIN_BIN}/aarch64-linux-gcc"    CACHE PATH "")
set(CMAKE_CXX_COMPILER "${TOOLCHAIN_BIN}/aarch64-linux-g++"    CACHE PATH "")
set(CMAKE_AR           "${TOOLCHAIN_BIN}/aarch64-linux-ar"     CACHE PATH "")
set(CMAKE_STRIP        "${TOOLCHAIN_BIN}/aarch64-linux-strip"  CACHE PATH "")
set(CMAKE_RANLIB       "${TOOLCHAIN_BIN}/aarch64-linux-ranlib" CACHE PATH "")
set(CMAKE_OBJCOPY      "${TOOLCHAIN_BIN}/aarch64-linux-objcopy" CACHE PATH "")
set(CMAKE_OBJDUMP      "${TOOLCHAIN_BIN}/aarch64-linux-objdump" CACHE PATH "")

# ── Sysroot ───────────────────────────────────────────────────────────────────
set(CMAKE_SYSROOT "${SDK_ROOT}/host/aarch64-buildroot-linux-gnu/sysroot")
set(CMAKE_FIND_ROOT_PATH
    "${CMAKE_SYSROOT}"
    "${SDK_ROOT}/host"
)

message(STATUS "[Toolchain] Sysroot:      ${CMAKE_SYSROOT}")
message(STATUS "[Toolchain] C compiler:   ${CMAKE_C_COMPILER}")
message(STATUS "[Toolchain] CXX compiler: ${CMAKE_CXX_COMPILER}")

# ── Search policy ─────────────────────────────────────────────────────────────
# Only search the sysroot for libraries and headers, never the host system.
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# ── Compiler flags ────────────────────────────────────────────────────────────
# NOTE: 不在此设置 -mcpu，避免泄露到第三方库(ggml)的编译中。
# 我们自己的目标通过 target_compile_options 单独设置。
# set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS}   -mcpu=cortex-a76+crypto+crc -mtune=cortex-a76" CACHE STRING "")
# set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -mcpu=cortex-a76+crypto+crc -mtune=cortex-a76" CACHE STRING "")

# ── pkg-config for sysroot ────────────────────────────────────────────────────
set(PKG_CONFIG_EXECUTABLE  "${SDK_ROOT}/host/bin/pkg-config" CACHE PATH "")
set(PKG_CONFIG_PATH        "${CMAKE_SYSROOT}/usr/lib/pkgconfig" CACHE PATH "")
set(PKG_CONFIG_SYSROOT_DIR "${CMAKE_SYSROOT}" CACHE PATH "")

# ── Qt5 (cross-compilation hint) ──────────────────────────────────────────────
# Buildroot installs Qt5 cmake configs in the sysroot; point find_package there.
set(Qt5_DIR "${CMAKE_SYSROOT}/usr/lib/cmake/Qt5" CACHE PATH "Path to Qt5 cmake config")

# ── RKNN / RGA specifics ──────────────────────────────────────────────────────
# The RKNN header is under rknn/rknn_api.h, and the library is librknnrt.so.
set(RKNN_INCLUDE_DIR "${CMAKE_SYSROOT}/usr/include/rknn" CACHE PATH "")
set(RKNN_RT_LIBRARY  "${CMAKE_SYSROOT}/usr/lib/librknnrt.so" CACHE PATH "")
set(RGA_INCLUDE_DIR  "${CMAKE_SYSROOT}/usr/include/rga" CACHE PATH "")
set(RGA_LIBRARY      "${CMAKE_SYSROOT}/usr/lib/librga.so" CACHE PATH "")
