/**
 * @file optimize.h
 * @brief Define the target-independent IR optimization pipeline.
 */

#ifndef PARALLIX_CORE_IR_OPT_OPTIMIZE_H
#define PARALLIX_CORE_IR_OPT_OPTIMIZE_H

#include "../node.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Simplify exact scalar arithmetic and share live expressions after differentiation.
 * @param nodes Verified ordered instructions, compacted in place.
 * @throws std::bad_alloc If temporary indexing storage cannot be allocated.
 */
void Optimize(std::vector<Node>& nodes);

}  // namespace XOS::Parallix::Detail

#endif
