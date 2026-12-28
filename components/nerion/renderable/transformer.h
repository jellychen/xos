/**
 * @file transformer.h
 * @brief Screen-sized translation, rotation and scaling controls for scene objects.
 */

#ifndef NXR_RENDERABLE_TRANSFORMER_H
#define NXR_RENDERABLE_TRANSFORMER_H

#include "editor-control.h"

namespace XOS::Nerion {

/**
 * @brief Attach a local-axis manipulator with scene.CreateChild<Transformer>(mesh).
 * @details Place the control under the scene. Its pivot follows the target, independently
 * of the control's own parent transform. Forward view-local pointer positions in logical
 * pixels from the top left. Capture the pointer when PointerDown succeeds, release it
 * on PointerUp and call Cancel on capture loss. Invalidate retained views after changes.
 * Mutate controls and targets between frames on the scene owner thread.
 */
class Transformer final : public EditorControl {
public:

    /**
     * @brief Select the visible and interactive families of handles together.
     */
    enum class Mode : std::uint8_t {
        /**
         * @brief Display all fourteen operations when the camera resolves every axis.
         */
        ALL,

        /**
         * @brief Axis arrows, plane pads and the screen-space handle.
         */
        TRANSLATE,

        /**
         * @brief Local quarter arcs with a full circle for the active rotation.
         */
        ROTATE,

        /**
         * @brief Independent axis knobs and the uniform scale ring.
         */
        SCALE
    };

    /**
     * @brief Construct an unattached control or follow an existing object.
     * @param target Optional weakly observed scene node.
     */
    explicit Transformer(const std::shared_ptr<Object3D>& target = {});

    /**
     * @brief Cancel the current edit before changing the target.
     * @param target Object to manipulate, or null to hide the handles.
     * @return This control for chained configuration.
     */
    Transformer& Attach(const std::shared_ptr<Object3D>& target);

    /**
     * @brief Reserve the center of the translation handles for a selectable symbol.
     * @param target Object to manipulate.
     * @param clearance Nonnegative logical radius to leave clear of arrows and plane pads.
     * @return This control.
     */
    Transformer& Attach(const std::shared_ptr<Object3D>& target, float clearance);

    /**
     * @brief Cancel any edit and release the weak selection.
     */
    void Detach();

    /**
     * @brief Lock the current weak selection.
     * @return Selected node, or null after removal of its last owner.
     */
    [[nodiscard]] std::shared_ptr<Object3D> Target() const noexcept;

    /**
     * @brief Show one family of handles or restore the complete tool.
     * @param mode New family. Changing families cancels the current edit.
     * @return This control.
     */
    Transformer& SetMode(Mode mode);
};

}

#endif
