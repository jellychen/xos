/**
 * @file sp-chain.cc
 * @brief Chain recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Carry optional chaining across contiguous access and call nodes.
 * @param kind Selected syntax category.
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::Chain(K kind, Node* left) {
    auto* node = Wrap(kind, left);
    if (left->kind_ == K::NON_NULL_EXPRESSION && !At(K::QUESTION_DOT_TOKEN)) {
        auto* operand = left;
        while (operand->kind_ == K::NON_NULL_EXPRESSION) {
            operand = operand->Children().front();
        }
        if (operand->flags_ & Flags::kOptionalChain) {
            for (auto* current = left; current != operand; current = current->Children().front()) {
                current->flags_ |= Flags::kOptionalChain;
            }
        }
    }
    if (At(K::QUESTION_DOT_TOKEN)) {
        Add(node, Leaf());
        node->flags_ |= Flags::kOptionalChain;
    } else {
        node->flags_ |= left->flags_ & Flags::kOptionalChain;
    }
    return node;
}

}
