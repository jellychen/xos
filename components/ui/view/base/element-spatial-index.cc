/**
 * @file element-spatial-index.cc
 * @brief Builds and queries spatial bounds for large fixed-position element groups.
 */

#include "element-spatial-index.h"

#include "element-children.h"
#include "element-group.h"
#include "../../renderer/view-decoration.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <numeric>
#include <span>
#include <typeinfo>

namespace XOS::UI {

/**
 * @brief Translate Skia search results into sibling ordinals without changing earlier entries.
 * @param region Query rectangle in the parent element's coordinates.
 * @param matches Output receiving additional ordinals.
 */
void Detail::ChildSpatialIndex::Search(const SkRect& region, std::vector<int>& matches) const {
    const auto start = matches.size();
    bounds_->search(region, &matches);
    for (auto& match : std::span(matches).subspan(start)) {
        match = paint_ordinals_[match];
    }
}

/**
 * @brief Reuse or build a bounds index keyed to the current sibling order.
 * @param children Siblings in bottom-to-top paint order.
 * @return Borrowed current index, or null when this group cannot share one.
 */
const Detail::ChildSpatialIndex* Element::ReadChildSpatialIndex(
    std::span<const std::shared_ptr<Element>> children) {
    const auto* order =
        !indexed_children_ && children_
            ? (children_->layout_order_ ? children_->layout_order_.get() : &children_->order_)
            : stacked_children_.get();
    if (!order || order->data() != children.data() || order->size() != children.size() ||
        children.size() < spatial_index_min_children_ ||
        children.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        typeid(*this) != typeid(ElementGroup)) {
        return nullptr;
    }
    if (child_spatial_index_) {
        return child_spatial_index_.get();
    }

    const auto extent = SkRect::MakeWH(bounds_.width(), bounds_.height());
    if (!extent.isFinite()) {
        return nullptr;
    }
    auto index     = std::make_unique<Detail::ChildSpatialIndex>();
    index->bounds_ = SkRTreeFactory{}();
    if (!index->bounds_) {
        return nullptr;
    }
    std::vector<SkRect> bounds;
    bounds.reserve(children.size());
    index->paint_ordinals_.resize(children.size());
    std::iota(index->paint_ordinals_.begin(), index->paint_ordinals_.end(), 0);
    for (const auto& child : children) {
        const bool transformed = child->HasTransform();
        if (transformed) {
            index->transformed_ordinals_.push_back(static_cast<int>(bounds.size()));
        }
        auto region = child->GetTransformedBounds();
        if (child->decoration_ && child->decoration_->HasOuterPaint()) {
            if (transformed) {
                const auto local = SkRect::MakeWH(child->bounds_.width(), child->bounds_.height());
                const auto outer = child->GetOuterPaintBounds(local);
                region.join(child->GetParentTransform({}).mapRect(outer));
            } else {
                region.join(child->GetOuterPaintBounds(region));
            }
        }
        bounds.push_back(region.isFinite() ? region : extent);
    }

    /*
     * Skia packs neighbors in input order. Group nearby rectangles even when the tree is shuffled.
     */
    constexpr std::size_t kStripSize = 512;
    auto                  ordinals   = std::span(index->paint_ordinals_);
    std::ranges::sort(ordinals, {}, [&](int ordinal) { return bounds[ordinal].centerY(); });
    for (std::size_t start = 0; start < ordinals.size(); start += kStripSize) {
        auto strip = ordinals.subspan(start, std::min(kStripSize, ordinals.size() - start));
        std::ranges::sort(strip, {}, [&](int ordinal) { return bounds[ordinal].centerX(); });
    }
    std::vector<SkRect> packed;
    packed.reserve(bounds.size());
    for (const int ordinal : ordinals) {
        packed.push_back(bounds[ordinal]);
    }
    index->bounds_->insert(packed.data(), static_cast<int>(packed.size()));
    child_spatial_index_ = std::move(index);
    return child_spatial_index_.get();
}

/**
 * @brief Find candidates for exact geometric hits without walking every sibling.
 * @param children Siblings in paint order.
 * @param position Element-local point.
 * @param end Exclusive end of the siblings still to check.
 * @param candidates Empty output receiving hits in descending paint order on success.
 * @return True when the candidate list covers the remaining potential hits.
 */
bool Element::FindChildHitCandidates(
    std::span<const std::shared_ptr<Element>> children,
    SkPoint                                   position,
    std::size_t                               end,
    std::vector<int>&                         candidates) {
    if (typeid(*this) != typeid(ElementGroup)) {
        return false;
    }

    /*
     * Repeated geometry changes reset this counter before a pointer can trigger another build.
     */
    constexpr std::uint8_t kWarmupQueries = 8;
    if (!child_spatial_index_ && child_hit_queries_ < kWarmupQueries) {
        ++child_hit_queries_;
        return false;
    }
    const auto* index = ReadChildSpatialIndex(children);
    if (!index) {
        return false;
    }
    constexpr float kProbeSize = 1.0f / 64;
    constexpr float kInfinity  = std::numeric_limits<float>::infinity();
    const auto      probe      = SkRect::MakeLTRB(
        position.x(),
        position.y(),
        std::max(position.x() + kProbeSize, std::nextafter(position.x(), kInfinity)),
        std::max(position.y() + kProbeSize, std::nextafter(position.y(), kInfinity)));
    if (!probe.isFinite()) {
        return false;
    }

    /*
     * A rounded inverse computation can accept points just outside forward-mapped bounds.
     */
    const auto& transformed = index->transformed_ordinals_;
    const auto  cutoff      = static_cast<int>(end);
    const auto  extraEnd    = std::ranges::lower_bound(transformed, cutoff);
    const auto  extraCount  = static_cast<std::size_t>(extraEnd - transformed.begin());
    if (extraCount > end / 2) {
        return false;
    }
    index->Search(probe, candidates);
    if (candidates.size() + extraCount > end / 2) {
        /*
         * Highly overlapping scenes are cheaper to scan than to sort.
         */
        return false;
    }
    std::erase_if(candidates, [cutoff](int ordinal) { return ordinal >= cutoff; });
    candidates.insert(candidates.end(), transformed.begin(), extraEnd);
    std::ranges::sort(candidates, std::greater<>{});
    const auto duplicates = std::ranges::unique(candidates);
    candidates.erase(duplicates.begin(), duplicates.end());
    return true;
}

/**
 * @brief Forget cached bounds and wait for repeated queries before building again.
 */
void Element::InvalidateChildSpatialIndex() noexcept {
    child_spatial_index_.reset();
    child_hit_queries_  = 0;
    child_clip_queries_ = 0;
}

/**
 * @brief Invalidate the parent's index after this element's footprint changes.
 */
void Element::InvalidateParentSpatialIndex() noexcept {
    if (parent_) {
        parent_->InvalidateChildSpatialIndex();
    }
}

}
