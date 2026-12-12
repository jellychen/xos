/**
 * @file sp-builtin-bit-packing.cc
 * @brief Resolves integer packing, unpacking and same-width bit reinterpretation.
 */

#include "sp-state.h"
#include <algorithm>
#include <iterator>

namespace GLSL {

namespace {

using B = IrBasicType;
using O = IrOperatorKind;

/**
 * @brief Unary signature with optional lane preservation.
 */
struct BitPacking {
    /**
     * @brief Source built-in spelling.
     */
    std::string_view name_;

    /**
     * @brief Operation retained in the AST.
     */
    O op_;

    /**
     * @brief Expected component type.
     */
    B input_;

    /**
     * @brief Result component type.
     */
    B result_;

    /**
     * @brief Expected input lanes, or zero for any scalar or vector width.
     */
    unsigned input_lanes_;

    /**
     * @brief Result lanes, or zero to preserve input width.
     */
    unsigned result_lanes_;

    /**
     * @brief Whether the prototype is available only in the modern typed built-in set.
     */
    bool current_only_ = false;
};

/**
 * @brief Bit reinterpretation and historical packed forms, sorted by source spelling.
 */
constexpr BitPacking kNamedPacking[] = {
    {  "doubleBitsToInt64",   O::EOpDoubleBitsToInt64,  B::EbtDouble,   B::EbtInt64, 0, 0, false},
    { "doubleBitsToUint64",  O::EOpDoubleBitsToUint64,  B::EbtDouble,  B::EbtUint64, 0, 0, false},
    { "float16BitsToInt16",  O::EOpFloat16BitsToInt16, B::EbtFloat16,   B::EbtInt16, 0, 0, true},
    {"float16BitsToUint16", O::EOpFloat16BitsToUint16, B::EbtFloat16,  B::EbtUint16, 0, 0, true},
    {    "halfBitsToInt16",  O::EOpFloat16BitsToInt16, B::EbtFloat16,   B::EbtInt16, 0, 0, true},
    {   "halfBitsToUint16", O::EOpFloat16BitsToUint16, B::EbtFloat16,  B::EbtUint16, 0, 0, true},
    { "int16BitsToFloat16",  O::EOpInt16BitsToFloat16,   B::EbtInt16, B::EbtFloat16, 0, 0, true},
    {    "int16BitsToHalf",  O::EOpInt16BitsToFloat16,   B::EbtInt16, B::EbtFloat16, 0, 0, true},
    {  "int64BitsToDouble",   O::EOpInt64BitsToDouble,   B::EbtInt64,  B::EbtDouble, 0, 0, false},
    {      "packFloat2x16",       O::EOpPackFloat2x16, B::EbtFloat16,    B::EbtUint, 2, 1, false},
    {        "packInt2x16",         O::EOpPackInt2x16,   B::EbtInt16,     B::EbtInt, 2, 1, true},
    {        "packInt2x32",         O::EOpPackInt2x32,     B::EbtInt,   B::EbtInt64, 2, 1, false},
    {        "packInt4x16",         O::EOpPackInt4x16,   B::EbtInt16,   B::EbtInt64, 4, 1, true},
    {       "packUint2x16",        O::EOpPackUint2x16,  B::EbtUint16,    B::EbtUint, 2, 1, true},
    {       "packUint2x32",        O::EOpPackUint2x32,    B::EbtUint,  B::EbtUint64, 2, 1, false},
    {       "packUint4x16",        O::EOpPackUint4x16,  B::EbtUint16,  B::EbtUint64, 4, 1, true},
    {"uint16BitsToFloat16", O::EOpUint16BitsToFloat16,  B::EbtUint16, B::EbtFloat16, 0, 0, true},
    {   "uint16BitsToHalf", O::EOpUint16BitsToFloat16,  B::EbtUint16, B::EbtFloat16, 0, 0, true},
    { "uint64BitsToDouble",  O::EOpUint64BitsToDouble,  B::EbtUint64,  B::EbtDouble, 0, 0, false},
    {    "unpackFloat2x16",     O::EOpUnpackFloat2x16,    B::EbtUint, B::EbtFloat16, 1, 2, false},
    {      "unpackInt2x16",       O::EOpUnpackInt2x16,     B::EbtInt,   B::EbtInt16, 1, 2, true},
    {      "unpackInt2x32",       O::EOpUnpackInt2x32,   B::EbtInt64,     B::EbtInt, 1, 2, false},
    {      "unpackInt4x16",       O::EOpUnpackInt4x16,   B::EbtInt64,   B::EbtInt16, 1, 4, true},
    {     "unpackUint2x16",      O::EOpUnpackUint2x16,    B::EbtUint,  B::EbtUint16, 1, 2, true},
    {     "unpackUint2x32",      O::EOpUnpackUint2x32,  B::EbtUint64,    B::EbtUint, 1, 2, false},
    {     "unpackUint4x16",      O::EOpUnpackUint4x16,  B::EbtUint64,  B::EbtUint16, 1, 4, true},
};

static_assert([] {
    for (std::size_t i = 1; i < std::size(kNamedPacking); ++i) {
        if (kNamedPacking[i - 1].name_ >= kNamedPacking[i].name_) {
            return false;
        }
    }
    return true;
}());

/**
 * @brief Returns the bit width of a signed or unsigned GLSL integer.
 * @param basic Scalar GLSL type.
 * @return Integer width, or zero for another type family.
 */
constexpr unsigned IntegerBits(B basic) noexcept {
    switch (basic) {
    case B::EbtInt8:
    case B::EbtUint8:  return 8;
    case B::EbtInt16:
    case B::EbtUint16: return 16;
    case B::EbtInt:
    case B::EbtUint:   return 32;
    case B::EbtInt64:
    case B::EbtUint64: return 64;
    default:           return 0;
    }
}

/**
 * @brief Selects the integer component type at a supported packed width.
 * @param bits Result width established by the signature.
 * @param sign Whether the operand's integer family is signed.
 * @return Integer component type preserving the input's signedness.
 */
constexpr B IntegerType(unsigned bits, bool sign) noexcept {
    switch (bits) {
    case 8:  return sign ? B::EbtInt8 : B::EbtUint8;
    case 16: return sign ? B::EbtInt16 : B::EbtUint16;
    case 32: return sign ? B::EbtInt : B::EbtUint;
    case 64: return sign ? B::EbtInt64 : B::EbtUint64;
    default: return B::EbtVoid;
    }
}

}

/**
 * @brief Retains a typed operator for packing or reinterpreting one scalar or vector.
 * @param call Call to a bit-level built-in.
 * @param first First source argument.
 * @param extensions Numeric extensions active when the call was read.
 * @return Whether a matching prototype was available.
 */
bool ParserState::ResolveBitPackingBuiltin(
    IrAggregate&     call,
    const IrNode&    first,
    ParserExtensions extensions) const noexcept {
    const bool current_types = language_version_ >= (essl_ ? 310 : 450);
    const bool nv_types = !essl_ && language_version_ >= 150 && (extensions & NV_GPU_SHADER5) != 0;
    if ((!current_types && !nv_types) || first.GetSibling() != nullptr) {
        return false;
    }

    const auto  name  = std::string_view(call.name_);
    const auto& type  = static_cast<const IrTyped&>(*first.GetTarget()).type_;
    const auto  width = type.vector_size_;
    if (width == 0 || width > 4 || type.array_sizes_ != nullptr || type.matrix_cols_ != 0 ||
        type.vector1_ || type.coopvec_nv_ || type.coopmat_nv_ || type.coopmat_khr_ ||
        type.tensor_rank_arm_ != 0) {
        return false;
    }

    if (name == "pack16" || name == "pack32" || name == "pack64" || name == "unpack8" ||
        name == "unpack16" || name == "unpack32") {
        const bool packs  = name.front() == 'p';
        const auto suffix = name.substr(packs ? 4 : 6);
        const auto bits   = suffix == "8" ? 8u : suffix == "16" ? 16u : suffix == "32" ? 32u : 64u;
        const auto source_bits = IntegerBits(type.basic_type_);
        if (!current_types || source_bits == 0) {
            return false;
        }
        const bool sign = type.basic_type_ == IntegerType(source_bits, true);
        if (packs && (width == 2 || width == 4) && source_bits * width == bits) {
            call.op_ = bits == 16 ? O::EOpPack16 : bits == 32 ? O::EOpPack32 : O::EOpPack64;
            call.type_.basic_type_ = IntegerType(bits, sign);
            return true;
        }
        const auto lanes = source_bits / bits;
        if (!packs && width == 1 && (lanes == 2 || lanes == 4)) {
            call.op_ = bits == 8 ? O::EOpUnpack8 : bits == 16 ? O::EOpUnpack16 : O::EOpUnpack32;
            call.type_.basic_type_  = IntegerType(bits, sign);
            call.type_.vector_size_ = lanes;
            return true;
        }
        return false;
    }

    const auto* named = std::lower_bound(
        std::begin(kNamedPacking),
        std::end(kNamedPacking),
        name,
        [](const BitPacking& rule, std::string_view spelling) { return rule.name_ < spelling; });
    if (named == std::end(kNamedPacking) || named->name_ != name ||
        (named->current_only_ && !current_types) || type.basic_type_ != named->input_ ||
        (named->input_lanes_ != 0 && named->input_lanes_ != width)) {
        return false;
    }
    // The historical signed alias has scalar, two-lane and four-lane overloads.
    if (width == 3 && name == "halfBitsToInt16") {
        return false;
    }
    call.op_                = named->op_;
    call.type_.basic_type_  = named->result_;
    call.type_.vector_size_ = named->result_lanes_ != 0 ? named->result_lanes_ : width;
    return true;
}

}
