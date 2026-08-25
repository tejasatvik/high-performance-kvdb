#include "threading/thread_pool.h"

#include <iostream>

namespace kvdb {
namespace threading {

ThreadPool::ThreadPool(size_t num_threads) {
    if (num_threads == 0) {
        num_threads = std::thread::hardware_concurrency();
        if (num_threads == 0) num_threads = 4; // Fallback
    }

    workers_.reserve(num_threads);
    for (size_t i = 0; i < num_threads; ++i) {
        workers_.emplace_back(&ThreadPool::worker_loop, this, i);
    }
}

ThreadPool::~ThreadPool() {
    shutdown();
}

void ThreadPool::submit(std::function<void()> task) {
    if (stop_.load(std::memory_order_relaxed)) {
        return; // Silently drop tasks after shutdown
    }

    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        task_queue_.push(std::move(task));
    }
    queue_cv_.notify_one();
}

void ThreadPool::shutdown() {
    bool expected = false;
    if (!stop_.compare_exchange_strong(expected, true)) {
        return; // Already stopped
    }

    queue_cv_.notify_all();

    for (auto& worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
}

ThreadPoolStats ThreadPool::stats() const {
    ThreadPoolStats s;
    s.total_tasks_completed = tasks_completed_.load(std::memory_order_relaxed);
    s.active_workers = active_workers_.load(std::memory_order_relaxed);
    s.total_workers = workers_.size();

    {
        std::lock_guard<std::mutex> lock(queue_mutex_);
        s.pending_tasks = task_queue_.size();
    }

    return s;
}

void ThreadPool::worker_loop(size_t /*worker_id*/) {
    while (true) {
        std::function<void()> task;

        {
            std::unique_lock<std::mutex> lock(queue_mutex_);
            queue_cv_.wait(lock, [this] {
                return stop_.load(std::memory_order_relaxed) || !task_queue_.empty();
            });

            if (stop_.load(std::memory_order_relaxed) && task_queue_.empty()) {
                return;
            }

            task = std::move(task_queue_.front());
            task_queue_.pop();
        }

        active_workers_.fetch_add(1, std::memory_order_relaxed);

        try {
            task();
        } catch (const std::exception& e) {
            std::cerr << "[ThreadPool] Task threw exception: " << e.what() << std::endl;
        } catch (...) {
            std::cerr << "[ThreadPool] Task threw unknown exception" << std::endl;
        }

        active_workers_.fetch_sub(1, std::memory_order_relaxed);
        tasks_completed_.fetch_add(1, std::memory_order_relaxed);
    }
}

}  // namespace threading
}  // namespace kvdb
