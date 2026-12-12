/**
 * @file sp-type-specifier.cc
 * @brief Parses fully specified, user-defined, built-in and interface block types.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Applies a qualified prefix before classifying the underlying type.
 * @param qualified Whether this site admits storage and other type qualifier prefixes.
 * @param global Whether an unqualified type starts with global storage.
 * @return Arena-owned type syntax and normalized type payload.
 */
IrAggregate* ParserState::ParseTypeSpecifier(bool qualified, bool global) {
    using K                   = LexTokenKind;
    const auto depth          = Enter();
    const auto first          = current_;
    auto*      type           = Aggregate(first, IrSyntaxKind::TYPE_SPECIFIER);
    if (global) {
        type->type_.qualifier_.storage_ = IrStorageQualifier::EvqGlobal;
    }
    const bool has_qualifiers = qualified && ParseQualifiers(*type, global);
    if (Kind() == K::KW_STRUCT) {
        ParseStruct(*type);
    } else if (Kind() == K::KW_SPIRV_TYPE) {
        const auto token        = Take();
        type->name_             = Text(token);
        type->type_.basic_type_ = IrBasicType::EbtSpirvType;
        Require(K::LEFT_PAREN);
        do {
            Attach(*type, ParseSpirvOperand());
        } while (Match(K::COMMA));
        Require(K::RIGHT_PAREN);
        auto* spirv = arena_.Make<IrSpirvType>(arena_.Resource());
        DecodeSpirvInstruction(*type, spirv->spirv_inst_, spirv);
        type->type_.spirv_type_ = spirv;
    } else if (BuiltinType(Kind(), &type->type_)) {
        type->name_ = Text(Take());
    } else if (has_qualifiers && Kind() == K::IDENTIFIER && NextKind() == K::LEFT_BRACE) {
        const auto name         = Take();
        type->syntax_           = IrSyntaxKind::INTERFACE_BLOCK;
        type->name_             = Text(name);
        type->type_.type_name_  = &type->name_;
        type->type_.basic_type_ = IrBasicType::EbtBlock;
        ParseStructMembers(*type);
    } else if (
        type->type_.qualifier_.layout_buffer_reference_ && Kind() == K::IDENTIFIER &&
        NextKind() == K::SEMICOLON) {
        const auto name            = Take();
        type->syntax_              = IrSyntaxKind::INTERFACE_BLOCK;
        type->name_                = Text(name);
        auto* referent             = arena_.Make<IrType>();
        referent->basic_type_      = IrBasicType::EbtBlock;
        referent->qualifier_       = type->type_.qualifier_;
        referent->type_name_       = &type->name_;
        type->type_.basic_type_    = IrBasicType::EbtReference;
        type->type_.type_name_     = &type->name_;
        type->type_.referent_type_ = referent;
        Bind(Text(name), *type, true);
    } else if (Kind() == K::IDENTIFIER && NamesType(current_)) {
        const auto name = Take();
        type->name_     = Text(name);
        if (const auto* binding = Find(Text(name)); binding != nullptr) {
            const auto qualifier   = type->type_.qualifier_;
            type->type_            = binding->declaration_->type_;
            type->type_.qualifier_ = qualifier;
        } else if (const auto* builtin = BuiltinStruct(Text(name)); builtin != nullptr) {
            const auto qualifier   = type->type_.qualifier_;
            type->type_            = *builtin;
            type->type_.qualifier_ = qualifier;
        } else {
            type->type_.basic_type_ = IrBasicType::EbtStruct;
            type->type_.type_name_  = &type->name_;
        }
    } else if (has_qualifiers && (Kind() == K::SEMICOLON || Kind() == K::IDENTIFIER)) {
        type->syntax_ = IrSyntaxKind::QUALIFIER_DECLARATION;
        Finish(*type);
        return type;
    } else {
        Fail("Expected a GLSL type specifier");
    }

    if (essl_ || target_ >= GLSL_TARGET_VULKAN_1_0) {
        // Parameterized types may replace their basic type with the element type.
        ApplyDefaultPrecision(type->type_);
    } else {
        // Desktop OpenGL accepts the spelling without changing the declared type.
        type->type_.qualifier_.precision_ = IrPrecisionQualifier::EpqNone;
    }
    const auto basic = type->type_.basic_type_;
    if (Kind() == K::LESS &&
        (type->type_.coopmat_nv_ || basic == IrBasicType::EbtCoopmat ||
         basic == IrBasicType::EbtCoopvecNV || basic == IrBasicType::EbtTensorARM ||
         basic == IrBasicType::EbtTensorLayoutNV || basic == IrBasicType::EbtTensorViewNV ||
         basic == IrBasicType::EbtSpirvType)) {
        ParseTypeParameters(*type);
    }

    if (Kind() == K::LEFT_BRACKET && NextKind() != K::LEFT_BRACKET) {
        type->type_.array_sizes_ = ParseArraySpecifier(*type);
    }

    Finish(*type);
    return type;
}
}
