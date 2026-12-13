/**
 * @file sp-new-expression.cc
 * @brief NewExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the NewExpression production.
 * @code
 * <NewExpression> ::= "new" <MemberPath> <TypeArguments> <Arguments>
 *     | "new" <MemberPath> <TypeArguments>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::NewExpression() {
    auto* node = Begin(K::NEW_EXPRESSION);
    ++index_;
    if (At(K::LESS_THAN_TOKEN)) {
        Add(node, Missing(1109));
        return Finish(node);
    }
    Add(node, MemberPath());
    if (At(K::QUESTION_DOT_TOKEN)) {
        Error(1209);
    }
    if (At(K::LESS_THAN_TOKEN) && InstantiationStart() != K::UNKNOWN) {
        TypeArguments(node);
    }
    if (At(K::OPEN_PAREN_TOKEN)) {
        Arguments(node);
    }
    return Finish(node);
}

}
