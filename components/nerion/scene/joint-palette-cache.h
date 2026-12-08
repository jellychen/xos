/**
 * @file joint-palette-cache.h
 * @brief Shares a camera traversal's immutable skin transforms across imported primitives.
 */

#ifndef NXR_SCENE_JOINT_PALETTE_CACHE_H
#define NXR_SCENE_JOINT_PALETTE_CACHE_H

#include "../adapter/draw-pose.h"

#include <memory>
#include <vector>

namespace XOS::Nerion {

struct Skin;

namespace Detail {

/**
 * @brief Reuse the last joint palette within one scene traversal.
 * @details Create once per camera collection and call Capture() for each surviving primitive.
 * The scene keeps skins alive and their joint transforms stable during collection. The
 * resulting pose owns all matrices needed beyond collection.
 */
class JointPaletteCache final {
public:

    /**
     * @brief Freeze the joint palette and independent morph influences for a camera packet.
     * @param skin Binding kept alive by the scene, or null when the primitive is unskinned.
     * @param model World transform that defines the mesh-local joint coordinate space.
     * @param morph Active influences addressed by this primitive's geometry.
     * @return Immutable pose. Empty when the primitive has no active deformation.
     * @throws std::invalid_argument When the skin palette is invalid or a joint has expired.
     */
    [[nodiscard]] std::shared_ptr<const DrawPose>
    Capture(const Skin* skin, const Matrix& model, std::vector<glm::uvec4>&& morph);

private:

    /**
     * @brief Borrowed identity of the binding used to build the last palette.
     */
    const Skin* skin_{};

    /**
     * @brief Exact transform used to express the cached palette in mesh-local space.
     */
    Matrix model_{1.0f};

    /**
     * @brief Snapshot supplying the cached matrices, with any morphs used by its original draw.
     */
    std::shared_ptr<const DrawPose> pose_;
};

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
