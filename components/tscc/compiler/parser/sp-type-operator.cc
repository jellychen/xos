/**
 * @file sp-type-operator.cc
 * @brief TypeOperator recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeOperator production.
 * @code
 * <TypeOperator> ::= "keyof" <PostfixType>
 *     | "readonly" <PostfixType>
 *     | "unique" <PostfixType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeOperator() {
    auto* node  = Begin(K::TYPE_OPERATOR);
    node->text_ = Peek().text_;
    ++index_;
    Add(node, PostfixType());
    return Finish(node);
}

}
