/**
 * @file sections.h
 * @brief Computes the one-sided limits of planar shells on oriented supports.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_SECTIONS_H
#define TS_SOLID_BOOLEAN_SECTIONS_H

#include "overlay.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Per-plane working set for intersections of closed straight-edged shells.
 */
class Sections {
public:

    /**
     * @brief Intersects both operands with one oriented plane and classifies the output boundary.
     * @param a Left operand.
     * @param b Right operand.
     * @param op Boolean selection.
     * @param plane Orthonormal drawing frame for this support.
     * @param epsilon Absolute resolution.
     * @param points Global vertex table shared by all support planes.
     * @param faces Accumulated output, discarded on failure.
     * @return True on a regular section, including a support with no surviving material.
     */
    [[nodiscard]] bool Evaluate(
        const Body&              a,
        const Body&              b,
        BoolOp                   op,
        const PlaneForm&         plane,
        double                   epsilon,
        std::vector<glm::dvec3>& points,
        std::vector<PlanarFace>& faces);

private:

    /**
     * @brief Inserts directed limiting intervals of one operand.
     * @param body Source shell.
     * @param mask Back bit of the operand, the next bit is its front.
     * @return False for an ambiguous interval or unbalanced crossing sequence.
     */
    [[nodiscard]] bool Slice(const Body& body, unsigned mask);

    /**
     * @brief Support and classification data shared by all faces on this slice.
     */
    PlaneForm           plane_;
    glm::dvec3          normal_{};
    double              epsilon_ = 0.;
    std::vector<double> distances_;

    /**
     * @brief Cached intersection nodes by edge and ordered events on the current face.
     */
    std::vector<unsigned>                      nodes_;
    std::vector<std::pair<double, glm::uvec2>> events_;

    /**
     * @brief Local arrangement and candidate faces before world-space indexing.
     */
    Overlay                 overlay_;
    std::vector<PlanarFace> local_;
};

}

#endif
