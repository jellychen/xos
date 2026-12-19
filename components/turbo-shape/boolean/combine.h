/**
 * @file combine.h
 * @brief Internal polygon clipping shared by solid and editable surface operations.
 */

#ifndef TS_BOOLEAN_COMBINE_H
#define TS_BOOLEAN_COMBINE_H

#include "boundary.h"
#include "constants.h"
#include "face-origin.h"

#include <memory>

namespace XOS::TS::Detail {

/**
 * @brief Clips two validated nonempty solids, optionally recording the owner of each result loop.
 * @param a First indexed boundary, borrowed for the duration of clipping.
 * @param b Second indexed boundary in the same coordinate system.
 * @param op Ordered set operation.
 * @param origins Optional scratch array in output order. Input slots are zero and one.
 * @return Immutable boundary, possibly empty after subtraction or intersection.
 * @throws std::domain_error If the clipping contours cannot form a closed boundary.
 * @throws std::length_error If index capacity would be exceeded.
 */
[[nodiscard]] std::shared_ptr<const Boundary> CombineBoundaries(
    const Boundary&             a,
    const Boundary&             b,
    Boolean                     op,
    std::vector<BooleanOrigin>* origins);

}

#endif
