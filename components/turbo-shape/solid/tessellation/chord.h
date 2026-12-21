/**
 * @file chord.h
 * @brief Shares stable circular chord bounds between axial surfaces and planar trims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_CHORD_H
#define TS_SOLID_TESSELLATION_CHORD_H

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Computes a stable maximum angular step from the chord sag.
 * @param radius Largest circular radius of the direction.
 * @param sweep Angular span in radians.
 * @param error Allowed sag for this factor.
 * @return Sufficient interval count, or the index limit if not representable.
 */
[[nodiscard]] inline std::size_t Intervals(double radius, double sweep, double error) noexcept {
    const double step  = 4. * std::asin(std::sqrt(std::min(.125, error / (2. * radius))));
    const double count = std::ceil(sweep / step);
    if (!(count < UINT32_MAX)) {
        return UINT32_MAX;
    }
    return std::max<std::size_t>(1, std::size_t(count));
}

/**
 * @brief Computes circular sag without subtracting two nearly equal lengths.
 * @param radius Arc radius.
 * @param step Angular width in radians.
 * @return Maximum distance to the chord.
 */
[[nodiscard]] inline double Sag(double radius, double step) noexcept {
    const double s = std::sin(step * .25);
    return 2. * radius * s * s;
}
}

}

#endif
