/**
 * @file webgpu-renderer.h
 * @brief Render through WebGPU to a browser canvas or native Dawn framebuffer.
 */

#ifndef NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_WEBGPU_RENDERER_H
#define NXR_NERION_RENDER_ADAPTER_BACKEND_WEBGPU_WEBGPU_RENDERER_H

#include "../../../compositor/frame-status.h"
#include "../../../core/image.h"

#include <glm/vec4.hpp>

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

namespace XOS::Nerion {

class Scene;
class Camera;
class Texture;

namespace Detail {
class DawnTarget;
class ForwardClosureTable;
class ShadowAtlasCache;
struct SceneCapture;
}

/**
 * @brief Own a WebGPU presentation context or a native offscreen target.
 * @details Browser construction suspends through Asyncify during device and pipeline creation.
 * Render submits without waiting for readback. Destroy before removing the canvas.
 */
class WebGpuRenderer final {
public:

#if defined(NXR_RENDER_HAS_DAWN)
    /**
     * @brief Create a native offscreen renderer on the default hardware adapter.
     * @param width Physical width in pixels.
     * @param height Physical height in pixels.
     * @param samples Forward coverage sample count, either one or four.
     * @throws std::invalid_argument For invalid dimensions or sample count.
     * @throws std::runtime_error If device or pipeline creation fails.
     */
    WebGpuRenderer(int width, int height, unsigned samples = 4);

    /**
     * @brief Finish an offscreen frame without transferring the image to the CPU.
     * @param scene Scene borrowed until the device completes the frame.
     * @param camera Camera used for the configured framebuffer extent.
     * @details Blocks the submission thread and can advance temporal effects. The frame
     * is neither presented nor returned. Use RenderToImage to obtain its pixels instead.
     * @throws std::exception For invalid scene inputs or a device submission failure.
     */
    void RenderOffscreenAndWait(const Scene& scene, const Camera& camera);

    /**
     * @brief Render and synchronously read the resolved framebuffer.
     * @param scene Borrowed scene snapshot source.
     * @param camera Borrowed projection and pose.
     * @return Top-down RGBA8 image using the selected output transfer. Defaults to sRGB.
     * @throws std::exception For invalid scene inputs or device failure.
     */
    [[nodiscard]] Image RenderToImage(const Scene& scene, const Camera& camera);

    /**
     * @brief Inspect native pipeline reuse.
     * @return Number of forward pipeline builds since construction.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept;

    /**
     * @brief Identify the selected native WebGPU adapter.
     * @return Name borrowed from the shared Dawn context.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept;
#else
    /**
     * @brief Acquire a canvas and compile its forward pipeline.
     * @param width Physical width in pixels.
     * @param height Physical height in pixels.
     * @param canvasId HTML id without the selector prefix, borrowed during construction.
     * @param samples Forward coverage sample count, either one or four.
     * @throws std::invalid_argument For an empty id, invalid extent or unsupported sample count.
     * @throws std::runtime_error If the device, pipeline or canvas is unavailable.
     */
    WebGpuRenderer(
        int              width,
        int              height,
        std::string_view canvasId = "canvas",
        unsigned         samples  = 4);
#endif

    /**
     * @brief Release all retained vertex buffers, textures and the presentation context.
     */
    ~WebGpuRenderer();

    /**
     * @brief Prevent two instances from submitting to one owned canvas.
     */
    WebGpuRenderer(const WebGpuRenderer&) = delete;

    /**
     * @brief Keep browser resource handles unique.
     */
    WebGpuRenderer& operator=(const WebGpuRenderer&) = delete;

    /**
     * @brief Write exposed linear RGB into the RGBA8 target, including background pixels.
     * @details The target still clips highlights above one. Alpha stays linear.
     */
    void UseLinearOutput() noexcept {
        srgb_ = false;
    }

    /**
     * @brief Restore the default sRGB transfer before blending and coverage resolve.
     */
    void UseDisplayOutput() noexcept {
        srgb_ = true;
    }

    /**
     * @brief Count submitted shadow depth passes independently of camera PSOs.
     * @return Cumulative atlas writes, including clears with no visible casters.
     */
    [[nodiscard]] std::uint64_t ShadowPassCount() const noexcept {
        return shadow_passes_;
    }

    /**
     * @brief Set the canvas drawing buffer size for the next frame.
     * @param width Positive pixel width.
     * @param height Positive pixel height.
     * @throws std::invalid_argument For an empty extent.
     */
    void SetSize(int width, int height);

    /**
     * @brief Capture the current pose and submit a forward pass.
     * @param scene Borrowed animated scene.
     * @param camera Borrowed projection and pose.
     * @return Submission status, including a lost device or presentation context.
     * @throws std::exception For invalid scene inputs or unsupported draw data.
     */
    [[nodiscard]] FrameStatus Render(const Scene& scene, const Camera& camera);

private:

    /**
     * @brief Record the surviving light faces of a shared camera vertex range.
     * @param frame Captured triangle and light packets, valid until submission.
     * @param caster Index in the light plan.
     * @param firstFace Starting triangle in the captured scene.
     * @param first First vertex in the expanded device stream.
     * @param count Vertex count, always a multiple of three.
     * @throws std::length_error If optional mask rows exceed the command encoding.
     */
    void Cast(
        const Detail::SceneCapture& frame,
        std::size_t                 caster,
        std::size_t                 firstFace,
        unsigned                    first,
        unsigned                    count);

    /**
     * @brief Prepare one texture binding, reusing immutable images across frames.
     * @param texture Optional image, null selects opaque white.
     * @return Browser cache key valid for the frame.
     */
    std::uintptr_t Bind(const std::shared_ptr<const Texture>& texture);

#if defined(NXR_RENDER_HAS_DAWN)
    /**
     * @brief Native device resources hidden behind the public interface.
     */
    std::unique_ptr<Detail::DawnTarget> target_;
#else
    /**
     * @brief Browser registry handle.
     */
    unsigned handle_{};
#endif

    /**
     * @brief Depth dependencies and submitted write count. An abandoned
     * submission leaves the atlas invalid until a complete redraw succeeds.
     */
    std::unique_ptr<Detail::ShadowAtlasCache> shadow_cache_;
    std::uint64_t                             shadow_passes_{};
    bool                                      shadow_valid_{};

    /**
     * @brief Requested framebuffer extent.
     */
    PixelSize size_{};

    /**
     * @brief Select the transfer with a uniform so a change keeps the warmed pipeline.
     */
    bool srgb_{true};

    /**
     * @brief Storage offsets and texture pages for the current layered draw list.
     */
    std::unique_ptr<Detail::ForwardClosureTable> closures_;

    /**
     * @brief Reusable interleaved stream and owners preventing reuse of live texture keys.
     */
    std::vector<glm::vec4> vertices_;

    /**
     * @brief One packed angular block per participating draw, reused between submissions.
     */
    std::vector<glm::vec4>                      angular_;
    std::vector<std::shared_ptr<const Texture>> textures_, pending_;
};

}

#endif
