/**
 * @file contact-support.h
 * @brief Shares arithmetic and support recognition between held contact queries.
 * @details C++20 adaptation of SolidCore query/contact. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CONTACT_SUPPORT_H
#define TS_SOLID_HELD_CONTACT_SUPPORT_H

#include "contact-depth.h"
#include "solid/topo/axis-box.h"
#include "solid/topo/body.h"
#include "solid/topo/ball-form.h"

#include <limits>
#include <optional>

namespace XOS::TS::Solid::Detail::Contact {

using Point  = glm::dvec3;
using Bounds = std::pair<Point, Point>;

/**
 * @brief Computes the relative rounding bound for consecutive floating operations.
 * @param count Number of rounded operations.
 * @return Relative error for binary64 round-to-nearest.
 */
[[nodiscard]] constexpr double Gamma(unsigned count) noexcept {
    const double scaled =
        static_cast<double>(count) * (std::numeric_limits<double>::epsilon() * 0.5);
    return scaled / (1. - scaled);
}

/**
 * @brief Tests planar and cylindrical separation of complete coordinate-aligned turns.
 * @param a First retained body.
 * @param b Second retained body.
 * @param boxA World bounds of the first body.
 * @param boxB World bounds of the second body.
 * @param scale Diagonal of the union bounds with a unit floor.
 * @return Certified separation, an inconclusive result or an unsupported pair.
 */
[[nodiscard]] ContactVerdict CylinderSeparation(
    const Body&   a,
    const Body&   b,
    const Bounds& boxA,
    const Bounds& boxB,
    double        scale) noexcept;

/**
 * @brief Recognizes the closed two-pole sphere with a common analytic radius.
 * @param shell A previously checked immutable boundary.
 * @return World origin and radius or no analytic sphere.
 */
[[nodiscard]] inline std::optional<AxialForm> Ball(const Boundary& shell) noexcept {
    const auto& geometry = shell.geometry_;
    if (!geometry || !geometry->ball_ || shell.faces_.size() != 1) {
        return {};
    }
    return geometry->ball_->Support();
}

}

#endif
