/**
 * @file sp-get-accessor.cc
 * @brief GetAccessor recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the GetAccessor production.
 * @code
 * <GetAccessor> ::= <Modifiers> "get" <Name> <Signature> <FunctionBody>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::GetAccessor(Node* node) {
    arena_.Resolve(node, K::GET_ACCESSOR);
    ++index_;
    Add(node, Name());
    MemberBody(node);
    return Finish(node);
}

}
