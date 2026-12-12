/**
 * @file sp-constructor.cc
 * @brief Maps concrete GLSL constructor shapes to the corresponding IR operations.
 */

#include "sp-state.h"
#include "sp-expression-precision.h"
#include "sp-constant-value.h"
#include "sp-value-type.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Finds the first value shared by explicit constructors and typed brace lists.
 * @param call Constructor syntax.
 * @return First argument, or null when the list is empty.
 */
IrNode* FirstArgument(IrAggregate& call) noexcept {
    auto* first = call.GetChild();
    return call.syntax_ == IrSyntaxKind::CONSTRUCTOR && first != nullptr ? first->GetSibling()
                                                                         : first;
}

/**
 * @brief Finds a constructor in one contiguous scalar family of vector operators.
 * @param width Vector width, including one for a scalar.
 * @param scalar Scalar constructor.
 * @param vector2 First vector constructor in the matching family.
 * @return Constructor operator, or EOpNull outside the supported width range.
 */
O ScalarOrVector(unsigned width, O scalar, O vector2) noexcept {
    if (width == 1) {
        return scalar;
    }

    return width >= 2 && width <= 4 ? static_cast<O>(static_cast<unsigned>(vector2) + width - 2)
                                    : O::EOpNull;
}

/**
 * @brief Finds the operator for one of the nine ordinary matrix dimensions.
 * @param type Matrix whose column and row counts select the constructor.
 * @return Concrete constructor, or EOpNull for another matrix family.
 */
O Matrix(const IrType& type) noexcept {
    if (type.matrix_cols_ < 2 || type.matrix_cols_ > 4 || type.matrix_rows_ < 2 ||
        type.matrix_rows_ > 4) {
        return O::EOpNull;
    }

    O first;
    switch (type.basic_type_) {
    case B::EbtFloat:   first = O::EOpConstructMat2x2; break;
    case B::EbtDouble:  first = O::EOpConstructDMat2x2; break;
    case B::EbtFloat16: first = O::EOpConstructF16Mat2x2; break;
    case B::EbtInt:     first = O::EOpConstructIMat2x2; break;
    case B::EbtUint:    first = O::EOpConstructUMat2x2; break;
    case B::EbtBool:    first = O::EOpConstructBMat2x2; break;
    default:            return O::EOpNull;
    }

    return static_cast<O>(
        static_cast<unsigned>(first) + (type.matrix_cols_ - 2) * 3 + type.matrix_rows_ - 2);
}

/**
 * @brief Maps source construction that has a known underlying scalar or compound type.
 * @param type Constructed value.
 * @return Semantic constructor operation.
 */
O Constructor(const IrType& type) noexcept {
    if (type.coopmat_nv_) {
        return O::EOpConstructCooperativeMatrixNV;
    }

    if (type.coopmat_khr_) {
        return O::EOpConstructCooperativeMatrixKHR;
    }

    if (type.coopvec_nv_) {
        return O::EOpConstructCooperativeVectorNV;
    }

    if (type.matrix_cols_ != 0) {
        return Matrix(type);
    }

    const auto width = type.vector_size_;
    switch (type.basic_type_) {
    case B::EbtFloat:  return ScalarOrVector(width, O::EOpConstructFloat, O::EOpConstructVec2);
    case B::EbtDouble: return ScalarOrVector(width, O::EOpConstructDouble, O::EOpConstructDVec2);
    case B::EbtFloat16:
        return ScalarOrVector(width, O::EOpConstructFloat16, O::EOpConstructF16Vec2);
    case B::EbtBFloat16:
        return ScalarOrVector(width, O::EOpConstructBFloat16, O::EOpConstructBF16Vec2);
    case B::EbtInt:       return ScalarOrVector(width, O::EOpConstructInt, O::EOpConstructIVec2);
    case B::EbtUint:      return ScalarOrVector(width, O::EOpConstructUint, O::EOpConstructUVec2);
    case B::EbtInt8:      return ScalarOrVector(width, O::EOpConstructInt8, O::EOpConstructI8Vec2);
    case B::EbtUint8:     return ScalarOrVector(width, O::EOpConstructUint8, O::EOpConstructU8Vec2);
    case B::EbtInt16:     return ScalarOrVector(width, O::EOpConstructInt16, O::EOpConstructI16Vec2);
    case B::EbtUint16:    return ScalarOrVector(width, O::EOpConstructUint16, O::EOpConstructU16Vec2);
    case B::EbtInt64:     return ScalarOrVector(width, O::EOpConstructInt64, O::EOpConstructI64Vec2);
    case B::EbtUint64:    return ScalarOrVector(width, O::EOpConstructUint64, O::EOpConstructU64Vec2);
    case B::EbtBool:      return ScalarOrVector(width, O::EOpConstructBool, O::EOpConstructBVec2);
    case B::EbtReference: return O::EOpConstructReference;
    case B::EbtAccStruct: return O::EOpConstructAccStruct;
    case B::EbtStruct:    return O::EOpConstructStruct;
    case B::EbtSampler:   return O::EOpConstructTextureSampler;
    default:              return O::EOpNull;
    }
}

/**
 * @brief Identifies float representations stored as double in the constant payload.
 * @param basic Scalar component type.
 * @return Whether the component uses a floating-point payload.
 */
bool Floating(B basic) noexcept {
    return basic == B::EbtFloat || basic == B::EbtDouble || basic == B::EbtFloat16 ||
           basic == B::EbtBFloat16 || basic == B::EbtFloatE5M2 || basic == B::EbtFloatE4M3;
}

/**
 * @brief Checks whether the active dialect supports arithmetic constants of a type.
 * @param basic Scalar destination of the conversion or constructor.
 * @param extensions Numeric extensions active at the expression.
 * @return Whether the result can be materialized as a constant of that type.
 */
bool SupportsConstant(B basic, ParserExtensions extensions) noexcept {
    constexpr unsigned arithmetic = EXPLICIT_TYPE_FIRST | NV_GPU_SHADER5;
    switch (basic) {
    case B::EbtInt8:
    case B::EbtUint8: return (extensions & (arithmetic | EXPLICIT_INT8)) != 0;
    case B::EbtInt16:
    case B::EbtUint16:
        return (extensions & (arithmetic | EXPLICIT_INT16 | AMD_GPU_SHADER_INT16)) != 0;
    case B::EbtFloat16:
        return (extensions & (arithmetic | EXPLICIT_FLOAT16 | AMD_GPU_SHADER_HALF_FLOAT)) != 0;
    default: return true;
    }
}

/**
 * @brief Checks the component domains of a numeric specialization conversion.
 * @param from Source component type.
 * @param to Destination component type.
 * @return Whether the conversion can be evaluated during specialization.
 */
bool SpecializationConversion(B from, B to) noexcept {
    return (Floating(from) && Floating(to)) ||
           (SpSpecializationInteger(from) && SpSpecializationInteger(to));
}

/**
 * @brief Determines whether a constructor with specialization arguments can remain constant.
 * @param call Constructor with its resolved operator and converted argument list.
 * @param first First value argument, if any.
 * @param extensions Extension bits active at the constructor.
 * @return Whether the result must retain a specialization expression.
 */
bool SpecializedConstructor(
    const IrAggregate& call,
    const IrNode*      first,
    ParserExtensions   extensions) noexcept {
    const auto& type      = call.type_;
    const bool  composite = (extensions & EXT_SPEC_CONSTANT_COMPOSITES) != 0;
    if (!composite &&
        (type.array_sizes_ != nullptr || type.matrix_cols_ != 0 ||
         (!SpSpecializationInteger(type.basic_type_) && type.basic_type_ != B::EbtFloat))) {
        return false;
    }
    if (!composite && type.basic_type_ == B::EbtFloat && type.vector_size_ == 1) {
        return false;
    }

    bool specializes = false;
    for (auto* entry = first; entry != nullptr; entry = entry->GetSibling()) {
        const auto& argument = static_cast<const IrTyped&>(*entry->GetTarget()).type_;
        const auto& q        = argument.qualifier_;
        if (!q.spec_constant_ && q.storage_ != IrStorageQualifier::EvqConst) {
            return false;
        }
        specializes |= q.spec_constant_;
    }
    return specializes;
}

/**
 * @brief Checks scalar, vector or matrix shapes with a numeric or Boolean constant payload.
 * @param type Constructor target or argument type.
 * @return Whether component-wise numeric conversion is defined for the shape.
 */
std::size_t Components(const IrType& type) noexcept {
    if (type.array_sizes_ != nullptr || type.vector1_ || type.coopvec_nv_ || type.coopmat_khr_ ||
        type.coopmat_nv_ || type.tensor_rank_arm_ != 0 ||
        (!Floating(type.basic_type_) &&
         (type.basic_type_ < B::EbtInt8 || type.basic_type_ > B::EbtUint64) &&
         type.basic_type_ != B::EbtBool)) {
        return 0;
    }

    if (type.matrix_cols_ != 0) {
        if (type.matrix_cols_ <= 4 && type.matrix_rows_ >= 2 && type.matrix_rows_ <= 4 &&
            Floating(type.basic_type_)) {
            return type.matrix_cols_ * type.matrix_rows_;
        }
        return 0;
    }

    return type.vector_size_ <= 4 ? type.vector_size_ : 0;
}

/**
 * @brief Converts one scalar without evaluating floating-to-integer casts outside their range.
 * @param component Source payload, including the double storage used for GLSL floats.
 * @param target Destination numeric or Boolean basic type.
 * @param converted Destination payload.
 * @param unsigned_fallback Set when a negative finite value is folded to unsigned zero.
 * @return Whether the conversion produced a compile-time value.
 */
bool ConvertComponent(
    const IrConstant& component,
    B                 target,
    IrConstant&       converted,
    bool&             unsigned_fallback) noexcept {
    return std::visit(
        [&](auto value) {
            using T = decltype(value);
            if constexpr (!std::is_arithmetic_v<T>) {
                return false;
            } else {
                if (target == B::EbtBool) {
                    converted = IrConstant(value != 0);
                    return true;
                }
                if (Floating(target)) {
                    converted = IrConstant(static_cast<double>(value));
                    return true;
                }

                std::uint64_t bits;
                if constexpr (std::is_floating_point_v<T>) {
                    const bool signed_target = target == B::EbtInt8 || target == B::EbtInt16 ||
                                               target == B::EbtInt || target == B::EbtInt64;
                    if (signed_target && value >= -0x1p63 && value < 0x1p63) {
                        bits = static_cast<std::uint64_t>(static_cast<std::int64_t>(value));
                    } else if (!signed_target && value >= 0.0 && value < 0x1p64) {
                        bits = static_cast<std::uint64_t>(value);
                    } else if (!signed_target && value < 0.0 && std::isfinite(value)) {
                        // GLSL leaves this result undefined. Select the pinned ARM reference's
                        // zero.
                        bits              = 0;
                        unsigned_fallback = true;
                    } else {
                        return false;
                    }
                } else {
                    bits = static_cast<std::uint64_t>(value);
                }

                switch (target) {
                case B::EbtInt8:   converted = SpIntegerConstant<signed char>(bits); break;
                case B::EbtUint8:  converted = SpIntegerConstant<unsigned char>(bits); break;
                case B::EbtInt16:  converted = SpIntegerConstant<short>(bits); break;
                case B::EbtUint16: converted = SpIntegerConstant<unsigned short>(bits); break;
                case B::EbtInt:    converted = SpIntegerConstant<int>(bits); break;
                case B::EbtUint:   converted = SpIntegerConstant<unsigned>(bits); break;
                case B::EbtInt64:  converted = SpIntegerConstant<long long>(bits); break;
                case B::EbtUint64: converted = SpIntegerConstant<unsigned long long>(bits); break;
                default:           return false;
                }
                return true;
            }
        },
        component.GetValue());
}
}

/**
 * @brief Tags a resolved constructor while keeping its explicit source type and arguments.
 * @param call Construction node from postfix syntax.
 * @param extensions Extension bits active at the constructor.
 */
void ParserState::ResolveConstructor(IrAggregate& call, ParserExtensions extensions) {
    auto* argument = FirstArgument(call);
    InferConstructorArray(call.type_, argument);
    const auto op = Constructor(call.type_);
    if (op != O::EOpNull) {
        call.op_ = op;
    }
    if (op != O::EOpConstructReference && call.type_.array_sizes_ != nullptr &&
        argument != nullptr && argument->GetSibling() == nullptr) {
        call.op_ = O::EOpConstructStruct;
    }

    if (call.op_ == O::EOpConstructTextureSampler && argument != nullptr) {
        auto& texture = static_cast<IrTyped&>(*argument->GetTarget()).type_;
        if (const auto* sampler = argument->GetSibling(); sampler != nullptr) {
            const auto& source = static_cast<const IrTyped&>(*sampler->GetTarget()).type_;
            if (source.basic_type_ == B::EbtSampler && source.sampler_.shadow_ &&
                texture.basic_type_ == B::EbtSampler) {
                // The combined sampler carries depth back to this texture operand.
                texture.sampler_.shadow_ = true;
            }
        } else if (
            texture.array_sizes_ == nullptr && texture.vector_size_ == 2 &&
            (texture.basic_type_ == B::EbtUint || texture.basic_type_ == B::EbtInt)) {
            // Bindless handles reinterpret the existing two words as an opaque resource.
            call.op_ = O::EOpPackUint2x32;
            return;
        }
    }

    if (argument != nullptr && argument->GetSibling() == nullptr && Components(call.type_) != 0) {
        const auto& from = static_cast<const IrTyped&>(*argument->GetTarget()).type_;
        if (Components(from) != 0 && from.vector_size_ == call.type_.vector_size_ &&
            from.matrix_cols_ == call.type_.matrix_cols_ &&
            from.matrix_rows_ == call.type_.matrix_rows_ &&
            from.basic_type_ != call.type_.basic_type_) {
            call.op_ = O::EOpConvNumeric;
            if (from.qualifier_.spec_constant_ &&
                SpecializationConversion(from.basic_type_, call.type_.basic_type_)) {
                call.type_.qualifier_.storage_       = IrStorageQualifier::EvqConst;
                call.type_.qualifier_.spec_constant_ = true;
            }
            return;
        }
    }
    if ((specialization_declared_ || workgroup_specialized_) &&
        SpecializedConstructor(call, argument, extensions)) {
        call.type_.qualifier_.storage_       = IrStorageQualifier::EvqConst;
        call.type_.qualifier_.spec_constant_ = true;
    }
}

/**
 * @brief Applies explicit component casts or implicit conversions to aggregate elements.
 * @param operand Original constructor argument.
 * @param target Type being constructed.
 * @param only_argument Whether this argument is the only one.
 * @param slot Argument's zero-based position in the constructor.
 * @param extensions Numeric extensions active at the constructor.
 * @return Argument already in the target component type, or a conversion expression.
 */
IrTyped* ParserState::ConvertConstructorArgument(
    IrTyped&         operand,
    const IrType&    target,
    bool             only_argument,
    std::size_t      slot,
    ParserExtensions extensions) {
    const auto& from = operand.type_;
    if (target.array_sizes_ != nullptr) {
        if (target.array_sizes_->sizes_.size() == 1 && from.basic_type_ != target.basic_type_) {
            auto element         = target;
            element.array_sizes_ = nullptr;
            return ConvertInitializer(operand, element, extensions);
        }
        return &operand;
    }
    if (target.structure_ != nullptr && slot < target.structure_->size()) {
        if (const auto* field = (*target.structure_)[slot].type_;
            field != nullptr && from.basic_type_ != field->basic_type_) {
            return ConvertInitializer(operand, *field, extensions);
        }
        return &operand;
    }
    if ((target.coopmat_khr_ || target.coopmat_nv_) && only_argument && from.vector_size_ == 1 &&
        from.matrix_cols_ == 0 && Components(from) == 1) {
        return ConvertNumeric(operand, target.basic_type_, extensions);
    }
    if (target.coopvec_nv_) {
        return ConvertNumeric(operand, target.basic_type_, extensions);
    }
    if (from.basic_type_ == target.basic_type_) {
        if (essl_ || target_ >= GLSL_TARGET_VULKAN_1_0) {
            SpUpdateUnaryPrecision(operand);
        }
        return &operand;
    }
    if (Components(from) == 0 || Components(target) == 0) {
        return &operand;
    }
    if (only_argument && from.vector_size_ == target.vector_size_ &&
        from.matrix_cols_ == target.matrix_cols_ && from.matrix_rows_ == target.matrix_rows_) {
        return &operand;
    }
    if (only_argument && target.matrix_cols_ == 0 &&
        !SupportsConstant(target.basic_type_, extensions)) {
        return &operand;
    }

    if (from.matrix_cols_ != 0 && target.matrix_cols_ == 0 &&
        Floating(from.basic_type_) != Floating(target.basic_type_)) {
        // Extract the requested lanes before changing domains. Integer and Boolean matrices
        // cannot represent the intermediate result of a component-wise conversion.
        IrType shape;
        shape.basic_type_    = from.basic_type_;
        shape.vector_size_   = target.vector_size_;
        auto* selection      = arena_.Make<IrAggregate>(Constructor(shape));
        selection->syntax_   = IrSyntaxKind::IMPLICIT_CONSTRUCTOR;
        selection->type_     = shape;
        selection->location_ = operand.location_;
        selection->span_     = operand.span_;
        Attach(*selection, &operand);
        auto* value = FoldConstructor(*selection, extensions);
        return only_argument ? value : ConvertNumeric(*value, target.basic_type_, extensions, true);
    }

    return ConvertNumeric(operand, target.basic_type_, extensions, true);
}

/**
 * @brief Builds a component conversion with the same shape and source range as its operand.
 * @param operand Detached scalar, vector or matrix value.
 * @param target Result component type.
 * @param extensions Numeric extensions active at the conversion.
 * @param explicit_conversion Whether this unary operation is part of an explicit constructor.
 * @return Converted value or the operand when the shape is unsupported.
 */
IrTyped* ParserState::ConvertNumeric(
    IrTyped&         operand,
    B                target,
    ParserExtensions extensions,
    bool             explicit_conversion) {
    const auto& from  = operand.type_;
    const auto  count = Components(from);
    if (count == 0 || from.basic_type_ == target) {
        return &operand;
    }

    if (auto* constant = operand.As<IrConstantUnion>(); constant != nullptr &&
                                                        constant->const_array_.Size() == count &&
                                                        SupportsConstant(target, extensions)) {
        bool unsigned_fallback = false;
        if (count == 1) {
            // Literal scalars and scalar slices have a private payload while detached.
            auto        components = constant->const_array_;
            IrConstant& component  = components[0];
            if (ConvertComponent(component, target, component, unsigned_fallback)) {
                used_negative_float_to_unsigned_fallback_ |= unsigned_fallback;
                constant->type_.basic_type_                = target;
                constant->type_.qualifier_.no_contraction_ = false;
                constant->type_.qualifier_.precision_      = IrPrecisionQualifier::EpqNone;
                return constant;
            }
        } else {
            std::array<IrConstant, 16> values;
            bool                       folded = true;
            for (std::size_t i = 0; i < count && folded; ++i) {
                folded = ConvertComponent(
                    constant->const_array_[i], target, values[i], unsigned_fallback);
            }
            if (folded) {
                used_negative_float_to_unsigned_fallback_ |= unsigned_fallback;
                auto converted_type                       = from;
                converted_type.basic_type_                = target;
                converted_type.qualifier_.no_contraction_ = false;
                converted_type.qualifier_.non_uniform_    = false;
                converted_type.qualifier_.precision_      = IrPrecisionQualifier::EpqNone;
                return Constant(converted_type, values.data(), count, operand);
            }
        }
    }

    auto* result              = arena_.Make<IrUnary>(O::EOpConvNumeric);
    result->type_             = from;
    result->type_.basic_type_ = target;
    auto& qualifier           = result->type_.qualifier_;
    qualifier.storage_        = IrStorageQualifier::EvqTemporary;
    qualifier.no_contraction_ = false;
    qualifier.non_uniform_    = false;
    qualifier.precision_      = explicit_conversion && SpInfersNumericPrecision(target)
                                   ? from.qualifier_.precision_
                                   : IrPrecisionQualifier::EpqNone;
    if (qualifier.spec_constant_) {
        qualifier.layout_spec_constant_id_ = IrQualifier{}.layout_spec_constant_id_;
        qualifier.spec_constant_           = SpecializationConversion(from.basic_type_, target);
        if (qualifier.spec_constant_) {
            qualifier.storage_ = IrStorageQualifier::EvqConst;
        }
    }
    result->location_ = operand.location_;
    result->span_     = operand.span_;
    Attach(*result, &operand, IrChildRole::OPERAND);
    return result;
}

/**
 * @brief Builds a cooperative vector from converted components or another cooperative vector.
 * @param call Constructor holding its parameterized type and original spelling.
 * @param first First component expression or source cooperative vector.
 * @param extensions Numeric extensions active at the constructor.
 * @return Typed conversion, folded component payload, or the original constructor.
 */
IrTyped* ParserState::FoldCooperativeVectorConstructor(
    IrAggregate&     call,
    IrNode&          first,
    ParserExtensions extensions) {
    auto&       input  = static_cast<IrTyped&>(*first.GetTarget());
    const auto& type   = call.type_;
    const bool  single = first.GetSibling() == nullptr;
    if (single && input.type_.coopvec_nv_) {
        if (input.type_.basic_type_ == type.basic_type_) {
            return &call;
        }

        if (!call.RemoveChild(first)) {
            Fail("Cooperative vector operand did not belong to its constructor");
        }
        auto* conversion      = arena_.Make<IrUnary>(O::EOpConvNumeric);
        conversion->type_     = type;
        conversion->location_ = call.location_;
        conversion->span_     = call.span_;
        Attach(*conversion, &input, IrChildRole::OPERAND);
        return conversion;
    }

    const auto* parameters = type.type_parameters_;
    if (parameters == nullptr || parameters->array_sizes_ == nullptr ||
        parameters->array_sizes_->sizes_.size() != 1 || input.As<IrConstantUnion>() == nullptr ||
        !SupportsConstant(type.basic_type_, extensions)) {
        return &call;
    }

    const auto count = parameters->array_sizes_->sizes_.front().size_;
    if (count == 0 || count > static_cast<unsigned>(std::numeric_limits<int>::max())) {
        return &call;
    }

    std::size_t components = 0;
    for (auto* entry = &first; entry != nullptr; entry = entry->GetSibling()) {
        const auto* value = entry->GetTarget()->As<IrConstantUnion>();
        if (value == nullptr || value->type_.basic_type_ != type.basic_type_ ||
            value->const_array_.Size() != Components(value->type_) || components >= count) {
            return &call;
        }
        components += value->const_array_.Size();
    }
    const bool replicate = single && components == 1;
    if (!replicate && components < count) {
        return &call;
    }

    // Allocate the exact flattened size directly in the arena. Large vectors
    // need no temporary buffer, and scalar splats copy the source only once.
    auto* values = arena_.ArrayStorage<IrConstant>(count);
    if (replicate) {
        std::uninitialized_fill_n(values, count, input.As<IrConstantUnion>()->const_array_[0]);
    } else {
        std::size_t written = 0;
        for (auto* entry = &first; entry != nullptr; entry = entry->GetSibling()) {
            const auto& source = entry->GetTarget()->As<IrConstantUnion>()->const_array_;
            const auto  copied = std::min<std::size_t>(source.Size(), count - written);
            for (std::size_t i = 0; i < copied; ++i) {
                ::new (values + written++) IrConstant(source[i]);
            }
        }
    }
    return Constant(type, IrConstantArray(values, count), call);
}

/**
 * @brief Flattens ordinary scalar and vector constructors when their components are known.
 * @param call Typed constructor and original arguments.
 * @param extensions Numeric extensions active at the constructor.
 * @return Folded constant or the original call for additional semantic work.
 */
IrTyped* ParserState::FoldConstructor(IrAggregate& call, ParserExtensions extensions) {
    bool        unsigned_fallback = false;
    const auto& type  = call.type_;
    auto*       first = FirstArgument(call);
    if (type.coopvec_nv_ && type.array_sizes_ == nullptr && first != nullptr) {
        return FoldCooperativeVectorConstructor(call, *first, extensions);
    }
    if (call.syntax_ == IrSyntaxKind::CONSTRUCTOR && type.array_sizes_ == nullptr &&
        first != nullptr && first->GetSibling() == nullptr) {
        auto&       input = static_cast<IrTyped&>(*first->GetTarget());
        const auto& from  = input.type_;
        if (from.array_sizes_ == nullptr && from.matrix_cols_ == 0) {
            const bool uvec2 = (extensions & EXT_BUFFER_REFERENCE_UVEC2) != 0;
            if (type.basic_type_ == B::EbtReference) {
                if (from.basic_type_ == B::EbtUint64 && from.vector_size_ == 1) {
                    call.op_ = O::EOpConvUint64ToPtr;
                } else if (uvec2 && from.basic_type_ == B::EbtUint && from.vector_size_ == 2) {
                    call.op_ = O::EOpConvUvec2ToPtr;
                }
            } else if (from.basic_type_ == B::EbtReference) {
                if (call.op_ == O::EOpConstructUint64) {
                    call.op_ = O::EOpConvPtrToUint64;
                } else if (uvec2 && call.op_ == O::EOpConstructUVec2) {
                    call.op_ = O::EOpConvPtrToUvec2;
                }
            } else if (call.op_ == O::EOpConstructAccStruct && !from.vector1_) {
                if (from.basic_type_ == B::EbtUint64 && from.vector_size_ == 1) {
                    call.op_ = O::EOpConvUint64ToAccStruct;
                } else if (from.basic_type_ == B::EbtUint && from.vector_size_ == 2) {
                    call.op_ = O::EOpConvUvec2ToAccStruct;
                }
            }
            switch (call.op_) {
            case O::EOpConvPtrToUint64:
            case O::EOpConvUint64ToPtr:
            case O::EOpConstructReference:
                if (const auto* value = input.As<IrConstantUnion>();
                    value != nullptr && value->const_array_.Size() == 1 &&
                    std::holds_alternative<unsigned long long>(value->const_array_[0].GetValue())) {
                    return Constant(type, value->const_array_, call);
                }
                [[fallthrough]];
            case O::EOpConvUvec2ToPtr:
            case O::EOpConvPtrToUvec2:
            case O::EOpConvUint64ToAccStruct:
            case O::EOpConvUvec2ToAccStruct:  {
                if (!call.RemoveChild(*first)) {
                    Fail("Handle conversion operand did not belong to its constructor");
                }
                auto* cast      = arena_.Make<IrUnary>(call.op_);
                cast->type_     = type;
                cast->location_ = call.location_;
                cast->span_     = call.span_;
                Attach(*cast, &input, IrChildRole::OPERAND);
                return cast;
            }
            default: break;
            }
        }
    }
    if (call.syntax_ == IrSyntaxKind::CONSTRUCTOR && type.array_sizes_ == nullptr &&
        type.matrix_cols_ == 0 && !type.coopmat_khr_ && !type.coopmat_nv_ && first != nullptr &&
        first->GetSibling() == nullptr && !SupportsConstant(type.basic_type_, extensions)) {
        auto* input = static_cast<IrTyped*>(first->GetTarget());
        if (input->type_.basic_type_ != type.basic_type_) {
            // Narrow storage types build an ordinary 32-bit scalar or vector
            // first. The narrowing conversion precedes use in storage.
            auto       wide  = type;
            const auto basic = type.basic_type_;
            wide.basic_type_ = basic == B::EbtFloat16                          ? B::EbtFloat
                               : basic == B::EbtUint8 || basic == B::EbtUint16 ? B::EbtUint
                                                                               : B::EbtInt;
            if (!SpSameValueType(wide, input->type_)) {
                if (!call.RemoveChild(*first)) {
                    Fail("Storage constructor operand did not belong to its constructor");
                }
                auto* bridge      = arena_.Make<IrAggregate>(Constructor(wide));
                bridge->syntax_   = IrSyntaxKind::IMPLICIT_CONSTRUCTOR;
                bridge->type_     = wide;
                bridge->location_ = input->location_;
                bridge->span_     = input->span_;
                Attach(*bridge, input);
                Attach(call, FoldConstructor(*bridge, extensions));
            }
            call.op_ = O::EOpConvNumeric;
            return &call;
        }
    }
    if ((type.coopmat_khr_ || type.coopmat_nv_) && type.array_sizes_ == nullptr &&
        first != nullptr && first->GetSibling() == nullptr) {
        auto*       input  = static_cast<IrTyped*>(first->GetTarget());
        const auto& source = input->type_;
        const bool  matrix = source.coopmat_khr_ || source.coopmat_nv_;
        if (matrix && SpSameValueType(type, source)) {
            if (!call.RemoveChild(*first)) {
                Fail("Cooperative matrix copy operand did not belong to its constructor");
            }
            input->span_ = call.span_;
            return input;
        }

        // Cooperative matrix constants use one replicated scalar component.
        // A change of matrix use retains its constructor when the component
        // type is identical, even for an otherwise constant input.
        if (!matrix || source.basic_type_ != type.basic_type_) {
            if (const auto* value = input->As<IrConstantUnion>();
                value != nullptr && value->const_array_.Size() == 1 &&
                SupportsConstant(type.basic_type_, extensions)) {
                IrConstant component;
                if (ConvertComponent(
                        value->const_array_[0], type.basic_type_, component, unsigned_fallback)) {
                    used_negative_float_to_unsigned_fallback_ |= unsigned_fallback;
                    return Constant(type, &component, 1, call);
                }
            }
            if (matrix) {
                call.op_ = O::EOpConvNumeric;
            }
        }
        return &call;
    }
    if (first == nullptr || first->GetTarget()->As<IrConstantUnion>() == nullptr ||
        !SupportsConstant(type.basic_type_, extensions)) {
        return &call;
    }
    if (type.array_sizes_ != nullptr || type.basic_type_ == B::EbtStruct) {
        return FoldAggregateConstructor(call, first);
    }
    const auto size = Components(type);
    if (size == 0) {
        return &call;
    }

    std::array<IrConstant, 16> components;
    std::size_t                count = 0;
    const bool                 matrix_initializer =
        call.syntax_ == IrSyntaxKind::INITIALIZER_LIST && type.matrix_cols_ != 0;
    for (const auto* argument = first; argument != nullptr; argument = argument->GetSibling()) {
        const auto* value = argument->GetTarget()->As<IrConstantUnion>();
        if (value == nullptr || value->const_array_.Size() == 0 ||
            (count == size && !matrix_initializer) ||
            Components(value->type_) != value->const_array_.Size()) {
            return &call;
        }

        const auto& from = value->type_;
        if (type.matrix_cols_ != 0 && from.matrix_cols_ != 0) {
            if (argument != first || argument->GetSibling() != nullptr) {
                return &call;
            }

            // A matrix conversion preserves the overlapping columns and fills the rest as identity.
            for (unsigned column = 0; column < type.matrix_cols_; ++column) {
                for (unsigned row = 0; row < type.matrix_rows_; ++row) {
                    auto& lane = components[column * type.matrix_rows_ + row];
                    if (column < from.matrix_cols_ && row < from.matrix_rows_) {
                        if (!ConvertComponent(
                                value->const_array_[column * from.matrix_rows_ + row],
                                type.basic_type_,
                                lane,
                                unsigned_fallback)) {
                            return &call;
                        }
                    } else {
                        lane = IrConstant(column == row ? 1.0 : 0.0);
                    }
                }
            }
            used_negative_float_to_unsigned_fallback_ |= unsigned_fallback;
            return Constant(type, components.data(), size, call);
        }

        const auto copied = std::min(size - count, value->const_array_.Size());
        for (std::size_t i = 0; i < copied; ++i) {
            if (from.basic_type_ == type.basic_type_) {
                components[count++] = value->const_array_[i];
            } else if (!ConvertComponent(
                           value->const_array_[i],
                           type.basic_type_,
                           components[count++],
                           unsigned_fallback)) {
                return &call;
            }
        }
    }

    if (count == 1 && first->GetSibling() == nullptr) {
        if (type.matrix_cols_ == 0) {
            std::fill_n(components.begin() + 1, size - 1, components.front());
        } else {
            const auto diagonal = components.front();
            std::fill_n(components.begin(), size, IrConstant(0.0));
            for (unsigned i = 0; i < std::min(type.matrix_rows_, type.matrix_cols_); ++i) {
                components[i * (type.matrix_rows_ + 1)] = diagonal;
            }
        }
    } else if (count != size) {
        return &call;
    }

    used_negative_float_to_unsigned_fallback_ |= unsigned_fallback;
    return Constant(type, components.data(), size, call);
}

}
