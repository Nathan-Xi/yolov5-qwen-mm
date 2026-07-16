#ifndef MAIN_WINDOW_HPP
#define MAIN_WINDOW_HPP

#include <QMainWindow>
#include <QLabel>
#include <QTextEdit>
#include <QPushButton>
#include <QComboBox>
#include <QStatusBar>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTimer>

#include <memory>
#include <atomic>
#include <mutex>
#include <vector>

#include "Detection.hpp"

class VisionWorker;
class LLMWorker;
class BridgeManager;

/**
 * @brief Main Qt 5.15 window for the hybrid multi-modal application.
 *
 * Layout (portrait 1080x1920):
 * ┌──────────────────────────┐
 * │  [yolov5-ds-mm]          │
 * ├──────────────────────────┤
 * │  ┌────────────────────┐  │
 * │  │   Camera Feed      │  │
 * │  │   (with detection boxes) │  │
 * │  └────────────────────┘  │
 * │  ┌────────────────────┐  │
 * │  │   LLM output (streaming)  │  │
 * │  └────────────────────┘  │
 * │  [▶ Start] [■ Stop]     │
 * ├──────────────────────────┤
 * │  Status: Running | FPS:  │
 * └──────────────────────────┘
 */
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onStartClicked();
    void onStopClicked();

    /** Receive raw frame, rotate, draw boxes, display. */
    void onFrameReady(const QImage &frame);

    /** Receive detections, store for drawing boxes. */
    void onDetectionsReady(const FrameDetections &dets);

    /** Append LLM token to output area. */
    void onTokenGenerated(const QString &token);
    void onGenerationFinished();
    void onError(const QString &message);
    void onStatusTick();

private:
    void setupUi();
    void setupWorkers();

    /** Draw detection boxes and labels on QImage. */
    QImage drawDetections(const QImage &image);

    // ── UI ──────────────────────────────────────────────────────────────────
    QLabel          *video_display_  = nullptr;
    QTextEdit       *llm_output_     = nullptr;
    QPushButton     *btn_start_      = nullptr;
    QPushButton     *btn_stop_       = nullptr;
    QComboBox       *lang_selector_  = nullptr;
    QLabel          *fps_label_      = nullptr;
    QLabel          *status_label_   = nullptr;

    // ── Workers ─────────────────────────────────────────────────────────────
    VisionWorker   *vision_worker_  = nullptr;
    LLMWorker      *llm_worker_     = nullptr;
    BridgeManager  *bridge_manager_ = nullptr;

    // State.
    QTimer          *status_timer_   = nullptr;
    std::atomic<int> frame_count_{0};
    int              last_fps_       = 0;
    bool             running_        = false;

    // Latest detections for drawing boxes, written by onDetectionsReady on GUI thread.
    std::vector<Detection> latest_detections_;
    std::mutex             detections_mutex_;

    static constexpr int kStatusIntervalMs = 1000;
    static constexpr int kModelInputSize   = 640;
};

#endif // MAIN_WINDOW_HPP
