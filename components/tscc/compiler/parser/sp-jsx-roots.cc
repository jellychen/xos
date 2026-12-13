/**
 * @file sp-jsx-roots.cc
 * @brief Recover adjacent JSX expressions without merging nested sibling elements.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Parse JSX roots, inserting a zero-width comma between adjacent elements.
 * @param first Opening delimiter of the first element.
 * @return Recovered right-associative expression.
 */
Node* Parser::JsxRoots(const Token& first) {
    auto* left = Jsx();
    if (!At(K::LESS_THAN_TOKEN)) {
        return left;
    }

    auto* expression = Wrap(K::BINARY_EXPRESSION, left);
    auto* comma      = Begin(K::COMMA_TOKEN);
    comma->flags_    = 0;
    comma->start_ = comma->end_ = comma->pos_;
    comma->limit_ = comma->last_ = comma->first_;
    Add(expression, comma);
    auto* right = JsxRoots(first);
    Add(expression, right);

    if (errors_.empty() || errors_.back().start_ != first.start_) {
        errors_.push_back({2657, first.start_, right->end_, first.byte_});
    }
    pending_error_ = true;
    return Finish(expression);
}

}
