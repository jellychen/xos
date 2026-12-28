/**
 * @file float64-lowering.h
 * @brief Lower typed binary64 arithmetic before passing a graph to a backend.
 */

#ifndef PARALLIX_CORE_IR_FLOAT64_LOWERING_H
#define PARALLIX_CORE_IR_FLOAT64_LOWERING_H

#include "node.h"
#include "value.h"

#include <span>

namespace XOS::Parallix::Detail {

/**
 * @brief Lower a group of pure operations belonging to one lexical region.
 * @param nodes Original typed graph.
 * @param calls Arithmetic calls in execution order.
 * @param remap New graph values keyed by original instruction index.
 * @param last Final consumer of each word in the original program.
 * @param base First private word after all user allocations.
 * @throws std::logic_error For malformed operations or unsupported storage requirements.
 */
void LowerBinary64(
    std::span<const Node>        nodes,
    std::span<const std::size_t> calls,
    std::span<Value>             remap,
    std::span<const std::size_t> last,
    std::size_t                  base);

}  // namespace XOS::Parallix::Detail

#endif
