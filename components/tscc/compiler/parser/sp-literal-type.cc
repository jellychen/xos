/**
 * @file sp-literal-type.cc
 * @brief LiteralType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the LiteralType production.
 * @code
 * <LiteralType> ::= <Literal>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::LiteralType() {
    auto* node = Begin(K::LITERAL_TYPE);
    if (At(K::MINUS_TOKEN)) {
        auto* sign  = Begin(K::PREFIX_UNARY_EXPRESSION);
        sign->text_ = Peek().text_;
        ++index_;
        Add(sign, At(K::NUMERIC_LITERAL) || At(K::BIG_INT_LITERAL) ? Literal() : Missing(1110));
        Add(node, Finish(sign));
    } else {
        Add(node, Literal());
    }
    return Finish(node);
}

}
