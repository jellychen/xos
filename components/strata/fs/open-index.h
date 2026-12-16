/**
 * @file open-index.h
 * @brief Path index for live descriptors and their shared validation lifetime.
 */

#ifndef STRATA_FS_OPEN_INDEX_H
#define STRATA_FS_OPEN_INDEX_H

#include "page-location.h"

#include <string>
#include <vector>

namespace XOS::Strata::Detail {

class Engine;
struct Handle;

/**
 * @brief Group aliases under the engine lock without owning another copy of each name.
 */
class OpenIndex {
public:

    /**
     * @brief Resolve the generation of verified descriptors for this epoch.
     * @param epoch Actual transaction epoch.
     * @return Original generation across consecutive eligible writebacks only.
     */
    [[nodiscard]] std::uint64_t Generation(std::uint64_t epoch) const noexcept {
        return epoch == last_ ? generation_ : epoch;
    }

    /**
     * @brief Find a validated small file already held by another descriptor.
     * @param engine Locked owner.
     * @param path Canonical name.
     * @param head Receives only fields needed for a non-mutating open.
     * @param location Receives the validated hint on success.
     * @return True when both the full name and generation match.
     */
    [[nodiscard]] bool
    Lookup(Engine& engine, const std::string& path, Version& head, PageLocation& location) const;

    /**
     * @brief Register a newly inserted description, growing buckets on demand.
     * @param engine Locked owner.
     * @param fd Newly allocated descriptor.
     */
    void Add(Engine& engine, int fd);

    /**
     * @brief Unlink a description before its number can be reused.
     * @param engine Locked owner.
     * @param handle Description about to be erased.
     */
    void Remove(Engine& engine, Handle& handle);

    /**
     * @brief Rebuild chains after replacing the descriptor table or retargeting names.
     * @param engine Locked owner.
     */
    void Rebuild(Engine& engine);

    /**
     * @brief Replace or invalidate all hints for a file while the transaction epoch is odd.
     * @param engine Locked owner.
     * @param path Canonical name of the pending revision.
     * @param location Proposed hint stamped with the previous stable generation.
     */
    void Stage(Engine& engine, const std::string& path, const PageLocation& location);

    /**
     * @brief Make staged hints readable after one isolated data transaction succeeds.
     * @param engine Locked owner.
     * @param before Stable epoch immediately before opening the transaction.
     */
    void Commit(Engine& engine, std::uint64_t before);

private:

    /**
     * @brief Descriptor numbers, never borrowed pointers. Zero terminates a chain.
     */
    std::vector<int> buckets_;

    /**
     * @brief Only a proven consecutive writeback can extend a descriptor generation.
     */
    std::uint64_t generation_ = 1, last_ = 1;

    /**
     * @brief Resolve the chain for an exact path hash.
     * @param path Canonical name.
     * @return Bucket number for the current linear hash split point.
     */
    [[nodiscard]] std::size_t Bucket(const std::string& path) const noexcept;

    /**
     * @brief Install a description in a nonempty bucket directory.
     * @param engine Locked owner.
     * @param fd Descriptor number.
     * @param handle Existing description.
     */
    void Link(Engine& engine, int fd, Handle& handle);
};

}

#endif
