/**
 * @file path-operation.h
 * @brief Set operations on filled path interiors.
 */

#ifndef XOS_PICASSO_GEOMETRY_PATH_OPERATION_H
#define XOS_PICASSO_GEOMETRY_PATH_OPERATION_H

#include "fill-rule.h"
#include "path.h"

namespace XOS::Picasso {

/**
 * @brief Selects the accepted parts of two path interiors.
 */
enum class PathOperation {
    /**
     * @brief Preserve either interior.
     */
    UNION,

    /**
     * @brief Preserve the shared interior.
     */
    INTERSECTION,

    /**
     * @brief Preserve the first interior outside the second.
     */
    DIFFERENCE,

    /**
     * @brief Preserve points that belong to exactly one interior.
     */
    XOR,

    /**
     * @brief Preserve the second interior outside the first.
     */
    REVERSE_DIFFERENCE,
};

/**
 * @brief Combines implicitly closed interiors into a winding-fill path.
 * @param first First operand in path units.
 * @param second Second operand in the same coordinate system.
 * @param operation Set operation to apply.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @param tolerance Maximum control deviation when flattening cubics, in path units.
 * @return Closed exterior and hole contours for winding fill or stroking.
 * @throws std::invalid_argument If tolerance is nonfinite or less than 1/65536.
 * @throws std::length_error If a curve exceeds the geometry evaluator's subdivision limit.
 */
[[nodiscard]] Path CombinePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule  = FillRule::WINDING,
    FillRule      secondRule = FillRule::WINDING,
    double        tolerance  = 0.1);

}

#endif
