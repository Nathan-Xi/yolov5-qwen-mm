#include "BridgeManager.hpp"
#include "VisionWorker.hpp"
#include "LLMWorker.hpp"

#include <algorithm>
#include <sstream>
#include <iostream>
#include <map>

BridgeManager::BridgeManager(QObject *parent)
    : QObject(parent)
{
}

void BridgeManager::setVisionWorker(VisionWorker *vision)
{
    if (vision_worker_) {
        disconnect(vision_worker_, nullptr, this, nullptr);
    }
    vision_worker_ = vision;
    connect(vision, &VisionWorker::detectionsReady,
            this, &BridgeManager::onDetections);
}

void BridgeManager::setLLMWorker(LLMWorker *llm)
{
    llm_worker_ = llm;
}

// YOLO detections arrive -> round-based dispatch.
void BridgeManager::onDetections(const FrameDetections &detections)
{
    // Ignore all detections while LLM is generating.
    if (state_ != State::IDLE) return;

    // Nothing detected this frame.
    if (detections.detections.empty()) return;

    // Enter the analysis round.
    state_ = State::ANALYZING;

    std::string scene_desc = buildSceneDescription(detections.detections);
    std::string prompt_str = buildPrompt(scene_desc);

    std::cout << "[Bridge] >>> IDLE->ANALYZING, prompt: " << prompt_str << std::endl;

    emit analysisStarted(QString::fromStdString(prompt_str));

    if (llm_worker_) {
        llm_worker_->enqueuePrompt(QString::fromStdString(prompt_str));
    }
}

// LLM finished -> back to IDLE, ready for next detection frame.
void BridgeManager::onGenerationFinished()
{
    if (state_ == State::ANALYZING) {
        state_ = State::IDLE;
        std::cout << "[Bridge] ANALYZING->IDLE, ready for next frame"
                  << std::endl;
    }
}

// Build scene description string: "personx1@bottom-left; carx1@top-right"
std::string BridgeManager::buildSceneDescription(
    const std::vector<Detection> &dets) const
{
    if (dets.empty()) return {};

    // Aggregate: label -> count + set of quadrant positions.
    struct Item {
        int count = 0;
        std::vector<std::string> positions;
    };
    std::map<std::string, Item> items;

    for (const auto &det : dets) {
        auto &item = items[det.label];
        item.count++;

        // Quadrant from 640x640 model coordinate space.
        std::string pos;
        pos += (det.y < 320) ? "top" : "bottom";
        pos += "-";
        pos += (det.x < 320) ? "left" : "right";

        if (std::find(item.positions.begin(), item.positions.end(), pos)
            == item.positions.end()) {
            item.positions.push_back(pos);
        }
    }

    // Sort by count descending.
    std::vector<std::pair<std::string, Item>> sorted(items.begin(),
                                                      items.end());
    std::sort(sorted.begin(), sorted.end(),
              [](const auto &a, const auto &b) { return a.second.count > b.second.count; });

    int max = config_.max_detections_in_prompt;
    std::ostringstream oss;
    for (int i = 0; i < (int)sorted.size() && i < max; i++) {
        if (i > 0) oss << "; ";
        oss << sorted[i].first;
        if (sorted[i].second.count > 1) oss << "x" << sorted[i].second.count;
        oss << "@" << sorted[i].second.positions[0];
        for (size_t p = 1; p < sorted[i].second.positions.size(); p++)
            oss << "/" << sorted[i].second.positions[p];
    }
    return oss.str();
}

// Fill prompt template with scene description.
std::string BridgeManager::buildPrompt(const std::string &scene_desc) const
{
    const char *tmpl = (config_.lang == Language::Chinese)
                           ? kPromptChinese
                           : kPromptEnglish;

    std::string result(tmpl);
    auto pos = result.find("%s");
    if (pos != std::string::npos) {
        result.replace(pos, 2, scene_desc);
    }
    return result;
}
