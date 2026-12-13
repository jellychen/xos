/**
 * @file sp-qualified-name.cc
 * @brief QualifiedName recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The first name is the left operand. Fold successive dot segments into nested names.
 * @code
 * <QualifiedName> ::= "." <Identifier> <QualifiedName>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::QualifiedName(Node* left) {
    /*
     * Fold the dot suffixes in source order without recursing into Entity.
     */
    while (Take(K::DOT_TOKEN)) {
        if (At(K::LESS_THAN_TOKEN)) {
            break;
        }
        auto* node = Wrap(K::QUALIFIED_NAME, left);
        if (Peek().newline_ && Peek().kind_ >= K::IDENTIFIER && !Peek(1).newline_ &&
            Peek(1).kind_ >= K::IDENTIFIER) {
            Add(node, Missing(1003));
        } else {
            Add(node, Name());
        }
        left = Finish(node);
    }
    return left;
}

}
