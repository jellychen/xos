/**
 * @file sp-unary-operator.cc
 * @brief UnaryOperator recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the UnaryOperator production.
 * @code
 * <UnaryOperator> ::= "+"
 *     | "-"
 *     | "!"
 *     | "~"
 *     | "++"
 *     | "--"
 * @endcode
 * @return True when the production matches.
 */
bool Parser::UnaryOperator() const {
    return At(K::PLUS_TOKEN) || At(K::MINUS_TOKEN) || At(K::PLUS_PLUS_TOKEN) ||
           At(K::MINUS_MINUS_TOKEN) || At(K::EXCLAMATION_TOKEN) || At(K::TILDE_TOKEN);
}

}
