/**
 * @file canvas-layer.h
 * @brief Storage for a saved offscreen drawing layer.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_LAYER_H
#define XOS_PICASSO_CORE_CANVAS_LAYER_H

#include "canvas.h"

#if defined(XOS_PICASSO_HAS_XPU)
#include "../xpu/core/layer-effects.h"
#endif

namespace XOS::Picasso {

/**
 * @brief Stores an isolated crop and its restoration settings.
 */
class Canvas::Layer {
public:

    /**
     * @brief Describe a device crop or allocate a transient CPU tile.
     * @param width Crop width in pixels.
     * @param height Crop height in pixels.
     * @param device True for a device-owned attachment with no CPU backing store.
     * @throws std::bad_alloc If the transient raster cannot be allocated.
     */
    Layer(int width, int height, bool device)
        : content_(device ? Image(width, height, std::nullopt) : Image(width, height, 0)) {
    }

    /**
     * @brief Horizontal origin of the layer in the parent raster.
     */
    int x_ = 0;

    /**
     * @brief Vertical origin of the layer in the parent raster.
     */
    int y_ = 0;

    /**
     * @brief Borrowed destination into which this layer is restored.
     */
    Image* target_ = nullptr;

    /**
     * @brief CPU tile or logical dimensions of a native attachment.
     */
    Image content_;

    /**
     * @brief Optional owned backdrop captured from the parent.
     */
    std::unique_ptr<Image> background_;

    /**
     * @brief Precise clip applied when the layer is restored.
     */
    std::shared_ptr<const Path> output_clip_;

    /**
     * @brief Compositing and effect configuration retained until restore.
     */
    Paint paint_;

#if defined(XOS_PICASSO_HAS_XPU)
    /**
     * @brief Matched foreground and backdrop kernels retained across the save stack.
     */
    Xpu::Detail::LayerEffects effects_;

    /**
     * @brief Parent renderer borrowed until restore or discard of an isolated group.
     */
    Xpu::Detail::Renderer* parent_ = nullptr;
#endif
};

}

#endif
