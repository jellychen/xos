/**
 * @file ball-form.h
 * @brief Describes the native one-face boundary of a placed sphere.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_BALL_FORM_H
#define TS_SOLID_TOPO_BALL_FORM_H

#include "boundary.h"
#include "solid/tessellation/render-mesh.h"

#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {
namespace Detail {

/**
 * @brief Keeps the generating sphere and its placement to revalidate the whole rational face.
 */
struct BallForm {
    /**
     * @brief Original center in model units.
     */
    glm::dvec3 center_;

    /**
     * @brief Original positive radius.
     */
    double radius_;

    /**
     * @brief Resolved placement axes with their scale and translation.
     */
    glm::dmat4 place_;

    /**
     * @brief Creates the weighted biquadratic sphere with unit parameter domains.
     * @return Owned patch or invalid surface on an unresolved axis or pole.
     */
    [[nodiscard]] Surface Patch() const;

    /**
     * @brief Recovers a spherical support when the placement preserves radii up to scale.
     * @return Exact analytic tag or no tag for an ellipsoid.
     */
    [[nodiscard]] std::optional<AxialForm> Support() const noexcept;

    /**
     * @brief Checks regular placement and canonical seam incidence including both singular ends.
     * @param shell Candidate boundary with its own geometry tables.
     * @return True only for a valid two-pole boundary.
     */
    [[nodiscard]] bool Closed(const Boundary& shell) const;

    /**
     * @brief Evaluates the full sphere in its placed coordinate system for rendering.
     * @param tolerance Positive chord and packing budget in model units.
     * @param origin Local origin for packed vertices.
     * @return Outward welded mesh or a diagnostic without partial geometry.
     */
    [[nodiscard]] RenderMesh Mesh(double tolerance, const glm::dvec3& origin) const;
};

}

}

#endif
