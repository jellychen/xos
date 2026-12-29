/**
 * @file element-tiles.cc
 * @brief Connects a view's painting to optional raster tile caching.
 */

#include "element.h"

#include "common/functional/scope-exit.h"
#include "element-host.h"
#include "element-children.h"
#include "element-spatial-index.h"
#include "../../renderer/tile/tile-cache.h"

#include "include/core/SkCanvas.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {

/**
 * @brief Select direct painting or reusable Skia raster tiles for this subtree.
 * @param enabled True to enable tile caching for the clipped content.
 */
void Element::SetTileCaching(bool enabled) {
    if (enabled != static_cast<bool>(tile_cache_)) {
        tile_cache_ = enabled ? std::make_shared<Detail::TileCache>() : nullptr;
        InvalidateAppearance();
    }
}

/**
 * @brief Release idle tile backings in this subtree, returning nominal pixel bytes released.
 * @return Amount of cache storage released.
 */
std::size_t Element::ReleaseTileCaches() noexcept {
    const auto cache = tile_cache_;
    auto       bytes = cache ? cache->ReleaseBacking() : 0;
    if (const auto children = children_) {
        for (const auto& child : children->order_) {
            bytes += child->ReleaseTileCaches();
        }
    }
    return bytes;
}

/**
 * @brief Carry clipped content damage up to each enclosing tile cache.
 * @param damage Conservative changed rectangle in element-local logical pixels.
 */
void Element::InvalidatePaint(const SkRect& damage) noexcept {
    if (auto* root = MarkClippedPaintDirty(damage); root->host_) {
        auto& host = *root->host_;
        if (host.preparing_frame_ || host.root_.get() != root || host.popup_ ||
            root->subtree_has_backdrop_ || root->frame_sources_ || !damage.isFinite() ||
            root->NeedsLayout(host.viewport_, host.root_direction_)
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
            || !host.web_views_.empty()
#endif
        ) {
            host.Invalidate();
            return;
        }
        auto region = damage;
        for (auto* node = this; node; node = node->parent_) {
            if (node->GetLayerBlur() > 0 || node->HasTransform()) {
                host.Invalidate();
                return;
            }
            const auto offset = node->parent_ ? node->parent_->GetChildOffset(*node) : SkPoint{};
            region.offset(node->bounds_.x() + offset.x(), node->bounds_.y() + offset.y());
        }
        host.window_->RequestFrameRegion(region);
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
            /*
             * Resolve offsets only when an ancestor can use the local damage.
             */
            while (coordinateOwner != view) {
                /*
                 * The blur is applied after reading this view's tiles. Enclosing caches
                 * must refresh both sides of a tile boundary reached by the kernel.
                 */
                if (const float sigma = coordinateOwner->GetLayerBlur(); sigma > 0) {
                    const auto pad = std::ceil(3 * sigma) + 1;
                    projected.outset(pad, pad);
                }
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
    const bool direct = tiles.empty();
    if (direct && (subtree_has_backdrop_ || !canvas.getLocalToDeviceAs3x3().isScaleTranslate())) {
        return false;
    }
    const auto extent = SkRect::MakeWH(bounds_.width(), bounds_.height());
    auto       clip   = canvas.getLocalClipBounds();
    if (!clip.intersect(extent)) {
        return true;
    }
    float area = direct ? clip.width() * clip.height() : 0;
    for (const auto& tile : tiles) {
        area += tile.width() * tile.height();
    }
    if (area >= extent.width() * extent.height() * (direct ? 0.25f : 0.5f)) {
        return false;
    }

    /*
     * Only build for stable groups with recurring partial damage. Moving a child resets this.
     */
    if (direct && !child_spatial_index_ && child_clip_queries_ < 3) {
        ++child_clip_queries_;
        return false;
    }

    /*
     * Custom drawing may have changed the stack since the snapshot was captured.
     */
    const auto* index = ReadChildSpatialIndex(children);
    if (!index) {
        return false;
    }
    static thread_local std::vector<int> spare;
    std::vector<int>                     candidates;
    candidates.swap(spare);
    const Common::ScopeExit recycle([&]() noexcept {
        if (candidates.capacity() <= 16384 && candidates.capacity() > spare.capacity()) {
            candidates.clear();
            candidates.swap(spare);
        }
    });
    if (tiles.size() == 1) {
        /*
         * Raster canvases outset their reported clip for AA. The damage region
         * already includes that allowance, so avoid visiting an extra row/column.
         */
        if (clip.intersect(tiles.front())) {
            index->Search(clip, candidates);
        }
    } else if (direct || area >= clip.width() * clip.height() * 0.9f) {
        index->Search(clip, candidates);
    } else {
        for (auto tile : tiles) {
            if (tile.intersect(clip)) {
                index->Search(tile, candidates);
            }
        }
    }
    if (direct && candidates.size() > children.size() / 2) {
        return false;
    }
    const auto revision = paint_revision_;
    if (!std::ranges::is_sorted(candidates)) {
        std::ranges::sort(candidates);
    }
    const auto unique = std::ranges::unique(candidates);
    for (auto current = candidates.begin(); current != unique.begin(); ++current) {
        const auto& child = children[*current];
        if (child->parent_ == this) {
            child->PaintAt(canvas, SkPoint::Make(0, 0));
            if (paint_revision_ != revision || !child_spatial_index_) {
                /*
                 * Custom paint may have moved a previously culled sibling into this clip.
                 */
                PaintChildren(canvas, std::span(children).subspan(*current + 1));
                break;
            }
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
