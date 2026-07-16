#include "MainWindow.hpp"

#include "VisionWorker.hpp"
#include "LLMWorker.hpp"
#include "BridgeManager.hpp"

#include <QApplication>
#include <QScreen>
#include <QSplitter>
#include <QScrollBar>
#include <QDateTime>
#include <QFont>
#include <QFrame>
#include <QPainter>
#include <QPen>
#include <QFontMetrics>
#include <iostream>

// ═════════════════════════════════════════════════════════════════════════════
// Detection box color table (up to 80 classes, cycled).
// ═════════════════════════════════════════════════════════════════════════════
static const QColor kColorTable[] = {
    QColor(255, 0,   0),   QColor(0,   255, 0),   QColor(0,   0,   255),
    QColor(255, 255, 0),   QColor(255, 0,   255), QColor(0,   255, 255),
    QColor(128, 0,   0),   QColor(0,   128, 0),   QColor(0,   0,   128),
    QColor(128, 128, 0),   QColor(128, 0,   128), QColor(0,   128, 128),
    QColor(255, 128, 0),   QColor(255, 0,   128), QColor(128, 255, 0),
    QColor(0,   255, 128), QColor(128, 0,   255), QColor(0,   128, 255),
};
static constexpr int kColorCount = sizeof(kColorTable) / sizeof(kColorTable[0]);

// -- Construction / Destruction -----

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle("yolov5-ds-mm — RK3588 Hybrid Multi-Modal");
    // Portrait 1080x1920.
    resize(1080, 1880);

    setupUi();
    setupWorkers();
}

MainWindow::~MainWindow()
{
    onStopClicked();
    if (status_timer_) status_timer_->stop();
}

// ═════════════════════════════════════════════════════════════════════════════
// UI Setup
// ═════════════════════════════════════════════════════════════════════════════

void MainWindow::setupUi()
{
    auto *central = new QWidget(this);
    auto *main_layout = new QVBoxLayout(central);
    main_layout->setContentsMargins(8, 8, 8, 8);
    main_layout->setSpacing(8);

    // Vertical splitter.
    auto *splitter = new QSplitter(Qt::Vertical, central);

    // Top: video.
    video_display_ = new QLabel(this);
    video_display_->setMinimumSize(540, 360);
    video_display_->setAlignment(Qt::AlignCenter);
    video_display_->setStyleSheet("QLabel { background-color: #1a1a1a; "
                                  "border: 1px solid #333; }");
    video_display_->setText("Camera feed will appear here...");
    splitter->addWidget(video_display_);

    // Bottom: LLM output.
    llm_output_ = new QTextEdit(this);
    llm_output_->setReadOnly(true);
    llm_output_->setMinimumHeight(200);
    llm_output_->setStyleSheet(
        "QTextEdit { background-color: #1e1e1e; color: #d4d4d4; "
        "font-family: 'Noto Sans Mono', 'Courier New', monospace; "
        "font-size: 13px; border: 1px solid #333; }");
    llm_output_->setPlaceholderText("LLM scene descriptions will appear here...");
    splitter->addWidget(llm_output_);

    splitter->setStretchFactor(0, 45);
    splitter->setStretchFactor(1, 55);
    main_layout->addWidget(splitter);

    // Control bar.
    auto *control_bar = new QHBoxLayout();

    btn_start_ = new QPushButton("▶ Start", this);
    btn_start_->setStyleSheet(
        "QPushButton { padding: 6px 16px; font-size: 13px; "
        "background-color: #2d7d46; color: white; border: none; "
        "border-radius: 4px; }"
        "QPushButton:hover { background-color: #3a9d56; }");
    control_bar->addWidget(btn_start_);

    btn_stop_ = new QPushButton("■ Stop", this);
    btn_stop_->setEnabled(false);
    btn_stop_->setStyleSheet(
        "QPushButton { padding: 6px 16px; font-size: 13px; "
        "background-color: #a03a3a; color: white; border: none; "
        "border-radius: 4px; }"
        "QPushButton:hover { background-color: #c44a4a; }");
    control_bar->addWidget(btn_stop_);

    control_bar->addStretch();

    auto *lang_label = new QLabel("Lang:", this);
    control_bar->addWidget(lang_label);

    lang_selector_ = new QComboBox(this);
    lang_selector_->addItem("English");
    lang_selector_->addItem("中文");
    control_bar->addWidget(lang_selector_);

    control_bar->addStretch();

    fps_label_ = new QLabel("FPS: --", this);
    fps_label_->setStyleSheet("font-weight: bold; font-size: 13px;");
    control_bar->addWidget(fps_label_);

    main_layout->addLayout(control_bar);

    // Status bar.
    status_label_ = new QLabel("Idle — press Start to begin", this);
    status_label_->setStyleSheet("padding: 2px 8px; color: #888;");
    statusBar()->addPermanentWidget(status_label_, 1);
    statusBar()->setStyleSheet("QStatusBar { background: #252526; border-top: 1px solid #333; }");

    setCentralWidget(central);

    connect(btn_start_, &QPushButton::clicked, this, &MainWindow::onStartClicked);
    connect(btn_stop_,  &QPushButton::clicked, this, &MainWindow::onStopClicked);

    status_timer_ = new QTimer(this);
    connect(status_timer_, &QTimer::timeout, this, &MainWindow::onStatusTick);
}

void MainWindow::setupWorkers()
{
    vision_worker_  = new VisionWorker(this);
    llm_worker_     = new LLMWorker(this);
    bridge_manager_ = new BridgeManager(this);

    // ── Vision ───────────────────────────────────────────────────────────────
    VisionWorker::CameraConfig cam_cfg;
    cam_cfg.device             = "/dev/video11";  // rkisp_mainpath
    cam_cfg.width              = 1920;
    cam_cfg.height             = 1080;
    cam_cfg.fps                = 15;
    cam_cfg.inference_interval = 1;
    vision_worker_->setCameraConfig(cam_cfg);
    vision_worker_->setModelPath("models/yolov5s-640-640_rk3588.rknn");
    vision_worker_->setLabelsPath("models/coco_80_labels_list.txt");
    vision_worker_->setConfThreshold(0.25f);
    vision_worker_->setNmsThreshold(0.45f);

    // ── LLM ──────────────────────────────────────────────────────────────────
    llm_worker_->setModelPath("models/qwen2.5-0.5b-instruct-q4_k_m.gguf");
    llm_worker_->setThreadCount(2);  // 2 threads optimal for 0.5B model.
    llm_worker_->setMaxTokens(64);   // One short sentence, max 64 tokens.
    llm_worker_->setTemperature(0.6f);
    llm_worker_->setTopP(0.9f);
    llm_worker_->setContextSize(512);

    // ── Bridge ───────────────────────────────────────────────────────────────
    BridgeManager::Config bridge_cfg;
    bridge_cfg.lang                    = BridgeManager::Language::English;
    bridge_cfg.max_detections_in_prompt = 10;
    bridge_manager_->setConfig(bridge_cfg);

    // Signal connections.
    // Vision -> GUI (frame -> draw boxes -> display).
    connect(vision_worker_, &VisionWorker::frameReady,
            this, &MainWindow::onFrameReady);
    // Vision -> GUI (detections for drawing boxes).
    connect(vision_worker_, &VisionWorker::detectionsReady,
            this, &MainWindow::onDetectionsReady);
    // Vision -> Bridge (detections trigger rounds).
    bridge_manager_->setVisionWorker(vision_worker_);
    // Bridge → LLM
    bridge_manager_->setLLMWorker(llm_worker_);
    // Bridge -> GUI (new analysis round starts).
    connect(bridge_manager_, &BridgeManager::analysisStarted,
            this, [this](const QString &prompt) {
        llm_output_->append("─── Analyzing ───");
        status_label_->setText("LLM: describing scene...");
    });
    // LLM → GUI
    connect(llm_worker_, &LLMWorker::tokenGenerated,
            this, &MainWindow::onTokenGenerated);
    // LLM -> Bridge (generation done -> back to IDLE).
    connect(llm_worker_, &LLMWorker::generationFinished,
            bridge_manager_, &BridgeManager::onGenerationFinished);
    connect(llm_worker_, &LLMWorker::generationFinished,
            this, &MainWindow::onGenerationFinished);
    // LLM ready.
    connect(llm_worker_, &LLMWorker::modelLoadProgress,
            this, [this](int pct) {
        if (pct == 100 && running_)
            status_label_->setText("LLM ready — waiting for detections");
    });
    // Error -> status bar.
    connect(vision_worker_, &VisionWorker::errorOccurred,
            this, &MainWindow::onError);
    connect(llm_worker_, &LLMWorker::errorOccurred,
            this, &MainWindow::onError);
}

// ═════════════════════════════════════════════════════════════════════════════
// Draw detection boxes on (already rotated) QImage.
// ═════════════════════════════════════════════════════════════════════════════

QImage MainWindow::drawDetections(const QImage &image)
{
    QImage annotated = image.copy();
    QPainter painter(&annotated);
    painter.setRenderHint(QPainter::Antialiasing, true);

    int img_w = annotated.width();
    int img_h = annotated.height();

    std::vector<Detection> dets;
    {
        std::lock_guard<std::mutex> lock(detections_mutex_);
        dets = latest_detections_;
    }

    for (const auto &det : dets) {
        QColor color = kColorTable[det.class_id % kColorCount];
        QPen pen(color, 3);
        painter.setPen(pen);

        float scale_x = (float)img_w / (float)kModelInputSize;
        float scale_y = (float)img_h / (float)kModelInputSize;

        int x1 = (int)(det.left()   * scale_x);
        int y1 = (int)(det.top()    * scale_y);
        int x2 = (int)(det.right()  * scale_x);
        int y2 = (int)(det.bottom() * scale_y);

        painter.drawRect(QRect(QPoint(x1, y1), QPoint(x2, y2)));

        QString label = QString("%1 %2%")
                            .arg(QString::fromStdString(det.label))
                            .arg((int)(det.confidence * 100));
        QFont font("sans-serif", 14, QFont::Bold);
        painter.setFont(font);
        QFontMetrics fm(font);
        int tw = fm.horizontalAdvance(label) + 8;
        int th = fm.height() + 4;

        QRect bg_rect(x1, y1 - th > 0 ? y1 - th : y1, tw, th);
        painter.fillRect(bg_rect, color);
        painter.setPen(Qt::white);
        painter.drawText(bg_rect.adjusted(4, 2, -4, -2),
                         Qt::AlignLeft | Qt::AlignVCenter, label);
    }

    painter.end();
    return annotated;
}

// ═════════════════════════════════════════════════════════════════════════════
// Slots
// ═════════════════════════════════════════════════════════════════════════════

void MainWindow::onStartClicked()
{
    if (running_) return;

    // Update language.
    BridgeManager::Config bridge_cfg = bridge_manager_->config();
    bridge_cfg.lang = (lang_selector_->currentIndex() == 1)
                          ? BridgeManager::Language::Chinese
                          : BridgeManager::Language::English;
    bridge_manager_->setConfig(bridge_cfg);

    // Start LLM first (slow model load).
    llm_worker_->start();
    // Then start vision.
    vision_worker_->start();

    running_ = true;
    btn_start_->setEnabled(false);
    btn_stop_->setEnabled(true);
    status_label_->setText("Starting pipelines...");

    status_timer_->start(MainWindow::kStatusIntervalMs);

    std::cout << "[Main] Pipeline started." << std::endl;
}

void MainWindow::onStopClicked()
{
    if (!running_) return;

    vision_worker_->stop();
    llm_worker_->stop();

    running_ = false;
    btn_start_->setEnabled(true);
    btn_stop_->setEnabled(false);
    status_label_->setText("Stopped");

    status_timer_->stop();

    std::cout << "[Main] Pipeline stopped." << std::endl;
}

void MainWindow::onFrameReady(const QImage &frame)
{
    static int _vs = 0;
    if (++_vs % 3 != 0) { frame_count_.fetch_add(1); return; }
    // Draw boxes in 640x640 model space, then rotate with the frame.
    QImage annotated = drawDetections(frame);
    QImage rotated = annotated.transformed(QTransform().rotate(90));



    // Scale and display to QLabel width.
    int w = video_display_->width();
    int h = std::min(video_display_->height(), w * 9 / 16);
    QPixmap pixmap = QPixmap::fromImage(
        rotated.scaled(w, h, Qt::KeepAspectRatio, Qt::FastTransformation));
    video_display_->setPixmap(pixmap);

    frame_count_.fetch_add(1);
}

void MainWindow::onDetectionsReady(const FrameDetections &dets)
{
    std::lock_guard<std::mutex> lock(detections_mutex_);
    latest_detections_ = dets.detections;
}

void MainWindow::onTokenGenerated(const QString &token)
{
    // First token -> Prefill done -> resume video refresh.
    QTextCursor cursor = llm_output_->textCursor();
    cursor.movePosition(QTextCursor::End);
    cursor.insertText(token);

    auto *scrollbar = llm_output_->verticalScrollBar();
    if (scrollbar) scrollbar->setValue(scrollbar->maximum());
}

void MainWindow::onGenerationFinished()
{
    llm_output_->append("");
    llm_output_->append(
        "─── " + QDateTime::currentDateTime().toString("hh:mm:ss") + " ───");
}

void MainWindow::onError(const QString &message)
{
    std::cerr << "[Error] " << message.toStdString() << std::endl;
    status_label_->setText("ERROR: " + message);
    status_label_->setStyleSheet("padding: 2px 8px; color: #ff6b6b;");
}

void MainWindow::onStatusTick()
{
    int frames = frame_count_.exchange(0);
    last_fps_ = frames;
    fps_label_->setText(QString("FPS: %1").arg(frames));

    QString status = running_
        ? QString("Running | FPS: %1 | Display: 1080x1920 (portrait)")
              .arg(frames)
        : "Idle";
    status_label_->setText(status);
}
