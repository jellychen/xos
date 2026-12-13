/**
 * @file sp-named-tuple-member.cc
 * @brief NamedTupleMember recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NamedTupleMember production.
 * @code
 * <NamedTupleMember> ::= <Rest> <Identifier> <OptionalMark> ":" <Type>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NamedTupleMember() {
    auto* node = Begin(K::NAMED_TUPLE_MEMBER);
    if (Peek().js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
    }
    Rest(node);
    Add(node, Name());
    OptionalMark(node);
    Expect(K::COLON_TOKEN);
    auto* type = At(K::DOT_DOT_DOT_TOKEN) ? RestType() : Type();
    Add(node, At(K::QUESTION_TOKEN) ? OptionalType(type) : type);
    return Finish(node);
}

}
