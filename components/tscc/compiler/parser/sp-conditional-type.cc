/**
 * @file sp-conditional-type.cc
 * @brief ConditionalType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief The check type is complete. An absent extends keyword leaves the original type intact.
 * @code
 * <ConditionalType> ::= "extends" <UnionType> "?" <Type> ":" <Type>
 *     | ε
 * @endcode
 * @param left Detached left operand accumulated so far.
 * @return Arena-owned subtree.
 */
Node* Parser::ConditionalType(Node* left) {
    if ((flags_ & Flags::kDisallowConditionalTypesContext) || Peek().newline_ ||
        !Take(K::EXTENDS_KEYWORD)) {
        return left;
    }

    auto* node = Wrap(K::CONDITIONAL_TYPE, left);

    /*
     * The constraint ends before the question mark of the outer conditional.
     */
    flags_ |= Flags::kDisallowConditionalTypesContext;
    Add(node, Type());
    flags_ &= ~Flags::kDisallowConditionalTypesContext;
    Expect(K::QUESTION_TOKEN);
    Add(node, Type());
    Expect(K::COLON_TOKEN);
    Add(node, Type());
    return Finish(node);
}

}
