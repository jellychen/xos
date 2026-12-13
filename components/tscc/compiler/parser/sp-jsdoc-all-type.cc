/**
 * @file sp-jsdoc-all-type.cc
 * @brief Recognize the wildcard type.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the wildcard type.
 * @code
 * <JSDocAllType> ::= "*"
 * @endcode
 * @return Arena-owned type.
 */
Node* Parser::JSDocAllType() {
    return Leaf(K::JSDOC_ALL_TYPE);
}

}
