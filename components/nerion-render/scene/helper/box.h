/**
 * @file box.h
 * @brief Track a scene subtree's world bounds without extending its lifetime.
 */

#ifndef NXR_RENDER_SCENE_HELPER_BOX_H
#define NXR_RENDER_SCENE_HELPER_BOX_H

#include "../../renderable/line.h"

namespace XOS::Nerion {

/**
 * @brief Track a scene subtree's world bounds without extending its lifetime.
 * @details Attach to a Scene with CreateChild<BoxHelper>().
 */
class BoxHelper final : public Line {
public:

    /**
     * @brief Create an outline. Call Update after moving or editing the source.
     * @param object Weakly observed scene node.
     * @param color Edge tint.
     */
    explicit BoxHelper(const std::shared_ptr<const Object3D>& object, Color color = {1, 1, 0});

    /**
     * @brief Switch to a different subtree and refresh immediately.
     * @param object New source. Null removes the displayed outline.
     */
    void SetFromObject(const std::shared_ptr<const Object3D>& object);

    /**
     * @brief Recompute edges, excluding this helper from its own source bounds.
     */
    void Update();

private:

    /**
     * @brief Non-owning link, including when the source is a parent of this helper.
     */
    std::weak_ptr<const Object3D> object_;
};

}  // namespace XOS::Nerion
#endif
