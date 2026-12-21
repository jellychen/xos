/**
 * @file checker-binding.h
 * @brief Factor the channel range of a procedural checker out of filtered color storage.
 */

#ifndef NXR_RENDER_SVM_CHECKER_BINDING_H
#define NXR_RENDER_SVM_CHECKER_BINDING_H

#include "../../core/color.h"
#include "../../scene/texture.h"

#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Preserve the linear color of each primary while retaining raw data for normal maps.
 */
struct CheckerBinding {
    /**
     * @brief Componentwise multiplier for the normalized color texture.
     */
    Color gain_;

    /**
     * @brief Normalized color view and unscaled data view of the same two-cell pattern.
     */
    std::shared_ptr<const Texture> color_, data_;
};

}  // namespace XOS::Nerion::Detail

#endif
