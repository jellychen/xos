/**
 * @file constant-fold.h
 * @brief Conservative integer optimization over immutable input trees.
 */

#ifndef TSCC_OPT_CONSTANT_FOLD_H
#define TSCC_OPT_CONSTANT_FOLD_H

#include "../ast/ir-arena.h"

namespace XOS::TSCC {

/**
 * @brief Reuse unchanged trees and replace exact integer arithmetic with literals.
 * @param input Parsed source file that remains unchanged.
 * @param arena Program-owned output storage.
 * @return Optimized root with the original source ranges.
 */
[[nodiscard]] const Node* FoldConstants(const Node& input, Arena& arena);
}

#endif
