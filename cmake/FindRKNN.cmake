# - Try to find Rockchip RKNN Toolkit (librknnrt) + RGA
#
# This module defines:
#   RKNN_FOUND          - System has librknnrt
#   RKNN_INCLUDE_DIRS   - The librknnrt include directories
#   RKNN_LIBRARIES      - The librknnrt libraries
#   RKNN_RT_LIBRARY     - Path to librknnrt.so
#   RKNN_RGA_FOUND      - Whether RGA librga was found
#
# On the RK3588-EVB7-V11 Buildroot sysroot:
#   /usr/include/rknn/rknn_api.h
#   /usr/lib/librknnrt.so
#   /usr/include/rga/rga.h
#   /usr/lib/librga.so
#

# Use cached values from toolchain if already set (cross-compile)
if(RKNN_RT_LIBRARY AND RKNN_INCLUDE_DIR)
    # Already set by toolchain file — skip find
    message(STATUS "[RKNN] Using cached toolchain paths")
else()
    find_path(RKNN_INCLUDE_DIR
        NAMES rknn_api.h
        PATHS
            /usr/include
            /usr/local/include
            /opt/rknn/include
            /opt/rockchip/include
        PATH_SUFFIXES
            rknn
            rockchip
        NO_DEFAULT_PATH
    )

    find_library(RKNN_RT_LIBRARY
        NAMES rknnrt librknnrt
        PATHS
            /usr/lib
            /usr/lib64
            /usr/local/lib
            /usr/local/lib64
            /opt/rknn/lib
            /opt/rockchip/lib
        NO_DEFAULT_PATH
    )
endif()

# ── RGA (hardware image converter) ────────────────────────────────────────────
if(RGA_LIBRARY AND RGA_INCLUDE_DIR)
    # Already set by toolchain file
    set(RKNN_RGA_LIBRARY    "${RGA_LIBRARY}"    CACHE PATH "")
    set(RKNN_RGA_INCLUDE_DIR "${RGA_INCLUDE_DIR}" CACHE PATH "")
    message(STATUS "[RKNN] Using cached RGA toolchain paths")
else()
    find_library(RKNN_RGA_LIBRARY
        NAMES rga librga
        PATHS
            /usr/lib
            /usr/lib64
            /usr/local/lib
            /usr/local/lib64
            /opt/rknn/lib
            /opt/rockchip/lib
        NO_DEFAULT_PATH
    )

    find_path(RKNN_RGA_INCLUDE_DIR
        NAMES rga.h
        PATHS
            /usr/include
            /usr/local/include
            /opt/rknn/include
        PATH_SUFFIXES
            rga
        NO_DEFAULT_PATH
    )
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(RKNN
    REQUIRED_VARS
        RKNN_RT_LIBRARY
        RKNN_INCLUDE_DIR
    FAIL_MESSAGE
        "librknnrt not found. Install the RKNN SDK for RK3588."
)

if(RKNN_FOUND)
    set(RKNN_INCLUDE_DIRS ${RKNN_INCLUDE_DIR})
    set(RKNN_LIBRARIES ${RKNN_RT_LIBRARY})

    if(RKNN_RGA_LIBRARY AND RKNN_RGA_INCLUDE_DIR)
        list(APPEND RKNN_INCLUDE_DIRS ${RKNN_RGA_INCLUDE_DIR})
        list(APPEND RKNN_LIBRARIES ${RKNN_RGA_LIBRARY})
        set(RKNN_RGA_FOUND TRUE)
        message(STATUS "Found librga for RGA acceleration: ${RKNN_RGA_LIBRARY}")
    else()
        set(RKNN_RGA_FOUND FALSE)
        message(STATUS "librga NOT found — falling back to software image conversion")
    endif()

    message(STATUS "Found RKNN include dirs: ${RKNN_INCLUDE_DIRS}")
    message(STATUS "Found RKNN libraries: ${RKNN_LIBRARIES}")
endif()

mark_as_advanced(
    RKNN_INCLUDE_DIR
    RKNN_RT_LIBRARY
    RKNN_RGA_LIBRARY
    RKNN_RGA_INCLUDE_DIR
)
