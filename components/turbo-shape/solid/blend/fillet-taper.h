/**
 * @file fillet-taper.h
 * @brief Carries the direction and radius law of an adaptive fillet.
 * @details Adapted from SolidCraft blend_variable and op_values. See solid/NOTICE.
 */
#ifndef TS_SOLID_BLEND_FILLET_TAPER_H
#define TS_SOLID_BLEND_FILLET_TAPER_H

#include "radius-spline.h"
#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief A radius profile together with the endpoint that fixes its direction.
 */
struct FilletTaper {
    /**
     * @brief Original edge endpoint at parameter zero and the clamped radius law.
     */
    glm::dvec3   start_;
    RadiusSpline spline_;

    /**
     * @brief Computes the room-limited cubic law without editing the source.
     * @param body Original planar stock.
     * @param pick Model-space selection near one straight edge.
     * @param radius Requested maximum blend radius.
     * @return Eight-span law for transverse or vanishing ends, empty on ambiguity.
     */
    [[nodiscard]] static std::optional<FilletTaper>
    Fit(const Body& body, glm::dvec3 pick, double radius);
};
}
#endif
