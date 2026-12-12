/**
 * @file curve-operation.h
 * @brief Curve-preserving winding classification of path intersections.
 */

#ifndef XOS_PICASSO_GEOMETRY_CURVE_OPERATION_H
#define XOS_PICASSO_GEOMETRY_CURVE_OPERATION_H

#include "path-operation.h"

#include <optional>

namespace XOS::Picasso::Detail {

/**
 * @brief Split curves at crossings and reconnect the active directed pieces.
 * @param first First filled path.
 * @param second Second filled path.
 * @param operation Set predicate.
 * @param firstRule First winding rule.
 * @param secondRule Second winding rule.
 * @return Closed contours or no value for unresolved overlap or excessive subdivision.
 * @throws std::bad_alloc If working storage cannot grow.
 */
[[nodiscard]] std::optional<Path> CombineCurves(
    const Path&   first,
    const Path&   second,
    PathOperation operation,
    FillRule      firstRule,
    FillRule      secondRule);

}

#endif
