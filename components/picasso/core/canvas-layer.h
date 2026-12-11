/**
 * @file canvas-layer.h
 * @brief Storage for a saved offscreen drawing layer.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_LAYER_H
#define XOS_PICASSO_CORE_CANVAS_LAYER_H

#include "canvas.h"

namespace XOS::Picasso {

/**
 * @brief Stores an isolated crop and its restoration settings.
 */
class Canvas::Layer {
public:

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
     * @brief Owned raster storing the isolated foreground draws.
     */
    std::optional<Image> content_;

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
};

}

#endif
