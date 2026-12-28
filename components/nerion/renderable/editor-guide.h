/**
 * @file editor-guide.h
 * @brief Camera-only scene nodes excluded from reflection and shadow capture.
 */

#ifndef NXR_RENDERABLE_EDITOR_GUIDE_H
#define NXR_RENDERABLE_EDITOR_GUIDE_H

#include "../scene/object-3d.h"

namespace XOS::Nerion {

namespace Detail {
struct GuideFrame;
}

/**
 * @brief Common scene traversal hook for controls, cursors and selection bounds.
 * @details Attach a concrete guide to the scene. It follows the same visibility,
 * layer and opacity rules as a mesh without changing world bounds or shadow maps.
 */
class EditorGuide : public Object3D {
public:

    /**
     * @brief Separate depth-tested edges from handles that must remain on top.
     * @return True for guides that compare against scene depth.
     */
    [[nodiscard]] virtual bool UsesSceneDepth() const noexcept {
        return false;
    }

    /**
     * @brief Append private display geometry to the current camera's final draw range.
     * @param frame Borrowed placement and packet destination for this camera.
     * @param opacity Effective opacity after parent traversal.
     */
    virtual void Record(const Detail::GuideFrame& frame, float opacity) const = 0;
};

}

#endif
