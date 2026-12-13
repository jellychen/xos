/**
 * @file sp-try-statement.cc
 * @brief TryStatement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TryStatement production.
 * @code
 * <TryStatement> ::= "try" <Block> <OptionalCatch> <OptionalFinally>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TryStatement() {
    auto* node = Begin(K::TRY_STATEMENT);
    if (Take(K::TRY_KEYWORD)) {
        Add(node, Block());
    } else {
        Error(1005);
        Add(node, Finish(Begin(K::BLOCK)));
    }
    if (!At(K::CATCH_KEYWORD) && !At(K::FINALLY_KEYWORD)) {
        Error(1472);
        Add(node, Finish(Begin(K::BLOCK)));
    }
    OptionalCatch(node);
    OptionalFinally(node);
    return Finish(node);
}

}
