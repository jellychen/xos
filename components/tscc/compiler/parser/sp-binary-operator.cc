/**
 * @file sp-binary-operator.cc
 * @brief BinaryOperator recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Inspect adjacent angle tokens without advancing. The caller checks the operator group.
 * @code
 * <BinaryOperator> ::= <LogicalOr>
 *     | <LogicalAnd>
 *     | <BitOr>
 *     | <BitXor>
 *     | <BitAnd>
 *     | <Equality>
 *     | <Relational>
 *     | <Shift>
 *     | <Additive>
 *     | <Multiplicative>
 *     | <Power>
 * @endcode
 * @param width Number of adjacent tokens in the operator.
 * @return Operator kind after joining adjacent tokens.
 */
Kind Parser::BinaryOperator(size_t& width) const {
    /*
     * Adjacent closing angles stay separate in generic lists. Only an expression
     * operator may combine them with the following equals sign.
     */
    Kind combined = Peek().kind_;
    if (At(K::LESS_THAN_TOKEN) && Peek(1).kind_ == K::LESS_THAN_TOKEN &&
        Peek(1).byte_ == Peek().byte_ + 1) {
        width = 2;
        return K::LESS_THAN_LESS_THAN_TOKEN;
    }
    if (At(K::GREATER_THAN_TOKEN)) {
        while (width < 3 && Peek(width).kind_ == K::GREATER_THAN_TOKEN &&
               Peek(width).byte_ == Peek().byte_ + width) {
            ++width;
        }
        const bool equals =
            Peek(width).kind_ == K::EQUALS_TOKEN && Peek(width).byte_ == Peek().byte_ + width;
        if (width > 1) {
            combined = width == 2 ? (equals ? K::GREATER_THAN_GREATER_THAN_EQUALS_TOKEN
                                            : K::GREATER_THAN_GREATER_THAN_TOKEN)
                                  : (equals ? K::GREATER_THAN_GREATER_THAN_GREATER_THAN_EQUALS_TOKEN
                                            : K::GREATER_THAN_GREATER_THAN_GREATER_THAN_TOKEN);
        } else if (equals) {
            combined = K::GREATER_THAN_EQUALS_TOKEN;
        }
        width += equals;
    }
    return combined;
}

}
