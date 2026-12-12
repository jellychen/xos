/**
 * @file ir-block-layout.h
 * @brief Shared physical layout rules for the parser and binary emitter.
 */

#ifndef GLSL_IR_BLOCK_LAYOUT_H
#define GLSL_IR_BLOCK_LAYOUT_H

#include "ir-type.h"

namespace GLSL {

/**
 * @brief Base alignment and occupied bytes before alignment of the following member.
 */
struct IrBlockLayout {
    /**
     * @brief Natural byte alignment, or zero when sizing is unavailable.
     */
    std::uint64_t alignment_ = 0;

    /**
     * @brief Bytes between the start and the end of the value.
     */
    std::uint64_t bytes_ = 0;

    /**
     * @brief Aligns a byte offset to the next multiple of the required base alignment.
     * @param bytes Offset or size already bounded by the IR's offset range.
     * @param alignment Positive byte alignment.
     * @return Rounded value in the wider intermediate domain.
     */
    static constexpr std::uint64_t Align(std::uint64_t bytes, std::uint64_t alignment) noexcept {
        return (bytes + alignment - 1) / alignment * alignment;
    }

    /**
     * @brief Sizes a standard buffer layout without materializing an expanded array or type graph.
     * @param type Member type at this level.
     * @param packing Effective block packing.
     * @param matrix Inherited matrix orientation, before applying a member override.
     * @param remaining Limits expanded traversal of repeatedly nested structure types.
     * @return Natural layout, with zero alignment when the shape is unresolved or too large.
     */
    static IrBlockLayout Measure(
        const IrType&   type,
        IrLayoutPacking packing,
        IrLayoutMatrix  matrix,
        unsigned&       remaining) noexcept;
};

}

#endif
