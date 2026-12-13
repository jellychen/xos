/**
 * @file sp-variable-declaration-list.cc
 * @brief VariableDeclarationList recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the VariableDeclarationList production.
 * @code
 * <VariableDeclarationList> ::= <VariableKeyword> <Variables>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::VariableDeclarationList() {
    auto* node = Begin(K::VARIABLE_DECLARATION_LIST);
    VariableKeyword(node);
    Variables(node);
    if (jsx_ && At(K::END_OF_FILE) && Peek().conflict_) {
        node->end_   = Peek().end_;
        node->limit_ = node->last_ = Peek().byte_;
        pending_error_             = true;
        return Complete(node);
    }
    return Finish(node);
}

}
