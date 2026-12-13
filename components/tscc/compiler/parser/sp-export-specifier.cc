/**
 * @file sp-export-specifier.cc
 * @brief ExportSpecifier recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ExportSpecifier production.
 * @code
 * <ExportSpecifier> ::= <Identifier>
 *     | <Identifier> "as" <Identifier>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ExportSpecifier() {
    auto* node = Begin(K::EXPORT_SPECIFIER);
    if (At(K::TYPE_KEYWORD) &&
        (Peek(1).kind_ == K::STRING_LITERAL ||
         (Peek(1).kind_ >= K::IDENTIFIER &&
          (Peek(1).kind_ != K::AS_KEYWORD || Peek(2).kind_ == K::COMMA_TOKEN ||
           Peek(2).kind_ == K::CLOSE_BRACE_TOKEN ||
           (Peek(2).kind_ == K::AS_KEYWORD &&
            (Peek(3).kind_ >= K::IDENTIFIER || Peek(3).kind_ == K::STRING_LITERAL)))))) {
        ++index_;
    }
    Add(node, Name());
    if (Take(K::AS_KEYWORD)) {
        Add(node, Peek().kind_ >= K::IDENTIFIER || At(K::STRING_LITERAL) ? Name() : Missing(1003));
    }
    return Finish(node);
}

}
