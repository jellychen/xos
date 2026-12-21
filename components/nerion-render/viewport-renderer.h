/**
 * @file viewport-renderer.h
 * @brief Switch rendering modes without replacing a scene, camera or published materials.
 */

#ifndef NXR_NERION_RENDER_VIEWPORT_RENDERER_H
#define NXR_NERION_RENDER_VIEWPORT_RENDERER_H

#include "isolated.h"
#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
#include "renderer.h"
#endif
#include "render-mode.h"
#include "view/workbench.h"

#include <memory>
#include <optional>

namespace XOS::Nerion {

class ColorLut;

/**
 * @brief Render a native offscreen viewport from the owning render thread.
 * @details Raster device creation is lazy. Path-only applications can start headless.
 */
class ViewportRenderer final {
public:

    /**
     * @brief Start in real-time mode at the requested output resolution.
     * @param width Positive image width.
     * @param height Positive image height.
     * @param options Raster device and pipeline cache preferences.
     */
    explicit ViewportRenderer(int width = 640, int height = 480, IsolatedOptions options = {});

    /**
     * @brief Select the next frame's renderer while retaining warm device caches.
     * @param mode Real-time shading, workbench inspection or path integration.
     */
    void SetMode(RenderMode mode) noexcept {
        mode_ = mode;
    }

    /**
     * @brief Select workbench inspection and its shading in one call.
     * @param style Camera-space studio, normal display or triangle edges.
     */
    void SetWorkbench(WorkbenchStyle style = WorkbenchStyle::STUDIO) noexcept {
        style_ = style;
        mode_  = RenderMode::WORKBENCH;
    }

    /**
     * @brief Change output dimensions across all three modes.
     * @param width Positive number of columns.
     * @param height Positive number of rows.
     * @throws std::invalid_argument For nonpositive dimensions.
     */
    void SetSize(int width, int height);

#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    /**
     * @brief Select the path integration budget.
     * @param samples Positive sample count per pixel.
     * @param bounces Number of scattering events after direct lighting.
     */
    void SetSampling(unsigned samples, unsigned bounces) noexcept {
        trace_.SetSampling(samples, bounces);
    }

    /**
     * @brief Choose a ray tracing backend. The default is the host CPU.
     * @param backend Integration device family, including automatic discovery.
     */
    void SetTraceBackend(TraceBackend backend) noexcept {
        trace_.options_.backend_ = backend;
    }
#endif

    /**
     * @brief Apply a compiled color graph to all modes before display conversion.
     * @param grade Shared color transform or an empty pointer to clear the effect.
     */
    void SetColorGrade(std::shared_ptr<const ColorLut> grade);

    /**
     * @brief Render the current scene and camera using the selected mode.
     * @param scene Live scene borrowed for this frame.
     * @param camera Current lens and pose.
     * @return Owned top-down display RGBA8 with premultiplied alpha.
     * @throws std::runtime_error On device initialization or rendering failure.
     */
    [[nodiscard]] Image Render(const Scene& scene, const Camera& camera);

private:

    /**
     * @brief Device creation preferences retained until the first raster request.
     */
    IsolatedOptions options_;

    /**
     * @brief Current camera rendering policy.
     */
    RenderMode mode_{RenderMode::REALTIME};

    /**
     * @brief Most recently selected geometry display.
     */
    WorkbenchStyle style_{WorkbenchStyle::STUDIO};

    /**
     * @brief Viewport dimensions available before opening a native device.
     */
    PixelSize size_{};

    /**
     * @brief Optional display grade shared by the enabled modes.
     */
    std::shared_ptr<const ColorLut> grade_;

#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    /**
     * @brief Path scene cache and integration settings.
     */
    Renderer trace_;
#endif

    /**
     * @brief Native device and pipeline cache, shared by shaded and inspection passes.
     */
    std::optional<Isolated> raster_;

    /**
     * @brief Separate backing target and history for geometry inspection.
     */
    std::optional<SceneView> inspection_;
};

}  // namespace XOS::Nerion

#endif
