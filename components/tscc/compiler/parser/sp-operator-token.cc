/**
 * @file sp-operator-token.cc
 * @brief OperatorToken recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Retain the complete source range of a combined operator.
 * @param operatorKind Combined operator category.
 * @param width Number of adjacent tokens in the operator.
 * @return Arena-owned subtree.
 */
Node* Parser::OperatorToken(K operatorKind, size_t width) {
    auto* operation  = Begin(operatorKind);
    operation->text_ = View(Peek().text_.data(), width == 1 ? Peek().text_.size() : width);
    index_ += width;
    return Finish(operation);
}

}
