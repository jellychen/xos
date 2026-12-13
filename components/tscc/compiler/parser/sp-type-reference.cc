/**
 * @file sp-type-reference.cc
 * @brief TypeReference recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeReference production.
 * @code
 * <TypeReference> ::= <Entity> <TypeArguments>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeReference() {
    auto* node = Begin(K::TYPE_REFERENCE);
    Add(node, Peek().kind_ < K::IDENTIFIER ? QualifiedName(Missing(1110)) : Entity());
    if (!Peek().newline_) {
        TypeArguments(node);
    }
    return Finish(node);
}

}
