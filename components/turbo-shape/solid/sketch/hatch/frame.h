/**
 * @file frame.h
 * @brief Maps hatch members to and from the profile plane.
 * @details C++20 adaptation of SolidCore planar hatching. See solid/NOTICE.
 */

#ifndef TS_SOLID_SKETCH_HATCH_FRAME_H
#define TS_SOLID_SKETCH_HATCH_FRAME_H

#include "bound.h"
#include "hatching.h"

#include <utility>

namespace XOS::TS::Solid::Detail::Hatch {

/**
 * @brief Normalizes a drawing direction and retains its squared norm for both projections.
 */
class Frame {
public:

    /**
     * @brief Builds a frame for a previously admitted family.
     * @param family Origin and tangent angle.
     * @throws Refusal If normalization loses a nonzero component.
     */
    explicit Frame(const HatchFamily& family);

    /**
     * @brief Projects a boundary point on both axes.
     * @param point World sketch coordinate.
     * @return Tangent and normal parameter bounds.
     * @throws Refusal If projection is unresolved.
     */
    [[nodiscard]] std::pair<Bound, Bound> Project(glm::dvec2 point) const;

    /**
     * @brief Returns the square of a radius in this parameter frame.
     * @param radius World radius.
     * @return Enclosed squared radius.
     * @throws Refusal On arithmetic failure.
     */
    [[nodiscard]] Bound RadiusSquared(double radius) const {
        return Bound::Product(radius, radius).Div(norm_);
    }

    /**
     * @brief Evaluates a point in world sketch coordinates.
     * @param offset Perpendicular member offset.
     * @param along Signed tangent parameter.
     * @return Finite drawing point.
     * @throws Refusal When the coordinate cap is exceeded.
     */
    [[nodiscard]] glm::dvec2 Point(double offset, double along) const;

    /**
     * @brief Emits a directed segment with strictly positive forward progress.
     * @param offset Perpendicular member offset.
     * @param first Start parameter.
     * @param last End parameter.
     * @return Ordered stroke endpoints.
     * @throws Refusal When output precision is insufficient.
     */
    [[nodiscard]] PlanarLine Stroke(double offset, double first, double last) const;

private:

    /**
     * @brief Family origin, normalized tangent and its squared magnitude.
     */
    glm::dvec2 origin_, tangent_;
    Bound      norm_;
};

/**
 * @brief Checks both drawing coordinates against the input and output cap.
 * @param p Point in millimetres.
 * @return True if finite and within the allowed box.
 */
[[nodiscard]] bool InRange(glm::dvec2 p) noexcept;

}

#endif
