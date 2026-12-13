/**
 * @file sp-case-block.cc
 * @brief CaseBlock recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the CaseBlock production.
 * @code
 * <CaseBlock> ::= "{" <Clauses> "}"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::CaseBlock() {
    auto* node = Begin(K::CASE_BLOCK);
    Expect(K::OPEN_BRACE_TOKEN);
    Clauses(node);
    if (!At(K::END_OF_FILE) && !At(K::CLOSE_BRACE_TOKEN)) {
        Error(1130);
    }
    Expect(K::CLOSE_BRACE_TOKEN);
    return Finish(node);
}

}
