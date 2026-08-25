#pragma once

#include "core/lru_cache.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace kvdb {
namespace core {

// ============================================================================
// Data Types
// ============================================================================

using StringValue = std::string;
using ListValue = std::deque<std::string>;

/// The stored value — either a string or a list.
using StoredValue = std::variant<StringValue, ListValue>;

/// Metadata for a stored entry
struct Entry {
    StoredValue value;
    std::chrono::steady_clock::time_point created_at;
    std::chrono::steady_clock::time_point expire_at;
    bool has_expiry = false;
};

// ============================================================================
// KV Store Configuration
// ============================================================================

struct KVStoreConfig {
    size_t num_shards = 16;           // Number of shards for lock partitioning
    size_t max_keys_per_shard = 0;    // LRU eviction capacity per shard (0 = unlimited)
};

// ============================================================================
// KV Store Statistics
// ============================================================================

struct KVStoreStats {
    size_t total_keys = 0;
    size_t total_expires = 0;
    size_t evictions = 0;
    size_t hits = 0;
    size_t misses = 0;
};

// ============================================================================
// Sharded Key-Value Store
// ============================================================================

class KVStore {
public:
    explicit KVStore(const KVStoreConfig& config = KVStoreConfig{});
    ~KVStore() = default;

    // Non-copyable, non-movable
    KVStore(const KVStore&) = delete;
    KVStore& operator=(const KVStore&) = delete;

    // ---- String Operations ----

    /// SET key value [EX seconds]
    /// Returns true on success. Supports NX (only set if not exists) and XX (only set if exists).
    bool set(const std::string& key, const std::string& value,
             int64_t expire_seconds = -1, bool nx = false, bool xx = false);

    /// GET key — returns nullopt if key doesn't exist or is expired.
    std::optional<std::string> get(const std::string& key);

    /// APPEND key value — returns length of string after append.
    int64_t append(const std::string& key, const std::string& value);

    /// STRLEN key — returns length of string, 0 if key doesn't exist.
    int64_t strlen(const std::string& key);

    /// INCR/INCRBY key delta — returns new value.
    std::optional<int64_t> incr(const std::string& key, int64_t delta = 1);

    /// MGET key [key ...] — returns values for all keys (nullopt for missing).
    std::vector<std::optional<std::string>> mget(const std::vector<std::string>& keys);

    /// MSET key value [key value ...]
    void mset(const std::vector<std::pair<std::string, std::string>>& kvs);

    // ---- Key Operations ----

    /// DEL key [key ...] — returns number of keys deleted.
    int64_t del(const std::vector<std::string>& keys);

    /// EXISTS key — returns 1 if exists, 0 otherwise.
    bool exists(const std::string& key);

    /// EXPIRE key seconds — returns true if the timeout was set.
    bool expire(const std::string& key, int64_t seconds);

    /// TTL key — returns remaining TTL in seconds.
    /// -1 = no expiry, -2 = key doesn't exist.
    int64_t ttl(const std::string& key);

    /// KEYS pattern — returns all keys matching the glob pattern.
    std::vector<std::string> keys(const std::string& pattern);

    /// TYPE key — returns "string", "list", or "none".
    std::string type(const std::string& key);

    /// RENAME key newkey — returns true on success.
    bool rename(const std::string& key, const std::string& newkey);

    // ---- List Operations ----

    /// LPUSH key value — returns list length after push.
    int64_t lpush(const std::string& key, const std::string& value);

    /// RPUSH key value — returns list length after push.
    int64_t rpush(const std::string& key, const std::string& value);

    /// LPOP key — returns and removes the first element.
    std::optional<std::string> lpop(const std::string& key);

    /// RPOP key — returns and removes the last element.
    std::optional<std::string> rpop(const std::string& key);

    /// LRANGE key start stop — returns elements in range.
    std::vector<std::string> lrange(const std::string& key, int64_t start, int64_t stop);

    /// LLEN key — returns the length of the list.
    int64_t llen(const std::string& key);

    // ---- Server Operations ----

    /// DBSIZE — returns the total number of keys.
    int64_t dbsize();

    /// FLUSHDB — removes all keys.
    void flushdb();

    /// Get statistics.
    KVStoreStats get_stats() const;

    /// Run lazy expiry sweep on all shards.
    /// Removes a batch of expired keys.
    size_t expire_sweep(size_t max_per_shard = 20);

private:
    // ---- Shard structure ----
    struct Shard {
        std::unordered_map<std::string, Entry> data;
        mutable std::shared_mutex mutex;
        LRUCache lru;

        // Per-shard stats
        std::atomic<size_t> evictions{0};
        std::atomic<size_t> hits{0};
        std::atomic<size_t> misses{0};

        explicit Shard(size_t lru_capacity) : lru(lru_capacity) {}
    };

    /// Get the shard index for a key.
    size_t shard_index(const std::string& key) const;

    /// Get a reference to the shard for a key.
    Shard& get_shard(const std::string& key);
    const Shard& get_shard(const std::string& key) const;

    /// Check if an entry is expired. Does NOT remove it.
    static bool is_expired(const Entry& entry);

    /// Remove expired entry if expired. Returns true if the entry was removed.
    /// Must be called with exclusive lock held.
    bool lazy_expire(Shard& shard, const std::string& key);

    /// Perform LRU eviction if needed on a shard.
    /// Must be called with exclusive lock held.
    void evict_if_needed(Shard& shard);

    /// Glob pattern matching.
    static bool glob_match(const std::string& pattern, const std::string& str);

    // ---- Members ----
    std::vector<std::unique_ptr<Shard>> shards_;
    size_t num_shards_;
    std::hash<std::string> hasher_;
};

}  // namespace core
}  // namespace kvdb
