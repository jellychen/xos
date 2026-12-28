/**
 * @file rail-contact.h
 * @brief Stores the first order data of one contact on a blend support.
 */

#ifndef TS_SOLID_BLEND_RAIL_CONTACT_H
#define TS_SOLID_BLEND_RAIL_CONTACT_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Contact on the original support with its velocity in the marching parameter.
 */
struct RailContact {
    /**
     * @brief World position and native partial derivatives at the same surface parameter.
     */
    glm::dvec3 point_{}, du_{}, dv_{};

    /**
     * @brief Derivatives of the two surface coordinates per unit of trace parameter.
     */
    glm::dvec2 velocity_{};

    /**
     * @brief Samples an unoffset support without estimating derivatives by differencing.
     * @param surface Original support of the contact.
     * @param uv Native parameter pair on that support.
     * @param velocity Native parameter velocity in trace order.
     * @return Point and derivatives, absent for nonfinite inputs or failed evaluation.
     */
    [[nodiscard]] static std::optional<RailContact>
    On(const Surface& surface, glm::dvec2 uv, glm::dvec2 velocity) noexcept;
};

}

#endif
