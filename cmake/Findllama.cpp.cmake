# - Try to find llama.cpp (llama-cpp)
#
# This module finds a pre-built or system-installed llama.cpp library.
# Alternatively, the project can build llama.cpp from source via
# FetchContent (see option LLAMA_CPP_FETCH).
#
# This module defines:
#   LLAMA_CPP_FOUND         - System has llama.cpp
#   LLAMA_CPP_INCLUDE_DIRS  - Include directories
#   LLAMA_CPP_LIBRARIES     - The llama library (libllama.a / .so)
#
# On RK3588 / Buildroot typical paths:
#   /usr/local/include/llama.h
#   /usr/local/lib/libllama.a
#

find_path(LLAMA_CPP_INCLUDE_DIR
    NAMES llama.h
    PATHS
        /usr/include
        /usr/local/include
        /opt/llama.cpp/include
        /opt/llama-cpp/include
    NO_DEFAULT_PATH
)

find_library(LLAMA_CPP_LIBRARY
    NAMES llama
    PATHS
        /usr/lib
        /usr/local/lib
        /usr/lib64
        /usr/local/lib64
        /opt/llama.cpp/lib
        /opt/llama-cpp/lib
    NO_DEFAULT_PATH
)

# Also find ggml backend libraries if they exist (llama.cpp v3.x+)
find_library(LLAMA_CPP_GGML_LIBRARY
    NAMES ggml
    PATHS
        /usr/lib
        /usr/local/lib
        /usr/lib64
        /usr/local/lib64
        /opt/llama.cpp/lib
        /opt/llama-cpp/lib
    NO_DEFAULT_PATH
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(llama.cpp
    REQUIRED_VARS
        LLAMA_CPP_LIBRARY
        LLAMA_CPP_INCLUDE_DIR
    FAIL_MESSAGE
        "llama.cpp not found. Install from https://github.com/ggerganov/llama.cpp"
)

if(LLAMA_CPP_FOUND)
    set(LLAMA_CPP_INCLUDE_DIRS ${LLAMA_CPP_INCLUDE_DIR})
    set(LLAMA_CPP_LIBRARIES ${LLAMA_CPP_LIBRARY})

    if(LLAMA_CPP_GGML_LIBRARY)
        list(APPEND LLAMA_CPP_LIBRARIES ${LLAMA_CPP_GGML_LIBRARY})
        message(STATUS "Found ggml backend library: ${LLAMA_CPP_GGML_LIBRARY}")
    endif()

    message(STATUS "Found llama.cpp include dir: ${LLAMA_CPP_INCLUDE_DIRS}")
    message(STATUS "Found llama.cpp libraries: ${LLAMA_CPP_LIBRARIES}")
endif()

mark_as_advanced(
    LLAMA_CPP_INCLUDE_DIR
    LLAMA_CPP_LIBRARY
    LLAMA_CPP_GGML_LIBRARY
)
