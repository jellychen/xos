/**
 * @file sp-primary-type.cc
 * @brief PrimaryType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the PrimaryType production.
 * @code
 * <PrimaryType> ::= <Primitive>
 *     | <TypeReference>
 *     | <FunctionType>
 *     | <ConstructorType>
 *     | <TypeQuery>
 *     | <TypeLiteral>
 *     | <TupleType>
 *     | <InferType>
 *     | <ParenthesizedType>
 *     | <ThisType>
 *     | <TypeOperator>
 *     | <MappedType>
 *     | <LiteralType>
 *     | <TemplateLiteralType>
 *     | <ImportType>
 *     | <TypePredicate>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::PrimaryType() {
    if (((At(K::THIS_KEYWORD) || (flags_ & Flags::kJsDoc)) && Peek(1).kind_ == K::IS_KEYWORD &&
         !Peek(1).newline_) ||
        (At(K::ASSERTS_KEYWORD) && Peek(1).kind_ >= K::IDENTIFIER && !Peek(1).newline_)) {
        return TypePredicate();
    }
    if (At(K::QUESTION_TOKEN) || At(K::EXCLAMATION_TOKEN) || At(K::ASTERISK_TOKEN) ||
        (flags_ & Flags::kJsDoc)) {
        switch (Peek().kind_) {
        case K::QUESTION_TOKEN:    return JSDocNullableType();
        case K::EXCLAMATION_TOKEN: return JSDocNonNullableType();
        case K::DOT_DOT_DOT_TOKEN: return JSDocVariadicType();
        case K::ASTERISK_TOKEN:    return JSDocAllType();
        default:                   break;
        }
    }
    if (At(K::ABSTRACT_KEYWORD) && Peek(1).kind_ == K::NEW_KEYWORD) {
        return ConstructorType();
    }
    if (Primitive()) {
        return Leaf();
    }
    switch (Peek().kind_) {
    case K::TEMPLATE_HEAD:    return TemplateLiteralType();
    case K::THIS_KEYWORD:     return ThisType();
    case K::KEY_OF_KEYWORD:
    case K::READONLY_KEYWORD:
    case K::UNIQUE_KEYWORD:   return TypeOperator();
    case K::INFER_KEYWORD:    return InferType();
    case K::OPEN_BRACE_TOKEN: {
        size_t offset = 1;
        if (Peek(offset).kind_ == K::PLUS_TOKEN || Peek(offset).kind_ == K::MINUS_TOKEN) {
            ++offset;
        }
        if (Peek(offset).kind_ == K::READONLY_KEYWORD) {
            ++offset;
        }
        return Peek(offset).kind_ == K::OPEN_BRACKET_TOKEN &&
                       Peek(offset + 2).kind_ == K::IN_KEYWORD
                   ? MappedType()
                   : TypeLiteral();
    }
    case K::OPEN_BRACKET_TOKEN: return TupleType();
    case K::LESS_THAN_TOKEN:    return FunctionType();
    case K::OPEN_PAREN_TOKEN:
        return Peek(1).kind_ == K::CLOSE_PAREN_TOKEN ||
                       (Peek(1).kind_ >= K::IDENTIFIER && Peek(2).kind_ == K::COLON_TOKEN) ||
                       (Peek(1).kind_ != K::OPEN_PAREN_TOKEN && Followed(
                                                                    K::OPEN_PAREN_TOKEN,
                                                                    K::CLOSE_PAREN_TOKEN,
                                                                    K::EQUALS_GREATER_THAN_TOKEN))
                   ? FunctionType()
                   : ParenthesizedType();
    case K::NEW_KEYWORD:                      return ConstructorType();
    case K::TYPE_OF_KEYWORD:                  return TypeQuery();
    case K::IMPORT_KEYWORD:                   return ImportType();
    case K::MINUS_TOKEN:
    case K::STRING_LITERAL:
    case K::NUMERIC_LITERAL:
    case K::BIG_INT_LITERAL:
    case K::TRUE_KEYWORD:
    case K::FALSE_KEYWORD:
    case K::NULL_KEYWORD:
    case K::NO_SUBSTITUTION_TEMPLATE_LITERAL: return LiteralType();
    default:                                  return TypeReference();
    }
}

}
