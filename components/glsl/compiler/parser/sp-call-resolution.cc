/**
 * @file sp-call-resolution.cc
 * @brief Binds calls to visible exact overloads without a second token pass.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"
#include "sp-value-type.h"
#include <algorithm>
#include <limits>

namespace GLSL {

/**
 * @brief Materializes a selected overload's conversions without changing argument order.
 * @param call Argument owner.
 * @param types Types selected for the call's corresponding operands.
 * @param count Number of argument nodes.
 * @param extensions Numeric extensions active at the call.
 */
void ParserState::ConvertCallArguments(
    IrAggregate&       call,
    const IrBasicType* types,
    unsigned           count,
    ParserExtensions   extensions) {
    auto* input = call.GetChild()->GetSibling();
    for (unsigned i = 0; i < count; ++i) {
        auto* next = input->GetSibling();
        if (!call.RemoveChild(*input)) {
            Fail("Built-in argument did not belong to its call");
        }
        auto* operand = static_cast<IrTyped*>(input);
        Attach(call, ConvertNumeric(*operand, types[i], extensions));
        input = next;
    }
}

namespace {

/**
 * @brief Makes a detached occurrence root for a specialization-dependent array length.
 * @param arena Parser arena that owns the source extent and the new occurrence.
 * @param extent Array's retained size expression.
 * @param call Length call providing the source range of the new expression.
 * @return Expression with its original operands shared through child occurrences.
 */
IrTyped* SpecializationLength(IrArena& arena, IrTyped& extent, const IrAggregate& call) {
    IrTyped* result;
    if (const auto* symbol = extent.As<IrSymbol>(); symbol != nullptr) {
        auto* copy           = arena.Make<IrSymbol>();
        copy->id_            = symbol->id_;
        copy->name_          = symbol->name_;
        copy->stage_         = symbol->stage_;
        copy->const_array_   = symbol->const_array_;
        copy->const_subtree_ = symbol->const_subtree_;
        result               = copy;
    } else if (const auto* binary = extent.As<IrBinary>(); binary != nullptr) {
        result = arena.Make<IrBinary>(binary->op_);
    } else if (const auto* unary = extent.As<IrUnary>(); unary != nullptr) {
        result = arena.Make<IrUnary>(unary->op_);
    } else if (extent.As<IrSelection>() != nullptr) {
        result = arena.Make<IrSelection>();
    } else if (const auto* aggregate = extent.As<IrAggregate>(); aggregate != nullptr) {
        auto* copy    = arena.Make<IrAggregate>(aggregate->op_);
        copy->syntax_ = aggregate->syntax_;
        result        = copy;
    } else {
        return nullptr;
    }

    result->type_     = extent.type_;
    result->location_ = call.location_;
    result->span_     = call.span_;
    for (auto* child = extent.GetChild(); child != nullptr; child = child->GetSibling()) {
        auto* edge = arena.Make<IrChildOccurrence>(child->GetTarget());
        if (!result->AppendChild(*edge, child->GetRole())) {
            return nullptr;
        }
    }
    return result;
}

}

/**
 * @brief Links a call to its declared SPIR-V instruction and materializes input promotions.
 * @param call Source call to update after parameter matching.
 * @param function Declaration that supplies the opcode and formal parameter qualifiers.
 * @param extensions Active numeric conversion extensions.
 * @param exact Whether overload resolution already established exact parameter types.
 * @return Whether the call could use the declared instruction.
 */
bool ParserState::LowerSpirvCall(
    IrAggregate&       call,
    const IrAggregate& function,
    ParserExtensions   extensions,
    bool               exact) {
    using B                = IrBasicType;
    const auto* parameters = function.GetChild()->GetSibling()->GetChild();
    auto*       arguments  = call.GetChild()->GetSibling();
    if (!exact) {
        const auto* input = arguments;
        for (const auto* parameter = parameters; parameter != nullptr;
             parameter             = parameter->GetSibling()) {
            const auto& formal = parameter->As<IrAggregate>()->type_;
            if (formal.basic_type_ == B::EbtVoid) {
                continue;
            }
            if (input == nullptr) {
                return false;
            }
            const auto& actual = static_cast<const IrTyped&>(*input->GetTarget()).type_;
            if (!SpSameValueType(actual, formal)) {
                const auto from      = actual.basic_type_;
                auto       promoted  = actual;
                promoted.basic_type_ = formal.basic_type_;
                if (formal.qualifier_.spirv_by_reference_ ||
                    (formal.qualifier_.storage_ != IrStorageQualifier::EvqIn &&
                     formal.qualifier_.storage_ != IrStorageQualifier::EvqConstReadOnly) ||
                    actual.array_sizes_ != nullptr || !SpSameValueType(promoted, formal) ||
                    !CanPromoteNumeric(from, formal.basic_type_, extensions)) {
                    return false;
                }
            }
            input = input->GetSibling();
        }
        if (input != nullptr) {
            return false;
        }
    }

    call.op_                       = IrOperatorKind::EOpSpirvInst;
    call.resolved_function_        = &function;
    call.spirv_inst_               = function.spirv_inst_;
    call.user_defined_             = false;
    call.type_                     = function.type_;
    call.type_.qualifier_.storage_ = IrStorageQualifier::EvqTemporary;

    // Preserve the source argument order when a converted occurrence replaces
    // an input. Exact calls can apply encoding flags without replacing nodes.
    for (auto* input = arguments; input != nullptr && parameters != nullptr;
         parameters  = parameters->GetSibling()) {
        auto*       next    = input->GetSibling();
        auto*       operand = static_cast<IrTyped*>(input->GetTarget());
        const auto& formal  = parameters->As<IrAggregate>()->type_;
        if (!exact) {
            if (!call.RemoveChild(*input)) {
                Fail("SPIR-V instruction argument did not belong to its call");
            }
            operand = ConvertNumeric(*operand, formal.basic_type_, extensions);
            Attach(call, operand);
        }
        auto& qualifier = operand->type_.qualifier_;
        qualifier.spirv_by_reference_ |= formal.qualifier_.spirv_by_reference_;
        qualifier.spirv_literal_ |= formal.qualifier_.spirv_literal_;
        call.operation_precision_ =
            std::max(call.operation_precision_, formal.qualifier_.precision_);
        input = next;
    }
    if (essl_ || target_ >= GLSL_TARGET_VULKAN_1_0) {
        SpResolveBuiltinPrecision(call);
    }
    return true;
}

namespace {

/**
 * @brief Tests the visible declaration against all typed arguments in source order.
 * @param function Prototype or definition from the parser binding table.
 * @param argument First ordinary argument after the call's callee child.
 * @return Whether the declaration has an exact argument list.
 */
bool Matches(const IrAggregate& function, const IrNode* argument) noexcept {
    const auto* parameters = function.GetChild()->GetSibling()->As<IrAggregate>();
    for (auto* entry = parameters->GetChild(); entry != nullptr; entry = entry->GetSibling()) {
        const auto& param = entry->As<IrAggregate>()->type_;
        if (param.basic_type_ == IrBasicType::EbtVoid) {
            continue;
        }

        if (argument == nullptr ||
            !SpSameValueType(static_cast<const IrTyped&>(*argument).type_, param)) {
            return false;
        }
        argument = argument->GetSibling();
    }

    return argument == nullptr;
}

}

/**
 * @brief Records overload identity and handles compile-time or runtime lengths.
 * @param call Call containing its original callee syntax and its complete arguments.
 * @param extensions Numeric extensions in scope at the call site.
 * @return Resolved expression, replacing the call when the method has a simpler form.
 */
IrTyped* ParserState::ResolveCall(IrAggregate& call, ParserExtensions extensions) {
    auto*       callee   = call.GetChild();
    const auto* argument = callee->GetSibling();
    if (auto* method = callee->As<IrMethod>(); method != nullptr) {
        if (method->method_ != "length" || argument != nullptr) {
            return &call;
        }

        auto*       receiver = static_cast<IrTyped*>(method->GetChildTarget(IrChildRole::OBJECT));
        const auto& type     = receiver->type_;
        unsigned    length   = 0;
        if (type.array_sizes_ != nullptr && !type.array_sizes_->sizes_.empty()) {
            const auto& dimension = type.array_sizes_->sizes_.front();
            if (dimension.node_ != nullptr && dimension.node_->type_.qualifier_.spec_constant_) {
                if (auto* size = SpecializationLength(arena_, *dimension.node_, call);
                    size != nullptr) {
                    return size;
                }
            } else {
                length = dimension.size_;
                if (length == 0 && dimension.node_ == nullptr && essl_ &&
                    type.qualifier_.built_in_ == IrBuiltInVariable::EbvSampleMask) {
                    const auto samples = static_cast<unsigned>(ResourceValue("gl_MaxSamples"));
                    length             = samples / 32 + (samples % 32 != 0);
                }
            }
        } else if (type.matrix_cols_ != 0) {
            length = type.matrix_cols_;
        } else if (type.vector_size_ > 1 || type.vector1_) {
            length = type.vector_size_;
        } else if (!type.coopmat_nv_ && !type.coopmat_khr_ && !type.coopvec_nv_) {
            return &call;
        }

        IrType result_type;
        result_type.basic_type_ = IrBasicType::EbtInt;
        if (length != 0 && length <= static_cast<unsigned>(std::numeric_limits<int>::max())) {
            const IrConstant value(static_cast<int>(length));
            return Constant(result_type, &value, 1, call);
        }

        if (!method->RemoveChild(*receiver)) {
            return &call;
        }
        auto* result      = arena_.Make<IrUnary>(IrOperatorKind::EOpArrayLength);
        result->type_     = result_type;
        result->location_ = call.location_;
        result->span_     = call.span_;
        Attach(*result, receiver, IrChildRole::OPERAND);
        return result;
    }

    const auto* visible = Find(call.name_);
    for (auto* candidate = visible; candidate != nullptr; candidate = candidate->bucket_previous_) {
        if (candidate->name_ != call.name_) {
            continue;
        }

        const auto* function = candidate->declaration_->As<IrAggregate>();
        if (function == nullptr || function->op_ != IrOperatorKind::EOpFunction) {
            return &call;
        }

        if (Matches(*function, argument)) {
            if (function->spirv_inst_.id_ != -1) {
                LowerSpirvCall(call, *function, extensions, true);
                return &call;
            }
            call.resolved_function_        = function;
            call.user_defined_             = true;
            call.type_ = candidate->bucket_previous_ == nullptr
                             ? function->type_
                             : DeclaredReturnType(
                                   *function, candidate->bucket_previous_, candidate->scope_level_);
            call.type_.qualifier_.storage_ = IrStorageQualifier::EvqTemporary;
            return &call;
        }
    }

    if (visible == nullptr || (!essl_ && language_version_ < 120)) {
        // Exact signature lookup in desktop GLSL 1.10 can still find a builtin
        // when visible user declarations have different parameter lists.
        if (!essl_ && language_version_ >= 450 && argument != nullptr &&
            (extensions & QCOM_COOPERATIVE_MATRIX_CONVERSION) != 0) {
            if (auto* converted = LowerCooperativeConversionQCOM(call, *argument, extensions);
                converted != nullptr) {
                return converted;
            }
        }
        ResolveBuiltinCall(call, extensions);
        using O       = IrOperatorKind;
        const auto op = call.op_;
        const bool resolve_precision =
            op != O::EOpFunctionCall && (essl_ || target_ >= GLSL_TARGET_VULKAN_1_0);
        if (resolve_precision) {
            SpSetBuiltinPrototypePrecision(call, essl_);
        }
        if (op == O::EOpCooperativeVectorLoadNV || op == O::EOpCooperativeVectorMatMulNV ||
            op == O::EOpCooperativeVectorMatMulAddNV) {
            if (resolve_precision) {
                SpResolveBuiltinPrecision(call);
            }
            // The output prototype omits the vector length. Preserve the concrete
            // argument type on the temporary and the assignment that copies it back.
            const auto* output = call.GetChild()->GetSibling()->GetTarget();
            const auto& type   = static_cast<const IrTyped&>(*output).type_;
            return LowerCallArguments(call, nullptr, &type, extensions, true);
        }
        if (call.builtin_output_argument_ != IrAggregate::NO_BUILTIN_OUTPUT &&
            (op == O::EOpSparseImageLoad || op == O::EOpSparseImageLoadLod ||
             (op >= O::EOpSparseTexture && op <= O::EOpSparseTextureGatherLodOffsets))) {
            if (resolve_precision) {
                SpResolveBuiltinPrecision(call);
            }
            return LowerSparseCall(call, extensions);
        }
        auto* result = FoldBuiltinCall(call);
        if (resolve_precision && result == &call) {
            SpResolveBuiltinPrecision(call);
        }
        return result;
    }
    if (const auto* function = FindConvertingOverload(call, *visible, extensions);
        function != nullptr) {
        if (function->spirv_inst_.id_ != -1) {
            LowerSpirvCall(call, *function, extensions, false);
        } else {
            return LowerUserCall(call, *function, extensions);
        }
    }
    return &call;
}

}
