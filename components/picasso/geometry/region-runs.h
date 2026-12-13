/**
 * @file region-runs.h
 * @brief Stream translated, clipped region bands without building a temporary region.
 */

#ifndef XOS_PICASSO_GEOMETRY_REGION_RUNS_H
#define XOS_PICASSO_GEOMETRY_REGION_RUNS_H

#include "region.h"

#include <algorithm>
#include <cstdint>

namespace XOS::Picasso::Detail {

/**
 * @brief Visit disjoint device rectangles in scan order.
 * @tparam Emit Callable accepting each visible half-open rectangle.
 * @param region Canonical user-space bands.
 * @param dx Integer horizontal translation.
 * @param dy Integer vertical translation.
 * @param bounds Visible device limits including any rectangular clip.
 * @param clip Optional complex device region.
 * @param emit Consumer of nonempty rectangles.
 */
template <class Emit>
void VisitRegionRuns(
    const Region& region,
    int           dx,
    int           dy,
    PixelRect     bounds,
    const Region* clip,
    Emit&&        emit) {
    if (bounds.IsEmpty() || region.IsEmpty()) {
        return;
    }
    auto       runs = region.Rectangles();
    const auto box  = region.Bounds();
    if (!clip && !dx && !dy && box.left_ >= bounds.left_ && box.top_ >= bounds.top_ &&
        box.right_ <= bounds.right_ && box.bottom_ <= bounds.bottom_) {
        for (auto rect : runs) {
            emit(rect);
        }
        return;
    }
    /*
     * Translate before narrowing. Region edges may span the entire signed integer domain.
     */
    using Wide = std::int64_t;
    if (Wide(box.right_) + dx <= bounds.left_ || Wide(box.left_) + dx >= bounds.right_ ||
        Wide(box.bottom_) + dy <= bounds.top_ || Wide(box.top_) + dy >= bounds.bottom_) {
        return;
    }
    if (Wide(box.top_) + dy < bounds.top_) {
        const auto first = std::upper_bound(
            runs.begin(), runs.end(), Wide(bounds.top_) - dy, [](Wide y, PixelRect rect) {
                return y < rect.bottom_;
            });
        runs = runs.subspan(first - runs.begin());
    }
    auto mask = clip ? clip->Rectangles() : std::span<const PixelRect>{};
    while (!runs.empty()) {
        const auto first  = runs.front();
        const Wide top    = Wide(first.top_) + dy;
        const Wide bottom = Wide(first.bottom_) + dy;
        if (top >= bounds.bottom_) {
            break;
        }
        if (!clip) {
            const Wide left  = std::max<Wide>(bounds.left_, Wide(first.left_) + dx);
            const Wide right = std::min<Wide>(bounds.right_, Wide(first.right_) + dx);
            if (left < right) {
                emit(PixelRect{
                    int(left),
                    int(std::max<Wide>(bounds.top_, top)),
                    int(right),
                    int(std::min<Wide>(bounds.bottom_, bottom))});
            }
            runs = runs.subspan(1);
            continue;
        }
        /*
         * Advance the band that ends first. The longer band remains available
         * for all subsequent rows, including holes between mask bands.
         */
        if (mask.empty()) {
            break;
        }
        const auto other = mask.front();
        const Wide y0    = std::max<Wide>({top, other.top_, bounds.top_});
        const Wide y1    = std::min<Wide>({bottom, other.bottom_, bounds.bottom_});
        if (y0 < y1) {
            std::size_t i = 0, j = 0;
            while (i < runs.size() && runs[i].bottom_ == first.bottom_ && j < mask.size() &&
                   mask[j].bottom_ == other.bottom_) {
                const Wide end = Wide(runs[i].right_) + dx;
                const Wide left =
                    std::max<Wide>({Wide(runs[i].left_) + dx, mask[j].left_, bounds.left_});
                const Wide right = std::min<Wide>({end, mask[j].right_, bounds.right_});
                if (left < right) {
                    emit(PixelRect{int(left), int(y0), int(right), int(y1)});
                }
                i += end <= mask[j].right_;
                j += end >= mask[j].right_;
            }
        }
        if (bottom <= other.bottom_) {
            do {
                runs = runs.subspan(1);
            } while (!runs.empty() && runs.front().bottom_ == first.bottom_);
        }
        if (bottom >= other.bottom_) {
            do {
                mask = mask.subspan(1);
            } while (!mask.empty() && mask.front().bottom_ == other.bottom_);
        }
    }
}

}

#endif
