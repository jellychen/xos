/**
 * @file expression-pass.h
 * @brief Compact frozen scalar instructions before backend compilation.
 */

#ifndef PARALLIX_CORE_IR_OPT_EXPRESSION_PASS_H
#define PARALLIX_CORE_IR_OPT_EXPRESSION_PASS_H

#include "../node.h"

#include <span>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Remove dead and repeated pure expressions without changing observable evaluation order.
 * @param nodes Balanced instructions after differentiation and math expansion.
 * @param live Scratch flags reused after counting consumers.
 * @param remap Graph-sized scratch indices reused after copy propagation.
 * @param candidates Power-of-two scratch table for candidate lookup.
 * @throws std::bad_alloc If the temporary index tables cannot be allocated.
 */
void CompactExpressions(
    std::vector<Node>&      nodes,
    std::span<std::uint8_t> live,
    std::span<std::size_t>  remap,
    std::span<std::size_t>  candidates);

}  // namespace XOS::Parallix::Detail

#endif
