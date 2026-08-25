#include "core/kv_store.h"
#include "threading/thread_pool.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <numeric>
#include <random>
#include <string>
#include <thread>
#include <vector>

using namespace kvdb;

// ============================================================================
// Benchmark Utilities
// ============================================================================

struct BenchResult {
    std::string name;
    double total_seconds;
    size_t total_ops;
    double ops_per_sec;
    double p50_us;
    double p95_us;
    double p99_us;
    double avg_us;
};

/// Collect per-operation latencies and compute percentiles
class LatencyCollector {
public:
    void record(double microseconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        latencies_.push_back(microseconds);
    }

    BenchResult compute(const std::string& name, double total_seconds) {
        std::lock_guard<std::mutex> lock(mutex_);
        std::sort(latencies_.begin(), latencies_.end());

        size_t n = latencies_.size();
        BenchResult r;
        r.name = name;
        r.total_seconds = total_seconds;
        r.total_ops = n;
        r.ops_per_sec = static_cast<double>(n) / total_seconds;

        if (n > 0) {
            r.avg_us = std::accumulate(latencies_.begin(), latencies_.end(), 0.0) / n;
            r.p50_us = latencies_[n * 50 / 100];
            r.p95_us = latencies_[n * 95 / 100];
            r.p99_us = latencies_[n * 99 / 100];
        }

        return r;
    }

private:
    std::vector<double> latencies_;
    std::mutex mutex_;
};

void print_result(const BenchResult& r) {
    std::cout << "  ┌─────────────────────────────────────────┐" << std::endl;
    std::cout << "  │ " << std::left << std::setw(40) << r.name << "│" << std::endl;
    std::cout << "  ├─────────────────────────────────────────┤" << std::endl;
    std::cout << "  │ Total ops:    " << std::setw(26) << r.total_ops << "│" << std::endl;
    std::cout << "  │ Duration:     " << std::setw(22) << std::fixed << std::setprecision(3)
              << r.total_seconds << " sec" << " │" << std::endl;
    std::cout << "  │ Throughput:   " << std::setw(20) << std::fixed << std::setprecision(0)
              << r.ops_per_sec << " ops/s" << " │" << std::endl;
    std::cout << "  │ Avg latency:  " << std::setw(22) << std::fixed << std::setprecision(2)
              << r.avg_us << " μs" << " │" << std::endl;
    std::cout << "  │ P50 latency:  " << std::setw(22) << r.p50_us << " μs" << " │" << std::endl;
    std::cout << "  │ P95 latency:  " << std::setw(22) << r.p95_us << " μs" << " │" << std::endl;
    std::cout << "  │ P99 latency:  " << std::setw(22) << r.p99_us << " μs" << " │" << std::endl;
    std::cout << "  └─────────────────────────────────────────┘" << std::endl;
}

// ============================================================================
// Benchmarks
// ============================================================================

/// Benchmark: Single-threaded SET operations
BenchResult bench_single_thread_set(size_t num_ops) {
    core::KVStore store;
    LatencyCollector collector;

    auto start = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < num_ops; ++i) {
        auto op_start = std::chrono::high_resolution_clock::now();
        store.set("key:" + std::to_string(i), "value:" + std::to_string(i));
        auto op_end = std::chrono::high_resolution_clock::now();

        double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
        collector.record(us);
    }

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute("Single-thread SET", seconds);
}

/// Benchmark: Single-threaded GET operations (with pre-populated data)
BenchResult bench_single_thread_get(size_t num_ops) {
    core::KVStore store;

    // Pre-populate
    for (size_t i = 0; i < num_ops; ++i) {
        store.set("key:" + std::to_string(i), "value:" + std::to_string(i));
    }

    LatencyCollector collector;
    auto start = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < num_ops; ++i) {
        auto op_start = std::chrono::high_resolution_clock::now();
        store.get("key:" + std::to_string(i));
        auto op_end = std::chrono::high_resolution_clock::now();

        double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
        collector.record(us);
    }

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute("Single-thread GET", seconds);
}

/// Benchmark: Multi-threaded concurrent SET (write contention)
BenchResult bench_concurrent_set(size_t num_threads, size_t ops_per_thread) {
    core::KVStore store;
    LatencyCollector collector;

    auto start = std::chrono::high_resolution_clock::now();

    std::vector<std::thread> threads;
    for (size_t t = 0; t < num_threads; ++t) {
        threads.emplace_back([&store, &collector, t, ops_per_thread]() {
            for (size_t i = 0; i < ops_per_thread; ++i) {
                std::string key = "t" + std::to_string(t) + ":k" + std::to_string(i);

                auto op_start = std::chrono::high_resolution_clock::now();
                store.set(key, "value");
                auto op_end = std::chrono::high_resolution_clock::now();

                double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
                collector.record(us);
            }
        });
    }

    for (auto& t : threads) t.join();

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute(std::to_string(num_threads) + "-thread concurrent SET", seconds);
}

/// Benchmark: Multi-threaded mixed read/write (80% read, 20% write)
BenchResult bench_mixed_workload(size_t num_threads, size_t ops_per_thread) {
    core::KVStore store;
    LatencyCollector collector;

    // Pre-populate with some data
    for (size_t i = 0; i < 10000; ++i) {
        store.set("pre:" + std::to_string(i), "value:" + std::to_string(i));
    }

    auto start = std::chrono::high_resolution_clock::now();

    std::vector<std::thread> threads;
    for (size_t t = 0; t < num_threads; ++t) {
        threads.emplace_back([&store, &collector, t, ops_per_thread]() {
            std::mt19937 rng(static_cast<unsigned>(t * 12345));
            std::uniform_int_distribution<int> op_dist(0, 99);
            std::uniform_int_distribution<int> key_dist(0, 9999);

            for (size_t i = 0; i < ops_per_thread; ++i) {
                std::string key = "pre:" + std::to_string(key_dist(rng));
                int op = op_dist(rng);

                auto op_start = std::chrono::high_resolution_clock::now();

                if (op < 80) {
                    // 80% reads
                    store.get(key);
                } else {
                    // 20% writes
                    store.set(key, "new_value:" + std::to_string(i));
                }

                auto op_end = std::chrono::high_resolution_clock::now();
                double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
                collector.record(us);
            }
        });
    }

    for (auto& t : threads) t.join();

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute(std::to_string(num_threads) + "-thread mixed (80R/20W)", seconds);
}

/// Benchmark: Thread pool throughput
BenchResult bench_thread_pool(size_t num_workers, size_t total_tasks) {
    threading::ThreadPool pool(num_workers);
    std::atomic<size_t> completed{0};
    LatencyCollector collector;

    auto start = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < total_tasks; ++i) {
        pool.submit([&collector, &completed]() {
            auto op_start = std::chrono::high_resolution_clock::now();

            // Simulate light work
            volatile int x = 0;
            for (int j = 0; j < 100; ++j) x += j;

            auto op_end = std::chrono::high_resolution_clock::now();
            double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
            collector.record(us);
            completed.fetch_add(1, std::memory_order_relaxed);
        });
    }

    pool.shutdown();

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute(std::to_string(num_workers) + "-worker thread pool (" +
                             std::to_string(total_tasks) + " tasks)", seconds);
}

/// Benchmark: LRU eviction under pressure
BenchResult bench_lru_eviction(size_t max_keys, size_t total_ops) {
    core::KVStoreConfig config;
    config.num_shards = 1;
    config.max_keys_per_shard = max_keys;
    core::KVStore store(config);

    LatencyCollector collector;
    auto start = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < total_ops; ++i) {
        auto op_start = std::chrono::high_resolution_clock::now();
        store.set("key:" + std::to_string(i), "value:" + std::to_string(i));
        auto op_end = std::chrono::high_resolution_clock::now();

        double us = std::chrono::duration<double, std::micro>(op_end - op_start).count();
        collector.record(us);
    }

    auto end = std::chrono::high_resolution_clock::now();
    double seconds = std::chrono::duration<double>(end - start).count();

    return collector.compute("LRU eviction (cap=" + std::to_string(max_keys) + ")", seconds);
}

// ============================================================================
// Main
// ============================================================================

int main() {
    std::cout << std::endl;
    std::cout << "╔══════════════════════════════════════════════╗" << std::endl;
    std::cout << "║       KVDB Performance Benchmarks            ║" << std::endl;
    std::cout << "╠══════════════════════════════════════════════╣" << std::endl;
    std::cout << "║  Hardware threads: " << std::thread::hardware_concurrency()
              << std::string(26 - std::to_string(std::thread::hardware_concurrency()).size(), ' ')
              << "║" << std::endl;
    std::cout << "╚══════════════════════════════════════════════╝" << std::endl;
    std::cout << std::endl;

    const size_t SINGLE_OPS = 100000;
    const size_t THREADS = std::min(8u, std::thread::hardware_concurrency());
    const size_t OPS_PER_THREAD = 50000;

    std::vector<BenchResult> results;

    std::cout << "Running single-threaded SET benchmark..." << std::endl;
    results.push_back(bench_single_thread_set(SINGLE_OPS));
    print_result(results.back());
    std::cout << std::endl;

    std::cout << "Running single-threaded GET benchmark..." << std::endl;
    results.push_back(bench_single_thread_get(SINGLE_OPS));
    print_result(results.back());
    std::cout << std::endl;

    std::cout << "Running concurrent SET benchmark..." << std::endl;
    results.push_back(bench_concurrent_set(THREADS, OPS_PER_THREAD));
    print_result(results.back());
    std::cout << std::endl;

    std::cout << "Running mixed workload benchmark..." << std::endl;
    results.push_back(bench_mixed_workload(THREADS, OPS_PER_THREAD));
    print_result(results.back());
    std::cout << std::endl;

    std::cout << "Running thread pool benchmark..." << std::endl;
    results.push_back(bench_thread_pool(THREADS, 200000));
    print_result(results.back());
    std::cout << std::endl;

    std::cout << "Running LRU eviction benchmark..." << std::endl;
    results.push_back(bench_lru_eviction(10000, SINGLE_OPS));
    print_result(results.back());
    std::cout << std::endl;

    // Summary table
    std::cout << "╔══════════════════════════════════════════════════════════════════╗" << std::endl;
    std::cout << "║                        Summary                                  ║" << std::endl;
    std::cout << "╠═════════════════════════════════╦════════════╦════════╦══════════╣" << std::endl;
    std::cout << "║ Benchmark                       ║   ops/sec  ║ P50 μs ║  P99 μs  ║" << std::endl;
    std::cout << "╠═════════════════════════════════╬════════════╬════════╬══════════╣" << std::endl;

    for (const auto& r : results) {
        std::cout << "║ " << std::left << std::setw(32) << r.name.substr(0, 31)
                  << "║" << std::right << std::setw(11) << std::fixed << std::setprecision(0)
                  << r.ops_per_sec
                  << " ║" << std::setw(7) << std::setprecision(1) << r.p50_us
                  << " ║" << std::setw(9) << std::setprecision(1) << r.p99_us
                  << " ║" << std::endl;
    }

    std::cout << "╚═════════════════════════════════╩════════════╩════════╩══════════╝" << std::endl;
    std::cout << std::endl;

    return 0;
}
