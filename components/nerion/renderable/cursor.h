/**
 * @file cursor.h
 * @brief Camera-facing red and white position marker.
 */

#ifndef NXR_RENDERABLE_CURSOR_H
#define NXR_RENDERABLE_CURSOR_H

#include "editor-guide.h"

namespace XOS::Nerion {

/**
 * @brief Create a screen-sized crosshair with scene.CreateChild<Cursor>(position).
 * @details The center follows its parent. The ring and arms remain in logical
 * pixels even when an ancestor is rotated or scaled.
 */
class Cursor final : public EditorGuide {
public:

    /**
     * @brief Set the initial position in parent space.
     * @param position Local cursor position.
     */
    explicit Cursor(Vec3 position = {});

    /**
     * @brief Move the center without changing the shared stroke geometry.
     * @param x Parent-space X.
     * @param y Parent-space Y.
     * @param z Parent-space Z.
     * @return This cursor.
     */
    Cursor& SetPosition(float x, float y, float z) noexcept;

    /**
     * @brief Hide or show just the marker.
     * @param enabled True to display the cursor.
     * @return This cursor.
     */
    Cursor& SetEnabled(bool enabled) noexcept {
        enabled_ = enabled;
        return *this;
    }

    /**
     * @brief Alternating ring radius and stroke width in logical pixels.
     */
    float radius_{8};
    float width_{1};

private:

    /**
     * @brief Marker-only visibility, independent of the subtree.
     */
    bool enabled_{true};

    /**
     * @brief Place one shared unit crosshair at the projected point.
     * @param frame Current camera and packet list.
     * @param opacity Inherited node opacity.
     */
    void Record(const Detail::GuideFrame& frame, float opacity) const override;
};

}

#endif
