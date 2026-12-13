/**
 * @file sp-parameter-types.cc
 * @brief ParameterTypes recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ParameterTypes production.
 * @code
 * <ParameterTypes> ::= <TypeParameter>
 *     | <TypeParameter> "," <ParameterTypes>
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::ParameterTypes(Node* node) {
    while (!At(K::GREATER_THAN_TOKEN) && !At(K::END_OF_FILE)) {
        if (Peek().kind_ < K::IDENTIFIER) {
            Error(1139);
            if (ExpressionStart()) {
                break;
            }
            ++index_;
            continue;
        }
        const auto before = index_;
        Add(node, TypeParameter());
        if (!Take(K::COMMA_TOKEN)) {
            if (At(K::GREATER_THAN_TOKEN) || At(K::OPEN_PAREN_TOKEN) || At(K::OPEN_BRACE_TOKEN) ||
                At(K::EXTENDS_KEYWORD) || At(K::IMPLEMENTS_KEYWORD) || At(K::END_OF_FILE)) {
                break;
            }
            Error(1005);
            if (index_ == before) {
                ++index_;
                continue;
            }
            if (!Take(K::COLON_TOKEN) &&
                (Peek().kind_ < K::IDENTIFIER || At(K::PRIVATE_IDENTIFIER))) {
                break;
            }
        }
    }
}

}
