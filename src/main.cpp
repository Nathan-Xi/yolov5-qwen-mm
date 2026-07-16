// yolov5-ds-mm -- RK3588 Hybrid Multi-Modal Application
// Entry point
//
// Architecture:
//   VisionWorker (NPU/YOLOv5) -> BridgeManager (semantic) -> LLMWorker (llama.cpp)
//   Both feed into MainWindow (Qt 5.15) for display.
//
// Thread Model:
//   - Main: Qt event loop (GUI) + BridgeManager
//   - Vision: GStreamer pipeline + NPU inference (appsink callback thread)
//   - LLM: llama.cpp auto-regressive generation (dedicated thread)
// All inter-thread communication uses Qt queued signals or Queue<T>.

#include <QApplication>
#include <QDebug>
#include <QSocketNotifier>
#include <iostream>

#include "MainWindow.hpp"
#include "Detection.hpp"

#ifdef __linux__
#include <sched.h>
#include <csignal>
#include <unistd.h>
#include <sys/socket.h>
#include <fstream>
#include <vector>
#include <algorithm>

// Self-pipe trick: UNIX signal -> Qt event loop.
// Ctrl-C / SIGTERM triggers clean shutdown via MainWindow destructor -> stop()
// -> GStreamer pipeline set to NULL -> /dev/video11 released -> no reboot needed.
static int g_sig_fd[2] = {-1, -1};
static void unixSignalHandler(int) {
    char c = 1;
    if (g_sig_fd[0] >= 0) ::write(g_sig_fd[0], &c, sizeof(c));
}

// Pin main thread to LITTLE cores 0-3 (Cortex-A55),
// leaving big cores 4-7 (Cortex-A76) exclusively for LLMWorker.
static void pinToLittleCores() {
    cpu_set_t mask;
    CPU_ZERO(&mask);
    for (int i = 0; i < 4; i++) CPU_SET(i, &mask);
    sched_setaffinity(0, sizeof(mask), &mask);
}

// Pin process to the highest-frequency cores (the 4x A76 big cores on RK3588).
// Reads cpufreq sysfs; silently skips if unavailable (VM/container).
static void pinToBigCores() {
    std::vector<std::pair<long, int>> cpu_freq;  // (max_freq_kHz, cpu_id)
    for (int i = 0; i < 64; ++i) {
        std::string path = "/sys/devices/system/cpu/cpu" + std::to_string(i) +
                           "/cpufreq/cpuinfo_max_freq";
        std::ifstream f(path);
        if (!f) continue;
        long freq = 0;
        f >> freq;
        if (freq > 0) cpu_freq.emplace_back(freq, i);
    }
    if (cpu_freq.empty()) return;  // Cannot read, skip binding.

    long max_f = std::max_element(cpu_freq.begin(), cpu_freq.end())->first;
    cpu_set_t mask;
    CPU_ZERO(&mask);
    int n = 0;
    for (auto &cf : cpu_freq) {
        if (cf.first == max_f) { CPU_SET(cf.second, &mask); ++n; }
    }
    if (n > 0 && sched_setaffinity(0, sizeof(mask), &mask) == 0) {
        std::cerr << "[Main] Pinned process to " << n << " big cores (@"
                  << max_f << " kHz)\n";
    }
}
#endif

int main(int argc, char *argv[])
{
#ifdef __linux__
    pinToLittleCores();  // Main thread on LITTLE cores, keep big ones for LLM.
#endif

    // RK3588 DSI screen: platform environment variables (must set before QApplication ctor).
    // 1) Disable atomic page-flip, use legacy drmModePageFlip instead.
    //    Only affects "eglfs + eglfs_kms" backend.
    qputenv("QT_QPA_EGLFS_KMS_ATOMIC", "0");

    // 2) Lock platform to eglfs. Auto-detect: no Wayland/X desktop -> use eglfs.
    //    On a development machine with desktop, respect existing DISPLAY/WAYLAND_DISPLAY.
    //    Build with -DYOLO_FORCE_EGLFS=ON to force eglfs at compile time.
    if (qgetenv("QT_QPA_PLATFORM").isEmpty()) {
#if defined(YOLO_DS_MM_FORCE_EGLFS)
        qputenv("QT_QPA_PLATFORM", "eglfs");
#else
        bool has_desktop = !qgetenv("WAYLAND_DISPLAY").isEmpty() ||
                           !qgetenv("DISPLAY").isEmpty();
        if (!has_desktop) qputenv("QT_QPA_PLATFORM", "eglfs");
#endif
    }

    std::cerr << "[Main] QT_QPA_PLATFORM=" << qgetenv("QT_QPA_PLATFORM").constData()
              << "  EGLFS_KMS_ATOMIC=" << qgetenv("QT_QPA_EGLFS_KMS_ATOMIC").constData()
              << "\n";

    // High-DPI support (Qt 5.6+)
#if QT_VERSION >= QT_VERSION_CHECK(5, 6, 0)
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
    QCoreApplication::setAttribute(Qt::AA_UseHighDpiPixmaps);
#endif

    QApplication app(argc, argv);
    app.setApplicationName("yolov5-ds-mm");
    app.setApplicationVersion("1.0.0");
    app.setOrganizationName("RK3588-Hybrid");

    // Dark palette for embedded display aesthetics.
    QPalette dark_palette;
    dark_palette.setColor(QPalette::Window,          QColor(45,  45,  48));
    dark_palette.setColor(QPalette::WindowText,      QColor(212, 212, 212));
    dark_palette.setColor(QPalette::Base,            QColor(30,  30,  30));
    dark_palette.setColor(QPalette::AlternateBase,   QColor(45,  45,  48));
    dark_palette.setColor(QPalette::ToolTipBase,     QColor(60,  60,  65));
    dark_palette.setColor(QPalette::ToolTipText,     QColor(212, 212, 212));
    dark_palette.setColor(QPalette::Text,            QColor(212, 212, 212));
    dark_palette.setColor(QPalette::Button,          QColor(45,  45,  48));
    dark_palette.setColor(QPalette::ButtonText,      QColor(212, 212, 212));
    dark_palette.setColor(QPalette::BrightText,      QColor(255, 0,   0));
    dark_palette.setColor(QPalette::Highlight,       QColor(42,  130, 218));
    dark_palette.setColor(QPalette::HighlightedText, QColor(255, 255, 255));
    app.setPalette(dark_palette);

#ifdef __linux__
    // Catch Ctrl-C / SIGTERM for clean shutdown via self-pipe -> Qt event loop.
    // GStreamer pipeline is set to NULL -> /dev/video11 is released,
    // avoiding the need to reboot before the next run.
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_sig_fd) == 0) {
        auto *sn = new QSocketNotifier(g_sig_fd[1], QSocketNotifier::Read, &app);
        QObject::connect(sn, &QSocketNotifier::activated, [&app]() {
            char c;
            ::read(g_sig_fd[1], &c, sizeof(c));
            std::cerr << "[Main] Signal received, quitting cleanly...\n";
            app.quit();
        });
        std::signal(SIGINT,  unixSignalHandler);
        std::signal(SIGTERM, unixSignalHandler);
    }
#endif

    // Register cross-thread signal MetaType.
    qRegisterMetaType<FrameDetections>("FrameDetections");

    MainWindow mainWindow;
    mainWindow.show();

    qInfo() << "yolov5-ds-mm v1.0.0 starting..."
            << "Qt:" << qVersion()
            << "Arch:" << QSysInfo::currentCpuArchitecture();

    return app.exec();
}
