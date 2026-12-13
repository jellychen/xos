/**
 * @file sp-jump.cc
 * @brief Jump recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Jump production.
 * @code
 * <Jump> ::= <ReturnStatement>
 *     | <ThrowStatement>
 *     | <ContinueStatement>
 *     | <BreakStatement>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Jump() {
    if (At(K::RETURN_KEYWORD)) {
        return ReturnStatement();
    }
    return At(K::BREAK_KEYWORD) ? BreakStatement() : ContinueStatement();
}

}
