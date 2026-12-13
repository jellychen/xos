/**
 * @file sp-set-accessor.cc
 * @brief SetAccessor recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the SetAccessor production.
 * @code
 * <SetAccessor> ::= <Modifiers> "set" <Name> <Signature> <FunctionBody>
 * @endcode
 * @param node Owner of the children in source order.
 * @return Arena-owned subtree.
 */
Node* Parser::SetAccessor(Node* node) {
    arena_.Resolve(node, K::SET_ACCESSOR);
    ++index_;
    Add(node, Name());
    MemberBody(node);
    return Finish(node);
}

}
