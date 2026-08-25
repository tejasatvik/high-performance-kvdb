#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <queue>
#include <string>
#include <thread>
#include <vector>

namespace kvdb {
namespace threading {

// ============================================================================
// Thread Pool Statistics
// ============================================================================

struct ThreadPoolStats {
    size_t total_tasks_completed = 0;
    size_t pending_tasks = 0;
    size_t active_workers = 0;
    size_t total_workers = 0;
};

// ============================================================================
// Thread Pool
// ============================================================================

class ThreadPool {
public:
    /// Create a thread pool with the given number of worker threads.
    /// Defaults to hardware_concurrency() if num_threads is 0.
    explicit ThreadPool(size_t num_threads = 0);

    /// Destructor - stops all workers and joins threads.
    ~ThreadPool();

    // Non-copyable, non-movable
    ThreadPool(const ThreadPool&) = delete;
    ThreadPool& operator=(const ThreadPool&) = delete;
    ThreadPool(ThreadPool&&) = delete;
    ThreadPool& operator=(ThreadPool&&) = delete;

    /// Submit a task to the thread pool.
    /// The task will be executed by one of the worker threads.
    void submit(std::function<void()> task);

    /// Gracefully stop the thread pool.
    /// Finishes all pending tasks before stopping.
    void shutdown();

    /// Get current statistics.
    ThreadPoolStats stats() const;

    /// Get number of worker threads.
    size_t num_workers() const { return workers_.size(); }

    /// Check if the pool is running.
    bool is_running() const { return !stop_.load(std::memory_order_relaxed); }

private:
    void worker_loop(size_t worker_id);

    std::vector<std::thread> workers_;

    // Task queue protected by mutex + condition variable
    std::queue<std::function<void()>> task_queue_;
    mutable std::mutex queue_mutex_;
    std::condition_variable queue_cv_;

    // Shutdown flag
    std::atomic<bool> stop_{false};

    // Statistics
    std::atomic<size_t> tasks_completed_{0};
    std::atomic<size_t> active_workers_{0};
};

}  // namespace threading
}  // namespace kvdb
