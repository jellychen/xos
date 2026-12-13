/**
 * @file sp-annotation.cc
 * @brief Annotation recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Annotation production.
 * @code
 * <Annotation> ::= ":" <Type>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::Annotation(Node* node) {
    if (Take(K::COLON_TOKEN)) {
        switch (node->kind_) {
        case K::VARIABLE_DECLARATION:
        case K::PROPERTY_DECLARATION:
        case K::PROPERTY_SIGNATURE:
        case K::INDEX_SIGNATURE:
        case K::MAPPED_TYPE:
        case K::PARAMETER:            Add(node, Type()); break;
        default:                      Add(node, ResultType()); break;
        }
    }
}

}
