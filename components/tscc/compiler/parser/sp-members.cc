/**
 * @file sp-members.cc
 * @brief Members recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Members production.
 * @code
 * <Members> ::= <Member> <Members>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Members(Node* node) {
    if (!Take(K::OPEN_BRACE_TOKEN)) {
        Error(1005);
        return;
    }
    const bool signature =
        node->kind_ == K::TYPE_LITERAL || node->kind_ == K::INTERFACE_DECLARATION;
    const auto outerClass = class_members_;
    class_members_ |= !signature;
    while (!At(K::CLOSE_BRACE_TOKEN) && !At(K::END_OF_FILE)) {
        if (signature ? !TypeMemberStart() : !At(K::SEMICOLON_TOKEN) && !ClassMemberStart()) {
            if (At(K::UNKNOWN)) {
                CheckToken();
                pending_error_ = true;
            } else {
                Error(signature ? 1131 : 1068);
                if (StatementStart() && !At(K::OPEN_PAREN_TOKEN) && !At(K::CLOSE_PAREN_TOKEN)) {
                    break;
                }
            }
            ++index_;
            continue;
        }
        const auto before = index_;
        const auto outer  = flags_;
        auto*      member = Member(signature);
        flags_            = outer;
        if (tokens_[before].js_doc_) {
            if (flags_ & Flags::kJavaScriptFile) {
                Documentation documentation(*this, before, true);
                if (documentation.HasComment()) {
                    documentation.Apply(*member, node, true);
                    member->flags_ |= Flags::kHasJsDoc;
                }
            } else {
                member->flags_ |= Flags::kHasJsDoc;
            }
            if (tokens_[before].deprecated_) {
                member->flags_ |= Flags::kPossiblyDeprecated;
            }
        }
        Add(node, member);
        Progress(before);
    }
    class_members_ = outerClass;
    Expect(K::CLOSE_BRACE_TOKEN);
}

}
