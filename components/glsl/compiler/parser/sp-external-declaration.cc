/**
 * @file sp-external-declaration.cc
 * @brief Recognizes global declarations, function definitions and empty declarations.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Gives only external declarations permission to consume a function body.
 * @return Source declaration or an explicit empty declaration.
 */
IrNode* ParserState::ParseExternalDeclaration() {
    if (Kind() == LexTokenKind::SEMICOLON) {
        return Aggregate(Take(), IrSyntaxKind::EMPTY_STATEMENT);
    }

    if (Kind() == LexTokenKind::LEFT_BRACKET && NextKind() == LexTokenKind::LEFT_BRACKET) {
        auto* attributes = ParseAttributeList();
        auto* function   = ParseDeclaration(true);
        if (function->op_ != IrOperatorKind::EOpFunction) {
            Fail("Function attributes require a function declaration or definition");
        }

        Attach(*attributes, function);
        Finish(*attributes);
        return attributes;
    }

    return ParseDeclaration(true);
}

}
