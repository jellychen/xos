/**
 * @file sp-function-expression.cc
 * @brief FunctionExpression recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the FunctionExpression production.
 * @code
 * <FunctionExpression> ::= "function" <OptionalLabel> <Signature> <Block>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::FunctionExpression() {
    const auto before = index_;
    auto*      node   = Begin(K::FUNCTION_EXPRESSION);
    if (At(K::ASYNC_KEYWORD)) {
        Add(node, Leaf());
    }
    ++index_;
    Function(node);
    if (tokens_[before].js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
        if (flags_ & Flags::kJavaScriptFile) {
            Documentation(*this, before).Apply(*node);
        }
    }
    return Finish(node);
}

}
