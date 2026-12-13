/**
 * @file sp-entity.cc
 * @brief Entity recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Entity production.
 * @code
 * <Entity> ::= <Identifier> <QualifiedName>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Entity() {
    return QualifiedName(Name());
}

}
