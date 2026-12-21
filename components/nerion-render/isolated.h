/**
 * @file isolated.h
 * @brief Public entry point for attaching a surface and rendering NXR views.
 */

#ifndef NXR_RENDER_ISOLATED_H
#define NXR_RENDER_ISOLATED_H

#include "system-support.h"
#include "core/types.h"
#include "core/mesh-instance-stats.h"
#include "compositor/frame-status.h"
#include "postprocess/output-transform.h"
#include "postprocess/post-capture.h"
#include "platform/surface.h"
#include "host-texture.h"
#include "isolated-options.h"
#include "view/canvas-view.h"
#include "view/scene-view.h"
#include "view/skia-view.h"
#include "view/view-group.h"
#include "view/transition-view.h"

#include <vector>
#include <string_view>
#include <cstdint>
#include <cstddef>

namespace XOS::Nerion {

class CubeCamera;

namespace Detail {
class Device;
}

/**
 * @brief Embeddable renderer. Create, use and destroy it on the host's submission thread.
 */
class Isolated final {
public:

    /**
     * @brief Create a device for offscreen rendering or later surface attachment.
     * @param options Graphics backend and runtime dependency overrides.
     */
    explicit Isolated(IsolatedOptions options = {});

    /**
     * @brief Open a headless renderer with a default image size in physical pixels.
     * @param width Positive image width.
     * @param height Positive image height.
     * @param options Optional backend override and graphics device settings.
     * @details RenderToImage() and SavePng(scene, camera, path) use these dimensions.
     * @throws std::invalid_argument If a dimension is outside the supported framebuffer range.
     * @throws std::runtime_error If the selected graphics device cannot be initialized.
     */
    Isolated(int width, int height, IsolatedOptions options = {});

    /**
     * @brief Create a device and attach a host-owned surface.
     * @param surface Host surface supplied by the platform adapter.
     * @param options Automatic selection tries available window backends. An explicit choice is
     * binding.
     */
    explicit Isolated(Surface surface, IsolatedOptions options = {});

    /**
     * @brief Attach a host surface with its initial extent so it is ready for the first frame.
     * @param surface Host surface supplied by the platform adapter.
     * @param framebufferSize Physical pixel extent. Zero dimensions pause presentation.
     * @param pixelRatio Physical pixels per logical unit. Use one for an unscaled surface.
     * @param options Automatic selection tries available window backends. An explicit choice is
     * binding.
     * @throws std::invalid_argument If the size or scale is invalid.
     */
    Isolated(
        Surface         surface,
        PixelSize       framebufferSize,
        float           pixelRatio = 1.0f,
        IsolatedOptions options    = {});

    /**
     * @brief Release GPU resources before releasing the retained surface.
     */
    ~Isolated();

    /**
     * @brief Create an independent compositor on this renderer's borrowed host device.
     * @details Each renderer starts with default output settings and its own View tree and
     *          histories. Submit serially and destroy all peers before releasing the host GPU.
     * @return A new logical renderer sharing the graphics queue, pipelines and GPU caches.
     * @throws std::logic_error Unless called on an idle hosted renderer's submission thread.
     */
    [[nodiscard]] std::unique_ptr<Isolated> CreateHostedPeer() const;

    /**
     * @brief Disallows duplicating ownership of the isolated scene and its compositing state.
     */
    Isolated(const Isolated&) = delete;

    /**
     * @brief Disallows replacing the isolated scene and its compositing state by copy.
     */
    Isolated& operator=(const Isolated&) = delete;

    /**
     * @brief Attach a compatible surface. Call Resize() with its framebuffer extent before
     * rendering.
     * @param surface Native handle and optional lifetime token.
     */
    void AttachSurface(Surface surface);

    /**
     * @brief Attach a new drawable and apply its current extent in the same call.
     * @param surface Native handle and optional lifetime token.
     * @param framebufferSize Physical pixel extent. Zero dimensions pause presentation.
     * @param pixelRatio Physical pixels per logical unit.
     * @throws std::invalid_argument If the size or scale is invalid, before replacing any surface.
     */
    void AttachSurface(Surface surface, PixelSize framebufferSize, float pixelRatio = 1.0f);

    /**
     * @brief Stop presenting to the current surface while keeping the rendering device available.
     */
    void DetachSurface();

    /**
     * @brief Supply physical framebuffer dimensions and logical-to-physical pixel density.
     * @param framebufferSize Physical pixel extent, including zero for an unavailable drawable.
     * @param pixelRatio Positive logical-to-physical scale.
     */
    void Resize(PixelSize framebufferSize, float pixelRatio = 1.0f);

    /**
     * @brief Change the extent for subsequent presentation and image capture.
     * @param width Physical width in pixels.
     * @param height Physical height in pixels.
     * @throws std::invalid_argument For a negative extent.
     */
    void SetSize(int width, int height) {
        Resize({width, height});
    }

    /**
     * @brief Set the linear RGBA clear color for subsequent frames.
     * @param color Linear RGBA clear value.
     */
    void SetClearColor(Color color);

    /**
     * @brief Override the clear color with transparent black. Disable to restore the clear color.
     * @param enabled Whether the frame should start with zero alpha.
     */
    void SetTransparentBackground(bool enabled);

    /**
     * @brief Set the output transform for the composited View Tree.
     * @param transform Tone mapper, exposure and transfer function for subsequent frames.
     * @details Overrides automatic output across resizes and surface replacements. An empty
     *          transform explicitly requests linear output. Use UseAutomaticOutput() to reset.
     */
    void SetOutputTransform(OutputTransform transform);

    /**
     * @brief Restore the default transfer for the active destination.
     * @details Attached windows and sRGB host textures use display RGB. Headless devices,
     *          detached renderers and unmarked host textures use linear RGB. Readbacks and
     *          saved frames follow the same transfer as the active destination.
     */
    void UseAutomaticOutput();

    /**
     * @brief Inspect the effective transform without making an override.
     * @return Current display transfer, exposure, curve and intermediate precision settings.
     */
    [[nodiscard]] OutputTransform GetOutputTransform() const;

    /**
     * @brief Select sRGB display output for an initialized presentation or shared-device renderer.
     * @details Preserves dark linear colors in RGBA16F when available and keeps alpha linear.
     *          Call SetOutputTransform to supply a custom display transform.
     */
    void UseDisplayOutput();

    /**
     * @brief Write linear RGB without a tone curve or display encoding.
     * @details Restores the default headless transform, including unit exposure.
     * @throws std::logic_error If called outside the submission thread.
     */
    void UseLinearOutput() {
        SetOutputTransform({});
    }

    /**
     * @brief Install a fullscreen curve for ToneMapping::CUSTOM.
     * @details Set the output transform to CUSTOM to run this program at the output stage.
     *          The program reads scene-linear premultiplied RGBA through the ShaderPass
     *          bindings. Unpremultiply RGB before remapping it into the unit display range,
     *          then restore the input alpha and premultiply the result. The renderer supplies
     *          exposure in nxrParams[7].w and applies the configured transfer function afterward.
     * @param options Program and immutable inputs. Pass empty options to restore the identity
     * curve.
     * @throws std::invalid_argument If an installed program has a nonfinite uniform.
     */
    void SetCustomToneMapping(const ShaderOptions& options);

    /**
     * @brief Replace the ordered effect stack run after View Tree composition.
     * @param effects Full-frame effects. Place OUTPUT where conversion should occur, or omit it to
     * use display color throughout the stack. An empty list skips the effects.
     */
    void SetPostEffects(const std::vector<PostEffect>& effects);

    /**
     * @brief Toggle the final image stack while retaining its configuration.
     * @param enabled Whether to run the full-frame effects after View Tree composition.
     * @details Tone mapping and the output transfer function remain controlled by
     * SetOutputTransform. Call on the render thread.
     */
    void SetPostEffectsEnabled(bool enabled);

    /**
     * @brief Clear temporal history for all View and final-frame post-processing stacks.
     * @details Image effects restart on the next composition. Progressive sampling and diffuse
     * irradiance history restart on the next SceneView paint.
     */
    void ResetPostProcessingHistory();

    /**
     * @brief Return the selected backend, including when it was chosen automatically.
     * @return Backend selected when creating this renderer.
     */
    [[nodiscard]] Backend GetBackend() const noexcept;

    /**
     * @brief Report whether the selected backend supports GPU-backed SkiaView layers.
     */
    [[nodiscard]] bool SupportsSkia() const noexcept;

    /**
     * @brief Report whether the backend can run SceneView's opaque screen-space reflections.
     */
    [[nodiscard]] bool SupportsScreenSpaceReflections() const noexcept;

    /**
     * @brief Report whether the backend supports diffuse screen-space indirect light.
     */
    [[nodiscard]] bool SupportsScreenSpaceIndirectLight() const noexcept;

    /**
     * @brief Report whether the backend supports screen-space ambient occlusion.
     * @return True when the selected driver supports the scene AO passes. GLES requires
     * renderable RGBA16F color attachments.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept;

    /**
     * @brief Count forward pipeline creations or GLES program links.
     * @return Cumulative count since creation of the current device, including cache evictions.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept;

    /**
     * @brief Query the current device without creating a forward pipeline.
     * @return Number of resident lighting pipelines or GLES programs.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept;

    /**
     * @brief Release cold real-time material pipelines between frames on the rendering thread.
     * @param keep Maximum number of recent entries to retain. Zero retires all cached entries.
     * @details Leaves the configured budget unchanged. Pending GPU commands retain their resources.
     * @throws std::runtime_error If the GLES context cannot be made current.
     */
    void TrimForwardPipelineCache(std::size_t keep = 0);

    /**
     * @brief Borrow the active backend's native driver description for this renderer's lifetime.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept;

    /**
     * @brief Transfer a View to the root of this Isolated instance in back-to-front order.
     */
    View& Add(std::unique_ptr<View> view);

    /**
     * @brief Add a concrete View and return its typed reference for configuration and updates.
     */
    template <class T>
        requires std::derived_from<std::remove_cvref_t<T>, View>
    std::remove_cvref_t<T>& Add(T&& view) {
        return Root().Add(std::forward<T>(view));
    }

    /**
     * @brief Construct a View in the owned tree. Later Views are composed above earlier ones.
     */
    template <std::derived_from<View> T, class... Args>
        requires std::constructible_from<T, Args...>
    T& CreateView(Args&&... args) {
        auto view = std::make_shared<T>(std::forward<Args>(args)...);
        Root().AppendChild(view);
        return *view;
    }

    /**
     * @brief Add a full-size 3D layer. Subsequent Render() calls paint the layer and compose it.
     * @param scene Shared scene retained by the layer.
     * @param camera Shared camera retained by the layer. An automatic perspective lens follows
     *              this View's aspect ratio.
     * @return Layer valid until removed from the tree or the renderer is destroyed.
     * @throws std::invalid_argument If either handle is empty. The tree is left unchanged.
     */
    SceneView& CreateSceneView(
        const std::shared_ptr<const Scene>&               scene,
        const std::shared_ptr<const XOS::Nerion::Camera>& camera);

    /**
     * @brief Access the owned View Tree for ordering, grouping or removing layers.
     */
    [[nodiscard]] ViewGroup& Root();

    /**
     * @brief Update and present the owned View Tree in one submission.
     */
    [[nodiscard]] FrameStatus Render();

    /**
     * @brief Update and compose a View Tree in one submission.
     * @param root View hierarchy ordered from back to front.
     * @return Submission status for the current frame.
     */
    [[nodiscard]] FrameStatus Render(const View& root);

    /**
     * @brief Warm visible materials, textures and native pipelines without presenting or reading
     * back.
     * @param scene Scene with the same features, pass configuration and geometry used for drawing.
     * @param camera Camera defining the visible draw set.
     * @details Call on the submission thread after sizing the renderer. This submits an offscreen
     * update, which may advance temporal effects. Pipelines remain subject to the device LRU
     * budget.
     * @throws std::logic_error If the renderer has no drawable extent.
     * @throws std::runtime_error If the device cannot prepare the requested scene.
     */
    void Compile(const Scene& scene, const XOS::Nerion::Camera& camera);

    /**
     * @brief Render a single 3D view across the entire surface.
     * @param scene Scene root containing the objects to render.
     * @param camera Camera used with the current target aspect ratio.
     * @return Submission status for the current frame.
     */
    [[nodiscard]] FrameStatus Render(const Scene& scene, const XOS::Nerion::Camera& camera);

    /**
     * @brief Refresh all drawable layers of the owned tree without presenting.
     */
    void UpdateViews();

    /**
     * @brief Update a View or subtree using the renderer's current size and pixel ratio.
     */
    void UpdateView(const View& root);

    /**
     * @brief Update drawable Views into their own GPU targets without presentation.
     * @param root View or subtree to paint using the supplied root layout extent.
     * @param size Physical extent of the layout containing the View.
     * @param pixelRatio Physical pixels per logical pixel.
     */
    void UpdateView(const View& root, PixelSize size, float pixelRatio = 1.0f);

    /**
     * @brief Paint a SkiaView using its explicit bounds or the renderer's size when it fills.
     * @param view View that retains the completed drawing on this renderer.
     * @param painter Receives the GPU-backed canvas for the duration of the call.
     */
    void Draw(const SkiaView& view, const SkiaView::Painter& painter);

    /**
     * @brief Paint a SkiaView of a supplied physical size before attaching or composing it.
     * @param view View that retains the completed drawing on this renderer.
     * @param painter Receives a clean SkCanvas in local logical pixels for the duration of the
     * call.
     * @param size Physical extent of the View's backing image.
     * @param pixelRatio Physical pixels per logical pixel.
     */
    void Draw(
        const SkiaView&          view,
        const SkiaView::Painter& painter,
        PixelSize                size,
        float                    pixelRatio = 1.0f);

    /**
     * @brief Present the last completed GPU images from the owned View Tree.
     */
    [[nodiscard]] FrameStatus Compose();

    /**
     * @brief Present the latest painted images in tree order without running any content painters.
     * @param root View hierarchy ordered from back to front.
     * @return Submission status for the current frame.
     */
    [[nodiscard]] FrameStatus Compose(const View& root);

    /**
     * @brief Render a View tree into the application's native GPU texture.
     * @param root View tree to update and compose.
     * @param target Host-owned destination texture on the supplied HostGraphics stream.
     * @param pixelRatio Physical pixels per logical point.
     * @details Configure IsolatedOptions::host_ before construction. Call this on the submission
     *          thread and enqueue consumer commands on the same stream after the call returns.
     *          Keep the texture alive until both sets of commands have finished.
     * @throws std::invalid_argument If the texture handle, size, scale or backend is incompatible.
     * @throws std::logic_error If the renderer uses an independently owned graphics device.
     */
    void RenderToTexture(const View& root, const HostTexture& target, float pixelRatio = 1.0f);

    /**
     * @brief Submit the owned View tree into a texture on the host graphics stream.
     * @param target Destination with the same device and native format as the hosted renderer.
     * @param pixelRatio Physical pixels per logical unit.
     */
    void RenderToTexture(const HostTexture& target, float pixelRatio = 1.0f);

    /**
     * @brief Submit one scene directly into a texture on the host graphics stream.
     * @param scene Scene borrowed during recording.
     * @param camera Camera used to prepare the scene.
     * @param target Host-owned, single-sample destination.
     * @param pixelRatio Physical pixels per logical unit.
     */
    void RenderToTexture(
        const Scene&               scene,
        const XOS::Nerion::Camera& camera,
        const HostTexture&         target,
        float                      pixelRatio = 1.0f);

    /**
     * @brief Drain recent presented-frame GPU durations in milliseconds.
     * @details Enable IsolatedOptions::enable_gpu_timing_ at construction and call this method on
     * the submission thread. Empty until a timed frame completes or when timing is unavailable.
     * @return Up to 128 completed frame samples in completion order.
     */
    [[nodiscard]] std::vector<float> TakeGpuFrameTimes();

    /**
     * @brief Read the InstancedMesh color-pass counters from the last successful submission.
     * @return Actual native command and placement counts, including fallback and repeated samples.
     */
    [[nodiscard]] MeshInstanceStats LastMeshInstanceStats() const noexcept;

    /**
     * @brief Update the owned View Tree and return its composited RGBA8 pixels.
     */
    [[nodiscard]] Image RenderToImage(PixelSize size, float pixelRatio = 1.0f);

    /**
     * @brief Render the owned View Tree at the last configured framebuffer size.
     * @return Top-down premultiplied RGBA8 pixels.
     * @throws std::invalid_argument If no usable framebuffer size has been configured.
     */
    [[nodiscard]] Image RenderToImage();

    /**
     * @brief Update and compose offscreen, then wait for a top-down RGBA8 readback with
     * premultiplied alpha.
     * @param root View tree to compose.
     * @param size Physical extent of the offscreen target.
     * @param pixelRatio Conversion from logical bounds to physical pixels.
     * @return CPU image after completion of rendering.
     */
    [[nodiscard]] Image RenderToImage(const View& root, PixelSize size, float pixelRatio = 1.0f);

    /**
     * @brief Capture a standalone scene with the same output configuration as Render(scene,
     * camera).
     * @param scene Scene containing the objects to render.
     * @param camera Camera used with the image aspect ratio.
     * @param size Physical dimensions of the result.
     * @param pixelRatio Conversion from logical points to physical pixels.
     * @return Top-down premultiplied RGBA8 pixels.
     */
    [[nodiscard]] Image RenderToImage(
        const Scene&               scene,
        const XOS::Nerion::Camera& camera,
        PixelSize                  size,
        float                      pixelRatio = 1.0f);

    /**
     * @brief Finish an offscreen frame without transferring the image to the CPU.
     * @param scene Scene borrowed until the device completes the frame.
     * @param camera Camera used for the configured framebuffer extent.
     * @details Blocks the submission thread and can advance temporal effects. The frame
     * is neither presented nor returned. Use RenderToImage to obtain its pixels instead.
     * @throws std::exception For invalid scene inputs or a device submission failure.
     */
    void RenderOffscreenAndWait(const Scene& scene, const XOS::Nerion::Camera& camera);

    /**
     * @brief Capture a standalone scene at the last configured framebuffer size.
     * @param scene Scene containing the objects to render.
     * @param camera Camera used at the image aspect ratio.
     * @return Top-down premultiplied RGBA8 pixels.
     */
    [[nodiscard]] Image RenderToImage(const Scene& scene, const XOS::Nerion::Camera& camera);

    /**
     * @brief Read back the latest completed layers of the owned View Tree.
     */
    [[nodiscard]] Image ComposeToImage(PixelSize size, float pixelRatio = 1.0f);

    /**
     * @brief Read back a composition of already-painted Views without running content painters.
     */
    [[nodiscard]] Image ComposeToImage(const View& root, PixelSize size, float pixelRatio = 1.0f);

    /**
     * @brief Save the owned tree's composed output to a straight-alpha PNG.
     */
    void SavePng(const std::filesystem::path& path);

    /**
     * @brief Save one painted View or subtree as a PNG in its own coordinates.
     * @details Uses retained GPU contents and View effects. Uses the current output color
     * transform. Paint the View before saving it. Uncovered pixels remain transparent.
     */
    void SavePng(const View& view, const std::filesystem::path& path);

    /**
     * @brief Render a scene and save it as a straight-alpha PNG without creating a View.
     * @param scene Scene to render with the current output settings.
     * @param camera Camera used at the image's aspect ratio.
     * @param path Destination PNG file.
     * @param size Physical pixel extent of the image.
     * @param pixelRatio Physical pixels per logical unit.
     * @details Call on the render thread. The export waits for pixel transfer once and can run
     * without a window or a previously rendered frame.
     */
    void SavePng(
        const Scene&                 scene,
        const XOS::Nerion::Camera&   camera,
        const std::filesystem::path& path,
        PixelSize                    size,
        float                        pixelRatio = 1.0f);

    /**
     * @brief Render a scene and save it at the last configured framebuffer size.
     * @param scene Scene to render with the current output settings.
     * @param camera Camera used at the image aspect ratio.
     * @param path Destination straight-alpha PNG file.
     */
    void SavePng(
        const Scene&                 scene,
        const XOS::Nerion::Camera&   camera,
        const std::filesystem::path& path);

    /**
     * @brief Check whether this renderer has published the capture at least once.
     * @param capture Shared checkpoint handle used in an effect stack.
     * @return True after a successful composition containing its save effect.
     */
    [[nodiscard]] bool HasCapture(const PostCapture& capture) const;

    /**
     * @brief Read the latest saved image without repainting any View or advancing effects.
     * @param capture Shared checkpoint handle previously saved on this renderer.
     * @return Top-down RGBA8 with premultiplied alpha and the captured color encoding.
     * @throws std::logic_error If no image has been published on this renderer.
     * @note Highlights above one are clamped during RGBA8 readback. The GPU copy retains HDR.
     */
    [[nodiscard]] Image CaptureToImage(const PostCapture& capture);

    /**
     * @brief Export the latest snapshot to a straight-alpha PNG at its captured size.
     * @param capture Shared checkpoint handle previously saved on this renderer.
     * @param path Destination PNG file.
     * @throws std::logic_error If no image has been published on this renderer.
     */
    void SavePng(const PostCapture& capture, const std::filesystem::path& path);

private:

    class Impl;

    /**
     * @brief Adopt a prepared render state without initializing a second native device.
     * @param host Live renderer state owning the borrowed GPU command stream.
     */
    explicit Isolated(Impl& host);
    friend class AngleContext;
    friend class CubeCamera;

    /**
     * @brief Borrow the backend for an explicitly selected native integration on its owner thread.
     * @return Active graphics device after checking submission affinity and reentrancy.
     */
    [[nodiscard]] Detail::Device& SubmissionDevice() const;

    /**
     * @brief Submit a GPU cube capture on the same device as the consuming scene.
     * @param camera Capture origin, clipping interval and destination.
     * @param scene Borrowed source scene evaluated while recording.
     */
    void UpdateCube(const CubeCamera& camera, const Scene& scene);

    /**
     * @brief Owns frame planning, the rendering device, and the surface lease.
     */
    std::unique_ptr<Impl> impl_;
};

}  // namespace XOS::Nerion
#endif
