/**
 * @file sp-function-type.cc
 * @brief FunctionType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the FunctionType production.
 * @code
 * <FunctionType> ::= <TypeParameters> "(" <Parameters> ")" "=>" <ResultType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::FunctionType() {
    auto* node = Begin(K::FUNCTION_TYPE);
    if (Peek().js_doc_) {
        node->flags_ |= Flags::kHasJsDoc;
    }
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
