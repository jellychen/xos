/**
 * @file sp-empty-statement.cc
 * @brief Predictive EmptyStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the EmptyStatement production after checking its leading token.
 * @code
 * <EmptyStatement> ::= ";"
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::EmptyStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::EMPTY_STATEMENT);
    ++parser.index_;

    return parser.Finish(node);
}

}
