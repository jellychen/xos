/**
 * @file sp-continue-statement.cc
 * @brief ContinueStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ContinueStatement production.
 * @code
 * <ContinueStatement> ::= "continue" <OptionalLabel> <Semi>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ContinueStatement() {
    auto* node = Begin(K::CONTINUE_STATEMENT);
    ++index_;
    if (!Peek().newline_) {
        OptionalLabel(node);
    }
    Semi();
    return Finish(node);
}

}
