/**
 * @file bound-box.h
 * @brief Dashed selection bounds with separate visible and occluded edge colors.
 */

#ifndef NXR_RENDERABLE_BOUND_BOX_H
#define NXR_RENDERABLE_BOUND_BOX_H

#include "editor-guide.h"
#include "../core/color.h"
#include "../core/spatial/box-3.h"

namespace XOS::Nerion {

class Geometry;

/**
 * @brief Display local selection bounds with scene.CreateChild<BoundBox>(box).
 * @details SetBox stores a local box. Use SetFromObject for a snapshot of a
 * subtree's world bounds on a guide attached to the untransformed scene root.
 */
class BoundBox final : public EditorGuide {
public:

    /**
     * @brief Initialize a selection outline, defaulting to a centered two-unit cube.
     * @param box Node-local bounds. Empty bounds produce no draws.
     */
    explicit BoundBox(
        const Box3& box = Box3{
            {-1, -1, -1},
            { 1,  1,  1}
    });

    /**
     * @brief Change the edge buffer only if a corner changed.
     * @param box Node-local bounds.
     * @return This guide.
     */
    BoundBox& SetBox(const Box3& box);

    /**
     * @brief Restore the centered two-unit cube.
     * @return This guide.
     */
    BoundBox& SetDefaultBox();

    /**
     * @brief Measure the visible geometry of a subtree once, excluding this guide.
     * @param object Source object in world coordinates.
     * @return This guide.
     */
    BoundBox& SetFromObject(const Object3D& object);

    /**
     * @brief Read the current local bounds.
     * @return Borrowed box valid for the lifetime of this guide.
     */
    [[nodiscard]] const Box3& GetBox() const noexcept {
        return box_;
    }

    /**
     * @brief Toggle the outline independently of child visibility.
     * @param enabled True to display nonempty bounds.
     * @return This guide.
     */
    BoundBox& SetEnabled(bool enabled) noexcept {
        enabled_ = enabled;
        return *this;
    }

    /**
     * @brief Linear colors for visible and hidden strokes. Zero alpha skips that batch.
     */
    Color color_{1, 1, 1};
    Color hidden_color_{0.02416f, 0.02416f, 0.02416f};

    /**
     * @brief Stroke width and dash pattern in logical pixels at the box center.
     */
    float width_{1};
    float dash_size_{5};
    float gap_size_{5};

private:

    /**
     * @brief Retained local bounds, immutable segment stream and visibility.
     */
    Box3                            box_;
    std::shared_ptr<const Geometry> geometry_;
    bool                            enabled_{true};

    /**
     * @brief Place selection lines before manipulators regardless of child order.
     * @return True because both edge batches consume scene depth.
     */
    [[nodiscard]] bool UsesSceneDepth() const noexcept override {
        return true;
    }

    /**
     * @brief Draw hidden and visible fragments with complementary depth tests.
     * @param frame Camera and destination draw stream.
     * @param opacity Effective scene opacity.
     */
    void Record(const Detail::GuideFrame& frame, float opacity) const override;
};

}

#endif
