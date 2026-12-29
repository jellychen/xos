/**
 * @file list-grid.h
 * @brief Uniform tile geometry shared by realization, input, drag and accessibility.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_CONTAINER_LIST_GRID_H
#define XOS_UI_VIEW_CONTROLLER_CONTAINER_LIST_GRID_H

#include "grid-geometry.h"
#include "list-view.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI::Detail {

/**
 * @brief Shared geometry for grid painting, hit testing and insertion.
 */
struct GridLayout {
    /**
     * @brief Upper bound on the automatically selected column count.
     */
    static constexpr std::size_t max_columns_ = 1024;

    /**
     * @brief Minimum cell width used when fitting columns.
     */
    float minimum_ = 128;

    /**
     * @brief Spacing between adjacent items in logical pixels.
     */
    float gap_ = 8;

    /**
     * @brief Radius applied to rounded corners in local coordinates.
     */
    float radius_ = 8;

    /**
     * @brief Explicit column count before viewport constraints.
     */
    std::size_t requested_columns_ = 0;

    /**
     * @brief Fill behind the grid cells.
     */
    SkColor background_ = 0xfff8f8fa;

    /**
     * @brief Stroke color around each grid cell.
     */
    SkColor border_ = 0xffe4e4e8;

    /**
     * @brief Accent color for active and selected controls.
     */
    SkColor accent_ = 0xff3478f6;

    /**
     * @brief Number of columns after applying width constraints.
     */
    std::size_t columns_ = 1;

    /**
     * @brief Horizontal extent used for layout and drawing.
     */
    double width_ = 0;

    /**
     * @brief Vertical extent used for layout and drawing.
     */
    double height_ = 96;

    /**
     * @brief Horizontal spacing between adjacent cells.
     */
    double gap_x_ = 8;

    /**
     * @brief Vertical spacing between adjacent rows.
     */
    double gap_y_ = 8;

    /**
     * @brief Horizontal device scale for grid rounding.
     */
    double sx_ = 1;

    /**
     * @brief Vertical device scale for grid rounding.
     */
    double sy_ = 1;

    /**
     * @brief True when horizontal positions must be mirrored for right-to-left layout.
     */
    bool rtl_ = false;

    /**
     * @brief Reference retained across subsequent position or selection changes.
     */
    std::optional<std::size_t> anchor_;

    /**
     * @brief Item to reveal after the next layout pass.
     */
    std::optional<std::size_t> pending_index_;

    /**
     * @brief Measure the vertical spacing between successive grid rows.
     * @return Distance between successive items.
     */
    double Stride() const noexcept {
        return height_ + gap_y_;
    }

    /**
     * @brief Snap the scroll origin once. Rounding each translated cell separately would
     * split a shared edge at a half-pixel offset on either side of zero.
     * @return Distance between item origins in device pixels.
     */
    double StridePixels() const noexcept {
        return std::round(Stride() * sy_);
    }

    /**
     * @brief Align the first visible grid cell to the device pixel grid.
     * @param offset Displacement from the origin.
     * @return Item origin in device pixels.
     */
    double OriginPixels(double offset) const noexcept {
        return std::round(offset * sy_);
    }

    /**
     * @brief Measure the horizontal spacing between successive grid cells.
     * @return Distance between successive item origins.
     */
    double Pitch() const noexcept {
        return (width_ + gap_x_) / columns_;
    }

    /**
     * @brief Compute the vertical origin of the grid row.
     * @param index Zero-based position in the collection.
     * @return Vertical origin in content coordinates.
     */
    double Top(std::size_t index) const noexcept {
        return (index / columns_) * Stride();
    }

    /**
     * @brief Compute the content extent for the given item count.
     * @param count Number of entries in the range.
     * @return Length of the content along the layout axis.
     */
    double Extent(std::size_t count) const noexcept {
        return count ? Top(count - 1) + height_ : 0;
    }

    /**
     * @brief Bound the range of grid items intersecting the viewport.
     * @param offset Displacement from the origin.
     * @param viewport Visible portion of the content.
     * @param count Number of entries in the range.
     * @return Boundaries of the visible item range.
     */
    std::pair<std::size_t, std::size_t> Range(double offset, double viewport, std::size_t count)
        const noexcept {
        if (!count || width_ <= 0 || viewport <= 0) {
            return {};
        }
        const auto y     = OriginPixels(offset);
        const auto first = std::floor((y + std::round(gap_y_ * sy_)) / StridePixels());
        const auto end   = std::ceil((y + std::round(viewport * sy_)) / StridePixels());
        const auto index = [&](double line) {
            return static_cast<std::size_t>(std::min(line * columns_, static_cast<double>(count)));
        };
        return {index(first), index(end)};
    }

    using Geometry = Detail::GridGeometry;

    /**
     * @brief Grid geometry for the current layout.
     */
    std::optional<Geometry> resolved_;

    /**
     * @brief Test overflow at full width before reserving a gutter. Reserving it first
     * can trap the grid at a narrower column count after the viewport expands.
     * @param bounds Rectangle delimiting the operation.
     * @param scale Scale factor applied to local coordinates.
     * @param rtl Whether content flows from right to left.
     * @param count Number of entries in the range.
     * @param height Vertical extent in the target coordinate space.
     * @param inset Inset.
     * @param scrollbar Scrollbar.
     * @param stable Stable.
     * @param offset Displacement from the origin.
     * @param requested Requested.
     * @return True if the operation succeeds.
     */
    bool Resolve(
        SkSize      bounds,
        SkSize      scale,
        bool        rtl,
        std::size_t count,
        float       height,
        float       inset,
        bool        scrollbar,
        bool        stable,
        double      offset,
        double&     requested) noexcept {
        if (bounds.width() <= 0 || bounds.height() <= 0) {
            return false;
        }
        const Geometry next{
            bounds,
            scale,
            count,
            requested_columns_,
            minimum_,
            height,
            gap_,
            inset,
            rtl,
            scrollbar,
            stable};

        /*
         * Scrolling changes the origin, never the column widths or row pitch.
         */
        if (!pending_index_ && resolved_ && *resolved_ == next) {
            return false;
        }
        const bool viewportChanged = resolved_ && resolved_->bounds_.height() != bounds.height();
        resolved_                  = next;
        const auto previousColumns = columns_;
        const auto previousHeight  = height_;
        const auto previousGap     = gap_y_;
        const auto previousWidth   = width_;
        const auto previousX       = gap_x_;
        const bool densityChanged  = sx_ != scale.width() || sy_ != scale.height();
        const auto first           = Range(offset, bounds.height(), count).first;
        const auto index           = count ? std::min(anchor_.value_or(first), count - 1) : 0;
        const auto previousTop     = Top(index);
        sx_                        = scale.width();
        sy_                        = scale.height();
        height_                    = std::max(1., std::round(height * sy_)) / sy_;
        gap_y_                     = std::round(gap_ * sy_) / sy_;
        const auto fit             = [&](double width) {
            const auto pixels  = std::max(0., std::round(width * sx_));
            width_             = pixels / sx_;
            const auto desired = requested_columns_
                                                 ? static_cast<double>(requested_columns_)
                                                 : std::floor((width_ + gap_) / (minimum_ + gap_));
            const auto limit   = std::max(1., std::min(static_cast<double>(max_columns_), pixels));
            columns_           = static_cast<std::size_t>(std::clamp(desired, 1., limit));
            const auto maxGap =
                columns_ > 1 ? std::max(0., std::floor((pixels - columns_) / (columns_ - 1))) : 0.;
            gap_x_ = std::min(std::round(gap_ * sx_), maxGap) / sx_;
        };
        fit(bounds.width());
        if (scrollbar && (stable || Extent(count) + inset > bounds.height())) {
            fit(bounds.width() - ListView::scrollbar_gutter_width_);
        }
        if (count && width_ > 0 && pending_index_) {
            anchor_ = std::min(*pending_index_, count - 1);
            pending_index_.reset();
            requested = Top(*anchor_);
        } else if (
            count && previousWidth > 0 &&
            (viewportChanged || columns_ != previousColumns || height_ != previousHeight ||
             gap_y_ != previousGap)) {
            /*
             * Reuse the original item through a series of resizes. Re-anchoring
             * at every new row boundary causes cumulative drift on a round trip.
             */
            anchor_ = index;

            /*
             * An item revealed near the bottom must stay reachable after a scale
             * increase reduces the logical height, even without a column change.
             */
            const auto top = std::clamp(
                previousTop - offset,
                std::min(0., 1 / sy_ - height_),
                std::max(0., bounds.height() - height_));
            requested = std::max(0., Top(index) - top);
        }
        const bool directionChanged = std::exchange(rtl_, rtl) != rtl;
        return densityChanged || directionChanged || columns_ != previousColumns ||
               width_ != previousWidth || height_ != previousHeight || gap_x_ != previousX ||
               gap_y_ != previousGap;
    }

    /**
     * @brief Compute an item rectangle from its row and column.
     * @param index Zero-based position in the collection.
     * @param offset Displacement from the origin.
     * @return Bounds of the cell in the active coordinate space.
     */
    SkRect Cell(std::size_t index, double offset) const noexcept {
        const auto column = rtl_ ? columns_ - 1 - index % columns_ : index % columns_;
        const auto edge   = [&](std::size_t i) { return std::round(i * Pitch() * sx_) / sx_; };
        const auto top    = ((index / columns_) * StridePixels() - OriginPixels(offset)) / sy_;
        return SkRect::MakeLTRB(edge(column), top, edge(column + 1) - gap_x_, top + height_);
    }

    /**
     * @brief Locate the cell under a point while excluding the gaps.
     * @param p P.
     * @param offset Displacement from the origin.
     * @param count Number of entries in the range.
     * @return The matching position, or no value if unavailable.
     */
    std::optional<std::size_t> Hit(SkPoint p, double offset, std::size_t count) const noexcept {
        if (!count || !p.isFinite() || p.x() < 0 || p.x() >= width_ || p.y() < 0) {
            return {};
        }
        const auto y   = OriginPixels(offset) + p.y() * sy_;
        const auto row = std::floor(y / StridePixels());
        if (row > (count - 1) / columns_ + 1) {
            return {};
        }
        auto line = static_cast<std::size_t>(row);

        /*
         * Compare with the same float boundaries published by Cell at a fractional scale.
         */
        if (line && p.y() < Cell(line * columns_, offset).top()) {
            --line;
        } else if (p.y() >= Cell((line + 1) * columns_, offset).top()) {
            ++line;
        }
        const auto col = static_cast<std::size_t>(p.x() / Pitch());

        /*
         * Snapped edges can differ from the analytical pitch by half a pixel.
         */
        for (auto i = col ? col - 1 : 0; i < columns_ && i <= col + 1; ++i) {
            const auto index = line * columns_ + (rtl_ ? columns_ - 1 - i : i);
            if (index < count && Cell(index, offset).contains(p.x(), p.y())) {
                return index;
            }
        }
        return {};
    }

    /**
     * @brief Map a drop location to the adjacent grid boundary.
     * @param p P.
     * @param offset Displacement from the origin.
     * @param count Number of entries in the range.
     * @return Insertion boundary for the requested location.
     */
    std::size_t Insertion(SkPoint p, double offset, std::size_t count) const noexcept {
        if (!count || !p.isFinite() || width_ <= 0) {
            return 0;
        }
        const double x   = rtl_ ? width_ - p.x() : p.x();
        const auto   col = std::clamp(
            std::floor((x + gap_x_ / 2) / Pitch() + .5), 0., static_cast<double>(columns_));
        const auto line = std::max(
            0., std::floor((OriginPixels(offset) + (p.y() + gap_y_ / 2) * sy_) / StridePixels()));
        return static_cast<std::size_t>(
            std::min(line * columns_ + col, static_cast<double>(count)));
    }
};

}

#endif  // XOS_UI_VIEW_CONTROLLER_CONTAINER_LIST_GRID_H
