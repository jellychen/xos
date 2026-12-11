/**
 * @file gaussian-matrix.h
 * @brief Single-threaded blocked convolution for long Gaussian kernels on Apple silicon.
 */

#ifndef XOS_PICASSO_OPT_GAUSSIAN_MATRIX_H
#define XOS_PICASSO_OPT_GAUSSIAN_MATRIX_H

#include "../effect/gaussian-blur.h"

#include <span>
#include <vector>

namespace XOS::Picasso::Detail {

/**
 * @brief Computes an axis of exact byte-rounded Gaussian filtering with shared kernel tiles.
 * @param input Packed source rows, possibly identical to output for a non-transposed pass.
 * @param output Destination of equal size.
 * @param width Number of pixels in one input row.
 * @param weights Normalized double coefficients in ascending tap order.
 * @param edge Extension outside the scanline.
 * @param transpose Whether to store columns of the result as contiguous rows.
 * @param scratch Workspace retained by the caller between invocations.
 * @param padded Reusable native scanlines for resolving wide-kernel rounding boundaries.
 * @return True after writing the full pass, or false before writing if unavailable.
 */
[[nodiscard]] bool TryGaussianMatrix(
    std::span<const std::uint32_t> input,
    std::span<std::uint32_t>       output,
    std::size_t                    width,
    std::span<const double>        weights,
    BlurEdge                       edge,
    bool                           transpose,
    std::vector<float>&            scratch,
    std::vector<std::uint32_t>&    padded);

}

#endif
