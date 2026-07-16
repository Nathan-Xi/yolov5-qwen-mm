#ifndef LLM_WORKER_HPP
#define LLM_WORKER_HPP

#include <QObject>
#include <QThread>
#include <memory>
#include <atomic>
#include <string>
#include <functional>

#include "Queue.hpp"

// llama.cpp forward declarations.
struct llama_model;
struct llama_vocab;
struct llama_context;
struct llama_batch;
struct llama_sampler;

// llama.cpp inference worker for Qwen2.5-0.5B.
// Runs in its own thread. Receives prompts via a thread-safe Queue,
// runs auto-regressive inference with ARM NEON, and emits generated text.
// The inference loop is preemptible so the vision pipeline is never blocked.
class LLMWorker : public QObject {
    Q_OBJECT

public:
    explicit LLMWorker(QObject *parent = nullptr);
    ~LLMWorker() override;

    // Configuration -- set before start().

    // Path to the GGUF model file.
    void setModelPath(const std::string &path) { model_path_ = path; }
    // Number of CPU threads for inference.
    void setThreadCount(int n) { n_threads_ = n; }
    // Max tokens to generate per prompt.
    void setMaxTokens(int n) { max_tokens_ = n; }
    // Sampling temperature (0 = greedy).
    void setTemperature(float t) { temperature_ = t; }
    // Top-p nucleus sampling threshold.
    void setTopP(float p) { top_p_ = p; }
    // Prompt context size (in tokens).
    void setContextSize(int n) { ctx_size_ = n; }
    // Batch size for prompt processing.
    void setBatchSize(int n) { batch_size_ = n; }

    // Queue for incoming prompts (shared with BridgeManager).
    Queue<std::string>* inputQueue() { return &input_queue_; }

public slots:
    void start();
    void stop();
    void enqueuePrompt(const QString &prompt);

signals:
    void tokenGenerated(const QString &token);
    void generationFinished();
    void errorOccurred(const QString &message);
    void modelLoadProgress(int percent);
    void statusChanged(const QString &status);

private:
    bool loadModel();
    void generate(const std::string &prompt);
    std::vector<int> tokenize(const std::string &text, bool add_bos) const;

    // State
    std::string  model_path_;
    int          n_threads_    = 4;
    int          max_tokens_   = 256;
    float        temperature_  = 0.6f;
    float        top_p_        = 0.9f;
    int          ctx_size_     = 512;
    int          batch_size_   = 64;

    // llama.cpp objects
    llama_model    *model_   = nullptr;
    llama_context  *ctx_     = nullptr;

    // Thread control
    Queue<std::string>  input_queue_{4};   // Bounded to avoid OOM
    std::atomic<bool>   running_{false};
    std::atomic<bool>   stop_requested_{false};
};

#endif // LLM_WORKER_HPP
