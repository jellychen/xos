/**
 * @file drop-frame.h
 * @brief Reconstructs the sided data needed to advance a projected span.
 */

#ifndef TS_SOLID_QUERY_DROP_FRAME_H
#define TS_SOLID_QUERY_DROP_FRAME_H

#include "drop-jet.h"
#include "solid/surface/tensor-evaluator.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief One regular projection with incoming properties and outgoing derivatives.
 */
struct DropFrame {
    /**
     * @brief Position and forward UV velocity for Taylor prediction.
     */
    DropJet start_;

    /**
     * @brief Support derivatives on the outgoing side of each knot.
     */
    SurfaceJet surface_;

    /**
     * @brief Point and normal on the side used to project the spatial tangent.
     */
    glm::dvec3 point_, normal_;

    /**
     * @brief Lower-interval selection for the upcoming step.
     */
    glm::bvec2 lower_;

    /**
     * @brief Computes the regular unit normal from sided derivatives.
     * @param jet Support geometry on the requested side.
     * @return Unit vector or no value when the tangents cannot define a plane.
     */
    [[nodiscard]] static std::optional<glm::dvec3> RegularNormal(const SurfaceJet& jet) noexcept;

    /**
     * @brief Projects a fresh start or promotes a regular endpoint to a span start.
     * @param patch Borrowed support evaluator.
     * @param parameter Spatial curve parameter.
     * @param uv Previously solved point in the support domain.
     * @param point Curve position evaluated on the incoming side for a carried endpoint.
     * @param tangent Forward curve tangent evaluated on the same side as the position.
     * @param carried True for an accepted endpoint, false for a fresh start.
     * @return Sided properties or no value when singularity recovery is required.
     */
    [[nodiscard]] static std::optional<DropFrame> Project(
        TensorEvaluator& patch,
        double           parameter,
        glm::dvec2       uv,
        glm::dvec3       point,
        glm::dvec3       tangent,
        bool             carried) noexcept;

    /**
     * @brief Aligns both velocities when a projected span follows a domain boundary.
     * @param start First endpoint.
     * @param end Second endpoint.
     * @param low Lower domain corner.
     * @param high Upper domain corner.
     * @param tolerance Per-axis proximity to a common boundary.
     * @return Whether a velocity component was constrained.
     */
    static bool Align(
        DropJet&   start,
        DropJet&   end,
        glm::dvec2 low,
        glm::dvec2 high,
        glm::dvec2 tolerance) noexcept;
};

}

#endif
