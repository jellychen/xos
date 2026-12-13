/**
 * @file sp-for-loop.cc
 * @brief ForLoop recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ForLoop production.
 * @code
 * <ForLoop> ::= <ForStatement>
 *     | <ForOfStatement>
 *     | <ForInStatement>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ForLoop() {
    auto* node = Begin(K::FOR_STATEMENT);
    ++index_;
    const bool awaited = At(K::AWAIT_KEYWORD);
    OptionalAwait(node);
    Expect(K::OPEN_PAREN_TOKEN);
    Initializer(node);

    if (At(K::IN_KEYWORD)) {
        if (awaited) {
            Error(1005);
            (void)node->Detach(0);
        }
        return ForInStatement(node);
    }
    if (awaited || At(K::OF_KEYWORD)) {
        return ForOfStatement(node);
    }
    return ForStatement(node);
}

}
