/**
 * @file sp-member-end.cc
 * @brief MemberEnd recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the MemberEnd production.
 * @code
 * <MemberEnd> ::= ","
 *     | <Semi>
 * @endcode
 */
void Parser::MemberEnd() {
    if (!Take(K::COMMA_TOKEN)) {
        Semi();
    }
}

}
