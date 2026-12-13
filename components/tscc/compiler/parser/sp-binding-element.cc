/**
 * @file sp-binding-element.cc
 * @brief BindingElement recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief A comma at the start of an array binding reserves a zero-width element.
 * @code
 * <BindingElement> ::= <Rest> <Binding> <Default>
 *     | <Name> ":" <Binding> <Default>
 *     | ε
 * @endcode
 * @param object True for property names in an object pattern.
 * @return Arena-owned subtree.
 */
Node* Parser::BindingElement(bool object) {
    auto* node = Begin(K::BINDING_ELEMENT);
    node->flags_ &= ~Flags::kDisallowIn;

    /*
     * A hole in an array binding is a zero-width BindingElement in TypeScript 7.
     */
    if (At(K::COMMA_TOKEN)) {
        node->start_ = node->end_ = node->pos_;
        node->last_ = node->limit_ = node->first_;
        return node;
    }

    const auto outer = flags_;
    flags_ &= ~Flags::kDisallowIn;
    Rest(node);
    if (object) {
        const bool shorthand = At(K::IDENTIFIER) || Peek().kind_ >= K::IMPLEMENTS_KEYWORD;
        Add(node, Name());
        if (!shorthand || At(K::COLON_TOKEN)) {
            Expect(K::COLON_TOKEN);
            Add(node, At(K::STRING_LITERAL) || At(K::NUMERIC_LITERAL) ? Missing(1003) : Binding());
        }
    } else {
        Add(node, Binding());
    }
    Default(node);
    flags_ = outer;
    return Finish(node);
}

}
