/**
 * @file csg.h
 * @brief Csg for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CSG_H
#define TS_BOOLEAN_CSG_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "constants.h"

namespace XOS::TS {

class CsgPolygon;

/**
 * @brief Evaluates an oriented solid set operation and checks the output halfedge cycles.
 * @param a First closed, consistently oriented solid.
 * @param b Second closed, consistently oriented solid.
 * @param result Destination, which may alias either input. Failure leaves it unchanged.
 * @param op Set operation, with the order of the arguments used for directed difference.
 * @return True for a valid boundary including the empty set. False on invalid input,
 *         unresolved support edges, an open fan or an unrepresentable intersection.
 */
[[nodiscard]] bool
Compute(CsgPolygon* a, CsgPolygon* b, CsgPolygon* result, Boolean op = Boolean::UNION);

}

#endif
