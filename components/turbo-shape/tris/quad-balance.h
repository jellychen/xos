/**
 * @file quad-balance.h
 * @brief Verifies that fitting does not degrade the quality of an existing layout.
 */

#ifndef TS_TRIS_QUAD_BALANCE_H
#define TS_TRIS_QUAD_BALANCE_H

#include "quad-audit.h"

namespace XOS::TS::Detail::Grid {
/**
 * @brief Measures the same quad graph before and after a placement change.
 */
struct LayoutQuality {
    /**
     * @brief Directional bending, squared corner angle error and projected area variation.
     */
    double bend_ = 0, skew_ = 0, projected_cv_ = 0;

    /**
     * @brief Edge variation, split area variation, worst aspect and signed corner sine.
     */
    QuadReport cells_;

    /**
     * @brief Records the original limits at mesh precision.
     * @param mesh A closed layout with four corners per face.
     * @param report Audit of the original layout.
     */
    LayoutQuality(const Soup& mesh, const QuadReport& report);

    /**
     * @brief Compares every measured bound individually.
     * @param mesh Layout with new coordinates.
     * @param report Quality of the proposed placement.
     * @return Whether all bounds are maintained within floating-point roundoff.
     */
    [[nodiscard]] bool Allows(const Soup& mesh, const QuadReport& report) const;
};

/**
 * @brief Compares completed layouts on an unstructured periodic input.
 * @param original Unreduced triangles.
 * @param source Projection tree for shape checks.
 * @param seed Previously accepted output.
 * @param before Audit of the seed.
 * @param result Proposed regular output.
 * @param after Audit of the regular grid.
 * @return Whether the grid removes poles without losing shape or cell quality.
 */
[[nodiscard]] bool PreferCover(
    const Field&             original,
    const TriangleProjector& source,
    const Soup&              seed,
    const QuadReport&        before,
    const Soup&              result,
    const QuadReport&        after);

/**
 * @brief Evens out cell area and angles through displacements along local tangent planes.
 * @param mesh Independent candidate with fixed face stream.
 * @param floor Original corner sine to preserve.
 * @param passes Number of relaxation steps.
 * @return Whether the candidate can be submitted to the final audit.
 */
[[nodiscard]] bool BalanceLayout(Soup& mesh, double floor, unsigned passes);
}

#endif
