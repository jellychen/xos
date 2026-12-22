/**
 * @file cone-axis.cc
 * @brief Extracts the apex and semi-angle of a linear radius law.
 * @details Adapted from USD BRep SmCone. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "cone-axis.h"
#include "solid/nurbs/homogeneous.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Resolves the oriented axis using the stored degree convention of SmCone.
 * @param wall Linear analytic support in increasing height order.
 * @return Apex line toward the wider end and positive half-angle in radians.
 */
std::optional<std::pair<DatumLine, double>> ConeAxis(const AxialForm& wall) noexcept {
    const auto delta = wall.end_radius_ - wall.radius_;
    if (wall.kind_ != AxialKind::LINEAR || !(wall.height_ > 0.) || std::abs(delta) <= 1.e-12) {
        return {};
    }
    constexpr double pi      = std::numbers::pi;
    const auto       degrees = std::atan2(delta, wall.height_) * 180. / pi;
    if (std::abs(degrees) <= 1.e-12) {
        return {};
    }
    const auto radians = degrees * pi / 180.;
    const auto apex    = wall.origin_ + (-wall.radius_ / std::tan(radians)) * wall.z_;
    if (!Finite(apex)) {
        return {};
    }
    return std::pair{
        DatumLine{apex, degrees > 0. ? wall.z_ : -wall.z_},
        std::abs(radians)
    };
}

}
