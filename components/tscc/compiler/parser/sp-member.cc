/**
 * @file sp-member.cc
 * @brief Member recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "../lexical/lex-spelling.h"
#include "../lexical/lex-cursor.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Member production.
 * @code
 * <Member> ::= <MethodSignature>
 *     | <MethodDeclaration>
 *     | <PropertySignature>
 *     | <PropertyDeclaration>
 *     | <ClassStaticBlockDeclaration>
 *     | <Constructor>
 *     | <GetAccessor>
 *     | <SetAccessor>
 *     | <CallSignature>
 *     | <ConstructSignature>
 *     | <IndexSignature>
 *     | <SemicolonClassElement>
 * @endcode
 * @param signature True for interface and type literal members.
 * @return Arena-owned subtree.
 */
Node* Parser::Member(bool signature) {
    if (At(K::SEMICOLON_TOKEN)) {
        return SemicolonClassElement();
    }

    auto* node = Begin(signature ? K::PROPERTY_SIGNATURE : K::PROPERTY_DECLARATION);
    while ((At(K::CONST_KEYWORD) || At(K::IN_KEYWORD) || At(K::OUT_KEYWORD)) && !Peek(1).newline_ &&
           Peek(1).kind_ >= K::IDENTIFIER) {
        Add(node, Leaf());
    }
    Modifiers(node);
    if (At(K::STATIC_KEYWORD) && Peek(1).kind_ == K::OPEN_BRACE_TOKEN) {
        return ClassStaticBlockDeclaration(node);
    }
    for (auto* modifier : node->Children()) {
        if (modifier->kind_ == K::DECLARE_KEYWORD && !At(K::CONSTRUCTOR_KEYWORD) &&
            !At(K::GET_KEYWORD) && !At(K::SET_KEYWORD)) {
            flags_ |= Flags::kAmbient;
            node->flags_ |= Flags::kAmbient;
            for (auto* prefix : node->Children()) {
                prefix->flags_ |= Flags::kAmbient;
            }
            break;
        }
    }
    if (At(K::CONST_KEYWORD) && !Peek(1).newline_ && Peek(1).kind_ >= K::IDENTIFIER) {
        Add(node, Leaf());
    }
    const bool constructor =
        At(K::CONSTRUCTOR_KEYWORD) ||
        (At(K::STRING_LITERAL) &&
         Detail::Cursor::MatchesKeyword(
             Peek().text_, Detail::kSpellings[static_cast<size_t>(K::CONSTRUCTOR_KEYWORD)]));
    if (!signature && constructor &&
        (At(K::CONSTRUCTOR_KEYWORD) || Peek(1).kind_ == K::OPEN_PAREN_TOKEN)) {
        return Constructor(node);
    }
    if (At(K::NEW_KEYWORD) &&
        (Peek(1).kind_ == K::OPEN_PAREN_TOKEN || Peek(1).kind_ == K::LESS_THAN_TOKEN)) {
        return ConstructSignature(node);
    }
    if (At(K::OPEN_PAREN_TOKEN) || At(K::LESS_THAN_TOKEN)) {
        return CallSignature(node);
    }
    if (At(K::OPEN_BRACKET_TOKEN) &&
        (Peek(2).kind_ == K::COMMA_TOKEN || Peek(2).kind_ == K::COLON_TOKEN ||
         Peek(1).kind_ == K::DOT_DOT_DOT_TOKEN || Peek(1).kind_ == K::CLOSE_BRACKET_TOKEN ||
         (Peek(2).kind_ == K::QUESTION_TOKEN &&
          (Peek(3).kind_ == K::COLON_TOKEN || Peek(3).kind_ == K::CLOSE_BRACKET_TOKEN)) ||
         ((Peek(1).kind_ == K::PUBLIC_KEYWORD || Peek(1).kind_ == K::PROTECTED_KEYWORD ||
           Peek(1).kind_ == K::PRIVATE_KEYWORD || Peek(1).kind_ == K::READONLY_KEYWORD) &&
          Peek(2).kind_ >= K::IDENTIFIER &&
          (Peek(3).kind_ == K::COLON_TOKEN || Peek(3).kind_ == K::CLOSE_BRACKET_TOKEN)))) {
        return IndexSignature(node);
    }
    if (Peek(1).kind_ >= K::IDENTIFIER || Peek(1).kind_ == K::OPEN_BRACKET_TOKEN ||
        Peek(1).kind_ == K::STRING_LITERAL || Peek(1).kind_ == K::NUMERIC_LITERAL) {
        if (At(K::GET_KEYWORD)) {
            return GetAccessor(node);
        }
        if (At(K::SET_KEYWORD)) {
            return SetAccessor(node);
        }
    }

    if (!signature && !node->Children().empty() && At(K::OPEN_BRACE_TOKEN)) {
        Add(node, Missing(1146));
        return PropertyDeclaration(node);
    }
    const bool generator = At(K::ASTERISK_TOKEN);
    if (generator) {
        Add(node, Leaf());
    }
    Add(node, Name());
    if (At(K::EXCLAMATION_TOKEN)) {
        Add(node, Leaf());
    } else {
        OptionalMark(node);
    }
    if (generator || At(K::OPEN_PAREN_TOKEN) || At(K::LESS_THAN_TOKEN)) {
        return signature ? MethodSignature(node) : MethodDeclaration(node);
    }
    return signature ? PropertySignature(node) : PropertyDeclaration(node);
}

}
