/**
 * @file sp-semicolon-class-element.cc
 * @brief SemicolonClassElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SemicolonClassElement production.
 * @code
 * <SemicolonClassElement> ::= ";"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::SemicolonClassElement() {
    auto* node = Begin(K::SEMICOLON_CLASS_ELEMENT);
    ++index_;
    return Finish(node);
}

}
