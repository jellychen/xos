/**
 * @file node-cache.h
 * @brief Bounded sharded LRU for committed metadata snapshots.
 */

#ifndef STRATA_FS_NODE_CACHE_H
#define STRATA_FS_NODE_CACHE_H

#include "version.h"

#include <array>
#include <functional>
#include <mutex>

namespace XOS::Strata::Detail {

/**
 * @brief One independent eight-way cache set. No per-insertion list nodes.
 */
struct NodeSet {
    /**
     * @brief Per-set lock and logical clock for recency.
     */
    std::mutex    mutex_;
    std::uint64_t clock_ = 0;

    /**
     * @brief Parallel arrays avoid touching version payloads during an unsuccessful probe.
     */
    std::array<std::string, 8>   paths_;
    std::array<Version, 8>       values_;
    std::array<std::uint64_t, 8> ages_{};
};

/**
 * @brief Thread-safe read-through cache. Invalidate on rollback before exposing an even epoch.
 */
class NodeCache {
public:

    /**
     * @brief Copy and promote a matching inode.
     * @param path Canonical path.
     * @param info Receives the metadata, including a possible tombstone.
     * @return True on a hit.
     */
    bool Get(const std::string& path, Version& info) {
        auto&           set = Select(path);
        std::lock_guard guard(set.mutex_);

        /*
         * Compare keys before touching the larger metadata array.
         */
        for (std::size_t i = 0; i < set.paths_.size(); ++i) {
            if (set.ages_[i] && set.paths_[i] == path) {
                set.ages_[i] = ++set.clock_;
                info         = set.values_[i];
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Replace a matching slot or the least recently used entry within its shard.
     * @param path Canonical path.
     * @param info New state. A protected file invalidates the previous mapping.
     */
    void Put(const std::string& path, const Version& info) {
        /*
         * Do not retain long paths in every shard. A longer name is always
         * read from the authoritative metadata index under the volume lock.
         */
        if (path.size() > 512) {
            return;
        }
        auto&           set = Select(path);
        std::lock_guard guard(set.mutex_);
        std::size_t     victim = 0;

        /*
         * Zero ages represent reusable slots and sort before every valid entry.
         */
        for (std::size_t i = 0; i < set.paths_.size(); ++i) {
            if (set.paths_[i] == path) {
                victim = i;
                break;
            }
            if (set.ages_[i] < set.ages_[victim]) {
                victim = i;
            }
        }
        if (!info.key_.empty()) {
            set.ages_[victim] = 0;
            return;
        }

        set.paths_[victim]  = path;
        set.values_[victim] = info;
        set.ages_[victim]   = ++set.clock_;
    }

    /**
     * @brief Invalidate in place without freeing the reusable path buffers.
     */
    void Clear() {
        for (auto& set : sets_) {
            std::lock_guard guard(set.mutex_);
            set.ages_.fill(0);
        }
    }

private:

    /**
     * @brief Partition access by the complete path hash.
     * @param path Absolute inode path.
     * @return Shard owned by this cache.
     */
    NodeSet& Select(const std::string& path) {
        return sets_[std::hash<std::string>{}(path) % sets_.size()];
    }

    /**
     * @brief Fixed 1024-entry budget per active volume.
     */
    std::array<NodeSet, 128> sets_;
};

}

#endif
