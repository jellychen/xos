/**
 * @file sp-break-statement.cc
 * @brief BreakStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the BreakStatement production.
 * @code
 * <BreakStatement> ::= "break" <OptionalLabel> <Semi>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::BreakStatement() {
    auto* node = Begin(K::BREAK_STATEMENT);
    ++index_;
    if (!Peek().newline_) {
        OptionalLabel(node);
    }
    Semi();
    return Finish(node);
}

}
