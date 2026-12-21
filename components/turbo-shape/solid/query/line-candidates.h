/**
 * @file line-candidates.h
 * @brief Orders local line solutions before interval reduction.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_LINE_CANDIDATES_H
#define TS_SOLID_QUERY_LINE_CANDIDATES_H

#include "line-hit.h"

#include <utility>
#include <vector>

namespace XOS::TS::Solid::Detail {

using LineRange = std::pair<LineHit, LineHit>;

/**
 * @brief Adds a single hit or range and combines overlapping solutions.
 * @param values Ordered solution scratch.
 * @param candidate Pair with equal endpoints for an isolated point.
 */
void AddLineCandidate(std::vector<LineRange>& values, LineRange candidate);

}

#endif
