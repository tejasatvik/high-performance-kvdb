#include "test_framework.h"
#include "threading/thread_pool.h"

#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace kvdb::threading;

// ============================================================================
// Thread Pool Tests
// ============================================================================

TEST(pool_basic_submit) {
    ThreadPool pool(4);
    std::atomic<int> counter{0};

    for (int i = 0; i < 100; ++i) {
        pool.submit([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.shutdown();
    ASSERT_EQ(counter.load(), 100);
}

TEST(pool_heavy_load) {
    ThreadPool pool(4);
    std::atomic<int> counter{0};
    const int total = 100000;

    for (int i = 0; i < total; ++i) {
        pool.submit([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.shutdown();
    ASSERT_EQ(counter.load(), total);
}

TEST(pool_stats) {
    ThreadPool pool(4);
    std::atomic<int> counter{0};

    for (int i = 0; i < 50; ++i) {
        pool.submit([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.shutdown();

    auto stats = pool.stats();
    ASSERT_EQ(stats.total_tasks_completed, 50u);
    ASSERT_EQ(stats.total_workers, 4u);
}

TEST(pool_exception_safety) {
    ThreadPool pool(2);
    std::atomic<int> counter{0};

    // Submit task that throws
    pool.submit([]() {
        throw std::runtime_error("test exception");
    });

    // Submit normal tasks after
    for (int i = 0; i < 10; ++i) {
        pool.submit([&counter]() {
            counter.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.shutdown();
    ASSERT_EQ(counter.load(), 10);
}

TEST(pool_default_threads) {
    ThreadPool pool; // Default constructor
    ASSERT_TRUE(pool.num_workers() > 0);
    pool.shutdown();
}

TEST(pool_is_running) {
    ThreadPool pool(2);
    ASSERT_TRUE(pool.is_running());
    pool.shutdown();
    ASSERT_TRUE(!pool.is_running());
}

TEST(pool_double_shutdown) {
    ThreadPool pool(2);
    pool.shutdown();
    pool.shutdown(); // Should not crash
}

TEST(pool_concurrent_submit) {
    ThreadPool pool(4);
    std::atomic<int> counter{0};
    const int threads = 8;
    const int tasks_per_thread = 1000;

    std::vector<std::thread> submitters;
    for (int t = 0; t < threads; ++t) {
        submitters.emplace_back([&pool, &counter, tasks_per_thread]() {
            for (int i = 0; i < tasks_per_thread; ++i) {
                pool.submit([&counter]() {
                    counter.fetch_add(1, std::memory_order_relaxed);
                });
            }
        });
    }

    for (auto& t : submitters) {
        t.join();
    }

    pool.shutdown();
    ASSERT_EQ(counter.load(), threads * tasks_per_thread);
}
