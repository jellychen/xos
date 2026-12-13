/**
 * @file sp-type-query.cc
 * @brief TypeQuery recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the TypeQuery production.
 * @code
 * <TypeQuery> ::= "typeof" <Entity> <TypeArguments>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::TypeQuery() {
    if (Peek(1).kind_ == K::IMPORT_KEYWORD) {
        return ImportType();
    }
    auto* node = Begin(K::TYPE_QUERY);
    ++index_;
    if (At(K::REGULAR_EXPRESSION_LITERAL)) {
        errors_.push_back({1003, Peek().start_, Peek().start_ + 1, Peek().byte_});
    }
    Add(node, Peek().kind_ < K::IDENTIFIER ? Missing(1003) : Entity());
    if (!Peek().newline_) {
        TypeArguments(node);
    }
    return Finish(node);
}

}
