/**
 * @file end-chamfer.h
 * @brief Describes a conical cut from the crest of a shaft or bore.
 * @details C++20 adaptation of SolidCore rim construction. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_END_CHAMFER_H
#define TS_SOLID_BLEND_END_CHAMFER_H

#include "solid/topo/body.h"

#include <limits>

namespace XOS::TS::Solid {

/**
 * @brief A circular end defined independently of tessellation and edge numbering.
 */
struct EndChamfer {
    /**
     * @brief Crest center and outward normal of the end plane.
     */
    glm::dvec3 center_{}, axis_{0., 0., 1.};

    /**
     * @brief Crest radius, radial setback on the cap and axial depth down the wall.
     */
    double radius_ = 0., distance_ = 0., depth_ = 0.;

    /**
     * @brief True for a bore whose material lies outside the crest.
     */
    bool bore_ = false;

    /**
     * @brief Available axial wall length, unbounded if omitted.
     */
    double wall_ = std::numeric_limits<double>::infinity();
};

/**
 * @brief Cuts the conical section of a circular shaft or bore end.
 * @param body Complete cylindrical stock or tube.
 * @param end End plane, crest and two chamfer dimensions.
 * @return Independent closed solid or an invalid handle on unsupported geometry.
 */
[[nodiscard]] Body ChamferEnd(const Body& body, const EndChamfer& end);

}

#endif
