/**
 * @file element-tiles.cc
 * @brief Connects a view's painting to optional raster tile caching.
 */

#include "element.h"

#include "element-host.h"
#include "element-spatial-index.h"
#include "../../renderer/tile/tile-cache.h"

#include "include/core/SkCanvas.h"

#include <algorithm>

namespace XOS::UI {

/**
 * @brief Select direct painting or reusable Skia raster tiles for this subtree.
 * @param enabled True to enable tile caching for the clipped content.
 */
void Element::SetTileCaching(bool enabled) {
    if (enabled != static_cast<bool>(tile_cache_)) {
        tile_cache_ = enabled ? std::make_shared<Detail::TileCache>() : nullptr;
        Invalidate();
    }
}

/**
 * @brief Carry clipped content damage up to each enclosing tile cache.
 * @param damage Conservative changed rectangle in element-local logical pixels.
 */
void Element::InvalidatePaint(const SkRect& damage) noexcept {
    if (auto* root = MarkClippedPaintDirty(damage); root->host_) {
        root->host_->Invalidate();
    }
}

/**
 * @brief Update enclosing caches without scheduling another frame.
 * @param damage Changed region in element-local logical pixels.
 */
void Element::MarkPaintDirty(const SkRect& damage) noexcept {
    MarkClippedPaintDirty(damage);
}

/**
 * @brief Carry local damage up to each enclosing cache using current layout coordinates.
 * @param damage Changed region in this element's logical coordinates.
 * @return Borrowed root of this tree.
 */
Element* Element::MarkClippedPaintDirty(const SkRect& damage) noexcept {
    auto       projected = damage;
    const bool known     = projected.isFinite() &&
                       projected.intersect(SkRect::MakeWH(bounds_.width(), bounds_.height()));
    auto* coordinateOwner = this;
    for (auto* view = this;; view = view->parent_) {
        const auto revision = ++view->paint_revision_;
        if (known && view->tile_cache_) {
            // Resolve offsets only when an ancestor can use the local damage.
            while (coordinateOwner != view) {
                auto*      parent = coordinateOwner->parent_;
                const auto shift  = parent->GetChildOffset(*coordinateOwner);
                if (coordinateOwner->HasTransform()) {
                    projected = coordinateOwner->GetParentTransform(shift).mapRect(projected);
                } else {
                    projected.offset(
                        coordinateOwner->bounds_.left() + shift.x(),
                        coordinateOwner->bounds_.top() + shift.y());
                }
                coordinateOwner = parent;
            }
            view->tile_cache_->InvalidateRegion(projected, revision);
        }
        if (!view->parent_) {
            return view;
        }
    }
}

/**
 * @brief Paint a narrow clip in a large fixed-placement group.
 * @param canvas Borrowed parent-local recording canvas.
 * @param children Snapshot of direct children in paint order.
 * @param tiles Visible missing tile bounds in logical pixels.
 * @return True when a clipped traversal was performed.
 */
bool Element::PaintClippedChildren(
    SkCanvas&               canvas,
    const Children&         children,
    std::span<const SkRect> tiles) {
    if (!tile_cache_ || children.size() < spatial_index_min_children_) {
        return false;
    }
    const auto extent = SkRect::MakeWH(bounds_.width(), bounds_.height());
    auto       clip   = canvas.getLocalClipBounds();
    if (!clip.intersect(extent)) {
        return true;
    }
    float area = 0;
    for (const auto& tile : tiles) {
        area += tile.width() * tile.height();
    }
    if (area >= extent.width() * extent.height() * 0.5f) {
        return false;
    }
    // Custom drawing may have changed the stack since the snapshot was captured.
    const auto* index = ReadChildSpatialIndex(children);
    if (!index) {
        return false;
    }
    std::vector<int> candidates;
    if (tiles.size() == 1) {
        index->Search(clip, candidates);
    } else {
        std::vector<int> matches;
        for (auto tile : tiles) {
            if (tile.intersect(clip)) {
                matches.clear();
                index->Search(tile, matches);
                candidates.insert(candidates.end(), matches.begin(), matches.end());
            }
        }
    }
    std::ranges::sort(candidates);
    const auto unique = std::ranges::unique(candidates);
    for (auto current = candidates.begin(); current != unique.begin(); ++current) {
        const auto& child = children[*current];
        if (child->parent_ == this) {
            child->PaintAt(canvas, SkPoint::Make(0, 0));
        }
    }
    return true;
}

/**
 * @brief Draw the visible tiles for this subtree.
 * @param canvas Borrowed destination in local coordinates.
 * @param bounds Element-local drawing bounds.
 * @return True when cached drawing was used.
 */
bool Element::PaintTiles(SkCanvas& canvas, const SkRect& bounds) {
    const auto cache = tile_cache_;
    return cache->Draw(
        canvas, bounds, paint_revision_, [&](SkCanvas& raster, std::span<const SkRect> tiles) {
            PaintContents(raster, bounds, tiles);
        });
}

}
