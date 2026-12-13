/**
 * @file event-graph.cc
 * @brief Bounds nested event queues even when only one queue API is selected.
 */

#include "process/kqueue.h"
#include "process/epoll-watch.h"
#include "process/knote.h"

namespace XOS::MiniOS::Detail {

namespace {

constexpr unsigned kDepth = 5;

/**
 * @brief Checks whether the target participates in synchronous queue propagation.
 */
bool IsEventQueue(const OpenDescription& file) noexcept {
    return file.kind_ == DescriptorKind::KQUEUE || file.kind_ == DescriptorKind::EPOLL;
}

/**
 * @brief Bounds synchronous notification chains, including alternating queue types.
 */
unsigned
Depth(OpenDescription& file, OpenDescription& forbidden, bool parents, unsigned depth) noexcept {
    if (&file == &forbidden || depth > kDepth) {
        return kDepth + 1;
    }
    unsigned longest = depth;
    auto     visit   = [&](OpenDescription& adjacent) {
        const auto length = Depth(adjacent, forbidden, parents, depth + 1);
        if (length > longest) {
            longest = length;
        }
    };
    if (parents) {
        for (auto* it = file.observers_; it && longest <= kDepth; it = it->observer_) {
            visit(*it->owner_);
        }
        for (auto* it = file.notes_; it && longest <= kDepth; it = it->observer_) {
            visit(*it->queue_);
        }
    } else if (file.kind_ == DescriptorKind::EPOLL) {
        auto& set = static_cast<PollSet&>(file);
        for (auto* it = set.nested_; it && longest <= kDepth; it = it->member_) {
            visit(*it->file_);
        }
        for (auto* it = set.peripherals_; it && longest <= kDepth; it = it->member_) {
            if (IsEventQueue(*it->file_)) {
                visit(*it->file_);
            }
        }
    } else {
        for (auto* it = static_cast<Kqueue&>(file).members_; it && longest <= kDepth;
             it       = it->member_) {
            if (it->file_ && IsEventQueue(*it->file_)) {
                visit(*it->file_);
            }
        }
    }
    return longest;
}

}  // namespace

/**
 * @brief Checks for loops and excessive depth across both queue types.
 */
bool CanNest(OpenDescription& parent, OpenDescription& child) noexcept {
    return !IsEventQueue(child) ||
           Depth(child, parent, false, 1) + Depth(parent, child, true, 1) <= kDepth;
}

}  // namespace XOS::MiniOS::Detail
