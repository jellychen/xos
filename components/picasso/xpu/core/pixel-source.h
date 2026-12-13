/**
 * @file pixel-source.h
 * @brief Device-aligned premultiplied samples for a single mesh pass.
 */

#ifndef XOS_PICASSO_XPU_CORE_PIXEL_SOURCE_H
#define XOS_PICASSO_XPU_CORE_PIXEL_SOURCE_H

#include "instance.h"
#include "../../images/image.h"
#include "../../geometry/region.h"

#include <optional>

namespace XOS::Picasso::Xpu::Detail {

class Device;
struct LayerEffects;
struct PaintSource;

/**
 * @brief Borrow a top-down image until the encoder copies its samples.
 */
struct PixelSource {
    /**
     * @brief Native premultiplied ARGB rows, including any stride padding.
     */
    const Image& image_;

    /**
     * @brief Device column of the first source pixel.
     */
    int x_;

    /**
     * @brief Device row of the first source pixel.
     */
    int y_;

    /**
     * @brief Use only source alpha to modulate the painted mesh.
     */
    bool mask_ = false;

    /**
     * @brief Borrowed through submission only, null for ordinary image sampling.
     */
    const LayerEffects* layer_ = nullptr;

    /**
     * @brief Composite the masked source before interpolating with clip coverage.
     */
    bool clip_after_blend_ = false;

    /**
     * @brief Opacity to multiply by a borrowed alpha mask before tinting.
     */
    unsigned mask_opacity_ = 255;

    /**
     * @brief Borrow the preceding child pass instead of reading image pixels on the CPU.
     * @details Only valid on the same backend and queue until the parent submits its draw.
     */
    const Device* attachment_ = nullptr;

    /**
     * @brief Optional initial clear of a complete child pass encoded by its parent.
     */
    std::optional<std::uint32_t> initial_ = std::nullopt;

    /**
     * @brief Small child stream borrowed until the parent finishes command encoding.
     */
    std::span<const Instance> strips_{};

    /**
     * @brief Optional per-fragment paint description, valid until submission returns.
     */
    const PaintSource* paint_ = nullptr;

    /**
     * @brief Optional integer damage region intersected with an analytic clip.
     */
    const Region* damage_ = nullptr;

    /**
     * @brief Root-to-attachment displacement of a device-space damage region.
     */
    int dx_ = 0, dy_ = 0;
};

}

#endif
