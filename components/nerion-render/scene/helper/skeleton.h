/**
 * @file skeleton.h
 * @brief Display the live joint hierarchy of all skins in a subtree.
 */

#ifndef NXR_RENDER_SCENE_HELPER_SKELETON_H
#define NXR_RENDER_SCENE_HELPER_SKELETON_H

#include "../../renderable/line.h"

namespace XOS::Nerion {

/**
 * @brief Display the live joint hierarchy of all skins in a subtree.
 * @details Attach to a Scene with CreateChild<SkeletonHelper>().
 */
class SkeletonHelper final : public Line {
public:

    /**
     * @brief Discover skin joints below a mesh or model root.
     * @param object Weakly observed subtree. Call Update after advancing the mixer.
     */
    explicit SkeletonHelper(const std::shared_ptr<const Object3D>& object);

    /**
     * @brief Refresh the world-space joint positions and discard expired bindings.
     */
    void Update();

    /**
     * @brief Change bone endpoint colors and refresh the helper.
     * @param joint Color at the child joint.
     * @param parent Color at its parent.
     * @return This helper.
     */
    SkeletonHelper& SetColors(Color joint, Color parent);

private:

    /**
     * @brief Observed model root and the two ends of each bone gradient.
     */
    std::weak_ptr<const Object3D> object_;
    Color                         joint_{0, 0, 1};
    Color                         parent_{0, 1, 0};
};

}  // namespace XOS::Nerion
#endif
