/**
 * @file filter-plan.h
 * @brief Ordered device filter dispatches over a packed pixel buffer.
 */

#ifndef XOS_PICASSO_XPU_CORE_FILTER_PLAN_H
#define XOS_PICASSO_XPU_CORE_FILTER_PLAN_H

#include "gaussian-weights.h"
#include "sample-plan.h"
#include "../backend/unsupported-operation.h"

#include <algorithm>
#include <bit>
#include <span>
#include <vector>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Describe one dispatch with disjoint input and output planes.
 */
struct FilterPass {
    /**
     * @brief Word offset, row stride in words, logical width and height.
     */
    std::array<unsigned, 4> input_;

    /**
     * @brief Output offset, tight pitch, dispatch width and height.
     */
    std::array<unsigned, 4> output_;

    /**
     * @brief Axis, radius, signed center displacement and clamp selector.
     */
    std::array<int, 4> window_;

    /**
     * @brief First Gaussian coefficient word, or zero for an odd box window.
     */
    unsigned coefficients_ = 0;
};

static_assert(sizeof(FilterPass) == 52);

/**
 * @brief Schedule separable byte-quantized filters without reading device pixels.
 * @details A layer can run at most three windows on each of two axes for
 * each of its foreground and backdrop. Only two temporary planes are live
 * at a time, in addition to a retained backdrop when both inputs are filtered.
 */
class FilterPlan {
public:

    /**
     * @brief Resolve aligned input planes and the intermediate storage they require.
     * @param plan Fragment parameters updated to refer to the final filter outputs.
     * @param effects Borrowed operations, null for plain images or masks.
     * @param bytes Occupied source and original parent byte range.
     * @param width Parent render target width.
     * @param height Parent render target height.
     * @throws UnsupportedOperation When the packed data exceeds shader addressing limits.
     */
    FilterPlan(
        SamplePlan&         plan,
        const LayerEffects* effects,
        std::uint64_t       bytes,
        unsigned            width,
        unsigned            height) {
        if (bytes > UINT32_MAX || bytes % 4) {
            throw UnsupportedOperation("GPU filter input exceeds byte addressing");
        }
        words_ = unsigned(bytes / 4);
        if (!effects || (!effects->matrix_ && !effects->content_ && !effects->backdrop_ &&
                         !effects->shadow_color_)) {
            return;
        }
        /*
         * Include the two remaining windows on the first pass of each axis.
         * A two-axis filter never needs both horizontal and vertical halos
         * in the same intermediate plane.
         */
        const auto     columns = unsigned(plan.crop_[2]), rows = unsigned(plan.crop_[3]);
        const unsigned guard = effects->fraction_[0] != 0 || effects->fraction_[1] != 0;
        /*
         * A zero-radius shadow still needs a translated input plane. A
         * one-tap window copies the source with transparent extension.
         */
        const bool translate = effects->shadow_color_ && !effects->content_;
        const auto front     = translate ? std::uint64_t(columns + guard) * (rows + guard)
                                         : Capacity(effects->content_, columns + guard, rows + guard);
        const auto back      = Capacity(effects->backdrop_, width, height);
        const auto stride    = std::max(front, back);
        const auto first     = Allocate(stride);
        const auto second    = Allocate(stride);
        const std::array<unsigned, 2> scratch{first, second};
        if (back) {
            const auto saved = front ? Allocate(std::uint64_t(width) * height) : 0u;
            plan.planes_[1]  = Append(
                *effects->backdrop_,
                {plan.rows_[2], plan.rows_[1], width, height},
                scratch,
                saved,
                {});
            plan.planes_[2] = width;
        }
        if (front) {
            constexpr Picasso::Detail::BoxKernel kIdentity{};
            plan.planes_[0] = Append(
                translate ? kIdentity : *effects->content_,
                {0, plan.rows_[0], columns, rows},
                scratch,
                0,
                effects->shift_,
                guard);
            plan.rows_[0] = columns + guard;
            if (effects->shadow_color_) {
                plan.planes_[1] = std::bit_cast<unsigned>(effects->fraction_[0]);
                plan.planes_[2] = std::bit_cast<unsigned>(effects->fraction_[1]);
            }
        }
        /*
         * Keep the matrix after every convolution coefficient table. The
         * sentinel cannot collide with a native packed channel bit offset.
         */
        if (effects->matrix_) {
            matrix_           = effects;
            plan.channels_[0] = UINT32_MAX;
            plan.channels_[1] = Allocate(LayerEffects::matrix_words_);
            tables_ += LayerEffects::matrix_words_;
        }
    }

    /**
     * @brief Query the packed storage requirement including coefficient tables.
     * @return Total size in bytes.
     */
    [[nodiscard]] std::uint64_t Bytes() const noexcept {
        return std::uint64_t(words_) * 4;
    }

    /**
     * @brief Obtain the upload suffix containing Gaussian and matrix coefficients.
     * @return Number of bytes occupied by all non-box coefficient tables.
     */
    [[nodiscard]] unsigned TableBytes() const noexcept {
        return tables_ * 4;
    }

    /**
     * @brief Prepare coefficient words before mapping the upload buffer.
     * @param weights Reusable device-local host coefficient cache.
     * @param data Retained staging array for this submission's tables.
     * @throws std::bad_alloc If coefficient storage cannot be allocated.
     */
    void Pack(GaussianWeights& weights, std::vector<unsigned>& data) const {
        data.resize(tables_);
        if (matrix_) {
            matrix_->PackMatrix(data.data() + tables_ - LayerEffects::matrix_words_);
        }
        for (unsigned i = 0; i < count_; ++i) {
            const auto& pass = passes_[i];
            if (pass.coefficients_) {
                const unsigned offset = pass.coefficients_ - (words_ - tables_);
                std::copy_n(
                    weights.Resolve(axes_[i]), 4 * (pass.window_[1] + 1), data.data() + offset);
            }
        }
    }

    /**
     * @brief Borrow dispatches in dependency order.
     * @return One record per active window.
     */
    [[nodiscard]] std::span<const FilterPass> Passes() const noexcept {
        return {passes_.data(), count_};
    }

private:

    /**
     * @brief Bound the largest intermediate across active axes.
     * @param kernel Validated Gaussian or three-box kernel.
     * @param width Input width.
     * @param height Input height.
     * @return Maximum word count, zero for an identity filter.
     */
    [[nodiscard]] static std::uint64_t Capacity(
        const std::optional<Picasso::Detail::BoxKernel>& kernel,
        unsigned                                         width,
        unsigned                                         height) noexcept {
        if (!kernel) {
            return 0;
        }
        const auto& x          = kernel->horizontal_;
        const auto& y          = kernel->vertical_;
        const auto  horizontal = x[0] ? (std::uint64_t(width) + 2 * (x[1] + x[2])) * height : 0;
        const auto  vertical   = y[0] ? (std::uint64_t(height) + 2 * (y[1] + y[2])) * width : 0;
        return std::max(horizontal, vertical);
    }

    /**
     * @brief Reserve a disjoint span of addressable words.
     * @param count Requested words before narrowing.
     * @return First word in the reserved range.
     * @throws UnsupportedOperation If a shader byte address would wrap.
     */
    [[nodiscard]] unsigned Allocate(std::uint64_t count) {
        if (count > UINT32_MAX / 4 - words_) {
            throw UnsupportedOperation("GPU filter scratch exceeds byte addressing");
        }
        const unsigned start = words_;
        words_ += unsigned(count);
        return start;
    }

    /**
     * @brief Append one source's axes, preserving full support until each last pass.
     * @param kernel Matched kernel and extension rule.
     * @param input Initial word offset, pitch and logical dimensions.
     * @param scratch Two reusable, nonoverlapping plane offsets.
     * @param saved Optional final destination surviving a subsequent foreground pass.
     * @param shift Integral source-space shadow displacement.
     * @param guard Extra row and column for bilinear shadow interpolation.
     * @return Word offset of the last filtered result.
     * @throws UnsupportedOperation If the coefficient tables exceed the address range.
     */
    [[nodiscard]] unsigned Append(
        const Picasso::Detail::BoxKernel& kernel,
        std::array<unsigned, 4>           input,
        std::array<unsigned, 2>           scratch,
        unsigned                          saved,
        std::array<int, 2>                shift,
        unsigned                          guard = 0) {
        const unsigned width = input[2], height = input[3];
        unsigned       slot = 0;
        for (int axis = 0; axis < 2; ++axis) {
            const auto& radii = axis ? kernel.vertical_ : kernel.horizontal_;
            if (!radii[0] && !guard && !shift[axis] && (axis || kernel.vertical_[0])) {
                continue;
            }
            const auto coefficients = kernel.direct_[axis];
            const int  windows      = coefficients || !radii[0] ? 1 : 3;
            int        padding      = 0;
            for (int i = 0; i < windows; ++i) {
                const int      remaining = i == 0 ? radii[1] + radii[2] : i == 1 ? radii[2] : 0;
                const int      delta     = remaining - padding + (i ? 0 : shift[axis]);
                const unsigned w         = width + guard + (axis ? 0 : 2 * remaining);
                const unsigned h         = height + (axis ? 2 * remaining + guard : 0);
                const bool     last      = i + 1 == windows && (axis || !kernel.vertical_[0]);
                auto&          pass      = passes_[count_];
                pass.input_              = input;
                pass.output_             = {last && saved ? saved : scratch[slot], w, w, h};
                pass.window_             = {axis, radii[i], delta, int(kernel.clamp_)};
                pass.coefficients_       = 0;
                if (coefficients) {
                    const unsigned size = 4 * (radii[i] + 1);
                    pass.coefficients_  = Allocate(size);
                    tables_ += size;
                    axes_[count_] = coefficients;
                }
                ++count_;
                input = pass.output_;
                slot ^= 1;
                padding = remaining;
            }
        }
        return input[0];
    }

    /**
     * @brief Maximum twelve active windows, populated in execution order.
     */
    std::array<FilterPass, 12> passes_;

    /**
     * @brief Direct coefficient key for each pass with a table.
     */
    std::array<Picasso::Detail::BlurAxis, 12> axes_;

    /**
     * @brief Number of valid entries in the pass array.
     */
    unsigned count_ = 0;

    /**
     * @brief Total addressable words including both inputs and temporary planes.
     */
    unsigned words_ = 0;

    /**
     * @brief Optional color transform borrowed from the draw until Pack completes.
     */
    const LayerEffects* matrix_ = nullptr;

    /**
     * @brief Trailing coefficient table size in words.
     */
    unsigned tables_ = 0;
};

}

#endif
