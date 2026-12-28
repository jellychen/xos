/**
 * @file display-rules.h
 * @brief Shares display tolerance and curvature rules between edge and face planning.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_DISPLAY_RULES_H
#define TS_SOLID_TESSELLATION_DISPLAY_RULES_H

#include "tess-plan.h"

namespace XOS::TS::Solid {

class Body;

namespace Detail {
/**
 * @brief Chord and facet settings normalized once for the whole native boundary.
 */
struct DisplayRules {
    /**
     * @brief World chord tolerance, angular limit and body-wide maximum side.
     */
    double chord_, angle_, side_;

    /**
     * @brief Checks the turn only where its sag is significant.
     * @param radians Angular change.
     * @param sag Chordal deviation.
     * @return True when the facet angle requires subdivision.
     */
    [[nodiscard]] bool Exceeds(double radians, double sag) const noexcept {
        return sag > chord_ * 1.e-3 && radians > angle_;
    }
};

/**
 * @brief Chooses face sizes and computes a single ordered set of samples per shared edge.
 * @param body Immutable solid.
 * @param rules Normalized chord and angle, updated with the body's side limit.
 * @param plan Plan with native parameter charts in face order.
 * @param stations Normalized spatial curve parameters in increasing order per edge.
 * @param sizes Maximum side lengths for each face.
 * @return True when all shared edge samples can be evaluated within the budget.
 */
[[nodiscard]] bool DisplayEdges(
    const Body&                       body,
    DisplayRules&                     rules,
    TessPlan&                         plan,
    std::vector<std::vector<double>>& stations,
    std::vector<double>&              sizes);

/**
 * @brief Triangulates a four-sided parameter box on the shared boundary samples.
 * @param support Original parameter surface.
 * @param rules Body tolerance rules.
 * @param side Maximum side length for this face.
 * @param face Boundary coordinates and output face connectivity.
 * @return True if the grid and its four boundary strips are regular.
 */
[[nodiscard]] bool
DisplayGrid(const Surface& support, const DisplayRules& rules, double side, FacePlan& face);

/**
 * @brief Triangulates a two-pole rational chart using its one shared meridian.
 * @param support Original sphere or affinely transformed sphere chart.
 * @param rules Body tolerance rules.
 * @param side Maximum side length for this face.
 * @param face Boundary coordinates and output face connectivity.
 * @return True if both pole fans and the seam use the original edge nodes.
 */
[[nodiscard]] bool
DisplayBall(const Surface& support, const DisplayRules& rules, double side, FacePlan& face);

/**
 * @brief Refines shared interior sides and improves local facet normals.
 * @param support Active native chart.
 * @param chord Normal deviation tolerance.
 * @param poles True for a sphere chart with collapsed U at both ends.
 * @param face Ordered initial mesh with fixed edge prefix.
 * @return True if refinement completed without exceeding the display budget.
 */
[[nodiscard]] bool RefineDisplay(const Surface& support, double chord, bool poles, FacePlan& face);

/**
 * @brief Checks the whole evaluated model with coincident edge samples welded.
 * @param plan Complete candidate with oriented triangles.
 * @param chord Allowed disagreement at the shared boundary.
 * @return True only for an embedded closed mesh with valid lifts.
 */
[[nodiscard]] bool CheckDisplay(const TessPlan& plan, double chord);
}

}

#endif
