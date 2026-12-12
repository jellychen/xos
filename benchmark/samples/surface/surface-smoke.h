/**
 * @file surface-smoke.h
 * @brief Shared retained-View fixture for native presentation hosts.
 */

#ifndef NXR_BENCHMARK_SURFACE_SMOKE_H
#define NXR_BENCHMARK_SURFACE_SMOKE_H

#include "../../../components/nerion/isolated.h"
#include "../../../components/nerion/scene/camera/perspective.h"
#include "../../../components/nerion/scene/mesh.h"
#include "../../../components/nerion/scene/scene.h"

#include <optional>
#include <string_view>

namespace XOS::Nerion::Benchmark {

/**
 * @brief Keep a single device, scene and independently painted HUD across host surface changes.
 */
class SurfaceSmoke final {
public:

    /**
     * @brief Create the authored scene and attachable renderer on the host's UI thread.
     * @param options Explicit graphics backend and optional ANGLE runtime directory.
     * @param skia Whether to require a separately painted Skia HUD in the fixture.
     * @param surface Optional native window to exercise automatic device selection at startup.
     */
    SurfaceSmoke(const IsolatedOptions& options, bool skia, std::optional<Surface> surface = {});

    /**
     * @brief Attach the platform window or layer while the host still owns it.
     * @param surface Native presentation object for this renderer.
     */
    void Attach(const Surface& surface);

    /**
     * @brief Propagate the current physical extent and logical scale.
     * @param size Host framebuffer extent, measured in pixels.
     * @param scale Backing pixels per logical point.
     */
    void Resize(PixelSize size, float scale);

    /**
     * @brief Render or present the saved color attachments into the current drawable.
     * @param paintScene Whether to update automatic layers before composition.
     * @return True when the backend accepted a presentation.
     */
    [[nodiscard]] bool Present(bool paintScene);

    /**
     * @brief Present the same scene directly without consuming its retained View or HUD.
     * @return True when the backend accepted a standalone presentation.
     */
    [[nodiscard]] bool PresentStandalone();

    /**
     * @brief Present the full-size scene from its retained display-resolved attachment.
     * @param paintScene Whether to render now or present its completed image again.
     * @return True when the backend accepted the presentation.
     */
    [[nodiscard]] bool PresentRetainedScene(bool paintScene);

    /**
     * @brief Change the center mesh on the CPU without refreshing its retained image.
     */
    void ChangeSceneColor();

    /**
     * @brief Repaint only the 3D layer and leave the HUD's backing image intact.
     */
    void UpdateScene();

    /**
     * @brief Check the retained color attachment and HUD as a separate offscreen composite.
     * @param updated Whether the center geometry should have its second color.
     */
    void VerifyRetained(bool updated);

    /**
     * @brief Detach and confirm that compose-only presentation is skipped without a drawable.
     */
    void Detach();

    /**
     * @brief Verify that a temporarily empty extent skips presentation and restore the extent.
     */
    void VerifyEmptyExtent();

    /**
     * @brief Report the backend actually selected for the window lifecycle.
     * @return Concrete graphics backend used by this fixture.
     */
    [[nodiscard]] Backend SelectedBackend() const noexcept {
        return renderer_.GetBackend();
    }

    /**
     * @brief Report the device used for the completed lifecycle.
     * @return Driver name borrowed from the retained renderer.
     */
    [[nodiscard]] std::string_view Driver() const noexcept;

    /**
     * @brief Borrow the active renderer for additional host-scheduled animation samples.
     * @return Renderer valid until the fixture is destroyed.
     */
    [[nodiscard]] Isolated& Renderer() noexcept {
        return renderer_;
    }

private:

    /**
     * @brief Scene, camera and Canvas2D owned for the lifetime of the View tree.
     */
    Scene             scene_;
    PerspectiveCamera camera_{49, 0.1f, 20};
    Canvas2D          canvas_;

    /**
     * @brief Center mesh changed independently of the display and HUD.
     */
    std::shared_ptr<Mesh> mesh_;

    /**
     * @brief The isolated device owns its Views and is released before the borrowed content.
     */
    Isolated   renderer_;
    SceneView* scene_view_{};
    SkiaView*  skia_view_{};

    /**
     * @brief Expected output encoding inferred solely from successful window operations.
     */
    bool attached_{};

    /**
     * @brief Remember the actual host framebuffer and the scale of the manually painted HUD.
     */
    PixelSize extent_{};
    float     scale_{1};
    float     hud_scale_{};
};

}  // namespace XOS::Nerion::Benchmark
#endif
