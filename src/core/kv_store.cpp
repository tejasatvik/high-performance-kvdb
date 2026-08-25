#include "core/kv_store.h"

#include <algorithm>
#include <cstring>

namespace kvdb {
namespace core {

// ============================================================================
// Constructor
// ============================================================================

KVStore::KVStore(const KVStoreConfig& config)
    : num_shards_(config.num_shards) {
    shards_.reserve(num_shards_);
    for (size_t i = 0; i < num_shards_; ++i) {
        shards_.push_back(std::make_unique<Shard>(config.max_keys_per_shard));
    }
}

// ============================================================================
// Shard Helpers
// ============================================================================

size_t KVStore::shard_index(const std::string& key) const {
    return hasher_(key) % num_shards_;
}

KVStore::Shard& KVStore::get_shard(const std::string& key) {
    return *shards_[shard_index(key)];
}

const KVStore::Shard& KVStore::get_shard(const std::string& key) const {
    return *shards_[shard_index(key)];
}

bool KVStore::is_expired(const Entry& entry) {
    if (!entry.has_expiry) return false;
    return std::chrono::steady_clock::now() >= entry.expire_at;
}

bool KVStore::lazy_expire(Shard& shard, const std::string& key) {
    auto it = shard.data.find(key);
    if (it != shard.data.end() && is_expired(it->second)) {
        shard.lru.remove(key);
        shard.data.erase(it);
        return true;
    }
    return false;
}

void KVStore::evict_if_needed(Shard& shard) {
    auto evicted = shard.lru.evict_if_needed();
    while (evicted.has_value()) {
        shard.data.erase(evicted.value());
        shard.evictions.fetch_add(1, std::memory_order_relaxed);
        evicted = shard.lru.evict_if_needed();
    }
}

// ============================================================================
// String Operations
// ============================================================================

bool KVStore::set(const std::string& key, const std::string& value,
                  int64_t expire_seconds, bool nx, bool xx) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    bool key_exists = (it != shard.data.end());

    if (nx && key_exists) return false;   // NX: only set if NOT exists
    if (xx && !key_exists) return false;  // XX: only set if EXISTS

    Entry entry;
    entry.value = value;
    entry.created_at = std::chrono::steady_clock::now();

    if (expire_seconds > 0) {
        entry.has_expiry = true;
        entry.expire_at = entry.created_at + std::chrono::seconds(expire_seconds);
    }

    shard.data[key] = std::move(entry);
    shard.lru.touch(key);
    evict_if_needed(shard);

    return true;
}

std::optional<std::string> KVStore::get(const std::string& key) {
    auto& shard = get_shard(key);

    // Try with shared (read) lock first
    {
        std::shared_lock lock(shard.mutex);
        auto it = shard.data.find(key);
        if (it == shard.data.end()) {
            shard.misses.fetch_add(1, std::memory_order_relaxed);
            return std::nullopt;
        }
        if (is_expired(it->second)) {
            // Need to upgrade to exclusive lock to remove
        } else if (std::holds_alternative<StringValue>(it->second.value)) {
            shard.hits.fetch_add(1, std::memory_order_relaxed);
            shard.lru.touch(key);
            return std::get<StringValue>(it->second.value);
        } else {
            // Wrong type
            shard.misses.fetch_add(1, std::memory_order_relaxed);
            return std::nullopt;
        }
    }

    // Upgrade to exclusive lock for lazy expiry
    {
        std::unique_lock lock(shard.mutex);
        lazy_expire(shard, key);
        shard.misses.fetch_add(1, std::memory_order_relaxed);
        return std::nullopt;
    }
}

int64_t KVStore::append(const std::string& key, const std::string& value) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) {
        // Create new string entry
        Entry entry;
        entry.value = value;
        entry.created_at = std::chrono::steady_clock::now();
        shard.data[key] = std::move(entry);
        shard.lru.touch(key);
        evict_if_needed(shard);
        return static_cast<int64_t>(value.size());
    }

    if (!std::holds_alternative<StringValue>(it->second.value)) {
        return -1; // Wrong type
    }

    auto& str = std::get<StringValue>(it->second.value);
    str += value;
    shard.lru.touch(key);
    return static_cast<int64_t>(str.size());
}

int64_t KVStore::strlen(const std::string& key) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end() || is_expired(it->second)) {
        return 0;
    }
    if (!std::holds_alternative<StringValue>(it->second.value)) {
        return -1;
    }
    return static_cast<int64_t>(std::get<StringValue>(it->second.value).size());
}

std::optional<int64_t> KVStore::incr(const std::string& key, int64_t delta) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    int64_t current = 0;

    if (it != shard.data.end()) {
        if (!std::holds_alternative<StringValue>(it->second.value)) {
            return std::nullopt; // Wrong type
        }
        const auto& str = std::get<StringValue>(it->second.value);
        try {
            current = std::stoll(str);
        } catch (...) {
            return std::nullopt; // Not an integer
        }
    }

    int64_t new_val = current + delta;
    std::string new_str = std::to_string(new_val);

    if (it != shard.data.end()) {
        it->second.value = std::move(new_str);
    } else {
        Entry entry;
        entry.value = std::move(new_str);
        entry.created_at = std::chrono::steady_clock::now();
        shard.data[key] = std::move(entry);
        shard.lru.touch(key);
        evict_if_needed(shard);
    }

    return new_val;
}

std::vector<std::optional<std::string>> KVStore::mget(const std::vector<std::string>& keys) {
    std::vector<std::optional<std::string>> results;
    results.reserve(keys.size());
    for (const auto& key : keys) {
        results.push_back(get(key));
    }
    return results;
}

void KVStore::mset(const std::vector<std::pair<std::string, std::string>>& kvs) {
    for (const auto& [key, value] : kvs) {
        set(key, value);
    }
}

// ============================================================================
// Key Operations
// ============================================================================

int64_t KVStore::del(const std::vector<std::string>& keys) {
    int64_t count = 0;
    for (const auto& key : keys) {
        auto& shard = get_shard(key);
        std::unique_lock lock(shard.mutex);

        auto it = shard.data.find(key);
        if (it != shard.data.end()) {
            shard.lru.remove(key);
            shard.data.erase(it);
            ++count;
        }
    }
    return count;
}

bool KVStore::exists(const std::string& key) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) return false;
    return !is_expired(it->second);
}

bool KVStore::expire(const std::string& key, int64_t seconds) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) return false;

    it->second.has_expiry = true;
    it->second.expire_at = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    return true;
}

int64_t KVStore::ttl(const std::string& key) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end() || is_expired(it->second)) {
        return -2; // Key doesn't exist
    }

    if (!it->second.has_expiry) {
        return -1; // No expiry
    }

    auto remaining = std::chrono::duration_cast<std::chrono::seconds>(
        it->second.expire_at - std::chrono::steady_clock::now());
    return std::max(int64_t(0), remaining.count());
}

std::vector<std::string> KVStore::keys(const std::string& pattern) {
    std::vector<std::string> result;

    for (auto& shard_ptr : shards_) {
        std::shared_lock lock(shard_ptr->mutex);
        for (const auto& [key, entry] : shard_ptr->data) {
            if (!is_expired(entry) && glob_match(pattern, key)) {
                result.push_back(key);
            }
        }
    }

    return result;
}

std::string KVStore::type(const std::string& key) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end() || is_expired(it->second)) {
        return "none";
    }

    if (std::holds_alternative<StringValue>(it->second.value)) {
        return "string";
    } else if (std::holds_alternative<ListValue>(it->second.value)) {
        return "list";
    }

    return "none";
}

bool KVStore::rename(const std::string& key, const std::string& newkey) {
    if (key == newkey) return true;

    // We need exclusive locks on both shards (in a consistent order to avoid deadlock)
    size_t idx1 = shard_index(key);
    size_t idx2 = shard_index(newkey);

    if (idx1 == idx2) {
        // Same shard — single lock
        auto& shard = *shards_[idx1];
        std::unique_lock lock(shard.mutex);

        lazy_expire(shard, key);
        auto it = shard.data.find(key);
        if (it == shard.data.end()) return false;

        Entry entry = std::move(it->second);
        shard.data.erase(it);
        shard.lru.remove(key);

        shard.data[newkey] = std::move(entry);
        shard.lru.touch(newkey);
        return true;
    }

    // Different shards — lock in consistent order to prevent deadlock
    size_t first = std::min(idx1, idx2);
    size_t second = std::max(idx1, idx2);

    std::unique_lock lock1(shards_[first]->mutex);
    std::unique_lock lock2(shards_[second]->mutex);

    auto& src_shard = *shards_[idx1];
    auto& dst_shard = *shards_[idx2];

    lazy_expire(src_shard, key);
    auto it = src_shard.data.find(key);
    if (it == src_shard.data.end()) return false;

    Entry entry = std::move(it->second);
    src_shard.data.erase(it);
    src_shard.lru.remove(key);

    dst_shard.data[newkey] = std::move(entry);
    dst_shard.lru.touch(newkey);
    evict_if_needed(dst_shard);

    return true;
}

// ============================================================================
// List Operations
// ============================================================================

int64_t KVStore::lpush(const std::string& key, const std::string& value) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) {
        Entry entry;
        entry.value = ListValue{value};
        entry.created_at = std::chrono::steady_clock::now();
        shard.data[key] = std::move(entry);
        shard.lru.touch(key);
        evict_if_needed(shard);
        return 1;
    }

    if (!std::holds_alternative<ListValue>(it->second.value)) {
        return -1; // Wrong type
    }

    auto& list = std::get<ListValue>(it->second.value);
    list.push_front(value);
    shard.lru.touch(key);
    return static_cast<int64_t>(list.size());
}

int64_t KVStore::rpush(const std::string& key, const std::string& value) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) {
        Entry entry;
        entry.value = ListValue{value};
        entry.created_at = std::chrono::steady_clock::now();
        shard.data[key] = std::move(entry);
        shard.lru.touch(key);
        evict_if_needed(shard);
        return 1;
    }

    if (!std::holds_alternative<ListValue>(it->second.value)) {
        return -1;
    }

    auto& list = std::get<ListValue>(it->second.value);
    list.push_back(value);
    shard.lru.touch(key);
    return static_cast<int64_t>(list.size());
}

std::optional<std::string> KVStore::lpop(const std::string& key) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) return std::nullopt;
    if (!std::holds_alternative<ListValue>(it->second.value)) return std::nullopt;

    auto& list = std::get<ListValue>(it->second.value);
    if (list.empty()) return std::nullopt;

    std::string val = std::move(list.front());
    list.pop_front();

    // Remove key if list is now empty
    if (list.empty()) {
        shard.lru.remove(key);
        shard.data.erase(it);
    } else {
        shard.lru.touch(key);
    }

    return val;
}

std::optional<std::string> KVStore::rpop(const std::string& key) {
    auto& shard = get_shard(key);
    std::unique_lock lock(shard.mutex);

    lazy_expire(shard, key);

    auto it = shard.data.find(key);
    if (it == shard.data.end()) return std::nullopt;
    if (!std::holds_alternative<ListValue>(it->second.value)) return std::nullopt;

    auto& list = std::get<ListValue>(it->second.value);
    if (list.empty()) return std::nullopt;

    std::string val = std::move(list.back());
    list.pop_back();

    if (list.empty()) {
        shard.lru.remove(key);
        shard.data.erase(it);
    } else {
        shard.lru.touch(key);
    }

    return val;
}

std::vector<std::string> KVStore::lrange(const std::string& key, int64_t start, int64_t stop) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end() || is_expired(it->second)) {
        return {};
    }
    if (!std::holds_alternative<ListValue>(it->second.value)) {
        return {};
    }

    const auto& list = std::get<ListValue>(it->second.value);
    int64_t len = static_cast<int64_t>(list.size());

    // Handle negative indices
    if (start < 0) start = std::max(int64_t(0), len + start);
    if (stop < 0) stop = len + stop;
    if (start > stop || start >= len) return {};

    stop = std::min(stop, len - 1);

    std::vector<std::string> result;
    for (int64_t i = start; i <= stop; ++i) {
        result.push_back(list[static_cast<size_t>(i)]);
    }

    shard.lru.touch(key);
    return result;
}

int64_t KVStore::llen(const std::string& key) {
    auto& shard = get_shard(key);
    std::shared_lock lock(shard.mutex);

    auto it = shard.data.find(key);
    if (it == shard.data.end() || is_expired(it->second)) {
        return 0;
    }
    if (!std::holds_alternative<ListValue>(it->second.value)) {
        return -1;
    }
    return static_cast<int64_t>(std::get<ListValue>(it->second.value).size());
}

// ============================================================================
// Server Operations
// ============================================================================

int64_t KVStore::dbsize() {
    int64_t total = 0;
    for (auto& shard_ptr : shards_) {
        std::shared_lock lock(shard_ptr->mutex);
        for (const auto& [key, entry] : shard_ptr->data) {
            if (!is_expired(entry)) {
                ++total;
            }
        }
    }
    return total;
}

void KVStore::flushdb() {
    for (auto& shard_ptr : shards_) {
        std::unique_lock lock(shard_ptr->mutex);
        shard_ptr->data.clear();
        shard_ptr->lru.clear();
    }
}

KVStoreStats KVStore::get_stats() const {
    KVStoreStats stats;
    for (const auto& shard_ptr : shards_) {
        std::shared_lock lock(shard_ptr->mutex);
        stats.total_keys += shard_ptr->data.size();
        for (const auto& [key, entry] : shard_ptr->data) {
            if (entry.has_expiry) ++stats.total_expires;
        }
        stats.evictions += shard_ptr->evictions.load(std::memory_order_relaxed);
        stats.hits += shard_ptr->hits.load(std::memory_order_relaxed);
        stats.misses += shard_ptr->misses.load(std::memory_order_relaxed);
    }
    return stats;
}

size_t KVStore::expire_sweep(size_t max_per_shard) {
    size_t total_expired = 0;

    for (auto& shard_ptr : shards_) {
        std::unique_lock lock(shard_ptr->mutex);
        size_t expired = 0;

        auto it = shard_ptr->data.begin();
        while (it != shard_ptr->data.end() && expired < max_per_shard) {
            if (is_expired(it->second)) {
                shard_ptr->lru.remove(it->first);
                it = shard_ptr->data.erase(it);
                ++expired;
            } else {
                ++it;
            }
        }

        total_expired += expired;
    }

    return total_expired;
}

// ============================================================================
// Glob Pattern Matching
// ============================================================================

bool KVStore::glob_match(const std::string& pattern, const std::string& str) {
    size_t pi = 0, si = 0;
    size_t star_pi = std::string::npos, star_si = 0;

    while (si < str.size()) {
        if (pi < pattern.size() && (pattern[pi] == '?' || pattern[pi] == str[si])) {
            ++pi;
            ++si;
        } else if (pi < pattern.size() && pattern[pi] == '*') {
            star_pi = pi++;
            star_si = si;
        } else if (star_pi != std::string::npos) {
            pi = star_pi + 1;
            si = ++star_si;
        } else {
            return false;
        }
    }

    while (pi < pattern.size() && pattern[pi] == '*') ++pi;
    return pi == pattern.size();
}

}  // namespace core
}  // namespace kvdb
