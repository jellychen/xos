/**
 * @file sp-enum-member.cc
 * @brief EnumMember recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the EnumMember production.
 * @code
 * <EnumMember> ::= <Name> <Default>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::EnumMember() {
    auto* node = Begin(K::ENUM_MEMBER);
    if (Peek().js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
    }
    Add(node, Name());
    Default(node);
    return Finish(node);
}

}
