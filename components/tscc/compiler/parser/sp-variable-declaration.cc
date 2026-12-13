/**
 * @file sp-variable-declaration.cc
 * @brief VariableDeclaration recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"
#include "sp-documentation.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the VariableDeclaration production.
 * @code
 * <VariableDeclaration> ::= <Binding> <Annotation> <Default>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::VariableDeclaration() {
    const auto before = index_;
    auto*      node   = Begin(K::VARIABLE_DECLARATION);
    if (At(K::PRIVATE_IDENTIFIER)) {
        Error(18029);
        Add(node, Leaf(K::IDENTIFIER));
    } else {
        Add(node, Binding());
    }
    if (At(K::EXCLAMATION_TOKEN)) {
        Add(node, Leaf());
    }
    Annotation(node);
    node->has_initializer_ = At(K::EQUALS_TOKEN);
    Default(node);
    if (tokens_[before].js_doc_ && (flags_ & Flags::kJavaScriptFile)) {
        node->flags_ |= Flags::kHasJsDoc;
        Documentation(*this, before).Apply(*node);
    }
    return Finish(node);
}

}
