#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace nomi {

/**
 * Serialized single-thread background worker queue with optional key-based coalescing.
 *
 * - FIFO tasks (coalesceKey == 0) always run in strict submission order.
 * - Coalesced tasks (coalesceKey != 0) supersede any earlier unstarted queued task
 *   with the same key and are appended at the tail so the latest state transition
 *   executes in chronological order relative to other queued commands.
 * - stop() cancels unstarted queued tasks, waits for any in-flight task to finish,
 *   and joins the worker thread cleanly.
 */
class ControlWorker {
public:
    using Task = std::function<void()>;
    using Hook = std::function<void()>;

    ControlWorker() = default;

    ~ControlWorker() { stop(); }

    ControlWorker(const ControlWorker&) = delete;
    ControlWorker& operator=(const ControlWorker&) = delete;

    void start(Hook onThreadStart = {}, Hook onThreadExit = {}) {
        if (started_.load(std::memory_order_acquire)) {
            return;
        }
        std::lock_guard<std::mutex> lifeLk(lifecycleMtx_);
        if (started_.load(std::memory_order_acquire)) {
            return;
        }
        {
            std::lock_guard<std::mutex> lk(mtx_);
            stopping_ = false;
            running_ = true;
            busy_ = false;
        }
        worker_ = std::thread(&ControlWorker::runLoop, this, std::move(onThreadStart), std::move(onThreadExit));
        started_.store(true, std::memory_order_release);
    }

    void stop() {
        std::lock_guard<std::mutex> lifeLk(lifecycleMtx_);
        started_.store(false, std::memory_order_release);
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!running_ && !worker_.joinable()) {
                return;
            }
            stopping_ = true;
            queue_.clear();
        }
        cv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        {
            std::lock_guard<std::mutex> lk(mtx_);
            running_ = false;
            stopping_ = false;
            busy_ = false;
        }
        idleCv_.notify_all();
    }

    bool enqueue(Task task) { return enqueueCoalesced(0, std::move(task)); }

    bool enqueueCoalesced(uint32_t coalesceKey, Task task) {
        if (!task) {
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(mtx_);
            if (!running_ || stopping_) {
                return false;
            }
            if (coalesceKey != 0) {
                for (auto it = queue_.begin(); it != queue_.end();) {
                    if (it->coalesceKey == coalesceKey) {
                        it = queue_.erase(it);
                    } else {
                        ++it;
                    }
                }
            }
            queue_.push_back(QueuedItem{coalesceKey, std::move(task)});
        }
        cv_.notify_one();
        return true;
    }

    void waitUntilIdle() {
        std::unique_lock<std::mutex> lk(mtx_);
        idleCv_.wait(lk, [this]() { return !running_ || (queue_.empty() && !busy_); });
    }

    bool isRunning() const { return started_.load(std::memory_order_acquire); }

    size_t pendingCount() const {
        std::lock_guard<std::mutex> lk(mtx_);
        return queue_.size();
    }

private:
    struct QueuedItem {
        uint32_t coalesceKey = 0;
        Task task;
    };

    void runLoop(Hook onThreadStart, Hook onThreadExit) {
        if (onThreadStart) {
            onThreadStart();
        }

        while (true) {
            Task current;
            {
                std::unique_lock<std::mutex> lk(mtx_);
                cv_.wait(lk, [this]() { return stopping_ || !queue_.empty(); });
                if (stopping_) {
                    break;
                }
                current = std::move(queue_.front().task);
                queue_.pop_front();
                busy_ = true;
            }

            if (current) {
                current();
            }

            {
                std::lock_guard<std::mutex> lk(mtx_);
                busy_ = false;
                if (queue_.empty()) {
                    idleCv_.notify_all();
                }
            }
        }

        if (onThreadExit) {
            onThreadExit();
        }
    }

    std::atomic<bool> started_{false};
    std::mutex lifecycleMtx_;
    mutable std::mutex mtx_;
    std::condition_variable cv_;
    std::condition_variable idleCv_;
    std::deque<QueuedItem> queue_;
    bool running_ = false;
    bool stopping_ = false;
    bool busy_ = false;
    std::thread worker_;
};

/**
 * Helper for monotonic generation filtering of asynchronous device refresh snapshots.
 */
inline bool shouldAcceptDeviceRefreshGeneration(uint64_t snapshotGen, uint64_t latestRequestedGen,
                                                uint64_t lastAppliedGen) {
    return snapshotGen > lastAppliedGen && snapshotGen >= latestRequestedGen;
}

} // namespace nomi
