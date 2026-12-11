/**
 * @file blur-workspace.h
 * @brief Caller-owned work memory for repeated CPU image filtering.
 */

#ifndef XOS_PICASSO_EFFECT_BLUR_WORKSPACE_H
#define XOS_PICASSO_EFFECT_BLUR_WORKSPACE_H

#include "gaussian-blur.h"

namespace XOS::Picasso {

/**
 * @brief Reuses storage between Gaussian passes and calls, including frames with changing pixels.
 * @details Use one workspace per concurrent operation. Destruction releases all retained memory.
 */
class BlurWorkspace {
public:

    /**
     * @brief Creates an empty workspace without allocating pixel storage.
     */
    BlurWorkspace() = default;

    /**
     * @brief Releases scratch memory and invalidates prepared weights.
     */
    void Release() noexcept {
        *this = BlurWorkspace{};
    }

private:

    friend class GaussianBlur;

    /**
     * @brief Filters complete rows with independent scratch for each participating worker.
     * @param input Native raster in row order.
     * @param output Equally sized destination.
     * @param width Pixel columns per row.
     * @param sigma Positive axis standard deviation.
     * @param quality Kernel selection.
     * @param edge Out-of-image extension.
     * @param transposeOutput Interleave tile transposition with the horizontal pass.
     */
    void FilterRows(
        std::span<const std::uint32_t> input,
        std::span<std::uint32_t>       output,
        std::size_t                    width,
        double                         sigma,
        BlurQuality                    quality,
        BlurEdge                       edge,
        bool                           transposeOutput = false);

    /**
     * @brief Obtains a tightly packed staging image for mapped or overlapping buffers.
     * @param width Visible columns.
     * @param height Visible rows.
     * @return Borrowed scratch until another size is requested or the workspace is released.
     */
    [[nodiscard]] Image& Packed(int width, int height) {
        if (!packed_ || packed_->Width() != width || packed_->Height() != height) {
            packed_.reset();
            packed_ = std::make_unique<Image>(width, height);
        }
        return *packed_;
    }

    /**
     * @brief Optional staging raster retained only after a strided or overlapping operation.
     */
    std::unique_ptr<Image> packed_;

    /**
     * @brief Intermediate raster for the transposed vertical pass.
     */
    std::unique_ptr<std::uint32_t[]> transposed_;

    /**
     * @brief Allocated words available in the intermediate raster.
     */
    std::size_t capacity_ = 0;

    /**
     * @brief Row tiles used while transposing horizontal output.
     */
    std::vector<std::uint32_t> bands_;

    /**
     * @brief Edge-extended input rows for active workers.
     */
    std::vector<std::uint32_t> padded_;

    /**
     * @brief Additional rows used only by box filtering.
     */
    std::vector<std::uint32_t> boxes_;

    /**
     * @brief Reusable coefficient tile, expanded source band and matrix output tile.
     */
    std::vector<float> matrix_scratch_;

    /**
     * @brief Normalized Gaussian weights for the most recent exact axis.
     */
    std::vector<double> weights_;

    /**
     * @brief Fixed-point coefficients for certifiable SIMD results.
     */
    std::vector<std::uint16_t> fixed_;

    /**
     * @brief Maximum SIMD quantization error in fixed-point units.
     */
    unsigned error_ = 0;

    /**
     * @brief Standard deviation for the retained exact weights, negative when invalid.
     */
    double sigma_ = -1.0;
};

}

#endif
