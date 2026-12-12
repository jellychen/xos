/**
 * @file sp-constant-value.cc
 * @brief Creates folded constants with exact-size payloads in the syntax arena.
 */

#include "sp-state.h"

namespace GLSL {

namespace {

/**
 * @brief Finishes a folded constant with compile-time storage and source provenance.
 * @param result New typed node.
 * @param source Original location and expression span.
 * @return Folded node ready for attachment.
 */
IrConstantUnion* FinishConstant(IrConstantUnion* result, const IrNode& source) noexcept {
    result->type_.qualifier_.storage_ = IrStorageQualifier::EvqConst;
    result->location_                 = source.location_;
    result->span_                     = source.span_;
    return result;
}

}

/**
 * @brief Keeps the semantic shape while setting compile-time storage and source information.
 * @param type Result type before setting constant storage.
 * @param values Precomputed contiguous component payload.
 * @param count Number of initialized components.
 * @param source Original source node.
 * @return New constant node and payload owned by this parse.
 */
IrConstantUnion* ParserState::Constant(
    const IrType&     type,
    const IrConstant* values,
    std::size_t       count,
    const IrNode&     source) {
    return FinishConstant(arena_.MakeConstant(type, values, count), source);
}

/**
 * @brief Creates a constant over an already initialized component range.
 * @param type Final value shape.
 * @param values Component range owned for the lifetime of the current parse.
 * @param source Location and span to retain on the folded node.
 * @return Constant expression with ordinary compile-time storage.
 */
IrConstantUnion*
ParserState::Constant(const IrType& type, const IrConstantArray& values, const IrNode& source) {
    return FinishConstant(arena_.MakeConstant(type, values), source);
}

/**
 * @brief Selects a contiguous subset from an arena-backed aggregate payload.
 * @param type Array element or structure field type.
 * @param value Existing flattened aggregate.
 * @param start First selected component.
 * @param count Number of selected components.
 * @return Constant whose scalar storage is independently writable.
 */
IrConstantUnion* ParserState::ConstantSlice(
    const IrType&          type,
    const IrConstantUnion& value,
    std::size_t            start,
    std::size_t            count) {
    if (count == 1) {
        return Constant(type, &value.const_array_[start], count, value);
    }
    // Multi-component slices never mutate their payload during folding. Every
    // source constant node remains alive in the arena until the parse resets.
    auto components = value.const_array_;
    return Constant(type, IrConstantArray(&components[start], count), value);
}

}
