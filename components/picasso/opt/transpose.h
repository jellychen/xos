/**
 * @file transpose.h
 * @brief Cache-tiled rectangular pixel transpose.
 */
#ifndef XOS_PICASSO_OPT_TRANSPOSE_H
#define XOS_PICASSO_OPT_TRANSPOSE_H

#include <cstddef>
#include <cstdint>
#include <span>

namespace XOS::Picasso::Detail {

/**
 * @brief Transposes a nonoverlapping pixel rectangle with independent row strides.
 * @param source Readable rectangle origin.
 * @param sourceStride Source words per row.
 * @param target Writable transposed origin.
 * @param targetStride Destination words per row.
 * @param width Columns in the source rectangle.
 * @param height Rows in the source rectangle.
 */
void TransposePixels(
    std::span<const std::uint32_t> source,
    std::size_t                    sourceStride,
    std::span<std::uint32_t>       target,
    std::size_t                    targetStride,
    std::size_t                    width,
    std::size_t                    height) noexcept;

}
#endif
