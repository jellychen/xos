/**
 * @file baked-map.h
 * @brief Retain the decoding scale together with the image that defines it.
 */

#ifndef NXR_NERION_RENDER_SVM_BAKED_MAP_H
#define NXR_NERION_RENDER_SVM_BAKED_MAP_H

#include "../scene/texture.h"

#include <memory>

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable sampled data shared by material publications.
 */
struct BakedMap final {
    /**
     * @brief Linear color, packed material parameters or signed height derivatives.
     */
    std::shared_ptr<const Texture> texture_;

    /**
     * @brief UV height derivative per signed integer unit, zero for ordinary maps.
     */
    float derivative_unit_{};
};

}

#endif
