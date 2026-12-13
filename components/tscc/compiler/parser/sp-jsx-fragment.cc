/**
 * @file sp-jsx-fragment.cc
 * @brief JsxFragment recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the JsxFragment production.
 * @code
 * <JsxFragment> ::= <JsxOpeningFragment> <JsxChildren> <JsxClosingFragment>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::JsxFragment() {
    auto* node = Wrap(K::JSX_FRAGMENT, JsxOpeningFragment());
    JsxChildren(node);
    if (At(K::END_OF_FILE)) {
        errors_.push_back(
            {17014, jsx_parent_ ? node->start_ : node->pos_, node->Child(0)->end_, node->first_});
        pending_error_ = true;
    }
    Add(node, JsxClosingFragment());
    return Finish(node);
}

}
