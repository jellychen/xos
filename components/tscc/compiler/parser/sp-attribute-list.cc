/**
 * @file sp-attribute-list.cc
 * @brief AttributeList recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the AttributeList production.
 * @code
 * <AttributeList> ::= <ImportAttribute>
 *     | <ImportAttribute> "," <AttributeList>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::AttributeList(Node* node) {
    while (!At(K::CLOSE_BRACE_TOKEN) && !At(K::END_OF_FILE)) {
        if (At(K::COMMA_TOKEN)) {
            Error(1478);
            ++index_;
            continue;
        }
        if (Peek().kind_ < K::IDENTIFIER && !At(K::STRING_LITERAL)) {
            Error(1478);
            break;
        }
        Add(node, ImportAttribute());
        if (!Take(K::COMMA_TOKEN)) {
            break;
        }
    }
}

}
