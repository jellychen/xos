/**
 * @file point-culling.cc
 * @brief Test a hierarchy of authored point ranges against padded homogeneous clip planes.
 */

#include "point-culling.h"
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
 * @brief Linear local-space expression whose positive half-space can cover the raster.
 */
struct ProjectedPlane {
    /**
     * @brief Combined homogeneous row for one clip plane.
     */
    glm::dvec4 equation_;

    /**
     * @brief Component magnitudes before cancellation, used to bound shader rounding.
     */
    glm::dvec4 magnitude_;
};

/**
 * @brief Conservative classification of one subtree against the padded clip volume.
 */
enum class Coverage {
    OUTSIDE,  ///< No point in the subtree can contribute.
    PARTIAL,  ///< Some elements may contribute or the bound is uncertain.
    INSIDE    ///< Keep the whole subtree without visiting its children.
};

/**
 * @brief Test the extreme support values of a local AABB without projecting its vertices.
 * @param box Finite positions enclosed by the subtree.
 * @param planes Local-space camera half-spaces with sprite and jitter guards.
 * @return Coverage class used to terminate traversal early.
 */
Coverage Classify(const GeometryBounds& box, const std::array<ProjectedPlane, 6>& planes) noexcept {
    const glm::dvec4 low{box.minimum_.x_, box.minimum_.y_, box.minimum_.z_, 1};
    const glm::dvec4 high{box.maximum_.x_, box.maximum_.y_, box.maximum_.z_, 1};
    const auto       extent = glm::max(glm::abs(low), glm::abs(high));
    bool             inside = true;
    for (const auto& plane : planes) {
        // The GPU evaluates clip coordinates in FP32. Use absolute source magnitudes to retain
        // uncertain bounds, particularly for large local coordinates with canceling transforms.
        const double error =
            24 * std::numeric_limits<float>::epsilon() * (1 + glm::dot(plane.magnitude_, extent));
        const auto   positive = glm::greaterThanEqual(plane.equation_, glm::dvec4{0});
        const double upper    = glm::dot(plane.equation_, glm::mix(low, high, positive));
        if (upper < -error) {
            return Coverage::OUTSIDE;
        }
        const double lower = glm::dot(plane.equation_, glm::mix(high, low, positive));
        inside &= lower >= error;
    }
    return inside ? Coverage::INSIDE : Coverage::PARTIAL;
}

}  // namespace

/**
 * @brief Initialize the conservative camera-wide screen-space terms.
 * @param raster Smallest receiving extent.
 * @param pixelRatio Largest receiving pixel ratio.
 * @param perspectiveScale Shader attenuation scale for the active camera.
 */
PointCulling::PointCulling(PixelSize raster, float pixelRatio, float perspectiveScale) noexcept
    : raster_(raster), pixel_ratio_(pixelRatio), perspective_scale_(perspectiveScale) {
}

/**
 * @brief Drop rejected subtrees and merge the remaining intervals in their source order.
 * @param geometry Immutable source positions and their ordered hierarchy.
 * @param clipFromLocal Centered local-to-clip matrix used by the raster draws.
 * @param size Authored logical diameter.
 * @param attenuate Whether to apply the perspective scale.
 * @param selected Authored interval shared by all passes of the View.
 * @return Visible runs, or nullopt if culling retains the entire interval.
 */
std::optional<std::vector<DrawRange>> PointCulling::Select(
    const Geometry& geometry,
    const Matrix&   clipFromLocal,
    float           size,
    bool            attenuate,
    DrawRange       selected) const {
    const auto& whole    = geometry.LocalBounds();
    const float diameter = size * pixel_ratio_;
    if (!whole || !selected.count_ || raster_.width_ <= 0 || raster_.height_ <= 0 ||
        !std::isfinite(diameter)) {
        return std::nullopt;
    }
    const auto  axes       = glm::transpose(glm::dmat4{clipFromLocal});
    const auto  w          = axes[3];
    const auto  wMagnitude = glm::abs(w);
    const float scale      = attenuate ? perspective_scale_ : 0.0f;
    // In clip space the attenuated half-extent is proportional to max(size * scale, W).
    // Their sum bounds the max for the visible W > 0 region. The extra four pixels cover
    // sample offsets and raster rounding. The center must still pass near and far clipping.
    const double fixed   = (scale > 0 ? 1.0 : std::max(1.0, double(diameter))) + 4.0;
    const double varying = scale > 0 ? double(diameter) * scale : 0.0;
    const auto   side    = [&](glm::dvec4 line, int pixels) {
        const double     ratio = 1.0 + fixed / pixels;
        const glm::dvec4 extension{0, 0, 0, varying / pixels};
        return ProjectedPlane{
            line + w * ratio + extension, glm::abs(line) + wMagnitude * ratio + extension};
    };
    const std::array planes{
        ProjectedPlane{    axes[2],              glm::abs(axes[2])},
        ProjectedPlane{w - axes[2], wMagnitude + glm::abs(axes[2])},
        side(axes[0], raster_.width_),
        side(-axes[0], raster_.width_),
        side(axes[1], raster_.height_),
        side(-axes[1], raster_.height_)
    };

    const auto coverage = Classify(*whole, planes);
    if (coverage == Coverage::OUTSIDE) {
        return std::vector<DrawRange>{};
    }
    const auto tree = geometry.PointBoundsTree();
    if (coverage == Coverage::INSIDE || tree.empty()) {
        return std::nullopt;
    }

    constexpr auto         kPageSize    = Geometry::kPointBoundsPageSize;
    const auto             leafCount    = static_cast<std::uint32_t>((tree.size() + 1) / 2);
    const auto             end          = selected.first_ + selected.count_;
    auto                   firstVisible = selected.first_;
    std::vector<DrawRange> ranges;
    const auto             visit =
        [&](const auto& self, std::size_t node, std::uint32_t page, std::uint32_t pages) -> void {
        const auto first = std::max(selected.first_, page * kPageSize);
        const auto last  = std::min(end, (page + pages) * kPageSize);
        if (first >= last) {
            return;
        }
        const auto result = Classify(tree[node], planes);
        if (result == Coverage::OUTSIDE) {
            // Finish the preceding visible interval only after encountering a rejected subtree.
            if (firstVisible < first) {
                ranges.push_back({firstVisible, first - firstVisible});
            }
            firstVisible = last;
        } else if (result == Coverage::PARTIAL && pages > 1) {
            const auto half = pages / 2;
            self(self, 2 * node + 1, page, half);
            self(self, 2 * node + 2, page + half, half);
        }
    };
    visit(visit, 1, 0, leafCount / 2);
    visit(visit, 2, leafCount / 2, leafCount / 2);
    if (firstVisible == selected.first_) {
        return std::nullopt;
    }
    if (firstVisible < end) {
        ranges.push_back({firstVisible, end - firstVisible});
    }
    return ranges;
}

}  // namespace XOS::Nerion::Detail
