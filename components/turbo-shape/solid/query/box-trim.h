/**
 * @file box-trim.h
 * @brief Reconstructs the natural parameter intervals of canonical rectangular prisms.
 * @details Adapted from USD BRep SmPrimitiveCreation, SmPlane and SmFace. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BOX_TRIM_H
#define TS_SOLID_QUERY_BOX_TRIM_H

#include "planar-chart.h"
#include "solid/topo/body.h"

#include <array>

namespace XOS::TS::Solid::Detail {

struct ContactFace;
struct FaceBox;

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
     * @brief Checks for an unrotated four-corner extrusion with preserved sketch dimensions.
     * @param body Immutable extrusion or another supported body type.
     * @return The original dimensions before translation, absent for general profiles.
     */
    [[nodiscard]] static std::optional<glm::dvec3> Dimensions(const Body& body) noexcept;

    /**
     * @brief Reconstructs a plane without allocating an index or building UV trims.
     * @param size Original extrusion dimensions.
     * @param box Exact world bounds of this face.
     * @param outward Exterior normal.
     * @param chart Reconstructed support and expanded bounds.
     * @param domain Upper limit of the zero-based UV rectangle.
     * @return Whether the UV axes were exchanged, absent for an invalid rectangle.
     */
    [[nodiscard]] static std::optional<bool> Chart(
        glm::dvec3     size,
        const FaceBox& box,
        glm::dvec3     outward,
        PlanarChart&   chart,
        glm::dvec2&    domain) noexcept;

    /**
     * @brief Recovers the six box charts from the original extrusion dimensions.
     * @param face Native plane on the retained solid.
     * @return Oriented chart or no value for a noncanonical sweep.
     */
    [[nodiscard]] static std::optional<BoxTrim> Read(const ContactFace& face) noexcept;
};

}

#endif
