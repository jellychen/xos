/**
 * @file csg.h
 * @brief Csg for solid boolean operations.
 */

#ifndef TS_BOOLEAN_CSG_H
#define TS_BOOLEAN_CSG_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "constants.h"

#include <vector>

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

/**
 * @brief Computes a set as separately editable closed solids when a weld is singular.
 * @param a First closed manifold.
 * @param b Second closed manifold.
 * @param parts Replaced on success. Empty for an empty set. Never weld the entries together.
 * @param op Requested set operation.
 * @return False if the operands cannot be represented exactly by the supported partition.
 * @details On point or edge contact a union with empty interior intersection retains two
 * solids. A crossing XOR is partitioned into its two directed differences.
 */
[[nodiscard]] bool ComputeParts(
    const CsgPolygon&        a,
    const CsgPolygon&        b,
    std::vector<CsgPolygon>& parts,
    Boolean                  op = Boolean::UNION);

}

#endif
