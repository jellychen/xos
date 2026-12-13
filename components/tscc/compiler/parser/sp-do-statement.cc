/**
 * @file sp-do-statement.cc
 * @brief Predictive DoStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the DoStatement production after checking its leading token.
 * @code
 * <DoStatement> ::= "do" <Statement> "while" "(" <Expression> ")" <OptionalSemi>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::DoStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::DO_STATEMENT);
    ++parser.index_;

    parser.Add(node, parser.Statement());
    parser.Expect(Kind::WHILE_KEYWORD);
    parser.Expect(Kind::OPEN_PAREN_TOKEN);
    parser.Add(node, parser.Expression());
    parser.Expect(Kind::CLOSE_PAREN_TOKEN);
    parser.OptionalSemi();
    return parser.Finish(node);
}

}
