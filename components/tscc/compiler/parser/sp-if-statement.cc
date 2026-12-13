/**
 * @file sp-if-statement.cc
 * @brief Predictive IfStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the IfStatement production after checking its leading token.
 * @code
 * <IfStatement> ::= "if" "(" <Expression> ")" <Statement> <Else>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::IfStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::IF_STATEMENT);
    ++parser.index_;

    parser.Expect(Kind::OPEN_PAREN_TOKEN);
    parser.Add(node, parser.Expression());
    parser.Expect(Kind::CLOSE_PAREN_TOKEN);
    parser.Add(node, parser.Statement());
    parser.Else(node);
    return parser.Finish(node);
}

}
