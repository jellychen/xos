/**
 * @file solve-three.h
 * @brief Shares the three-equation SMLib factorization across surface queries.
 * @details Adapted from USD BRep SmMatrix. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_SOLVE_THREE_H
#define TS_SOLID_NURBS_SOLVE_THREE_H

#include "solve-small.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the scaled row pivots of SmMatrix to a fixed three-by-three system.
 * @param a Row-major coefficient matrix, factored locally.
 * @param rhs Right hand side.
 * @param adjusted Optional warning flag set when LU replaces a pivot below the tolerance.
 * @return Solution or no value on a missing equation or overflow.
 */
[[nodiscard]] inline std::optional<glm::dvec3>
SolveThree(std::array<glm::dvec3, 3> a, glm::dvec3 rhs, bool* adjusted = nullptr) noexcept {
    return SolveSmall<3>(a, rhs, adjusted);
}

}

#endif
