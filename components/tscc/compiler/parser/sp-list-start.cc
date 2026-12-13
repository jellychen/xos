/**
 * @file sp-list-start.cc
 * @brief Predict the start of a comma-separated grammar element.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Classify the next token without allocating a speculative subtree.
 * @param list Active grammar context.
 * @return True when the element recognizer may consume this token.
 */
bool Parser::ListStart(List list) const {
    const auto kind     = Peek().kind_;
    const bool binding  = kind == K::IDENTIFIER || kind == K::PRIVATE_IDENTIFIER ||
                          kind >= K::IMPLEMENTS_KEYWORD || At(K::OPEN_BRACKET_TOKEN) ||
                          At(K::OPEN_BRACE_TOKEN);
    const bool property = kind >= K::IDENTIFIER || At(K::OPEN_BRACKET_TOKEN) ||
                          At(K::STRING_LITERAL) || At(K::NUMERIC_LITERAL) || At(K::BIG_INT_LITERAL);
    switch (list) {
    case List::ARGUMENTS: return At(K::DOT_DOT_DOT_TOKEN) || ExpressionStart();
    case List::ARRAY:
        return At(K::COMMA_TOKEN) || At(K::DOT_TOKEN) || At(K::DOT_DOT_DOT_TOKEN) ||
               ExpressionStart();
    case List::PARAMETERS:
        return At(K::LESS_THAN_TOKEN) || At(K::QUESTION_TOKEN) || At(K::NEW_KEYWORD) ||
               At(K::EXCLAMATION_TOKEN) || At(K::DEFAULT_KEYWORD) || At(K::NULL_KEYWORD) ||
               At(K::NO_SUBSTITUTION_TEMPLATE_LITERAL) || binding || At(K::AT_TOKEN) ||
               At(K::DOT_DOT_DOT_TOKEN) || At(K::THIS_KEYWORD) || At(K::CONST_KEYWORD) ||
               Modifier();
    case List::OBJECT_BINDINGS: return property || At(K::DOT_DOT_DOT_TOKEN);
    case List::ARRAY_BINDINGS:  return binding || At(K::COMMA_TOKEN) || At(K::DOT_DOT_DOT_TOKEN);
    case List::VARIABLES:       return binding;
    case List::ENUM_MEMBERS:    return property;
    case List::PROPERTIES:
        return property || At(K::ASTERISK_TOKEN) || At(K::DOT_DOT_DOT_TOKEN) || At(K::AT_TOKEN) ||
               At(K::DOT_TOKEN);
    case List::IMPORTS:
    case List::EXPORTS:
        return (kind >= K::IDENTIFIER || At(K::STRING_LITERAL)) &&
               !(At(K::FROM_KEYWORD) && Peek(1).kind_ == K::STRING_LITERAL);
    default: return false;
    }
}

}
