/**
 * @file sp-computed-property-name.cc
 * @brief ComputedPropertyName recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ComputedPropertyName production.
 * @code
 * <ComputedPropertyName> ::= "[" <Expression> "]"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ComputedPropertyName() {
    auto* node = Begin(K::COMPUTED_PROPERTY_NAME);
    ++index_;
    const auto outer = flags_;
    flags_ &= ~Flags::kDisallowIn;
    Add(node, Expression());
    flags_ = outer;
    Expect(K::CLOSE_BRACKET_TOKEN);
    return Finish(node);
}

}
