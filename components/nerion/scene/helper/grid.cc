/**
 * @file grid.cc
 * @brief Build the reference coordinate guides as ordinary colored line segments.
 */

#include "grid.h"
#include "axes.h"
#include "polar-grid.h"
#include "segments.h"

#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Require finite, positive scene units for helper geometry.
 * @param value Requested extent.
 * @return Validated extent.
 * @throws std::invalid_argument If the extent cannot define a visible shape.
 */
float Detail::HelperExtent(float value) {
    if (!(value > 0) || !std::isfinite(value)) {
        throw std::invalid_argument("Helper extent must be positive and finite");
    }
    return value;
}

/**
 * @brief Initialize the three colored axes with brighter tips.
 * @param size Positive axis length.
 */
AxesHelper::AxesHelper(float size)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()),
      size_(Detail::HelperExtent(size)) {
    Detail::Segments axes;
    axes.Add({}, {size, 0, 0}, {1, 0, 0}, {1, 0.6f, 0});
    axes.Add({}, {0, size, 0}, {0, 1, 0}, {0.6f, 1, 0});
    axes.Add({}, {0, 0, size}, {0, 0, 1}, {0, 0.6f, 1});
    SetGeometry(axes.Build());
}

/**
 * @brief Rebuild the six endpoints as flat colors without changing the node.
 * @param x Positive X tint.
 * @param y Positive Y tint.
 * @param z Positive Z tint.
 * @return This helper.
 */
AxesHelper& AxesHelper::SetColors(Color x, Color y, Color z) {
    Detail::Segments axes;
    axes.Add({}, {size_, 0, 0}, x);
    axes.Add({}, {0, size_, 0}, y);
    axes.Add({}, {0, 0, size_}, z);
    SetGeometry(axes.Build());
    return *this;
}

/**
 * @brief Emit both sets of parallel lines, including the two boundary rows.
 * @param size Full side length.
 * @param divisions Cell count along each side.
 * @param center Center line tint.
 * @param line Ordinary line tint.
 */
GridHelper::GridHelper(float size, unsigned divisions, Color center, Color line)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()) {
    const float half = Detail::HelperExtent(size) * 0.5f;
    if (!divisions || divisions >= std::numeric_limits<std::uint32_t>::max() / 4) {
        throw std::invalid_argument("Grid requires a representable positive division count");
    }
    Detail::Segments grid;
    /*
     * Compute positions from the integer index to avoid drift at the far edge.
     * Odd counts straddle the origin without a central line.
     */
    for (unsigned i = 0; i <= divisions; ++i) {
        const float p     = static_cast<float>(double(size) * i / divisions - half);
        const Color color = 2 * i == divisions ? center : line;
        grid.Add({-half, 0, p}, {half, 0, p}, color);
        grid.Add({p, 0, -half}, {p, 0, half}, color);
    }
    SetGeometry(grid.Build());
}

/**
 * @brief Sample spokes clockwise from positive Z, then rings from outside inward.
 * @param radius Maximum radius.
 * @param sectors Radial spoke count.
 * @param rings Number of circles.
 * @param divisions Segments per circle.
 * @param first Odd tint.
 * @param second Even tint.
 */
PolarGridHelper::PolarGridHelper(
    float    radius,
    unsigned sectors,
    unsigned rings,
    unsigned divisions,
    Color    first,
    Color    second)
    : Line(Detail::Segments{}.Build(), Detail::HelperMaterial()) {
    Detail::HelperExtent(radius);
    constexpr auto limit = std::numeric_limits<std::uint32_t>::max() / 2;
    if ((rings && divisions < 3) || sectors > limit ||
        std::uint64_t(rings) * divisions > limit - sectors) {
        throw std::invalid_argument("Invalid polar grid segment count");
    }
    Detail::Segments grid;
    /*
     * Reducing the last index to zero closes each ring exactly at its first vertex.
     */
    const auto point = [](double r, unsigned i, unsigned count) {
        const double angle = 2 * std::numbers::pi * (i % count) / count;
        return glm::vec3{r * std::sin(angle), 0, r * std::cos(angle)};
    };
    if (sectors > 1) {
        for (unsigned i = 0; i < sectors; ++i) {
            grid.Add({}, point(radius, i, sectors), i % 2 ? first : second);
        }
    }
    for (unsigned i = 0; i < rings; ++i) {
        const double r = double(radius) * (rings - i) / rings;
        for (unsigned j = 0; j < divisions; ++j) {
            grid.Add(point(r, j, divisions), point(r, j + 1, divisions), i % 2 ? first : second);
        }
    }
    SetGeometry(grid.Build());
}

}  // namespace XOS::Nerion
