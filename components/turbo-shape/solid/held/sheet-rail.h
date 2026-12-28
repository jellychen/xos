/**
 * @file sheet-rail.h
 * @brief Prepares the trajectory coordinates shared by a run of swept walls.
 */

#ifndef TS_SOLID_HELD_SHEET_RAIL_H
#define TS_SOLID_HELD_SHEET_RAIL_H

#include "solid/surface/surface.h"

#include <glm/mat3x3.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief One trajectory expressed in the initial tangent frame.
 */
struct SheetRail {
    /**
     * @brief Local rational path, its inverse orientation and station displacement.
     */
    std::vector<glm::dvec4> local_;
    glm::dmat3              to_{1.}, from_{1.};
    glm::dvec3              offset_{};

    /**
     * @brief Uses the tangent of the translated curve, as in CreateCurveSweep.
     * @param path Clamped trajectory.
     * @param start Start of the entire path in world coordinates.
     * @return True for a regular starting tangent and finite coordinates.
     */
    [[nodiscard]] bool Prepare(const Curve& path, glm::dvec3 start);

    /**
     * @brief Sweeps one profile in the prepared trajectory frame.
     * @param profile One source span in the sketch plane.
     * @param origin First point of its source chain.
     * @param knots Native path knots.
     * @param follow Put the path in U for the ruled follow branch.
     * @return One tensor in world coordinates or an empty handle.
     */
    [[nodiscard]] Surface
    Wall(const Curve& profile, glm::dvec3 origin, const Basis& knots, bool follow) const;
};

}

#endif
