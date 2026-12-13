/**
 * @file sp-this-type.cc
 * @brief ThisType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ThisType production.
 * @code
 * <ThisType> ::= "this"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ThisType() {
    return Leaf(K::THIS_TYPE);
}

}
