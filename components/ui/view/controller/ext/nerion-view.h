/**
 * @file nerion-view.h
 * @brief Embeds a retained Nerion scene or composition tree as a desktop UI element.
 */

#ifndef XOS_UI_VIEW_CONTROLLER_EXT_NERION_VIEW_H
#define XOS_UI_VIEW_CONTROLLER_EXT_NERION_VIEW_H

#include "../../base/element.h"
#include "../../../renderer/canvas-metrics.h"

#include <array>

#include "include/core/SkSurface.h"
#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::Nerion {
class Camera;
class Scene;
class View;
}

namespace XOS::UI {

/**
 * @brief Composites a 3D viewport alongside ordinary UI controls.
 * @details Call SetScene on the UI thread, attach the element and size it with layout.
 *          Call Invalidate after editing scene data. Ordinary UI repaints reuse the texture.
 */
class NerionView final : public Element {
public:

    /**
     * @brief Create an empty viewport without allocating a graphics device.
     */
    NerionView();

    /**
     * @brief Release the viewport and its retained scene references.
     */
    ~NerionView() override;

    /**
     * @brief Display a scene with a camera. Both handles are retained.
     * @param scene Scene retained until its replacement or view destruction.
     * @param camera Camera used to project this scene.
     * @throws std::invalid_argument If either handle is empty. Use SetContent({}) to clear.
     */
    void SetScene(
        std::shared_ptr<const Nerion::Scene>  scene,
        std::shared_ptr<const Nerion::Camera> camera);

    /**
     * @brief Install a Nerion view tree, including SceneView or SkiaView layers, or clear it.
     * @param root Owned composition root, or an empty handle to clear the viewport.
     */
    void SetContent(std::shared_ptr<const Nerion::View> root);

    /**
     * @brief Return diagnostics for the most recent failed paint. Invalidate retries it.
     * @return Diagnostic borrowed until the next invalidation or paint.
     */
    [[nodiscard]] const std::string& GetLastError() const noexcept {
        return error_;
    }

private:

    /**
     * @brief Mark the GPU target stale without submitting any rendering from the caller.
     */
    void OnContentInvalidated() noexcept override;

    /**
     * @brief Refresh the backing when needed and composite it using the element's clip and opacity.
     * @param canvas Current UI paint destination.
     * @param bounds Logical destination rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Provide a usable viewport when no explicit or flex size is supplied.
     * @return Preferred size in logical layout points.
     */
    [[nodiscard]] SkSize MeasureContent() const noexcept override;

    /**
     * @brief Release the old device's borrowed image and reusable render targets.
     */
    void ReleaseBacking() noexcept;

    /**
     * @brief Composition root kept alive across submission and application callbacks.
     */
    std::shared_ptr<const Nerion::View> content_;

    /**
     * @brief Reusable single-sample outputs. A tile can pin an older frame across updates.
     */
    std::array<sk_sp<SkSurface>, 3> targets_;

    /**
     * @brief Last completed frame, shared safely with tiles recording this view.
     */
    sk_sp<SkImage> image_;

    /**
     * @brief Device and geometry of the last paint attempt.
     */
    GrDirectContext::DirectContextID device_;

    /**
     * @brief Logical dimensions, resolution and pixel density of the last paint attempt.
     */
    CanvasMetrics metrics_;

    /**
     * @brief Last actionable paint error, empty after a successful draw.
     */
    std::string error_;

    /**
     * @brief Coalesces scene mutations between paints.
     */
    bool dirty_ = true;

    /**
     * @brief Protects the active submission when a Skia painter replaces its own content.
     */
    bool drawing_ = false;
};

}

#endif
