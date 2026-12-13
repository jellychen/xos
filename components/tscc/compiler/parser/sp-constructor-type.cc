/**
 * @file sp-constructor-type.cc
 * @brief ConstructorType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ConstructorType production.
 * @code
 * <ConstructorType> ::= "new" <FunctionType>
 *     | "abstract" "new" <FunctionType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ConstructorType() {
    auto* node = Begin(K::CONSTRUCTOR_TYPE);
    if (At(K::ABSTRACT_KEYWORD)) {
        Add(node, Leaf());
    }
    ++index_;
    TypeParameters(node);
    Parameters(node);
    Expect(K::EQUALS_GREATER_THAN_TOKEN);
    const auto outer = flags_;
    flags_ &= ~Flags::kDisallowConditionalTypesContext;
    Add(node, ResultType());
    flags_ = outer;
    return Finish(node);
}

}
