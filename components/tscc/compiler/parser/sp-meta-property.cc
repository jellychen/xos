/**
 * @file sp-meta-property.cc
 * @brief MetaProperty recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the MetaProperty production.
 * @code
 * <MetaProperty> ::= "new" "." "target"
 *     | "import" "." "meta"
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::MetaProperty() {
    auto* node = Begin(K::META_PROPERTY);
    if (At(K::IMPORT_KEYWORD)) {
        if (Peek(2).kind_ == K::DEFER_KEYWORD) {
            if (Peek(3).kind_ == K::OPEN_PAREN_TOKEN) {
                source_flags_ |= Flags::kPossiblyContainsDynamicImport;
            }
        } else {
            source_flags_ |= Flags::kPossiblyContainsImportMeta;
        }
    }
    ++index_;
    Expect(K::DOT_TOKEN);
    Add(node, Name());
    return Finish(node);
}

}
