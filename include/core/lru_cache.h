#pragma once

#include <cstddef>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace kvdb {
namespace core {

// ============================================================================
// Thread-Safe LRU Cache
// ============================================================================

/// A thread-safe Least Recently Used (LRU) eviction tracker.
/// Uses a doubly-linked list + hash map for O(1) access, promotion, and eviction.
///
/// This class does NOT store values — it only tracks key access order.
/// The actual data lives in the KVStore. When eviction is needed,
/// this class returns the key to evict.
class LRUCache {
public:
    /// Construct an LRU cache with the given maximum capacity.
    /// A capacity of 0 means unlimited (no eviction).
    explicit LRUCache(size_t max_capacity = 0);

    /// Record that a key was accessed (promotes to MRU position).
    /// If the key doesn't exist, it is inserted.
    void touch(const std::string& key);

    /// Remove a key from the LRU tracker.
    void remove(const std::string& key);

    /// Check if eviction is needed and return the LRU key.
    /// Returns std::nullopt if no eviction is needed.
    std::optional<std::string> evict_if_needed();

    /// Get the current number of tracked keys.
    size_t size() const;

    /// Get the maximum capacity.
    size_t capacity() const { return max_capacity_; }

    /// Check if the cache is at capacity.
    bool is_full() const;

    /// Clear all entries.
    void clear();

private:
    size_t max_capacity_;

    // Doubly-linked list: front = MRU, back = LRU
    std::list<std::string> order_;

    // Map from key to its position in the list
    std::unordered_map<std::string, std::list<std::string>::iterator> lookup_;

    // Mutex for thread safety
    mutable std::mutex mutex_;
};

}  // namespace core
}  // namespace kvdb
