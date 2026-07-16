#ifndef BRIDGE_MANAGER_HPP
#define BRIDGE_MANAGER_HPP

#include <QObject>
#include <string>
#include <vector>

#include "Detection.hpp"

class VisionWorker;
class LLMWorker;

// Round-based Bridge: IDLE -> ANALYZING -> IDLE
// IDLE: waits for a non-empty YOLO detection frame.
//       On arrival -> builds prompt from detections -> sends to LLM -> ANALYZING
// ANALYZING: LLM is generating; all new detections are ignored.
//       LLM finishes (onGenerationFinished) -> back to IDLE
class BridgeManager : public QObject {
    Q_OBJECT

public:
    enum class Language { Chinese, English };
    enum class State { IDLE, ANALYZING };

    struct Config {
        Language lang = Language::English;
        int    max_detections_in_prompt = 10;
    };

    explicit BridgeManager(QObject *parent = nullptr);
    ~BridgeManager() override = default;

    void setConfig(const Config &cfg) { config_ = cfg; }
    const Config& config() const { return config_; }

    void setVisionWorker(VisionWorker *vision);
    void setLLMWorker(LLMWorker *llm);
    State state() const { return state_; }

public slots:
    // Receives YOLO detections (streaming).
    void onDetections(const FrameDetections &detections);

    // LLM finishes -> back to IDLE.
    void onGenerationFinished();

signals:
    // A new analysis round starts.
    void analysisStarted(const QString &prompt);

private:
    std::string buildSceneDescription(const std::vector<Detection> &dets) const;
    std::string buildPrompt(const std::string &scene_desc) const;

    State state_ = State::IDLE;
    Config config_;

    VisionWorker *vision_worker_ = nullptr;
    LLMWorker    *llm_worker_    = nullptr;

    static constexpr const char *kPromptChinese = R"(摄像头检测到以下物体（仅这些，勿添加其它）：
%s
Say what objects are where in one sentence.)";

    static constexpr const char *kPromptEnglish = R"(Describe objects and guess their relative positions (e.g., 'on', 'next to', 'above').

Data: cat×1@center; mat×1@center
Sentence: A cat is on a mat in the center.

Data: monitor×1@top; keyboard×1@bottom
Sentence: A monitor is above a keyboard.

Data: person×1@left; car×1@left
Sentence: A person is standing next to a car on the left.

Data: %s
Sentence:)";
};

#endif // BRIDGE_MANAGER_HPP
