/**
 * @file pipeline-lru.h
 * @brief Frame-boundary eviction for native forward shader and pipeline caches.
 */

#ifndef NXR_ADAPTER_PIPELINE_LRU_H
#define NXR_ADAPTER_PIPELINE_LRU_H

#include <cstddef>
#include <functional>
#include <list>
#include <unordered_map>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Owns keyed pipeline entries in most-recently used order on the submission thread.
 * @details Call Use() when preparing a variant and Trim() at a point where recorded commands
 * no longer need its cache entry. The eviction callback transfers or releases native ownership.
 * Use nonthrowing hashing and equality so eviction can release native objects safely.
 */
template <typename Key, typename Value, typename Hash = std::hash<Key>>
class PipelineLru {
public:

    /**
     * @brief Start with no resident pipeline variants.
     */
    PipelineLru() = default;

    /**
     * @brief Prevent copies because the index borrows iterators into this object's list.
     */
    PipelineLru(const PipelineLru&) = delete;

    /**
     * @brief Prevent replacing the owned list and its iterator index by copy.
     */
    PipelineLru& operator=(const PipelineLru&) = delete;

    /**
     * @brief Mark a key as used and create an empty value when the key was absent.
     * @param key Backend shader and fixed-state key.
     * @return Value slot borrowed until eviction or erasure.
     */
    [[nodiscard]] Value& Use(Key key) {
        // Adjacent draws usually share the same pipeline. Avoid the hash lookup in that case.
        if (!entries_.empty() && entries_.front().first == key) {
            return entries_.front().second;
        }
        if (const auto match = index_.find(key); match != index_.end()) {
            entries_.splice(entries_.begin(), entries_, match->second);
            return match->second->second;
        }

        // Publish the new index only when both containers own their corresponding records.
        entries_.emplace_front(key, Value{});
        try {
            index_.emplace(key, entries_.begin());
        } catch (...) {
            entries_.pop_front();
            throw;
        }
        return entries_.front().second;
    }

    /**
     * @brief Find an already prepared variant without affecting its eviction priority.
     * @param key Backend shader and fixed-state key.
     * @return Borrowed value, or null when this key has no resident entry.
     */
    [[nodiscard]] const Value* Find(Key key) const noexcept {
        if (!entries_.empty() && entries_.front().first == key) {
            return &entries_.front().second;
        }
        const auto match = index_.find(key);
        return match == index_.end() ? nullptr : &match->second->second;
    }

    /**
     * @brief Forget an empty slot after a failed native build.
     * @param key Key whose build failed and owns no native resource.
     */
    void Erase(Key key) noexcept {
        if (const auto match = index_.find(key); match != index_.end()) {
            entries_.erase(match->second);
            index_.erase(match);
        }
    }

    /**
     * @brief Report the current number of indexed entries.
     * @return Number of native value slots available for reuse.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return entries_.size();
    }

    /**
     * @brief Release or transfer the oldest entries until the requested limit is reached.
     * @param limit Maximum number of entries to keep.
     * @param release No-throw handler receiving each native value before its slot is erased.
     */
    template <typename Release>
    void Trim(std::size_t limit, Release&& release) noexcept {
        // Recording can temporarily exceed the cache budget. Leave those entries intact until
        // the caller reaches the frame boundary and can preserve native resource lifetimes.
        while (entries_.size() > limit) {
            auto& [key, value] = entries_.back();
            release(value);
            index_.erase(key);
            entries_.pop_back();
        }
    }

private:

    /**
     * @brief Stable slots ordered from the most recently used variant to the oldest.
     */
    std::list<std::pair<Key, Value>> entries_;

    /**
     * @brief Locates resident list slots without scanning the recency order.
     */
    std::unordered_map<Key, typename decltype(entries_)::iterator, Hash> index_;
};

}  // namespace XOS::Nerion::Detail
#endif
