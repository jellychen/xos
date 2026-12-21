/**
 * @file box-trim.h
 * @brief Reconstructs the natural parameter intervals of canonical rectangular prisms.
 * @details Adapted from USD BRep SmPrimitiveCreation, SmPlane and SmFace. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BOX_TRIM_H
#define TS_SOLID_QUERY_BOX_TRIM_H

#include "planar-chart.h"

#include <array>

namespace XOS::TS::Solid::Detail {

struct ContactFace;

/**
 * @brief A rectangular plane and its four oriented degree-one UV splines in fixed storage.
 */
struct BoxTrim {
    /**
     * @brief Plane rebuilt from the oriented corner net and the loose face bounds.
     */
    PlanarChart chart_;

    /**
     * @brief Upper UV domain limit and whether mirroring converted lines to splines.
     */
    glm::dvec2 domain_;
    bool       mirrored_;

    /**
     * @brief Two UV poles per edge and the upper ends of their zero-based knot intervals.
     */
    std::array<std::array<glm::dvec2, 2>, 4> poles_;
    std::array<double, 4>                    ends_;

    /**
     * @brief Recovers the six box charts from the original extrusion dimensions.
     * @param face Native plane on the retained solid.
     * @return Oriented chart or no value for a noncanonical sweep.
     */
    [[nodiscard]] static std::optional<BoxTrim> Read(const ContactFace& face) noexcept;
};

}

#endif
