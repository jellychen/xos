/**
 * @file pipeline-cache.h
 * @brief Bound the lifetime of compiled trace pipelines shared by concurrent render jobs.
 */

#ifndef NXR_NERION_RENDER_TRACER_PIPELINE_CACHE_H
#define NXR_NERION_RENDER_TRACER_PIPELINE_CACHE_H

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <exception>
#include <future>
#include <list>
#include <mutex>
#include <optional>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Share one build per device variant, retaining the most recently requested pipelines.
 * @tparam Key Immutable device identity and compile-time feature selection.
 * @tparam Value Copyable handle retaining the native pipeline for the lifetime of the caller.
 * @tparam Capacity Maximum number of completed entries. Pending builds are always pinned.
 * @details The lock protects the short recency list. Neither a compiler nor a waiter holds it.
 */
template <class Key, class Value, std::size_t Capacity>
class PipelineCache final {
public:

    /**
     * @brief Obtain a strong handle, building the requested variant once if it is absent.
     * @tparam Build Callable returning an owning native handle.
     * @param key Complete identity used when compiling the variant.
     * @param build Synchronous factory, which must not recursively acquire the same key.
     * @return Shared handle independent of cache eviction.
     * @throws std::exception Propagates allocation and compiler failures to all waiters.
     */
    template <class Build>
    [[nodiscard]] Value Acquire(const Key& key, Build&& build) {
        std::optional<std::promise<Value>> producer;
        std::shared_future<Value>          future;
        {
            const std::scoped_lock lock{mutex_};
            const auto hit = std::find_if(entries_.begin(), entries_.end(), [&](const auto& entry) {
                return entry.first == key;
            });
            if (hit != entries_.end()) {
                future = hit->second;
                entries_.splice(entries_.begin(), entries_, hit);
            } else {
                future = producer.emplace().get_future().share();
                entries_.emplace_front(key, future);
            }
        }
        if (!producer) {
            return future.get();
        }

        /*
         * Publish completion while the record is still pinned. Move old entries to
         * a local list so driver destruction and compilation both run outside the lock.
         */
        decltype(entries_) retired;
        try {
            auto                   value = std::forward<Build>(build)();
            const std::scoped_lock lock{mutex_};
            producer->set_value(std::move(value));
            if (entries_.size() > Capacity) {
                std::size_t ready = 0;
                for (auto i = entries_.begin(); i != entries_.end();) {
                    const auto current = i++;
                    if (current->second.wait_for(std::chrono::seconds{0}) ==
                            std::future_status::ready &&
                        ++ready > Capacity) {
                        retired.splice(retired.end(), entries_, current);
                    }
                }
            }
        } catch (...) {
            /*
             * An exception leaves no poisoned entry. Existing waiters receive
             * the same exception and a subsequent request can retry independently.
             */
            const std::scoped_lock lock{mutex_};
            entries_.remove_if([&](const auto& entry) { return entry.first == key; });
            producer->set_exception(std::current_exception());
            throw;
        }
        return future.get();
    }

private:

    /**
     * @brief Serialize lookup, publication and recency changes only.
     */
    std::mutex mutex_;

    /**
     * @brief Small bounded list with the most recently requested variant first.
     */
    std::list<std::pair<Key, std::shared_future<Value>>> entries_;
};

}

#endif
