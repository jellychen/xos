/**
 * @file open-index.cc
 * @brief Preserve verified descriptors only across writes to unrelated files.
 */

#include "open-index.h"

#include "engine.h"

#include <bit>
#include <functional>

#ifndef STRATA_NO_CACHE
namespace XOS::Strata::Detail {

namespace {

/**
 * @brief Small descriptor sets already fit the ordinary head cache.
 */
constexpr std::size_t kMinimum = 256;

}

/**
 * @brief Resolve a bucket without constructing another string.
 * @param path Canonical name.
 * @return Bucket number in the current directory.
 */
std::size_t OpenIndex::Bucket(const std::string& path) const noexcept {
    const auto width = std::bit_floor(buckets_.size());
    const auto hash  = std::hash<std::string>{}(path);
    const auto slot  = hash & (width - 1);
    return slot < buckets_.size() - width ? hash & (2 * width - 1) : slot;
}

/**
 * @brief Copy verified descriptor metadata without joining its seek cursor or access flags.
 * @param engine Locked owner.
 * @param path Canonical path.
 * @param head Receives the partial head consumed by Open.
 * @param location Receives a verified descriptor hint.
 * @return True for an exact live match.
 */
bool OpenIndex::Lookup(
    Engine&            engine,
    const std::string& path,
    Version&           head,
    PageLocation&      location) const {
    if (buckets_.empty()) {
        return false;
    }
    const auto epoch = engine.PageEpoch();
    for (auto fd = buckets_[Bucket(path)]; fd;) {
        const auto& handle = *engine.handles_.Find(fd);
        if (handle.path_ == path) {
            if (!handle.location_.Lookup(head, epoch)) {
                return false;
            }
            location = handle.location_;
            return true;
        }
        fd = handle.next_;
    }
    return false;
}

/**
 * @brief Prepend one existing handle and maintain the reverse link for constant-time close.
 * @param engine Locked owner.
 * @param fd Descriptor number.
 * @param handle Newly indexed description.
 */
void OpenIndex::Link(Engine& engine, int fd, Handle& handle) {
    auto& first      = buckets_[Bucket(handle.path_)];
    handle.previous_ = 0;
    handle.next_     = first;
    if (first) {
        engine.handles_.Find(first)->previous_ = fd;
    }
    first = fd;
}

/**
 * @brief Grow only as the peak simultaneous open count increases.
 * @param engine Locked owner.
 * @param fd Newly allocated descriptor.
 */
void OpenIndex::Add(Engine& engine, int fd) {
    if (!engine.options_.cache_bytes_) {
        return;
    }
    const auto count = engine.handles_.Active().size();
    if (buckets_.empty()) {
        if (count >= kMinimum) {
            Rebuild(engine);
        }
        return;
    }

    /*
     * Split one bucket per additional descriptor. The two chains use
     * the extra hash bit and all other bucket numbers remain unchanged.
     */
    if (count > buckets_.size()) {
        const auto split = buckets_.size() - std::bit_floor(buckets_.size());
        int        item  = buckets_[split];
        buckets_[split]  = 0;
        buckets_.push_back(0);
        while (item) {
            auto&     handle = *engine.handles_.Find(item);
            const int next   = handle.next_;
            Link(engine, item, handle);
            item = next;
        }
    }
    Link(engine, fd, *engine.handles_.Find(fd));
}

/**
 * @brief Remove all references to the descriptor before reuse.
 * @param engine Locked owner.
 * @param handle Description about to be erased.
 */
void OpenIndex::Remove(Engine& engine, Handle& handle) {
    if (buckets_.empty()) {
        return;
    }
    if (handle.previous_) {
        engine.handles_.Find(handle.previous_)->next_ = handle.next_;
    } else {
        buckets_[Bucket(handle.path_)] = handle.next_;
    }
    if (handle.next_) {
        engine.handles_.Find(handle.next_)->previous_ = handle.previous_;
    }
    if (engine.handles_.Active().size() == 1) {
        engine.cached_ -= engine.frames_.Clear();
        std::vector<int>{}.swap(buckets_);
    }
}

/**
 * @brief Reconnect chains after bulk name changes, batch restoration or growth.
 * @param engine Locked owner.
 */
void OpenIndex::Rebuild(Engine& engine) {
    const auto count = engine.handles_.Active().size();
    if (count < kMinimum || !engine.options_.cache_bytes_) {
        engine.cached_ -= engine.frames_.Clear();
        std::vector<int>{}.swap(buckets_);
        return;
    }
    buckets_.assign(count, 0);
    for (const auto fd : engine.handles_.Active()) {
        Link(engine, fd, *engine.handles_.Find(fd));
    }
}

/**
 * @brief Update every open description without exposing speculative storage addresses.
 * @param engine Locked owner in a write transaction.
 * @param path Canonical name.
 * @param location Pending replacement or empty hint.
 */
void OpenIndex::Stage(Engine& engine, const std::string& path, const PageLocation& location) {
    if (buckets_.empty()) {
        return;
    }
    for (auto fd = buckets_[Bucket(path)]; fd;) {
        auto& handle = *engine.handles_.Find(fd);
        if (handle.path_ == path) {
            handle.location_ = location;
        }
        fd = handle.next_;
    }
}

/**
 * @brief Extend the generation only over an isolated data transaction.
 * @param engine Locked owner.
 * @param before Epoch before Begin.
 */
void OpenIndex::Commit(Engine& engine, std::uint64_t before) {
    const auto after = engine.epoch_.load(std::memory_order_relaxed);
    if (buckets_.empty() || (before & 1) || before + 2 != after) {
        return;
    }

    /*
     * Stage stamps the previous generation. An odd epoch hides it during
     * mutation. Abort, checkout, compaction and namespace changes advance
     * the real epoch without extending that generation, invalidating both
     * staged and old hints. This path only changes files and their parent
     * directories, and directory hints are never admitted.
     */
    generation_ = Generation(before);
    last_       = after;
}

}
#endif
