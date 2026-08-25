#include "test_framework.h"
#include "core/kv_store.h"
#include "core/command_handler.h"
#include "protocol/resp_parser.h"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

using namespace kvdb::core;
using namespace kvdb::protocol;

// ============================================================================
// KV Store Tests
// ============================================================================

TEST(kv_set_get) {
    KVStore store;
    store.set("key1", "value1");
    auto val = store.get("key1");
    ASSERT_TRUE(val.has_value());
    ASSERT_EQ(val.value(), "value1");
}

TEST(kv_get_nonexistent) {
    KVStore store;
    auto val = store.get("nonexistent");
    ASSERT_FALSE(val.has_value());
}

TEST(kv_set_overwrite) {
    KVStore store;
    store.set("key1", "value1");
    store.set("key1", "value2");
    ASSERT_EQ(store.get("key1").value(), "value2");
}

TEST(kv_set_nx) {
    KVStore store;
    ASSERT_TRUE(store.set("key1", "value1", -1, true, false));
    ASSERT_FALSE(store.set("key1", "value2", -1, true, false)); // Should fail
    ASSERT_EQ(store.get("key1").value(), "value1");
}

TEST(kv_set_xx) {
    KVStore store;
    ASSERT_FALSE(store.set("key1", "value1", -1, false, true)); // Should fail
    store.set("key1", "value1");
    ASSERT_TRUE(store.set("key1", "value2", -1, false, true)); // Should succeed
    ASSERT_EQ(store.get("key1").value(), "value2");
}

TEST(kv_del) {
    KVStore store;
    store.set("key1", "value1");
    store.set("key2", "value2");
    ASSERT_EQ(store.del({"key1", "key2", "key3"}), 2);
    ASSERT_FALSE(store.get("key1").has_value());
}

TEST(kv_exists) {
    KVStore store;
    store.set("key1", "value1");
    ASSERT_TRUE(store.exists("key1"));
    ASSERT_FALSE(store.exists("nonexistent"));
}

TEST(kv_ttl_expire) {
    KVStore store;
    store.set("key1", "value1", 10);
    ASSERT_TRUE(store.ttl("key1") > 0);
    ASSERT_TRUE(store.ttl("key1") <= 10);
    ASSERT_EQ(store.ttl("nonexistent"), -2);

    store.set("key2", "value2");
    ASSERT_EQ(store.ttl("key2"), -1); // No expiry
}

TEST(kv_expire) {
    KVStore store;
    store.set("key1", "value1");
    ASSERT_TRUE(store.expire("key1", 100));
    ASSERT_TRUE(store.ttl("key1") > 0);
    ASSERT_FALSE(store.expire("nonexistent", 100));
}

TEST(kv_keys_pattern) {
    KVStore store;
    store.set("user:1", "Alice");
    store.set("user:2", "Bob");
    store.set("post:1", "Hello");

    auto all = store.keys("*");
    ASSERT_EQ(all.size(), 3u);

    auto users = store.keys("user:*");
    ASSERT_EQ(users.size(), 2u);
}

TEST(kv_type) {
    KVStore store;
    store.set("str_key", "value");
    ASSERT_EQ(store.type("str_key"), "string");

    store.lpush("list_key", "value");
    ASSERT_EQ(store.type("list_key"), "list");

    ASSERT_EQ(store.type("nonexistent"), "none");
}

TEST(kv_incr_decr) {
    KVStore store;
    auto r1 = store.incr("counter");
    ASSERT_TRUE(r1.has_value());
    ASSERT_EQ(r1.value(), 1);

    auto r2 = store.incr("counter");
    ASSERT_EQ(r2.value(), 2);

    auto r3 = store.incr("counter", -1);
    ASSERT_EQ(r3.value(), 1);

    // Non-integer value
    store.set("str_key", "not_a_number");
    auto r4 = store.incr("str_key");
    ASSERT_FALSE(r4.has_value());
}

TEST(kv_append) {
    KVStore store;
    ASSERT_EQ(store.append("key1", "hello"), 5);
    ASSERT_EQ(store.append("key1", " world"), 11);
    ASSERT_EQ(store.get("key1").value(), "hello world");
}

TEST(kv_strlen) {
    KVStore store;
    store.set("key1", "hello");
    ASSERT_EQ(store.strlen("key1"), 5);
    ASSERT_EQ(store.strlen("nonexistent"), 0);
}

TEST(kv_mget_mset) {
    KVStore store;
    store.mset({{"k1", "v1"}, {"k2", "v2"}, {"k3", "v3"}});

    auto results = store.mget({"k1", "k2", "k3", "k4"});
    ASSERT_EQ(results.size(), 4u);
    ASSERT_EQ(results[0].value(), "v1");
    ASSERT_EQ(results[1].value(), "v2");
    ASSERT_EQ(results[2].value(), "v3");
    ASSERT_FALSE(results[3].has_value());
}

TEST(kv_rename) {
    KVStore store;
    store.set("old_key", "value");
    ASSERT_TRUE(store.rename("old_key", "new_key"));
    ASSERT_FALSE(store.exists("old_key"));
    ASSERT_EQ(store.get("new_key").value(), "value");

    ASSERT_FALSE(store.rename("nonexistent", "foo"));
}

// ============================================================================
// List Tests
// ============================================================================

TEST(kv_lpush_rpush) {
    KVStore store;
    ASSERT_EQ(store.lpush("list", "c"), 1);
    ASSERT_EQ(store.lpush("list", "b"), 2);
    ASSERT_EQ(store.lpush("list", "a"), 3);
    ASSERT_EQ(store.rpush("list", "d"), 4);

    auto range = store.lrange("list", 0, -1);
    ASSERT_EQ(range.size(), 4u);
    ASSERT_EQ(range[0], "a");
    ASSERT_EQ(range[1], "b");
    ASSERT_EQ(range[2], "c");
    ASSERT_EQ(range[3], "d");
}

TEST(kv_lpop_rpop) {
    KVStore store;
    store.rpush("list", "a");
    store.rpush("list", "b");
    store.rpush("list", "c");

    ASSERT_EQ(store.lpop("list").value(), "a");
    ASSERT_EQ(store.rpop("list").value(), "c");
    ASSERT_EQ(store.llen("list"), 1);
}

TEST(kv_lrange) {
    KVStore store;
    for (int i = 0; i < 5; ++i) {
        store.rpush("list", std::to_string(i));
    }

    auto r1 = store.lrange("list", 0, 2);
    ASSERT_EQ(r1.size(), 3u);
    ASSERT_EQ(r1[0], "0");

    auto r2 = store.lrange("list", -2, -1);
    ASSERT_EQ(r2.size(), 2u);
    ASSERT_EQ(r2[0], "3");
    ASSERT_EQ(r2[1], "4");
}

TEST(kv_llen) {
    KVStore store;
    ASSERT_EQ(store.llen("list"), 0);
    store.rpush("list", "a");
    store.rpush("list", "b");
    ASSERT_EQ(store.llen("list"), 2);
}

// ============================================================================
// Server Operations Tests
// ============================================================================

TEST(kv_dbsize) {
    KVStore store;
    ASSERT_EQ(store.dbsize(), 0);
    store.set("a", "1");
    store.set("b", "2");
    ASSERT_EQ(store.dbsize(), 2);
}

TEST(kv_flushdb) {
    KVStore store;
    store.set("a", "1");
    store.set("b", "2");
    store.flushdb();
    ASSERT_EQ(store.dbsize(), 0);
}

// ============================================================================
// LRU Eviction Tests
// ============================================================================

TEST(kv_lru_eviction) {
    KVStoreConfig config;
    config.max_keys_per_shard = 10;
    config.num_shards = 1; // Single shard for predictable behavior
    KVStore store(config);

    // Insert 15 keys — should trigger eviction
    for (int i = 0; i < 15; ++i) {
        store.set("key" + std::to_string(i), "value" + std::to_string(i));
    }

    // Some early keys should have been evicted
    int existing = 0;
    for (int i = 0; i < 15; ++i) {
        if (store.exists("key" + std::to_string(i))) {
            ++existing;
        }
    }
    ASSERT_TRUE(existing <= 10);
}

// ============================================================================
// Concurrent Access Test
// ============================================================================

TEST(kv_concurrent_read_write) {
    KVStore store;
    const int num_threads = 8;
    const int ops_per_thread = 1000;

    std::vector<std::thread> threads;

    // Writers
    for (int t = 0; t < num_threads / 2; ++t) {
        threads.emplace_back([&store, t, ops_per_thread]() {
            for (int i = 0; i < ops_per_thread; ++i) {
                std::string key = "thread" + std::to_string(t) + "_key" + std::to_string(i);
                store.set(key, "value" + std::to_string(i));
            }
        });
    }

    // Readers
    for (int t = 0; t < num_threads / 2; ++t) {
        threads.emplace_back([&store, t, ops_per_thread]() {
            for (int i = 0; i < ops_per_thread; ++i) {
                std::string key = "thread" + std::to_string(t) + "_key" + std::to_string(i);
                store.get(key);
                store.exists(key);
            }
        });
    }

    for (auto& t : threads) {
        t.join();
    }

    // Verify no crashes and data integrity
    ASSERT_TRUE(store.dbsize() > 0);
}

// ============================================================================
// Command Handler Tests
// ============================================================================

TEST(cmd_handler_ping) {
    KVStore store;
    CommandHandler handler(store);

    auto cmd = RespValue::array({RespValue::bulk_string("PING")});
    std::string response = handler.execute(cmd);
    ASSERT_EQ(response, "+PONG\r\n");
}

TEST(cmd_handler_set_get) {
    KVStore store;
    CommandHandler handler(store);

    auto set_cmd = RespValue::array({
        RespValue::bulk_string("SET"),
        RespValue::bulk_string("mykey"),
        RespValue::bulk_string("myvalue")
    });
    ASSERT_EQ(handler.execute(set_cmd), "+OK\r\n");

    auto get_cmd = RespValue::array({
        RespValue::bulk_string("GET"),
        RespValue::bulk_string("mykey")
    });
    ASSERT_EQ(handler.execute(get_cmd), "$7\r\nmyvalue\r\n");
}

TEST(cmd_handler_unknown_command) {
    KVStore store;
    CommandHandler handler(store);

    auto cmd = RespValue::array({RespValue::bulk_string("XYZZY")});
    std::string response = handler.execute(cmd);
    ASSERT_TRUE(response.find("-ERR") == 0);
}

TEST(cmd_handler_wrong_args) {
    KVStore store;
    CommandHandler handler(store);

    auto cmd = RespValue::array({RespValue::bulk_string("SET")});
    std::string response = handler.execute(cmd);
    ASSERT_TRUE(response.find("-ERR") == 0);
}
