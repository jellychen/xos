/**
 * @file skin.h
 * @brief Joint nodes and inverse bind transforms for a mesh skin.
 */

#ifndef NXR_RENDER_SCENE_SKIN_H
#define NXR_RENDER_SCENE_SKIN_H

#include "object-3d.h"

namespace XOS::Nerion {

/**
 * @brief Share a skin among a model's primitives. The scene hierarchy owns the joint nodes.
 */
struct Skin {
    /**
     * @brief Joint nodes in the order addressed by the skinned vertex stream.
     */
    std::vector<std::weak_ptr<const Object3D>> joints_;

    /**
     * @brief Column-major matrices from the mesh's bind space into joint-local space.
     */
    std::vector<std::array<float, 16>> inverse_bind_;

    /**
     * @brief Palette capacity supported by the GLES 3.0 uniform-block path.
     */
    static constexpr std::size_t capacity_ = 256;
};

}  // namespace XOS::Nerion
#endif
