#ifndef VISION_WORKER_HPP
#define VISION_WORKER_HPP

#include <QObject>
#include <QThread>
#include <QImage>
#include <memory>
#include <atomic>
#include <string>
#include <cstdint>

#include "Detection.hpp"
#include "Queue.hpp"

// GStreamer types used by static callbacks in this header.
#include <gst/gst.h>
#include <gst/video/video.h>
#include <gst/app/gstappsink.h>

// RKNN: rknn_context is typedef'd to uint64_t.
#include <rknn_api.h>

// GStreamer + RKNN vision pipeline worker.
// Captures frames from MIPI-CSI camera via v4l2src, runs YOLOv5 on NPU,
// and emits detection results + annotated QImage frames.
// Runs inside the GStreamer streaming thread; results cross to GUI via Qt signals.
class VisionWorker : public QObject {
    Q_OBJECT

public:
    explicit VisionWorker(QObject *parent = nullptr);
    ~VisionWorker() override;

    // Camera parameters -- set before start().
    struct CameraConfig {
        std::string device     = "/dev/video0";  // v4l2 device node
        int         width      = 1920;
        int         height     = 1080;
        int         fps        = 30;
        int         inference_interval = 1;      // Run NPU every N frames
    };

    void setCameraConfig(const CameraConfig &cfg) { config_ = cfg; }
    void setModelPath(const std::string &path) { model_path_ = path; }
    void setLabelsPath(const std::string &path) { labels_path_ = path; }
    void setNmsThreshold(float thresh) { nms_thresh_ = thresh; }
    void setConfThreshold(float thresh) { conf_thresh_ = thresh; }
    void setNpuCoreMask(uint32_t mask) { npu_core_mask_ = mask; }

    // Called by main thread after processing a frame, frees the pending slot.
    void markFrameConsumed() { frame_pending_.store(false, std::memory_order_release); }

public slots:
    void start();
    void stop();

signals:
    void frameReady(const QImage &frame);
    void detectionsReady(const FrameDetections &detections);
    void errorOccurred(const QString &message);
    void stateChanged(const QString &state);

private:
    // GStreamer callbacks (static trampolines -> instance methods).
    static GstFlowReturn on_sample_static(GstAppSink *appsink, gpointer user_data);
    static gboolean      on_bus_message_static(GstBus *bus, GstMessage *msg, gpointer user_data);

    GstFlowReturn on_sample(GstSample *sample);
    gboolean      on_bus_message(GstMessage *msg);

    bool initGstreamer();
    bool initRknn();
    void runNpuInference(const uint8_t *rgb_data, int w, int h);
    void loadLabels();

    // Config
    CameraConfig         config_;
    std::string          model_path_;
    std::string          labels_path_;

    // GStreamer
    GstElement          *pipeline_  = nullptr;
    GstElement          *app_sink_  = nullptr;

    // RKNN (rknn_context is uint64_t)
    rknn_context         rknn_ctx_{0};
    int                  model_input_width_  = 640;
    int                  model_input_height_ = 640;
    int                  model_channel_      = 3;

    std::vector<std::string> labels_;  // Class names
    float                nms_thresh_  = 0.45f;
    float                conf_thresh_ = 0.25f;
    uint32_t             npu_core_mask_ = 0;  // 0 = auto

    // Thread control
    std::atomic<bool>    running_{false};
    std::atomic<int>     frame_count_{0};
    std::atomic<bool>    frame_pending_{false};  // Flow control: is main thread busy?
};

#endif // VISION_WORKER_HPP
