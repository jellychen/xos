/**
 * @file compositor.h
 * @brief Plans View backing-image updates and ordered composition independently.
 */

#ifndef NXR_RENDER_COMPOSITOR_COMPOSITOR_H
#define NXR_RENDER_COMPOSITOR_COMPOSITOR_H

#include "composition-target.h"
#include "shared-morph-geometry.h"
#include "view-image.h"
#include "volume-layer.h"
#include "../adapter/frame.h"
#include "../postprocess/pass/object-outlines.h"
#include "../postprocess/pass/saved-targets.h"
#include "../postprocess/pass/temporal-stack.h"
#include "../postprocess/pass/world-occluder-partitions.h"
#include "../view/skia-view.h"

#include <map>
#include <array>

namespace XOS::Nerion {
class CubeCamera;
class Scene;
class TransitionView;
}

namespace XOS::Nerion::Detail {

class Device;

/**
 * @brief Retains renderer-local backing images and reuses CPU frame storage between submissions.
 */
class Compositor final {
public:

    /**
     * @brief Select a sampled texture limit when planning asset bindings.
     * @param maximumTextureExtent Maximum sampled width or height supported by the backend.
     * @param screenLightingSupported Whether the backend supports scene GI, AO and reflections.
     */
    explicit Compositor(
        int  maximumTextureExtent    = 4096,
        bool screenLightingSupported = true) noexcept
        : maximum_texture_extent_(maximumTextureExtent),
          ambient_occlusion_supported_(screenLightingSupported),
          indirect_light_supported_(screenLightingSupported),
          screen_reflections_supported_(screenLightingSupported) {
    }

    /**
     * @brief Use the bound device's sampled extent and independent screen lighting support.
     * @param device Backend that will execute this compositor's passes.
     */
    explicit Compositor(const Device& device) noexcept;

    /**
     * @brief Retain the custom output curve for subsequent presentation and exports.
     * @param options Validated program settings, or null for the identity curve.
     */
    void SetCustomToneMapping(std::shared_ptr<const ShaderOptions> options) noexcept;

    /**
     * @brief Plan presentation or readback. With update disabled only completed images are sampled.
     * @param standalone True for a private single-scene View that cannot be composed later.
     * @param bottomUpReadback Allow line exports to use bottom-up rasterization.
     * @return Plan borrowed until the next operation on this compositor.
     */
    [[nodiscard]] const Frame& Build(
        const View&                 root,
        PixelSize                   size,
        float                       pixelRatio,
        Color                       clearColor,
        OutputTransform             output           = {},
        bool                        update           = true,
        std::span<const PostEffect> effects          = {},
        bool                        localOrigin      = false,
        bool                        previewEffects   = false,
        bool                        standalone       = false,
        bool                        bottomUpReadback = false);

    /**
     * @brief Compose one retained View at its local origin against transparent black.
     */
    [[nodiscard]] const Frame&
    BuildViewExport(const View& view, PixelSize layoutSize, float ratio, OutputTransform output);

    /**
     * @brief Read a saved checkpoint without traversing a View or effect chain.
     * @param capture Handle of a capture previously saved by this renderer.
     * @param srgb Receives whether the saved pixels are tagged as encoded sRGB.
     * @return Frame copying the saved image to the CPU readback destination.
     */
    [[nodiscard]] const Frame& BuildCaptureExport(const PostCapture& capture, bool& srgb);

    /**
     * @brief Report whether a checkpoint is available from an accepted submission.
     * @param capture Handle whose current renderer-local image is requested.
     * @return True when the texture can be exported or reused.
     */
    [[nodiscard]] bool HasCapture(const PostCapture& capture) const;

    /**
     * @brief Plan scene and canvas updates without presenting or composing the tree.
     */
    [[nodiscard]] const Frame&
    BuildUpdate(const View& root, PixelSize size, float pixelRatio, Color clearColor, bool hdr);

    /**
     * @brief Record six views and publish their linear color in one retained atlas.
     * @param capture Mounted cube camera and shared destination.
     * @param scene Scene sampled by each face.
     * @param clearColor Fallback color when the scene has no explicit background.
     * @return Update frame valid until the next compositor build.
     */
    [[nodiscard]] const Frame&
    BuildCube(const CubeCamera& capture, const Scene& scene, Color clearColor);

    /**
     * @brief Paint a local Skia target of the supplied physical size without presenting.
     */
    [[nodiscard]] const Frame& BuildSkia(
        const SkiaView&          view,
        const SkiaView::Painter& painter,
        PixelSize                size,
        float                    ratio,
        bool                     hdr);

    /**
     * @brief Publish updated images after submission, or discard backing images touched on
     * failure.
     */
    void Finish(bool submitted, bool mayHaveFailedWrites = false) noexcept;

    /**
     * @brief Drop the temporal textures for all composited Views and frame stacks.
     */
    void ResetPostProcessingHistory() noexcept;

private:

    /**
     * @brief Carries a retained or pending contour across the scene effects that precede it.
     */
    struct OutlineComposition {
        /**
         * @brief Last retained layer or the frame index populated during this update.
         */
        std::optional<unsigned> layer_;

        /**
         * @brief Transient mask and deferred Sobel commands for a freshly painted scene.
         */
        std::optional<ObjectOutlines> plan_;

        /**
         * @brief Previous layer and staged View image, alive until this compositor build ends.
         */
        const FrameTarget* previous_{};
        ViewImage*         staged_{};

        /**
         * @brief Single authored AA effect held for the contour, plus the scene's override.
         */
        std::optional<PostEffect> antialiasing_;
        OutlineAntialiasing       antialiasing_mode_{OutlineAntialiasing::AUTO};

        /**
         * @brief Resolve the one terminal antialiasing operation for an outlined scene.
         * @return Selected operation, or empty for explicitly disabled screen-space AA.
         */
        [[nodiscard]] std::optional<PostEffect> Antialiasing() const noexcept;

        /**
         * @brief Check whether a contour is available now or pending in the current frame.
         * @return True when scene composition will receive a contour layer.
         */
        [[nodiscard]] bool HasContour() const noexcept;

        /**
         * @brief Run a deferred Sobel pass and publish its staged layer.
         * @param frame Submission that owns the mask and resulting layer.
         * @return Layer index, or empty when none was selected.
         */
        [[nodiscard]] std::optional<unsigned> Resolve(Frame& frame);
    };

    /**
     * @brief Independent history scopes within a composition root or child View.
     */
    enum class TemporalScope : std::size_t {
        /**
         * @brief View stack before parent blending.
         */
        VIEW,
        /**
         * @brief Final stack before explicit output conversion.
         */
        FRAME_LINEAR,
        /**
         * @brief Final stack after output conversion.
         */
        FRAME_DISPLAY
    };

    /**
     * @brief Prepare or reset the history of one scoped effect list.
     * @param owner View lifetime used to distinguish different images composed by the same
     * renderer.
     * @param scope Logical stage of composition.
     * @param effects Ordered effects within this stage.
     * @param srgb Whether the stage receives sRGB color.
     * @return Prepared state, or null when the stack has no temporal passes.
     */
    [[nodiscard]] TemporalStack* PrepareHistory(
        const View&                 owner,
        TemporalScope               scope,
        std::span<const PostEffect> effects,
        bool                        srgb);

    /**
     * @brief Reset the frame and drop records whose View no longer exists.
     */
    void Begin(PixelSize size, float ratio, bool hdr, bool preview = false);

    /**
     * @brief Resolve layout, optionally paint content, and optionally blend into the parent.
     * @param directSource Receives the completed image of a verified full-size root SceneView.
     * @param finalOutline Copies the standalone scene's contour layer past the final stack.
     */
    void Visit(
        const View&                      view,
        Rect                             parent,
        PixelRect                        parentClip,
        std::optional<CompositionTarget> parentTarget,
        bool                             screenRoot   = false,
        std::optional<unsigned>*         directSource = nullptr,
        OutlineComposition*              finalOutline = nullptr);

    /**
     * @brief Prepare this drawable View's 3D or canvas commands in local coordinates.
     * @param view View being updated.
     * @param bounds Resolved receiving bounds in logical coordinates.
     * @param target Destination attachment and physical raster region.
     * @param rasterRatio Physical target pixels per logical point.
     * @param clearColor Initial straight linear color before painting.
     * @param effects Effective stack requesting additional scene inputs for this View.
     * @param previous Previous completed View image and its camera selections.
     * @param next Staged image receiving this paint's camera selections.
     * @param objectOutlines Optional deferred contours. Omit for non-screen captures.
     */
    void AppendContent(
        const View&                    view,
        Rect                           bounds,
        CompositionTarget              target,
        float                          rasterRatio,
        Color                          clearColor,
        std::span<const PostEffect>    effects,
        const ViewImage&               previous,
        ViewImage&                     next,
        std::optional<ObjectOutlines>* objectOutlines = nullptr);

    /**
     * @brief Bind the Scene's visible environment using this renderer's published resources.
     * @param scene Scene whose sky is independent of its lighting environment.
     * @return One unprojected draw, or empty when the clear color supplies the background.
     */
    [[nodiscard]] std::optional<Draw> PrepareEnvironmentBackground(const Scene& scene);

    /**
     * @brief Find an image slot, creating the View's stable identity on first paint.
     */
    [[nodiscard]] ViewImage* Find(const View& view, bool create);

    /**
     * @brief Append a frame slot for an immutable or writable backing image.
     */
    [[nodiscard]] unsigned AddTarget(FrameTarget target);

    /**
     * @brief Select display-space output for an eligible scene paint.
     * @param target Verified full-size retained image to present.
     * @param output Tone mapping and exposure requested for the canvas.
     * @param standalone True when the scene's resolved image can become the final output.
     */
    void EncodeSceneSamples(unsigned target, const OutputTransform& output, bool standalone);

    /**
     * @brief Obtain a linear sampleable image before a View enters the compositor.
     * @param source Retained or freshly painted View image.
     * @return Original linear image or an HDR scratch image holding decoded RGB.
     */
    [[nodiscard]] unsigned LinearSource(unsigned source);

    /**
     * @brief Composite the two endpoints and schedule the transition resolve.
     * @param view Transition owning the layers and their mix controls.
     * @param bounds Logical bounds shared by both endpoints.
     * @param region Physical bounds within the parent layout coordinate system.
     * @return Mixed image or one endpoint at the start or end of playback.
     */
    [[nodiscard]] unsigned
    ComposeTransition(const TransitionView& view, Rect bounds, PixelRect region);

    /**
     * @brief Stage a backing image compatible with the desired physical size and color format.
     */
    [[nodiscard]] unsigned BeginPaint(
        ViewImage&                     image,
        PixelSize                      size,
        bool                           skia,
        bool                           backdrop    = false,
        std::optional<DepthProjection> projection  = std::nullopt,
        bool                           sampleDepth = false,
        bool                           forceHdr    = false);

    /**
     * @brief Pooled arrays for the current GPU submission.
     */
    Frame frame_;

    /**
     * @brief Reused parent blends while packing independent retained scene layers.
     */
    std::vector<CompositePass> deferred_layers_;

    /**
     * @brief Sampled texture extent allowed when choosing a background quality.
     */
    const int maximum_texture_extent_;

    /**
     * @brief Availability of the ambient, diffuse and specular screen lighting stages.
     */
    const bool ambient_occlusion_supported_;
    const bool indirect_light_supported_;
    const bool screen_reflections_supported_;

    /**
     * @brief Opt in only when this compositor submits directly to a capable device.
     */
    const int volume_texture_extent_{};

    /**
     * @brief Vulkan and D3D12 reuse color-only field layers. Metal and GLES retain hit depth
     * locally.
     */
    const bool  reuse_volume_layer_{};
    VolumeLayer volume_layer_;

    /**
     * @brief Retained raster geometry for heavily reused instance poses on this renderer.
     */
    SharedMorphGeometry shared_morph_;

    /**
     * @brief Reuse dense world-space blocker partitions across frames and views.
     */
    WorldOccluderPartitions world_occluder_partitions_;

    /**
     * @brief Post-effect checkpoints shared across this renderer's View and frame stacks.
     */
    SavedTargets saved_;

    /**
     * @brief Preserve two atlas versions per live camera target on this renderer.
     */
    SavedTargets cube_captures_;

    /**
     * @brief Program and application bindings for the renderer's selected custom curve.
     */
    std::shared_ptr<const ShaderOptions> custom_tone_mapping_;

    /**
     * @brief Retained images keyed by View lifetime on this renderer.
     */
    std::map<std::weak_ptr<const std::byte>, ViewImage, std::owner_less<>> images_;

    /**
     * @brief Image contents that become visible to subsequent submissions on success.
     */
    std::vector<std::pair<ViewImage*, ViewImage>> pending_;

    /**
     * @brief Temporal stacks keyed by their composition root or local View lifetime.
     */
    std::map<std::weak_ptr<const std::byte>, std::array<TemporalStack, 3>, std::owner_less<>>
        histories_;

    /**
     * @brief Temporal scopes waiting for the backend to accept the planned frame.
     */
    std::vector<TemporalStack*> pending_history_;

    /**
     * @brief Physical pixels per logical unit in this plan.
     */
    float pixel_ratio_{1};

    /**
     * @brief Whether this plan updates drawable content as it walks the tree.
     */
    bool update_{};

    /**
     * @brief Omit presentation-dependent temporal sampling during a cube capture.
     */
    bool cube_capture_{};

    /**
     * @brief Whether this plan reads but does not advance temporal effects.
     */
    bool preview_effects_{};

    /**
     * @brief Background inherited by the unfiltered full-screen scene convenience path.
     */
    Color clear_color_;
};

}  // namespace XOS::Nerion::Detail
#endif
