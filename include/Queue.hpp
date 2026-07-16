#ifndef QUEUE_HPP
#define QUEUE_HPP

#include <queue>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <optional>

// Thread-safe blocking queue (single-producer, single-consumer friendly).
// Decouples the VisionWorker -> BridgeManager -> LLMWorker pipeline so that
// the 15-30 FPS vision stream is never blocked by ~s/step LLM inference.
template <typename T>
class Queue {
public:
    explicit Queue(size_t max_size = 8)
        : max_size_(max_size) {}

    // -- Producer interface --

    // Push an item; blocks if the queue is full.
    void push(T item) {
        {
            std::unique_lock lock(mutex_);
            not_full_.wait(lock, [this] { return queue_.size() < max_size_ || closed_; });
            if (closed_) return;
            queue_.push(std::move(item));
        }
        not_empty_.notify_one();
    }

    // Non-blocking try; returns false if the queue is full.
    bool try_push(T item) {
        {
            std::unique_lock lock(mutex_);
            if (queue_.size() >= max_size_ || closed_) return false;
            queue_.push(std::move(item));
        }
        not_empty_.notify_one();
        return true;
    }

    // -- Consumer interface --

    // Blocking pop (indefinite wait).
    T pop() {
        std::unique_lock lock(mutex_);
        not_empty_.wait(lock, [this] { return !queue_.empty() || closed_; });
        if (queue_.empty()) return T{};  // closed and empty -> default T
        T item = std::move(queue_.front());
        queue_.pop();
        lock.unlock();
        not_full_.notify_one();
        return item;
    }

    // Try pop with timeout.
    std::optional<T> try_pop_for(std::chrono::milliseconds timeout) {
        std::unique_lock lock(mutex_);
        if (!not_empty_.wait_for(lock, timeout, [this] { return !queue_.empty() || closed_; })) {
            return std::nullopt;
        }
        if (queue_.empty()) return std::nullopt;
        T item = std::move(queue_.front());
        queue_.pop();
        lock.unlock();
        not_full_.notify_one();
        return item;
    }

    // -- Control --

    // Close the queue; waking all waiters.
    void close() {
        {
            std::unique_lock lock(mutex_);
            closed_ = true;
        }
        not_empty_.notify_all();
        not_full_.notify_all();
    }

    bool is_closed() const {
        std::unique_lock lock(mutex_);
        return closed_;
    }

    size_t size() const {
        std::unique_lock lock(mutex_);
        return queue_.size();
    }

    bool empty() const {
        std::unique_lock lock(mutex_);
        return queue_.empty();
    }

private:
    size_t             max_size_;
    std::queue<T>      queue_;
    mutable std::mutex      mutex_;
    std::condition_variable not_empty_;
    std::condition_variable not_full_;
    bool               closed_ = false;

    // Non-copyable, non-movable
    Queue(const Queue&) = delete;
    Queue& operator=(const Queue&) = delete;
    Queue(Queue&&) = delete;
    Queue& operator=(Queue&&) = delete;
};

#endif // QUEUE_HPP
