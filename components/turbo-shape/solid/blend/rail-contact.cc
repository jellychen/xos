/**
 * @file rail-contact.cc
 * @brief Samples the original support after its offset has been removed.
 */

#include "rail-contact.h"

#include <cmath>

namespace XOS::TS::Solid {

/**
 * @brief Reads just the position and two first partials used to lift a UV tangent.
 * @param surface Original unoffset surface.
 * @param uv Native coordinates of this contact.
 * @param velocity Derivative with respect to the common trace parameter.
 * @return Sample or no value on evaluation failure.
 */
std::optional<RailContact>
RailContact::On(const Surface& surface, glm::dvec2 uv, glm::dvec2 velocity) noexcept {
    if (!std::isfinite(velocity.x) || !std::isfinite(velocity.y) || !std::isfinite(uv.x) ||
        !std::isfinite(uv.y)) {
        return {};
    }
    const auto jet = surface.Jet(uv.x, uv.y, 1);
    if (!jet) {
        return {};
    }
    return RailContact{jet->point_, jet->du_, jet->dv_, velocity};
}

}
