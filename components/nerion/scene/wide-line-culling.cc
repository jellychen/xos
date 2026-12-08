/**
 * @file wide-line-culling.cc
 * @brief Conservatively reject immutable endpoint ranges outside the padded camera viewport.
 */

#include "wide-line-culling.h"

#include "geometry.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vector_relational.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Relationship between an endpoint bound and the stroke-padded View.
 */
enum class Visibility {
    /**
     * @brief Every endpoint is beyond the same padded clip plane.
     */
    OUTSIDE,

    /**
     * @brief The bound straddles the boundary or the projection is uncertain.
     */
    PARTIAL,

    /**
     * @brief No subrange of this bound can be excluded by a lateral clip plane.
     */
    INSIDE
};

/**
 * @brief Bound a projected box without dividing by clip W.
 * @param box Finite local-space endpoint box.
 * @param axes Rows of the centered local-to-clip transform.
 * @param horizontal Clip W scaled to include the maximum horizontal stroke expansion.
 * @param vertical Clip W scaled to include the maximum vertical stroke expansion.
 * @return Classification where OUTSIDE guarantees zero raster coverage.
 */
Visibility ClassifyWideLineBounds(
    const GeometryBounds& box,
    const glm::dmat4&     axes,
    double                horizontal,
    double                vertical) noexcept {
    const glm::dvec4 low{box.minimum_.x_, box.minimum_.y_, box.minimum_.z_, 1};
    const glm::dvec4 high{box.maximum_.x_, box.maximum_.y_, box.maximum_.z_, 1};
    const auto       absolute = glm::max(glm::abs(low), glm::abs(high));
    // Bound a linear expression by choosing the matching endpoint of each interval.
    const auto support = [&](const glm::dvec4& row) {
        return glm::dot(row, glm::mix(low, high, glm::greaterThanEqual(row, glm::dvec4{0})));
    };
    const auto error = [&](const glm::dvec4& terms) {
        return 12 * std::numeric_limits<float>::epsilon() * (1 + glm::dot(terms, absolute));
    };
    const auto w          = axes[3];
    const auto wMagnitude = glm::abs(w);
    // Near-plane clipping interpolates the endpoints before the shader expands the stroke.
    // Keep ranges that might cross W=0 so the projected expansion remains bounded by W.
    if (!(-support(-w) > error(wMagnitude))) {
        return Visibility::PARTIAL;
    }
    const std::array sides{axes[0], -axes[0], axes[1], -axes[1]};
    bool             inside = true;
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const auto& side  = sides[i];
        const auto  scale = i < 2 ? horizontal : vertical;
        const auto  plane = w * scale + side;
        const auto  guard = error(wMagnitude * scale + glm::abs(side));
        // Homogeneous half-spaces remain valid after interpolating a trimmed centerline.
        if (support(plane) < -guard) {
            return Visibility::OUTSIDE;
        }
        inside &= -support(-plane) >= guard;
    }
    return inside ? Visibility::INSIDE : Visibility::PARTIAL;
}

}  // namespace

/**
 * @brief Keep the raster dimensions and logical-to-physical stroke scale for this View.
 * @param raster Componentwise minimum of the target and its subpixel sample extent.
 * @param pixelRatio Number of physical pixels in one logical View unit.
 */
WideLineCulling::WideLineCulling(PixelSize raster, float pixelRatio) noexcept
    : raster_(raster), pixel_ratio_(pixelRatio) {
}

/**
 * @brief Skip clipped ranges and merge adjacent surviving pages into one submission.
 * @param geometry Wide-line geometry with immutable endpoint bounds.
 * @param clipFromLocal Centered local-to-clip transform used by the color pass.
 * @param width Logical pixel width of a screen-space stroke.
 * @param selected Nonempty authored interval in the shared stroke stream.
 * @return Nullopt for the whole interval, an empty vector when culled, or ordered visible ranges.
 */
std::optional<std::vector<DrawRange>>
WideLineCulling::Select(
    const Geometry& geometry, const Matrix& clipFromLocal, float width, DrawRange selected) const {
    const float physicalWidth = width * pixel_ratio_;
    if (raster_.width_ <= 0 || raster_.height_ <= 0 || !std::isfinite(physicalWidth)) {
        return std::nullopt;
    }
    // Each cap or miter expands by at most sqrt(2) times the width plus two AA pixels in
    // clip-pixel units. This larger guard also covers raster rounding and subpixel jitter.
    const double padding    = 2 * (double(physicalWidth) + 4);
    const double horizontal = 1 + padding / raster_.width_;
    const double vertical   = 1 + padding / raster_.height_;
    const auto   axes       = glm::transpose(glm::dmat4{clipFromLocal});
    const auto   classify   = [&](const GeometryBounds& box) {
        return ClassifyWideLineBounds(box, axes, horizontal, vertical);
    };
    const auto& whole = geometry.LocalBounds();
    if (!whole) {
        return std::nullopt;
    }
    const auto all = classify(*whole);
    if (all == Visibility::OUTSIDE) {
        return std::vector<DrawRange>{};
    }
    const auto pages = geometry.WideLinePageBounds();
    if (all == Visibility::INSIDE || pages.empty()) {
        return std::nullopt;
    }

    constexpr auto kPageSize = Geometry::kWideLineBoundsPageSize;
    const auto     end       = selected.first_ + selected.count_;
    const auto     firstPage = selected.first_ / kPageSize;
    const auto     lastPage  = (end - 1) / kPageSize;
    std::vector<DrawRange> ranges;
    auto                       firstVisible = selected.first_;
    // Test only pages overlapping the submitted interval. Any visible fragments still retain
    // their authored order, even if the range starts or ends inside a page.
    for (auto page = firstPage; page <= lastPage; ++page) {
        if (classify(pages[page]) == Visibility::OUTSIDE) {
            const auto firstHidden = page * kPageSize;
            if (firstVisible < firstHidden) {
                ranges.push_back({firstVisible, firstHidden - firstVisible});
            }
            firstVisible = std::min(end, firstHidden + kPageSize);
        }
    }
    if (firstVisible == selected.first_) {
        return std::nullopt;
    }
    // Flush the trailing range in authored order, including a final partial page.
    if (firstVisible < end) {
        ranges.push_back({firstVisible, end - firstVisible});
    }
    return ranges;
}

}  // namespace XOS::Nerion::Detail
