/**
 * @file gaussian-weights.h
 * @brief Discrete Gaussian coefficients shared by GPU filter passes.
 */

#ifndef XOS_PICASSO_XPU_CORE_GAUSSIAN_WEIGHTS_H
#define XOS_PICASSO_XPU_CORE_GAUSSIAN_WEIGHTS_H

#include "layer-effects.h"

#include <array>
#include <cmath>
#include <vector>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Cache the most recent symmetric kernel in four-word device uniform layout.
 */
class GaussianWeights {
public:

    /**
     * @brief Pack the direct coefficients into three 16-bit fractional limbs.
     * @param axis Nonempty direct kernel with support up to LayerEffects::halo_.
     * @return Center and positive taps as aligned four-word records, valid until the next call.
     * @throws std::bad_alloc On coefficient allocation failure.
     */
    [[nodiscard]] const unsigned* Resolve(Picasso::Detail::BlurAxis axis) {
        /*
         * Both axes frequently share the same kernel. Keep the normalized taps
         * and pack each unique coefficient once for all pixels in the dispatch.
         */
        if (axis != axis_) {
            const auto radius  = axis.Radius();
            const auto counts  = axis.window_ ? axis.Counts() : std::array<unsigned, 9>{};
            const auto divisor = axis.Divisor();
            if (!axis.window_) {
                Picasso::Detail::BoxKernel::MakeWeights(axis.sigma_, weights_);
            }
            /*
             * Use a strict lower bound on each rational coefficient. The error is at most
             * 17 * 255 / 2^48, below one step of any supported box sum.
             * Exact half ties therefore round down, as on the integer CPU path.
             */
            for (std::size_t i = 0; i <= radius; ++i) {
                const auto value = axis.window_
                                       ? ((std::uint64_t(counts[i]) << 48) - 1) / divisor
                                       : std::uint64_t(std::llround(weights_[radius + i] * 0x1p48));
                taps_[4 * i]     = unsigned(value & 65535);
                taps_[4 * i + 1] = unsigned((value >> 16) & 65535);
                taps_[4 * i + 2] = unsigned(value >> 32);
            }
            axis_ = axis;
        }
        return taps_.data();
    }

private:

    /**
     * @brief Reused double precision kernel in signed offset order.
     */
    std::vector<double> weights_;

    /**
     * @brief Coefficient key for the retained table, initially empty.
     */
    Picasso::Detail::BlurAxis axis_;

    /**
     * @brief Three 16-bit limbs per coefficient and one unused padding word.
     */
    std::array<unsigned, 4 * (LayerEffects::halo_ + 1)> taps_{};
};

}

#endif
