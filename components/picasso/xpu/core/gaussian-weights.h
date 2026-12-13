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
     * @brief Quantize normalized double weights into three 16-bit fractional limbs.
     * @param sigma Positive direct-axis deviation with support up to LayerEffects::halo_.
     * @return Center and positive taps as aligned four-word records, valid until the next call.
     * @throws std::bad_alloc On coefficient allocation failure.
     */
    [[nodiscard]] const unsigned* Resolve(double sigma) {
        /*
         * Both axes frequently share the same sigma. Keep the normalized taps
         * and pack each unique coefficient once for all pixels in the dispatch.
         */
        if (sigma != sigma_) {
            Picasso::Detail::BoxKernel::MakeWeights(sigma, weights_);
            const auto radius = weights_.size() / 2;
            for (std::size_t i = 0; i <= radius; ++i) {
                const auto value = std::uint64_t(std::llround(weights_[radius + i] * 0x1p48));
                taps_[4 * i]     = unsigned(value & 65535);
                taps_[4 * i + 1] = unsigned((value >> 16) & 65535);
                taps_[4 * i + 2] = unsigned(value >> 32);
            }
            sigma_ = sigma;
        }
        return taps_.data();
    }

private:

    /**
     * @brief Reused double precision kernel in signed offset order.
     */
    std::vector<double> weights_;

    /**
     * @brief Last positive standard deviation, or zero before first use.
     */
    double sigma_ = 0;

    /**
     * @brief Three 16-bit limbs per coefficient and one unused padding word.
     */
    std::array<unsigned, 4 * (LayerEffects::halo_ + 1)> taps_{};
};

}

#endif
