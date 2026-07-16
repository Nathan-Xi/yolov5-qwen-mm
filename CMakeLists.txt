# =============================================================================
# RK3588 Hybrid-MultiModal Project
# YOLOv5 (NPU) + DeepSeek-R1-1.5B (CPU/NEON) + Qt5 GUI
# Target: aarch64-linux-gcc / Buildroot / RK3588-EVB7
# =============================================================================
cmake_minimum_required(VERSION 3.16)
project(yolov5-ds-mm
    VERSION 1.0.0
    DESCRIPTION "RK3588 End-side Hybrid Compute Multi-modal Application"
    LANGUAGES CXX C
)

# ── C++ Standard ──────────────────────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ── Qt MOC / UIC / RCC (auto-generate meta-object code for Q_OBJECT) ────────
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

# ── Build Options ─────────────────────────────────────────────────────────────
option(BUILD_WITH_RGA      "Enable RGA hardware-accelerated image conversion" ON)
option(BUILD_WITH_MPP      "Enable MPP hardware video decoder"                ON)
option(BUILD_STRIP         "Strip debug symbols from release build"           OFF)
option(LLAMA_CPP_FETCH     "Download llama.cpp via FetchContent if not found" OFF)
option(YOLO_FORCE_EGLFS    "Force QT_QPA_PLATFORM=eglfs at startup (RK3588 DSI target)" OFF)

# ── Common flags ──────────────────────────────────────────────────────────────
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -Wall -Wextra -Wno-unused-parameter")
set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS}   -Wall -Wextra -Wno-unused-parameter")

# ── Find Dependencies ─────────────────────────────────────────────────────────
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")

# ---- Qt5 ----
find_package(Qt5 5.15 REQUIRED COMPONENTS
    Core
    Gui
    Widgets
    Multimedia
)

# ---- GStreamer ----
find_package(GStreamerRK REQUIRED)

# ---- RKNN (NPU runtime) ----
find_package(RKNN REQUIRED)

# ---- llama.cpp (LLM inference) ----
find_package(llama.cpp QUIET)

if(NOT LLAMA_CPP_FOUND)
    set(_LLAMA_SRC "${CMAKE_SOURCE_DIR}/third_party/llama.cpp")
    if(NOT EXISTS "${_LLAMA_SRC}/CMakeLists.txt")
        message(FATAL_ERROR
            "llama.cpp source not found at ${_LLAMA_SRC}. "
            "Download it: cd third_party && "
            "curl -sL https://api.github.com/repos/ggerganov/llama.cpp/tarball/b4999 | tar xz && "
            "mv ggerganov-llama.cpp-* llama.cpp"
        )
    endif()
    message(STATUS "Building llama.cpp from: ${_LLAMA_SRC}")

    set(BUILD_SHARED_LIBS   OFF  CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_TESTS   OFF  CACHE BOOL "" FORCE)
    set(LLAMA_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(LLAMA_ARM             ON  CACHE BOOL "" FORCE)
    set(GGML_NATIVE          OFF CACHE BOOL "" FORCE)
    # armv8-a: 无 DOTPROD，但编码器绝对稳定
    
    set(GGML_CPU_ARM_ARCH    "armv8-a" CACHE STRING "" FORCE)

    add_subdirectory("${_LLAMA_SRC}" "${CMAKE_BINARY_DIR}/_deps/llama.cpp-build" EXCLUDE_FROM_ALL)

    set(LLAMA_CPP_FOUND       ON)
    set(LLAMA_CPP_INCLUDE_DIRS "${_LLAMA_SRC}/include")
    set(LLAMA_CPP_LIBRARIES   llama)
endif()

# ---- pthread (for async workers) ----
find_package(Threads REQUIRED)

# ── Source Files ──────────────────────────────────────────────────────────────
set(SOURCES
    src/main.cpp
    src/VisionWorker.cpp
    src/LLMWorker.cpp
    src/BridgeManager.cpp
    src/MainWindow.cpp
)

set(HEADERS
    include/VisionWorker.hpp
    include/LLMWorker.hpp
    include/BridgeManager.hpp
    include/MainWindow.hpp
    include/Queue.hpp
    include/Detection.hpp
)

# ── Main Executable ───────────────────────────────────────────────────────────
add_executable(${PROJECT_NAME}
    ${SOURCES}
    ${HEADERS}
)

# ── RK3588 Cortex-A76 优化（仅对本目标，不影响第三方库） ──────────────────
target_compile_options(${PROJECT_NAME} PRIVATE
    -mcpu=cortex-a76+crypto+crc
    -mtune=cortex-a76
)

target_include_directories(${PROJECT_NAME} PRIVATE
    ${CMAKE_SOURCE_DIR}/include
    ${Qt5Widgets_INCLUDE_DIRS}
    ${Qt5Core_INCLUDE_DIRS}
    ${Qt5Gui_INCLUDE_DIRS}
    ${Qt5Multimedia_INCLUDE_DIRS}
    ${GStreamerRK_INCLUDE_DIRS}
    ${RKNN_INCLUDE_DIRS}
    ${LLAMA_CPP_INCLUDE_DIRS}
)

target_link_libraries(${PROJECT_NAME} PRIVATE
    Qt5::Widgets
    Qt5::Core
    Qt5::Gui
    Qt5::Multimedia
    ${GStreamerRK_LIBRARIES}
    ${RKNN_LIBRARIES}
    ${LLAMA_CPP_LIBRARIES}
    Threads::Threads
    dl
    rt
)

# ── Compile definitions ───────────────────────────────────────────────────────
target_compile_definitions(${PROJECT_NAME} PRIVATE
    $<$<CONFIG:DEBUG>:DEBUG_BUILD>
    PROJECT_VERSION="${PROJECT_VERSION}"
    $<$<BOOL:${YOLO_FORCE_EGLFS}>:YOLO_DS_MM_FORCE_EGLFS>
)

# ── Post-build: copy models and assets ────────────────────────────────────────
set(MODEL_OUT "${CMAKE_BINARY_DIR}/models")
add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "${MODEL_OUT}"
    COMMENT "Ensuring model directory at ${MODEL_OUT}"
)

if(BUILD_STRIP AND CMAKE_BUILD_TYPE STREQUAL "Release")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_STRIP} --strip-debug "$<TARGET_FILE:${PROJECT_NAME}>"
        COMMENT "Stripping debug symbols from release binary..."
    )
endif()

# ── Print summary ─────────────────────────────────────────────────────────────
message(STATUS "════════════════════════════════════════════")
message(STATUS "  ${PROJECT_NAME} v${PROJECT_VERSION}")
message(STATUS "  Platform:     RK3588 (aarch64)")
message(STATUS "  Compiler:     ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "  Build type:   ${CMAKE_BUILD_TYPE}")
message(STATUS "  Qt5:          ${Qt5Widgets_VERSION}")
message(STATUS "  GStreamer:    FOUND")
message(STATUS "  RKNN (NPU):   FOUND")
message(STATUS "  llama.cpp:    ${LLAMA_CPP_FOUND}")
message(STATUS "  RGA enabled:  ${RKNN_RGA_FOUND}")
if(NOT RKNN_RGA_FOUND)
    message(STATUS "  ⚠ RGA not found — sw conversion will be used (slower)")
endif()
message(STATUS "════════════════════════════════════════════")
