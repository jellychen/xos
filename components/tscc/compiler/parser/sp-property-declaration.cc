/**
 * @file sp-property-declaration.cc
 * @brief PropertyDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The member name is attached. Read its annotation and the remaining field syntax.
 * @code
 * <PropertyDeclaration> ::= <Modifiers> <Name> <OptionalMark> <Annotation> <Default> <MemberEnd>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::PropertyDeclaration(Node* node) {
    const bool annotated = At(K::COLON_TOKEN);
    Annotation(node);

    /*
     * A field initializer establishes its own expression context.
     */
    const auto outer = flags_;
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext | Flags::kDisallowIn);
    node->has_initializer_ = At(K::EQUALS_TOKEN);
    Default(node);
    flags_ = outer;

    if (At(K::COMMA_TOKEN)) {
        if (index_ && tokens_[index_ - 1].kind_ == K::IDENTIFIER) {
            const auto& name = tokens_[index_ - 1];
            errors_.push_back({1434, name.start_, name.end_, name.byte_});
            pending_error_ = true;
        } else {
            Error(1005);
        }
    } else if (annotated && At(K::OPEN_PAREN_TOKEN) && !Peek().newline_) {
        Error(1441);
        ++index_;
    } else if (
        index_ && tokens_[index_ - 1].kind_ == K::VAR_KEYWORD && !Peek().newline_ &&
        Peek().kind_ >= K::IDENTIFIER) {
        const auto& name = tokens_[index_ - 1];
        errors_.push_back({1440, name.start_, name.end_, name.byte_});
        pending_error_ = true;
    } else if (
        annotated && !node->has_initializer_ && (At(K::STRING_LITERAL) || At(K::DOT_TOKEN)) &&
        !Peek().newline_) {
        Error(1442);
    } else if (At(K::AT_TOKEN) && !Peek().newline_) {
        Error(1436);
    } else if (
        index_ &&
        (tokens_[index_ - 1].kind_ == K::STATIC_KEYWORD ||
         tokens_[index_ - 1].kind_ == K::THIS_KEYWORD) &&
        !Peek().newline_ &&
        (Peek().kind_ >= K::IDENTIFIER || At(K::OPEN_BRACKET_TOKEN) || At(K::DOT_TOKEN))) {
        const auto& name = tokens_[index_ - 1];
        errors_.push_back({1434, name.start_, name.end_, name.byte_});
        pending_error_ = true;
    } else {
        MemberEnd();
    }
    return Finish(node);
}

}
