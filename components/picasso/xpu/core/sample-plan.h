/**
 * @file sample-plan.h
 * @brief Device word layout for an integer-aligned image, mask or isolated layer.
 */

#ifndef XOS_PICASSO_XPU_CORE_SAMPLE_PLAN_H
#define XOS_PICASSO_XPU_CORE_SAMPLE_PLAN_H

#include "paint-source.h"
#include "pixel-source.h"
#include "../../geometry/raster-bounds.h"

#include <array>
#include <cstring>

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Packs six four-word vectors for explicit graphics APIs.
 * @details Pitches and offsets count pixels. The original target follows the
 * source only when an earlier render pass supplies the destination color.
 */
struct SamplePlan {
    /**
     * @brief Restrict destination reads to pixels that the source can cover.
     * @param source Translated image or cropped layer.
     * @param width Target width in pixels.
     * @param height Target height in pixels.
     * @return Visible intersection, or the whole attachment for transformed and backdrop sampling.
     */
    [[nodiscard]] static PixelRect
    Capture(const PixelSource& source, int width, int height) noexcept {
        if (source.paint_ || (source.layer_ && source.layer_->backdrop_)) {
            return {0, 0, width, height};
        }
        return Picasso::Detail::ClipRectangle(
            source.x_, source.y_, source.image_.Width(), source.image_.Height(), width, height);
    }

    /**
     * @brief Build the fragment constants without reading a device attachment.
     * @param source Borrowed image and resolved layer settings.
     * @param color Packed mask tint or replicated image opacity.
     * @param clear Pending target clear, absent when the old target must be captured.
     * @param pitch Source row stride in words.
     * @param parentPitch Original target row stride in words.
     * @param offset First word of the old target after any source padding.
     */
    SamplePlan(
        const PixelSource&           source,
        std::uint32_t                color,
        std::optional<std::uint32_t> clear,
        unsigned                     pitch,
        unsigned                     parentPitch,
        unsigned                     offset) noexcept
        : crop_{source.x_, source.y_, source.image_.Width(), source.image_.Height()},
          rows_{pitch, parentPitch, offset, unsigned(clear.has_value())},
          draw_{color, 0, source.mask_opacity_, clear.value_or(0)} {
        planes_ = {0, offset, parentPitch, source.layer_ ? source.layer_->shadow_color_ : 0u};
        const unsigned op =
            unsigned(source.layer_ ? source.layer_->operation_ : BlendOperator::SOURCE_OVER);
        /*
         * Zero selects image composition. A mask carries the same operator
         * plus one, leaving the next word available for its separate opacity.
         */
        if (const auto* paint = source.paint_) {
            draw_[0] = paint->ink_[0];
            draw_[1] = paint->DrawMode();
            draw_[2] = paint->ink_[1];
        } else if (source.mask_) {
            draw_[1] = op + 1;
        } else {
            draw_[2] = op;
        }
        if (const auto* effects = source.layer_) {
            adjustment_ = {
                effects->saturation_, effects->gain_, effects->bias_, effects->alpha_scale_};
            channels_ = {
                effects->shifts_[2],
                effects->shifts_[1],
                effects->shifts_[0],
                unsigned(effects->backdrop_.has_value())};
        }
    }

    /**
     * @brief Pack only visible input words into an already fenced staging range.
     * @param image Borrowed CPU image which may have padded rows.
     * @param output Writable storage for exactly width times height pixels.
     */
    static void Upload(const Image& image, std::byte* output) noexcept {
        for (int y = 0; y < image.Height(); ++y) {
            const auto row = image.Row(y);
            std::memcpy(output, row.data(), row.size_bytes());
            output += row.size_bytes();
        }
    }

    /**
     * @brief Signed destination origin and logical source dimensions.
     */
    std::array<int, 4> crop_;

    /**
     * @brief Source pitch, destination pitch, destination offset and clear flag.
     */
    std::array<unsigned, 4> rows_;

    /**
     * @brief Tint, source selector, coverage or blend operator, and target clear.
     */
    std::array<unsigned, 4> draw_;

    /**
     * @brief Saturation, RGB gain, bias and alpha scale in fixed-point units.
     */
    std::array<int, 4> adjustment_{256, 512, 0, 512};

    /**
     * @brief RGB bit offsets followed by the backdrop selector.
     */
    std::array<unsigned, 4> channels_{16, 8, 0, 0};

    /**
     * @brief Filtered source offset, backdrop offset, backdrop stride and shadow tint.
     */
    std::array<unsigned, 4> planes_;
};

static_assert(sizeof(SamplePlan) == 96);

}

#endif
