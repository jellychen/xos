/**
 * @file sp-parameter.cc
 * @brief Parameter recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the Parameter production.
 * @code
 * <Parameter> ::= <Modifiers> <Rest> <Binding> <OptionalMark> <Annotation> <Default>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::Parameter() {
    const auto before = index_;
    auto*      node   = Begin(K::PARAMETER);
    if (Peek().js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
    }
    const auto outer = flags_;
    flags_           = (flags_ & ~Flags::kAwaitContext) | parameter_flags_;
    Modifiers(node);
    flags_ = outer;
    Rest(node);
    const bool receiver = At(K::THIS_KEYWORD) && !node->Children().empty();
    if (At(K::EXCLAMATION_TOKEN) || At(K::QUESTION_TOKEN)) {
        Add(node, Missing(1359));
        OptionalMark(node);
        Annotation(node);
        return Finish(node);
    }
    if (At(K::DEFAULT_KEYWORD)) {
        Add(node, Missing(1359));
        ++index_;
        if (!At(K::COLON_TOKEN)) {
            return Finish(node);
        }
        Annotation(node);
        return Finish(node);
    }
    if (receiver && node->Child(0)->kind_ == K::DOT_DOT_DOT_TOKEN) {
        Add(node, Missing(1359));
        return Finish(node);
    }
    if (At(K::PRIVATE_IDENTIFIER)) {
        Error(18009);
        Add(node, Leaf(K::IDENTIFIER));
    } else {
        Add(node, Binding());
    }
    if (tokens_[before].kind_ != K::THIS_KEYWORD) {
        OptionalMark(node);
    }
    Annotation(node);
    if (tokens_[before].kind_ != K::THIS_KEYWORD) {
        Default(node);
    }
    if (tokens_[before].js_doc_ && (flags_ & Flags::kJavaScriptFile)) {
        Documentation(*this, before).Apply(*node);
    }
    if (receiver) {
        const auto* modifier = node->Child(0);
        errors_.push_back({1433, modifier->pos_, modifier->end_, modifier->first_});
        pending_error_ = true;
    }
    return Finish(node);
}

}
