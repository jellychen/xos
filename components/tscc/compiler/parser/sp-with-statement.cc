/**
 * @file sp-with-statement.cc
 * @brief Predictive WithStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the WithStatement production after checking its leading token.
 * @code
 * <WithStatement> ::= "with" "(" <Expression> ")" <Statement>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::WithStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::WITH_STATEMENT);
    ++parser.index_;

    parser.Expect(Kind::OPEN_PAREN_TOKEN);
    parser.Add(node, parser.Expression());
    parser.Expect(Kind::CLOSE_PAREN_TOKEN);
    const auto outer = parser.flags_;
    parser.flags_ |= Flags::kInWithStatement;
    parser.Add(node, parser.Statement());
    parser.flags_ = outer;
    return parser.Finish(node);
}

}
