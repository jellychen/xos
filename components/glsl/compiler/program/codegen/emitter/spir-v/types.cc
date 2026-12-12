/**
 * @file types.cc
 * @brief Maps GLSL shapes and folded literals to SPIR-V types and constants.
 */

#include "types.h"
#include "../../literals.h"

#include <bit>

namespace XOS::Glsl::Detail {

/**
 * @brief Resolves a scalar or vector type.
 * @param module Translation state.
 * @param basic Component domain.
 * @param width Number of lanes.
 * @param node Source location for errors.
 * @return Shared type ID.
 * @throws Codegen::Diagnostic For unsupported component types.
 */
Word Numeric(Module& module, Basic basic, Word width, const IrNode& node) {
    /*
     * Scalar type IDs are shared by vectors, matrices and literal constants.
     */
    if (width < 1 || width > 4 || Word(basic) > Word(Basic::EbtBool)) {
        Reject(node, Message::kNumericShape);
    }
    Word& cached = module.numeric_[Word(basic)][width];
    if (cached) {
        return cached;
    }
    Word scalar = 0;
    switch (basic) {
    case Basic::EbtVoid: scalar = Declare(module, kOpTypeVoid, {}); break;
    case Basic::EbtBool: scalar = Declare(module, kOpTypeBool, {}); break;
    case Basic::EbtFloat16:
        module.capabilities_ |= 1ull << kCapabilityFloat16;
        scalar = Declare(module, kOpTypeFloat, {16});
        break;
    case Basic::EbtDouble:
        module.capabilities_ |= 1ull << kCapabilityFloat64;
        scalar = Declare(module, kOpTypeFloat, {64});
        break;
    case Basic::EbtInt8:
    case Basic::EbtUint8:
    case Basic::EbtInt16:
    case Basic::EbtUint16:
    case Basic::EbtInt64:
    case Basic::EbtUint64: {
        const auto bits = BitWidth(basic);
        module.capabilities_ |= 1ull
                                << (bits == 64   ? kCapabilityInt64
                                    : bits == 16 ? kCapabilityInt16
                                                 : kCapabilityInt8);
        scalar = Declare(module, kOpTypeInt, {bits, Signed(basic)});
        break;
    }
    case Basic::EbtFloat: scalar = Declare(module, kOpTypeFloat, {32}); break;
    case Basic::EbtInt:
    case Basic::EbtUint:  scalar = Declare(module, kOpTypeInt, {32, basic == Basic::EbtInt}); break;
    default:              Reject(node, Message::kNumericType);
    }
    module.numeric_[Word(basic)][1] = scalar;
    cached = width == 1 ? scalar : Declare(module, kOpTypeVector, {scalar, width});
    return cached;
}

/**
 * @brief Creates a scalar literal from its binary payload.
 * @param module Translation state.
 * @param basic Component domain.
 * @param bits One 32-bit word, zero or one for booleans.
 * @param node Source expression.
 * @return Shared constant ID.
 */
Word Literal(Module& module, Basic basic, std::uint64_t bits, const IrNode& node) {
    /*
     * Boolean constants have distinct opcodes and no literal operand.
     */
    const Word type = Numeric(module, basic, 1, node);
    if (basic == Basic::EbtBool) {
        return Intern(module, bits ? kOpConstantTrue : kOpConstantFalse, type, {});
    }
    const Word payload[] = {Word(bits), Word(bits >> 32)};
    return Intern(module, kOpConstant, type, {payload, BitWidth(basic) == 64 ? 2u : 1u});
}

/**
 * @brief Reads a constant index without narrowing negative values.
 * @param node Index or layout expression.
 * @return Nonnegative literal.
 * @throws Codegen::Diagnostic For nonconstant or negative operands.
 */
Word Index(const IrNode& node) {
    if (const auto* constant = node.As<IrConstantUnion>();
        constant && constant->const_array_.Size() == 1) {
        /*
         * A selector may be signed even when it indexes unsigned data.
         */
        const auto& value = constant->const_array_[0].GetValue();
        if (auto* i = std::get_if<int>(&value); i && *i >= 0) {
            return Word(*i);
        }
        if (auto* i = std::get_if<unsigned>(&value)) {
            return *i;
        }
    }
    Reject(node, Message::kIntegerLiteral);
}

/**
 * @brief Resolves a Vulkan image type before optional sampler pairing.
 * @param module Destination module and required capabilities.
 * @param type GLSL image or sampler type including its format qualifier.
 * @param node Location of the declaration or use.
 * @return Interned OpTypeImage result.
 * @throws Codegen::Diagnostic If a dimension or format is unsupported.
 */
Word ImageType(Module& module, const IrType& type, const IrNode& node) {
    using F             = GLSL::IrLayoutFormat;
    const auto& sampler = type.sampler_;
    if ((!sampler.combined_ && !sampler.image_) || sampler.external_ || sampler.ms_ ||
        sampler.shadow_ || sampler.dim_ < IrSamplerDim::Esd1D ||
        sampler.dim_ > IrSamplerDim::EsdCube) {
        Reject(node, Message::kCombinedSampler);
    }
    /*
     * The source enumeration contains profile sentinels and a different order
     * for packed unsigned formats. Keep its mapping explicit.
     */
    constexpr Word kFormats[] = {0,  1,  2,  3,  4,  5,  0,  6,  7,  8,  9,  10, 11, 12, 13, 14,
                                 15, 16, 17, 18, 19, 20, 0,  21, 22, 23, 24, 0,  25, 26, 27, 28,
                                 29, 0,  0,  30, 31, 32, 33, 0,  35, 36, 34, 37, 38, 39};
    static_assert(std::size(kFormats) == Word(F::ElfR64ui));
    const auto index = Word(type.qualifier_.layout_format_);
    if (sampler.image_ && (index >= std::size(kFormats) || !kFormats[index])) {
        Reject(node, Message::kImageFormat);
    }
    const Word format = sampler.image_ ? kFormats[index] : 0;
    if (sampler.image_) {
        const auto expected = format < 21   ? Basic::EbtFloat
                              : format < 30 ? Basic::EbtInt
                                            : Basic::EbtUint;
        if (sampler.type_ != expected) {
            Reject(node, Message::kImageFormat);
        }
        if ((format >= 6 && format <= 20) || (format >= 25 && format <= 29) || format >= 34) {
            module.capabilities_ |= 1ull << kCapabilityStorageImageExtendedFormats;
        }
    }
    if (sampler.dim_ == IrSamplerDim::Esd1D) {
        module.capabilities_ |= 1ull
                                << (sampler.image_ ? kCapabilityImage1D : kCapabilitySampled1D);
    }
    if (sampler.dim_ == IrSamplerDim::EsdCube && sampler.arrayed_) {
        module.capabilities_ |=
            1ull << (sampler.image_ ? kCapabilityImageCubeArray : kCapabilitySampledCubeArray);
    }
    const Word dimension = Word(sampler.dim_) - Word(IrSamplerDim::Esd1D);
    const Word scalar    = Numeric(module, sampler.type_, 1, node);
    return Declare(
        module,
        kOpTypeImage,
        {scalar, dimension, 0, sampler.arrayed_, 0, sampler.image_ ? 2u : 1u, format});
}

/**
 * @brief Maps an ordinary value or a combined sampler to a module type.
 * @param module Translation state.
 * @param type Resolved type.
 * @param node Source location.
 * @param level Outer array dimensions already consumed by a composite transfer.
 * @return Shared type ID.
 * @throws Codegen::Diagnostic For unsupported shapes or resources.
 */
Word TypeId(Module& module, const IrType& type, const IrNode& node, unsigned level) {
    if (type.array_sizes_) {
        /*
         * Fixed interface arrays are nested from the innermost dimension out.
         */
        IrType element       = type;
        element.array_sizes_ = nullptr;
        Word        id       = TypeId(module, element, node);
        const auto& sizes    = type.array_sizes_->sizes_;
        if (level > sizes.size()) {
            Reject(node, Message::kArraySize);
        }
        for (auto it = sizes.rbegin(); it != sizes.rend() - level; ++it) {
            if (!it->size_ || (it->node_ && it->node_->type_.qualifier_.spec_constant_)) {
                Reject(node, Message::kArraySize);
            }
            id = Declare(
                module, kOpTypeArray, {id, Literal(module, Basic::EbtUint, it->size_, node)});
        }
        return id;
    }
    if (type.coopmat_khr_ || type.coopmat_nv_ || type.coopvec_nv_) {
        Reject(node, Message::kSpecializedType);
    }
    if (type.basic_type_ == Basic::EbtStruct && type.structure_) {
        /*
         * Structural sharing is safe for plain values. Buffer blocks receive
         * separate type IDs because their member decorations can differ.
         */
        Words fields{module.arena_};
        fields.reserve(type.structure_->size());
        for (const auto& field : *type.structure_) {
            if (!field.type_ || field.type_->basic_type_ == Basic::EbtSampler ||
                field.type_->basic_type_ == Basic::EbtAccStruct) {
                Reject(node, Message::kFieldType);
            }
            fields.push_back(TypeId(module, *field.type_, node));
        }
        return Intern(module, kOpTypeStruct, 0, fields);
    }
    if (type.basic_type_ == Basic::EbtRayQuery) {
        module.ray_query_ = true;
        return Declare(module, kOpTypeRayQueryKHR, {});
    }
    if (type.basic_type_ == Basic::EbtAccStruct) {
        const auto stage = module.program_.GetStage();
        if (stage < Stage::EShLangRayGen || stage > Stage::EShLangCallable) {
            module.ray_query_ = true;
        }
        return Declare(module, kOpTypeAccelerationStructureKHR, {});
    }
    if (type.basic_type_ == Basic::EbtSampler) {
        const Word image = ImageType(module, type, node);
        return type.sampler_.image_ ? image : Declare(module, kOpTypeSampledImage, {image});
    }
    if (type.matrix_cols_) {
        if (!Floating(type.basic_type_) || type.matrix_cols_ > 4 || type.matrix_rows_ > 4) {
            Reject(node, Message::kFloatMatrix);
        }

        /*
         * SPIR-V represents matrices as vectors of columns regardless of buffer layout.
         */
        const Word column = Numeric(module, type.basic_type_, type.matrix_rows_, node);
        return Declare(module, kOpTypeMatrix, {column, type.matrix_cols_});
    }
    return Numeric(module, type.basic_type_, type.vector_size_, node);
}

/**
 * @brief Rounds binary64 directly to binary16 with ties to even.
 * @param number Folded floating-point value.
 * @return Zero-extended half payload including signed zero, infinities and quiet NaNs.
 */
Word HalfBits(double number) noexcept {
    const auto bits     = std::bit_cast<std::uint64_t>(number);
    const Word sign     = Word(bits >> 48) & 0x8000u;
    const int  exponent = int((bits >> 52) & 0x7ffu) - 1023;
    const auto fraction = bits & ((1ull << 52) - 1);
    if (exponent > 15) {
        return sign | (exponent == 1024 && fraction ? 0x7e00u : 0x7c00u);
    }
    if (exponent < -25) {
        return sign;
    }
    /*
     * Align the implicit leading bit with the half mantissa. Subnormals
     * use a fixed exponent and must keep the extra discarded bits for rounding.
     */
    const unsigned shift    = exponent < -14 ? unsigned(28 - exponent) : 42;
    const auto     mantissa = (1ull << 52) | fraction;
    const auto     midway   = 1ull << (shift - 1);
    const Word     rounded  = Word((mantissa + midway - 1 + ((mantissa >> shift) & 1)) >> shift);
    const Word     base     = exponent < -14 ? 0u : Word(exponent + 14) << 10;
    return sign | (base + rounded);
}

/**
 * @brief Converts a folded component to its original binary representation.
 * @param basic Resolved component domain.
 * @param value Frontend literal.
 * @param node Source location.
 * @return Binary payload.
 * @throws Codegen::Diagnostic For inconsistent literal metadata.
 */
static std::uint64_t Bits(Basic basic, const IrConstantValue& value, const IrNode& node) {
    switch (basic) {
    case Basic::EbtDouble:
        if (const auto* v = std::get_if<double>(&value)) {
            return std::bit_cast<std::uint64_t>(*v);
        }
        break;
    case Basic::EbtInt64:
        if (const auto* v = std::get_if<long long>(&value)) {
            return std::uint64_t(*v);
        }
        break;
    case Basic::EbtUint64:
        if (const auto* v = std::get_if<unsigned long long>(&value)) {
            return *v;
        }
        break;
    case Basic::EbtInt8:
        if (const auto* v = std::get_if<signed char>(&value)) {
            return Word(*v);
        }
        break;
    case Basic::EbtUint8:
        if (const auto* v = std::get_if<unsigned char>(&value)) {
            return *v;
        }
        break;
    case Basic::EbtInt16:
        if (const auto* v = std::get_if<short>(&value)) {
            return Word(*v);
        }
        break;
    case Basic::EbtUint16:
        if (const auto* v = std::get_if<unsigned short>(&value)) {
            return *v;
        }
        break;
    case Basic::EbtFloat16:
        if (auto* v = std::get_if<double>(&value)) {
            return HalfBits(*v);
        }
        break;
    case Basic::EbtFloat:
        if (auto* v = std::get_if<double>(&value)) {
            return std::bit_cast<Word>(static_cast<float>(*v));
        }
        break;
    case Basic::EbtBool:
        if (auto* v = std::get_if<bool>(&value)) {
            return *v;
        }
        break;
    case Basic::EbtInt:
        if (auto* v = std::get_if<int>(&value)) {
            return Word(*v);
        }
        break;
    case Basic::EbtUint:
        if (auto* v = std::get_if<unsigned>(&value)) {
            return *v;
        }
        break;
    default: break;
    }
    Reject(node, Message::kConstantRepresentation);
}

/**
 * @brief Emits a scalar specialization constant without interning the overridable result.
 * @param module Translation state.
 * @param symbol Constant declaration with a resolved default value.
 * @throws Codegen::Diagnostic For unsupported shapes or nonliteral defaults.
 */
void Specialization(Module& module, const IrSymbol& symbol) {
    const auto& type   = symbol.type_;
    const Word  specId = type.qualifier_.layout_spec_constant_id_;
    if (type.qualifier_.storage_ != Storage::EvqConst ||
        specId == IrQualifier{}.layout_spec_constant_id_ || type.structure_ || type.array_sizes_ ||
        type.matrix_cols_ || type.vector_size_ != 1 || symbol.const_array_.Size() != 1) {
        Reject(symbol, Message::kSpecializedType);
    }
    const auto basic  = type.basic_type_;
    const Word scalar = Numeric(module, basic, 1, symbol);
    const Word id     = module.next_++;
    const auto bits   = Bits(basic, symbol.const_array_[0].GetValue(), symbol);
    if (basic == Basic::EbtBool) {
        Emit(module.definitions_, bits ? kOpSpecConstantTrue : kOpSpecConstantFalse, {scalar, id});
    } else {
        const Word payload[] = {Word(bits), Word(bits >> 32)};
        Append(
            module.definitions_,
            kOpSpecConstant,
            {scalar, id},
            {payload, BitWidth(basic) == 64 ? 2u : 1u});
    }
    Emit(module.annotations_, kOpDecorate, {id, kDecorationSpecId, specId});
    module.variables_[symbol.id_] = {id, kDirectValue};
}

/**
 * @brief Consumes a flattened constant in array, member and column order.
 * @param module Translation state.
 * @param node Original folded value.
 * @param type Current subobject type.
 * @param offset Next scalar in the flat payload.
 * @param level Consumed dimensions of the current array field.
 * @return Shared constant ID.
 * @throws Codegen::Diagnostic For incomplete or unsupported constant shapes.
 */
static Word Subobject(
    Module&                module,
    const IrConstantUnion& node,
    const IrType&          type,
    std::size_t&           offset,
    unsigned               level = 0) {
    const Word id    = TypeId(module, type, node, level);
    const bool array = type.array_sizes_ && level < type.array_sizes_->sizes_.size();
    if (array || type.structure_) {
        /*
         * Consume the flattened payload with a single cursor. Dimension
         * metadata stays shared across all children of an array.
         */
        Words members{module.arena_};
        if (array) {
            const auto count = type.array_sizes_->sizes_[level].size_;
            if (!count || count > node.const_array_.Size() - offset) {
                Reject(node, Message::kConstantDimensions);
            }
            members.reserve(count);
            for (Word i = 0; i < count; ++i) {
                members.push_back(Subobject(module, node, type, offset, level + 1));
            }
        } else {
            members.reserve(type.structure_->size());
            for (const auto& field : *type.structure_) {
                members.push_back(Subobject(module, node, *field.type_, offset));
            }
        }
        return Intern(module, kOpConstantComposite, id, members);
    }

    /*
     * A matrix has at most four columns of four components. Fixed arrays keep
     * these frequently used operands out of the module's monotonic workspace.
     */
    const Word rows    = type.matrix_cols_ ? type.matrix_rows_ : type.vector_size_;
    const Word columns = type.matrix_cols_ ? type.matrix_cols_ : 1;
    if (!rows || rows > 4 || columns > 4 || offset + rows * columns > node.const_array_.Size()) {
        Reject(node, Message::kConstantShape);
    }
    Word parts[4];
    for (Word column = 0; column < columns; ++column) {
        Word lanes[4];
        for (Word row = 0; row < rows; ++row) {
            const auto& value = node.const_array_[offset++].GetValue();
            lanes[row] =
                Literal(module, type.basic_type_, Bits(type.basic_type_, value, node), node);
        }
        parts[column] = rows == 1 ? lanes[0]
                                  : Intern(
                                        module,
                                        kOpConstantComposite,
                                        Numeric(module, type.basic_type_, rows, node),
                                        {lanes, rows});
    }
    return columns == 1 ? parts[0] : Intern(module, kOpConstantComposite, id, {parts, columns});
}

/**
 * @brief Verifies complete consumption of the folded payload.
 * @param module Translation state.
 * @param node Folded constant.
 * @return Shared constant ID.
 * @throws Codegen::Diagnostic If the payload has excess or missing components.
 */
Word Constant(Module& module, const IrConstantUnion& node) {
    std::size_t offset = 0;
    const Word  result = Subobject(module, node, node.type_, offset);
    if (offset != node.const_array_.Size()) {
        Reject(node, Message::kConstantData);
    }
    return result;
}

}
