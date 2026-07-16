# yolov5-qwen-mm

**YOLOv5 (NPU) + Qwen2.5 (CPU/NEON) + Qt5 GUI — RK3588 Edge AI Multi-Modal Application**

A real-time edge-side multi-modal AI system running on **Rockchip RK3588**:
- **Perception**: GStreamer MIPI-CSI camera → YOLOv5s on NPU (librknnrt) → object detection (15 FPS)
- **Reasoning**: Detections → structured prompt → **Qwen2.5-0.5B-Instruct** on CPU (llama.cpp, ARM NEON) → natural language scene description
- **GUI**: Qt 5.15 eglfs_kms on a 1080×1920 portrait DSI touchscreen — live video stream + streaming LLM output

## Architecture

```
Camera -> GStreamer -> appsink -> YOLOv5s (NPU) -> detections
                                                     |
                                          BridgeManager (round-based)
                                                     |
                                          Qwen2.5-0.5B (CPU) -> description
                                                     |
                                          MainWindow (Qt 5.15)
```

### Thread Model

| Thread | Role | Rate |
|--------|------|------|
| **Main (Qt event loop)** | GUI rendering, BridgeManager dispatch | 60 Hz |
| **Vision (GStreamer callback)** | Camera capture → NPU inference | 15 FPS |
| **LLM (dedicated thread)** | llama.cpp auto-regressive generation | ~12 tok/s |

All inter-thread communication runs through Qt queued signals and a thread-safe `Queue<T>`.

### Round-Based Pipeline

```
IDLE: live video with detection boxes
  -> YOLO detects objects -> BridgeManager enters ANALYZING
  -> LLM generates description (all new detections ignored)
  -> LLM finishes -> back to IDLE
```

## The DDR Bandwidth Wall — and How We Broke Through

### The Problem

Prompt evaluation (Prefill) in LLM inference is a **DDR bandwidth monster**. Qwen2.5 loads hundreds of MB of model weights from DDR memory per second. On RK3588's **UMA (Unified Memory Architecture)**, the display controller (VOP) shares the same DDR bus as the CPU.

When a long prompt arrives:
1. LLM Prefill saturates the DDR bus with burst reads
2. VOP (display controller) cannot fetch framebuffer data within the VSYNC window
3. Kernel DRM driver's page-flip queue overflows → **`drmModePageFlip: EBUSY / ENOENT`** → Qt eglfs_kms fatal crash

Short prompts were safe simply because Prefill finished before the display queue overflowed. Any prompt longer than ~20 tokens would crash within seconds — regardless of video frame rate (even 1 FPS would eventually hit it).

### The Solution: Micro-Chunking + DDR Yielding

We implemented a **time-domain DDR multiplexing** scheme:

```cpp
const int CHUNK = 64;
for (int off = 0; off < n_prompt; off += CHUNK) {
    llama_batch batch = llama_batch_init(CHUNK, 0, 1);
    // fill batch with tokens[off..off+CHUNK-1]
    llama_decode(ctx_, batch);
    llama_batch_free(batch);

    // Yield DDR bus: sleep 16ms = 1 VSYNC period
    // VOP now has exclusive DDR access to fetch framebuffer
    std::this_thread::sleep_for(std::chrono::milliseconds(16));
}
```

This splits the Prefill phase into 64-token chunks, each followed by a 16 ms sleep — exactly one VSYNC period. During those 16 ms, VOP has uncontested DDR access, Qt's `eglSwapBuffers` succeeds cleanly, and the DRM page-flip queue never overflows.

### Supporting Optimizations

| Optimization | Why | Effect |
|---|---|---|
| `n_threads_batch = 2` | Limit Prefill thread count to reduce DDR burst size | Video freezes for ~100ms chunks instead of multiple seconds |
| `flash_attn = true` | Flash Attention reduces intermediate memory traffic | Prefill ~30% faster, less DDR pressure |
| `n_batch = 2048` | Single batch fits the full prompt (no slicing at llama level) | Our application-level chunking replaces llama's internal batching |
| Static CPU pinning | LLM threads on Cortex-A76 big cores (4-7), main thread on A55 LITTLE cores (0-3) | No contention between LLM and GUI threads |
| `QT_QPA_EGLFS_KMS_ATOMIC=0` | Use legacy DRM page-flip instead of atomic API | More forgiving of transient VSYNC delays |
| QnA-style prompt with examples | 3-shot structured prompt keeps output concise (~30 tokens) | Faster decode, less total flip pressure |

## Performance

| Metric | Value |
|--------|-------|
| YOLOv5s inference (NPU) | ~15 FPS |
| LLM Prefill latency (64-token chunk) | ~100 ms |
| LLM Prefill total (500-token prompt) | ~3 s |
| Decode speed (Qwen2.5-0.5B Q4_K_M) | ~12 tok/s |
| Display frame rate (during IDLE) | 5 FPS (every 3rd frame) |
| Display (during Prefill) | frozen ~100 ms, refreshes ~100 ms |
| Memory usage (total) | ~1.6 GB (model + KV cache + Qt + GStreamer) |
| Memory bandwidth (DDR) | ~2112 MHz (performance governor) |

## Dependencies

| Component | Version | Notes |
|-----------|---------|-------|
| CMake | >= 3.16 | Build system |
| aarch64-linux-gcc | >= 10.x | Buildroot cross-compiler |
| Qt 5 | 5.15.11 | Widgets + Multimedia (GStreamer backend) |
| GStreamer | 1.24.13 | video/x-raw, videoconvert, videoscale |
| RKNN Runtime | >= 1.5.2 | librknnrt.so (NPU inference) |
| RGA | optional | librga.so (hardware image conversion) |
| llama.cpp | b4999 | LLM inference (ARM NEON + DOTPROD) |

### Models

Place these in `models/`:

```
models/
├── yolov5s-640-640_rk3588.rknn          # YOLOv5s quantized RKNN model (~8 MB)
├── coco_80_labels_list.txt              # COCO label file (621 B)
└── qwen2.5-0.5b-instruct-q4_k_m.gguf    # Qwen2.5 GGUF model (~469 MB)
```

## Building

### Cross-compile for RK3588 (default)

```bash
./scripts/build_rk3588.sh cross release
```

### Native build on RK3588

```bash
./scripts/build_rk3588.sh native release
```

### Deploy

```bash
scp build/yolov5-ds-mm root@<board-ip>:/usr/local/yolov5-ds-mm/
scp models/* root@<board-ip>:/usr/local/yolov5-ds-mm/models/
```

## Running

```bash
# Lock DDR to max frequency (critical for stability)
echo performance > /sys/class/devfreq/dmc/governor

# Run
cd /usr/local/yolov5-ds-mm && ./yolov5-ds-mm
```

## Project Structure

```
yolov5-ds-mm/
├── CMakeLists.txt
├── cmake/
│   ├── FindRKNN.cmake
│   ├── Findllama.cpp.cmake
│   └── FindGStreamerRK.cmake
├── include/
│   ├── Detection.hpp
│   ├── Queue.hpp
│   ├── VisionWorker.hpp
│   ├── LLMWorker.hpp
│   ├── BridgeManager.hpp
│   └── MainWindow.hpp
├── src/
│   ├── main.cpp
│   ├── VisionWorker.cpp
│   ├── LLMWorker.cpp
│   ├── BridgeManager.cpp
│   └── MainWindow.cpp
├── models/
├── scripts/
│   └── build_rk3588.sh
└── third_party/
    └── llama.cpp/          # Local llama.cpp source (b4999)
```

## License

This project is licensed under the GNU General Public License v3.0 - see the [LICENSE](LICENSE) file for details.

