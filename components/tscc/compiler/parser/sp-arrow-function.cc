/**
 * @file sp-arrow-function.cc
 * @brief ArrowFunction recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ArrowFunction production.
 * @code
 * <ArrowFunction> ::= <Signature> "=>" <ArrowBody>
 *     | <Identifier> "=>" <ArrowBody>
 *     | "async" <Signature> "=>" <ArrowBody>
 *     | "async" <Identifier> "=>" <ArrowBody>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ArrowFunction() {
    const auto before = index_;
    auto*      node   = Begin(K::ARROW_FUNCTION);
    const bool async  = At(K::ASYNC_KEYWORD) && Peek(1).kind_ != K::EQUALS_GREATER_THAN_TOKEN;
    if (async) {
        Add(node, Leaf());
        if (!(flags_ & Flags::kAmbient)) {
            binding_flags_ |= Flags::kHasAsyncFunctions;
        }
    }
    TypeParameters(node);
    const auto outer = flags_;
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext);
    if (async) {
        flags_ |= Flags::kAwaitContext;
    }
    if (At(K::OPEN_PAREN_TOKEN)) {
        Parameters(node);
    } else {
        flags_          = outer;
        auto* parameter = Begin(K::PARAMETER);
        Add(parameter, Name());
        Add(node, Finish(parameter));
    }
    flags_ = outer;
    Annotation(node);
    if (At(K::EQUALS_GREATER_THAN_TOKEN)) {
        Add(node, Leaf());
    } else {
        Error(1005);
        Add(node, Finish(Begin(K::EQUALS_GREATER_THAN_TOKEN)));
    }
    flags_ &= ~(Flags::kAwaitContext | Flags::kYieldContext);
    if (async) {
        flags_ |= Flags::kAwaitContext;
    }
    ArrowBody(node);
    if (At(K::EQUALS_TOKEN) && node->Children().back()->kind_ == K::BLOCK) {
        Error(2809);
        ++index_;
    }
    flags_ = outer;
    if (tokens_[before].js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
        if (flags_ & Flags::kJavaScriptFile) {
            Documentation(*this, before).Apply(*node);
        }
    }
    return Finish(node);
}

}
