/**
 * @file sp-throw-statement.cc
 * @brief Predictive ThrowStatement recognizer generated from typescript.bnf.
 */

#include "sp-recognizer.h"
#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ThrowStatement production after checking its leading token.
 * @code
 * <ThrowStatement> ::= "throw" <Expression> <Semi>
 * @endcode
 * @param parser Shared cursor, node arena and diagnostic sink.
 * @return Detached syntax subtree owned by the program.
 */
Node* Recognizer::ThrowStatement(Parser& parser) {
    /*
     * Preserve the leading terminal's position before consuming it.
     */
    auto* node = parser.Begin(Kind::THROW_STATEMENT);
    ++parser.index_;

    if (parser.Peek().newline_) {
        auto* missing   = parser.Begin(Kind::IDENTIFIER);
        missing->start_ = missing->end_ = missing->pos_;
        missing->last_ = missing->limit_ = missing->first_;
        parser.Add(node, missing);
    } else {
        parser.Add(node, parser.Expression());
    }
    parser.Semi();
    return parser.Finish(node);
}

}
