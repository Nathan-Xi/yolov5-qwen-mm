# - Find GStreamer with RK3588-specific plugins
#
# Extends the standard CMake GStreamer finder with RK3588 platform paths
# and checks for the rockchip-mpp (hardware video decoder) and rga plugins.
#
# This module defines:
#   GStreamerRK_FOUND          - All required GStreamer components found
#   GStreamerRK_DEFINITIONS    - Compiler definitions
#   GStreamerRK_INCLUDE_DIRS   - Aggregated include directories
#   GStreamerRK_LIBRARIES      - Aggregated libraries
#

# Use the upstream CMake GStreamer finder first
find_package(PkgConfig QUIET)

if(PkgConfig_FOUND)
    # Standard GStreamer core
    pkg_check_modules(GST_CORE    IMPORTED_TARGET gstreamer-1.0)
    pkg_check_modules(GST_VIDEO   IMPORTED_TARGET gstreamer-video-1.0)
    pkg_check_modules(GST_APP     IMPORTED_TARGET gstreamer-app-1.0)
    pkg_check_modules(GST_ALLOC   IMPORTED_TARGET gstreamer-allocators-1.0)

    # RK3588 platform-specific plugins
    pkg_check_modules(GST_MPP     IMPORTED_TARGET gstreamer-mpp)
    pkg_check_modules(GST_RGA     IMPORTED_TARGET gstreamer-rga)
    pkg_check_modules(GST_GL      IMPORTED_TARGET gstreamer-gl-1.0)
    pkg_check_modules(GST_EGL     IMPORTED_TARGET gstreamer-gl-egl-1.0)
    pkg_check_modules(GST_DMABUF  IMPORTED_TARGET gstreamer-dmabuf-1.0)
else()
    # Fallback to manual path search for Buildroot
    find_path(GST_CORE_INCLUDE_DIR
        NAMES gst/gst.h
        PATHS /usr/include/gstreamer-1.0
              /usr/local/include/gstreamer-1.0
        NO_DEFAULT_PATH
    )

    find_library(GST_CORE_LIBRARY
        NAMES gstreamer-1.0
        PATHS /usr/lib /usr/lib64 /usr/local/lib /usr/local/lib64
        NO_DEFAULT_PATH
    )
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(GStreamerRK
    REQUIRED_VARS
        GST_CORE_LIBRARIES
        GST_CORE_INCLUDE_DIRS
    FAIL_MESSAGE
        "GStreamer-1.0 not found. Install gstreamer and gst-plugins-base."
)

if(GStreamerRK_FOUND)
    set(GStreamerRK_DEFINITIONS
        ${GST_CORE_CFLAGS_OTHER}
        ${GST_VIDEO_CFLAGS_OTHER}
    )

    # Aggregate include dirs
    set(GStreamerRK_INCLUDE_DIRS
        ${GST_CORE_INCLUDE_DIRS}
        ${GST_CORE_INCLUDEDIR}
    )
    if(GST_VIDEO_FOUND)
        list(APPEND GStreamerRK_INCLUDE_DIRS ${GST_VIDEO_INCLUDE_DIRS})
    endif()
    if(GST_APP_FOUND)
        list(APPEND GStreamerRK_INCLUDE_DIRS ${GST_APP_INCLUDE_DIRS})
    endif()

    # Aggregate libraries
    set(GStreamerRK_LIBRARIES ${GST_CORE_LIBRARIES})
    if(GST_CORE_LIBRARY)
        list(APPEND GStreamerRK_LIBRARIES ${GST_CORE_LIBRARY})
    endif()
    if(GST_VIDEO_FOUND)
        list(APPEND GStreamerRK_LIBRARIES ${GST_VIDEO_LIBRARIES})
    endif()
    if(GST_ALLOC_FOUND)
        list(APPEND GStreamerRK_LIBRARIES ${GST_ALLOC_LIBRARIES})
    endif()
    if(GST_APP_FOUND)
        list(APPEND GStreamerRK_LIBRARIES ${GST_APP_LIBRARIES})
    endif()

    # Report platform plugin availability
    if(GST_MPP_FOUND)
        message(STATUS "Found GStreamer MPP plugin (hardware video decoder)")
        list(APPEND GStreamerRK_LIBRARIES ${GST_MPP_LIBRARIES})
    else()
        message(STATUS "GStreamer MPP plugin NOT found — software decoding will be used")
    endif()

    if(GST_RGA_FOUND)
        message(STATUS "Found GStreamer RGA plugin (hardware image converter)")
        list(APPEND GStreamerRK_LIBRARIES ${GST_RGA_LIBRARIES})
    else()
        message(STATUS "GStreamer RGA plugin NOT found — using software conversion")
    endif()

    message(STATUS "GStreamerRK include dirs: ${GStreamerRK_INCLUDE_DIRS}")
    message(STATUS "GStreamerRK libraries: ${GStreamerRK_LIBRARIES}")
endif()

mark_as_advanced(
    GST_CORE_INCLUDE_DIR
    GST_CORE_LIBRARY
)
