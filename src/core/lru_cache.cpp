#include "core/lru_cache.h"

namespace kvdb {
namespace core {

LRUCache::LRUCache(size_t max_capacity)
    : max_capacity_(max_capacity) {}

void LRUCache::touch(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = lookup_.find(key);
    if (it != lookup_.end()) {
        // Key exists — move to front (MRU position)
        order_.erase(it->second);
        order_.push_front(key);
        it->second = order_.begin();
    } else {
        // Key doesn't exist — insert at front
        order_.push_front(key);
        lookup_[key] = order_.begin();
    }
}

void LRUCache::remove(const std::string& key) {
    std::lock_guard<std::mutex> lock(mutex_);

    auto it = lookup_.find(key);
    if (it != lookup_.end()) {
        order_.erase(it->second);
        lookup_.erase(it);
    }
}

std::optional<std::string> LRUCache::evict_if_needed() {
    std::lock_guard<std::mutex> lock(mutex_);

    if (max_capacity_ == 0 || lookup_.size() <= max_capacity_) {
        return std::nullopt; // No eviction needed
    }

    // Evict the LRU entry (back of list)
    const std::string& lru_key = order_.back();
    std::string evicted = lru_key;
    lookup_.erase(lru_key);
    order_.pop_back();

    return evicted;
}

size_t LRUCache::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lookup_.size();
}

bool LRUCache::is_full() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return max_capacity_ > 0 && lookup_.size() >= max_capacity_;
}

void LRUCache::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    order_.clear();
    lookup_.clear();
}

}  // namespace core
}  // namespace kvdb
