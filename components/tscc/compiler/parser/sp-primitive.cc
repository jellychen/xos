/**
 * @file sp-primitive.cc
 * @brief Primitive recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Primitive production.
 * @code
 * <Primitive> ::= "string"
 *     | "number"
 *     | "boolean"
 *     | "symbol"
 *     | "object"
 *     | "undefined"
 *     | "bigint"
 *     | "void"
 *     | "never"
 *     | "unknown"
 *     | "any"
 *     | "intrinsic"
 * @endcode
 * @return True when the production matches.
 */
bool Parser::Primitive() const {
    if (Peek(1).kind_ == K::DOT_TOKEN && !At(K::VOID_KEYWORD)) {
        return false;
    }
    return At(K::NUMBER_KEYWORD) || At(K::STRING_KEYWORD) || At(K::BOOLEAN_KEYWORD) ||
           At(K::BIG_INT_KEYWORD) || At(K::SYMBOL_KEYWORD) || At(K::OBJECT_KEYWORD) ||
           At(K::UNDEFINED_KEYWORD) || At(K::NEVER_KEYWORD) || At(K::UNKNOWN_KEYWORD) ||
           At(K::VOID_KEYWORD) || At(K::ANY_KEYWORD);
}

}
