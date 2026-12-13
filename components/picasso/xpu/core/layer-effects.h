/**
 * @file layer-effects.h
 * @brief Resolved layer operations borrowed by one device submission.
 */

#ifndef XOS_PICASSO_XPU_CORE_LAYER_EFFECTS_H
#define XOS_PICASSO_XPU_CORE_LAYER_EFFECTS_H

#include "../../core/blend-operator.h"
#include "../../effect/box-kernel.h"
#include "../../effect/color-filter.h"
#include "../../effect/image-effects.h"

#include <bit>
#include <cmath>
#include <limits>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Collects integer filters applicable after the isolated layer has been painted.
 * @details An absent kernel means its source is already ready for composition.
 */
struct LayerEffects {
    /**
     * @brief Maximum total support per side of a 128-pixel device tile.
     */
    static constexpr int halo_ = 128;

    /**
     * @brief Resolves the exact fixed-point operation consumed by the fragment shader.
     * @param filter Borrowed color filter, or null for the identity transform.
     * @return False when a coefficient cannot be represented by a device float.
     */
    [[nodiscard]] bool SetColor(const ColorFilter* filter) noexcept {
        using Kind = ColorFilter::Kind;
        if (!filter) {
            return true;
        }
        switch (filter->kind_) {
        case Kind::OPACITY: {
            const double scaled = filter->matrix_[18] * 512;
            if (scaled != static_cast<int>(scaled)) {
                return SetMatrix(*filter);
            }
            alpha_scale_ = static_cast<int>(scaled);
            break;
        }
        case Kind::RGB_SCALE:
            gain_ = filter->gain_;
            bias_ = filter->bias_;
            break;
        case Kind::REMAP:      shifts_ = filter->shifts_; break;
        case Kind::MATRIX:     return SetMatrix(*filter);
        case Kind::GRAYSCALE:  saturation_ = 0; break;
        case Kind::SATURATION: saturation_ = filter->saturation_; break;
        case Kind::INVERT:     saturation_ = -1; break;
        case Kind::IDENTITY:   break;
        }
        return true;
    }

    /**
     * @brief Store the straight RGBA transform for programmable color passes.
     * @param filter Validated color transform with a row-major 4 by 5 matrix.
     * @return Whether all coefficients fit the device uniform representation.
     */
    [[nodiscard]] bool SetMatrix(const ColorFilter& filter) noexcept {
        auto& coefficients = matrix_.emplace();
        for (std::size_t i = 0; i < coefficients.size(); ++i) {
            if (std::abs(filter.matrix_[i]) > std::numeric_limits<float>::max()) {
                return false;
            }
            coefficients[i] = filter.matrix_[i];
        }
        return true;
    }

    /**
     * @brief Five float vectors, one guard vector and twenty signed coefficient pairs.
     */
    static constexpr unsigned matrix_words_ = 64;

    /**
     * @brief Pack four RGBA dot products and one bias vector in device order.
     * @param output Destination for matrix_words_ words, including the precise tie data.
     * @pre SetMatrix succeeded for this effect.
     */
    void PackMatrix(unsigned* output) const noexcept {
        for (unsigned row = 0; row < 4; ++row) {
            for (unsigned i = 0; i < 4; ++i) {
                output[row * 4 + i] = std::bit_cast<unsigned>(float((*matrix_)[row * 5 + i]));
            }
            output[16 + row] = std::bit_cast<unsigned>(float((*matrix_)[row * 5 + 4]));
            /*
             * Ambiguous half-byte values need the original coefficient bits.
             * Bound each dot product by the row norm before using a signed
             * 61-bit fractional grid. Large rows keep their float path.
             */
            const auto* coefficients = matrix_->data() + row * 5;
            double      norm         = 0;
            for (unsigned i = 0; i < 5; ++i) {
                norm += std::abs(coefficients[i]);
            }
            unsigned guard = 0;
            while (guard < 8 && norm < 1.995) {
                norm *= 2;
                ++guard;
            }
            output[20 + row] = norm < 3.99 ? guard : UINT32_MAX;
            for (unsigned i = 0; i < 5; ++i) {
                const auto fixed =
                    norm < 3.99 ? std::int64_t(std::ldexp(coefficients[i], 61 + guard)) : 0;
                const auto offset  = 24 + 2 * (row * 5 + i);
                output[offset]     = unsigned(fixed);
                output[offset + 1] = unsigned(std::uint64_t(fixed) >> 32);
            }
        }
    }

    /**
     * @brief Optional straight RGBA transform applied after spatial filtering.
     */
    std::optional<std::array<double, 20>> matrix_;

    /**
     * @brief Resolve a source-space image sequence without changing its quantization order.
     * @param effects Immutable filter sequence from the paint.
     * @param interpolate Whether the final shader can combine four tinted shadow taps.
     * @return True for a color operation, a blur or shadow, or either followed by one color.
     * @details Call on a fresh plan. Longer sequences require separate device passes.
     */
    [[nodiscard]] bool SetImage(const ImageEffects& effects, bool interpolate) noexcept {
        const auto& stages = effects.stages_;
        if (stages.empty() || stages.size() > 2) {
            return false;
        }
        /*
         * A general matrix or a color pass preceding the blur must retain
         * its own intermediate quantization. Never commute the two stages.
         */
        const auto* color = std::get_if<ColorFilter>(&stages.back());
        if ((stages.size() == 2 && !color) || !SetColor(color)) {
            return false;
        }
        if (color && stages.size() == 1) {
            return true;
        }
        auto* blur = std::get_if<GaussianBlur>(&stages.front());
        if (const auto* shadow = std::get_if<DropShadow>(&stages.front())) {
            /*
             * Fractional offsets interpolate tinted pixels. Only integral
             * displacements can be moved into the two filter sample origins.
             */
            const auto [x, y] = shadow->offset_;
            if (std::abs(x) > halo_ || std::abs(y) > halo_ ||
                (!interpolate && (std::trunc(x) != x || std::trunc(y) != y)) ||
                !(shadow->color_ >> 24)) {
                return false;
            }
            shadow_color_ = shadow->color_;
            shift_        = {int(std::ceil(x)), int(std::ceil(y))};
            fraction_     = {float(std::ceil(x) - x), float(std::ceil(y) - y)};
            blur          = &shadow->blur_;
        }
        content_ = Picasso::Detail::BoxKernel::ForBlur(blur, halo_);
        return content_.has_value();
    }

    /**
     * @brief Validate one filter before issuing any commands for a sampled image.
     * @param effects Ordered source-space operations retained by the paint.
     * @param steps Output passes in original order, each preserving byte quantization.
     * @param width Logical source width before placement.
     * @param height Logical source height before placement.
     * @return False if a coefficient or support exceeds the device representation.
     */
    [[nodiscard]] static bool PlanImage(
        const ImageEffects&        effects,
        std::vector<LayerEffects>& steps,
        int                        width,
        int                        height) {
        steps.reserve(effects.stages_.size());
        for (const auto& stage : effects.stages_) {
            auto& pass = steps.emplace_back();
            if (const auto* color = std::get_if<ColorFilter>(&stage)) {
                if (!pass.SetColor(color)) {
                    return false;
                }
                continue;
            }
            const auto* blur = std::get_if<GaussianBlur>(&stage);
            if (const auto* shadow = std::get_if<DropShadow>(&stage)) {
                const auto [x, y]   = shadow->offset_;
                const auto [rx, ry] = shadow->blur_.PixelSupport();
                if (!(shadow->color_ >> 24) || std::abs(x) >= double(width) + rx + 1 ||
                    std::abs(y) >= double(height) + ry + 1) {
                    steps.pop_back();
                    continue;
                }
                /*
                 * The mask has an extra row and column for the upper bilinear
                 * taps. The integer origin is folded into the two blur passes.
                 */
                if (std::max(width, height) > std::numeric_limits<int>::max() / 4 ||
                    std::max(rx, ry) > halo_ * 2) {
                    return false;
                }
                pass.shadow_color_ = shadow->color_;
                pass.shift_        = {int(std::ceil(x)), int(std::ceil(y))};
                pass.fraction_     = {float(std::ceil(x) - x), float(std::ceil(y) - y)};
                blur               = &shadow->blur_;
            }
            pass.content_ = Picasso::Detail::BoxKernel::ForBlur(blur, halo_);
            if (!pass.content_ && blur->PixelSupport() != std::pair{0, 0}) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Identify spatially independent filters and an optional identity backdrop.
     * @return True if no convolution or shadow is needed.
     */
    [[nodiscard]] bool IsPointwise() const noexcept {
        return !content_ && !shadow_color_ && operation_ <= BlendOperator::HSL_LUMINOSITY &&
               (!backdrop_ || (!backdrop_->horizontal_[0] && !backdrop_->vertical_[0]));
    }

    /**
     * @brief Fractional part of the inverse shadow translation for tinted samples.
     */
    std::array<float, 2> fraction_{};

    /**
     * @brief Premultiplied ARGB shadow tint, zero when drawing a normal layer.
     */
    std::uint32_t shadow_color_ = 0;

    /**
     * @brief Porter-Duff or artistic operation applied to the restored layer.
     */
    BlendOperator operation_ = BlendOperator::SOURCE_OVER;

    /**
     * @brief Integral shadow displacement in source columns and rows.
     */
    std::array<int, 2> shift_{};

    /**
     * @brief Apply before color adjustment and opacity.
     */
    std::optional<Picasso::Detail::BoxKernel> content_;

    /**
     * @brief Foreground resolution divisor when the device fuses reconstruction with restore.
     */
    unsigned scale_ = 1;

    /**
     * @brief Filter the saved attachment including samples outside the layer crop.
     */
    std::optional<Picasso::Detail::BoxKernel> backdrop_;

    /**
     * @brief Saturation in units of 1/256, or -1 for inversion.
     */
    int saturation_ = 256;

    /**
     * @brief Fixed-point RGB gain and alpha-scaled bias in units of 1/512.
     */
    int gain_ = 512, bias_ = 0;

    /**
     * @brief Alpha multiplier in units of 1/512, applied before layer opacity.
     */
    int alpha_scale_ = 512;

    /**
     * @brief Bit offsets for BGR channel selections, in native packed order.
     */
    std::array<unsigned, 3> shifts_{0, 8, 16};
};

}

#endif
