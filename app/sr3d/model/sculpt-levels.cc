/**
 * @file sculpt-levels.cc
 * @brief Evaluate private Catmull-Clark levels and reapply stored object-space detail.
 */
#include "sculpt-levels.h"
#include "sculpt-tiles.h"
#include "topology.h"
#include "surface/mesh.h"
#include "sculpter/geo/detail.h"

namespace XOS::Sr3d::Detail {
namespace {
/**
 * @brief Move detail with a new parent while rejecting folded and degenerate faces.
 * @param saved Previously edited child level.
 * @param reference Undeformed positions of the previous subdivision.
 * @param refined Current parent subdivided once.
 * @param stop Worker cancellation.
 * @return Complete replacement or null when index correspondence was lost.
 */
std::shared_ptr<const Cage> Rebase(
    const std::shared_ptr<const Cage>& saved,
    const SculptLevels::Points&        reference,
    const Cage&                        refined,
    std::stop_token                    stop) {
    if (saved->points_.size() != reference.size() || reference.size() != refined.points_.size() ||
        saved->offsets_ != refined.offsets_ || saved->corners_ != refined.corners_) {
        return {};
    }
    if (reference == refined.points_) {
        return saved;
    }
    if (saved->offsets_.empty() || saved->offsets_.back() != saved->corners_.size()) {
        return {};
    }
    for (size_t i = 0; i < saved->offsets_.size(); ++i) {
        if (saved->offsets_[i] != 4 * i) {
            return {};
        }
    }
    auto points = TS::Sculpter::RebaseDetail(
        saved->points_, reference, refined.points_, saved->corners_, stop);
    if (!points) {
        return {};
    }
    auto result       = std::make_shared<Cage>();
    result->points_   = std::move(*points);
    result->corners_  = saved->corners_;
    result->offsets_  = saved->offsets_;
    result->channels_ = saved->channels_;
    return result;
}
}

SculptResult CarrySculptLevels(const SculptResult& original, SculptResult result) {
    if (!original || !original->levels_ || !result || result->levels_ == original->levels_) {
        return result;
    }
    auto version     = std::make_shared<MeshVersion>(*result);
    version->levels_ = original->levels_;
    return version;
}

SculptResult DisplaySculptLevel(const Cage& cage, std::shared_ptr<const SculptLevels> levels) {
    if (!levels || levels->active_ < 0 || levels->active_ > levels->highest_ ||
        levels->highest_ > SculptLevels::kMaximum) {
        return {};
    }
    const auto& reference = levels->reference_[levels->active_];
    auto        mesh      = SculptSurface(cage);
    if (!mesh || !reference || reference->size() != mesh->VerticesSize() ||
        mesh->FacesSize() + 1 != cage.offsets_.size()) {
        return {};
    }
    using Point = TS::Surface::Point;
    auto base   = mesh->GetVertexProperty<Point>("v:sculpt:base");
    if (!base) {
        base = mesh->AddVertexProperty<Point>("v:sculpt:base");
    }
    for (auto v : mesh->Vertices()) {
        const auto& p = (*reference)[v.Index()];
        base.Set(v, Point(p.x, p.y, p.z));
    }
    const auto result = SculptDisplay(mesh);
    if (!result) {
        return {};
    }
    auto version     = std::make_shared<MeshVersion>(*result);
    version->levels_ = std::move(levels);
    return version;
}

SculptResult ChangeSculptLevel(
    const std::shared_ptr<const Cage>& cage,
    const SculptResult&                original,
    int                                target,
    std::stop_token                    stop) {
    if (!cage || stop.stop_requested() || target < -1 || target > SculptLevels::kMaximum ||
        (original && original->level_)) {
        return {};
    }
    auto levels = original && original->levels_ ? std::make_shared<SculptLevels>(*original->levels_)
                                                : std::make_shared<SculptLevels>();
    const int active = levels->active_;
    if (target == active) {
        return original;
    }
    if (target == -1) {
        if (!original || !levels->highest_ || active != levels->highest_) {
            return {};
        }
        auto baked = std::make_shared<MeshVersion>(*original);
        baked->levels_.reset();
        return baked;
    }
    levels->layers_[active] = original ? ResolveCage(*original) : cage;
    if (!levels->reference_[0]) {
        levels->reference_[0] =
            std::make_shared<const SculptLevels::Points>(levels->layers_[0]->points_);
    }
    for (int i = active + 1; i <= target; ++i) {
        const auto& parent = levels->layers_[i - 1];
        if (!parent || stop.stop_requested() || parent->corners_.size() > 1500000) {
            return {};
        }
        const auto fresh = EvaluateMesh(
            parent, {.action_ = MeshAction::APPLY, .level_ = 1, .smooth_ = true}, stop);
        if (!fresh || stop.stop_requested()) {
            return {};
        }
        auto& saved     = levels->layers_[i];
        auto& reference = levels->reference_[i];
        if (saved && !reference) {
            return {};
        }
        saved = saved ? Rebase(saved, *reference, *fresh->cage_, stop) : fresh->cage_;
        if (!saved) {
            return {};
        }
        reference = std::make_shared<const SculptLevels::Points>(fresh->cage_->points_);
    }
    levels->active_  = target;
    levels->highest_ = std::max(target, levels->highest_);
    auto current     = std::move(levels->layers_[target]);
    return !current || stop.stop_requested() ? nullptr : DisplaySculptLevel(*current, levels);
}
}
