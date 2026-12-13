/**
 * @file sp-import-type.cc
 * @brief ImportType recognizer for the TypeScript grammar.
 */

#include "sp-parser.h"

namespace XOS::TSCC {

/**
 * @brief Recognize the ImportType production.
 * @code
 * <ImportType> ::= "import" "(" <Type> ")" <TypeArguments>
 *     | "import" "(" <Type> ")" "." <Entity> <TypeArguments>
 *     | "typeof" <ImportType>
 * @endcode
 * @return Arena-owned subtree.
 */
Node* Parser::ImportType() {
    auto* node = Begin(K::IMPORT_TYPE);
    source_flags_ |= Flags::kPossiblyContainsDynamicImport;
    Take(K::TYPE_OF_KEYWORD);
    ++index_;
    Expect(K::OPEN_PAREN_TOKEN);
    Add(node, Type());
    if (Take(K::COMMA_TOKEN)) {
        Expect(K::OPEN_BRACE_TOKEN);
        if (!Take(K::WITH_KEYWORD)) {
            if (At(K::ASSERT_KEYWORD)) {
                Error(2880);
            }
            Expect(K::ASSERT_KEYWORD);
        }
        Expect(K::COLON_TOKEN);
        auto* attributes = Begin(K::IMPORT_ATTRIBUTES);
        if (Take(K::OPEN_BRACE_TOKEN)) {
            AttributeList(attributes);
            Expect(K::CLOSE_BRACE_TOKEN);
        } else {
            Error(1005);
        }
        Add(node, Finish(attributes));
        Take(K::COMMA_TOKEN);
        Expect(K::CLOSE_BRACE_TOKEN);
    }
    Expect(K::CLOSE_PAREN_TOKEN);
    if (Take(K::DOT_TOKEN)) {
        Add(node, Entity());
    }
    TypeArguments(node);
    return Finish(node);
}

}
