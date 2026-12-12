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
 * @brief Combines implicitly closed interiors using the curve intersection graph.
 * @param first First operand in path units.
 * @param second Second operand in the same coordinate system.
 * @param operation Set operation to apply.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @return Normalized geometry or no value if the intersection graph cannot be resolved.
 * @throws std::bad_alloc If temporary storage cannot be allocated.
 */
[[nodiscard]] std::optional<Path> TryCombinePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule  = FillRule::PATH,
    FillRule      secondRule = FillRule::PATH);

/**
 * @brief Split repeated junctions into separate contours using the native solver.
 * @param first First operand in path units.
 * @param second Second operand in the same coordinate system.
 * @param operation Set operation to apply.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @return Normalized geometry or no value if the intersection graph cannot be resolved.
 * @throws std::bad_alloc If temporary storage cannot be allocated.
 */
[[nodiscard]] std::optional<Path> TryCombineSimplePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule  = FillRule::PATH,
    FillRule      secondRule = FillRule::PATH);

/**
 * @brief Combines implicitly closed interiors using the curve intersection graph.
 * @param first First operand in path units.
 * @param second Second operand in the same coordinate system.
 * @param operation Set operation to apply.
 * @param firstRule Interior rule for the first operand.
 * @param secondRule Interior rule for the second operand.
 * @param tolerance Legacy argument validated for compatibility. No polygon fallback is applied.
 * @return Combined contours with the output fill rule.
 * @throws std::invalid_argument If tolerance is nonfinite or less than 1/65536.
 * @throws std::runtime_error If the intersection graph cannot be resolved.
 */
[[nodiscard]] Path CombinePaths(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule  = FillRule::PATH,
    FillRule      secondRule = FillRule::PATH,
    double        tolerance  = 0.1);

}

#endif
