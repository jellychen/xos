/**
 * @file sp-while-statement.cc
 * @brief Predictive WhileStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the WhileStatement production after checking its leading token.
 * @code
 * <WhileStatement> ::= "while" "(" <Expression> ")" <Statement>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::WhileStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::WHILE_STATEMENT);
    ++parser.index_;

    parser.Expect(Kind::OPEN_PAREN_TOKEN);
    parser.Add(node, parser.Expression());
    parser.Expect(Kind::CLOSE_PAREN_TOKEN);
    parser.Add(node, parser.Statement());
    return parser.Finish(node);
}

}
