/**
 * @file sp-translation-unit.cc
 * @brief Recognizes a translation unit as a source-ordered list of external declarations.
 */

#include "sp-state.h"
#include "sp-precise.h"

namespace GLSL {

/**
 * @brief Iterates over external declarations without left recursion or list copying.
 * @return Root covering the entire preprocessed byte range.
 */
IrAggregate* ParserState::ParseTranslationUnit() {
    auto* root                                = Aggregate(current_, IrSyntaxKind::TRANSLATION_UNIT);
    root->type_.qualifier_.origin_upper_left_ = target_ >= GLSL_TARGET_VULKAN_1_0;
    while (Kind() != LexTokenKind::END_OF_INPUT) {
        Attach(*root, ParseExternalDeclaration());
    }

    root->span_         = {0, current_.lex_.offset_};
    root->spirv_module_ = spirv_module_;
    if (has_precise_) {
        SpPropagatePrecise(*root);
    }
    return root;
}

}
