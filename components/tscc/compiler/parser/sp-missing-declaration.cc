/**
 * @file sp-missing-declaration.cc
 * @brief Recovery for decorators without an owning declaration.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Keep the following token available to the enclosing statement or expression.
 * @param node Prefix accumulated before the missing declaration.
 * @param code Diagnostic for this context.
 * @return Completed declaration placeholder.
 */
Node* Parser::MissingDeclaration(Node* node, int code) {
    arena_.Resolve(node, K::MISSING_DECLARATION);
    const auto pos = Peek().pos_;
    if (errors_.empty() || errors_.back().start_ != pos) {
        errors_.push_back({code, pos, pos, node->first_});
    }
    pending_error_ = true;
    return Finish(node);
}

}
