/**
 * @file sp-heritage-clause.cc
 * @brief HeritageClause recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the HeritageClause production.
 * @code
 * <HeritageClause> ::= "extends" <Bases>
 *     | "implements" <Bases>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::HeritageClause() {
    auto* node  = Begin(K::HERITAGE_CLAUSE);
    node->text_ = Peek().text_;
    ++index_;
    Bases(node);
    return Finish(node);
}

}
