/**
 * @file wide-line-culling.cc
 * @brief Conservatively reject immutable endpoint ranges outside the padded camera viewport.
 */

#include "wide-line-culling.h"

#include "geometry.h"
#include "../renderable/line-material.h"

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
 * @brief Conservative padding in homogeneous clip space and reconstructible eye space.
 */
struct StrokePadding {
    /**
     * @brief Lateral clip-plane W coefficients, including subpixel jitter.
     */
    glm::dvec2 scale_;

    /**
     * @brief Maximum change of each clip plane per unit of eye-space expansion.
     */
    glm::dvec4 eye_to_plane_{0};

    /**
     * @brief Absolute lens terms used for the cancellation guard during reprojection.
     */
    glm::dvec2 lens_{0};

    /**
     * @brief Half width of a world-space stroke, or zero for a screen-space stroke.
     */
    double half_width_{};

    /**
     * @brief Eye-space pixel size at unit clip W, or zero when AA requires no expansion.
     */
    double pixel_{};

    /**
     * @brief Orthographic projection always uses unit W for the antialiasing margin.
     */
    bool orthographic_{};
};

/**
 * @brief Bound a projected box without dividing by clip W.
 * @param box Finite local-space endpoint box.
 * @param axes Rows of the centered local-to-clip transform.
 * @param padding Clip and eye-space bounds on the vertex shader's stroke expansion.
 * @return Classification where OUTSIDE guarantees zero raster coverage.
 */
Visibility ClassifyWideLineBounds(
    const GeometryBounds& box,
    const glm::dmat4&     axes,
    const StrokePadding&  padding) noexcept {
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
    // Trimming a centerline interpolates its endpoints. The largest clip W of the original
    // box therefore bounds the size of the one-pixel eye-space expansion after trimming.
    const auto wLimit = padding.orthographic_ ? 1.0 : support(w) + error(wMagnitude);
    // Each miter has length at most sqrt(2) and a cap adds two unit-length directions.
    // Use four times the extent to cover both cases and GPU normalization roundoff.
    const auto       extent = 4 * (padding.half_width_ + padding.pixel_ * wLimit);
    const std::array sides{axes[0], -axes[0], axes[1], -axes[1]};
    bool             inside = true;
    for (std::size_t i = 0; i < sides.size(); ++i) {
        const auto& side  = sides[i];
        const auto  scale = padding.scale_[i / 2];
        const auto  plane = w * scale + side;
        const auto  reprojection =
            16 * std::numeric_limits<float>::epsilon() * padding.lens_[i / 2] * wLimit;
        const auto guard = error(wMagnitude * scale + glm::abs(side)) +
                           extent * padding.eye_to_plane_[i] + reprojection;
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
 * @param material Authored stroke width, units and edge coverage.
 * @param selected Nonempty authored interval in the shared stroke stream.
 * @param projection Vertex shader's eye-space reconstruction coefficients.
 * @param orthographic Whether reconstructing and projecting a stroke uses unit clip W.
 * @return Nullopt for the whole interval, an empty vector when culled, or ordered visible ranges.
 */
std::optional<std::vector<DrawRange>> WideLineCulling::Select(
    const Geometry&     geometry,
    const Matrix&       clipFromLocal,
    const LineMaterial& material,
    DrawRange           selected,
    const glm::vec4&    projection,
    bool                orthographic) const {
    const float physicalWidth = material.world_units_ ? 0 : material.width_ * pixel_ratio_;
    if (raster_.width_ <= 0 || raster_.height_ <= 0 || !std::isfinite(physicalWidth)) {
        return std::nullopt;
    }
    // Screen-width strokes use clip offsets proportional to W. Both paths reserve four pixels
    // for raster rounding and jitter. World strokes add their own eye-space expansion below.
    const double  pixels = 2 * (double(physicalWidth) + 4);
    StrokePadding padding{
        .scale_ = {1 + pixels / raster_.width_, 1 + pixels / raster_.height_}
    };
    if (material.world_units_) {
        const glm::dvec2 scale{std::abs(projection.x), std::abs(projection.y)};
        // The orthographic shader overwrites W with one. A projective node matrix is outside
        // the culling model in that case and must keep its authored ranges.
        if (glm::any(glm::lessThanEqual(scale, glm::dvec2{0})) || !std::isfinite(scale.x) ||
            !std::isfinite(scale.y) ||
            (orthographic && (clipFromLocal[0].w != 0 || clipFromLocal[1].w != 0 ||
                              clipFromLocal[2].w != 0 || clipFromLocal[3].w != 1))) {
            return std::nullopt;
        }
        padding.eye_to_plane_ = {scale.x, scale.x, scale.y, scale.y};
        if (!orthographic) {
            // A change in eye-space Z also changes W and the perspective lens shift.
            padding.lens_ = glm::abs(glm::dvec2{projection.z, projection.w});
            padding.eye_to_plane_ += glm::abs(glm::dvec4{
                padding.scale_.x + projection.z,
                padding.scale_.x - projection.z,
                padding.scale_.y + projection.w,
                padding.scale_.y - projection.w});
        }
        padding.half_width_ = 0.5 * material.width_;
        padding.pixel_ =
            material.antialias_
                ? 2 * std::max(1 / (scale.x * raster_.width_), 1 / (scale.y * raster_.height_))
                : 0;
        padding.orthographic_ = orthographic;
    }
    const auto axes     = glm::transpose(glm::dmat4{clipFromLocal});
    const auto classify = [&](const GeometryBounds& box) {
        return ClassifyWideLineBounds(box, axes, padding);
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

    constexpr auto         kPageSize = Geometry::kWideLineBoundsPageSize;
    const auto             end       = selected.first_ + selected.count_;
    const auto             firstPage = selected.first_ / kPageSize;
    const auto             lastPage  = (end - 1) / kPageSize;
    std::vector<DrawRange> ranges;
    auto                   firstVisible = selected.first_;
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
