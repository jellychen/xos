/**
 * @file variable-arc.h
 * @brief Computes the cubic nonrational section of a variable-radius rolling band.
 * @details Adapted from SMLib SmBSplineCurve::ApproximateArc. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_ARC_H
#define TS_SOLID_BLEND_VARIABLE_ARC_H

#include "solid/curve/curve.h"

#include <span>

namespace XOS::TS::Solid::Detail {

struct VariableStation;

/**
 * @brief Accumulates the common cubic section size for one per-edge law sequence.
 * @details One pass over the radial gaps suffices before fitting. Identical planar frames
 * need only one sample per support pair.
 */
class VariableSections {
public:

    /**
     * @brief Measures a noncollapsed section in its oriented normal plane.
     * @param first Vector from the center to the first rail.
     * @param last Vector from the center to the other rail.
     * @return False on a singular or nonfinite frame. The previous size is preserved.
     */
    [[nodiscard]] bool Include(glm::dvec3 first, glm::dvec3 last) noexcept;

    /**
     * @brief Accumulates independent rail contacts, including extrapolated stations.
     * @param trace Balanced orthogonal trace. Include the support frame first.
     * @return False for an invalid noncollapsed frame.
     */
    [[nodiscard]] bool IncludeContacts(std::span<const VariableStation> trace) noexcept;

    /**
     * @brief Compares required section sizes after the first fitting pass.
     * @param other Family on the neighboring support.
     * @return True if the two families require the same number of poles.
     */
    [[nodiscard]] bool Compatible(const VariableSections& other) const noexcept {
        return index_ == other.index_;
    }

    /**
     * @brief Fits the circular arc before the rail endpoint correction.
     * @param center Center of the rolling section in model space.
     * @param first Vector from the center to the starting contact.
     * @param last Vector from the center to the ending contact.
     * @return Independent fit for an empty family, otherwise a fit with the common minimum size.
     */
    [[nodiscard]] std::optional<Curve> Contact(glm::dvec3 center, glm::dvec3 first, glm::dvec3 last)
        const;

    /**
     * @brief Fits a section in the common space without altering its requested sweep.
     * @param center Center of the circular section.
     * @param x Start direction.
     * @param y Start tangent.
     * @param angle Sweep in degrees.
     * @param radius Section radius.
     * @return Cubic arc or no curve for an empty sequence or invalid frame.
     */
    [[nodiscard]] std::optional<Curve>
    Profile(glm::dvec3 center, glm::dvec3 x, glm::dvec3 y, double angle, double radius) const;

private:

    /**
     * @brief Highest control index across noncollapsed sections.
     */
    unsigned index_ = 0;
};

/**
 * @brief Fits a circular section using the executive's shared or per-edge radial tolerance.
 * @param center Section center on the offset intersection.
 * @param x Unit start radius.
 * @param y Unit tangent at the start.
 * @param angle Positive sweep up to a half turn in degrees.
 * @param radius Section radius.
 * @param perEdge Select the 0.1 percent per-edge generator instead of the shared 0.05 percent.
 * @return Clamped cubic section with prescribed endpoints and tangents, or no value.
 */
[[nodiscard]] std::optional<Curve> VariableArc(
    glm::dvec3 center,
    glm::dvec3 x,
    glm::dvec3 y,
    double     angle,
    double     radius,
    bool       perEdge = false);

}

#endif
