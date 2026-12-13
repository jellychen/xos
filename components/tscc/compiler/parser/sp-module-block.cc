/**
 * @file sp-module-block.cc
 * @brief ModuleBlock recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ModuleBlock production.
 * @code
 * <ModuleBlock> ::= "{" <Statements> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ModuleBlock() {
    auto* node = Begin(K::MODULE_BLOCK);
    Expect(K::OPEN_BRACE_TOKEN);
    Statements(node, false);
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
