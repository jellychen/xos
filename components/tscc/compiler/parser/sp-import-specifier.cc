/**
 * @file sp-import-specifier.cc
 * @brief ImportSpecifier recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportSpecifier production.
 * @code
 * <ImportSpecifier> ::= <Identifier>
 *     | <Identifier> "as" <Identifier>
 *     | <StringLiteral> "as" <Identifier>
 *     | "type" <Identifier>
 *     | "type" <Identifier> "as" <Identifier>
 *     | "type" <StringLiteral> "as" <Identifier>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ImportSpecifier() {
    auto* node = Begin(K::IMPORT_SPECIFIER);
    if (At(K::TYPE_KEYWORD) &&
        (Peek(1).kind_ == K::STRING_LITERAL ||
         (Peek(1).kind_ >= K::IDENTIFIER &&
          (Peek(1).kind_ != K::AS_KEYWORD || Peek(2).kind_ == K::COMMA_TOKEN ||
           Peek(2).kind_ == K::CLOSE_BRACE_TOKEN ||
           (Peek(2).kind_ == K::AS_KEYWORD &&
            (Peek(3).kind_ >= K::IDENTIFIER || Peek(3).kind_ == K::STRING_LITERAL)))))) {
        ++index_;
    }
    if (Peek(1).kind_ == K::AS_KEYWORD) {
        Add(node, Name());
        Take(K::AS_KEYWORD);
    }

    /*
     * String names are allowed on the exported side only. Preserve the
     * offending string's range on the local recovery identifier.
     */
    if (At(K::STRING_LITERAL)) {
        Error(1003);
        Add(node, Leaf(K::IDENTIFIER));
    } else if (Peek().kind_ == K::IDENTIFIER || Peek().kind_ >= K::BREAK_KEYWORD) {
        const auto& local = Peek();
        Add(node, Leaf(K::IDENTIFIER));
        if (local.kind_ >= K::BREAK_KEYWORD && local.kind_ < K::IMPLEMENTS_KEYWORD) {
            errors_.push_back({1003, local.start_, local.end_, local.byte_});
            pending_error_ = true;
        }
    } else {
        Add(node, Missing(1003));
    }
    return Finish(node);
}

}
