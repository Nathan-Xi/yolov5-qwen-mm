#include "LLMWorker.hpp"

// ── llama.cpp ─────────────────────────────────────────────────────────────────
#include <llama.h>

// ── Standard ──────────────────────────────────────────────────────────────────
#include <iostream>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <thread>
#include <chrono>
#include <random>
#include <vector>
#include <sys/stat.h>
#include <sched.h>
#include <cstring>
#include <cerrno>

// -- Construction / Destruction -----

LLMWorker::LLMWorker(QObject *parent)
    : QObject(parent)
{
}

LLMWorker::~LLMWorker()
{
    stop();

    if (ctx_) {
        llama_free(ctx_);
        ctx_ = nullptr;
    }
    if (model_) {
        llama_model_free(model_);
        model_ = nullptr;
    }
    llama_backend_free();
}

// ═════════════════════════════════════════════════════════════════════════════
static int64_t file_size(const std::string &path)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0) return -1;
    return st.st_size;
}

// -- Public slots -----

void LLMWorker::start()
{
    if (running_.exchange(true)) return;

    if (!model_) {
        std::cout << "[LLM] Loading model..." << std::endl;
        emit statusChanged("LLM: Loading model...");

        if (!loadModel()) {
            emit errorOccurred("LLM model load FAILED");
            running_.store(false);
            return;
        }
        std::cout << "[LLM] Model loaded OK" << std::endl;
        emit statusChanged("LLM: Model loaded, ready");
    }

    stop_requested_.store(false);
    std::cout << "[LLM] Inference thread starting..." << std::endl;
        // Pin to big cores (Cortex-A76, cores 4-7).
        cpu_set_t cpuset;
        CPU_ZERO(&cpuset);
        for (int i = 4; i < 8; i++) CPU_SET(i, &cpuset);
        if (sched_setaffinity(0, sizeof(cpuset), &cpuset) == 0) {
            std::cout << "[LLM] Pinned to big cores (CPU 4-7)" << std::endl;
        } else {
            std::cerr << "[LLM] sched_setaffinity: " << std::strerror(errno) << std::endl;
        }


    std::thread([this]() {
        std::cout << "[LLM] Inference thread started, waiting for prompts..." << std::endl;
        emit modelLoadProgress(100);

        while (running_.load()) {
            auto prompt_opt = input_queue_.try_pop_for(std::chrono::milliseconds(200));
            if (!prompt_opt.has_value()) continue;

            const std::string prompt = std::move(prompt_opt.value());
            if (prompt.empty()) continue;
            if (!running_.load() || stop_requested_.load()) break;

            std::cout << "\n[LLM] Processing prompt (" << prompt.size()
                      << " chars)..." << std::endl;
            generate(prompt);
            emit generationFinished();
            std::cout << "[LLM] Generation finished." << std::endl;
            emit statusChanged("LLM: Waiting for scene...");
        }

        running_.store(false);
        std::cout << "[LLM] Worker thread exiting." << std::endl;
    }).detach();
}

void LLMWorker::stop()
{
    stop_requested_.store(true);
    running_.store(false);
    input_queue_.close();
}

void LLMWorker::enqueuePrompt(const QString &prompt)
{
    if (!running_.load()) {
        std::cerr << "[LLM] Cannot enqueue — worker not running." << std::endl;
        return;
    }
    input_queue_.push(prompt.toStdString());
}

// ═════════════════════════════════════════════════════════════════════════════
// Model loading
// ═════════════════════════════════════════════════════════════════════════════

bool LLMWorker::loadModel()
{
    if (model_path_.empty()) {
        std::cerr << "[LLM] No model path specified." << std::endl;
        return false;
    }

    int64_t fsize = file_size(model_path_);
    std::cout << "[LLM] Model file: " << model_path_
              << " (" << (fsize / (1024*1024)) << " MB)" << std::endl;
    if (fsize < 0) {
        std::cerr << "[LLM] Cannot stat model file!" << std::endl;
        return false;
    }

    std::ifstream f(model_path_);
    if (!f.is_open()) {
        std::cerr << "[LLM] Cannot open model file!" << std::endl;
        return false;
    }
    f.close();

    std::cout << "[LLM] Loading model (10-30s on RK3588)..." << std::endl;
    std::cout << "[LLM] Context: " << ctx_size_ << ", threads: " << n_threads_
              << ", batch: " << batch_size_ << std::endl;

    llama_backend_init();

    llama_model_params model_params = llama_model_default_params();
    std::cout << "[LLM] llama_model_load_from_file()..." << std::endl;
    model_ = llama_model_load_from_file(model_path_.c_str(), model_params);
    if (!model_) {
        std::cerr << "[LLM] llama_model_load_from_file() returned NULL!" << std::endl;
        return false;
    }
    std::cout << "[LLM] Model loaded from file." << std::endl;

    llama_context_params ctx_params = llama_context_default_params();
    ctx_params.n_ctx           = ctx_size_;
    ctx_params.n_batch         = 2048;   // Hold long prompts; video is safely frozen during Prefill.
    ctx_params.n_threads       = n_threads_;
    ctx_params.n_threads_batch = 2;   // 2 threads for Prefill, video frozen so safe.
    ctx_params.flash_attn    = true;       // Flash Attention reduces DDR access, Prefill 30-50% faster.

    std::cout << "[LLM] llama_init_from_model()..." << std::endl;
    ctx_ = llama_init_from_model(model_, ctx_params);
    if (!ctx_) {
        std::cerr << "[LLM] llama_init_from_model() returned NULL!" << std::endl;
        llama_model_free(model_);
        model_ = nullptr;
        return false;
    }

    const llama_vocab *vocab = llama_model_get_vocab(model_);
    if (vocab) {
        std::cout << "[LLM] Vocab: " << llama_vocab_n_tokens(vocab)
                  << " tokens, BOS=" << llama_vocab_bos(vocab)
                  << ", EOS=" << llama_vocab_eos(vocab) << std::endl;
    }
    std::cout << "[LLM] Context: " << llama_n_ctx(ctx_) << " tokens" << std::endl;
    std::cout << "[LLM] Model loaded successfully!" << std::endl;
    return true;
}

// ═════════════════════════════════════════════════════════════════════════════
// Tokenization (llama.cpp b4999 API)
// ═════════════════════════════════════════════════════════════════════════════

std::vector<int> LLMWorker::tokenize(const std::string &text, bool add_bos) const
{
    const llama_vocab *vocab = llama_model_get_vocab(model_);
    if (!vocab) { std::cerr << "[LLM] No vocab!" << std::endl; return {}; }

    int n = llama_tokenize(vocab, text.data(), static_cast<int>(text.size()),
                           nullptr, 0, add_bos, false);
    int needed = (n > 0) ? n : -n;
    if (needed <= 0) {
        std::cerr << "[LLM] tokenize probe=" << n << " for: \""
                  << text.substr(0, 40) << "\"" << std::endl;
        return {};
    }

    std::vector<llama_token> tokens(static_cast<size_t>(needed));
    n = llama_tokenize(vocab, text.data(), static_cast<int>(text.size()),
                       tokens.data(), static_cast<int>(tokens.size()),
                       add_bos, false);
    if (n < 0) return {};
    tokens.resize(static_cast<size_t>(n));
    return tokens;
}

// ═════════════════════════════════════════════════════════════════════════════
// Generation (llama.cpp b4999 API)
// ═════════════════════════════════════════════════════════════════════════════

void LLMWorker::generate(const std::string &prompt)
{
    const llama_vocab *vocab = llama_model_get_vocab(model_);
    if (!vocab) { std::cerr << "[LLM] No vocab!" << std::endl; return; }

    // ── Tokenize ─────────────────────────────────────────────────────────────
    std::cout << "[LLM] Tokenizing..." << std::endl;
    auto prompt_tokens = tokenize(prompt, true);
    int n_prompt = static_cast<int>(prompt_tokens.size());
    std::cout << "[LLM] Prompt tokens: " << n_prompt << std::endl;

    if (n_prompt == 0) {
        std::cerr << "[LLM] Zero prompt tokens!" << std::endl;
        return;
    }
    if (n_prompt >= ctx_size_) {
        std::cerr << "[LLM] Prompt too long (" << n_prompt
                  << " > " << ctx_size_ << ")" << std::endl;
        return;
    }

    // Eval prompt (micro-chunking + DDR yielding, video keeps refreshing).
    //    After each 64-token chunk, sleep 16ms so the display controller (VOP)
    //    can read framebuffer without DDR contention -> no DRM EBUSY.
    emit statusChanged(QString("LLM: Processing %1 tokens...").arg(n_prompt));

    const int CHUNK = 64;
    std::cout << "[LLM] llama_decode (prompt eval, " << n_prompt
              << " tokens in chunks of " << CHUNK << ")..." << std::endl;

    for (int off = 0; off < n_prompt; off += CHUNK) {
        int cur = std::min(CHUNK, n_prompt - off);
        llama_batch batch = llama_batch_init(cur, 0, 1);
        for (int j = 0; j < cur; j++) {
            batch.token[j]    = prompt_tokens[off + j];
            batch.pos[j]      = off + j;
            batch.n_seq_id[j] = 1;
            batch.seq_id[j][0]= 0;
            batch.logits[j]   = (off + j == n_prompt - 1);
        }
        batch.n_tokens = cur;

        if (llama_decode(ctx_, batch) != 0) {
            llama_batch_free(batch);
            std::cerr << "[LLM] llama_decode failed at offset " << off << std::endl;
            return;
        }
        llama_batch_free(batch);

        // Yield DDR bus: sleep 16ms = 1 VSYNC period so
        // VOP can safely read framebuffer and Qt can safely flip.
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    std::cout << "[LLM] Prompt eval done." << std::endl;

    // ── Build sampler chain ─────────────────────────────────────────────────
    struct SamplerDeleter {
        void operator()(llama_sampler *s) { if (s) llama_sampler_free(s); }
    };
    std::unique_ptr<llama_sampler, SamplerDeleter> sampler(nullptr);

    if (temperature_ <= 0.0f) {
        sampler.reset(llama_sampler_init_greedy());
        std::cout << "[LLM] Sampler: greedy" << std::endl;
    } else {
        auto sparams = llama_sampler_chain_default_params();
        llama_sampler *chain = llama_sampler_chain_init(sparams);
        if (!chain) {
            std::cerr << "[LLM] Failed to create sampler chain." << std::endl;
            return;
        }
        llama_sampler_chain_add(chain, llama_sampler_init_top_p(top_p_, 1));
        llama_sampler_chain_add(chain, llama_sampler_init_temp(temperature_));
        std::random_device rd;
        llama_sampler_chain_add(chain, llama_sampler_init_dist(rd()));
        sampler.reset(chain);
        std::cout << "[LLM] Sampler: top_p(" << top_p_
                  << ")→temp(" << temperature_ << ")→dist" << std::endl;
    }

    // ── Auto-regressive generation ──────────────────────────────────────────
    // Use explicit batch with manual seq position to avoid O(n^2).
    emit statusChanged("LLM: Generating...");

    auto t0 = std::chrono::steady_clock::now();
    int n_generated = 0;
    llama_batch dec_batch = llama_batch_init(1, 0, 1);  // 1 token, no embed, 1 seq

    while (n_generated < max_tokens_ && !stop_requested_.load()) {
        auto ts = std::chrono::steady_clock::now();

        const llama_token sampled = llama_sampler_sample(sampler.get(), ctx_, -1);
        auto t1 = std::chrono::steady_clock::now();

        if (sampled < 0) { break; }

        if (llama_vocab_is_eog(vocab, sampled)) {
            auto d = std::chrono::duration<double>(t1 - ts).count();
            std::cout << "[LLM] step " << n_generated << ": EOG after sample " << d << "s" << std::endl;
            break;
        }

        char buf[24];
        int n = llama_token_to_piece(vocab, sampled, buf, sizeof(buf), 0, false);
        std::string token_str = (n > 0) ? std::string(buf, n) : "?";
        if (n > 0) {
            emit tokenGenerated(QString::fromStdString(token_str));
        }

        llama_sampler_accept(sampler.get(), sampled);

        dec_batch.n_tokens = 1;
        dec_batch.token[0]  = sampled;
        dec_batch.pos[0]    = n_prompt + n_generated;
        dec_batch.n_seq_id[0] = 1;
        dec_batch.seq_id[0][0] = 0;
        dec_batch.logits[0] = true;

        auto t2 = std::chrono::steady_clock::now();
        if (llama_decode(ctx_, dec_batch) != 0) {
            std::cerr << "[LLM] decode step " << n_generated << " failed." << std::endl;
            break;
        }
        auto t3 = std::chrono::steady_clock::now();

        double dt_sample = std::chrono::duration<double>(t1 - ts).count();
        double dt_decode = std::chrono::duration<double>(t3 - t2).count();
        if (n_generated < 5 || n_generated % 10 == 0) {
            std::cout << "[LLM] step " << n_generated << ": sample=" << dt_sample
                      << "s decode=" << dt_decode << "s tok=\"" << token_str << "\"" << std::endl;
        }
        ++n_generated;
        if (n_generated % 16 == 0) std::this_thread::yield();
    }

    llama_batch_free(dec_batch);
    llama_kv_self_seq_rm(ctx_, -1, -1, -1);
    auto t1 = std::chrono::steady_clock::now();
    double dt_s = std::chrono::duration<double>(t1 - t0).count();
    double tok_s = (dt_s > 0.001) ? n_generated / dt_s : 0.0;
    std::cout << "[LLM] Generated " << n_generated << " tokens ("
              << (n_prompt + n_generated) << " total, "
              << dt_s << "s, " << tok_s << " tok/s)" << std::endl;
}
