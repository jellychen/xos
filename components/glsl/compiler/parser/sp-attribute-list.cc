/**
 * @file sp-attribute-list.cc
 * @brief Recognizes attributes shared by control statements and function signatures.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Preserves names and constant-expression arguments in source order.
 * @return Complete double-bracket attribute list.
 */
IrAggregate* ParserState::ParseAttributeList() {
    using K    = LexTokenKind;
    auto* list = Aggregate(Require(K::LEFT_BRACKET), IrSyntaxKind::ATTRIBUTE_LIST);
    Require(K::LEFT_BRACKET);
    do {
        const auto name      = Require(K::IDENTIFIER);
        auto*      attribute = Aggregate(name, IrSyntaxKind::ATTRIBUTE);
        attribute->name_     = Text(name);
        if (Match(K::LEFT_PAREN)) {
            do {
                Attach(*attribute, ParseConditional());
            } while (Match(K::COMMA));
            Require(K::RIGHT_PAREN);
        }

        Finish(*attribute);
        Attach(*list, attribute);
    } while (Match(K::COMMA));

    Require(K::RIGHT_BRACKET);
    Require(K::RIGHT_BRACKET);
    Finish(*list);
    return list;
}

}
