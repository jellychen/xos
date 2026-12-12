/**
 * @file sp-declaration.cc
 * @brief Parses declaration alternatives after their common qualified type prefix.
 */

#include "sp-state.h"
#include "../ast/ir-value-type.h"

namespace GLSL {

/**
 * @brief Uses the token after the name to distinguish a function from a variable declarator.
 * @param allow_definition True in a translation unit, where a function body is legal.
 * @param member True inside a structure or interface block.
 * @return Retained declaration, including otherwise lowered-away qualifier declarations.
 */
IrAggregate* ParserState::ParseDeclaration(bool allow_definition, bool member) {
    using K          = LexTokenKind;
    const auto start = current_;
    auto*      declaration =
        Aggregate(start, IrSyntaxKind::VARIABLE_DECLARATION, IrOperatorKind::EOpDeclare);
    if (Match(K::KW_PRECISION)) {
        if (Kind() != K::KW_LOWP && Kind() != K::KW_MEDIUMP && Kind() != K::KW_HIGHP) {
            Fail("Expected lowp, mediump or highp in precision declaration");
        }

        auto* type = ParseTypeSpecifier();
        if (type->syntax_ != IrSyntaxKind::TYPE_SPECIFIER) {
            Fail("Expected a type in precision declaration");
        }
        declaration->syntax_ = IrSyntaxKind::PRECISION_DECLARATION;
        declaration->type_   = type->type_;
        Attach(*declaration, type);
        Require(K::SEMICOLON);
        SetDefaultPrecision(type->type_);
        Finish(*declaration);
        return declaration;
    }

    if (member && Kind() == K::KW_STRUCT) {
        Fail("Nested structure definitions are not permitted");
    }
    auto* type = ParseTypeSpecifier(true, allow_definition);
    /*
     * Constructors do not declare a default precision. Check declarations
     * after qualifier lookup, leaving untyped standalone layouts untouched.
     */
    if (essl_ && type->syntax_ == IrSyntaxKind::TYPE_SPECIFIER &&
        type->type_.qualifier_.precision_ == IrPrecisionQualifier::EpqNone &&
        (type->type_.basic_type_ == IrBasicType::EbtFloat ||
         type->type_.basic_type_ == IrBasicType::EbtSampler)) {
        Fail("Missing default or explicit precision for declared type");
    }
    if (!allow_definition && !member) {
        using S       = IrStorageQualifier;
        const auto& q = type->type_.qualifier_;
        if (q.invariant_ || q.storage_ == S::EvqUniform || q.storage_ == S::EvqBuffer ||
            q.storage_ == S::EvqShared || q.storage_ == S::EvqVaryingIn ||
            q.storage_ == S::EvqVaryingOut || q.storage_ == S::EvqIn || q.storage_ == S::EvqOut ||
            q.storage_ == S::EvqInOut) {
            Fail("Global qualifier used in a nested scope");
        }
    }
    if (allow_definition) {
        using S = IrStorageQualifier;
        if (type->syntax_ == IrSyntaxKind::TYPE_SPECIFIER &&
            language_version_ < (essl_ ? 300 : 130) &&
            (type->type_.qualifier_.storage_ == S::EvqIn ||
             type->type_.qualifier_.storage_ == S::EvqOut)) {
            Fail("Stage inputs and outputs require GLSL 130 or ESSL 300");
        }
        if (!essl_ && type->syntax_ == IrSyntaxKind::INTERFACE_BLOCK &&
            type->name_ == "gl_PerVertex" && language_version_ < 410 &&
            !(start.extensions_ & ARB_SEPARATE_SHADER_OBJECTS)) {
            Fail("Built-in block redeclaration requires separate shader objects");
        }
        auto& storage = type->type_.qualifier_.storage_;

        if (essl_ && language_version_ < 320 && type->syntax_ == IrSyntaxKind::INTERFACE_BLOCK &&
            (storage == S::EvqIn || storage == S::EvqOut) && !(start.extensions_ & EXT_IO_BLOCKS)) {
            Fail("Stage interface blocks require ESSL 320 or an enabled I/O block extension");
        }
        if (type->syntax_ == IrSyntaxKind::TYPE_SPECIFIER &&
            (storage == S::EvqVaryingIn || storage == S::EvqVaryingOut) &&
            language_version_ < (essl_ ? 300 : 130) &&
            type->type_.basic_type_ != IrBasicType::EbtFloat) {
            Fail("Legacy attributes and varyings require floating-point types");
        }
        if (storage == S::EvqIn) {
            storage = S::EvqVaryingIn;
        } else if (storage == S::EvqOut) {
            storage = S::EvqVaryingOut;
            if (spirv_module_ != nullptr && spirv_module_->invariant_outputs_) {
                type->type_.qualifier_.invariant_ = true;
            }
        }
    }

    if (!allow_definition && type->syntax_ == IrSyntaxKind::TYPE_SPECIFIER &&
        Kind() == K::LEFT_PAREN) {
        declaration->syntax_ = IrSyntaxKind::EXPRESSION_STATEMENT;
        declaration->op_     = IrOperatorKind::EOpSequence;
        Attach(*declaration, ParseExpression(ParsePostfix(type)));
        Require(K::SEMICOLON);
        Finish(*declaration);
        return declaration;
    }

    Attach(*declaration, type);
    declaration->type_ = type->type_;

    if (type->syntax_ == IrSyntaxKind::QUALIFIER_DECLARATION) {
        declaration->syntax_ = IrSyntaxKind::QUALIFIER_DECLARATION;
        if (Kind() == K::IDENTIFIER) {
            do {
                const auto  name     = Require(K::IDENTIFIER);
                const auto  spelling = Text(name);
                auto*       binding  = Find(spelling);
                const auto& applied  = type->type_.qualifier_;
                if (applied.no_contraction_ && !applied.invariant_) {
                    if (binding != nullptr && !binding->type_name_ &&
                        binding->declaration_->As<IrSymbol>() != nullptr) {
                        binding->precise_ = true;
                    } else if (binding == nullptr && spelling.substr(0, 3) == "gl_") {
                        RememberPreciseBuiltin(spelling);
                    }
                }
                if (allow_definition && binding != nullptr && !binding->type_name_ &&
                    binding->declaration_->As<IrSymbol>() != nullptr) {
                    auto& qualified = binding->declaration_->type_.qualifier_;
                    qualified.invariant_ |= applied.invariant_;
                    if (type->type_.qualifier_.spec_constant_) {
                        qualified.storage_       = IrStorageQualifier::EvqConst;
                        qualified.spec_constant_ = true;
                        qualified.layout_spec_constant_id_ =
                            type->type_.qualifier_.layout_spec_constant_id_;
                    }
                }
                Attach(*declaration, Symbol(name, binding));
            } while (Match(K::COMMA));
        } else if (allow_definition) {
            RememberBlockLayout(type->type_.qualifier_);
            RememberStageLayout(*type);
        }
    } else if (type->syntax_ == IrSyntaxKind::INTERFACE_BLOCK) {
        ParseInterfaceBlock(*declaration, *type);
    } else if (Kind() != K::SEMICOLON) {
        if (Match(K::COMMA)) {
            do {
                Attach(*declaration, ParseDeclarator(Require(K::IDENTIFIER), type->type_, true));
            } while (Match(K::COMMA));
            Require(K::SEMICOLON);
            Finish(*declaration);
            return declaration;
        }

        const auto name = Require(K::IDENTIFIER);
        if (Kind() == K::LEFT_PAREN) {
            return ParseFunction(*declaration, *type, name, allow_definition);
        }

        using S                 = IrStorageQualifier;
        const auto storageClass = type->type_.qualifier_.storage_;
        if (!member && type->type_.basic_type_ == IrBasicType::EbtStruct &&
            (storageClass == S::EvqGlobal || storageClass == S::EvqShared ||
             storageClass == S::EvqTemporary) &&
            !(start.extensions_ & ARB_BINDLESS_TEXTURE) && IrContainsResource(type->type_)) {
            Fail("Opaque structure requires uniform storage");
        }
        if (type->type_.basic_type_ == IrBasicType::EbtVoid) {
            Fail("A variable declaration requires a non-void type");
        }

        Attach(*declaration, ParseDeclarator(name, type->type_, true));
        while (Match(K::COMMA)) {
            Attach(*declaration, ParseDeclarator(Require(K::IDENTIFIER), type->type_, true));
        }
    } else if (allow_definition && type->type_.basic_type_ == IrBasicType::EbtAtomicUint) {
        ResolveAtomicOffset(type->type_, false);
    }

    Require(K::SEMICOLON);
    Finish(*declaration);
    return declaration;
}

}
