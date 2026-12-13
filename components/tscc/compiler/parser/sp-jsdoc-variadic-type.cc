/**
 * @file sp-jsdoc-variadic-type.cc
 * @brief Recognize a variable number of arguments.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize a variable number of arguments.
 * @code
 * <JSDocVariadicType> ::= "..." <Type>
 * @endcode
 * @return Arena-owned type.
 */
Node* Parser::JSDocVariadicType() {
    auto* node = Begin(K::JSDOC_VARIADIC_TYPE);
    ++index_;
    Add(node, Type());
    return Finish(node);
}

}
