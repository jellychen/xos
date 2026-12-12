/**
 * @file types.h
 * @brief Maps GLSL shapes and folded literals to SPIR-V types and constants.
 */

#ifndef XOS_GLSL_EMITTER_SPIR_V_TYPES_H
#define XOS_GLSL_EMITTER_SPIR_V_TYPES_H

#include "module.h"

namespace XOS::Glsl::Detail {

/**
 * @brief Recognizes supported floating-point operation domains.
 * @param basic Resolved scalar type.
 * @return True for half, single and double precision.
 */
constexpr bool Floating(Basic basic) noexcept {
    return basic == Basic::EbtFloat || basic == Basic::EbtFloat16 || basic == Basic::EbtDouble;
}

/**
 * @brief Tests signedness independently of integer width.
 * @param basic Component domain.
 * @return True for signed integer domains.
 */
constexpr bool Signed(Basic basic) noexcept {
    return basic == Basic::EbtInt || basic == Basic::EbtInt64 || basic == Basic::EbtInt16 ||
           basic == Basic::EbtInt8;
}

/**
 * @brief Obtains a scalar's encoded width for arithmetic and storage operations.
 * @param basic Component domain.
 * @return Width in bits for numeric components, zero for other types.
 */
constexpr Word BitWidth(Basic basic) noexcept {
    switch (basic) {
    case Basic::EbtInt8:
    case Basic::EbtUint8:   return 8;
    case Basic::EbtInt16:
    case Basic::EbtUint16:
    case Basic::EbtFloat16: return 16;
    case Basic::EbtInt:
    case Basic::EbtUint:
    case Basic::EbtFloat:   return 32;
    case Basic::EbtInt64:
    case Basic::EbtUint64:
    case Basic::EbtDouble:  return 64;
    default:                return 0;
    }
}

/**
 * @brief Returns the binary encoding of positive one in a numeric domain.
 * @param basic Scalar type of the constant.
 * @return Component bits for the literal instruction.
 */
constexpr std::uint64_t OneBits(Basic basic) noexcept {
    if (basic == Basic::EbtDouble) {
        return 0x3ff0000000000000ull;
    }
    return basic == Basic::EbtFloat16 ? 0x3c00u : basic == Basic::EbtFloat ? 0x3f800000u : 1u;
}

/**
 * @brief Rounds binary64 directly to binary16 with ties to even.
 * @param number Folded floating-point value.
 * @return Zero-extended half payload including signed zero, infinities and quiet NaNs.
 */
Word HalfBits(double number) noexcept;

/**
 * @brief Resolves a scalar or vector type.
 * @param module Translation state.
 * @param basic Component domain.
 * @param width Number of lanes.
 * @param node Source location for errors.
 * @return Shared type ID.
 * @throws Codegen::Diagnostic For unsupported component types.
 */
Word Numeric(Module& module, Basic basic, Word width, const IrNode& node);

/**
 * @brief Creates a scalar literal from its binary payload.
 * @param module Translation state.
 * @param basic Component domain.
 * @param bits Raw scalar bits, zero or one for booleans.
 * @param node Source expression.
 * @return Shared constant ID.
 */
Word Literal(Module& module, Basic basic, std::uint64_t bits, const IrNode& node);

/**
 * @brief Reads a constant index without narrowing negative values.
 * @param node Index or layout expression.
 * @return Nonnegative literal.
 * @throws Codegen::Diagnostic For nonconstant or negative operands.
 */
Word Index(const IrNode& node);

/**
 * @brief Resolves a Vulkan image type before optional sampler pairing.
 * @param module Destination module and required capabilities.
 * @param type GLSL image or sampler type including its format qualifier.
 * @param node Location of the declaration or use.
 * @return Interned OpTypeImage result.
 * @throws Codegen::Diagnostic If a dimension or format is unsupported.
 */
Word ImageType(Module& module, const IrType& type, const IrNode& node);

/**
 * @brief Maps an ordinary value or a combined sampler to a module type.
 * @param module Translation state.
 * @param type Resolved type.
 * @param node Source location.
 * @param level Outer array dimensions already consumed by a composite transfer.
 * @return Shared type ID.
 * @throws Codegen::Diagnostic For unsupported shapes or resources.
 */
Word TypeId(Module& module, const IrType& type, const IrNode& node, unsigned level = 0);

/**
 * @brief Emits a scalar specialization constant without interning the overridable result.
 * @param module Translation state.
 * @param symbol Constant declaration with a resolved default value.
 * @throws Codegen::Diagnostic For unsupported shapes or nonliteral defaults.
 */
void Specialization(Module& module, const IrSymbol& symbol);

/**
 * @brief Rebuilds folded vectors and matrices in column order.
 * @param module Translation state.
 * @param node Typed constant node.
 * @return Shared constant ID.
 * @throws Codegen::Diagnostic If the payload does not fit the shape.
 */
Word Constant(Module& module, const IrConstantUnion& node);

}

#endif
