/**
 * @file sp-condition.cc
 * @brief Preserves declaration conditions and ordinary expressions in loop tests.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Admits a single initialized declaration where the grammar permits condition.
 * @return Typed expression or initialized declarator.
 */
IrTyped* ParserState::ParseCondition() {
    if (!StartsDeclaration()) {
        return ParseExpression();
    }

    auto* type = ParseTypeSpecifier();
    if (type->syntax_ != IrSyntaxKind::TYPE_SPECIFIER) {
        Fail("Expected type in condition declaration");
    }

    const auto name = Require(LexTokenKind::IDENTIFIER);
    if (Kind() != LexTokenKind::ASSIGN) {
        Fail("Expected an initializer in the loop condition", LexTokenKind::ASSIGN);
    }

    auto* declaration = ParseDeclarator(name, type->type_, true);
    Attach(*declaration, type);
    Finish(*declaration);
    return declaration;
}

}
