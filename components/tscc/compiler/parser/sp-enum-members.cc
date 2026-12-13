/**
 * @file sp-enum-members.cc
 * @brief EnumMembers recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the EnumMembers production.
 * @code
 * <EnumMembers> ::= <EnumMember>
 *     | <EnumMember> "," <EnumMembers>
 *     | ε
 * @endcode
 * @param node Owner of the children in source order.
 */
void Parser::EnumMembers(Node* node) {
    DelimitedList(node, List::ENUM_MEMBERS);
}

}
