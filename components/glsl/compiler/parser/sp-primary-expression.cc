/**
 * @file sp-primary-expression.cc
 * @brief Parses identifiers, scalar literals and parenthesized expressions.
 */

#include "sp-state.h"

namespace GLSL {

/**
 * @brief Reads an indivisible expression and retains parentheses in its original byte span.
 * @param binding Previously resolved binding for the current identifier, if any.
 * @return Arena-owned typed expression.
 */
IrTyped* ParserState::ParsePrimary(const ParserBinding* binding) {
    using K = LexTokenKind;
    if (Kind() == K::IDENTIFIER) {
        const auto name = Take();
        if (binding == nullptr && name.lex_.length_ > 6) {
            const auto spelling = Text(name);
            if (spelling.substr(0, 3) == "gl_") {
                if (spelling.substr(3, 3) == "Max" || spelling.substr(3, 3) == "Min") {
                    if (auto* constant = ResolveResourceConstant(name, spelling);
                        constant != nullptr) {
                        return constant;
                    }
                } else if (
                    spelling.substr(3, 3) == "Ray" || spelling.substr(3, 7) == "HitKind" ||
                    spelling == "gl_ClusterIDNoneNV") {
                    if (auto* constant = ResolveRayConstant(name, spelling); constant != nullptr) {
                        return constant;
                    }
                } else if (spelling == "gl_WorkGroupSize") {
                    if (auto* size = ResolveWorkgroupSize(name); size != nullptr) {
                        return size;
                    }
                } else if (
                    (name.extensions_ & ARM_TENSORS) != 0 &&
                    spelling.substr(3, 14) == "TensorOperands") {
                    if (spelling == "gl_TensorOperandsNonTemporalARM") {
                        return IndexConstant(name, 0x1u, true);
                    }
                    if (spelling == "gl_TensorOperandsOutOfBoundsValueARM") {
                        return IndexConstant(name, 0x2u, true);
                    }
                } else if (spelling.substr(3, 15) == "ShadingRateFlag") {
                    if (auto* flag = ResolveShadingRateConstant(name, spelling); flag != nullptr) {
                        return flag;
                    }
                } else if (
                    spelling.substr(3, 6) == "Matrix" ||
                    spelling.substr(3, 11) == "Cooperative" ||
                    spelling.substr(3, 13) == "ComponentType") {
                    if (auto* value = ResolveCooperativeConstant(name, spelling);
                        value != nullptr) {
                        return value;
                    }
                } else if (
                    spelling[3] == 'S' &&
                    (spelling.substr(3, 5) == "Scope" || spelling.substr(3, 9) == "Semantics" ||
                     spelling.substr(3, 16) == "StorageSemantics")) {
                    if (auto* value = ResolveMemoryConstant(name, spelling); value != nullptr) {
                        return value;
                    }
                } else if (auto* field = ResolveBuiltinInterfaceMember(name, spelling);
                           field != nullptr) {
                    return field;
                }
            }
        }

        if (binding != nullptr && !binding->type_name_) {
            const auto* symbol = binding->declaration_->As<IrSymbol>();
            if (symbol != nullptr && symbol->type_.basic_type_ == IrBasicType::EbtReference) {
                const auto& q = symbol->type_.qualifier_;
                if (q.subgroupcoherent_ || q.workgroupcoherent_ || q.queuefamilycoherent_ ||
                    q.devicecoherent_ || q.coherent_ || q.nonprivate_) {
                    SpirvModule().vulkan_memory_model_ = true;
                }
            }
            if (symbol != nullptr && symbol->type_.field_name_ != nullptr) {
                if (auto* access = ResolveInterfaceMember(name, *symbol); access != nullptr) {
                    access->type_.qualifier_.no_contraction_ |= binding->precise_;
                    return access;
                }
            }
            if (symbol != nullptr &&
                symbol->type_.qualifier_.storage_ == IrStorageQualifier::EvqConst &&
                !symbol->type_.qualifier_.spec_constant_ && symbol->const_array_.Size() != 0) {
                const auto& values = symbol->const_array_;
                // Scalar folds can update a detached operand in place. Each use needs its own copy.
                auto* constant = values.Size() == 1 ? arena_.MakeConstant(symbol->type_, values[0])
                                                    : arena_.MakeConstant(symbol->type_, values);
                Locate(*constant, name);
                return constant;
            }
        }

        return Symbol(name, binding);
    }

    if (Kind() == K::LEFT_PAREN) {
        const auto largest    = Take();
        auto*      expression = ParseExpression();
        Require(K::RIGHT_PAREN);
        expression->span_.offset_ = largest.lex_.offset_;
        Finish(*expression);
        return expression;
    }

    switch (LexCategory(Kind())) {
    case LexTokenCategory::BOOLEAN_LITERAL:
    case LexTokenCategory::INTEGER_LITERAL:
    case LexTokenCategory::FLOAT_LITERAL:
    case LexTokenCategory::STRING_LITERAL:  return ParseLiteral();
    default:                                Fail("Expected an identifier, literal, constructor or parenthesized expression");
    }
}

}
