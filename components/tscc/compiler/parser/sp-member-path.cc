/**
 * @file sp-member-path.cc
 * @brief Constructor and heritage expressions.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Stop a dotted or indexed path before constructor arguments.
 * @code
 * <MemberPath> ::= <Primary> <MemberPathTail>
 * @endcode
 * @return Arena-owned member chain.
 */
Node* Parser::MemberPath() {
    return MemberPathTail(Primary());
}

}
