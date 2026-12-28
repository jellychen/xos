/**
 * @file outline-angle.cc
 * @brief Preserves direction order for adjacent representable arc endpoints.
 * @details C++20 adaptation of SolidCore cad-geom and the SunPro atan polynomial.
 * See solid/NOTICE for changes and attribution.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "outline-math.h"

#include "solid/curve/drawing-angle.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Outline::Detail {

/**
 * @brief Restores the original quadrant before the final rounding.
 * @param v Planar direction.
 * @return Principal angle in radians, preserving signed axes.
 */
double Direction(glm::dvec2 v) noexcept {
    return Solid::Detail::DrawingAngle(v);
}

/**
 * @brief Measures the positive arc angle modulo one turn.
 * @param arc Directed endpoints and center.
 * @return Counterclockwise sweep in radians.
 */
double Sweep(const Arc& arc) noexcept {
    const auto       a = arc.start_ - arc.center_, b = arc.end_ - arc.center_;
    constexpr double turn  = 2. * std::numbers::pi;
    const double     angle = std::fmod(Direction(b) - Direction(a), turn);
    return angle < 0. ? angle + turn : angle;
}

}
