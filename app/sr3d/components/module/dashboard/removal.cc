/**
 * @file removal.cc
 * @brief Detach complete roots without baking meshes or losing local transforms on undo.
 */
#include "renderer.h"
#include "components/nerion/scene/scene.h"

namespace XOS::Sr3d::Detail {
/** @brief Opaque to the history and UI. Released when the removal leaves the undo stack. */
struct DetachedRoots {
    std::vector<DashboardRenderer::Entry> entries_;
};

void DashboardRenderer::ChangeObjects(const ChangeRoots& change) {
    const auto& batch = change.batch_;
    if (!batch || batch->indices_.empty() || bool(batch->detached_) != change.restore_) {
        return;
    }
    const auto count = batch->indices_.size();
    const auto size  = entries_.size() + (change.restore_ ? count : 0);
    if (*batch->indices_.begin() < 0 || std::size_t(*batch->indices_.rbegin()) >= size) {
        return;
    }
    playback_.reset();
    auto next = batch->indices_.begin();
    if (change.restore_) {
        auto& removed = batch->detached_->entries_;
        if (removed.size() != count) {
            return;
        }
        std::vector<Entry> merged;
        merged.reserve(size);
        ReleaseSelection();
        auto survivor = entries_.begin(), revived = removed.begin();
        for (std::size_t i = 0; i < size; ++i) {
            if (next != batch->indices_.end() && i == std::size_t(*next)) {
                scene_->Add(revived->root_);
                merged.push_back(std::move(*revived++));
                ++next;
            } else {
                merged.push_back(std::move(*survivor++));
            }
        }
        entries_.swap(merged);
        batch->detached_.reset();
    } else {
        auto detached = std::make_shared<DetachedRoots>();
        detached->entries_.reserve(count);
        ReleaseSelection();
        std::size_t kept = 0;
        for (std::size_t i = 0; i < size; ++i) {
            if (next != batch->indices_.end() && i == std::size_t(*next)) {
                entries_[i].shading_.reset();
                scene_->Remove(*entries_[i].root_);
                detached->entries_.push_back(std::move(entries_[i]));
                ++next;
            } else {
                if (i != kept) {
                    entries_[kept] = std::move(entries_[i]);
                }
                ++kept;
            }
        }
        entries_.resize(kept);
        batch->detached_ = std::move(detached);
    }
    Invalidate();
}
}
