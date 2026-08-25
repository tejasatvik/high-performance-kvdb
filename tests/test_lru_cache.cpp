#include "test_framework.h"
#include "core/lru_cache.h"

#include <string>
#include <thread>
#include <vector>

using namespace kvdb::core;

// ============================================================================
// LRU Cache Tests
// ============================================================================

TEST(lru_basic_insert_and_size) {
    LRUCache cache(5);
    ASSERT_EQ(cache.size(), 0u);

    cache.touch("a");
    cache.touch("b");
    cache.touch("c");

    ASSERT_EQ(cache.size(), 3u);
}

TEST(lru_touch_promotes) {
    LRUCache cache(3);

    cache.touch("a");
    cache.touch("b");
    cache.touch("c");

    // "a" is LRU, touch it to make it MRU
    cache.touch("a");

    // Add a new key — should evict "b" (the new LRU), not "a"
    cache.touch("d");
    auto evicted = cache.evict_if_needed();

    ASSERT_TRUE(evicted.has_value());
    ASSERT_EQ(evicted.value(), "b");
}

TEST(lru_eviction_order) {
    LRUCache cache(3);

    cache.touch("a");
    cache.touch("b");
    cache.touch("c");
    cache.touch("d"); // Exceeds capacity

    auto evicted = cache.evict_if_needed();
    ASSERT_TRUE(evicted.has_value());
    ASSERT_EQ(evicted.value(), "a"); // "a" should be evicted (LRU)
    ASSERT_EQ(cache.size(), 3u);
}

TEST(lru_remove) {
    LRUCache cache(5);

    cache.touch("a");
    cache.touch("b");
    cache.touch("c");

    cache.remove("b");
    ASSERT_EQ(cache.size(), 2u);

    // Removing non-existent key should be safe
    cache.remove("nonexistent");
    ASSERT_EQ(cache.size(), 2u);
}

TEST(lru_unlimited_capacity) {
    LRUCache cache(0); // Unlimited

    for (int i = 0; i < 1000; ++i) {
        cache.touch("key" + std::to_string(i));
    }

    ASSERT_EQ(cache.size(), 1000u);

    auto evicted = cache.evict_if_needed();
    ASSERT_FALSE(evicted.has_value()); // No eviction with unlimited capacity
}

TEST(lru_clear) {
    LRUCache cache(10);

    cache.touch("a");
    cache.touch("b");
    cache.touch("c");

    cache.clear();
    ASSERT_EQ(cache.size(), 0u);
}

TEST(lru_is_full) {
    LRUCache cache(2);

    ASSERT_FALSE(cache.is_full());
    cache.touch("a");
    ASSERT_FALSE(cache.is_full());
    cache.touch("b");
    ASSERT_TRUE(cache.is_full());
}

TEST(lru_concurrent_access) {
    LRUCache cache(10000);
    const int num_threads = 8;
    const int ops_per_thread = 1000;

    std::vector<std::thread> threads;
    for (int t = 0; t < num_threads; ++t) {
        threads.emplace_back([&cache, t, ops_per_thread]() {
            for (int i = 0; i < ops_per_thread; ++i) {
                std::string key = "t" + std::to_string(t) + "_k" + std::to_string(i);
                cache.touch(key);

                if (i % 3 == 0) {
                    cache.remove(key);
                }

                // Periodically trigger eviction like the KVStore does
                cache.evict_if_needed();
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // Drain remaining evictions
    while (cache.evict_if_needed().has_value()) {}

    // Verify no crashes, data structure integrity, and eviction cap
    ASSERT_TRUE(cache.size() <= 10000u);
}

TEST(lru_repeated_touch_same_key) {
    LRUCache cache(5);

    cache.touch("a");
    cache.touch("b");
    cache.touch("a"); // Re-touch
    cache.touch("a"); // Re-touch again

    ASSERT_EQ(cache.size(), 2u); // Only 2 unique keys
}
