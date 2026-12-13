/**
 * @file sp-spread-element.cc
 * @brief SpreadElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SpreadElement production.
 * @code
 * <SpreadElement> ::= "..." <Assignment>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::SpreadElement() {
    auto* node  = Begin(K::SPREAD_ELEMENT);
    node->text_ = Peek().text_;
    ++index_;
    Add(node, Assignment());
    return Finish(node);
}

}
