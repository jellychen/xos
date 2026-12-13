/**
 * @file sp-block.cc
 * @brief Block recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Block production.
 * @code
 * <Block> ::= "{" <Statements> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Block() {
    auto* node = Begin(K::BLOCK);
    Expect(K::OPEN_BRACE_TOKEN);
    Statements(node, false);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
