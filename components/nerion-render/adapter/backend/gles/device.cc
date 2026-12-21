/**
 * @file device.cc
 * @brief Owns one EGL context and executes NXR frame passes in GLES 3.0.
 */

#include "shader/gaussian-kernel.h"
#include "shader/wide-line-kernel.h"
#include "../../device.h"
#include "../../pipeline-lru.h"
#include "../../clip-shift.h"
#include "ambient-occlusion.h"
#if defined(NXR_RENDER_GLES_EAGL)
#include "ios/eagl-context.h"
#include "extension-token.h"
#else
#include "angle-display.h"
#endif
#include "angle-context.h"
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
#include "macos/cgl-window-layer.h"
#endif
#include "../../../isolated.h"
#include "../../../system-support.h"
#include "api.h"
#include "frame-timer.h"
#include "lit-program.h"
#include "mesh-instance-block.h"
#include "mesh-program.h"
#include "sampled-instance-batch.h"
#include "shader-program.h"
#include "shader/postprocess/fullscreen-shader.h"
#include "../../../postprocess/fullscreen-shader.h"
#include "shader/postprocess/ambient-occlusion.h"
#include "shader/postprocess/indirect-light.h"
#include "shader/postprocess/screen-reflections.h"
#include "shader/postprocess/fxaa.h"
#include "shader/postprocess/color-effects.h"
#include "shader/postprocess/halftone.h"
#include "shader/volume.h"
#include "volume-cache.h"
#include "volume-projection.h"
#include "shader/points.h"
#include "point-program.h"
#include "../../point-uniforms.h"
#include "shader/postprocess/bokeh.h"
#include "shader/postprocess/occlusion.h"
#include "shader/postprocess/transition.h"
#include "shader/postprocess/render-pixelated.h"
#include "shader/postprocess/outline.h"
#include "shader/postprocess/lut.h"
#include "shader/postprocess/smaa-weights.h"
#include "shader/postprocess/unreal-bloom-composite.h"
#include "shader/postprocess/depth-preview.h"
#include "shader/postprocess/output-shader.h"
#include "../../../postprocess/pass/color-controls.h"
#include "../../../postprocess/pass/smaa-lookup.h"
#include "shader/lit-shaders.h"
#include "shader/normal-shaders.h"
#include "shader/shadow-instances.h"
#include "render-target.h"
#include "shader/shaders.h"
#include "shader/wide-line.h"
#include "shadow-morph-stream.h"
#include "shadow-program.h"
#include "wide-line-program.h"
#include "../../lit-draw-cache.h"
#include "../../depth-function-index.h"
#include "../../material-blend-state.h"
#include "../../material-data-cache.h"
#include "../../mesh-index-storage.h"
#include "../../../scene/morph-deltas.h"
#include "../../wireframe-indices.h"
#include "../../shadow-atlas-cache.h"
#include "../../shadow-draw.h"
#include "../../shadow-indices.h"
#include "../../shadow-instance.h"
#include "../../vertex-bytes.h"
#include "../../wide-line-endpoints.h"
#include "../../wide-line-uniforms.h"
#include "../../../scene/ibl/specular-integration.h"
#include "../../rect-area-tables.h"
#if defined(NXR_RENDER_HAS_SKIA)
#include "skia-context.h"
#endif
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
#include "linux/wayland-egl-window.h"
#endif

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bitset>
#include <array>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Highest combined texture unit consumed by either forward program, plus one.
 */
constexpr unsigned kForwardTextureUnitCount = 19;

/**
 * @brief Uniform block binding reserved for scene instance transforms.
 */
constexpr GLuint kInstanceBinding = 5;

/**
 * @brief Combined sampler unit after the forward material and deformation maps.
 */
constexpr GLuint kInstanceTextureUnit = kForwardTextureUnitCount;

/**
 * @brief Two general modes, eight PBR combinations, one classic mode and the sky.
 */
constexpr unsigned kForwardLitMaterials = 12;

/**
 * @brief Forward program keys for two guide modes and three instance stream modes.
 */
constexpr unsigned kForwardLitLayoutCount = kForwardLitMaterials * 2 * 3;

/**
 * @brief Each forward layout can omit shadow sampling for meshes that never receive shadows.
 */
constexpr unsigned kForwardLitProgramCount = 3 * kForwardLitLayoutCount;

/**
 * @brief Shared binding for sparse material clipping blocks.
 */
constexpr GLuint kClippingBinding = 6;

/**
 * @brief Consecutive fragment uniform bindings for the immutable LTC fit.
 */
constexpr GLuint kAreaTableBinding = 7;

/**
 * @brief Uniform names declared by the common GLES rectangle shader.
 */
constexpr std::array kAreaTableBlocks{
    "NxrAreaTransformLowerBlock",
    "NxrAreaTransformUpperBlock",
    "NxrAreaFresnelBlock"};

/**
 * @brief Keep ranged depth poses independent of the forward programs' immediate Morph block.
 */
constexpr GLuint kShadowMorphBinding = kAreaTableBinding + kAreaTableBlocks.size();

/**
 * @brief Select the face to discard without changing the fragment shader's winding classification.
 * @param side Face selection that describes which surfaces to keep.
 * @return Native cull selector, or GL_NONE when culling is disabled.
 */
constexpr GLenum GlesCulledFace(MaterialSide side) noexcept {
    if (side == MaterialSide::DOUBLE) {
        return GL_NONE;
    }
    return side == MaterialSide::FRONT ? GL_BACK : GL_FRONT;
}

/**
 * @brief Get the components supplied to the API's premultiplied color clear.
 * @param color Scene clear in straight linear RGBA.
 * @return Premultiplied channels in framebuffer order.
 */
std::array<float, 4> PremultipliedClear(Color color) noexcept {
    return {color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_};
}

/**
 * @brief Identify a clear whose GLES attachment conversion is spatially uniform.
 * @param pass Scene pass that requests a transmission backdrop.
 * @param hdr Whether the main color attachment stores floating-point values.
 * @return True when a single sample preserves the captured color.
 */
bool UsesUniformBackdrop(const DrawPass& pass, bool hdr) noexcept {
    // Dithering can affect fixed-point clears across the raster. Use the normal capture path
    // for byte targets with intermediate channel values.
    return pass.HasUniformTransmissionBackdrop() &&
           (hdr || std::ranges::all_of(PremultipliedClear(pass.clear_color_), [](float channel) {
                return channel == 0.0f || channel == 1.0f;
            }));
}

#if !defined(NXR_RENDER_GLES_EAGL)
/**
 * @brief Serializes EGL display initialization and termination across devices.
 */
std::mutex displayMutex;

/**
 * @brief Reference counts are scoped to the EGL provider since different providers own their
 * handles.
 */
std::unordered_map<decltype(&::eglInitialize), std::unordered_map<EGLDisplay, std::size_t>>
    displayOwners;

/**
 * @brief Returns a failing EGL operation together with the driver error sampled on this thread.
 * @param code EGL error captured before any attempt at recovering the drawable.
 * @param operation Provider operation to dispatch.
 * @return The error carrying diagnostic details for this failure.
 */
std::runtime_error EglError(EGLint code, const char* operation) {
    // Formats the operation and thread-local EGL error as a single exception.
    std::ostringstream message;
    message << operation << " failed (EGL 0x" << std::hex << code << ')';
    return std::runtime_error(message.str());
}

/**
 * @brief Capture a provider failure before another EGL call overwrites the error.
 * @param api EGL provider on the submission thread.
 * @param operation Name of the rejected call.
 * @return Exception containing the operation and native error code.
 */
std::runtime_error EglError(const GlesApi& api, const char* operation) {
    return EglError(api.egl_get_error_(), operation);
}

/**
 * @brief Detect an invalidated window independently of a lost GPU context.
 * @param code Error captured at make-current or swap.
 * @return True when the context can continue rendering on its idle surface.
 */
bool LostWindow(EGLint code) noexcept {
    return code == EGL_BAD_SURFACE || code == EGL_BAD_NATIVE_WINDOW;
}

#endif

/**
 * @brief Renders all logical passes on one physical GLES context owned by the submission thread.
 */
class GlesDevice final : public Device {
public:

#if defined(NXR_RENDER_HAS_SKIA)
    /**
     * @brief Report whether Ganesh could assemble the selected context's GLES interface.
     * @return True when both the linked Skia SDK and active GLES provider expose the bridge.
     */
    [[nodiscard]] bool SupportsSkia() const noexcept override {
        return bool(skia_interface_);
    }
#endif

    /**
     * @brief Configures GPU timing for the GLES device.
     * @param options Options controlling the requested operation.
     */
    explicit GlesDevice(const IsolatedOptions& options)
        : api_(options.gles_binding_, options.angle_library_directory_),
          forward_pipeline_capacity_(options.forward_pipeline_cache_capacity_),
          gpu_timing_(options.enable_gpu_timing_),
          borrowed_(options.host_.backend_ == Backend::GLES) {
    }

    /**
     * @brief Release cached objects while the renderer's own context is current.
     */
    ~GlesDevice() override;

    /**
     * @brief Create the context, its idle pbuffer, and the default shader pipelines.
     */
    void Initialize(const Surface* initialSurface);

    /**
     * @brief Yield logical state ownership while keeping the same physical context and objects.
     */
    void InvalidateState() noexcept {
        state_dirty_ = true;
    }

    /**
     * @brief Identifies the native GLES adapter selected for the device.
     * @return Graphics backend implemented by this device.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::GLES;
    }

    /**
     * @brief Return the sampled 2D texture limit queried from this renderer's physical context.
     */
    [[nodiscard]] int MaxSampledTextureExtent() const noexcept override {
        return max_texture_extent_;
    }

    /**
     * @brief Count linked forward programs, independent of per-draw material uploads.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept override {
        return forward_pipeline_builds_;
    }

    /**
     * @brief Count reusable forward programs owned by this context.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept override {
        return lit_programs_.Size();
    }

    /**
     * @brief Make the owner current before retiring linked programs.
     * @param keep Upper bound on the remaining resident variants.
     * @throws std::runtime_error If the owning context is unavailable.
     */
    void TrimForwardPipelineCache(std::size_t keep) override {
        if (lit_programs_.Size() > keep) {
            RequireCurrent();
            TrimLitPrograms(keep);
        }
    }

    /**
     * @brief Whether scene composition can preserve linear color in half-float textures.
     */
    [[nodiscard]] bool SupportsHdrComposition() const noexcept override {
        return half_float_renderable_;
    }

    /**
     * @brief Report the active provider's scalar texture limit.
     * @return Maximum grid edge in texels, zero for the portable projector.
     */
    [[nodiscard]] int MaxVolumeTextureExtent() const noexcept override {
        return volume_extent_;
    }

    /**
     * @brief Report whether the selected GLES driver supports the half-float AO guides.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept override {
        return half_float_renderable_;
    }

    /**
     * @brief Identify the chosen translation driver or native EGL implementation.
     * @return Borrowed view of the backend’s driver label.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept override {
        return driver_name_;
    }

    /**
     * @brief Bind a replacement surface before destroying the previous window surface.
     * @param surface Native presentation surface supplied by the host.
     */
    void Attach(const Surface& surface) override;

    /**
     * @brief Park the device on its idle surface before releasing the host window.
     */
    void Detach() override;

    /**
     * @brief Render to the window drawable and perform its single buffer swap.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Whether the frame was rendered or could not be submitted.
     */
    [[nodiscard]] PresentResult Present(const Frame& frame) override;

    /**
     * @brief Render without a window and convert GLES bottom-up pixels to top-down storage.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Owning image containing the requested pixels.
     */
    [[nodiscard]] Image Readback(const Frame& frame, ReadbackProfile* profile) override;
    /**
     * @brief Paint retained attachments on the shared EGL context without swapping buffers.
     * @param frame Recorded frame and the resources referenced by its passes.
     */
    void Update(const Frame& frame) override;

    /**
     * @brief Publish a resolved frame into the host's texture on the shared graphics stream.
     * @param frame Recorded View and composition passes.
     * @param target Host texture matching the final frame extent.
     */
    void RenderToTexture(const Frame& frame, const HostTexture& target) override;

    /**
     * @brief Complete the full offscreen frame on the shared EGL context.
     * @param frame Recorded passes including the final color output.
     */
    void RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) override;

    /**
     * @brief Consumes the completed GPU timing samples and retains unresolved query results.
     * @return A batch of completed timing samples, removing them from the device.
     */
    [[nodiscard]] std::vector<float> TakeGpuFrameTimes() override;

private:

    /**
     * @brief Begin a GPU timestamp pair for an explicitly profiled offscreen submission.
     * @return True when the device accepted the query.
     */
    [[nodiscard]] bool BeginOffscreenGpuTiming();

    /**
     * @brief Finish initializing one EGL display, including its GLES 3 context and pipelines.
     * @param display Native graphics display connection.
     * @param requireWindow Whether the selected configuration must support a window surface.
     */
#if !defined(NXR_RENDER_GLES_EAGL)
    void InitializeDisplay(EGLDisplay display, bool requireWindow);
#endif

    /**
     * @brief Initialize renderer objects inside the active GLES 3 context.
     */
    void InitializeGl();

    /**
     * @brief Release all context-owned resources, allowing another ANGLE candidate to be tried.
     */
    void Reset() noexcept;

    /**
     * @brief Bind the existing stream for offscreen FBO work, preserving the window binding.
     */
    void RequireCurrent();

    /**
     * @brief Check that object names belong to the current context during error recovery.
     */
    [[nodiscard]] bool IsCurrent() const noexcept;

#if !defined(NXR_RENDER_GLES_EAGL)
    /**
     * @brief Bind the real context only when the active context or draw surface differs.
     * @param surface Native presentation surface supplied by the host.
     */
    void MakeCurrent(EGLSurface surface);

    /**
     * @brief Bind a drawable while preserving the native error for presentation recovery.
     * @param surface Window surface or idle pbuffer belonging to this device.
     * @return EGL_SUCCESS or the failure reported by the provider.
     */
    [[nodiscard]] EGLint BindSurface(EGLSurface surface);

    /**
     * @brief Share one initialization lease among devices that receive the same EGL display.
     */
    void RetainDisplay();

    /**
     * @brief Terminate EGL only when the last SDK context releases this display.
     */
    void ReleaseDisplay() noexcept;

#endif

    /**
     * @brief Compile one shader and collect the driver log on failure.
     * @param type Requested native format or resource type.
     * @param source Source resource read by the operation.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint Shader(GLenum type, const char* source);

    /**
     * @brief Link a vertex and fragment shader and release the temporary shader objects.
     * @param vertex Vertex shader or vertex data consumed by the operation.
     * @param fragment Fragment shader or fragment-stage input.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint Program(const char* vertex, const char* fragment);
    /**
     * @brief Link another program against an already compiled vertex stage.
     * @param vertex Compiled vertex shader used by the pipeline.
     * @param fragment Fragment shader or fragment-stage input.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint Program(GLuint vertex, const char* fragment);

    /**
     * @brief Reuse a compiled mesh vertex stage across forward and shadow links.
     * @param instanceMode Stream layout index for an individual draw, UBO batch or texture batch.
     * @return Shader name valid until the current EGL context is reset.
     */
    [[nodiscard]] GLuint CachedLitVertex(unsigned instanceMode);

    /**
     * @brief Create a sampleable RGBA8 texture, optionally populated with CPU data.
     * @param size Texture dimensions in pixels.
     * @param bytes Optional tightly packed RGBA8 source.
     * @param colorSpace RGB encoding used to select the internal format.
     * @return Driver texture name.
     * @param hdr Whether this operation uses an HDR target.
     */
    [[nodiscard]] GLuint GetTexture(
        PixelSize         size,
        const void*       bytes,
        TextureColorSpace colorSpace = TextureColorSpace::LINEAR,
        bool              hdr        = false);

    /**
     * @brief Reuse an existing GPU texture or upload lazily on the first draw.
     * @param binding Texture view whose backing image is cached.
     * @param programPage Upload a private SVM instruction image as one float texel per row.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint GetTexture(
        const std::shared_ptr<const Texture>& binding,
        bool                                  programPage = false);

    /**
     * @brief Upload the lookup volume on first use and keep it resident while its owner exists.
     * @param lookup Shared immutable color table used as the cache key.
     * @return Name of the resident GLES 3D texture.
     */
    [[nodiscard]] GLuint GetLookup(const std::shared_ptr<const ColorLut>& lookup);

    /**
     * @brief Cache immutable vertex data followed by the optional index range in a single GL
     * buffer.
     * @param source Source resource read by the operation.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint Buffer(
        const std::shared_ptr<const Geometry>& source,
        bool                                   endpointsOnly = false);

    /**
     * @brief Bind a matching framebuffer, adding a depth attachment only when needed.
     * @param index Index of the selected item or resource.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param depth Depth attachment or depth data consumed by the operation.
     * @return The target resource record that owns the offscreen attachments.
     */
    [[nodiscard]] GlesRenderTarget& Target(unsigned index, const Frame& frame, bool depth);

    /**
     * @brief Configure a caller-owned framebuffer using the usual scene attachment rules.
     * @param target Storage retained across compatible draws.
     * @param attachment Requested dimensions, format and depth policy.
     * @param depth Whether the draw requires a depth attachment.
     */
    void BindAttachments(GlesRenderTarget& target, const FrameTarget& attachment, bool depth);

    /**
     * @brief Delete the attachments and erase their names from the cached target record.
     * @param target Render target receiving the pass output.
     */
    void Destroy(GlesRenderTarget& target) noexcept;

    /**
     * @brief Bind or allocate the raster attachments for a multisampled scene.
     * @param target View image that will receive resolved color.
     * @param samples Supported samples per pixel, greater than one.
     * @param allowImplicit Whether the raster can resolve straight into the View image.
     */
    void BindMultisample(GlesRenderTarget& target, unsigned samples, bool allowImplicit);

    /**
     * @brief Choose a supported sample count for both scene color and depth.
     */
    [[nodiscard]] unsigned SceneSamples(bool hdr, unsigned requested);

    /**
     * @brief Delete multisample attachments while preserving the single-sample View image.
     */
    void DestroyMultisample(GlesRenderTarget& target) noexcept;

    /**
     * @brief Upload the canvas stream once and execute planned passes on the same real context.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param offscreen Whether to use an offscreen render target.
     * @param hostOutput Optional terminal conversion writing into the attached host framebuffer.
     */
    void Execute(const Frame& frame, bool offscreen, const OutputPass* hostOutput = nullptr);

    /**
     * @brief Release least recently used programs after the frame's GL calls are recorded.
     * @param keep Maximum number of recent variants to retain.
     */
    void TrimLitPrograms(std::size_t keep) noexcept;

    /**
     * @brief Choose framebuffer zero for presentation or a cached offscreen framebuffer.
     * @param index Index of the selected item or resource.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param offscreen Whether to use an offscreen render target.
     * @param depth Depth attachment or depth data consumed by the operation.
     */
    void BindTarget(unsigned index, const Frame& frame, bool offscreen, bool depth);

    /**
     * @brief Apply a complete depth-tested scene pass within its current scissor.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param pass Recorded pass configuration and resource references.
     * @param offscreen Whether to use an offscreen render target.
     * @param residentShadow Light-space plan whose atlas is already available.
     */
    void Draw(
        const Frame&       frame,
        const DrawPass&    pass,
        bool               offscreen,
        const ShadowPlan*& residentShadow);

    /**
     * @brief Select the color destination and backdrop source for the native scene draw.
     */
    enum class SceneStage {
        /**
         * @brief Draw the full View, capturing a backdrop at the transmission boundary.
         */
        VIEW,
        /**
         * @brief Resolve just the opaque prefix into the separate backdrop texture.
         */
        BACKDROP,
        /**
         * @brief Draw the full View while sampling an already resolved backdrop.
         */
        VIEW_WITH_BACKDROP,
        /**
         * @brief Draw the opaque prefix into scene color and the AO guides.
         */
        AMBIENT_OPAQUE,
        /**
         * @brief Draw transmission and transparency using the resolved opaque attachments.
         */
        AMBIENT_RESUME,
    };

    /**
     * @brief Rasterize scene packets and resolve the stage's color output.
     * @param frame Recorded frame and resources referenced by the pass.
     * @param pass Scene, View attachment and ordered draw range.
     * @param offscreen Whether to use an offscreen render target.
     * @param samples Supported raster sample count for the View attachments.
     * @param stage Selects the range and whether transmission can sample a finished backdrop.
     */
    void DrawScene(
        const Frame&    frame,
        const DrawPass& pass,
        bool            offscreen,
        unsigned        samples,
        SceneStage      stage);

    /**
     * @brief Resolve opaque depth into the view's retained color target for inspection.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param pass Recorded pass configuration and resource references.
     */
    void PreviewDepth(const Frame& frame, const DepthPreviewPass& pass);

    /**
     * @brief Bind the input texture and replacement pipeline for a fullscreen pass.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param source Source resource read by the operation.
     * @param target Render target receiving the pass output.
     * @param offscreen Whether to use an offscreen render target.
     * @param program Shader program bound or updated by the operation.
     * @param externalFramebuffer Host color attachment for a terminal conversion, or zero.
     */
    void BeginFullscreen(
        const Frame& frame,
        unsigned     source,
        unsigned     target,
        bool         offscreen,
        GLuint       program,
        GLuint       externalFramebuffer = 0);

    /**
     * @brief Replace the destination with a resolved color image and optional conversion.
     * @param frame Frame identifying both attachment extents.
     * @param pass Source, destination and display settings.
     * @param offscreen Whether to use an offscreen render target.
     * @param externalFramebuffer Host color attachment for a terminal conversion, or zero.
     */
    void DrawOutput(
        const Frame&      frame,
        const OutputPass& pass,
        bool              offscreen,
        GLuint            externalFramebuffer = 0);

    /**
     * @brief Configure mesh vertex streams in the shared scene vertex array.
     * @param buffer OpenGL buffer containing the packed vertex streams.
     * @param geometry Geometry and draw data referenced by the command.
     */
    void BindVertexStreams(GLuint buffer, const Geometry& geometry);
    /**
     * @brief Upload and retain wireframe elements without touching the source vertex streams.
     * @param source Original triangle geometry owning the cache entry's lifetime.
     * @return The native element buffer and its index count.
     */
    [[nodiscard]] std::pair<GLuint, GLsizei> WireframeBuffer(
        const std::shared_ptr<const Geometry>& source);

    /**
     * @brief Borrow the position-only shadow element buffer for a complete caster range.
     * @param source Immutable geometry owning the cache entry.
     * @return GLES buffer name, or zero to use the original element stream.
     */
    [[nodiscard]] GLuint ShadowIndexBuffer(const std::shared_ptr<const Geometry>& source);

    /**
     * @brief Submit indexed or nonindexed geometry from the active streams.
     * @param buffer OpenGL buffer containing the packed vertex streams.
     * @param draw Packet selecting the source geometry and raster topology.
     * @param elementBuffer Index buffer associated with indexed draws.
     * @param instances Number of consecutive placements submitted with the bound inputs.
     * @param shadowElements Optional indices for a complete opaque caster.
     */
    void DrawGeometry(
        GLuint                           buffer,
        const XOS::Nerion::Detail::Draw& draw,
        GLuint&                          elementBuffer,
        GLsizei                          instances      = 1,
        GLuint                           shadowElements = 0);

    /**
     * @brief Fill and bind the active prefix of a native instance allocation.
     * @param draws Consecutive compatible placements in this render pass.
     * @param texture Whether this batch uses the integer texture layout.
     * @param compact Whether the texture stores shared-basis placements.
     * @param reuseSample Whether the draw range may be repeated in this submission.
     * @param stats Counts of instance bytes retained or uploaded by this submission.
     */
    void BindMeshInstances(
        std::span<const XOS::Nerion::Detail::Draw> draws,
        bool                                       texture,
        bool                                       compact,
        bool                                       reuseSample,
        MeshInstanceStats&                         stats);

    /**
     * @brief Publish two compact texture bands while preserving queued draws.
     * @param block Texture slot and CPU bytes owned by the context.
     * @param draws Consecutive placements certified to share a common basis.
     * @param rows Number of padded texture rows needed by this command.
     * @param initialized Prefix using the same format in an earlier retained submission.
     * @param morph Scratch space for the influence records used by this command.
     * @param influences Updated count of the stored influence records.
     * @return Placement bytes transferred, excluding padded slots.
     */
    [[nodiscard]] std::size_t UploadCompactInstanceTexture(
        GlesMeshInstanceBlock&                     block,
        std::span<const XOS::Nerion::Detail::Draw> draws,
        std::size_t                                rows,
        std::size_t                                initialized,
        std::span<glm::uvec4>                      morph,
        std::size_t&                               influences);

    /**
     * @brief Bind a texture-backed instance slot and initialize its sampling state once.
     * @param block Context-owned slot with a cached name or zero before the first upload.
     */
    void BindInstanceTexture(GlesMeshInstanceBlock& block);

    /**
     * @brief Bind the selected instance allocation to its vertex-stage slot.
     * @param name Native texture or uniform buffer name created for this batch.
     * @param texture True for the integer texture variant. False for the uniform block.
     */
    void BindInstanceStorage(GLuint name, bool texture);

    /**
     * @brief Poll completion before updating an existing retained instance allocation in place.
     * @return True when every preceding read of the allocation has completed.
     */
    [[nodiscard]] bool CanPatchInstanceStorage() noexcept;

    /**
     * @brief Submit a single batch of wide-line instances.
     * @param draw Recorded wide line with its geometry and depth policy.
     * @param controls Native shader data packed for the current view.
     * @param ambientGuides Whether surviving fragments should clear the guides.
     * @return Program left active in the EGL context.
     */
    GLuint DrawWideLines(
        const XOS::Nerion::Detail::Draw& draw,
        const WideLineUniforms&          controls,
        bool                             ambientGuides);

    /**
     * @brief Draw sorted Gaussian quads into the current transparent scene range.
     * @param draw Camera-projected Gaussian instances and node opacity.
     * @param shift Subpixel offset of the current camera sample.
     */
    void DrawGaussians(const XOS::Nerion::Detail::Draw& draw, glm::vec2 shift);

    /**
     * @brief Upload an active palette and select rigid or skinned vertex processing.
     * @param location Shader uniform or binding location to update.
     * @param item Recorded item processed by this operation.
     */
    void BindSkin(GLint location, const XOS::Nerion::Detail::Draw& item);
    /**
     * @brief Set the resource slots common to every mesh vertex program.
     * @param program Shader program bound or updated by the operation.
     * @param binding Indexed buffer slot for this program's Morph block.
     * @return Uniform location for the morph target count, or a negative location if absent.
     */
    [[nodiscard]] GLint ConfigureMorphProgram(GLuint program, GLuint binding = 3);
    /**
     * @brief Bind a cached geometry delta atlas and upload only this instance's active weights.
     * @param countLocation Shader location receiving the element count.
     * @param item Recorded item processed by this operation.
     */
    void BindMorph(GLint countLocation, const XOS::Nerion::Detail::Draw& item);
    /**
     * @brief Obtain the immutable vertex displacement texture for a geometry.
     * @param geometry Geometry and draw data referenced by the command.
     * @return The OpenGL object name associated with the resource.
     */
    [[nodiscard]] GLuint MorphTexture(const std::shared_ptr<const Geometry>& geometry);
    /**
     * @brief Rasterize the light depth atlas for a scene view.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param plan Compiled pass plan to execute.
     */
    void DrawShadows(const Frame& frame, const ShadowPlan& plan);

    /**
     * @brief Bind fresh uniform storage for a batched depth command.
     * @param instances Placements sharing a depth pipeline and atlas face.
     * @param morph Positional influences addressed by the instance records.
     */
    void BindShadowInstances(
        std::span<const ShadowInstance> instances,
        std::span<const glm::uvec4>     morph);
    /**
     * @brief Set up comparison depth storage bound to the shadow sampling unit.
     * @param size Requested dimensions or storage size for the resource.
     */
    void PrepareShadowAtlas(PixelSize size);
    /**
     * @brief Reestablish the renderer's GL state after external commands on the context.
     */
    void RestoreRendererState();

#if defined(NXR_RENDER_HAS_SKIA)
    /**
     * @brief Paint the frame's Skia layers on this device's current physical EGL context.
     * @param frame Recorded frame and the resources referenced by its passes.
     */
    void DrawSkiaLayers(const Frame& frame);
#endif
    /**
     * @brief Link the opaque or alpha-cutout caster program on its first use.
     * @param alphaMask Mask data used by cutout rendering.
     * @param clipped Whether an opaque caster needs a clipping fragment stage.
     * @return Cached shader program variant for the requested shadow pass.
     */
    [[nodiscard]] const GlesShadowProgram& ShadowProgram(bool alphaMask, bool clipped);

    /**
     * @brief Associate a forward or shadow fragment program with the clipping buffer.
     */
    void ConfigureClipping(GLuint program);

    /**
     * @brief Upload the plane block when consecutive draws use different materials.
     */
    void BindClipping(const RasterMaterial& clipping);

    /**
     * @brief Find or link the forward program for this material and framebuffer.
     * @param material Draw material controlling shader features, or null for the general program.
     * @param ambientGuides Whether to also emit world normal and ambient radiance.
     * @param instanced Whether this command binds a placement stream.
     * @param instanceTexture Whether the stream uses the texture-backed variant.
     * @param normalOutput Whether to use the untextured normal material shader.
     * @param specialize Whether the compiler should remove unused material paths.
     * @param sky Whether the program only evaluates scene background radiance.
     * @param receivesShadows Whether the draw can sample the View's shadow atlas.
     * @param environmentShadows Include the distant source filter only for active HDR tiles.
     * @return Cached program for subsequent draws with the same shader features.
     */
    [[nodiscard]] const GlesLitProgram& LitProgram(
        const MeshMaterial* material           = nullptr,
        bool                ambientGuides      = false,
        bool                instanced          = false,
        bool                instanceTexture    = false,
        bool                normalOutput       = false,
        bool                specialize         = true,
        bool                sky                = false,
        bool                receivesShadows    = true,
        bool                environmentShadows = false);

    /**
     * @brief Find or link the unlit mesh program for the current framebuffer output layout.
     * @param ambientGuides Whether to write zero to the AO guides for surviving fragments.
     * @param depthMirror Whether this draw uses a planar depth capture.
     * @param instanced Whether this command binds a placement stream.
     * @param instanceTexture Whether the stream uses the texture-backed variant.
     * @param reversedDepth Preserve the projection's zero-to-one depth precision.
     * @return Cached mesh program with its native uniform locations.
     */
    [[nodiscard]] const GlesMeshProgram& MeshProgram(
        bool ambientGuides,
        bool depthMirror     = false,
        bool instanced       = false,
        bool instanceTexture = false,
        bool reversedDepth   = false);

    /**
     * @brief Draw a custom image shader with the ordered stack's primary and auxiliary textures.
     * @param frame Submission owning the attachments and effect inputs.
     * @param pass Recorded shader evaluation.
     * @param offscreen Whether target zero is an image rather than the window.
     */
    void DrawShader(const Frame& frame, const ShaderPass& pass, bool offscreen);

    /**
     * @brief Allocate the scene-linear refraction image or reuse matching storage.
     * @param target Device-local image and framebuffer to prepare.
     * @param size Pixel dimensions of the View backdrop.
     * @param hdr Whether the source uses half-float color.
     * @param mipmapped Enable trilinear filtering only for the refraction chain.
     */
    void PrepareBackdrop(GlesRenderTarget& target, PixelSize size, bool hdr, bool mipmapped = true);

    /**
     * @brief Bind the cached one-texel scene clear as the refraction source.
     * @param color Straight-linear View clear color.
     * @param hdr Whether the View uses half-float color.
     * @param framebuffer Scene framebuffer to restore after filling the texel.
     */
    void BindUniformBackdrop(Color color, bool hdr, GLuint framebuffer);

    /**
     * @brief Copy and mipmap the opaque view rectangle, preserving the depth attachment.
     * @param source Format and extent of the framebuffer being read.
     * @param clip Top-down rectangle of the view within the source.
     * @param framebuffer Native scene framebuffer containing the opaque samples.
     */
    void CaptureBackdrop(const FrameTarget& source, PixelRect clip, GLuint framebuffer);

    /**
     * @brief Blend a batch of logical rectangles using one instanced draw.
     */
    void DrawCanvas(const Frame& frame, const CanvasPass& pass, bool offscreen);

    /**
     * @brief Sample the filtered target into its parent using premultiplied alpha.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param pass Recorded pass configuration and resource references.
     * @param offscreen Whether to use an offscreen render target.
     */
    void Composite(const Frame& frame, const CompositePass& pass, bool offscreen);

    /**
     * @brief Clear the bound color attachment with all channels and no scissor.
     * @param color Straight-alpha clear value in the attachment's color space.
     */
    void ClearBoundColor(Color color);

    /**
     * @brief Owns the matching EGL and GLES dispatch libraries.
     */
    GlesApi api_;

    /**
     * @brief Context-local AO programs and framebuffer attachments.
     */
    GlesAmbientOcclusion ambient_{api_};

    /**
     * @brief Whether the context supports half-float colors for composition and AO guides.
     */
    bool half_float_renderable_{};

    /**
     * @brief Whether ANGLE writes the first framebuffer row to the last CPU row.
     */
    bool reverse_readback_{};

    /**
     * @brief Aliased point size range queried once from the current GLES device.
     */
    PointRasterLimits point_limits_{};

    /**
     * @brief Maximum GL texture width or height supported by the active context.
     */
    GLint max_texture_extent_{2048};

    /**
     * @brief Optional timer queries owned by this device's one physical EGL context.
     */
    std::unique_ptr<GlesFrameTimer> timer_;

    /**
     * @brief Offscreen profiling queries kept separate from application presentation samples.
     */
    std::unique_ptr<GlesFrameTimer> readback_timer_;

    /**
     * @brief Number of forward programs that can be reused across frames.
     */
    const std::size_t forward_pipeline_capacity_;

    /**
     * @brief Whether to allocate GPU timestamp queries for presentation.
     */
    bool gpu_timing_;

    /**
     * @brief Isolated description captured from the selected driver.
     */
    std::string driver_name_;

    /**
     * @brief Avoid an in-pass resolve on ANGLE Metal builds that lose the multisample contents.
     */
    bool separate_multisample_backdrop_{};

    /**
     * @brief EGL presents framebuffer zero. EAGL presents the layer-backed framebuffer.
     */
    GLuint presentation_framebuffer_{};

#if defined(NXR_RENDER_GLES_EAGL)
    /**
     * @brief The native iOS stream owns the layer storage or borrows the host context.
     */
    EaglContext eagl_;
#else
    /**
     * @brief EGL display shared by this device's surfaces.
     */
    EGLDisplay display_{EGL_NO_DISPLAY};

    /**
     * @brief RGBA8/depth configuration for the window and idle surface.
     */
    EGLConfig config_{};

    /**
     * @brief Keeps object names local to this GLES device.
     */
    EGLContext context_{EGL_NO_CONTEXT};
    /**
     * @brief Keeps the context usable when the host window is detached.
     */
    EGLSurface idle_{EGL_NO_SURFACE};

    /**
     * @brief EGL surface for presenting into the host window.
     */
    EGLSurface window_{EGL_NO_SURFACE};

    /**
     * @brief Detects redundant attachment calls for the same native object.
     */
    void* window_handle_{};

    /**
     * @brief Display connection and optional X11 visual used for this EGL configuration.
     */
    void*         display_connection_{};
    unsigned long visual_id_{};
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
    /**
     * @brief CGL window retained until the corresponding EGL surface has been destroyed.
     */
    std::shared_ptr<void> cgl_window_;

    /**
     * @brief Only ANGLE's macOS OpenGL translator presents through a CAOpenGLLayer.
     */
    bool uses_cgl_window_{};

    /**
     * @brief Update point-to-pixel mapping only when the native layout changes.
     */
    void Resize(PixelSize size, float ratio) override {
        if (cgl_window_) {
            ResizeCglWindowLayer(cgl_window_.get(), size, ratio);
        }
    }
#endif
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
    /**
     * @brief Wayland wrapper outlives the EGLSurface that borrows it.
     */
    std::unique_ptr<WaylandEglWindow> wayland_window_;

    void Resize(PixelSize size, float) override {
        if (wayland_window_) {
            wayland_window_->Resize(size);
        }
    }
#endif

#endif
    /**
     * @brief Whether this instance holds an EGL display reference.
     */
    bool initialized_{};

    /**
     * @brief Uses the host's current context without changing its EGL binding or ownership.
     */
    bool borrowed_{};

    /**
     * @brief External GL or Ganesh may have changed bindings since the last Nerion pass.
     */
    bool state_dirty_{};

    /**
     * @brief Reused draw framebuffer for exporting into a host texture.
     */
    GLuint host_framebuffer_{};

    /**
     * @brief True once all GLES cleanup entry points are available.
     */
    bool loaded_{};

    /**
     * @brief Seven ordinary mesh variants and three reverse depth vertex layouts.
     */
    std::array<GlesMeshProgram, 10> mesh_programs_{};

    /**
     * @brief Orphaned fallback block when retention would exceed the instance storage budget.
     */
    GlesMeshInstanceBlock instance_scratch_;

    /**
     * @brief Maximum record count declared by this device's instanced shader variants.
     */
    unsigned mesh_instance_capacity_ = kGlesMinimumMeshInstances;

    /**
     * @brief Retained native blocks addressed in draw order and the next block within a frame.
     */
    std::vector<GlesMeshInstanceBlock> instance_blocks_;
    std::size_t                        instance_batch_{};

    /**
     * @brief Retain two large batches per frame and share scratch storage for additional batches.
     * @details At most three texture-backed stores are allocated for one context.
     */
    std::array<GlesMeshInstanceBlock, 2> instance_textures_;
    GlesMeshInstanceBlock                instance_texture_scratch_;
    std::size_t                          instance_texture_batch_{};

    /**
     * @brief Reusable upload bytes for the column bands of one large mesh batch.
     */
    std::vector<std::byte> instance_texture_upload_;

    /**
     * @brief Covers prior reads of retained instance allocations on this context.
     */
    GLsync instance_fence_{};

    /**
     * @brief Cached zero-timeout fence result, polled only on a changed retained batch.
     */
    std::optional<bool> instance_storage_idle_;

    /**
     * @brief Placement count and retained native name of a rigid batch used by earlier samples.
     * @details The key borrows the draw span only for the current Execute() call.
     */
    std::unordered_map<const XOS::Nerion::Detail::Draw*, GlesSampledInstanceBatch>
        sampled_instance_batches_;

    /**
     * @brief Linked custom programs retained independently of each pass's uniforms.
     */
    std::map<const FullscreenShader*, GlesShaderProgram> custom_programs_;

    /**
     * @brief Forward programs indexed by material features and raster layout, with LRU eviction.
     */
    PipelineLru<unsigned, std::unique_ptr<GlesLitProgram>> lit_programs_;

    /**
     * @brief Specialized keys rejected by this driver. Retry their general variant after eviction.
     */
    std::bitset<kForwardLitProgramCount + 3> rejected_lit_programs_;

    /**
     * @brief Successful forward shader program links on this submission device.
     */
    std::uint64_t forward_pipeline_builds_{};

    /**
     * @brief Compiled forward vertex stages shared by programs in each instance layout.
     */
    std::array<GLuint, 3> lit_vertices_{};

    /**
     * @brief Reusable mipmapped backdrop color and its framebuffer.
     */
    GlesRenderTarget backdrop_;

    /**
     * @brief One flipped primary image shared by missing, active custom sampler slots.
     */
    GlesRenderTarget auxiliary_source_;

    /**
     * @brief One cached clear color and its texel for each supported scene color format.
     */
    std::array<GlesRenderTarget, 2>                    uniform_backdrops_{};
    std::array<std::optional<std::array<float, 4>>, 2> uniform_colors_{};

    /**
     * @brief Reusable depth storage and framebuffer for the current scene light atlas.
     */
    GLuint shadow_texture_{}, shadow_framebuffer_{};

    /**
     * @brief Rigidity and raster inputs of the depth currently stored in shadow_texture_.
     */
    ShadowAtlasCache shadow_depth_cache_;

    /**
     * @brief Read the depth atlas with comparisons disabled during blocker search.
     */
    GLuint shadow_depth_sampler_{};
#if defined(NXR_RENDER_HAS_SKIA)
    /**
     * @brief Logical Skia GPU context sharing the physical GLES object namespace.
     */
    sk_sp<GrDirectContext> skia_;

    /**
     * @brief Validated entry points for the physical context, retained even after Ganesh starts.
     */
    sk_sp<const GrGLInterface> skia_interface_;
#endif
    PixelSize shadow_size_{};

    /**
     * @brief Uniform storage and lazily compiled shadow depth programs.
     */
    GLuint                           shadow_buffer_{};
    std::array<GlesShadowProgram, 3> shadow_programs_{};

    /**
     * @brief Opaque depth pipeline and its separate placement and influence buffers.
     */
    GLuint                shadow_instances_program_{};
    std::array<GLuint, 2> shadow_instance_buffers_{};

    /**
     * @brief Shared lighting block streamed once per lit view.
     */
    GLuint lighting_buffer_{};

    /**
     * @brief Streaming GL block for the current draw's material planes.
     */
    GLuint clipping_buffer_{};

    /**
     * @brief Reuse a pose across shadow faces and forward passes without rewriting
     * an in-flight block. Allocate on demand, bounded to 256 KiB per context.
     */
    std::array<GLuint, 16> palette_buffers_{};

    /**
     * @brief Borrow immutable palette identities only while Execute owns the frame.
     */
    std::array<const Matrix*, 16> palette_sources_{};

    /**
     * @brief Number of populated slots in this submission. Larger crowds cycle
     * through these slots without growing GPU memory.
     */
    std::size_t palette_writes_{};

    /**
     * @brief GPU block streamed with the current draw's active entries.
     */
    GLuint morph_buffer_{};

    /**
     * @brief Bounded upload of many immutable Morph poses used by a light atlas.
     */
    GlesShadowMorphStream shadow_morph_stream_;

    /**
     * @brief Borrowed palette and morph identities last uploaded into the private GL blocks.
     */
    const Matrix*   uploaded_palette_{};
    const DrawPose* uploaded_morph_{};

    /**
     * @brief Immutable GGX lookup for draws that use its texture slot for anisotropy.
     */
    GLuint dfg_buffer_{};

    /**
     * @brief Immutable rectangular-light fit split at the GLES minimum block size.
     */
    std::array<GLuint, kAreaTableBlocks.size()> area_table_buffers_{};

    /**
     * @brief Immutable deformation textures keyed by the geometry that owns their deltas.
     */
    std::map<std::weak_ptr<const Geometry>, GLuint, std::owner_less<void>> morph_textures_;

    /**
     * @brief Pipeline for instanced Canvas2D rectangles.
     */
    GLuint canvas_program_{};

    /**
     * @brief Pipeline for texture sampling and post-composite filters.
     */
    GLuint composite_program_{};

    /**
     * @brief Last-pass color conversion and its settings uniform.
     */
    GLuint output_program_{};
    GLint  output_location_{};

    /**
     * @brief Pipeline and clip-plane uniform for linear opaque depth.
     */
    GLuint depth_preview_program_{};
    GLint  depth_clip_location_{};

    /**
     * @brief Lazily linked FXAA program and inverse input-size uniform.
     */
    GLuint fxaa_program_{};
    GLint  fxaa_pixel_size_{};

    /**
     * @brief Shared color effect program and its two uniform locations.
     */
    GLuint color_effects_program_{};
    GLint  color_effects_info_{}, color_effects_controls_{};

    /**
     * @brief Lazily linked depth-of-field program and its lens and projection locations.
     */
    GLuint bokeh_program_{};
    GLint  bokeh_lens_{}, bokeh_projection_{};

    /**
     * @brief Cached program and camera controls for mesh-based occlusion.
     */
    GLuint occlusion_program_{};
    GLint  occlusion_controls_{};

    /**
     * @brief Imported material images start with the top row, unlike GLES attachments.
     */
    GLint external_guide_{};

    /**
     * @brief Lazily linked pixelated resolve and its edge controls.
     */
    GLuint pixelated_program_{};
    GLint  pixelated_controls_{};

    /**
     * @brief Lazily linked OutlinePass shader and its stage controls.
     */
    GLuint outline_program_{};
    GLint  outline_controls_{};

    /**
     * @brief Lazily linked transition program and its packed mix controls.
     */
    GLuint transition_program_{};
    GLint  transition_controls_{};

    /**
     * @brief Lazily linked five-texture bloom resolve and its weighted tint array location.
     */
    GLuint unreal_bloom_program_{};
    GLint  unreal_bloom_gains_{};

    /**
     * @brief Shared SMAA area-search program and its inverse-extent uniform.
     */
    GLuint smaa_weights_program_{};
    GLint  smaa_pixel_step_{};

    /**
     * @brief Cached 3D lookup program and the two vectors describing the current grade.
     */
    GLuint lut_program_{};
    GLint  lut_minimum_{}, lut_domain_{};

    /**
     * @brief One linked halftone program and its three per-draw control vectors.
     */
    GLuint halftone_program_{};
    GLint  halftone_controls_{};

    /**
     * @brief Atlas writer and its packed grid uniforms, linked on first use.
     */
    GLuint halftone_atlas_program_{};
    GLint  halftone_atlas_controls_{};

    /**
     * @brief Attribute state owned by this context.
     */
    GLuint vao_{};

    /**
     * @brief Canvas rectangle attributes with an instance divisor.
     */
    GLuint canvas_vao_{};

    /**
     * @brief Filterable scalar extent, immutable uploads and programs indexed by classification.
     */
    GLint                volume_extent_{};
    GlesVolumeCache      volumes_;
    GlesVolumeProjection volume_projection_;
    GLuint               volume_resolve_{};

    /**
     * @brief Populate the retained layer before binding the scene's multisample framebuffer.
     * @param frame Source packets, lighting and target descriptions.
     * @param pass Scene pass about to be encoded.
     * @return Absolute draw index to resolve, or an invalid index on a cache miss.
     */
    [[nodiscard]] std::size_t PrepareVolume(const Frame& frame, const DrawPass& pass);

    /**
     * @brief Render a cached color and depth layer using the current viewport and depth test.
     */
    void ResolveVolume();

    std::array<GlesVolumeProgram, 4> volume_programs_{};

    /**
     * @brief Link an opaque grid shader once for all matching materials.
     * @param mode Scalar classification in Volume::Mode order.
     * @return Borrowed context-local pipeline and its uniform locations.
     */
    const GlesVolumeProgram& VolumeProgram(unsigned mode);

    /**
     * @brief Lazily linked point programs indexed by raster, UV, morph and AO output features.
     */
    std::array<GlesPointProgram, 16> point_programs_{};

    /**
     * @brief Wide line programs with ordinary color or color and empty AO guides.
     */
    std::array<GlesWideLineProgram, 3> wide_line_programs_{};

    /**
     * @brief Lazily linked Gaussian program, quad attributes and its clip-shift uniform.
     */
    GLuint gaussian_program_{};
    GLuint gaussian_vao_{};
    GLint  gaussian_controls_{-1};

    /**
     * @brief Streamed rectangle instances for the current frame.
     */
    GLuint canvas_buffer_{};

    /**
     * @brief Default texture for untextured draws.
     */
    GLuint white_{};

    /**
     * @brief Composite grayscale and opacity uniform index.
     */
    GLint filter_location_{};
    /**
     * @brief Transient frame attachments, including the readback framebuffer.
     */
    std::vector<GlesRenderTarget> targets_;

    /**
     * @brief Device-local FBOs that survive changes in View Tree order or visibility.
     */
    std::map<std::weak_ptr<const std::byte>, GlesRenderTarget, std::owner_less<>> retained_targets_;

    /**
     * @brief Sample counts supported for RGBA8 and RGBA16F scene targets, queried on demand.
     */
    std::array<unsigned, 2> scene_sample_masks_{};

    /**
     * @brief Optional GLES render-to-texture entry points for color attachment and depth storage.
     */
    using AttachMultisampleTexture =
        void(GL_APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint, GLsizei);
    AttachMultisampleTexture                      attach_multisample_texture_{};
    decltype(&::glRenderbufferStorageMultisample) allocate_implicit_depth_{};

    /**
     * @brief Sample counts that this context rejected for an implicit RGBA8 framebuffer.
     */
    unsigned implicit_sample_failures_{};

    /**
     * @brief Resolved transient or retained attachments used by the current plan.
     */
    std::vector<GlesRenderTarget*> attachments_;

    // Immutable geometry buffers keyed by CPU ownership.
    std::map<std::weak_ptr<const Geometry>, GLuint, std::owner_less<void>> buffers_;

    /**
     * @brief Compact position-only buffers allocated on the first independent quad draw.
     */
    std::map<std::weak_ptr<const Geometry>, GLuint, std::owner_less<void>> line_endpoints_;
    /**
     * @brief Lazy element-only allocations for the meshes drawn as wireframes.
     */
    std::map<std::weak_ptr<const Geometry>, std::pair<GLuint, GLsizei>, std::owner_less<void>>
        wireframes_;

    /**
     * @brief Lazy alternate shadow element buffers with no additional vertex storage.
     */
    std::map<std::weak_ptr<const Geometry>, GLuint, std::owner_less<void>> shadow_indices_;
    // Color textures keyed by CPU ownership.
    std::map<std::weak_ptr<const Texture>, GLuint, std::owner_less<void>> textures_;

    /**
     * @brief Shared color lookup volumes with the same lifetime policy as material textures.
     */
    std::map<std::weak_ptr<const ColorLut>, GLuint, std::owner_less<void>> lookups_;

    /**
     * @brief Combined PBR data textures that share the ordinary GGX lookup's unit.
     */
    MaterialDataCache material_data_;
};

/**
 * @brief Build the window/pbuffer configuration and leave the idle drawable current.
 */
void GlesDevice::Initialize(const Surface* initialSurface) {
#if defined(NXR_RENDER_GLES_EAGL)
    eagl_.Open(borrowed_);
    initialized_ = true;
    InitializeGl();
    driver_name_ = borrowed_ ? "Host EAGL" : "System EAGL";
    if (const auto* renderer = api_.gl_get_string_(GL_RENDERER)) {
        driver_name_ += " / ";
        driver_name_ += reinterpret_cast<const char*>(renderer);
    }
#else
    const bool desktopSurface =
        initialSurface && (initialSurface->Kind() == SurfaceKind::X11_WINDOW ||
                           initialSurface->Kind() == SurfaceKind::WAYLAND_SURFACE);
    void* nativeDisplay = desktopSurface ? initialSurface->NativeDisplay() : nullptr;
    if (desktopSurface) {
        display_connection_ = nativeDisplay;
        visual_id_          = initialSurface->X11Visual();
    }
    if (borrowed_) {
        /*
         * Query through the selected EGL provider to avoid mixing handles from different loaders.
         */
        context_ = api_.egl_get_current_context_();
        if (context_ == EGL_NO_CONTEXT) {
            throw std::invalid_argument(
                "Host GLES requires a current context from the selected EGL provider");
        }
        InitializeGl();
        driver_name_ = "Host EGL";
        return;
    }

    const char*            reported      = api_.AllowsAnglePlatform()
                                               ? api_.egl_query_string_(EGL_NO_DISPLAY, EGL_EXTENSIONS)
                                               : nullptr;
    const std::string_view extensions    = reported ? reported : "";
    const auto             captureDriver = [&](std::string_view label) {
        const auto* renderer = reinterpret_cast<const char*>(api_.gl_get_string_(GL_RENDERER));
        driver_name_.assign(label);
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
        uses_cgl_window_ = label == "Desktop OpenGL";
#endif
        const auto* version = reinterpret_cast<const char*>(api_.gl_get_string_(GL_VERSION));
        // The Emulator build can lose opaque depth after resolving a live multisample pass.
        separate_multisample_backdrop_ =
            label == "Metal" && version &&
            std::string_view{version}.find("fbf66f49c7cc") != std::string_view::npos;
        if (renderer && *renderer) {
            driver_name_.append(" / ").append(renderer);
        }
    };
    if (!HasExtensionToken(extensions, "EGL_ANGLE_platform_angle")) {
        const auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
            api_.egl_get_proc_address_("eglGetPlatformDisplayEXT"));
        EGLDisplay display = EGL_NO_DISPLAY;
        if (desktopSurface && platform) {
            /*
             * eglGetDisplay(DEFAULT_DISPLAY) can choose a different server in a mixed session.
             */
            display = platform(
                initialSurface->Kind() == SurfaceKind::WAYLAND_SURFACE ? 0x31D8 : 0x31D5,
                nativeDisplay,
                nullptr);
        } else {
            EGLNativeDisplayType localDisplay = EGL_DEFAULT_DISPLAY;
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
            /*
             * Legacy X11 EGL accepts the actual display connection. Other native EGL ABIs may
             * represent the default display with an integer smaller than a pointer.
             */
            if (nativeDisplay) {
                localDisplay = reinterpret_cast<EGLNativeDisplayType>(nativeDisplay);
            }
#endif
            display = api_.egl_get_display_(localDisplay);
        }
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
        try {
            InitializeDisplay(display, initialSurface != nullptr);
        } catch (const std::runtime_error&) {
            /*
             * A headless Pi can have no X11 or Wayland server. Retry only display acquisition
             * failures, and only when Mesa advertises its surfaceless platform.
             */
            const auto* platforms = api_.egl_query_string_(EGL_NO_DISPLAY, EGL_EXTENSIONS);
            if (initialSurface || initialized_ || !platform || !platforms ||
                !HasExtensionToken(platforms, "EGL_MESA_platform_surfaceless")) {
                throw;
            }
            constexpr EGLenum mesaSurfaceless = 0x31DD;
            InitializeDisplay(platform(mesaSurfaceless, nullptr, nullptr), false);
        }
#else
        InitializeDisplay(display, initialSurface != nullptr);
#endif
        captureDriver("System EGL");
        return;
    }

    const auto platformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
        api_.egl_get_proc_address_("eglGetPlatformDisplayEXT"));
    if (!platformDisplay) {
        throw EglError(api_, "Resolving the ANGLE platform display");
    }
    std::string failures;
    // ANGLE backends vary by platform. Test actual context and shader creation before committing to
    // one candidate.
    for (const auto& candidate : angleDisplays) {
        if (!HasExtensionToken(extensions, candidate.extension_)) {
            continue;
        }
        try {
            const auto             attributes = candidate.Attributes();
            std::array<EGLint, 13> requested{};
            auto                   end = std::copy(
                attributes.begin(),
                std::find(attributes.begin(), attributes.end(), EGL_NONE),
                requested.begin());
            if (desktopSurface) {
                /*
                 * EGL_PLATFORM_ANGLE_NATIVE_PLATFORM_TYPE_ANGLE
                 */
                *end++ = 0x348F;
                *end++ = initialSurface->Kind() == SurfaceKind::WAYLAND_SURFACE ? 0x31D8 : 0x31D5;
            }
            *end = EGL_NONE;
            InitializeDisplay(
                platformDisplay(anglePlatform, nativeDisplay, requested.data()),
                initialSurface != nullptr);
            captureDriver(candidate.name_);
            return;
        } catch (const std::runtime_error& error) {
            Reset();
            failures.append("\n").append(candidate.name_).append(": ").append(error.what());
        }
    }
    if (failures.empty()) {
        failures = " No supported hardware backend extensions were advertised.";
    }
    throw std::runtime_error("Could not initialize ANGLE with a GLES 3 context." + failures);
#endif
}

#if !defined(NXR_RENDER_GLES_EAGL)
/**
 * @brief Finish initializing one EGL display, including its GLES 3 context and pipelines.
 * @param display Native graphics display connection.
 * @param requireWindow Whether the selected configuration must support a window surface.
 */
void GlesDevice::InitializeDisplay(EGLDisplay display, bool requireWindow) {
    display_ = display;
    if (display_ == EGL_NO_DISPLAY) {
        throw EglError(api_, "Creating the EGL display");
    }
    RetainDisplay();
    if (!api_.egl_bind_api_(EGL_OPENGL_ES_API)) {
        throw EglError(api_, "Selecting OpenGL ES");
    }
    const auto* extensions = api_.egl_query_string_(display_, EGL_EXTENSIONS);
    const bool  surfaceless =
        extensions && HasExtensionToken(extensions, "EGL_KHR_surfaceless_context");
    const auto chooseConfig = [&](EGLint surfaceTypes) -> EGLConfig {
        const EGLint attributes[]{
            EGL_RENDERABLE_TYPE,
            EGL_OPENGL_ES3_BIT_KHR,
            EGL_SURFACE_TYPE,
            surfaceTypes,
            EGL_RED_SIZE,
            8,
            EGL_GREEN_SIZE,
            8,
            EGL_BLUE_SIZE,
            8,
            EGL_ALPHA_SIZE,
            8,
            EGL_DEPTH_SIZE,
            24,
            EGL_NONE};
        EGLint count{};
        if (!visual_id_) {
            EGLConfig first{};
            if (!api_.egl_choose_config_(display_, attributes, &first, 1, &count)) {
                throw EglError(api_, "Choosing a GLES 3 window configuration");
            }
            return count ? first : nullptr;
        }

        /*
         * EGL does not filter by the native X11 visual. The existing window's immutable
         * visual must match even when retrying with fewer surface type requirements.
         */
        if (!api_.egl_choose_config_(display_, attributes, nullptr, 0, &count)) {
            throw EglError(api_, "Counting native window framebuffer configurations");
        }
        if (!count) {
            return nullptr;
        }
        std::vector<EGLConfig> candidates(static_cast<std::size_t>(count));
        if (!api_.egl_choose_config_(display_, attributes, candidates.data(), count, &count)) {
            throw EglError(api_, "Reading native window framebuffer configurations");
        }
        candidates.resize(static_cast<std::size_t>(count));
        for (const auto candidate : candidates) {
            EGLint visual{};
            if (api_.egl_get_config_attrib_(display_, candidate, EGL_NATIVE_VISUAL_ID, &visual) &&
                static_cast<unsigned long>(visual) == visual_id_) {
                return candidate;
            }
        }
        return nullptr;
    };

    /*
     * Prefer a configuration that also accepts the idle pbuffer. Wayland EGL can expose
     * only window configurations while allowing FBO draws with no surface bound.
     */
    config_         = chooseConfig(EGL_WINDOW_BIT | EGL_PBUFFER_BIT);
    bool windowOnly = !config_ && surfaceless;
    if (windowOnly) {
        config_ = chooseConfig(EGL_WINDOW_BIT);
    }
    if (!config_ && !requireWindow) {
        /*
         * A headless Mesa display can expose only pbuffer configurations.
         */
        config_    = chooseConfig(EGL_PBUFFER_BIT);
        windowOnly = false;
    }
    if (!config_) {
        throw std::runtime_error("No RGBA8 GLES 3 configuration matches the native drawable");
    }
    // Request an OpenGL ES 3 client context.
    const EGLint contextAttributes[]{EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    context_ = api_.egl_create_context_(display_, config_, EGL_NO_CONTEXT, contextAttributes);
    if (context_ == EGL_NO_CONTEXT) {
        throw EglError(api_, "Creating a GLES 3 context");
    }

    /*
     * A surfaceless EGL context can keep its FBOs alive without switching to a native pbuffer.
     * Fall back to the small drawable for providers that require one for offscreen rendering.
     */
    const auto idleStatus = surfaceless ? BindSurface(EGL_NO_SURFACE) : EGL_BAD_MATCH;
    if (idleStatus != EGL_SUCCESS) {
        if (windowOnly) {
            throw EglError(idleStatus, "Binding the surfaceless GLES context");
        }
        const EGLint pbufferAttributes[]{EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
        idle_ = api_.egl_create_pbuffer_surface_(display_, config_, pbufferAttributes);
        if (idle_ == EGL_NO_SURFACE) {
            throw EglError(api_, "Creating the idle pbuffer");
        }
        MakeCurrent(idle_);
    }
    InitializeGl();
}

#endif

/**
 * @brief Create the renderer's reusable GL state in the current context.
 */
void GlesDevice::InitializeGl() {
    api_.LoadGles();
    GLint majorVersion = 0;
    api_.gl_get_integerv_(GL_MAJOR_VERSION, &majorVersion);
    if (majorVersion < 3) {
        throw std::runtime_error("The selected driver did not create a GLES 3 context");
    }
    loaded_ = true;
    api_.gl_get_integerv_(GL_MAX_TEXTURE_SIZE, &max_texture_extent_);

    /*
     * The host may have a pixel unpack buffer bound before the first texture upload.
     */
    if (borrowed_) {
        RestoreRendererState();
    }

    // Use the actual block limit, with a bounded allocation even on desktop GLES drivers.
    GLint blockBytes{};
    api_.gl_get_integerv_(GL_MAX_UNIFORM_BLOCK_SIZE, &blockBytes);
    if (blockBytes > 0) {
        constexpr unsigned kMaxBatch = 512;
        mesh_instance_capacity_ =
            std::min(kMaxBatch, unsigned(blockBytes) / unsigned(sizeof(RasterInstance)));
    }

    std::array<GLfloat, 2> pointRange{1, 1};
    api_.gl_get_floatv_(GL_ALIASED_POINT_SIZE_RANGE, pointRange.data());
    /*
     * The aliased range does not guarantee fractional precision. Some GLES
     * drivers round to whole pixels, which breaks perspective attenuation.
     */
    point_limits_          = {pointRange[0], pointRange[1], 1};
    const auto* extensions = reinterpret_cast<const char*>(api_.gl_get_string_(GL_EXTENSIONS));
    /*
     * A complete native path requires filtered scientific grids and the
     * full transfer curve. Limited drivers retain the CPU projector.
     */
    reverse_readback_ =
        extensions && HasExtensionToken(extensions, "GL_ANGLE_pack_reverse_row_order");
    volume_extent_ = 0;
    if (max_texture_extent_ >= 4096 && extensions &&
        HasExtensionToken(extensions, "GL_OES_texture_float_linear")) {
        api_.gl_get_integerv_(GL_MAX_3D_TEXTURE_SIZE, &volume_extent_);
    }
    /*
     * On ANGLE Metal an encoder break can resolve the texture while more
     * geometry still needs the original per-sample color and depth. Keep a
     * reusable multisample renderbuffer there and resolve once at pass end.
     * Inspect the active driver directly, including borrowed EGL contexts.
     */
    const auto* renderer = reinterpret_cast<const char*>(api_.gl_get_string_(GL_RENDERER));
    const bool  angleMetal =
        renderer && std::string_view{renderer}.find("ANGLE Metal") != std::string_view::npos;
    if (!angleMetal && extensions &&
        HasExtensionToken(extensions, "GL_EXT_multisampled_render_to_texture")) {
        attach_multisample_texture_ = reinterpret_cast<AttachMultisampleTexture>(
            api_.Resolve("glFramebufferTexture2DMultisampleEXT"));
        allocate_implicit_depth_ = reinterpret_cast<decltype(allocate_implicit_depth_)>(
            api_.Resolve("glRenderbufferStorageMultisampleEXT"));
    }
    half_float_renderable_ =
        extensions && (HasExtensionToken(extensions, "GL_EXT_color_buffer_half_float") ||
                       HasExtensionToken(extensions, "GL_EXT_color_buffer_float"));
    static_cast<void>(MeshProgram(false));
    static_cast<void>(LitProgram());
    canvas_program_             = Program(glesCanvasVertex, glesCanvasFragment);
    const auto fullscreenVertex = Shader(GL_VERTEX_SHADER, glesCompositeVertex);
    try {
        composite_program_     = Program(fullscreenVertex, glesCompositeFragment);
        output_program_        = Program(fullscreenVertex, glesOutputFragment.c_str());
        depth_preview_program_ = Program(fullscreenVertex, glesDepthPreview);
    } catch (...) {
        api_.gl_delete_shader_(fullscreenVertex);
        throw;
    }
    api_.gl_delete_shader_(fullscreenVertex);
    output_location_     = api_.gl_get_uniform_location_(output_program_, "parameters");
    depth_clip_location_ = api_.gl_get_uniform_location_(depth_preview_program_, "clipPlanes");
    filter_location_     = api_.gl_get_uniform_location_(composite_program_, "filters");
    api_.gl_gen_buffers_(1, &lighting_buffer_);
    api_.gl_gen_buffers_(1, &clipping_buffer_);
    api_.gl_gen_buffers_(1, &shadow_buffer_);
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, shadow_buffer_);
    const ShadowUniforms empty{};
    api_.gl_buffer_data_(GL_UNIFORM_BUFFER, sizeof(empty), &empty, GL_STREAM_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 2, shadow_buffer_);
    api_.gl_gen_buffers_(1, &palette_buffers_.front());
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, palette_buffers_.front());
    api_.gl_buffer_data_(
        GL_UNIFORM_BUFFER, Skin::capacity_ * sizeof(Matrix), nullptr, GL_STREAM_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 1, palette_buffers_.front());
    api_.gl_gen_buffers_(1, &morph_buffer_);
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, morph_buffer_);
    api_.gl_buffer_data_(
        GL_UNIFORM_BUFFER, morphRecordCapacity * sizeof(glm::uvec4), nullptr, GL_STREAM_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 3, morph_buffer_);
    const auto& dfg = SpecularIntegrationWords();
    api_.gl_gen_buffers_(1, &dfg_buffer_);
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, dfg_buffer_);
    api_.gl_buffer_data_(GL_UNIFORM_BUFFER, sizeof(dfg), dfg.data(), GL_STATIC_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 4, dfg_buffer_);
    const auto& areaTables = RectAreaTables();
    api_.gl_gen_buffers_(area_table_buffers_.size(), area_table_buffers_.data());
    for (GLuint index = 0; index < area_table_buffers_.size(); ++index) {
        const auto  buffer = area_table_buffers_[index];
        const auto& words  = areaTables[index];
        api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, buffer);
        api_.gl_buffer_data_(GL_UNIFORM_BUFFER, sizeof(words), words.data(), GL_STATIC_DRAW);
        api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, kAreaTableBinding + index, buffer);
    }
    api_.gl_use_program_(composite_program_);
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(composite_program_, "image"), 0);
    api_.gl_use_program_(output_program_);
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(output_program_, "image"), 0);
    api_.gl_use_program_(depth_preview_program_);
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(depth_preview_program_, "depthImage"), 0);
    api_.gl_gen_vertex_arrays_(1, &vao_);
    api_.gl_gen_vertex_arrays_(1, &canvas_vao_);
    api_.gl_gen_buffers_(1, &canvas_buffer_);
    api_.gl_bind_vertex_array_(canvas_vao_);
    api_.gl_enable_vertex_attrib_array_(0);
    api_.gl_enable_vertex_attrib_array_(1);
    api_.gl_vertex_attrib_divisor_(0, 1);
    api_.gl_vertex_attrib_divisor_(1, 1);
    // Opaque white RGBA pixel for material draws without a map.
    constexpr std::uint32_t white = 0xffffffff;
    white_                        = GetTexture({1, 1}, &white);
    api_.gl_active_texture_(GL_TEXTURE13);
    api_.gl_bind_texture_(GL_TEXTURE_2D, white_);
    api_.gl_gen_samplers_(1, &shadow_depth_sampler_);
    api_.gl_sampler_parameteri_(shadow_depth_sampler_, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api_.gl_sampler_parameteri_(shadow_depth_sampler_, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api_.gl_sampler_parameteri_(shadow_depth_sampler_, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api_.gl_sampler_parameteri_(shadow_depth_sampler_, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api_.gl_bind_sampler_(12, shadow_depth_sampler_);
    PrepareShadowAtlas({1, 1});
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, 0);
    api_.gl_active_texture_(GL_TEXTURE0);
    if (gpu_timing_) {
        auto timer = std::make_unique<GlesFrameTimer>();
        if (timer->Initialize(api_)) {
            timer_ = std::move(timer);
        }
    }
#if defined(NXR_RENDER_HAS_SKIA)
    // The linked SDK may omit GLES even when its Metal or Vulkan implementation is usable.
    // Probe the chosen EGL provider with its context current while the device is being built.
    skia_interface_ = AssembleGlesSkiaInterface(api_);
#endif
}

#if !defined(NXR_RENDER_GLES_EAGL)
/**
 * @brief Share one initialization lease among devices that receive the same EGL display.
 */
void GlesDevice::RetainDisplay() {
    // Serializes display lifetime changes across SDK instances.
    const std::scoped_lock lock{displayMutex};
    // Lease record and whether EGL initialization is required.
    auto& displays               = displayOwners[api_.egl_initialize_];
    const auto [entry, inserted] = displays.try_emplace(display_, 0);
    if (inserted && !api_.egl_initialize_(display_, nullptr, nullptr)) {
        displays.erase(entry);
        if (displays.empty()) {
            displayOwners.erase(api_.egl_initialize_);
        }
        throw EglError(api_, "Initializing EGL");
    }
    ++entry->second;
    initialized_ = true;
}

/**
 * @brief Terminate EGL only when the last SDK context releases this display.
 */
void GlesDevice::ReleaseDisplay() noexcept {
    // Serializes display lifetime changes across SDK instances.
    const std::scoped_lock lock{displayMutex};
    // Display lease owned by this initialized device.
    const auto provider = displayOwners.find(api_.egl_initialize_);
    auto&      displays = provider->second;
    const auto entry    = displays.find(display_);
    if (--entry->second == 0) {
        api_.egl_terminate_(display_);
        displays.erase(entry);
        if (displays.empty()) {
            displayOwners.erase(provider);
        }
    }
}

#endif

/**
 * @brief Release cached objects while the renderer's own context is current.
 */
GlesDevice::~GlesDevice() {
    Reset();
}

/**
 * @brief Release all context-owned resources, allowing another ANGLE candidate to be tried.
 */
void GlesDevice::Reset() noexcept {
    if (!initialized_ && !borrowed_) {
        return;
    }
#if defined(NXR_RENDER_GLES_EAGL)
    {
        const bool current = eagl_.MakeCurrent();
#else
    if (borrowed_ || context_ != EGL_NO_CONTEXT) {
        /*
         * The host is responsible for keeping its context current through destruction.
         */
        const bool current = borrowed_ ? api_.egl_get_current_context_() == context_
                                       : api_.egl_make_current_(display_, idle_, idle_, context_);
#endif
#if defined(NXR_RENDER_HAS_SKIA)
        if (!current && skia_) {
            /*
             * A lost host binding cannot service Ganesh destruction on a different window's GL.
             */
            skia_->abandonContext();
            skia_.reset();
        }
#endif
        if (current && loaded_) {
            api_.gl_delete_framebuffers_(1, &host_framebuffer_);
#if defined(NXR_RENDER_HAS_SKIA)
            skia_.reset();
#endif
            if (timer_) {
                timer_->Release();
            }
            if (readback_timer_) {
                readback_timer_->Release();
            }
            for (auto& entry : targets_) {
                Destroy(entry);
            }
            for (auto& entry : retained_targets_) {
                Destroy(entry.second);
            }
            Destroy(backdrop_);
            Destroy(auxiliary_source_);
            // The idle context still owns both one-texel FBOs.
            for (auto& target : uniform_backdrops_) {
                Destroy(target);
            }
            for (const auto* cache : {&buffers_, &line_endpoints_, &shadow_indices_}) {
                for (const auto& [owner, name] : *cache) {
                    api_.gl_delete_buffers_(1, &name);
                }
            }
            for (const auto& [owner, resource] : wireframes_) {
                api_.gl_delete_buffers_(1, &resource.first);
            }
            for (const auto& [owner, name] : textures_) {
                api_.gl_delete_textures_(1, &name);
            }
            for (const auto& entry : morph_textures_) {
                api_.gl_delete_textures_(1, &entry.second);
            }
            api_.gl_delete_buffers_(1, &morph_buffer_);
            shadow_morph_stream_.Reset(&api_);
            if (instance_fence_) {
                api_.gl_delete_sync_(instance_fence_);
            }
            api_.gl_delete_buffers_(1, &instance_scratch_.name_);
            for (const auto& block : instance_blocks_) {
                api_.gl_delete_buffers_(1, &block.name_);
            }
            api_.gl_delete_textures_(1, &instance_texture_scratch_.name_);
            for (const auto& block : instance_textures_) {
                api_.gl_delete_textures_(1, &block.name_);
            }
            api_.gl_delete_buffers_(1, &dfg_buffer_);
            api_.gl_delete_buffers_(area_table_buffers_.size(), area_table_buffers_.data());
            api_.gl_delete_vertex_arrays_(1, &vao_);
            api_.gl_delete_vertex_arrays_(1, &canvas_vao_);
            api_.gl_delete_buffers_(1, &canvas_buffer_);
            api_.gl_delete_buffers_(1, &lighting_buffer_);
            api_.gl_delete_buffers_(1, &clipping_buffer_);
            api_.gl_delete_buffers_(1, &shadow_buffer_);
            api_.gl_delete_framebuffers_(1, &shadow_framebuffer_);
            api_.gl_delete_textures_(1, &shadow_texture_);
            api_.gl_delete_samplers_(1, &shadow_depth_sampler_);
            for (const auto& shadow : shadow_programs_) {
                api_.DeleteProgram(shadow.name_);
            }
            api_.DeleteProgram(shadow_instances_program_);
            api_.gl_delete_buffers_(
                shadow_instance_buffers_.size(), shadow_instance_buffers_.data());
            api_.gl_delete_buffers_(palette_buffers_.size(), palette_buffers_.data());
            api_.gl_delete_textures_(1, &white_);
            ambient_.Reset();
            for (const auto& program : mesh_programs_) {
                api_.DeleteProgram(program.name_);
            }
            for (const auto& [owner, program] : custom_programs_) {
                api_.DeleteProgram(program.name_);
            }
            lit_programs_.Trim(0, [this](const auto& program) {
                if (program && program->name_) {
                    api_.DeleteProgram(program->name_);
                }
            });
            for (const auto vertex : lit_vertices_) {
                if (vertex) {
                    api_.gl_delete_shader_(vertex);
                }
            }
            api_.DeleteProgram(canvas_program_);
            api_.DeleteProgram(composite_program_);
            api_.DeleteProgram(output_program_);
            api_.DeleteProgram(depth_preview_program_);
            api_.DeleteProgram(fxaa_program_);
            api_.DeleteProgram(color_effects_program_);
            api_.DeleteProgram(bokeh_program_);
            api_.DeleteProgram(occlusion_program_);
            api_.DeleteProgram(pixelated_program_);
            api_.DeleteProgram(outline_program_);
            api_.DeleteProgram(transition_program_);
            api_.DeleteProgram(unreal_bloom_program_);
            api_.DeleteProgram(smaa_weights_program_);
            api_.DeleteProgram(lut_program_);
            api_.DeleteProgram(halftone_program_);
            api_.DeleteProgram(halftone_atlas_program_);
            Destroy(volume_projection_.target_);
            api_.DeleteProgram(volume_resolve_);
            volumes_.Collect(api_, true);
            for (const auto& program : volume_programs_) {
                api_.DeleteProgram(program.name_);
            }
            for (const auto& point : point_programs_) {
                api_.gl_delete_vertex_arrays_(1, &point.vao_);
                api_.DeleteProgram(point.name_);
            }
            for (const auto& program : wide_line_programs_) {
                api_.gl_delete_vertex_arrays_(1, &program.vao_);
                api_.DeleteProgram(program.name_);
            }
            api_.gl_delete_vertex_arrays_(1, &gaussian_vao_);
            api_.DeleteProgram(gaussian_program_);
            for (const auto& [owner, name] : lookups_) {
                api_.gl_delete_textures_(1, &name);
            }
        }

        /*
         * Borrowed native surfaces, contexts and displays stay with the application.
         */
#if defined(NXR_RENDER_GLES_EAGL)
        eagl_.Detach();
    }
#else
        if (!borrowed_) {
            if (api_.egl_get_current_context_() == context_) {
                api_.egl_make_current_(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            }
            if (idle_ != EGL_NO_SURFACE) {
                api_.egl_destroy_surface_(display_, idle_);
            }
        }
    }
    if (window_ != EGL_NO_SURFACE) {
        api_.egl_destroy_surface_(display_, window_);
    }
    if (!borrowed_) {
        if (context_ != EGL_NO_CONTEXT) {
            api_.egl_destroy_context_(display_, context_);
        }
        ReleaseDisplay();
    }
    display_       = EGL_NO_DISPLAY;
    config_        = {};
    context_       = EGL_NO_CONTEXT;
    idle_          = EGL_NO_SURFACE;
    window_        = EGL_NO_SURFACE;
    window_handle_ = nullptr;
#endif
    initialized_      = false;
    loaded_           = false;
    host_framebuffer_ = 0;
    timer_.reset();
    readback_timer_.reset();
    attachments_.clear();
    retained_targets_.clear();
    scene_sample_masks_         = {};
    attach_multisample_texture_ = nullptr;
    allocate_implicit_depth_    = nullptr;
    implicit_sample_failures_   = 0;
    targets_.clear();
    buffers_.clear();
    line_endpoints_.clear();
    wireframes_.clear();
    shadow_indices_.clear();
    textures_.clear();
    lookups_.clear();
    lut_program_            = 0;
    transition_program_     = 0;
    pixelated_program_      = 0;
    outline_program_        = 0;
    halftone_program_       = 0;
    halftone_atlas_program_ = 0;
    volume_projection_      = {};
    volume_resolve_         = 0;
    volumes_                = {};
    volume_programs_        = {};
    volume_extent_          = 0;
    point_programs_         = {};
    wide_line_programs_     = {};
    gaussian_program_ = gaussian_vao_ = 0;
    gaussian_controls_                = -1;
    morph_textures_.clear();
    shadow_morph_stream_.Reset(nullptr);
    backdrop_          = {};
    auxiliary_source_  = {};
    uniform_backdrops_ = {};
    uniform_colors_    = {};
    vao_ = canvas_vao_ = canvas_buffer_ = 0;
    lighting_buffer_ = clipping_buffer_ = morph_buffer_ = white_ = 0;
    palette_buffers_.fill(0);
    dfg_buffer_         = 0;
    area_table_buffers_ = {};
    instance_scratch_   = {};
    instance_blocks_.clear();
    instance_batch_           = 0;
    instance_textures_        = {};
    instance_texture_scratch_ = {};
    instance_texture_batch_   = 0;
    std::vector<std::byte>{}.swap(instance_texture_upload_);
    instance_fence_ = nullptr;
    instance_storage_idle_.reset();
    sampled_instance_batches_.clear();
#if defined(NXR_RENDER_HAS_SKIA)
    if (skia_) {
        skia_->abandonContext();
        skia_.reset();
    }
    skia_interface_.reset();
#endif
    shadow_texture_ = shadow_framebuffer_ = shadow_buffer_ = shadow_depth_sampler_ = 0;
    shadow_size_                                                                   = {};
    shadow_programs_                                                               = {};
    shadow_instances_program_                                                      = 0;
    shadow_instance_buffers_                                                       = {};
    shadow_depth_cache_.Invalidate();
    // If the context was lost, abandon the native names along with the context.
    lit_programs_.Trim(0, [](const auto&) {});
    rejected_lit_programs_.reset();
    lit_vertices_  = {};
    mesh_programs_ = {};
    custom_programs_.clear();
    half_float_renderable_ = false;
    canvas_program_ = composite_program_ = output_program_ = depth_preview_program_ = 0;
}

/**
 * @brief Keep a hosted context bound across views and all offscreen operations.
 */
void GlesDevice::RequireCurrent() {
#if defined(NXR_RENDER_GLES_EAGL)
    if (!eagl_.MakeCurrent()) {
        throw std::logic_error("The iOS GLES context must be current on the submission thread");
    }
#else
    MakeCurrent(window_ != EGL_NO_SURFACE ? window_ : idle_);
#endif
}

/**
 * @brief Verify the physical binding before touching an incomplete frame's attachments.
 */
bool GlesDevice::IsCurrent() const noexcept {
#if defined(NXR_RENDER_GLES_EAGL)
    return eagl_.IsCurrent();
#else
    return api_.egl_get_current_context_() == context_;
#endif
}

#if defined(NXR_RENDER_GLES_EAGL)
/**
 * @brief Retain the iOS drawable for the next presentation.
 */
void GlesDevice::Attach(const Surface& surface) {
    eagl_.Attach(surface);
}

/**
 * @brief Release layer storage while keeping the GLES device available for offscreen work.
 */
void GlesDevice::Detach() {
    eagl_.Detach();
    presentation_framebuffer_ = 0;
}
#else
/**
 * @brief Bind the real context only when the active context or draw surface differs.
 * @param surface Native presentation surface supplied by the host.
 */
void GlesDevice::MakeCurrent(EGLSurface surface) {
    const auto code = BindSurface(surface);
    if (code != EGL_SUCCESS) {
        throw EglError(code, "Binding the renderer's EGL context");
    }
}

/**
 * @brief Rebind a private context only when the current binding differs.
 * @param surface Drawable required by the upcoming operation.
 * @return EGL_SUCCESS when already current or successfully bound, otherwise the EGL error.
 */
EGLint GlesDevice::BindSurface(EGLSurface surface) {
    if (borrowed_) {
        /*
         * Never rebind or replace a surface on a host-owned context.
         */
        if (api_.egl_get_current_context_() != context_) {
            throw std::logic_error("The host GLES context must be current on the render thread");
        }
        return EGL_SUCCESS;
    }

    const bool ownsCurrent = api_.egl_get_current_context_() == context_;
    if (!ownsCurrent || api_.egl_get_current_surface_(EGL_DRAW) != surface) {
        /*
         * ANGLE's desktop GL path tracks its native draw surface alongside the bound FBO.
         * Release the binding before switching so the next offscreen pass uses its own extent.
         */
        if (loaded_ && ownsCurrent) {
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, 0);
        }
        if (!api_.egl_make_current_(display_, surface, surface, context_)) {
            return api_.egl_get_error_();
        }
        if (loaded_) {
            /*
             * Force the next pass to publish its viewport and scissor even if the next View
             * has the same dimensions as the one just drawn on a different native drawable.
             */
            api_.gl_viewport_(0, 0, 0, 0);
            api_.gl_scissor_(0, 0, 0, 0);
        }
    }
    return EGL_SUCCESS;
}

/**
 * @brief Bind a replacement surface before destroying the previous window surface.
 * @param surface Native presentation surface supplied by the host.
 */
void GlesDevice::Attach(const Surface& surface) {
    /*
     * Use the same ABI check for first attachment and surface replacement. An EGL
     * native window type may be an integer or a pointer depending on the SDK.
     */
    if (GetSurfaceSupport(surface.Kind(), Backend::GLES) == SystemSupport::UNSUPPORTED) {
        throw std::invalid_argument("Incompatible native EGL window");
    }
    auto* handle = surface.NativeHandle();
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
    if ((display_connection_ && surface.NativeDisplay() != display_connection_) ||
        (surface.Kind() == SurfaceKind::WAYLAND_SURFACE && !display_connection_)) {
        throw std::invalid_argument("Create the EGL renderer with its window's native display");
    }
    if (surface.Kind() == SurfaceKind::X11_WINDOW) {
        handle = reinterpret_cast<void*>(surface.X11Window());
    }
    std::unique_ptr<WaylandEglWindow> next;
#endif
    if (handle == window_handle_) {
        return;
    }
    void* drawable = handle;
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
    if (surface.Kind() == SurfaceKind::WAYLAND_SURFACE) {
        next     = std::make_unique<WaylandEglWindow>(handle);
        drawable = next->Handle();
    }
#endif
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
    std::shared_ptr<void> cglWindow;
    if (uses_cgl_window_) {
        cglWindow = CreateCglWindowLayer(handle);
        drawable  = cglWindow.get();
    }
#endif
    const auto    window     = reinterpret_cast<EGLNativeWindowType>(drawable);
    const EGLint* attributes = nullptr;
#if defined(_WIN32)
    /*
     * ANGLE creates a DirectComposition swapchain for the borderless HWND.
     */
    constexpr EGLint composition[]{0x33A5, EGL_TRUE, EGL_NONE};
    if (surface.RequiresCompositorAlpha()) {
        attributes = composition;
    }
#endif
    const auto attached = api_.egl_create_window_surface_(display_, config_, window, attributes);
    if (attached == EGL_NO_SURFACE) {
        throw EglError(api_, "Attaching the GLES window");
    }
    try {
        MakeCurrent(attached);
    } catch (...) {
        api_.egl_destroy_surface_(display_, attached);
        throw;
    }
    if (window_ != EGL_NO_SURFACE) {
        api_.egl_destroy_surface_(display_, window_);
    }
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
    if (cglWindow) {
        SetCglWindowColorSpace(cglWindow.get());
    }
    cgl_window_ = std::move(cglWindow);
#endif
    window_        = attached;
    window_handle_ = handle;
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
    wayland_window_ = std::move(next);
#endif
}

/**
 * @brief Park the device on its idle surface before releasing the host window.
 */
void GlesDevice::Detach() {
    if (window_ != EGL_NO_SURFACE) {
        MakeCurrent(idle_);
        api_.egl_destroy_surface_(display_, window_);
        window_        = EGL_NO_SURFACE;
        window_handle_ = nullptr;
#if defined(NXR_RENDER_HAS_CGL_WINDOW_LAYER)
        cgl_window_.reset();
#endif
#if defined(NXR_RENDER_DESKTOP_GLES_WSI)
        wayland_window_.reset();
#endif
    }
}

#endif

/**
 * @brief Compile one shader and collect the driver log on failure.
 * @param type Requested native format or resource type.
 * @param source Source resource read by the operation.
 * @return The OpenGL object name associated with the resource.
 */
GLuint GlesDevice::Shader(GLenum type, const char* source) {
    // New shader name whose status and log are queried below.
    const auto name = api_.gl_create_shader_(type);
    api_.gl_shader_source_(name, 1, &source, nullptr);
    api_.gl_compile_shader_(name);
    // Reported shader compile status.
    GLint compiled{};
    api_.gl_get_shaderiv_(name, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        // Zero-initialized bounded buffer for the driver's failure diagnostic.
        char log[2048]{};
        api_.gl_get_shader_info_log_(name, sizeof(log), nullptr, log);
        api_.gl_delete_shader_(name);
        throw std::runtime_error(std::string{"Compiling GLES shader failed: "} + log);
    }
    return name;
}

/**
 * @brief Link a vertex and fragment shader and release the temporary shader objects.
 * @param vertex Vertex shader or vertex data consumed by the operation.
 * @param fragment Fragment shader or fragment-stage input.
 * @return The OpenGL object name associated with the resource.
 */
GLuint GlesDevice::Program(const char* vertex, const char* fragment) {
    // Compiled vertex stage retained until link or fragment failure.
    const auto vertexShader = Shader(GL_VERTEX_SHADER, vertex);
    try {
        const auto result = Program(vertexShader, fragment);
        api_.gl_delete_shader_(vertexShader);
        return result;
    } catch (...) {
        api_.gl_delete_shader_(vertexShader);
        throw;
    }
}

/**
 * @brief Link another program against an already compiled vertex stage.
 * @param vertexShader Compiled vertex shader that remains owned by the caller.
 * @param fragment Fragment shader or fragment-stage input.
 * @return The OpenGL object name associated with the resource.
 */
GLuint GlesDevice::Program(GLuint vertexShader, const char* fragment) {
    const auto fragmentShader = Shader(GL_FRAGMENT_SHADER, fragment);
    // Program name receiving both compiled stages.
    const auto name = api_.gl_create_program_();
    api_.gl_attach_shader_(name, vertexShader);
    api_.gl_attach_shader_(name, fragmentShader);
    api_.gl_link_program_(name);
    api_.gl_delete_shader_(fragmentShader);
    // Reported pipeline link status.
    GLint linked{};
    api_.gl_get_programiv_(name, GL_LINK_STATUS, &linked);
    if (!linked) {
        // Zero-initialized bounded buffer for the driver's failure diagnostic.
        char log[2048]{};
        api_.gl_get_program_info_log_(name, sizeof(log), nullptr, log);
        api_.gl_delete_program_(name);
        throw std::runtime_error(std::string{"Linking GLES program failed: "} + log);
    }
    return name;
}

/**
 * @brief Compile once per stream layout, regardless of the fragment shader attached at link.
 * @param instanceMode Zero for individual draws, one for UBO batches, two for texture batches.
 * @return Context-owned shader available to forward and shadow programs.
 */
GLuint GlesDevice::CachedLitVertex(unsigned instanceMode) {
    auto& shader = lit_vertices_[instanceMode];
    if (!shader) {
        const auto source =
            GlesLitVertex(instanceMode ? mesh_instance_capacity_ : 0, instanceMode == 2);
        shader = Shader(GL_VERTEX_SHADER, source.c_str());
    }
    return shader;
}

/**
 * @brief Create a sampleable RGBA8 texture, optionally populated with CPU data.
 * @param size Texture dimensions in pixels.
 * @param bytes Optional tightly packed RGBA8 source.
 * @param colorSpace RGB encoding used to select the internal format.
 * @return Driver texture name.
 * @param hdr Whether this operation uses an HDR target.
 */
GLuint
GlesDevice::GetTexture(PixelSize size, const void* bytes, TextureColorSpace colorSpace, bool hdr) {
    // Driver-generated texture name.
    GLuint name{};
    api_.gl_gen_textures_(1, &name);
    api_.gl_bind_texture_(GL_TEXTURE_2D, name);
    api_.gl_pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
    // The sRGB format decodes the RGB texels before the sampler interpolates them.
    const GLint format =
        hdr ? GL_RGBA16F : (colorSpace == TextureColorSpace::SRGB ? GL_SRGB8_ALPHA8 : GL_RGBA8);
    api_.gl_tex_image2_d_(
        GL_TEXTURE_2D,
        0,
        format,
        size.width_,
        size.height_,
        0,
        GL_RGBA,
        hdr ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE,
        bytes);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
        api_.gl_delete_textures_(1, &name);
        throw std::runtime_error(
            "Allocating GLES texture failed (GL error " + std::to_string(error) + ")");
    }
    return name;
}

/**
 * @brief Create a clamp-filtered 3D texture without adding mip or color-transfer work.
 * @param lookup Immutable table that owns the packed voxel bytes.
 * @return Ready-to-bind volume name, reused by subsequent grading passes.
 */
GLuint GlesDevice::GetLookup(const std::shared_ptr<const ColorLut>& lookup) {
    const auto [entry, fresh] = lookups_.try_emplace(lookup, 0);
    if (!fresh) {
        return entry->second;
    }
    const auto size = static_cast<GLsizei>(lookup->Size());
    const bool hdr  = lookup->IsHalfFloat();
    GLuint     name{};
    api_.gl_gen_textures_(1, &name);
    api_.gl_bind_texture_(GL_TEXTURE_3D, name);
    api_.gl_pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
    api_.gl_tex_image3_d_(
        GL_TEXTURE_3D,
        0,
        hdr ? GL_RGBA16F : GL_RGBA8,
        size,
        size,
        size,
        0,
        GL_RGBA,
        hdr ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE,
        lookup->Texels().data());
    api_.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_3D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
        api_.gl_delete_textures_(1, &name);
        lookups_.erase(entry);
        throw std::runtime_error(
            "Allocating GLES color LUT failed (GL error " + std::to_string(error) + ")");
    }
    entry->second = name;
    return name;
}

/**
 * @brief Reuse an existing GPU texture or upload lazily on the first draw.
 * @param binding Texture view whose backing image is cached.
 * @param programPage True only for dedicated ForwardProgramImage storage.
 * @return The OpenGL object name associated with the resource.
 * @throws std::runtime_error When the driver rejects storage or sampling parameters.
 */
GLuint GlesDevice::GetTexture(const std::shared_ptr<const Texture>& binding, bool programPage) {
    const auto& source = Texture::ImageSource(binding);
    if (!source) {
        return white_;
    }
    /*
     * ForwardProgramImage allocates a private texture for each program page.
     * It never aliases a sampled material image, including an authored AO map.
     */
    const auto found = textures_.find(source);
    if (found != textures_.end()) {
        return found->second;
    }
    const auto& image = source->GetImage();
    auto        entry = textures_.emplace(source, 0).first;
    try {
        if (programPage) {
            /*
             * Four adjacent RGBA8 texels contain the original vec4 bytes.
             * One RGBA32F fetch reads them directly. Nearest sampling at
             * level zero needs no float filtering or render target extension.
             */
            api_.gl_gen_textures_(1, &entry->second);
            api_.gl_bind_texture_(GL_TEXTURE_2D, entry->second);
            api_.gl_pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
            api_.gl_tex_image2_d_(
                GL_TEXTURE_2D,
                0,
                GL_RGBA32F,
                image.size_.width_ / 4,
                image.size_.height_,
                0,
                GL_RGBA,
                GL_FLOAT,
                source->PixelBytes().data());
            api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
                throw std::runtime_error(
                    "Uploading GLES program page failed (GL error " + std::to_string(error) + ")");
            }
            return entry->second;
        }
        entry->second = GetTexture(
            image.size_, source->PixelBytes().data(), source->ColorSpace(), source->IsRgba16f());
        using Filter             = TextureSampling::Filter;
        using Mipmap             = TextureSampling::Mipmap;
        using Wrap               = TextureSampling::Wrap;
        const auto& sampler      = source->Sampling();
        const bool  nearest      = sampler.minification_ == Filter::NEAREST;
        GLint       minification = nearest ? GL_NEAREST : GL_LINEAR;
        if (sampler.mipmap_ == Mipmap::NEAREST) {
            minification = nearest ? GL_NEAREST_MIPMAP_NEAREST : GL_LINEAR_MIPMAP_NEAREST;
        } else if (sampler.mipmap_ == Mipmap::LINEAR) {
            minification = nearest ? GL_NEAREST_MIPMAP_LINEAR : GL_LINEAR_MIPMAP_LINEAR;
        }
        const auto wrap = [](Wrap value) {
            if (value == Wrap::REPEAT) {
                return GL_REPEAT;
            }
            return value == Wrap::MIRRORED_REPEAT ? GL_MIRRORED_REPEAT : GL_CLAMP_TO_EDGE;
        };
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, minification);
        api_.gl_tex_parameteri_(
            GL_TEXTURE_2D,
            GL_TEXTURE_MAG_FILTER,
            sampler.magnification_ == Filter::NEAREST ? GL_NEAREST : GL_LINEAR);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap(sampler.wrap_u_));
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap(sampler.wrap_v_));
        const auto mipImages = source->MipImages();
        if (!mipImages.empty()) {
            // Level zero was uploaded above. Bound incomplete authored chains to their last level.
            const GLint format =
                source->ColorSpace() == TextureColorSpace::SRGB ? GL_SRGB8_ALPHA8 : GL_RGBA8;
            for (std::size_t level = 1; level < mipImages.size(); ++level) {
                const auto& mip = mipImages[level];
                api_.gl_tex_image2_d_(
                    GL_TEXTURE_2D,
                    static_cast<GLint>(level),
                    format,
                    mip.size_.width_,
                    mip.size_.height_,
                    0,
                    GL_RGBA,
                    GL_UNSIGNED_BYTE,
                    mip.pixels_.data());
            }
            api_.gl_tex_parameteri_(
                GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(mipImages.size() - 1));
        } else if (sampler.mipmap_ != Mipmap::NONE) {
            api_.gl_generate_mipmap_(GL_TEXTURE_2D);
        }
        if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
            throw std::runtime_error(
                "Setting GLES material texture sampling failed (GL error " + std::to_string(error) +
                ")");
        }
    } catch (...) {
        api_.gl_delete_textures_(1, &entry->second);
        textures_.erase(entry);
        throw;
    }
    return entry->second;
}

/**
 * @brief Cache immutable vertex data followed by the optional index range in a single GL buffer.
 * @param source Source resource read by the operation.
 * @return The OpenGL object name associated with the resource.
 */
GLuint GlesDevice::Buffer(const std::shared_ptr<const Geometry>& source, bool endpointsOnly) {
    auto& buffers = endpointsOnly ? line_endpoints_ : buffers_;
    if (const auto existing = buffers.find(source); existing != buffers.end()) {
        return existing->second;
    }

    std::unique_ptr<std::byte[]> compact;
    std::span<const std::byte>   endpointBytes;
    if (endpointsOnly) {
        const auto lines = source->WideLineSegments();
        const auto size  = lines.size() * sizeof(WideLineEndpoints);
        compact          = std::make_unique_for_overwrite<std::byte[]>(size);
        WriteWideLineEndpoints(lines, {compact.get(), size});
        endpointBytes = {compact.get(), size};
    }
    // Allocate any conversion storage before publishing the cache entry.
    auto                         indices = std::as_bytes(source->Indices());
    std::unique_ptr<std::byte[]> packedIndices;
    if (!indices.empty() && UsesShortMeshIndices(*source)) {
        const auto bytes = MeshIndexBytes(*source);
        packedIndices    = std::make_unique_for_overwrite<std::byte[]>(bytes);
        WriteMeshIndices(*source, packedIndices.get());
        indices = {packedIndices.get(), bytes};
    }

    // Every auxiliary stream uses the same offsets at upload and attribute binding.
    const auto vertices    = endpointsOnly ? endpointBytes : VertexBytes(*source);
    const auto skin        = source->SkinVertices();
    const auto alternate   = source->PointUvs().empty() ? std::as_bytes(source->SecondaryUvs())
                                                        : std::as_bytes(source->PointUvs());
    const auto colors      = source->Colors();
    const auto skinOffset  = vertices.size_bytes() + indices.size_bytes();
    const auto uvOffset    = skinOffset + skin.size_bytes();
    const auto colorOffset = uvOffset + alternate.size_bytes();
    const bool appendStreams =
        !indices.empty() || !skin.empty() || !alternate.empty() || !colors.empty();
    static_assert(sizeof(Vertex) % sizeof(std::uint32_t) == 0);
    static_assert(sizeof(Color) == 4 * sizeof(float));
    const auto entry = buffers.try_emplace(source, 0).first;
    api_.gl_gen_buffers_(1, &entry->second);
    api_.gl_bind_buffer_(GL_ARRAY_BUFFER, entry->second);
    if (!appendStreams) {
        api_.gl_buffer_data_(
            GL_ARRAY_BUFFER, vertices.size_bytes(), vertices.data(), GL_STATIC_DRAW);
    } else {
        api_.gl_buffer_data_(
            GL_ARRAY_BUFFER, colorOffset + colors.size_bytes(), nullptr, GL_STATIC_DRAW);
    }
    // Stop after a failed allocation so subsequent writes cannot leave stale driver errors.
    auto error = api_.gl_get_error_();
    if (error == GL_NO_ERROR && appendStreams) {
        api_.gl_buffer_sub_data_(GL_ARRAY_BUFFER, 0, vertices.size_bytes(), vertices.data());
        if (!indices.empty()) {
            api_.gl_buffer_sub_data_(
                GL_ARRAY_BUFFER, vertices.size_bytes(), indices.size_bytes(), indices.data());
        }
        if (!skin.empty()) {
            api_.gl_buffer_sub_data_(GL_ARRAY_BUFFER, skinOffset, skin.size_bytes(), skin.data());
        }
        if (!alternate.empty()) {
            api_.gl_buffer_sub_data_(
                GL_ARRAY_BUFFER, uvOffset, alternate.size_bytes(), alternate.data());
        }
        if (!colors.empty()) {
            api_.gl_buffer_sub_data_(
                GL_ARRAY_BUFFER, colorOffset, colors.size_bytes(), colors.data());
        }
        error = api_.gl_get_error_();
    }
    if (error != GL_NO_ERROR) {
        api_.gl_delete_buffers_(1, &entry->second);
        buffers.erase(entry);
        throw std::runtime_error(
            "Allocating GLES geometry buffer failed (GL error " + std::to_string(error) + ")");
    }
    return entry->second;
}

/**
 * @brief Delete the attachments and erase their names from the cached target record.
 * @param target Render target receiving the pass output.
 */
void GlesDevice::Destroy(GlesRenderTarget& target) noexcept {
    DestroyMultisample(target);
    api_.gl_delete_framebuffers_(1, &target.framebuffer_);
    api_.gl_delete_textures_(1, &target.color_);
    api_.gl_delete_renderbuffers_(1, &target.depth_);
    api_.gl_delete_textures_(1, &target.depth_texture_);
    target = {};
}

/**
 * @brief Delete multisample attachments while preserving the single-sample View image.
 * @param target Framebuffer whose raster attachments are being replaced or released.
 */
void GlesDevice::DestroyMultisample(GlesRenderTarget& target) noexcept {
    api_.gl_delete_framebuffers_(1, &target.multisample_framebuffer_);
    api_.gl_delete_renderbuffers_(1, &target.multisample_color_);
    api_.gl_delete_renderbuffers_(1, &target.multisample_depth_);
    target.multisample_framebuffer_ = target.multisample_color_ = target.multisample_depth_ = 0;
    target.samples_                                                                         = 1;
}

/**
 * @brief Choose a sample count supported by both native attachment formats.
 * @param hdr Whether this Scene uses floating-point color.
 * @param requested Validated upper bound on samples per pixel.
 * @return Greatest supported count no larger than requested.
 */
unsigned GlesDevice::SceneSamples(bool hdr, unsigned requested) {
    if (requested == 1) {
        return 1;
    }
    auto& mask = scene_sample_masks_[hdr];
    if (!mask) {
        // GL_MAX_SAMPLES alone says nothing about a particular color or depth format.
        const auto formatMask = [&](GLenum format) {
            GLint count = 0;
            api_.gl_get_internalformativ_(GL_RENDERBUFFER, format, GL_NUM_SAMPLE_COUNTS, 1, &count);
            std::vector<GLint> counts(static_cast<std::size_t>(count));
            if (count > 0) {
                api_.gl_get_internalformativ_(
                    GL_RENDERBUFFER, format, GL_SAMPLES, count, counts.data());
            }
            unsigned supported = 1;
            for (const auto samples : counts) {
                if (samples == 2 || samples == 4 || samples == 8) {
                    supported |= static_cast<unsigned>(samples);
                }
            }
            return supported;
        };
        mask = formatMask(hdr ? GL_RGBA16F : GL_RGBA8) & formatMask(GL_DEPTH_COMPONENT24);
    }
    while (!(mask & requested)) {
        requested >>= 1;
    }
    return requested;
}

/**
 * @brief Bind matching multisample storage, creating the color/depth pair on first use.
 * @param target View image that will receive the resolved color.
 * @param samples Supported samples per pixel, greater than one.
 * @param allowImplicit Whether this raster can discard its samples at the end of the pass.
 */
void GlesDevice::BindMultisample(GlesRenderTarget& target, unsigned samples, bool allowImplicit) {
    const bool implicit = allowImplicit && !target.hdr_ && attach_multisample_texture_ &&
                          allocate_implicit_depth_ && !(implicit_sample_failures_ & samples);
    if (target.samples_ == samples && implicit == (target.multisample_color_ == 0)) {
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.multisample_framebuffer_);
        return;
    }
    DestroyMultisample(target);
    api_.gl_gen_framebuffers_(1, &target.multisample_framebuffer_);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.multisample_framebuffer_);
    const auto attach = [&](GLuint& renderbuffer, GLenum attachment, GLenum format, auto storage) {
        api_.gl_gen_renderbuffers_(1, &renderbuffer);
        api_.gl_bind_renderbuffer_(GL_RENDERBUFFER, renderbuffer);
        storage(
            GL_RENDERBUFFER,
            static_cast<GLsizei>(samples),
            format,
            target.size_.width_,
            target.size_.height_);
        api_.gl_framebuffer_renderbuffer_(
            GL_FRAMEBUFFER, attachment, GL_RENDERBUFFER, renderbuffer);
    };
    if (implicit) {
        // The sampleable color belongs to the ordinary FBO as well. Switching to it or
        // sampling the texture observes the resolve after the raster has finished.
        attach_multisample_texture_(
            GL_FRAMEBUFFER,
            GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_2D,
            target.color_,
            0,
            static_cast<GLsizei>(samples));
        attach(
            target.multisample_depth_,
            GL_DEPTH_ATTACHMENT,
            GL_DEPTH_COMPONENT24,
            allocate_implicit_depth_);
        if (api_.gl_get_error_() == GL_NO_ERROR &&
            api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
            target.samples_ = samples;
            return;
        }
        // Some drivers expose the extension but reject a specific sample count or depth format.
        implicit_sample_failures_ |= samples;
        BindMultisample(target, samples, false);
        return;
    }
    attach(
        target.multisample_color_,
        GL_COLOR_ATTACHMENT0,
        target.hdr_ ? GL_RGBA16F : GL_RGBA8,
        api_.gl_renderbuffer_storage_multisample_);
    attach(
        target.multisample_depth_,
        GL_DEPTH_ATTACHMENT,
        GL_DEPTH_COMPONENT24,
        api_.gl_renderbuffer_storage_multisample_);
    if (api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        DestroyMultisample(target);
        throw std::runtime_error("Incomplete GLES multisample scene framebuffer");
    }
    target.samples_ = samples;
}

/**
 * @brief Bind a matching framebuffer, adding a depth attachment only when needed.
 * @param index Index of the selected item or resource.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @return The target resource record that owns the offscreen attachments.
 */
GlesRenderTarget& GlesDevice::Target(unsigned index, const Frame& frame, bool depth) {
    auto& target = *attachments_[index];
    BindAttachments(target, frame.targets_[index], depth);
    return target;
}

/**
 * @brief Reuse compatible attachments for both ordinary views and stationary volumes.
 * @param target Framebuffer record owned by the renderer.
 * @param attachment Storage requirements for the current pass.
 * @param depth Whether a depth attachment is required.
 * @throws std::runtime_error When a requested attachment is incomplete.
 */
void GlesDevice::BindAttachments(
    GlesRenderTarget&  target,
    const FrameTarget& attachment,
    bool               depth) {
    const auto size = attachment.size_;
    const bool hdr  = attachment.hdr_;
    // Separate mip-capable captures from ordinary attachments, which can be read without
    // refreshing lower levels when the same transient slot serves another frame.
    const bool recreate = target.size_ != size || target.hdr_ != hdr ||
                          target.transmission_backdrop_ != attachment.transmission_backdrop_;
    if (recreate) {
        Destroy(target);
        target.color_                 = GetTexture(size, nullptr, TextureColorSpace::LINEAR, hdr);
        target.size_                  = size;
        target.hdr_                   = hdr;
        target.transmission_backdrop_ = attachment.transmission_backdrop_;
        if (target.transmission_backdrop_ && size != PixelSize{1, 1}) {
            api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        }
        api_.gl_gen_framebuffers_(1, &target.framebuffer_);
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
        api_.gl_framebuffer_texture2_d_(
            GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_, 0);
    } else {
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    }
    /*
     * Keep the published color and framebuffer when only the depth format
     * changes. Sampled depth consumers always use the ordinary convention.
     */
    if (depth && target.reversed_depth_ != attachment.reversed_depth_) {
        api_.gl_delete_renderbuffers_(1, &target.depth_);
        api_.gl_delete_textures_(1, &target.depth_texture_);
        target.depth_          = 0;
        target.depth_texture_  = 0;
        target.reversed_depth_ = attachment.reversed_depth_;
    }
    const bool sampleDepth = depth && attachment.sample_depth_ && target.depth_texture_ == 0;
    const bool attachDepth = depth && target.depth_ == 0 && target.depth_texture_ == 0;
    if (sampleDepth) {
        api_.gl_delete_renderbuffers_(1, &target.depth_);
        target.depth_ = 0;
        api_.gl_gen_textures_(1, &target.depth_texture_);
        api_.gl_bind_texture_(GL_TEXTURE_2D, target.depth_texture_);
        api_.gl_tex_image2_d_(
            GL_TEXTURE_2D,
            0,
            GL_DEPTH_COMPONENT24,
            size.width_,
            size.height_,
            0,
            GL_DEPTH_COMPONENT,
            GL_UNSIGNED_INT,
            nullptr);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        api_.gl_framebuffer_texture2_d_(
            GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, target.depth_texture_, 0);
    } else if (attachDepth) {
        api_.gl_gen_renderbuffers_(1, &target.depth_);
        api_.gl_bind_renderbuffer_(GL_RENDERBUFFER, target.depth_);
        const auto format = target.reversed_depth_ ? GL_DEPTH_COMPONENT32F : GL_DEPTH_COMPONENT24;
        api_.gl_renderbuffer_storage_(GL_RENDERBUFFER, format, size.width_, size.height_);
        api_.gl_framebuffer_renderbuffer_(
            GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, target.depth_);
    }
    if ((recreate || attachDepth || sampleDepth) &&
        api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        Destroy(target);
        throw std::runtime_error("Incomplete GLES framebuffer");
    }
}

/**
 * @brief Choose framebuffer zero for presentation or a cached offscreen framebuffer.
 * @param index Index of the selected item or resource.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param offscreen Whether to use an offscreen render target.
 * @param depth Depth attachment or depth data consumed by the operation.
 */
void GlesDevice::BindTarget(unsigned index, const Frame& frame, bool offscreen, bool depth) {
    if (index == 0 && !offscreen) {
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, presentation_framebuffer_);
        return;
    }
    static_cast<void>(Target(index, frame, depth));
}

/**
 * @brief Ensure the reusable color-only refraction framebuffer fits the View.
 * @param target Destination framebuffer and its texture.
 * @param size Pixel dimensions of the View backdrop.
 * @param hdr Whether the source uses half-float color.
 * @param mipmapped Whether the dedicated target will have a complete mip chain.
 */
void GlesDevice::PrepareBackdrop(
    GlesRenderTarget& target,
    PixelSize         size,
    bool              hdr,
    bool              mipmapped) {
    api_.gl_active_texture_(GL_TEXTURE10);
    if (!target.color_ || target.size_ != size || target.hdr_ != hdr) {
        Destroy(target);
        target.color_ = GetTexture(size, nullptr, TextureColorSpace::LINEAR, hdr);
        target.size_  = size;
        target.hdr_   = hdr;
        // A single texel is already a complete mip hierarchy.
        if (mipmapped && size != PixelSize{1, 1}) {
            api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
        }
        api_.gl_gen_framebuffers_(1, &target.framebuffer_);
        api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, target.framebuffer_);
        api_.gl_framebuffer_texture2_d_(
            GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, target.color_, 0);
        if (api_.gl_check_framebuffer_status_(GL_DRAW_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            Destroy(target);
            throw std::runtime_error("Incomplete GLES transmission framebuffer");
        }
    }
}

/**
 * @brief Bind a one-texel backdrop, clearing it only when its native color must change.
 * @param color Straight-linear clear color of the current View.
 * @param hdr Whether the destination uses half-float color.
 * @param framebuffer Main scene framebuffer rebound after the clear.
 */
void GlesDevice::BindUniformBackdrop(Color color, bool hdr, GLuint framebuffer) {
    auto&      target        = uniform_backdrops_[hdr];
    auto&      cached        = uniform_colors_[hdr];
    const auto premultiplied = PremultipliedClear(color);
    PrepareBackdrop(target, {1, 1}, hdr);
    if (cached != premultiplied) {
        // Native clear conversion preserves the color of a full-size backdrop, and commands
        // in this physical context order the previous reads before this replacement.
        api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, target.framebuffer_);
        api_.gl_disable_(GL_SCISSOR_TEST);
        api_.gl_clear_bufferfv_(GL_COLOR, 0, premultiplied.data());
        api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, framebuffer);
        api_.gl_enable_(GL_SCISSOR_TEST);
        cached = premultiplied;
    }
    api_.gl_bind_texture_(GL_TEXTURE_2D, target.color_);
}

/**
 * @brief Copy and mipmap the opaque view rectangle, preserving the depth attachment.
 * @param source Format and extent of the framebuffer being read.
 * @param clip Top-down rectangle of the view within the source.
 * @param framebuffer Native scene framebuffer containing the opaque samples.
 */
void GlesDevice::CaptureBackdrop(const FrameTarget& source, PixelRect clip, GLuint framebuffer) {
    const auto size   = clip.Size();
    const auto bottom = source.size_.height_ - clip.y_ - size.height_;
    PrepareBackdrop(backdrop_, size, source.hdr_);
    api_.gl_bind_framebuffer_(GL_READ_FRAMEBUFFER, framebuffer);
    api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, backdrop_.framebuffer_);
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_blit_framebuffer_(
        clip.x_,
        bottom,
        clip.x_ + size.width_,
        bottom + size.height_,
        0,
        0,
        size.width_,
        size.height_,
        GL_COLOR_BUFFER_BIT,
        GL_NEAREST);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, framebuffer);
    api_.gl_enable_(GL_SCISSOR_TEST);
    api_.gl_bind_texture_(GL_TEXTURE_2D, backdrop_.color_);
    api_.gl_generate_mipmap_(GL_TEXTURE_2D);
}

/**
 * @brief Configure mesh vertex streams in the shared scene vertex array.
 * @param name Name of the object looked up by the operation.
 * @param geometry Geometry and draw data referenced by the command.
 */
void GlesDevice::BindVertexStreams(GLuint name, const Geometry& geometry) {
    api_.gl_bind_buffer_(GL_ARRAY_BUFFER, name);
    api_.gl_enable_vertex_attrib_array_(0);
    api_.gl_enable_vertex_attrib_array_(1);
    api_.gl_enable_vertex_attrib_array_(2);
    api_.gl_enable_vertex_attrib_array_(3);
    api_.gl_vertex_attrib_pointer_(0, 3, GL_FLOAT, GL_FALSE, sizeof(Vertex), nullptr);
    api_.gl_vertex_attrib_pointer_(
        1,
        2,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        reinterpret_cast<const void*>(offsetof(Vertex, uv_)));
    api_.gl_vertex_attrib_pointer_(
        2,
        3,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        reinterpret_cast<const void*>(offsetof(Vertex, normal_)));
    api_.gl_vertex_attrib_pointer_(
        3,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(Vertex),
        reinterpret_cast<const void*>(offsetof(Vertex, tangent_)));
    if (geometry.SkinVertices().empty()) {
        api_.gl_disable_vertex_attrib_array_(4);
        api_.gl_disable_vertex_attrib_array_(5);
    } else {
        const auto offset = geometry.Vertices().size_bytes() + MeshIndexBytes(geometry);
        api_.gl_enable_vertex_attrib_array_(4);
        api_.gl_enable_vertex_attrib_array_(5);
        api_.gl_vertex_attrib_pointer_(
            4,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(SkinVertex),
            reinterpret_cast<const void*>(offset + offsetof(SkinVertex, joints_)));
        api_.gl_vertex_attrib_pointer_(
            5,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(SkinVertex),
            reinterpret_cast<const void*>(offset + offsetof(SkinVertex, weights_)));
    }

    // Alternate UVs follow the original geometry ranges in the same buffer.
    const auto uvOffset = geometry.Vertices().size_bytes() + MeshIndexBytes(geometry) +
                          geometry.SkinVertices().size_bytes();
    for (unsigned channel = 0; channel < 3; ++channel) {
        const unsigned attribute = 6 + channel;
        if (geometry.SecondaryUvs().empty()) {
            api_.gl_disable_vertex_attrib_array_(attribute);
        } else {
            api_.gl_enable_vertex_attrib_array_(attribute);
            api_.gl_vertex_attrib_pointer_(
                attribute,
                2,
                GL_FLOAT,
                GL_FALSE,
                sizeof(Geometry::SecondaryUv),
                reinterpret_cast<const void*>(uvOffset + channel * sizeof(Vec2)));
        }
    }
    // Use the current generic value for uncolored geometry without storing a white stream.
    constexpr unsigned kColorAttribute = 9;
    if (geometry.Colors().empty()) {
        api_.gl_disable_vertex_attrib_array_(kColorAttribute);
        api_.gl_vertex_attrib4f_(kColorAttribute, 1, 1, 1, 1);
    } else {
        const auto colorOffset = uvOffset + geometry.SecondaryUvs().size_bytes();
        api_.gl_enable_vertex_attrib_array_(kColorAttribute);
        api_.gl_vertex_attrib_pointer_(
            kColorAttribute,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(Color),
            reinterpret_cast<const void*>(colorOffset));
    }
}

/**
 * @brief Allocate a reusable element buffer only on the first wireframe draw.
 * @param source Borrowed triangle geometry with its immutable CPU index order.
 * @return Native buffer name and index count valid for this device.
 */
std::pair<GLuint, GLsizei> GlesDevice::WireframeBuffer(
    const std::shared_ptr<const Geometry>& source) {
    if (const auto cached = wireframes_.find(source); cached != wireframes_.end()) {
        return cached->second;
    }
    const auto indices = MakeWireframeIndices(*source);
    const auto entry =
        wireframes_.try_emplace(source, 0, static_cast<GLsizei>(indices.size())).first;
    auto& name = entry->second.first;
    api_.gl_gen_buffers_(1, &name);
    // A copy binding leaves the active VAO's vertex and element streams intact.
    api_.gl_bind_buffer_(GL_COPY_WRITE_BUFFER, name);
    api_.gl_buffer_data_(
        GL_COPY_WRITE_BUFFER,
        indices.size() * sizeof(std::uint32_t),
        indices.data(),
        GL_STATIC_DRAW);
    api_.gl_bind_buffer_(GL_COPY_WRITE_BUFFER, 0);
    if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
        api_.gl_delete_buffers_(1, &name);
        wireframes_.erase(entry);
        throw std::runtime_error("Uploading GLES wireframe indices failed");
    }
    return entry->second;
}

/**
 * @brief Upload an optional shadow element stream once on the real rendering context.
 * @param source Immutable mesh that owns the vertex and Morph buffers.
 * @return Cached native index name, or zero when the original stream should be used.
 */
GLuint GlesDevice::ShadowIndexBuffer(const std::shared_ptr<const Geometry>& source) {
    const auto [entry, inserted] = shadow_indices_.try_emplace(source, 0);
    if (!inserted) {
        return entry->second;
    }
    const auto indices = MakeShadowIndices(*source);
    if (indices.empty()) {
        return 0;
    }
    auto& name = entry->second;
    api_.gl_gen_buffers_(1, &name);
    // Keep the currently selected vertex array and element stream intact during upload.
    api_.gl_bind_buffer_(GL_COPY_WRITE_BUFFER, name);
    api_.gl_buffer_data_(
        GL_COPY_WRITE_BUFFER,
        indices.size() * sizeof(std::uint32_t),
        indices.data(),
        GL_STATIC_DRAW);
    api_.gl_bind_buffer_(GL_COPY_WRITE_BUFFER, 0);
    if (api_.gl_get_error_() != GL_NO_ERROR) {
        api_.gl_delete_buffers_(1, &name);
        name = 0;
    }
    return name;
}

/**
 * @brief Submit indexed or nonindexed geometry from the active streams.
 * @param name Name of the object looked up by the operation.
 * @param draw Packet selecting the source geometry and topology.
 * @param elementBuffer Index buffer associated with indexed draws.
 * @param instances Number of placements represented by this native draw.
 * @param shadowElements Optional elements preserving the original vertex IDs.
 */
void GlesDevice::DrawGeometry(
    GLuint                           name,
    const XOS::Nerion::Detail::Draw& draw,
    GLuint&                          elementBuffer,
    GLsizei                          instances,
    GLuint                           shadowElements) {
    // Submit the vertex span directly or use the indices stored after it.
    const auto&  geometry  = *draw.geometry_;
    const bool   wireframe = draw.Wireframe();
    const auto   range     = draw.NativeRange(wireframe);
    const auto   first     = static_cast<GLint>(range.first_);
    const auto   count     = static_cast<GLsizei>(range.count_);
    const bool   line      = wireframe || geometry.IsLine();
    const GLenum topology  = draw.NeedsLoopClosure()    ? GL_LINE_LOOP
                             : geometry.UsesLineStrip() ? GL_LINE_STRIP
                                                        : (line ? GL_LINES : GL_TRIANGLES);
    if (wireframe) {
        name = WireframeBuffer(draw.geometry_).first;
    } else if (shadowElements) {
        name = shadowElements;
    }
    if (line) {
        // A host or Skia may have used another line width on the shared EGL context.
        api_.gl_line_width_(1.0f);
    }
    if (geometry.Indices().empty() && !wireframe) {
        if (instances == 1) {
            api_.gl_draw_arrays_(topology, first, count);
        } else {
            api_.gl_draw_arrays_instanced_(topology, first, count, instances);
        }
    } else {
        // Alternate wire and shadow streams retain their independent 32-bit layouts.
        const bool   alternate = wireframe || shadowElements;
        const bool   narrow    = !alternate && UsesShortMeshIndices(geometry);
        const GLenum type      = narrow ? GL_UNSIGNED_SHORT : GL_UNSIGNED_INT;
        const auto   base      = alternate ? 0u : geometry.Vertices().size_bytes();
        const auto   stride    = narrow ? sizeof(std::uint16_t) : sizeof(std::uint32_t);
        const auto   offset    = reinterpret_cast<const void*>(base + range.first_ * stride);
        if (elementBuffer != name) {
            api_.gl_bind_buffer_(GL_ELEMENT_ARRAY_BUFFER, name);
            elementBuffer = name;
        }
        if (instances == 1) {
            api_.gl_draw_elements_(topology, count, type, offset);
        } else {
            api_.gl_draw_elements_instanced_(topology, count, type, offset, instances);
        }
    }
}

/**
 * @brief Check the previous submission's instance reads without waiting for the GPU.
 * @return True only when retained storage is no longer referenced by those commands.
 */
bool GlesDevice::CanPatchInstanceStorage() noexcept {
    // Every retained slot is used at most once in this submission, so one poll covers them all.
    if (!instance_storage_idle_) {
        const auto status =
            instance_fence_ ? api_.gl_client_wait_sync_(instance_fence_, 0, 0) : GL_TIMEOUT_EXPIRED;
        instance_storage_idle_ = status == GL_ALREADY_SIGNALED || status == GL_CONDITION_SATISFIED;
    }
    return *instance_storage_idle_;
}

/**
 * @brief Bind the instance stream according to its shader interface.
 * @param name Native texture or uniform buffer prepared for this batch.
 * @param texture Whether the vertex shader reads an integer texture.
 */
void GlesDevice::BindInstanceStorage(GLuint name, bool texture) {
    if (texture) {
        // Use the texture's nearest-only sampling parameters, not an earlier pass's sampler.
        api_.gl_active_texture_(GL_TEXTURE0 + kInstanceTextureUnit);
        api_.gl_bind_sampler_(kInstanceTextureUnit, 0);
        api_.gl_bind_texture_(GL_TEXTURE_2D, name);
    } else {
        api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, kInstanceBinding, name);
    }
}

/**
 * @brief Bind one complete integer texture to the vertex-stage unit.
 * @param block Context-owned allocation and sampler state.
 */
void GlesDevice::BindInstanceTexture(GlesMeshInstanceBlock& block) {
    const bool allocateName = !block.name_;
    if (allocateName) {
        api_.gl_gen_textures_(1, &block.name_);
    }
    BindInstanceStorage(block.name_, true);
    if (allocateName) {
        // Integer textures require nearest filtering and an explicitly complete base level.
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
}

/**
 * @brief Upload compact rows directly from the CPU copy, or patch their dirty bands.
 * @param block Texture and retained comparison data used by this batch.
 * @param draws Placements that share the clip, model and normal bases.
 * @param rows Number of rows covering the active prefix.
 * @param initialized Prefix whose CPU bytes still reflect the previous GLES texture.
 * @param morph Scratch space for the influence records used by this command.
 * @param influences Updated count of the stored influence records.
 * @return Placement bytes sent to the driver, excluding unused tail padding.
 */
std::size_t GlesDevice::UploadCompactInstanceTexture(
    GlesMeshInstanceBlock&                     block,
    std::span<const XOS::Nerion::Detail::Draw> draws,
    std::size_t                                rows,
    std::size_t                                initialized,
    std::span<glm::uvec4>                      morph,
    std::size_t&                               influences) {
    constexpr auto kRowBytes = kGlesCompactInstanceWidth * sizeof(glm::vec4);
    if (block.records_.size() < rows * kRowBytes) {
        block.records_.resize(rows * kRowBytes);
    }
    // A failed pack must not leave comparison bytes marked as still matching the texture.
    block.published_ = 0;
    const auto result =
        PackCompactRasterInstanceRows(draws, block.records_, morph, kGlesInstanceRow, initialized);
    influences = result.influences_;
    BindInstanceTexture(block);
    if (!result.written_bytes_) {
        return 0;
    }
    if (!initialized || rows > block.texture_rows_ || !CanPatchInstanceStorage()) {
        // Redefine busy or incompatible storage so earlier queued commands retain their image.
        api_.gl_tex_image2_d_(
            GL_TEXTURE_2D,
            0,
            GL_RGBA32UI,
            kGlesCompactInstanceWidth,
            static_cast<GLsizei>(rows),
            0,
            GL_RGBA_INTEGER,
            GL_UNSIGNED_INT,
            block.records_.data());
        block.texture_rows_ = rows;
        return draws.size() * sizeof(CompactRasterInstance);
    }

    // Use the compact CPU row stride directly. Restore the shared pixel store before other uploads.
    api_.gl_pixel_storei_(GL_UNPACK_ROW_LENGTH, kGlesCompactInstanceWidth);
    const auto send = [&](std::size_t first, std::size_t end, GLint column, GLsizei width) {
        const auto firstRow = first / kGlesInstanceRow;
        const auto endRow   = (end + kGlesInstanceRow - 1) / kGlesInstanceRow;
        api_.gl_tex_sub_image2_d_(
            GL_TEXTURE_2D,
            0,
            column,
            static_cast<GLint>(firstRow),
            width,
            static_cast<GLsizei>(endRow - firstRow),
            GL_RGBA_INTEGER,
            GL_UNSIGNED_INT,
            block.records_.data() + firstRow * kRowBytes + column * sizeof(glm::vec4));
        const auto count =
            std::min(draws.size(), endRow * kGlesInstanceRow) - firstRow * kGlesInstanceRow;
        return count * (width / kGlesInstanceRow) * sizeof(glm::vec4);
    };
    std::size_t transferred = 0;
    if (result.first_clip_changed_ == result.first_attribute_changed_ &&
        result.end_clip_changed_ == result.end_attribute_changed_) {
        transferred =
            send(result.first_changed_, result.end_changed_, 0, kGlesCompactInstanceWidth);
    } else {
        // A camera pan does not transfer the second band. A tint edit leaves the clip band intact.
        if (result.end_clip_changed_) {
            transferred +=
                send(result.first_clip_changed_, result.end_clip_changed_, 0, kGlesInstanceRow);
        }
        if (result.end_attribute_changed_) {
            transferred += send(
                result.first_attribute_changed_,
                result.end_attribute_changed_,
                kGlesInstanceRow,
                kGlesCompactInstanceWidth - kGlesInstanceRow);
        }
    }
    api_.gl_pixel_storei_(GL_UNPACK_ROW_LENGTH, 0);
    return transferred;
}

/**
 * @brief Write complete texture rows with each field band tightly packed.
 * @tparam Clip Whether to include model-to-clip matrices.
 * @tparam Attributes Whether to include model, normal, pose address and tint.
 * @param records Source records from complete rows, including unused padding slots.
 * @param pixels Reusable destination preallocated for all requested texels.
 */
template <bool Clip, bool Attributes>
static void PackInstanceTextureRows(
    std::span<const std::byte> records,
    std::span<std::byte>       pixels) noexcept {
    static_assert(Clip || Attributes);
    constexpr auto kClipBytes      = sizeof(Matrix);
    constexpr auto kAttributeBytes = sizeof(RasterInstance) - kClipBytes;
    constexpr auto kRowBytes =
        kGlesInstanceRow * ((Clip ? kClipBytes : 0) + (Attributes ? kAttributeBytes : 0));
    const auto count = records.size() / sizeof(RasterInstance);
    for (std::size_t first = 0; first < count; first += kGlesInstanceRow) {
        // Within each row the clip matrices precede the independent attribute band.
        auto* row          = pixels.data() + (first / kGlesInstanceRow) * kRowBytes;
        auto* attributeRow = row + (Clip ? kGlesInstanceRow * kClipBytes : 0);
        for (std::size_t slot = 0; slot < kGlesInstanceRow; ++slot) {
            const auto* source = records.data() + (first + slot) * sizeof(RasterInstance);
            if constexpr (Clip) {
                std::memcpy(row + slot * kClipBytes, source, kClipBytes);
            }
            if constexpr (Attributes) {
                std::memcpy(
                    attributeRow + slot * kAttributeBytes, source + kClipBytes, kAttributeBytes);
            }
        }
    }
}

/**
 * @brief Upload instance transforms without overwriting data still referenced by the GL queue.
 * @param draws Adjacent placements whose raster and material state match.
 * @param texture Whether to bind a texture-backed batch instead of a uniform block.
 * @param compact Whether the texture stores shared-basis placements.
 * @param reuseSample Whether the centered draw span can serve consecutive camera samples.
 * @param stats Bytes retained or sent through GLES for this command's instance data.
 */
void GlesDevice::BindMeshInstances(
    std::span<const XOS::Nerion::Detail::Draw> draws,
    bool                                       texture,
    bool                                       compact,
    bool                                       reuseSample,
    MeshInstanceStats&                         stats) {
    if (reuseSample) {
        const auto known = sampled_instance_batches_.find(draws.data());
        if (known != sampled_instance_batches_.end() && known->second.count_ == draws.size()) {
            // Storage kind follows the count for the lifetime of this GLES context.
            const auto& batch = known->second;
            BindInstanceStorage(batch.name_, texture);
            const auto stride =
                batch.compact_ ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
            stats.reused_bytes_ += draws.size() * stride;
            return;
        }
    }

    constexpr std::size_t kRetainedBytes = 8 * 1024 * 1024;
    const auto            blockSize      = mesh_instance_capacity_ * sizeof(RasterInstance);
    // Keep one bounded store per batch. Beyond the cap the ordinary orphaning path still works.
    const bool retained = texture ? instance_texture_batch_ < instance_textures_.size()
                                  : instance_batch_ < kRetainedBytes / blockSize;
    if (!texture && retained && instance_blocks_.size() == instance_batch_) {
        instance_blocks_.emplace_back();
    }
    auto&      block       = texture ? (retained ? instance_textures_[instance_texture_batch_++]
                                                 : instance_texture_scratch_)
                                     : (retained ? instance_blocks_[instance_batch_++] : instance_scratch_);
    const auto rows        = (draws.size() + kGlesInstanceRow - 1) / kGlesInstanceRow;
    const auto initialized = retained && block.compact_ == compact ? block.published_ : 0;
    const auto stride      = compact ? sizeof(CompactRasterInstance) : sizeof(RasterInstance);
    const auto liveBytes   = draws.size() * stride;
    const auto finish      = [&](std::size_t transferred, bool rigid) {
        block.published_ = transferred ? draws.size() : initialized;
        block.compact_   = compact;
        stats.uploaded_bytes_ += transferred;
        stats.reused_bytes_ += liveBytes - transferred;
        if (reuseSample && retained && rigid) {
            // Only retained names survive a later batch that borrows the scratch texture.
            sampled_instance_batches_.insert_or_assign(
                draws.data(), GlesSampledInstanceBatch{draws.size(), block.name_, compact});
        }
    };
    std::array<glm::uvec4, morphRecordCapacity> morph;
    const auto                                  bindMorphs = [&](std::size_t count) {
        if (count) {
            api_.gl_active_texture_(GL_TEXTURE13);
            api_.gl_bind_texture_(GL_TEXTURE_2D, MorphTexture(draws.front().geometry_));
            api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, morph_buffer_);
            api_.gl_buffer_sub_data_(
                GL_UNIFORM_BUFFER, 0, count * sizeof(glm::uvec4), morph.data());
            // A later individual draw cannot borrow its prior immediate pose after a batch.
            uploaded_morph_ = nullptr;
        }
    };
    if (compact) {
        std::size_t influences = 0;
        const auto  transferred =
            UploadCompactInstanceTexture(block, draws, rows, initialized, morph, influences);
        bindMorphs(influences);
        finish(transferred, !influences);
        return;
    }
    const auto records      = texture ? rows * kGlesInstanceRow : mesh_instance_capacity_;
    const auto storageBytes = records * sizeof(RasterInstance);
    // The last texture row is padded with unused records. Growing storage keeps the valid prefix.
    if (block.records_.size() < storageBytes) {
        block.records_.resize(storageBytes);
    }
    if (texture && instance_texture_upload_.size() < storageBytes) {
        // Allocate before changing the retained CPU mirror so both copies survive a failed growth.
        instance_texture_upload_.resize(storageBytes);
    }
    block.published_  = 0;
    const auto bytes  = std::span{block.records_}.first(storageBytes);
    const auto result = PackRasterInstanceBatch(draws, bytes, morph, initialized);
    bindMorphs(result.influences_);
    std::size_t transferred = result.written_bytes_ ? liveBytes : 0;
    // A larger texture needs new storage even if its previous rows are idle.
    const bool patch = transferred && initialized && (!texture || rows <= block.texture_rows_) &&
                       CanPatchInstanceStorage();
    if (texture) {
        BindInstanceTexture(block);
        const auto upload = [&]<bool Clip, bool Attributes>(std::size_t first, std::size_t end) {
            // The texture addresses both bands by instance ID. Complete the bordering rows
            // without changing the address of unchanged instances between the dirty ranges.
            constexpr auto kWidth = (Clip ? kGlesInstanceClipWidth : 0u) +
                                    (Attributes ? kGlesInstanceWidth - kGlesInstanceClipWidth : 0u);
            const auto firstRow    = first / kGlesInstanceRow;
            const auto endRow      = (end + kGlesInstanceRow - 1) / kGlesInstanceRow;
            const auto firstRecord = firstRow * kGlesInstanceRow;
            const auto endRecord   = endRow * kGlesInstanceRow;
            PackInstanceTextureRows<Clip, Attributes>(
                bytes.subspan(
                    firstRecord * sizeof(RasterInstance),
                    (endRecord - firstRecord) * sizeof(RasterInstance)),
                instance_texture_upload_);
            api_.gl_tex_sub_image2_d_(
                GL_TEXTURE_2D,
                0,
                Clip ? 0 : kGlesInstanceClipWidth,
                static_cast<GLint>(firstRow),
                kWidth,
                static_cast<GLsizei>(endRow - firstRow),
                GL_RGBA_INTEGER,
                GL_UNSIGNED_INT,
                instance_texture_upload_.data());
            // Usage counters account for active fields, excluding unused tail padding.
            return (std::min(draws.size(), endRecord) - firstRecord) * (kWidth / kGlesInstanceRow) *
                   sizeof(glm::uvec4);
        };
        if (patch) {
            if (result.first_clip_changed_ == result.first_attribute_changed_ &&
                result.end_clip_changed_ == result.end_attribute_changed_) {
                transferred = upload.template operator()<true, true>(
                    result.first_changed_, result.end_changed_);
            } else {
                transferred = 0;
                if (result.end_clip_changed_) {
                    transferred += upload.template operator()<true, false>(
                        result.first_clip_changed_, result.end_clip_changed_);
                }
                if (result.end_attribute_changed_) {
                    transferred += upload.template operator()<false, true>(
                        result.first_attribute_changed_, result.end_attribute_changed_);
                }
            }
        } else if (transferred) {
            // Redefinition lets earlier queued draws finish with their existing texture storage.
            PackInstanceTextureRows<true, true>(bytes, instance_texture_upload_);
            api_.gl_tex_image2_d_(
                GL_TEXTURE_2D,
                0,
                GL_RGBA32UI,
                kGlesInstanceWidth,
                static_cast<GLsizei>(rows),
                0,
                GL_RGBA_INTEGER,
                GL_UNSIGNED_INT,
                instance_texture_upload_.data());
            block.texture_rows_ = rows;
        }
    } else {
        if (!block.name_) {
            api_.gl_gen_buffers_(1, &block.name_);
        }
        if (patch) {
            // Update only the changed records when the preceding consumer is finished.
            const auto offset = result.first_changed_ * sizeof(RasterInstance);
            transferred = (result.end_changed_ - result.first_changed_) * sizeof(RasterInstance);
            api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, block.name_);
            api_.gl_buffer_sub_data_(GL_UNIFORM_BUFFER, offset, transferred, bytes.data() + offset);
        } else if (transferred) {
            // Orphan busy storage while preserving full uniform block addressing.
            api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, block.name_);
            api_.gl_buffer_data_(GL_UNIFORM_BUFFER, blockSize, nullptr, GL_STREAM_DRAW);
            api_.gl_buffer_sub_data_(GL_UNIFORM_BUFFER, 0, liveBytes, bytes.data());
        }
        BindInstanceStorage(block.name_, false);
    }
    finish(transferred, !result.influences_);
}

/**
 * @brief Bind an immutable endpoint buffer and emit the shared eight-corner strip per segment.
 * @param draw Recorded wide line and its depth-write state.
 * @param controls Camera, stroke and dash values for the active pass.
 * @param ambientGuides Whether to clear the guides for surviving unlit fragments.
 * @return Program left active in the EGL context.
 */
GLuint GlesDevice::DrawWideLines(
    const XOS::Nerion::Detail::Draw& draw,
    const WideLineUniforms&          controls,
    bool                             ambientGuides) {
    constexpr std::array widths{3, 3, 4, 4, 2, 4, 4};
    constexpr std::array offsets{
        offsetof(LineSegment, start_),
        offsetof(LineSegment, end_),
        offsetof(LineSegment, start_color_),
        offsetof(LineSegment, end_color_),
        offsetof(LineSegment, start_distance_),
        offsetof(LineSegment, previous_),
        offsetof(LineSegment, next_)};
    const bool quad       = !ambientGuides && WideLineUsesIndependentQuad(draw);
    const auto attributes = quad ? 2u : unsigned(widths.size());
    const auto stride     = quad ? sizeof(WideLineEndpoints) : sizeof(LineSegment);
    auto&      program    = wide_line_programs_[quad ? 2u : unsigned(ambientGuides)];
    if (!program.name_) {
        const auto vertex =
            GlesWideLineSource(quad ? kGlesWideLineQuadVertex : kGlesWideLineVertex, quad);
        auto fragment = GlesSceneFragment(GlesWideLineSource(kGlesWideLineFragment, quad));
        if (ambientGuides) {
            // Keep the analytic stroke coverage while removing any occluded surface's guides.
            fragment = GlesUnlitGuides(std::move(fragment));
        }
        program.name_ = Program(vertex.c_str(), fragment.c_str());
        api_.gl_uniform_block_binding_(
            program.name_, api_.gl_get_uniform_block_index_(program.name_, "SceneRasterBlock"), 0);
        ConfigureClipping(program.name_);
        program.transform_  = api_.gl_get_uniform_location_(program.name_, "lineTransform");
        program.tint_       = api_.gl_get_uniform_location_(program.name_, "lineTint");
        program.raster_     = api_.gl_get_uniform_location_(program.name_, "lineRaster");
        program.dash_       = api_.gl_get_uniform_location_(program.name_, "lineDash");
        program.projection_ = api_.gl_get_uniform_location_(program.name_, "lineProjection");
        api_.gl_gen_vertex_arrays_(1, &program.vao_);
        api_.gl_bind_vertex_array_(program.vao_);
        for (GLuint attribute = 0; attribute < attributes; ++attribute) {
            api_.gl_enable_vertex_attrib_array_(attribute);
            api_.gl_vertex_attrib_divisor_(attribute, 1);
        }
    }
    api_.gl_use_program_(program.name_);
    api_.gl_bind_vertex_array_(program.vao_);
    api_.gl_bind_buffer_(GL_ARRAY_BUFFER, Buffer(draw.geometry_, quad));
    api_.gl_uniform_matrix4fv_(
        program.transform_, 1, GL_FALSE, glm::value_ptr(controls.transform_));
    api_.gl_uniform4fv_(program.tint_, 1, &controls.tint_.r_);
    api_.gl_uniform4fv_(program.raster_, 1, glm::value_ptr(controls.raster_));
    if (!quad) {
        api_.gl_uniform4fv_(program.dash_, 1, glm::value_ptr(controls.dash_));
        api_.gl_uniform4fv_(program.projection_, 1, glm::value_ptr(controls.projection_));
    }
    const auto vertices = static_cast<GLsizei>(WideLineVertexCount(controls));
    draw.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
        // ES 3.0 offsets the instanced attribute pointers to start a draw at a later page.
        const auto base = std::size_t(first) * stride;
        for (GLuint attribute = 0; attribute < attributes; ++attribute) {
            api_.gl_vertex_attrib_pointer_(
                attribute,
                widths[attribute],
                GL_FLOAT,
                GL_FALSE,
                stride,
                reinterpret_cast<const void*>(base + offsets[attribute]));
        }
        api_.gl_draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, vertices, static_cast<GLsizei>(count));
    });
    api_.gl_bind_vertex_array_(vao_);
    return program.name_;
}

/**
 * @brief Submit one instance per visible Gaussian using the already-ordered camera buffer.
 * @param draw Material opacity and packed projection data.
 * @param shift Current temporal or supersampling shift, in normalized device coordinates.
 */
void GlesDevice::DrawGaussians(const XOS::Nerion::Detail::Draw& draw, glm::vec2 shift) {
    if (!gaussian_program_) {
        const auto fragment = GlesSceneFragment(kGlesGaussianFragment);
        gaussian_program_   = Program(kGlesGaussianVertex, fragment.c_str());
        api_.gl_uniform_block_binding_(
            gaussian_program_,
            api_.gl_get_uniform_block_index_(gaussian_program_, "SceneRasterBlock"),
            0);
        gaussian_controls_ = api_.gl_get_uniform_location_(gaussian_program_, "controls");
        api_.gl_gen_vertex_arrays_(1, &gaussian_vao_);
        api_.gl_bind_vertex_array_(gaussian_vao_);
        for (GLuint attribute = 0; attribute < 3; ++attribute) {
            api_.gl_enable_vertex_attrib_array_(attribute);
            api_.gl_vertex_attrib_divisor_(attribute, 1);
        }
    }
    api_.gl_use_program_(gaussian_program_);
    api_.gl_bind_vertex_array_(gaussian_vao_);
    api_.gl_bind_buffer_(GL_ARRAY_BUFFER, Buffer(draw.geometry_));
    constexpr std::array offsets{
        offsetof(ProjectedGaussian, center_),
        offsetof(ProjectedGaussian, axes_),
        offsetof(ProjectedGaussian, color_)};
    for (GLuint attribute = 0; attribute < offsets.size(); ++attribute) {
        api_.gl_vertex_attrib_pointer_(
            attribute,
            4,
            GL_FLOAT,
            GL_FALSE,
            sizeof(ProjectedGaussian),
            reinterpret_cast<const void*>(offsets[attribute]));
    }
    api_.gl_uniform4f_(gaussian_controls_, shift.x, shift.y, draw.Material().Opacity(), 0);
    api_.gl_draw_arrays_instanced_(
        GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(draw.geometry_->GaussianInstances().size()));
    api_.gl_bind_vertex_array_(vao_);
}

/**
 * @brief Upload an active palette and select rigid or skinned vertex processing.
 * @param location Shader uniform or binding location to update.
 * @param item Recorded item processed by this operation.
 */
void GlesDevice::BindSkin(GLint location, const XOS::Nerion::Detail::Draw& item) {
    const auto palette = item.Palette();
    api_.gl_uniform1i_(location, !palette.empty());
    if (palette.empty() || uploaded_palette_ == palette.data()) {
        return;
    }
    /*
     * A shadow atlas can revisit a pose after drawing several other characters.
     * A fixed prefix avoids allocating a dictionary on every animated frame.
     */
    const auto count = std::min(palette_writes_, palette_sources_.size());
    for (std::size_t slot = 0; slot < count; ++slot) {
        if (palette_sources_[slot] == palette.data()) {
            api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 1, palette_buffers_[slot]);
            uploaded_palette_ = palette.data();
            return;
        }
    }
    const auto slot   = palette_writes_++ % palette_buffers_.size();
    auto&      buffer = palette_buffers_[slot];
    if (!buffer) {
        api_.gl_gen_buffers_(1, &buffer);
        api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, buffer);
        api_.gl_buffer_data_(
            GL_UNIFORM_BUFFER, Skin::capacity_ * sizeof(Matrix), nullptr, GL_STREAM_DRAW);
    }
    /*
     * BindBufferBase also establishes the generic UBO binding for BufferSubData.
     * Retain a full shader block even when this skeleton uses only its prefix.
     */
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 1, buffer);
    api_.gl_buffer_sub_data_(GL_UNIFORM_BUFFER, 0, palette.size_bytes(), palette.data());
    palette_sources_[slot] = palette.data();
    uploaded_palette_      = palette.data();
}

/**
 * @brief Set shared morph bindings and the joint slot when the shader uses it.
 * @param program Shader program bound or updated by the operation.
 * @param binding Indexed buffer slot for this program's Morph block.
 * @return Uniform location for the morph target count, or a negative location if absent.
 */
GLint GlesDevice::ConfigureMorphProgram(GLuint program, GLuint binding) {
    api_.gl_use_program_(program);
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(program, "morphDeltas"), 13);
    // Point shaders share morph resources without taking a joint palette binding.
    if (const auto joints = api_.gl_get_uniform_block_index_(program, "JointPalette");
        joints != GL_INVALID_INDEX) {
        api_.gl_uniform_block_binding_(program, joints, 1);
    }
    api_.gl_uniform_block_binding_(
        program, api_.gl_get_uniform_block_index_(program, "MorphWeights"), binding);
    return api_.gl_get_uniform_location_(program, "morphCount");
}

/**
 * @brief Obtain the immutable vertex displacement texture for a geometry.
 * @param geometry Geometry and draw data referenced by the command.
 * @return The OpenGL object name associated with the resource.
 */
GLuint GlesDevice::MorphTexture(const std::shared_ptr<const Geometry>& geometry) {
    if (const auto found = morph_textures_.find(geometry); found != morph_textures_.end()) {
        return found->second;
    }
    const auto count = MorphTexelCount(*geometry);
    // GLES 3.0 guarantees at least 2048 texels per dimension.
    const auto width  = std::min<std::size_t>(2048, count);
    const auto height = (count + width - 1) / width;
    GLint      maximum{};
    api_.gl_get_integerv_(GL_MAX_TEXTURE_SIZE, &maximum);
    if (height > static_cast<std::size_t>(maximum)) {
        throw std::length_error("Morph displacement data exceeds the GLES texture size");
    }
    std::vector<glm::vec4> pixels(width * height);
    PackMorphDeltas(*geometry, pixels);
    auto [entry, inserted] = morph_textures_.try_emplace(geometry, 0);
    auto& texture          = entry->second;
    api_.gl_gen_textures_(1, &texture);
    api_.gl_bind_texture_(GL_TEXTURE_2D, texture);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    api_.gl_tex_image2_d_(
        GL_TEXTURE_2D,
        0,
        GL_RGBA32F,
        static_cast<GLsizei>(width),
        static_cast<GLsizei>(height),
        0,
        GL_RGBA,
        GL_FLOAT,
        pixels.data());
    if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
        api_.gl_delete_textures_(1, &texture);
        morph_textures_.erase(entry);
        throw std::runtime_error(
            "Could not upload GLES morph deltas (GL error " + std::to_string(error) + ")");
    }
    return texture;
}

/**
 * @brief Bind a cached geometry delta atlas and upload only this instance's active weights.
 * @param countLocation Shader location receiving the element count.
 * @param item Recorded item processed by this operation.
 */
void GlesDevice::BindMorph(GLint countLocation, const XOS::Nerion::Detail::Draw& item) {
    const auto morph = item.Morph();
    api_.gl_uniform1i_(countLocation, static_cast<GLint>(morph.size()));
    if (morph.empty()) {
        return;
    }
    api_.gl_active_texture_(GL_TEXTURE13);
    api_.gl_bind_texture_(GL_TEXTURE_2D, MorphTexture(item.geometry_));
    // Other programs can rebind the texture unit, but only this function writes the UBO.
    if (uploaded_morph_ != item.pose_.get()) {
        api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, morph_buffer_);
        api_.gl_buffer_sub_data_(GL_UNIFORM_BUFFER, 0, morph.size_bytes(), morph.data());
        uploaded_morph_ = item.pose_.get();
    }
}

/**
 * @brief Set up comparison depth storage bound to the shadow sampling unit.
 * @param size Requested dimensions or storage size for the resource.
 */
void GlesDevice::PrepareShadowAtlas(PixelSize size) {
    api_.gl_active_texture_(GL_TEXTURE11);
    if (shadow_size_ == size) {
        api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, shadow_framebuffer_);
        return;
    }
    GLint maximum = 0;
    api_.gl_get_integerv_(GL_MAX_TEXTURE_SIZE, &maximum);
    if (size.width_ > maximum || size.height_ > maximum) {
        throw std::runtime_error("Shadow atlas exceeds the GLES maximum texture size");
    }
    if (!shadow_texture_) {
        api_.gl_gen_textures_(1, &shadow_texture_);
        api_.gl_gen_framebuffers_(1, &shadow_framebuffer_);
        api_.gl_active_texture_(GL_TEXTURE12);
        api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
        api_.gl_active_texture_(GL_TEXTURE11);
    }
    api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
    api_.gl_tex_image2_d_(
        GL_TEXTURE_2D,
        0,
        GL_DEPTH_COMPONENT24,
        size.width_,
        size.height_,
        0,
        GL_DEPTH_COMPONENT,
        GL_UNSIGNED_INT,
        nullptr);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
    api_.gl_tex_parameteri_(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, shadow_framebuffer_);
    api_.gl_framebuffer_texture2_d_(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, shadow_texture_, 0);
    constexpr GLenum none = GL_NONE;
    api_.gl_draw_buffers_(1, &none);
    api_.gl_read_buffer_(GL_NONE);
    if (api_.gl_check_framebuffer_status_(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
        throw std::runtime_error("Incomplete GLES shadow framebuffer");
    }
    shadow_size_ = size;
}

/**
 * @brief Link the unlit shader for the pass and set its texture and vertex interface.
 * @param ambientGuides Whether to write empty guide data for each surviving fragment.
 * @param depthMirror Whether a transparent mirror reconstructs height from its captured depth.
 * @param instanced Whether the vertex shader reads per-placement transforms and RGB.
 * @param instanceTexture Whether those records are stored in an integer texture.
 * @param reversedDepth Preserve zero-to-one depth through fragment interpolation.
 * @return Device-owned cache entry, valid until the GLES context is closed.
 */
const GlesMeshProgram& GlesDevice::MeshProgram(
    bool ambientGuides,
    bool depthMirror,
    bool instanced,
    bool instanceTexture,
    bool reversedDepth) {
    const auto variant  = instanced ? 3u + 2u * unsigned(instanceTexture) + unsigned(ambientGuides)
                          : depthMirror ? 2u
                                        : unsigned(ambientGuides);
    const auto reversed = instanced ? 8u + unsigned(instanceTexture) : 7u;
    auto&      program  = mesh_programs_[reversedDepth ? reversed : variant];
    if (program.name_) {
        return program;
    }
    auto fragment =
        ambientGuides ? GlesUnlitGuides(glesMeshFragment) : std::string{glesMeshFragment};
    if (depthMirror) {
        // Link the depth sampler only for mirrors so ordinary meshes keep their existing layout.
        fragment.insert(fragment.find('\n') + 1, "#define NXR_RENDER_DEPTH_MIRROR\n");
    }
    auto vertex = GlesMeshVertex(instanced ? mesh_instance_capacity_ : 0u, instanceTexture);
    if (reversedDepth) {
        vertex.insert(vertex.find('\n') + 1, "#define NXR_RENDER_REVERSED_DEPTH\n");
        fragment.insert(fragment.find('\n') + 1, "#define NXR_RENDER_REVERSED_DEPTH\n");
    }
    fragment      = GlesSceneFragment(std::move(fragment));
    program.name_ = Program(vertex.c_str(), fragment.c_str());
    api_.gl_uniform_block_binding_(
        program.name_, api_.gl_get_uniform_block_index_(program.name_, "SceneRasterBlock"), 0);
    ConfigureClipping(program.name_);
    if (instanced && !instanceTexture) {
        api_.gl_uniform_block_binding_(
            program.name_,
            api_.gl_get_uniform_block_index_(program.name_, "MeshInstances"),
            kInstanceBinding);
    }
    program.transform_ = api_.gl_get_uniform_location_(program.name_, "transform");
    if (instanced) {
        program.instance_clip_shift_ =
            api_.gl_get_uniform_location_(program.name_, "instanceClipShift");
    }
    program.tint_            = api_.gl_get_uniform_location_(program.name_, "tint");
    program.alpha_threshold_ = api_.gl_get_uniform_location_(program.name_, "alphaThreshold");
    program.no_fog_          = api_.gl_get_uniform_location_(program.name_, "noFog");
    program.skinned_         = api_.gl_get_uniform_location_(program.name_, "skinned");
    program.morph_count_     = ConfigureMorphProgram(program.name_);
    if (instanceTexture) {
        program.instance_basis_ = api_.gl_get_uniform_location_(program.name_, "instanceBasis[0]");
        api_.gl_uniform1i_(
            api_.gl_get_uniform_location_(program.name_, "instanceTexture"), kInstanceTextureUnit);
    }
    program.base_uv_ = api_.gl_get_uniform_location_(program.name_, "baseUv[0]");
    api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "image"), 0);
    if (depthMirror) {
        program.planar_depth_ = api_.gl_get_uniform_location_(program.name_, "planarDepth[0]");
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "mirrorDepth"), 1);
    }
    return program;
}

/**
 * @brief Link forward variants lazily so ordinary materials do not pay for optional shaders.
 * @param material Borrowed draw material, or null to prepare the general forward program.
 * @param ambientGuides Whether the framebuffer accepts normal and ambient outputs.
 * @param instanced Whether the vertex shader reads an instance stream.
 * @param instanceTexture Whether the stream uses integer texture fetches.
 * @param normalOutput Whether the draw only encodes an untextured normal material.
 * @param specialize Whether to attempt a material-specific link before the general variant.
 * @param sky Whether the program only evaluates scene background radiance.
 * @param receivesShadows Whether the draw can sample the View's shadow atlas.
 * @param environmentShadows Include the distant source filter only for active HDR tiles.
 * @return Context-owned program and cached uniform locations.
 */
const GlesLitProgram& GlesDevice::LitProgram(
    const MeshMaterial* material,
    bool                ambientGuides,
    bool                instanced,
    bool                instanceTexture,
    bool                normalOutput,
    bool                specialize,
    bool                sky,
    bool                receivesShadows,
    bool                environmentShadows) {
    const auto* physical    = material ? material->Standard() : nullptr;
    const bool  clearcoat   = physical && physical->clearcoat_ > 0;
    const bool  pbrOnly     = physical && specialize;
    const bool  classicOnly = material && !physical && specialize;
    const bool  general     = !pbrOnly && !classicOnly;
    /*
     * A mixed graph can transmit through a leaf while its parent has zero
     * transmission. Match the backdrop queue when choosing the program.
     */
    const bool transmission   = pbrOnly && material->Transmissive();
    const bool shadowSampling = !specialize || receivesShadows || sky;
    const bool substrateEffects =
        pbrOnly && (physical->alpha_map_ || physical->ForwardAnisotropy() > 0 ||
                    physical->diffuse_roughness_ > 0 || physical->iridescence_ > 0 ||
                    physical->sheen_color_.r_ > 0 || physical->sheen_color_.g_ > 0 ||
                    physical->sheen_color_.b_ > 0);
    // Material-only flags create a program on the first draw that needs those operations.
    unsigned materialIndex = unsigned(clearcoat);
    if (sky) {
        materialIndex = kForwardLitMaterials - 1;
    } else if (classicOnly) {
        materialIndex = kForwardLitMaterials - 2;
    } else if (pbrOnly) {
        materialIndex =
            2 + unsigned(clearcoat) + 2 * unsigned(substrateEffects) + 4 * unsigned(transmission);
    }
    const auto instanceMode = unsigned(instanced) + unsigned(instanceTexture);
    /*
     * A full transmission shader plus two finite-light loops can exceed the
     * ANGLE driver instruction budget. Share one variant per visibility mode,
     * regardless of the number, pose, intensity or identity of the lights.
     */
    const unsigned shadowMode = environmentShadows ? 2u : unsigned(!shadowSampling);
    const auto     index =
        normalOutput
                ? kForwardLitProgramCount + instanceMode
                : materialIndex + kForwardLitMaterials * (unsigned(ambientGuides) + 2 * instanceMode) +
                  kForwardLitLayoutCount * shadowMode;
    // Resolve driver fallbacks by key. Their old program may have been evicted.
    if (rejected_lit_programs_[index]) {
        return LitProgram(
            material,
            ambientGuides,
            instanced,
            instanceTexture,
            normalOutput,
            false,
            false,
            true,
            environmentShadows);
    }
    auto& entry = lit_programs_.Use(index);
    if (!entry) {
        // Leave the packed material cache unallocated until this native variant is requested.
        entry = std::make_unique<GlesLitProgram>();
    }
    auto& program = *entry;
    if (program.name_) {
        return program;
    }

    // The coated forward path uses one raw depth sampler so its maps fit within 16 fragment units.
    const auto instanceCapacity = instanced ? mesh_instance_capacity_ : 0u;
    const auto fragment         = sky            ? GlesSkyFragment(ambientGuides)
                                  : normalOutput ? GlesNormalFragment()
                                                 : GlesLitFragment(
                                               pbrOnly,
                                               classicOnly,
                                               clearcoat,
                                               general || substrateEffects,
                                               general || transmission,
                                               shadowSampling,
                                               ambientGuides,
                                               environmentShadows);
    try {
        program.name_ =
            normalOutput
                ? Program(
                      GlesNormalVertex(instanceCapacity, instanceTexture).c_str(), fragment.c_str())
                : Program(CachedLitVertex(instanceMode), fragment.c_str());
    } catch (const std::runtime_error&) {
        lit_programs_.Erase(index);
        if ((general && shadowSampling) || normalOutput || sky) {
            throw;
        }
        // Some GLES drivers reject particular optimizations after translating the shader. Reuse
        // the general program with the same coating, attachment and instance interface.
        rejected_lit_programs_[index] = true;
        return LitProgram(
            material,
            ambientGuides,
            instanced,
            instanceTexture,
            normalOutput,
            false,
            false,
            true,
            environmentShadows);
    }
    ++forward_pipeline_builds_;
    if (instanced && !instanceTexture) {
        api_.gl_uniform_block_binding_(
            program.name_,
            api_.gl_get_uniform_block_index_(program.name_, "MeshInstances"),
            kInstanceBinding);
    }
    program.transform_ = api_.gl_get_uniform_location_(program.name_, "transform");
    if (instanced) {
        program.instance_clip_shift_ =
            api_.gl_get_uniform_location_(program.name_, "instanceClipShift");
    }
    program.model_    = api_.gl_get_uniform_location_(program.name_, "model");
    program.normal_   = api_.gl_get_uniform_location_(program.name_, "normalMatrix");
    program.material_ = api_.gl_get_uniform_location_(
        program.name_, normalOutput ? "normalControls" : "material[0]");
    program.skinned_ = api_.gl_get_uniform_location_(program.name_, "skinned");
    api_.gl_use_program_(program.name_);
    if (instanceTexture) {
        program.instance_basis_ = api_.gl_get_uniform_location_(program.name_, "instanceBasis[0]");
        api_.gl_uniform1i_(
            api_.gl_get_uniform_location_(program.name_, "instanceTexture"), kInstanceTextureUnit);
    }
    api_.gl_uniform_block_binding_(
        program.name_, api_.gl_get_uniform_block_index_(program.name_, "SceneLighting"), 0);
    if (!sky) {
        ConfigureClipping(program.name_);
    }
    if (normalOutput) {
        // Normal color uses the camera, clipping and optional instance Morph only.
        program.morph_count_ = instanced ? ConfigureMorphProgram(program.name_) : -1;
        return program;
    }

    // The vertex morph texture remains on unit 13. Clearcoat maps use the combined unit space.
    constexpr std::array<const char*, kForwardTextureUnitCount> litSamplers{
        "baseMap",
        "propertyMap",
        "surfaceMap",
        "emissiveMap",
        "aoMap",
        "dfgMap",
        "displacementMap",
        "environmentMap",
        "transmissionMap",
        "thicknessMap",
        "backdropMap",
        "shadowMap",
        "shadowDepthMap",
        nullptr,
        "specularIntensityMap",
        "specularColorMap",
        "clearcoatMap",
        "clearcoatRoughnessMap",
        "clearcoatNormalMap",
    };
    for (GLint slot = 0; slot < static_cast<GLint>(litSamplers.size()); ++slot) {
        // ConfigureMorphProgram owns the vertex-stage slot.
        if (litSamplers[slot]) {
            api_.gl_uniform1i_(
                api_.gl_get_uniform_location_(program.name_, litSamplers[slot]), slot);
        }
    }
    // Linking can omit the lookup blocks when the selected fragment never evaluates their lobe.
    const auto bindActiveBlock = [&](const char* name, GLuint binding) {
        const auto location = api_.gl_get_uniform_block_index_(program.name_, name);
        if (location != GL_INVALID_INDEX) {
            api_.gl_uniform_block_binding_(program.name_, location, binding);
        }
    };
    bindActiveBlock("ShadowBlock", 2);
    bindActiveBlock("DfgTable", 4);
    for (GLuint index = 0; index < kAreaTableBlocks.size(); ++index) {
        bindActiveBlock(kAreaTableBlocks[index], kAreaTableBinding + index);
    }
    program.morph_count_ = ConfigureMorphProgram(program.name_);
    return program;
}

/**
 * @brief Reuse one program for all transfer curves, grid sizes and instance counts of a mode.
 * @param mode Scalar classification index.
 * @return Context-owned program with bindings matching the scene raster prefix.
 */
const GlesVolumeProgram& GlesDevice::VolumeProgram(unsigned mode) {
    auto& entry = volume_programs_.at(mode);
    if (!entry.name_) {
        std::string source{kGlesVolumeFragment};
        source.insert(
            source.find('\n') + 1, "#define NXR_RENDER_VOLUME_MODE " + std::to_string(mode) + "\n");
        const auto fragment = GlesSceneFragment(std::move(source));
        const auto name     = Program(kGlesVolumeVertex, fragment.c_str());
        api_.gl_uniform_block_binding_(
            name, api_.gl_get_uniform_block_index_(name, "SceneRasterBlock"), 0);
        ConfigureClipping(name);
        api_.gl_use_program_(name);
        const auto location = [&](const char* key) {
            return api_.gl_get_uniform_location_(name, key);
        };
        api_.gl_uniform1i_(location("field"), 0);
        api_.gl_uniform1i_(location("ramp"), 1);
        entry = {
            name,
            location("projection"),
            location("inverseClip"),
            location("derivative"),
            location("raster"),
            location("shift"),
            location("span"),
            location("intervals")};
    }
    return entry;
}

/**
 * @brief Build at most one reusable field layer per context, only after a repeat request.
 * @param frame Scene draw and raster state for the current submission.
 * @param pass Current view with a complete ordinary color pass.
 * @return Draw index to resolve, or an invalid index for direct ray tracing.
 */
std::size_t GlesDevice::PrepareVolume(const Frame& frame, const DrawPass& pass) {
    constexpr auto kMiss      = std::size_t(-1);
    auto&          projection = volume_projection_;
    const auto     index      = projection.index_;
    if (index < pass.first_ || index >= pass.first_ + pass.count_) {
        return kMiss;
    }
    const auto& item   = frame.draws_[index];
    const auto& packet = item.PointSettings().volume_;
    const auto& target = frame.targets_[pass.target_];
    const auto  size   = target.size_;
    const auto  clip   = pass.Projection(item);
    const auto& raster = frame.lighting_[pass.lighting_].raster_;
    if (item.raster_material_ || target.reversed_depth_ ||
        !projection.Matches(packet, clip, raster, size, target.hdr_)) {
        return kMiss;
    }
    if (projection.valid_) {
        return index;
    }

    /*
     * Keep up to 32 MiB of color and sampleable depth. A moving camera
     * never reaches allocation, even when many instances share the grid.
     */
    if (std::int64_t(size.width_) * size.height_ * (target.hdr_ ? 12 : 8) > 32 * 1024 * 1024) {
        return kMiss;
    }
    const auto& program = VolumeProgram(packet->settings_.x);
    api_.gl_active_texture_(GL_TEXTURE0);
    BindAttachments(
        projection.target_, {.size_ = size, .hdr_ = target.hdr_, .sample_depth_ = true}, true);
    api_.gl_viewport_(0, 0, size.width_, size.height_);
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_disable_(GL_CULL_FACE);
    api_.gl_enable_(GL_DEPTH_TEST);
    api_.gl_depth_func_(GL_LEQUAL);
    api_.gl_depth_mask_(GL_TRUE);
    api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    api_.gl_clear_color_(0, 0, 0, 0);
    api_.gl_clear_depthf_(1);
    api_.gl_clear_(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    BindClipping(frame.RasterState(0));
    volumes_.Draw(api_, program, packet, clip, size);
    if (api_.gl_get_error_() != GL_NO_ERROR) {
        throw std::runtime_error("GLES volume projection failed");
    }
    projection.valid_ = true;
    return index;
}

/**
 * @brief Restore the cached hit depth so the rest of the scene remains independently editable.
 */
void GlesDevice::ResolveVolume() {
    if (!volume_resolve_) {
        volume_resolve_ = Program(glesCompositeVertex, kGlesVolumeResolve);
        api_.gl_use_program_(volume_resolve_);
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(volume_resolve_, "surfaceColor"), 0);
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(volume_resolve_, "surfaceDepth"), 1);
    } else {
        api_.gl_use_program_(volume_resolve_);
    }
    const auto& target = volume_projection_.target_;
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_texture_(GL_TEXTURE_2D, target.color_);
    api_.gl_active_texture_(GL_TEXTURE1);
    api_.gl_bind_texture_(GL_TEXTURE_2D, target.depth_texture_);
    api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
}

void GlesDevice::ConfigureClipping(GLuint program) {
    api_.gl_uniform_block_binding_(
        program,
        api_.gl_get_uniform_block_index_(program, "RasterMaterialBlock"),
        kClippingBinding);
}

void GlesDevice::BindClipping(const RasterMaterial& clipping) {
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, clipping_buffer_);
    api_.gl_buffer_data_(GL_UNIFORM_BUFFER, sizeof(clipping), &clipping, GL_STREAM_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, kClippingBinding, clipping_buffer_);
}

/**
 * @brief Link the opaque or alpha-cutout caster program on its first use.
 * @param alphaMask Mask data used by cutout rendering.
 * @param clipped Whether an opaque caster needs a clipping fragment stage.
 * @return Cached shader program variant for the requested shadow pass.
 */
const GlesShadowProgram& GlesDevice::ShadowProgram(bool alphaMask, bool clipped) {
    auto& program = shadow_programs_[alphaMask ? 1u : 2u * unsigned(clipped)];
    if (!program.name_) {
        auto fragment =
            alphaMask ? GlesShadowMask() : std::string{clipped ? glesShadowClip : glesShadowDepth};
        if (alphaMask || clipped) {
            fragment = GlesSceneFragment(std::move(fragment));
        }
        program.name_ = Program(CachedLitVertex(0), fragment.c_str());
        if (alphaMask || clipped) {
            ConfigureClipping(program.name_);
        }
        program.transform_       = api_.gl_get_uniform_location_(program.name_, "transform");
        program.skinned_         = api_.gl_get_uniform_location_(program.name_, "skinned");
        program.displacement_    = api_.gl_get_uniform_location_(program.name_, "material[4]");
        program.coverage_        = api_.gl_get_uniform_location_(program.name_, "coverage");
        program.alpha_uv_        = api_.gl_get_uniform_location_(program.name_, "alphaUv[0]");
        program.base_uv_         = api_.gl_get_uniform_location_(program.name_, "material[11]");
        program.displacement_uv_ = api_.gl_get_uniform_location_(program.name_, "material[21]");
        api_.gl_use_program_(program.name_);
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "baseMap"), 0);
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "alphaMap"), 4);
        api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "displacementMap"), 6);
        program.morph_count_ = ConfigureMorphProgram(program.name_, kShadowMorphBinding);
    }
    return program;
}

/**
 * @brief Orphan both uniform blocks before uploading the active prefixes referenced by a draw.
 * @param instances Placements packed for the current face and command.
 * @param morph Immutable positional influences used by those placements.
 */
void GlesDevice::BindShadowInstances(
    std::span<const ShadowInstance> instances,
    std::span<const glm::uvec4>     morph) {
    const auto upload = [&](GLuint                     buffer,
                            GLuint                     binding,
                            std::size_t                blockSize,
                            std::span<const std::byte> bytes) {
        // Do not overwrite a block still read by an earlier draw on the GL queue.
        api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, buffer);
        api_.gl_buffer_data_(GL_UNIFORM_BUFFER, blockSize, nullptr, GL_STREAM_DRAW);
        if (!bytes.empty()) {
            api_.gl_buffer_sub_data_(GL_UNIFORM_BUFFER, 0, bytes.size(), bytes.data());
        }
        api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, binding, buffer);
    };
    upload(
        shadow_instance_buffers_[0],
        kInstanceBinding,
        sizeof(ShadowInstance) * ShadowInstance::capacity_,
        std::as_bytes(instances));
    upload(
        shadow_instance_buffers_[1],
        kShadowMorphBinding,
        sizeof(glm::uvec4) * morphRecordCapacity,
        std::as_bytes(morph));
}

/**
 * @brief Rasterize the light depth atlas for a scene view.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param plan Compiled pass plan to execute.
 */
void GlesDevice::DrawShadows(const Frame& frame, const ShadowPlan& plan) {
    // The EGL context orders the depth writes before later atlas reads. Sampling uniforms
    // still follow the current view even when its light-space depth can be kept.
    const bool reuse = shadow_depth_cache_.MatchOrRemember(frame, plan);
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, shadow_buffer_);
    api_.gl_buffer_data_(
        GL_UNIFORM_BUFFER, sizeof(plan.uniforms_), &plan.uniforms_, GL_STREAM_DRAW);
    if (reuse) {
        api_.gl_active_texture_(GL_TEXTURE11);
        api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
        api_.gl_active_texture_(GL_TEXTURE12);
        api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
        api_.gl_active_texture_(GL_TEXTURE0);
        return;
    }
    PrepareShadowAtlas(plan.Extent());
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_enable_(GL_DEPTH_TEST);
    api_.gl_depth_mask_(GL_TRUE);
    api_.gl_depth_func_(GL_LESS);
    api_.gl_clear_depthf_(1);
    api_.gl_clear_(GL_DEPTH_BUFFER_BIT);
    api_.gl_bind_vertex_array_(vao_);
    // Use a distinct binding for ranged depth poses. Rigid casters and small atlases can
    // still address the ordinary block, without changing the forward program's binding.
    std::optional<bool> streamedMorphs;
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, kShadowMorphBinding, morph_buffer_);
    // Each shadow program keeps its uniforms until another caster supplies new values.
    const XOS::Nerion::Detail::Draw* previousCaster = nullptr;
    GLuint                           vertexBuffer   = 0;
    GLuint                           elementBuffer  = 0;
    GLuint                           currentProgram = 0;
    GLenum                           selectedCull   = GL_BACK;
    GLenum                           winding        = GL_NONE;
    bool                             cullEnabled    = false;
    std::optional<unsigned>          boundClipping;
    // Adjacent casters can land in the same atlas tile after cube-face culling.
    auto       boundTile = plan.faces_;
    const auto SetTile   = [&](unsigned face) {
        if (boundTile != face) {
            const auto tile = plan.Tile(face);
            api_.gl_viewport_(tile.x_, tile.y_, tile.width_, tile.height_);
            boundTile = face;
        }
    };
    const auto SetFaces = [&](const ShadowDraw& shadow) {
        const GLenum cull = GlesCulledFace(shadow.side_);
        // Casters share an atlas and can change face policy without changing their shader.
        if (cull == GL_NONE) {
            if (cullEnabled) {
                api_.gl_disable_(GL_CULL_FACE);
                cullEnabled = false;
            }
        } else {
            if (!cullEnabled) {
                api_.gl_enable_(GL_CULL_FACE);
                cullEnabled = true;
            }
            if (selectedCull != cull) {
                api_.gl_cull_face_(cull);
                selectedCull = cull;
            }
            const GLenum front = shadow.mirrored_ ? GL_CW : GL_CCW;
            if (winding != front) {
                api_.gl_front_face_(front);
                winding = front;
            }
        }
    };
    for (std::size_t caster = 0; caster < plan.casters_.size(); ++caster) {
        const auto&      item = frame.draws_[plan.casters_[caster]];
        const ShadowDraw shadow{item};
        const auto       end = ShadowInstanceRunEnd(frame, plan, caster, shadow);
        if (end > caster + 1) {
            if (!shadow_instances_program_) {
                shadow_instances_program_ =
                    Program(GlesShadowInstancesVertex().c_str(), glesShadowDepth);
                api_.gl_uniform_block_binding_(
                    shadow_instances_program_,
                    api_.gl_get_uniform_block_index_(shadow_instances_program_, "ShadowInstances"),
                    kInstanceBinding);
                static_cast<void>(
                    ConfigureMorphProgram(shadow_instances_program_, kShadowMorphBinding));
                api_.gl_gen_buffers_(
                    shadow_instance_buffers_.size(), shadow_instance_buffers_.data());
            }
            if (currentProgram != shadow_instances_program_) {
                api_.gl_use_program_(shadow_instances_program_);
                currentProgram = shadow_instances_program_;
            }
            vertexBuffer = Buffer(item.geometry_);
            BindVertexStreams(vertexBuffer, *item.geometry_);
            SetFaces(shadow);
            api_.gl_active_texture_(GL_TEXTURE13);
            api_.gl_bind_texture_(GL_TEXTURE_2D, white_);
            // The alternate stream retains original vertex IDs for Morph texture lookup.
            const auto indices = CanUseShadowIndices(item) ? ShadowIndexBuffer(item.geometry_) : 0;
            bool       deltasBound = false;
            VisitShadowInstanceBatches(
                frame,
                plan,
                caster,
                end,
                [&](unsigned                        face,
                    std::span<const ShadowInstance> placements,
                    std::span<const glm::uvec4>     morph) {
                    SetTile(face);
                    if (!morph.empty() && !deltasBound) {
                        api_.gl_bind_texture_(GL_TEXTURE_2D, MorphTexture(item.geometry_));
                        deltasBound = true;
                    }
                    BindShadowInstances(placements, morph);
                    DrawGeometry(
                        vertexBuffer,
                        item,
                        elementBuffer,
                        static_cast<GLsizei>(placements.size()),
                        indices);
                });
            // The individual shader may next use the immediate block or its own ranged upload.
            api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, kShadowMorphBinding, morph_buffer_);
            previousCaster = nullptr;
            caster         = end - 1;
            continue;
        }
        const bool  clipped        = plan.Clipping(caster) != 0;
        const auto& program        = ShadowProgram(shadow.alpha_mask_, clipped);
        const bool  programChanged = program.name_ != currentProgram;
        const bool  sameGeometry   = previousCaster && previousCaster->geometry_ == item.geometry_;
        if (programChanged) {
            api_.gl_use_program_(program.name_);
            currentProgram = program.name_;
        }
        if (!sameGeometry) {
            vertexBuffer = Buffer(item.geometry_);
            BindVertexStreams(vertexBuffer, *item.geometry_);
        }
        SetFaces(shadow);
        // The morph atlas is addressed by the current geometry, even when the pose is shared.
        if (programChanged || !sameGeometry || previousCaster->pose_ != item.pose_) {
            BindSkin(program.skinned_, item);
            if (!streamedMorphs && !item.Morph().empty()) {
                streamedMorphs = shadow_morph_stream_.Prepare(api_, frame, plan);
            }
            if (streamedMorphs.value_or(false)) {
                const auto morph = item.Morph();
                api_.gl_uniform1i_(program.morph_count_, static_cast<GLint>(morph.size()));
                if (!morph.empty()) {
                    // All poses of a geometry read the same immutable vertex deltas.
                    if (!sameGeometry || previousCaster->Morph().empty()) {
                        api_.gl_active_texture_(GL_TEXTURE13);
                        api_.gl_bind_texture_(GL_TEXTURE_2D, MorphTexture(item.geometry_));
                    }
                    shadow_morph_stream_.Bind(api_, caster, kShadowMorphBinding);
                }
            } else {
                BindMorph(program.morph_count_, item);
            }
        }
        // Coverage and displacement are fixed by the immutable material and its available UVs.
        if (programChanged || !sameGeometry || !previousCaster->material_.Shares(item.material_)) {
            api_.gl_active_texture_(GL_TEXTURE6);
            api_.gl_bind_texture_(GL_TEXTURE_2D, GetTexture(shadow.displacement_map_));
            api_.gl_uniform4fv_(program.displacement_, 1, glm::value_ptr(shadow.height_));
            const bool secondaryUvs   = !item.geometry_->SecondaryUvs().empty();
            const auto baseUv         = PackTextureUv(item.Material().map_, secondaryUvs);
            const auto displacementUv = PackTextureUv(shadow.displacement_map_, secondaryUvs);
            api_.gl_uniform4fv_(program.base_uv_, 2, glm::value_ptr(baseUv.front()));
            api_.gl_uniform4fv_(
                program.displacement_uv_, 2, glm::value_ptr(displacementUv.front()));
            if (shadow.alpha_mask_) {
                api_.gl_active_texture_(GL_TEXTURE0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, GetTexture(item.Material().map_));
                const glm::vec4 coverage{shadow.coverage_, shadow.alpha_map_ ? 1.0f : 0.0f, 0.0f};
                api_.gl_uniform4fv_(program.coverage_, 1, glm::value_ptr(coverage));
                if (shadow.alpha_map_) {
                    const auto alphaUv = PackTextureUv(shadow.alpha_map_, secondaryUvs);
                    api_.gl_uniform4fv_(program.alpha_uv_, 2, glm::value_ptr(alphaUv.front()));
                    api_.gl_active_texture_(GL_TEXTURE4);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, GetTexture(shadow.alpha_map_));
                }
            }
        }
        previousCaster = &item;
        // Relevant faces share the caster's bindings while selecting their own atlas tile.
        plan.ForEachCasterFace(caster, [&](unsigned face, bool) {
            SetTile(face);
            const auto clipping = plan.Clipping(caster, face);
            if ((shadow.alpha_mask_ || clipped) && boundClipping != clipping) {
                BindClipping(frame.RasterState(clipping));
                boundClipping = clipping;
            }
            const Matrix transform = plan.uniforms_.transforms_[face] * item.model_;
            api_.gl_uniform_matrix4fv_(program.transform_, 1, GL_FALSE, glm::value_ptr(transform));
            DrawGeometry(vertexBuffer, item, elementBuffer);
        });
    }
    api_.gl_disable_(GL_CULL_FACE);
    api_.gl_cull_face_(GL_BACK);
    api_.gl_active_texture_(GL_TEXTURE0);
}

/**
 * @brief Apply a complete depth-tested scene pass within its current scissor.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param pass Recorded pass configuration and resource references.
 * @param offscreen Whether to use an offscreen render target.
 * @param residentShadow Light-space plan whose atlas is already available.
 */
void GlesDevice::Draw(
    const Frame&       frame,
    const DrawPass&    pass,
    bool               offscreen,
    const ShadowPlan*& residentShadow) {
    // Jitter changes the sample camera while the light-space depth remains valid.
    if (pass.shadows_ && pass.shadows_ != residentShadow) {
        DrawShadows(frame, *pass.shadows_);
        residentShadow = pass.shadows_;
    }
    if (const auto& lighting = pass.screen_lighting_) {
        // Bind one immutable fullscreen program for each stage on its first use.
        constexpr std::array kModes{
            "#define NXR_RENDER_AO_GATHER\n",
            "#define NXR_RENDER_AO_FILTER\n",
            "#define NXR_RENDER_AO_RESOLVE\n"};
        constexpr std::array kDiffuseModes{
            "#define NXR_RENDER_GI_GATHER\n",
            "#define NXR_RENDER_GI_FILTER\n",
            "#define NXR_RENDER_GI_RESOLVE\n"};
        for (std::size_t stage = 0; stage < kModes.size(); ++stage) {
            if (lighting->occlusion_ && !ambient_.Program(stage)) {
                ambient_.SetProgram(
                    stage, Program(glesCompositeVertex, GlesAmbientSource(kModes[stage]).c_str()));
            }
            if (lighting->indirect_ && !ambient_.IndirectProgram(stage)) {
                ambient_.SetIndirectProgram(
                    stage,
                    Program(glesCompositeVertex, GlesIndirectSource(kDiffuseModes[stage]).c_str()));
            }
        }
        if (lighting->reflections_ && !ambient_.ReflectionProgram()) {
            ambient_.SetReflectionProgram(
                Program(glesCompositeVertex, GlesReflectionSource().c_str()));
        }
        if (lighting->reflection_history_ && !ambient_.ReflectionProgram(true)) {
            ambient_.SetReflectionProgram(
                Program(glesCompositeVertex, GlesReflectionSource(true).c_str()), true);
        }
        if (lighting->history_ && !ambient_.IndirectProgram(3)) {
            ambient_.SetIndirectProgram(
                3,
                Program(
                    glesCompositeVertex,
                    GlesIndirectSource("#define NXR_RENDER_GI_TEMPORAL\n").c_str()));
        }
        // Sampled View depth is single-sampled. The suffix retains it for glass and blending.
        api_.gl_active_texture_(GL_TEXTURE0);
        const auto* history =
            lighting->history_ ? &Target(lighting->history_->target_, frame, false) : nullptr;
        const auto* reflectionAtlas =
            lighting->reflection_history_
                ? &Target(lighting->reflection_history_->target_, frame, false)
                : nullptr;
        const auto& target = Target(pass.target_, frame, true);
        ambient_.BeginGuides(target, lighting->indirect_ || lighting->reflections_);
        try {
            DrawScene(frame, pass, offscreen, 1, SceneStage::AMBIENT_OPAQUE);
        } catch (...) {
            ambient_.EndGuides(target);
            throw;
        }
        ambient_.EndGuides(target);
        const auto& scene  = frame.lighting_[pass.lighting_];
        auto        opaque = target.color_;
        if (lighting->reflections_) {
            // Capture before SSR so diffuse rays do not feed the current reflection back in.
            CaptureBackdrop(frame.targets_[pass.target_], pass.clip_, target.framebuffer_);
            opaque                 = backdrop_.color_;
            const auto environment = pass.environment_target_
                                         ? attachments_[*pass.environment_target_]->color_
                                     : pass.environment_ ? GetTexture(pass.environment_)
                                                         : white_;
            const auto prior =
                lighting->reflection_history_ && lighting->reflection_history_->previous_
                    ? attachments_[*lighting->reflection_history_->previous_]->color_
                    : 0;
            ambient_.ResolveReflections(
                target, pass, scene, opaque, environment, vao_, reflectionAtlas, prior);
        }
        if (lighting->indirect_) {
            const auto previousHistory = lighting->history_ && lighting->history_->previous_
                                             ? attachments_[*lighting->history_->previous_]->color_
                                             : 0;
            ambient_.ResolveIndirect(target, pass, scene, opaque, vao_, history, previousHistory);
        }
        if (lighting->occlusion_) {
            ambient_.Resolve(target, pass, scene, vao_);
        }
        if (lighting->opaque_end_ < pass.first_ + pass.count_) {
            // The first transmission draw captures the scene after ambient light was resolved.
            DrawScene(frame, pass, offscreen, 1, SceneStage::AMBIENT_RESUME);
        }
        return;
    }
    const auto& attachment = frame.targets_[pass.target_];
    const auto  samples    = SceneSamples(attachment.hdr_, attachment.samples_);
    if (samples > 1 && pass.transmission_start_ && !pass.transmission_source_ &&
        !UsesUniformBackdrop(pass, attachment.hdr_) && separate_multisample_backdrop_) {
        PrepareBackdrop(backdrop_, pass.clip_.Size(), attachment.hdr_);
        if (pass.HasUniformTransmissionBackdrop()) {
            // Match a byte-format clear across the full raster without a mid-pass MSAA resolve.
            const auto color = PremultipliedClear(pass.clear_color_);
            api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, backdrop_.framebuffer_);
            api_.gl_disable_(GL_SCISSOR_TEST);
            api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
            api_.gl_clear_bufferfv_(GL_COLOR, 0, color.data());
        } else {
            // Resolve the prefix separately so the main pass can keep its multisample depth.
            DrawScene(frame, pass, offscreen, samples, SceneStage::BACKDROP);
        }
        DrawScene(frame, pass, offscreen, samples, SceneStage::VIEW_WITH_BACKDROP);
        return;
    }
    DrawScene(frame, pass, offscreen, samples, SceneStage::VIEW);
}

/**
 * @brief Rasterize the selected draw range with the shared material and depth policy.
 * @param frame Recorded frame and resources referenced by the pass.
 * @param pass Scene, View attachment and ordered draw range.
 * @param offscreen Whether to use an offscreen render target.
 * @param samples Supported raster sample count for the View attachments.
 * @param stage Selects the draw range and the source sampled by transmission.
 */
void GlesDevice::DrawScene(
    const Frame&    frame,
    const DrawPass& pass,
    bool            offscreen,
    unsigned        samples,
    SceneStage      stage) {
    const bool ambientGuides = stage == SceneStage::AMBIENT_OPAQUE;
    const bool resume        = stage == SceneStage::AMBIENT_RESUME;
    // All scene geometry reads the same fog and clipping prefix, including unlit draws.
    const auto& lights = frame.lighting_[pass.lighting_];
    api_.gl_bind_buffer_(GL_UNIFORM_BUFFER, lighting_buffer_);
    api_.gl_buffer_data_(GL_UNIFORM_BUFFER, sizeof(lights), &lights, GL_STREAM_DRAW);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 0, lighting_buffer_);

    /*
     * Never leave an implicit multisample attachment mid-pass. The
     * projection has its own framebuffer and is prepared before the view.
     */
    const auto projected = stage == SceneStage::VIEW && !pass.transmission_start_
                               ? PrepareVolume(frame, pass)
                               : std::size_t(-1);

    // Use unit zero for target allocations. A prepared backdrop may have left unit ten active.
    api_.gl_active_texture_(GL_TEXTURE0);
    const auto size = frame.targets_[pass.target_].size_;
    BindTarget(pass.target_, frame, offscreen, samples == 1);
    auto& target = *attachments_[pass.target_];
    if (samples > 1) {
        // Implicit storage can discard color samples when switching consumers. Keep explicit
        // storage for transmission and partial rasters, which can depend on those samples.
        const bool allowImplicit = stage == SceneStage::VIEW && !pass.transmission_start_ &&
                                   !pass.transmission_source_ && pass.clip_.x_ == 0 &&
                                   pass.clip_.y_ == 0 && pass.clip_.Size() == size;
        BindMultisample(target, samples, allowImplicit);
    }
    if (stage == SceneStage::VIEW_WITH_BACKDROP) {
        api_.gl_active_texture_(GL_TEXTURE10);
        api_.gl_bind_texture_(GL_TEXTURE_2D, backdrop_.color_);
        api_.gl_generate_mipmap_(GL_TEXTURE_2D);
    }
    const auto framebuffer = samples > 1 ? target.multisample_framebuffer_ : target.framebuffer_;
    api_.gl_viewport_(0, 0, size.width_, size.height_);
    api_.gl_enable_(GL_SCISSOR_TEST);
    // Pixel scissor for this scene or rectangle batch.
    const auto& clip = pass.clip_;
    api_.gl_scissor_(clip.x_, size.height_ - clip.y_ - clip.height_, clip.width_, clip.height_);
    api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    api_.gl_enable_(GL_DEPTH_TEST);
    api_.gl_depth_func_(GL_LEQUAL);
    api_.gl_depth_mask_(GL_TRUE);
    if (!resume) {
        api_.gl_clear_depthf_(target.reversed_depth_ ? 0.0f : 1.0f);
        const auto       clear = pass.clear_color_;
        const std::array color{
            clear.r_ * clear.a_, clear.g_ * clear.a_, clear.b_ * clear.a_, clear.a_};
        if (ambientGuides) {
            // Empty pixels have no normal or ambient radiance, even on an opaque background.
            constexpr std::array<float, 4> empty{};
            api_.gl_clear_bufferfv_(GL_COLOR, 0, color.data());
            api_.gl_clear_bufferfv_(GL_COLOR, 1, empty.data());
            constexpr std::array<GLuint, 4> noResponse{};
            api_.gl_clear_bufferuiv_(GL_COLOR, 2, noResponse.data());
            api_.gl_clear_(GL_DEPTH_BUFFER_BIT);
        } else {
            api_.gl_clear_color_(color[0], color[1], color[2], color[3]);
            api_.gl_clear_(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
        }
    }
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_vertex_array_(vao_);
    // Reuse material bindings while consecutive meshes share textures or use the white fallback.
    std::array<std::optional<const Texture*>, kForwardTextureUnitCount> boundMaps;
    std::optional<unsigned>                                             boundReflection;
    // A retained cube can change independently of the material or its uploaded texture slots.
    std::optional<unsigned> boundCube;
    const auto              bindMap = [&](unsigned                              unit,
                             const std::shared_ptr<const Texture>& binding,
                             bool                                  programPage = false) {
        if (unit == 0) {
            boundReflection.reset();
        }
        const auto& source = Texture::ImageSource(binding);
        if (boundMaps[unit] != source.get()) {
            api_.gl_active_texture_(GL_TEXTURE0 + unit);
            api_.gl_bind_texture_(GL_TEXTURE_2D, GetTexture(source, programPage));
            boundMaps[unit] = source.get();
        }
    };
    // Cache pipeline selection and activate the refraction source only for lit draws.
    GLuint       currentProgram = 0;
    bool         lightingBound  = false;
    LitDrawCache packedLit;
    // execute() enters drawing with culling disabled; each scene restores that state.
    GLenum                              frontWinding  = 0;
    GLenum                              culledFace    = GL_NONE;
    GLenum                              cullSelection = GL_BACK;
    auto                                blending      = MaterialBlendMode::NONE;
    std::uint32_t                       blendKey{};
    std::array<GLenum, 2>               blendEquations{GL_FUNC_ADD, GL_FUNC_ADD};
    std::optional<std::array<float, 4>> blendConstant;
    bool                                depthTesting  = true;
    bool                                depthWritable = true;
    GLenum                              depthFunction = GL_LEQUAL;
    bool                                colorWritable = true;
    bool                                alphaCoverage = false;
    RasterDepthBias                     depthBias;
    // Cache each depth control independently of the current material blend state.
    const auto setDepth = [&](bool test, bool write, DepthFunction compare) {
        if (test != depthTesting) {
            if (test) {
                api_.gl_enable_(GL_DEPTH_TEST);
            } else {
                api_.gl_disable_(GL_DEPTH_TEST);
            }
            depthTesting = test;
        }
        if (write != depthWritable) {
            api_.gl_depth_mask_(write ? GL_TRUE : GL_FALSE);
            depthWritable = write;
        }
        if (test) {
            constexpr std::array<GLenum, kDepthFunctions> kDepth{
                GL_NEVER,
                GL_LESS,
                GL_EQUAL,
                GL_LEQUAL,
                GL_GREATER,
                GL_NOTEQUAL,
                GL_GEQUAL,
                GL_ALWAYS};
            const auto function = kDepth[DepthFunctionIndex(compare)];
            if (depthFunction != function) {
                api_.gl_depth_func_(function);
                depthFunction = function;
            }
        }
    };

    // Mask every draw buffer together so the color and screen-space guides agree.
    const auto setColorWrite = [&](bool write) {
        if (write != colorWritable) {
            const GLboolean enabled = write ? GL_TRUE : GL_FALSE;
            api_.gl_color_mask_(enabled, enabled, enabled, enabled);
            colorWritable = write;
        }
    };

    // Leverage the native offset before depth tests, and avoid repeating unchanged GL state.
    const auto setDepthBias = [&](const RasterDepthBias& bias) {
        if (bias == depthBias) {
            return;
        }
        if (bias.Enabled()) {
            if (!depthBias.Enabled()) {
                api_.gl_enable_(GL_POLYGON_OFFSET_FILL);
            }
            api_.gl_polygon_offset_(bias.factor_, bias.units_);
        } else {
            api_.gl_disable_(GL_POLYGON_OFFSET_FILL);
        }
        depthBias = bias;
    };
    // Track the selected face even while culling is disabled to avoid redundant GL calls.
    const auto setCull = [&](GLenum face) {
        if (face == culledFace) {
            return;
        }
        if (face == GL_NONE) {
            api_.gl_disable_(GL_CULL_FACE);
        } else {
            if (culledFace == GL_NONE) {
                api_.gl_enable_(GL_CULL_FACE);
            }
            if (face != cullSelection) {
                api_.gl_cull_face_(face);
                cullSelection = face;
            }
        }
        culledFace = face;
    };
    // Preserve true facing for normal maps even during the back-face-only submission.
    const auto setFaces = [&](GLenum culled, bool mirrored) {
        const GLenum winding = mirrored ? GL_CW : GL_CCW;
        // Two-sided lit shaders still use gl_FrontFacing to orient their normals.
        if (winding != frontWinding) {
            api_.gl_front_face_(winding);
            frontWinding = winding;
        }
        setCull(culled);
    };
    // The mesh VAO retains attribute bindings across points, wide lines and Gaussian draws,
    // which restore it after working on their own VAOs.
    const Geometry* boundGeometry = nullptr;
    GLuint          lastBuffer    = 0;
    // Previously bound element buffer for an indexed draw in this pass.
    GLuint lastElementBuffer = 0;
    // Preserve the compositor's opaque, glass and translucent sequence when switching native shader
    // state.
    const auto first = resume ? pass.screen_lighting_->opaque_end_ : pass.first_;
    auto       end   = pass.first_ + pass.count_;
    if (stage == SceneStage::BACKDROP) {
        end = *pass.transmission_start_;
    } else if (ambientGuides) {
        end = pass.screen_lighting_->opaque_end_;
    }
    std::optional<unsigned> boundClipping;
    for (std::size_t index = first; index < end; ++index) {
        if (pass.transmission_start_ == index) {
            if (UsesUniformBackdrop(pass, frame.targets_[pass.target_].hdr_)) {
                // This View can keep its current depth and color framebuffer bound for raster.
                BindUniformBackdrop(
                    pass.clear_color_, frame.targets_[pass.target_].hdr_, framebuffer);
            } else if (stage == SceneStage::VIEW_WITH_BACKDROP) {
                // Opaque material setup may have replaced the refraction unit with white.
                api_.gl_active_texture_(GL_TEXTURE10);
                api_.gl_bind_texture_(GL_TEXTURE_2D, backdrop_.color_);
            } else if (pass.transmission_source_) {
                // Sample the already resolved rear-layer capture and leave this View writable.
                const auto  source  = *pass.transmission_source_;
                const auto& capture = *attachments_[source];
                if (frame.SamplesResolvedTransmission(pass)) {
                    // The source resolved before this render pass and has no attachment
                    // alias with the framebuffer that receives the glass.
                    api_.gl_active_texture_(GL_TEXTURE10);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, capture.color_);
                    if (capture.size_ != PixelSize{1, 1}) {
                        api_.gl_generate_mipmap_(GL_TEXTURE_2D);
                    }
                } else {
                    CaptureBackdrop(frame.targets_[source], pass.clip_, capture.framebuffer_);
                    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, framebuffer);
                }
            } else {
                CaptureBackdrop(frame.targets_[pass.target_], pass.clip_, framebuffer);
            }
        }
        const auto& item            = frame.draws_[index];
        const bool  captureBackface = pass.CapturesBackfacesAt(index);
        if (captureBackface && !item.CapturesTransmissionBackface()) {
            continue;
        }
        if (boundClipping != item.raster_material_) {
            BindClipping(frame.RasterState(item.raster_material_));
            boundClipping = item.raster_material_;
        }
        setDepth(item.Material().depth_test_, item.DepthWrite(), item.DepthComparison());
        setColorWrite(item.Material().color_write_);
        if (item.AlphaToCoverage() != alphaCoverage) {
            alphaCoverage = item.AlphaToCoverage();
            if (alphaCoverage) {
                api_.gl_enable_(GL_SAMPLE_ALPHA_TO_COVERAGE);
            } else {
                api_.gl_disable_(GL_SAMPLE_ALPHA_TO_COVERAGE);
            }
        }
        setDepthBias(item.DepthBias());
        const auto mode   = item.Material().RasterBlendMode();
        const bool custom = mode == MaterialBlendMode::CUSTOM;
        if (blending != mode || custom) {
            // Adjacent custom materials can change their equations and factors independently.
            if (mode != MaterialBlendMode::NONE) {
                if (blending == MaterialBlendMode::NONE) {
                    api_.gl_enable_(GL_BLEND);
                }
                constexpr std::array<GLenum, kMaterialBlendFactors> kFactors{
                    GL_ZERO,
                    GL_ONE,
                    GL_ONE_MINUS_SRC_ALPHA,
                    GL_ONE_MINUS_SRC_COLOR,
                    GL_DST_COLOR,
                    GL_SRC_COLOR,
                    GL_SRC_ALPHA,
                    GL_DST_ALPHA,
                    GL_ONE_MINUS_DST_ALPHA,
                    GL_ONE_MINUS_DST_COLOR,
                    GL_SRC_ALPHA_SATURATE,
                    GL_CONSTANT_COLOR,
                    GL_ONE_MINUS_CONSTANT_COLOR,
                    GL_CONSTANT_ALPHA,
                    GL_ONE_MINUS_CONSTANT_ALPHA};
                constexpr std::array<GLenum, kMaterialBlendEquations> kEquations{
                    GL_FUNC_ADD, GL_FUNC_SUBTRACT, GL_FUNC_REVERSE_SUBTRACT, GL_MIN, GL_MAX};
                const auto       state = MaterialBlendFactors(mode, &item.Material().custom_blend_);
                const auto       key   = state.Key();
                const std::array equations{
                    kEquations[unsigned(state.rgb_equation_)],
                    kEquations[unsigned(state.alpha_equation_)]};
                if (equations != blendEquations) {
                    api_.gl_blend_equation_separate_(equations[0], equations[1]);
                    blendEquations = equations;
                }
                if (blending != mode || key != blendKey) {
                    api_.gl_blend_func_separate_(
                        kFactors[unsigned(state.source_rgb_)],
                        kFactors[unsigned(state.destination_rgb_)],
                        kFactors[unsigned(state.source_alpha_)],
                        kFactors[unsigned(state.destination_alpha_)]);
                    blendKey = key;
                }
            } else {
                api_.gl_disable_(GL_BLEND);
            }
            blending = mode;
        }
        if (custom) {
            const auto constant = MaterialBlendConstant(item.Material().custom_blend_.constant_);
            if (blendConstant != constant) {
                api_.gl_blend_color_(constant[0], constant[1], constant[2], constant[3]);
                blendConstant = constant;
            }
        }
        if (!item.geometry_->GaussianInstances().empty()) {
            setCull(GL_NONE);
            DrawGaussians(item, pass.clip_shift_);
            currentProgram = gaussian_program_;
            continue;
        }
        if (!item.geometry_->WideLineSegments().empty()) {
            // Stroke quads are visible from either side and own their depth policy.
            setCull(GL_NONE);
            currentProgram = DrawWideLines(
                item,
                MakeWideLineUniforms(
                    item, pass, size, frame.lighting_[pass.lighting_], samples == 1),
                ambientGuides);
            continue;
        }
        const auto points = item.geometry_->PointVertices();
        if (!points.empty()) {
            if (const auto& packet = item.PointSettings().volume_) {
                /*
                 * Restore the mesh VAO and invalidate texture bindings after
                 * the procedural strip, including previously cached mirrors.
                 */
                setCull(GL_NONE);
                if (index == projected) {
                    ResolveVolume();
                } else {
                    const auto& program   = VolumeProgram(packet->settings_.x);
                    const auto  transform = pass.Projection(item);
                    volumes_.Draw(api_, program, packet, transform, size);
                    if (projected == std::size_t(-1) && stage == SceneStage::VIEW &&
                        !pass.transmission_start_ && !item.raster_material_) {
                        auto& projection   = volume_projection_;
                        projection.owner_  = packet;
                        projection.index_  = index;
                        projection.size_   = size;
                        projection.hdr_    = target.hdr_;
                        projection.raster_ = lights.raster_;
                        projection.clip_   = transform;
                        projection.valid_  = false;
                    }
                }
                api_.gl_bind_vertex_array_(vao_);
                currentProgram = 0;
                boundMaps[0].reset();
                boundMaps[1].reset();
                boundReflection.reset();
                lastBuffer = 0;
                continue;
            }
            const auto& lighting         = frame.lighting_[pass.lighting_];
            const float hardwareDiameter = NativePointDiameter(
                item, pass, size, samples > 1, lighting.eye_direction_.w > 0, point_limits_);
            const bool native     = hardwareDiameter > 0;
            const bool authoredUv = HasPointMapCoordinates(item);
            const bool morphed    = !item.Morph().empty();
            auto&      program    = point_programs_
                [unsigned(native) + 2 * unsigned(authoredUv) + 4 * unsigned(morphed) +
                 8 * unsigned(ambientGuides)];
            if (!program.name_) {
                std::string vertex(glesPointVertex);
                const auto  definitions = vertex.find('\n') + 1;
                if (native) {
                    vertex.insert(definitions, "#define NXR_RENDER_UNIT_POINTS\n");
                }
                if (authoredUv) {
                    vertex.insert(definitions, "#define NXR_RENDER_POINT_UV\n");
                }
                if (morphed) {
                    vertex.insert(
                        definitions, "#define NXR_RENDER_POINT_MORPH\n" + GlesMorphSource());
                }
                const auto fragment = GlesSceneFragment(
                    ambientGuides ? GlesUnlitGuides(glesPointFragment)
                                  : std::string{glesPointFragment});
                program.name_ = Program(vertex.c_str(), fragment.c_str());
                api_.gl_uniform_block_binding_(
                    program.name_,
                    api_.gl_get_uniform_block_index_(program.name_, "SceneRasterBlock"),
                    0);
                ConfigureClipping(program.name_);
                if (morphed) {
                    program.morph_count_ = ConfigureMorphProgram(program.name_);
                    if (!native) {
                        program.first_ = api_.gl_get_uniform_location_(program.name_, "pointFirst");
                    }
                }
                program.transform_ = api_.gl_get_uniform_location_(program.name_, "pointTransform");
                program.tint_      = api_.gl_get_uniform_location_(program.name_, "pointTint");
                program.raster_    = api_.gl_get_uniform_location_(program.name_, "pointRaster");
                program.uv_x_      = api_.gl_get_uniform_location_(program.name_, "pointUvX");
                program.uv_y_      = api_.gl_get_uniform_location_(program.name_, "pointUvY");
                api_.gl_use_program_(program.name_);
                api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "colorMap"), 0);
                api_.gl_uniform1i_(api_.gl_get_uniform_location_(program.name_, "alphaMap"), 1);
                api_.gl_gen_vertex_arrays_(1, &program.vao_);
                api_.gl_bind_vertex_array_(program.vao_);
                // The compact position/color program never reads a third stream.
                for (GLuint attribute = 0; attribute < 2 + unsigned(authoredUv); ++attribute) {
                    api_.gl_enable_vertex_attrib_array_(attribute);
                    api_.gl_vertex_attrib_divisor_(attribute, native ? 0 : 1);
                }
            }
            api_.gl_use_program_(program.name_);
            api_.gl_bind_vertex_array_(program.vao_);
            api_.gl_bind_buffer_(GL_ARRAY_BUFFER, Buffer(item.geometry_));
            const auto bindPointAttributes = [&](std::uint32_t first) {
                const auto offset = first * sizeof(PointVertex);
                api_.gl_vertex_attrib_pointer_(
                    0,
                    3,
                    GL_FLOAT,
                    GL_FALSE,
                    sizeof(PointVertex),
                    reinterpret_cast<const void*>(offset + offsetof(PointVertex, position_)));
                api_.gl_vertex_attrib_pointer_(
                    1,
                    4,
                    GL_FLOAT,
                    GL_FALSE,
                    sizeof(PointVertex),
                    reinterpret_cast<const void*>(offset + offsetof(PointVertex, color_)));
                if (authoredUv) {
                    api_.gl_vertex_attrib_pointer_(
                        2,
                        2,
                        GL_FLOAT,
                        GL_FALSE,
                        sizeof(Vec2),
                        reinterpret_cast<const void*>(points.size_bytes() + first * sizeof(Vec2)));
                }
            };
            const auto controls = MakePointUniforms(item, pass, size, lighting, hardwareDiameter);
            api_.gl_uniform_matrix4fv_(
                program.transform_, 1, GL_FALSE, glm::value_ptr(controls.transform_));
            api_.gl_uniform4fv_(program.tint_, 1, &controls.tint_.r_);
            api_.gl_uniform4fv_(program.raster_, 1, glm::value_ptr(controls.raster_));
            api_.gl_uniform4fv_(program.uv_x_, 1, glm::value_ptr(controls.coordinates_[0]));
            api_.gl_uniform4fv_(program.uv_y_, 1, glm::value_ptr(controls.coordinates_[1]));
            if (morphed) {
                BindMorph(program.morph_count_, item);
            }
            bindMap(0, item.Material().map_);
            bindMap(1, item.PointSettings().alpha_map_);
            setCull(GL_NONE);
            if (native) {
                bindPointAttributes(0);
                item.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                    api_.gl_draw_arrays_(
                        GL_POINTS, static_cast<GLint>(first), static_cast<GLsizei>(count));
                });
            } else {
                item.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                    // GLES instancing starts at zero, so shift the streams and morph ID together.
                    bindPointAttributes(first);
                    if (morphed) {
                        api_.gl_uniform1i_(program.first_, static_cast<GLint>(first));
                    }
                    api_.gl_draw_arrays_instanced_(
                        GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(count));
                });
            }
            // Restore the triangle vertex array for the next mesh packet.
            api_.gl_bind_vertex_array_(vao_);
            currentProgram = program.name_;
            continue;
        }
        // Avoid probing the resource cache when this mesh already supplies the bound streams.
        if (boundGeometry != item.geometry_.get()) {
            boundGeometry = item.geometry_.get();
            lastBuffer    = Buffer(item.geometry_);
            BindVertexStreams(lastBuffer, *boundGeometry);
        }
        const auto name = lastBuffer;
        // Cache the advanced program only when a coated material becomes visible.
        const auto* standard   = item.Material().Standard();
        const bool  coated     = standard && standard->clearcoat_ > 0;
        const auto  candidates = std::span{frame.draws_}.subspan(index, end - index);
        const auto  sampled    = pass.reuse_sample_instances_
                                     ? sampled_instance_batches_.find(candidates.data())
                                     : sampled_instance_batches_.end();
        // Retained rigid batches keep their raster compatibility across subpixel samples.
        const auto instanceCount =
            sampled != sampled_instance_batches_.end() &&
                    sampled->second.count_ <= candidates.size()
                ? sampled->second.count_
                : RasterInstanceCount(candidates, kGlesLargeMeshInstances, morphRecordCapacity);
        const bool instanced = instanceCount > 1;
        // The full UBO avoids texture fetches for short rigid runs. Shared-basis Morph runs
        // use the compact texture when the smaller records no longer repeat their matrices.
        const bool largeInstances = instanceCount > mesh_instance_capacity_;
        const bool morphInstances =
            instanceCount >= kCompactInstanceThreshold && !item.geometry_->MorphTargets().empty();
        const bool compact = (largeInstances || morphInstances) &&
                             HasCompactInstanceBasis(candidates.first(instanceCount));
        const bool instanceTexture = largeInstances || compact;
        const bool normalOutput    = item.UsesUntexturedNormalOutput(
            ambientGuides, !instanced && (!item.Palette().empty() || !item.Morph().empty()));
        // Keep the shader key and its draw uniform in agreement, including camera overrides.
        const bool            receivesShadows = pass.shadows_ && item.receive_shadow_;
        const GlesLitProgram* lit             = nullptr;
        if (item.Material().UsesSurfaceShader()) {
            lit = &LitProgram(
                &item.Material(),
                ambientGuides,
                instanced,
                instanceTexture,
                normalOutput,
                true,
                item.environment_background_,
                receivesShadows,
                receivesShadows && !item.environment_background_ &&
                    frame.lighting_[pass.lighting_].diffuse_gradient_[1].w > 0);
        }
        const auto*  basic   = lit ? nullptr
                                   : &MeshProgram(
                                      ambientGuides,
                                      item.reflection_depth_.has_value(),
                                      instanced,
                                      instanceTexture,
                                      item.reversed_depth_);
        const GLuint program = lit ? lit->name_ : basic->name_;
        if (program != currentProgram) {
            api_.gl_use_program_(program);
            currentProgram = program;
            if (instanced) {
                // Sample offsets belong to this draw range, independent of retained instances.
                const auto location = lit ? lit->instance_clip_shift_ : basic->instance_clip_shift_;
                api_.gl_uniform2f_(location, pass.clip_shift_.x, pass.clip_shift_.y);
            }
        }
        if (instanced) {
            BindMeshInstances(
                candidates.first(instanceCount),
                instanceTexture,
                compact,
                pass.reuse_sample_instances_,
                frame.mesh_instance_stats_);
            if (instanceTexture) {
                // Both texture layouts use the same shader. Only compact commands read the basis.
                const auto location = lit ? lit->instance_basis_ : basic->instance_basis_;
                std::array<glm::vec4, 1 + std::tuple_size_v<RasterInstanceBasis>> controls;
                controls.front() = {float(compact), 0, 0, 0};
                if (compact) {
                    const auto basis = MakeRasterInstanceBasis(item);
                    std::ranges::copy(basis, controls.begin() + 1);
                }
                api_.gl_uniform4fv_(
                    location,
                    compact ? static_cast<GLsizei>(controls.size()) : 1,
                    glm::value_ptr(controls.front()));
            }
        } else if (!normalOutput) {
            BindSkin(lit ? lit->skinned_ : basic->skinned_, item);
            BindMorph(lit ? lit->morph_count_ : basic->morph_count_, item);
        }
        const bool splitFaces = !captureBackface && item.SplitsTransparentFaces();
        const auto firstSide =
            captureBackface || splitFaces ? MaterialSide::BACK : item.RasterSide();
        const GLenum firstCull = GlesCulledFace(firstSide);
        bool         mirrored  = false;
        if (normalOutput) {
            const auto normal = RasterNormalMatrix(item.model_);
            mirrored          = normal[3][3] < 0;
            api_.gl_uniform2f_(
                lit->material_,
                item.Material().Opacity(),
                float(item.Material().Normal()->flat_shaded_));
            if (!instanced) {
                api_.gl_uniform_matrix4fv_(
                    lit->transform_, 1, GL_FALSE, glm::value_ptr(pass.Projection(item)));
                api_.gl_uniform_matrix4fv_(lit->model_, 1, GL_FALSE, glm::value_ptr(item.model_));
                api_.gl_uniform_matrix4fv_(lit->normal_, 1, GL_FALSE, glm::value_ptr(normal));
            }
        } else if (lit) {
            if (!lightingBound) {
                if (!pass.transmission_start_ || index < *pass.transmission_start_) {
                    api_.gl_active_texture_(GL_TEXTURE10);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, white_);
                }
                lightingBound = true;
            }
            auto& settings = packedLit.Prepare(item);
            if (instanced) {
                settings.UseInstanceTint();
            }
            settings.SetShadowReception(receivesShadows);
            mirrored = settings.normal_matrix_[3][3] < 0;
            if (lit->bound_material_.Update(settings.parameters_)) {
                api_.gl_uniform4fv_(
                    lit->material_,
                    settings.parameters_.size(),
                    glm::value_ptr(settings.parameters_[0]));
            }
            api_.gl_uniform_matrix4fv_(
                lit->transform_, 1, GL_FALSE, glm::value_ptr(pass.Projection(item)));
            api_.gl_uniform_matrix4fv_(lit->model_, 1, GL_FALSE, glm::value_ptr(item.model_));
            api_.gl_uniform_matrix4fv_(
                lit->normal_, 1, GL_FALSE, glm::value_ptr(settings.normal_matrix_));
            const bool programPage =
                standard && (standard->closures_ ||
                             (standard->view_response_ && standard->view_response_->HasPrograms()));
            for (unsigned slot = 0; slot < settings.maps_.size(); ++slot) {
                bindMap(slot, settings.Map(slot), slot == 4 && programPage);
            }
            // The data texture borrows the BRDF unit while the lookup is read from its UBO.
            const auto& data = packedLit.DataTexture(material_data_);
            bindMap(5, data ? data : SpecularIntegration());
            bindMap(6, settings.displacement_map_);
            // The cached unit alternates between the view irradiance atlas and authored cubes.
            const auto captured = pass.SampledEnvironment(
                item.cube_target_, bool(item.Material().EnvironmentAtlas()));
            if (captured) {
                if (boundCube != captured) {
                    api_.gl_active_texture_(GL_TEXTURE0 + 7);
                    api_.gl_bind_sampler_(7, 0);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[*captured]->color_);
                    boundMaps[7].reset();
                    boundCube = captured;
                }
            } else {
                const auto& cube =
                    standard ? pass.environment_ : item.Material().EnvironmentAtlas();
                bindMap(7, cube ? cube : pass.environment_);
                boundCube.reset();
            }
            bindMap(8, standard ? standard->transmission_map_ : nullptr);
            bindMap(9, standard ? standard->thickness_map_ : nullptr);
            bindMap(14, settings.SpecularOrLightMap());
            bindMap(15, settings.SpecularColorSlot());
            if (coated) {
                bindMap(16, standard->clearcoat_map_);
                bindMap(17, standard->clearcoat_roughness_map_);
                bindMap(18, standard->clearcoat_normal_map_);
            }
        } else {
            mirrored  = firstCull != GL_NONE && glm::determinant(glm::mat3(item.model_)) < 0;
            auto tint = item.UnlitTint();
            if (instanced) {
                tint = {1, 1, 1, tint.a_};
            }
            api_.gl_uniform4f_(basic->tint_, tint.r_, tint.g_, tint.b_, tint.a_);
            api_.gl_uniform1f_(basic->alpha_threshold_, item.Material().UnlitAlphaThreshold());
            if (lights.raster_.fog_.color_.w > 0) {
                api_.gl_uniform1i_(basic->no_fog_, !item.Material().fog_);
            }
            auto uv = PackTextureUv(item.Material().map_, !item.geometry_->SecondaryUvs().empty());
            if (item.reflection_) {
                uv[0] = {1.0f / size.width_, 1.0f / size.height_, 0, -2};
                uv[1] = {pass.clip_shift_.x * 0.5f, pass.clip_shift_.y * 0.5f, 0, 0};
                if (boundReflection != item.reflection_) {
                    api_.gl_active_texture_(GL_TEXTURE0);
                    api_.gl_bind_sampler_(0, 0);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[*item.reflection_]->color_);
                    if (item.reflection_depth_) {
                        api_.gl_active_texture_(GL_TEXTURE1);
                        api_.gl_bind_texture_(
                            GL_TEXTURE_2D, attachments_[*item.reflection_]->depth_texture_);
                        boundMaps[1].reset();
                    }
                    boundMaps[0].reset();
                    boundReflection = item.reflection_;
                }
                if (item.reflection_depth_) {
                    const auto&      fade = frame.planar_depth_[*item.reflection_depth_];
                    const std::array controls{
                        fade.height_,
                        fade.divisor_,
                        glm::vec4{fade.range_, fade.opacity_, fade.inverse_far_, 0}
                    };
                    api_.gl_uniform4fv_(basic->planar_depth_, controls.size(), &controls[0].x);
                }
            } else {
                bindMap(0, item.Material().map_);
            }
            api_.gl_uniform4fv_(basic->base_uv_, 2, glm::value_ptr(uv.front()));
            api_.gl_uniform_matrix4fv_(
                basic->transform_, 1, GL_FALSE, glm::value_ptr(pass.Projection(item)));
        }
        // Keep both face commands together so other transparent objects cannot interleave.
        const auto count = static_cast<GLsizei>(instanceCount);
        setFaces(firstCull, mirrored);
        DrawGeometry(name, item, lastElementBuffer, count);
        if (splitFaces) {
            setCull(GL_BACK);
            DrawGeometry(name, item, lastElementBuffer, count);
        }
        frame.RecordMeshInstances(item, instanceCount, 1 + unsigned(splitFaces));
        index += instanceCount - 1;
    }
    setCull(GL_NONE);
    if (cullSelection != GL_BACK) {
        // A rear-only capture can finish with front-face culling selected.
        // Restore the baseline expected by the next scene pass.
        api_.gl_cull_face_(GL_BACK);
    }
    // Restore the scene defaults before a resolve or another pass takes over the shared context.
    if (alphaCoverage) {
        api_.gl_disable_(GL_SAMPLE_ALPHA_TO_COVERAGE);
    }
    setDepth(true, true, DepthFunction::LESS_EQUAL);
    setColorWrite(true);
    setDepthBias({});
    if (blending != MaterialBlendMode::NONE) {
        api_.gl_disable_(GL_BLEND);
    }
    if (blendEquations != std::array<GLenum, 2>{GL_FUNC_ADD, GL_FUNC_ADD}) {
        api_.gl_blend_equation_(GL_FUNC_ADD);
    }
    if (samples > 1 && target.multisample_color_ == 0) {
        // Discard only depth. The extension resolves the color into the existing View texture.
        constexpr GLenum discard = GL_DEPTH_ATTACHMENT;
        api_.gl_invalidate_framebuffer_(GL_FRAMEBUFFER, 1, &discard);
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    } else if (samples > 1) {
        // Resolve this stage into its sampleable destination. The source samples are no longer
        // needed, as the next scene pass starts with its own color and depth clear.
        const auto resolved =
            stage == SceneStage::BACKDROP ? backdrop_.framebuffer_ : target.framebuffer_;
        api_.gl_disable_(GL_SCISSOR_TEST);
        api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, resolved);
        api_.gl_blit_framebuffer_(
            0,
            0,
            size.width_,
            size.height_,
            0,
            0,
            size.width_,
            size.height_,
            GL_COLOR_BUFFER_BIT,
            GL_NEAREST);
        constexpr GLenum discard[]{GL_COLOR_ATTACHMENT0, GL_DEPTH_ATTACHMENT};
        api_.gl_invalidate_framebuffer_(GL_READ_FRAMEBUFFER, 2, discard);
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, target.framebuffer_);
    }
    api_.gl_active_texture_(GL_TEXTURE0);
}

/**
 * @brief Bind the input texture and replacement pipeline for a fullscreen pass.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param source Source resource read by the operation.
 * @param target Render target receiving the pass output.
 * @param offscreen Whether to use an offscreen render target.
 * @param program Shader program bound or updated by the operation.
 * @param externalFramebuffer Host color attachment for a terminal conversion, or zero.
 */
void GlesDevice::BeginFullscreen(
    const Frame& frame,
    unsigned     source,
    unsigned     target,
    bool         offscreen,
    GLuint       program,
    GLuint       externalFramebuffer) {
    if (externalFramebuffer) {
        api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, externalFramebuffer);
    } else {
        BindTarget(target, frame, offscreen, false);
    }
    // The replacement shader covers the whole destination, which later passes can sample.
    // Invalidation immediately before this draw loses the produced color on some ANGLE builds.
    const auto extent = frame.targets_[target].size_;
    api_.gl_viewport_(0, 0, extent.width_, extent.height_);
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    api_.gl_bind_vertex_array_(vao_);
    api_.gl_use_program_(program);
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_sampler_(0, 0);
    api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[source]->color_);
}

/**
 * @brief Replace the destination with the requested scene or display color.
 * @param frame Frame containing the read and write attachments.
 * @param pass Source, destination and display settings.
 * @param offscreen Whether to use an offscreen render target.
 * @param externalFramebuffer Host color attachment for a terminal conversion, or zero.
 */
void GlesDevice::DrawOutput(
    const Frame&      frame,
    const OutputPass& pass,
    bool              offscreen,
    GLuint            externalFramebuffer) {
    BeginFullscreen(
        frame, pass.source_, pass.target_, offscreen, output_program_, externalFramebuffer);
    api_.gl_uniform4f_(
        output_location_,
        pass.transform_.exposure_,
        static_cast<float>(pass.transform_.tone_mapping_),
        pass.transform_.srgb_ ? 1.0f : 0.0f,
        pass.decode_srgb_ ? 1.0f : 0.0f);
    api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
}

/**
 * @brief Link an authored GLSL program on first use and execute its fullscreen pass.
 * @param frame Frame containing the read and write attachments.
 * @param pass Program, numeric parameters and auxiliary texture bindings.
 * @param offscreen Whether to draw into the headless target instead of a native surface.
 */
void GlesDevice::DrawShader(const Frame& frame, const ShaderPass& pass, bool offscreen) {
    const auto& shader = pass.options_->program_;
    auto        entry  = custom_programs_.find(shader.get());
    if (entry == custom_programs_.end()) {
        if (shader->Fragment().gles_.empty()) {
            throw std::invalid_argument("NXR custom post shader has no GLES fragment stage");
        }
        const auto&       vertex = shader->Vertex().gles_;
        GlesShaderProgram linked{shader};
        linked.name_ = Program(
            vertex.empty() ? glesCustomVertex : vertex.c_str(), shader->Fragment().gles_.c_str());
        try {
            api_.gl_use_program_(linked.name_);
            linked.controls_ = api_.gl_get_uniform_location_(linked.name_, "nxrParams[0]");
            constexpr std::array names{"tDiffuse", "tAux0", "tAux1", "tAux2"};
            for (unsigned unit = 0; unit < names.size(); ++unit) {
                const auto location = api_.gl_get_uniform_location_(linked.name_, names[unit]);
                if (location >= 0) {
                    api_.gl_uniform1i_(location, unit);
                    linked.auxiliary_mask_ |= 1u << unit;
                }
            }
            entry = custom_programs_.emplace(shader.get(), linked).first;
        } catch (...) {
            api_.gl_delete_program_(linked.name_);
            throw;
        }
    }
    /*
     * The primary framebuffer is bottom-up, while uploaded auxiliary maps use
     * top-down UVs. Flip on the GPU only when a live sampler needs the default.
     * A single scratch image serves every missing unit in this draw.
     */
    const unsigned active = entry->second.auxiliary_mask_ >> 1;
    for (unsigned index = 0; index < pass.options_->textures_.size(); ++index) {
        if (!(active & (1u << index)) || pass.options_->textures_[index]) {
            continue;
        }
        const auto& input = *attachments_[pass.source_];
        const auto  size  = input.size_;
        PrepareBackdrop(auxiliary_source_, size, input.hdr_, false);
        api_.gl_disable_(GL_SCISSOR_TEST);
        api_.gl_bind_framebuffer_(GL_READ_FRAMEBUFFER, input.framebuffer_);
        api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, auxiliary_source_.framebuffer_);
        api_.gl_blit_framebuffer_(
            0,
            0,
            size.width_,
            size.height_,
            0,
            size.height_,
            size.width_,
            0,
            GL_COLOR_BUFFER_BIT,
            GL_NEAREST);
        break;
    }
    BeginFullscreen(frame, pass.source_, pass.target_, offscreen, entry->second.name_);
    // Custom coverage may discard pixels or leave areas outside an authored vertex triangle.
    api_.gl_clear_color_(0, 0, 0, 0);
    api_.gl_clear_(GL_COLOR_BUFFER_BIT);
    for (unsigned index = 0; index < pass.options_->textures_.size(); ++index) {
        if (!(active & (1u << index))) {
            continue;
        }
        const auto& texture = pass.options_->textures_[index];
        api_.gl_active_texture_(GL_TEXTURE1 + index);
        api_.gl_bind_sampler_(1 + index, 0);
        api_.gl_bind_texture_(
            GL_TEXTURE_2D, texture ? GetTexture(texture) : auxiliary_source_.color_);
    }
    const auto controls = pass.Controls(frame.targets_[pass.source_].size_);
    api_.gl_uniform4fv_(entry->second.controls_, 8, controls.data());
    api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
}

/**
 * @brief Resolve opaque depth into the view's retained color target for inspection.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param pass Recorded pass configuration and resource references.
 */
void GlesDevice::PreviewDepth(const Frame& frame, const DepthPreviewPass& pass) {
    auto& target = Target(pass.target_, frame, false);
    // Avoid a GLES texture feedback loop while the depth texture is read as an input.
    api_.gl_framebuffer_texture2_d_(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, 0, 0);
    api_.gl_viewport_(0, 0, target.size_.width_, target.size_.height_);
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_disable_(GL_BLEND);
    api_.gl_bind_vertex_array_(vao_);
    api_.gl_use_program_(depth_preview_program_);
    api_.gl_uniform2f_(
        depth_clip_location_, pass.orthographic_ ? -1.0f : pass.near_plane_, pass.far_plane_);
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_texture_(GL_TEXTURE_2D, target.depth_texture_);
    api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
    api_.gl_framebuffer_texture2_d_(
        GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, target.depth_texture_, 0);
}

/**
 * @brief Bind one rectangle instance range and blend in list order.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param pass Recorded pass configuration and resource references.
 * @param offscreen Whether to use an offscreen render target.
 */
void GlesDevice::DrawCanvas(const Frame& frame, const CanvasPass& pass, bool offscreen) {
    // Extent used to map top-down view coordinates to GLES.
    const auto size = frame.targets_[pass.target_].size_;
    BindTarget(pass.target_, frame, offscreen, false);
    api_.gl_viewport_(0, 0, size.width_, size.height_);
    api_.gl_enable_(GL_SCISSOR_TEST);
    // Pixel scissor for this scene or rectangle batch.
    const auto& clip = pass.clip_;
    api_.gl_scissor_(clip.x_, size.height_ - clip.y_ - clip.height_, clip.width_, clip.height_);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_enable_(GL_BLEND);
    api_.gl_blend_func_(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    api_.gl_use_program_(canvas_program_);
    api_.gl_bind_vertex_array_(canvas_vao_);
    api_.gl_bind_buffer_(GL_ARRAY_BUFFER, canvas_buffer_);
    // Byte offset to the rectangle batch's first instance.
    const auto offset = pass.first_ * sizeof(CanvasInstance);
    api_.gl_vertex_attrib_pointer_(
        0,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(CanvasInstance),
        reinterpret_cast<const void*>(offset + offsetof(CanvasInstance, bounds_)));
    api_.gl_vertex_attrib_pointer_(
        1,
        4,
        GL_FLOAT,
        GL_FALSE,
        sizeof(CanvasInstance),
        reinterpret_cast<const void*>(offset + offsetof(CanvasInstance, color_)));
    api_.gl_draw_arrays_instanced_(GL_TRIANGLE_STRIP, 0, 4, static_cast<GLsizei>(pass.count_));
}

/**
 * @brief Sample the filtered target into its parent using premultiplied alpha.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param pass Recorded pass configuration and resource references.
 * @param offscreen Whether to use an offscreen render target.
 */
void GlesDevice::Composite(const Frame& frame, const CompositePass& pass, bool offscreen) {
    // Color image produced by the filtered subtree.
    const auto source = attachments_[pass.source_]->color_;
    // Extent used to map top-down view coordinates to GLES.
    const auto size = frame.targets_[pass.target_].size_;
    BindTarget(pass.target_, frame, offscreen, false);
    if (pass.clear_) {
        // The first clipped layer must initialize even the pixels outside its scissor.
        ClearBoundColor(*pass.clear_);
    }
    // Parent-relative destination rectangle of the filter pass.
    const auto& rect = pass.destination_;
    // GLES viewport origin measured from the bottom row.
    const int bottom = size.height_ - rect.y_ - rect.height_;
    api_.gl_viewport_(rect.x_, bottom, rect.width_, rect.height_);
    api_.gl_enable_(GL_SCISSOR_TEST);
    const auto& clip = pass.clip_;
    api_.gl_scissor_(clip.x_, size.height_ - clip.y_ - clip.height_, clip.width_, clip.height_);
    api_.gl_disable_(GL_DEPTH_TEST);
    api_.gl_enable_(GL_BLEND);
    api_.gl_blend_func_(GL_ONE, pass.accumulate_ ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    api_.gl_bind_vertex_array_(vao_);
    api_.gl_use_program_(composite_program_);
    /*
     * The GLES source texture advances upward in framebuffer coordinates.
     */
    api_.gl_uniform4f_(
        filter_location_,
        pass.grayscale_,
        pass.opacity_,
        pass.film_offset_[0],
        -pass.film_offset_[1]);
    // Fullscreen passes with two inputs may leave unit one active. The compositor samples unit
    // zero.
    api_.gl_active_texture_(GL_TEXTURE0);
    api_.gl_bind_sampler_(0, 0);
    api_.gl_bind_texture_(GL_TEXTURE_2D, source);
    api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
}

/**
 * @brief Clear the entire bound color attachment before clipped painting resumes.
 * @param color Straight-alpha clear value converted to premultiplied storage.
 */
void GlesDevice::ClearBoundColor(Color color) {
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    api_.gl_clear_color_(color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_);
    api_.gl_clear_(GL_COLOR_BUFFER_BIT);
}

/**
 * @brief Reestablish the renderer's GL state after external commands on the context.
 */
void GlesDevice::RestoreRendererState() {
    // Reapply owned state instead of querying the driver at the logical-context boundary.
    api_.gl_bind_vertex_array_(vao_);
    api_.gl_disable_(GL_SCISSOR_TEST);
    api_.gl_enable_(GL_DITHER);
    api_.gl_disable_(GL_CULL_FACE);
    api_.gl_disable_(GL_STENCIL_TEST);
    api_.gl_disable_(GL_RASTERIZER_DISCARD);
    api_.gl_disable_(GL_POLYGON_OFFSET_FILL);
    api_.gl_disable_(GL_SAMPLE_ALPHA_TO_COVERAGE);
    api_.gl_disable_(GL_SAMPLE_COVERAGE);
    api_.gl_front_face_(GL_CCW);
    api_.gl_depth_rangef_(0.0f, 1.0f);
    api_.gl_blend_equation_(GL_FUNC_ADD);
    api_.gl_color_mask_(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    api_.gl_depth_mask_(GL_TRUE);
    api_.gl_bind_buffer_(GL_PIXEL_PACK_BUFFER, 0);
    api_.gl_bind_buffer_(GL_PIXEL_UNPACK_BUFFER, 0);
    api_.gl_pixel_storei_(GL_PACK_ALIGNMENT, 1);
    api_.gl_pixel_storei_(GL_UNPACK_ALIGNMENT, 1);
    api_.gl_pixel_storei_(GL_PACK_ROW_LENGTH, 0);
    api_.gl_pixel_storei_(GL_PACK_SKIP_ROWS, 0);
    api_.gl_pixel_storei_(GL_PACK_SKIP_PIXELS, 0);
    api_.gl_pixel_storei_(GL_UNPACK_ROW_LENGTH, 0);
    api_.gl_pixel_storei_(GL_UNPACK_SKIP_ROWS, 0);
    api_.gl_pixel_storei_(GL_UNPACK_SKIP_PIXELS, 0);
    api_.gl_pixel_storei_(GL_UNPACK_IMAGE_HEIGHT, 0);
    api_.gl_pixel_storei_(GL_UNPACK_SKIP_IMAGES, 0);
    // Skia may change sampled image and sampler bindings. Rebind the shared context's texture state
    // for NXR.
    for (unsigned unit = 0; unit <= kInstanceTextureUnit; ++unit) {
        api_.gl_bind_sampler_(unit, 0);
    }
    api_.gl_active_texture_(GL_TEXTURE11);
    api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
    api_.gl_active_texture_(GL_TEXTURE12);
    api_.gl_bind_texture_(GL_TEXTURE_2D, shadow_texture_);
    api_.gl_bind_sampler_(12, shadow_depth_sampler_);
    api_.gl_active_texture_(GL_TEXTURE13);
    api_.gl_bind_texture_(GL_TEXTURE_2D, white_);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 1, palette_buffers_.front());
    uploaded_palette_ = nullptr;
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 2, shadow_buffer_);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 3, morph_buffer_);
    api_.gl_bind_buffer_base_(GL_UNIFORM_BUFFER, 4, dfg_buffer_);
    // Skia uses the same physical context and can replace these block bindings.
    for (GLuint index = 0; index < area_table_buffers_.size(); ++index) {
        api_.gl_bind_buffer_base_(
            GL_UNIFORM_BUFFER, kAreaTableBinding + index, area_table_buffers_[index]);
    }
    api_.gl_active_texture_(GL_TEXTURE0);
    state_dirty_ = false;
}

#if defined(NXR_RENDER_HAS_SKIA)

/**
 * @brief Paint the frame's Skia layers on this device's current physical EGL context.
 * @param frame Recorded frame and the resources referenced by its passes.
 */
void GlesDevice::DrawSkiaLayers(const Frame& frame) {
    if (!skia_interface_) {
        throw std::logic_error(
            "SkiaView needs Ganesh with GLES support for the active EGL provider");
    }
    // Allocate all shared FBOs before yielding state ownership to Skia.
    api_.gl_active_texture_(GL_TEXTURE0);
    for (const auto& pass : frame.skia_) {
        static_cast<void>(Target(pass.target_, frame, false));
    }

    /*
     * One handoff covers every SkiaView in this batch. Each paints into its own shared FBO.
     * If a painter throws, the dirty flag survives until the next renderer submission.
     */
    InvalidateState();
    if (!skia_) {
        skia_ = CreateGlesSkiaContext(skia_interface_);
    }
    skia_->resetContext();
    for (const auto& pass : frame.skia_) {
        PaintGlesSkia(*skia_, *attachments_[pass.target_], pass);
    }
    if (!skia_->submit()) {
        throw std::runtime_error("Submitting Skia GLES layers failed");
    }
    RestoreRendererState();
}
#endif

/**
 * @brief Upload the canvas stream once and execute planned passes on the same real context.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param offscreen Whether to use an offscreen render target.
 * @param hostOutput Terminal conversion that can write the caller's texture directly.
 */
void GlesDevice::Execute(const Frame& frame, bool offscreen, const OutputPass* hostOutput) {
    try {
        if (borrowed_ || state_dirty_) {
            /*
             * A borrowed stream can contain unannounced host commands. Privately owned devices
             * reapply their baseline only after an explicit or internal handoff.
             */
            RestoreRendererState();
        }

        // Pointer identities are valid only while the current frame retains its snapshots.
        palette_writes_         = 0;
        uploaded_palette_       = nullptr;
        uploaded_morph_         = nullptr;
        instance_batch_         = 0;
        instance_texture_batch_ = 0;
        instance_storage_idle_.reset();
        sampled_instance_batches_.clear();
        bool drawsAmbient = false;
        for (const auto& operation : frame.passes_) {
            const auto* draw = std::get_if<DrawPass>(&operation);
            if (!draw || !draw->screen_lighting_) {
                continue;
            }
            if (!half_float_renderable_) {
                throw std::logic_error(
                    "GLES screen-space lighting requires renderable half-float color");
            }
            drawsAmbient = true;
        }
        // Compose-only submissions must keep the scratch used by a separate View update.
        if (drawsAmbient) {
            ambient_.BeginFrame();
        }
        volumes_.Collect(api_);
        if (volume_projection_.owner_.expired() && volume_projection_.target_.color_) {
            Destroy(volume_projection_.target_);
            volume_projection_ = {};
        }
        std::erase_if(custom_programs_, [&](const auto& entry) {
            if (!entry.second.owner_.expired()) {
                return false;
            }
            api_.gl_delete_program_(entry.second.name_);
            return true;
        });
        const auto collectBuffers = [&](auto& cache) {
            std::erase_if(cache, [&](const auto& entry) {
                if (!entry.first.expired()) {
                    return false;
                }
                api_.gl_delete_buffers_(1, &entry.second);
                return true;
            });
        };
        collectBuffers(buffers_);
        collectBuffers(line_endpoints_);
        collectBuffers(shadow_indices_);
        std::erase_if(wireframes_, [&](const auto& entry) {
            if (!entry.first.expired()) {
                return false;
            }
            api_.gl_delete_buffers_(1, &entry.second.first);
            return true;
        });
        material_data_.Collect();
        std::erase_if(textures_, [&](const auto& entry) {
            if (!entry.first.expired()) {
                return false;
            }
            api_.gl_delete_textures_(1, &entry.second);
            return true;
        });
        std::erase_if(lookups_, [&](const auto& entry) {
            if (!entry.first.expired()) {
                return false;
            }
            api_.gl_delete_textures_(1, &entry.second);
            return true;
        });
        const auto retiredMorphs = std::erase_if(morph_textures_, [&](const auto& entry) {
            if (!entry.first.expired()) {
                return false;
            }
            api_.gl_delete_textures_(1, &entry.second);
            return true;
        });
        if (retiredMorphs) {
            /*
             * Deleting a bound displacement texture clears the GL binding. A zero-weight
             * draw can still have a live vertex sampler, so restore a complete texture
             * until the next animated draw binds its own displacement data.
             */
            api_.gl_active_texture_(GL_TEXTURE13);
            api_.gl_bind_texture_(GL_TEXTURE_2D, white_);
        }
        // Retire excess transient targets after a smaller plan while keeping separately retained
        // view images.
        for (auto i = frame.targets_.size(); i < targets_.size(); ++i) {
            Destroy(targets_[i]);
        }
        targets_.resize(frame.targets_.size());
        // Weak ownership lets destroyed views release their FBOs without touching images retained
        // by live siblings.
        for (auto it = retained_targets_.begin(); it != retained_targets_.end();) {
            if (it->first.expired()) {
                Destroy(it->second);
                it = retained_targets_.erase(it);
            } else {
                ++it;
            }
        }
        attachments_.resize(frame.targets_.size());
        for (std::size_t index = 0; index < frame.targets_.size(); ++index) {
            const auto& image   = frame.targets_[index].image_;
            attachments_[index] = image ? &retained_targets_[image] : &targets_[index];
        }
        if (!frame.skia_.empty()) {
#if defined(NXR_RENDER_HAS_SKIA)
            DrawSkiaLayers(frame);
#else
            throw std::logic_error("SkiaView requires a Skia-enabled renderer build");
#endif
        }
        if (!frame.canvas_.empty()) {
            api_.gl_bind_buffer_(GL_ARRAY_BUFFER, canvas_buffer_);
            api_.gl_buffer_data_(
                GL_ARRAY_BUFFER,
                std::span{frame.canvas_}.size_bytes(),
                frame.canvas_.data(),
                GL_STREAM_DRAW);
        }
        api_.gl_bind_vertex_array_(vao_);
        api_.gl_active_texture_(GL_TEXTURE0);
        api_.gl_disable_(GL_CULL_FACE);
        api_.gl_cull_face_(GL_BACK);
        api_.gl_disable_(GL_STENCIL_TEST);
        // Establish an unbiased raster state after sharing the context with Skia.
        api_.gl_disable_(GL_POLYGON_OFFSET_FILL);
        api_.gl_blend_equation_(GL_FUNC_ADD);
        // Track the atlas contents only for the current ordered command stream.
        const ShadowPlan* residentShadow = nullptr;
        for (const auto& pass : frame.passes_) {
            if (const auto* clear = std::get_if<ClearPass>(&pass)) {
                BindTarget(clear->target_, frame, offscreen, false);
                ClearBoundColor(clear->color_);
            } else if (const auto* drawPass = std::get_if<DrawPass>(&pass)) {
                Draw(frame, *drawPass, offscreen, residentShadow);
            } else if (const auto* canvasPass = std::get_if<CanvasPass>(&pass)) {
                DrawCanvas(frame, *canvasPass, offscreen);
            } else if (const auto* depth = std::get_if<DepthPreviewPass>(&pass)) {
                PreviewDepth(frame, *depth);
            } else if (const auto* copy = std::get_if<CopyColorPass>(&pass)) {
                const auto extent = frame.targets_[copy->source_].size_;
                const auto target = frame.targets_[copy->target_].size_;
                const auto left   = copy->destination_x_;
                const auto bottom = target.height_ - copy->destination_y_ - extent.height_;

                /*
                 * The plan addresses tiles from the top left. Convert only their
                 * placement to GL coordinates, keeping the source rows in native order.
                 */
                BindTarget(copy->target_, frame, offscreen, false);
                api_.gl_bind_framebuffer_(
                    GL_READ_FRAMEBUFFER, attachments_[copy->source_]->framebuffer_);
                api_.gl_disable_(GL_SCISSOR_TEST);
                api_.gl_blit_framebuffer_(
                    0,
                    0,
                    extent.width_,
                    extent.height_,
                    left,
                    bottom,
                    left + extent.width_,
                    bottom + extent.height_,
                    GL_COLOR_BUFFER_BIT,
                    GL_NEAREST);
            } else if (const auto* conversion = std::get_if<OutputPass>(&pass)) {
                DrawOutput(
                    frame,
                    *conversion,
                    offscreen,
                    conversion == hostOutput ? host_framebuffer_ : 0);
            } else if (const auto* bokeh = std::get_if<BokehPass>(&pass)) {
                if (!bokeh_program_) {
                    bokeh_program_    = Program(glesCompositeVertex, glesBokehFragment);
                    bokeh_lens_       = api_.gl_get_uniform_location_(bokeh_program_, "lens");
                    bokeh_projection_ = api_.gl_get_uniform_location_(bokeh_program_, "projection");
                    api_.gl_use_program_(bokeh_program_);
                    api_.gl_uniform1i_(api_.gl_get_uniform_location_(bokeh_program_, "image"), 0);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(bokeh_program_, "depthImage"), 1);
                }
                BeginFullscreen(frame, bokeh->source_, bokeh->target_, offscreen, bokeh_program_);
                // The native depth texture uses nearest filtering and sits on a different FBO.
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[bokeh->depth_]->depth_texture_);
                const auto controls = bokeh->Controls(frame.targets_[bokeh->source_].size_);
                api_.gl_uniform4f_(bokeh_lens_, controls[0], controls[1], controls[2], controls[3]);
                api_.gl_uniform4f_(
                    bokeh_projection_, controls[4], controls[5], controls[6], controls[7]);
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* occlusion = std::get_if<OcclusionPass>(&pass)) {
                if (!occlusion_program_) {
                    occlusion_program_ =
                        Program(glesCompositeVertex, GlesOcclusionSource().c_str());
                    external_guide_ =
                        api_.gl_get_uniform_location_(occlusion_program_, "externalGuide");
                    occlusion_controls_ =
                        api_.gl_get_uniform_location_(occlusion_program_, "parameters[0]");
                    api_.gl_use_program_(occlusion_program_);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(occlusion_program_, "sourceImage"), 0);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(occlusion_program_, "depthImage"), 1);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(occlusion_program_, "normalImage"), 2);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(occlusion_program_, "selectionImage"), 3);
                }
                /*
                 * Upload before BeginFullscreen restores texture unit zero for the pass source.
                 */
                const bool external  = bool(occlusion->external_depth_);
                const auto normals   = occlusion->normals_.value_or(occlusion->depth_);
                const auto depthMap  = external ? GetTexture(occlusion->external_depth_)
                                                : attachments_[occlusion->depth_]->depth_texture_;
                const auto normalMap = external ? GetTexture(occlusion->external_normals_)
                                                : attachments_[normals]->color_;
                BeginFullscreen(
                    frame, occlusion->source_, occlusion->target_, offscreen, occlusion_program_);
                api_.gl_uniform1i_(external_guide_, external);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, depthMap);
                api_.gl_active_texture_(GL_TEXTURE2);
                api_.gl_bind_sampler_(2, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, normalMap);
                api_.gl_active_texture_(GL_TEXTURE3);
                api_.gl_bind_sampler_(3, 0);
                api_.gl_bind_texture_(
                    GL_TEXTURE_2D,
                    occlusion->selection_ ? attachments_[*occlusion->selection_]->color_
                                          : normalMap);
                api_.gl_uniform4fv_(
                    occlusion_controls_,
                    occlusion->controls_.size() / 4,
                    occlusion->controls_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* outline = std::get_if<OutlinePass>(&pass)) {
                if (!outline_program_) {
                    outline_program_ = Program(glesCompositeVertex, glesOutline);
                    outline_controls_ =
                        api_.gl_get_uniform_location_(outline_program_, "controls[0]");
                    api_.gl_use_program_(outline_program_);
                    constexpr std::array kBindings{
                        "image0", "image1", "image2", "image3", "image4"};
                    for (unsigned unit = 0; unit < kBindings.size(); ++unit) {
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(outline_program_, kBindings[unit]), unit);
                    }
                }
                const auto pattern = outline->pattern_ ? GetTexture(outline->pattern_) : 0;
                BeginFullscreen(
                    frame, outline->inputs_[0], outline->target_, offscreen, outline_program_);
                const bool sobel = outline->stage_ == OutlinePass::Stage::SOBEL;
                if (sobel) {
                    // This stage writes premultiplied coverage over resolved beauty in place.
                    api_.gl_enable_(GL_BLEND);
                    api_.gl_blend_equation_(GL_FUNC_ADD);
                    api_.gl_blend_func_(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
                }
                const bool mask = outline->stage_ == OutlinePass::Stage::MASK;
                for (unsigned unit = 0; unit < outline->inputs_.size(); ++unit) {
                    const auto& input = *attachments_[outline->inputs_[unit]];
                    // Only the mask writer samples native depth. All color stages use linear
                    // images.
                    const auto texture = unit == 4 && pattern ? pattern
                                         : mask && unit < 2   ? input.depth_texture_
                                                              : input.color_;
                    api_.gl_active_texture_(GL_TEXTURE0 + unit);
                    api_.gl_bind_sampler_(unit, 0);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, texture);
                }
                api_.gl_uniform4fv_(outline_controls_, 3, outline->controls_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
                if (sobel) {
                    api_.gl_disable_(GL_BLEND);
                }
            } else if (const auto* pixel = std::get_if<RenderPixelatedPass>(&pass)) {
                if (!pixelated_program_) {
                    pixelated_program_ = Program(glesCompositeVertex, glesRenderPixelated);
                    pixelated_controls_ =
                        api_.gl_get_uniform_location_(pixelated_program_, "controls");
                    api_.gl_use_program_(pixelated_program_);
                    constexpr std::array kBindings{"beauty", "depths", "normals"};
                    for (std::size_t unit = 0; unit < kBindings.size(); ++unit) {
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(pixelated_program_, kBindings[unit]),
                            static_cast<GLint>(unit));
                    }
                }
                BeginFullscreen(
                    frame, pixel->source_, pixel->target_, offscreen, pixelated_program_);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[pixel->source_]->depth_texture_);
                api_.gl_active_texture_(GL_TEXTURE2);
                api_.gl_bind_sampler_(2, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[pixel->normals_]->color_);
                api_.gl_uniform4fv_(pixelated_controls_, 1, pixel->controls_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* mix = std::get_if<TransitionPass>(&pass)) {
                if (!transition_program_) {
                    transition_program_ = Program(glesCompositeVertex, glesTransition);
                    transition_controls_ =
                        api_.gl_get_uniform_location_(transition_program_, "controls");
                    api_.gl_use_program_(transition_program_);
                    constexpr std::array kBindings{"fromImage", "toImage", "maskImage"};
                    for (std::size_t unit = 0; unit < kBindings.size(); ++unit) {
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(transition_program_, kBindings[unit]),
                            static_cast<GLint>(unit));
                    }
                }
                BeginFullscreen(frame, mix->source_, mix->target_, offscreen, transition_program_);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[mix->to_]->color_);
                // The shader still declares a mask during crossfades, so bind a complete sampler.
                api_.gl_active_texture_(GL_TEXTURE2);
                api_.gl_bind_sampler_(2, 0);
                const auto mask = mix->coverage_ ? attachments_[*mix->coverage_]->color_
                                  : mix->mask_   ? GetTexture(mix->mask_)
                                                 : white_;
                api_.gl_bind_texture_(GL_TEXTURE_2D, mask);
                api_.gl_uniform4fv_(transition_controls_, 1, mix->controls_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* lut = std::get_if<LutPass>(&pass)) {
                if (!lut_program_) {
                    lut_program_ = Program(glesCompositeVertex, glesLutFragment);
                    lut_minimum_ = api_.gl_get_uniform_location_(lut_program_, "minimumIntensity");
                    lut_domain_  = api_.gl_get_uniform_location_(lut_program_, "domainSize");
                    api_.gl_use_program_(lut_program_);
                    api_.gl_uniform1i_(api_.gl_get_uniform_location_(lut_program_, "image"), 0);
                    api_.gl_uniform1i_(api_.gl_get_uniform_location_(lut_program_, "lookup"), 1);
                }
                BeginFullscreen(frame, lut->source_, lut->target_, offscreen, lut_program_);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_3D, GetLookup(lut->lookup_));
                const auto controls = lut->Controls();
                api_.gl_uniform4fv_(lut_minimum_, 1, controls.data());
                api_.gl_uniform4fv_(lut_domain_, 1, controls.data() + 4);
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* smaa = std::get_if<SmaaWeightsPass>(&pass)) {
                if (!smaa_weights_program_) {
                    smaa_weights_program_ = Program(glesCompositeVertex, glesSmaaWeights);
                    smaa_pixel_step_ =
                        api_.gl_get_uniform_location_(smaa_weights_program_, "pixelStep");
                    api_.gl_use_program_(smaa_weights_program_);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(smaa_weights_program_, "edges"), 0);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(smaa_weights_program_, "atlas"), 1);
                }
                BeginFullscreen(
                    frame, smaa->source_, smaa->target_, offscreen, smaa_weights_program_);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, GetTexture(SmaaLookupTexture()));
                const auto extent = frame.targets_[smaa->source_].size_;
                api_.gl_uniform2f_(smaa_pixel_step_, 1.0f / extent.width_, 1.0f / extent.height_);
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* bloom = std::get_if<UnrealBloomCompositePass>(&pass)) {
                if (!unreal_bloom_program_) {
                    unreal_bloom_program_ = Program(glesCompositeVertex, glesUnrealBloomComposite);
                    unreal_bloom_gains_ =
                        api_.gl_get_uniform_location_(unreal_bloom_program_, "gains[0]");
                    api_.gl_use_program_(unreal_bloom_program_);
                    for (unsigned i = 0; i < bloom->levels_.size(); ++i) {
                        const auto entry = "bloomLevels[" + std::to_string(i) + "]";
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(unreal_bloom_program_, entry.c_str()), i);
                    }
                }
                BeginFullscreen(
                    frame,
                    bloom->levels_.front(),
                    bloom->target_,
                    offscreen,
                    unreal_bloom_program_);
                // The first input was bound by BeginFullscreen. Use the target's linear sampler for
                // each remaining mip, independent of material samplers previously bound to the
                // unit.
                for (unsigned i = 1; i < bloom->levels_.size(); ++i) {
                    api_.gl_active_texture_(GL_TEXTURE0 + i);
                    api_.gl_bind_sampler_(i, 0);
                    api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[bloom->levels_[i]]->color_);
                }
                api_.gl_uniform4fv_(
                    unreal_bloom_gains_,
                    static_cast<GLsizei>(bloom->levels_.size()),
                    bloom->gains_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* atlas = std::get_if<HalftoneAtlasPass>(&pass)) {
                if (!halftone_atlas_program_) {
                    // Share shape and sampling functions with the resolve at shader compile time.
                    std::string shader(glesHalftone);
                    shader.insert(shader.find('\n') + 1, "#define NXR_RENDER_HALFTONE_ATLAS\n");
                    halftone_atlas_program_ = Program(glesCompositeVertex, shader.c_str());
                    halftone_atlas_controls_ =
                        api_.gl_get_uniform_location_(halftone_atlas_program_, "parameters[0]");
                }
                BeginFullscreen(
                    frame, atlas->source_, atlas->target_, offscreen, halftone_atlas_program_);
                api_.gl_uniform4fv_(halftone_atlas_controls_, 7, atlas->controls_.data());
                // Every channel encodes exact bytes. Dither belongs to final image writes only.
                const bool dither = api_.gl_is_enabled_(GL_DITHER) == GL_TRUE;
                if (dither) {
                    api_.gl_disable_(GL_DITHER);
                }
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
                if (dither) {
                    api_.gl_enable_(GL_DITHER);
                }
            } else if (const auto* halftone = std::get_if<HalftonePass>(&pass)) {
                // Separate programs keep the more complex sampling out of other color shaders.
                if (!halftone_program_) {
                    halftone_program_ = Program(glesCompositeVertex, glesHalftone);
                    halftone_controls_ =
                        api_.gl_get_uniform_location_(halftone_program_, "parameters[0]");
                    api_.gl_use_program_(halftone_program_);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(halftone_program_, "image"), 0);
                    api_.gl_uniform1i_(
                        api_.gl_get_uniform_location_(halftone_program_, "atlas"), 1);
                }
                BeginFullscreen(
                    frame, halftone->source_, halftone->target_, offscreen, halftone_program_);
                // Keep the second binding complete even when direct filtering omits its reads.
                const auto atlas = halftone->atlas_.value_or(halftone->source_);
                api_.gl_active_texture_(GL_TEXTURE1);
                api_.gl_bind_sampler_(1, 0);
                api_.gl_bind_texture_(GL_TEXTURE_2D, attachments_[atlas]->color_);
                api_.gl_uniform4fv_(halftone_controls_, 7, halftone->controls_.data());
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else if (const auto* custom = std::get_if<ShaderPass>(&pass)) {
                DrawShader(frame, *custom, offscreen);
            } else if (const auto* effect = std::get_if<PostProcessPass>(&pass)) {
                const auto extent = frame.targets_[effect->source_].size_;
                if (effect->effect_.kind_ == PostEffect::FXAA) {
                    if (!fxaa_program_) {
                        fxaa_program_ = Program(glesCompositeVertex, glesFxaaFragment);
                        fxaa_pixel_size_ =
                            api_.gl_get_uniform_location_(fxaa_program_, "pixelSize");
                        api_.gl_use_program_(fxaa_program_);
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(fxaa_program_, "image"), 0);
                    }
                    BeginFullscreen(
                        frame, effect->source_, effect->target_, offscreen, fxaa_program_);
                    api_.gl_uniform2f_(
                        fxaa_pixel_size_, 1.0f / extent.width_, 1.0f / extent.height_);
                } else {
                    if (!color_effects_program_) {
                        color_effects_program_ = Program(glesCompositeVertex, glesColorEffects);
                        color_effects_info_ =
                            api_.gl_get_uniform_location_(color_effects_program_, "imageInfo");
                        color_effects_controls_ =
                            api_.gl_get_uniform_location_(color_effects_program_, "controls");
                        api_.gl_use_program_(color_effects_program_);
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(color_effects_program_, "image"), 0);
                        api_.gl_uniform1i_(
                            api_.gl_get_uniform_location_(color_effects_program_, "overlayImage"),
                            1);
                    }
                    BeginFullscreen(
                        frame, effect->source_, effect->target_, offscreen, color_effects_program_);
                    // Clear any sampler left by a 3D draw. The bound image carries its own sampler
                    // parameters, whether it is an uploaded texture or a render attachment.
                    const auto& texture = effect->EffectTexture();
                    const auto  overlay = effect->overlay_.value_or(effect->source_);
                    api_.gl_active_texture_(GL_TEXTURE1);
                    api_.gl_bind_sampler_(1, 0);
                    api_.gl_bind_texture_(
                        GL_TEXTURE_2D,
                        texture ? GetTexture(texture) : attachments_[overlay]->color_);
                    const auto c = ColorEffectControls(*effect, extent);
                    api_.gl_uniform4f_(color_effects_info_, c[0], c[1], c[2], c[3]);
                    api_.gl_uniform4f_(color_effects_controls_, c[4], c[5], c[6], c[7]);
                }
                api_.gl_draw_arrays_(GL_TRIANGLES, 0, 3);
            } else {
                Composite(frame, std::get<CompositePass>(pass), offscreen);
            }
        }
        if (!offscreen && frame.output_target_ != 0) {
            // EGL owns the default framebuffer's format and sample count. Read the resolved
            // scene as a texture to present it on any window configuration.
            DrawOutput(frame, OutputPass{frame.output_target_, 0, {}}, false);
        }
        if (drawsAmbient) {
            ambient_.EndFrame();
        }
        // Publish one completion point after the last read of any retained instance allocation.
        // Reading unchanged data also extends its lifetime into this submission.
        if (instance_batch_ || instance_texture_batch_) {
            if (instance_fence_) {
                api_.gl_delete_sync_(instance_fence_);
            }
            instance_fence_ = api_.gl_fence_sync_(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
        }
        TrimLitPrograms(forward_pipeline_capacity_);
        if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
            throw std::runtime_error(
                "Executing GLES frame failed (GL error " + std::to_string(error) + ")");
        }
    } catch (...) {
        // A failed command stream can leave the retained depth or instance buffers incomplete.
        InvalidateState();
        TrimLitPrograms(forward_pipeline_capacity_);
        shadow_depth_cache_.Invalidate();
        for (auto& block : instance_blocks_) {
            block.published_ = 0;
        }
        for (auto& block : instance_textures_) {
            block.published_ = 0;
        }
        throw;
    }
}

/**
 * @brief Drop surplus forward programs after the frame has finished issuing GL calls.
 * @param keep Maximum number of recent variants to retain.
 */
void GlesDevice::TrimLitPrograms(std::size_t keep) noexcept {
    if (lit_programs_.Size() <= keep) {
        return;
    }

    // Unbind the active name so its deletion is accepted immediately. GL keeps pending work valid.
    api_.gl_use_program_(0);
    lit_programs_.Trim(keep, [this](const auto& program) {
        if (program && program->name_) {
            api_.gl_delete_program_(program->name_);
        }
    });
}

/**
 * @brief Render to the window drawable and perform its single buffer swap.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return Whether the frame was rendered or could not be submitted.
 */
PresentResult GlesDevice::Present(const Frame& frame) {
#if defined(NXR_RENDER_GLES_EAGL)
    if (!eagl_.Prepare(frame.targets_.front().size_)) {
        return {FrameStatus::SKIPPED};
    }
    presentation_framebuffer_ = eagl_.Framebuffer();
#else
    const auto binding = BindSurface(window_);
    if (LostWindow(binding)) {
        return {FrameStatus::SURFACE_LOST};
    }
    if (binding != EGL_SUCCESS) {
        throw EglError(binding, "Binding the GLES window");
    }
#endif
    const bool measured = timer_ && timer_->Begin(api_);
    try {
        Execute(frame, false);
    } catch (...) {
        if (measured) {
            timer_->End(false);
        }
        throw;
    }
    if (measured) {
        timer_->End(true);
    }
#if defined(NXR_RENDER_GLES_EAGL)
    if (!eagl_.Present()) {
        shadow_depth_cache_.Invalidate();
        return {FrameStatus::SURFACE_LOST, true};
    }
#else
    if (!api_.egl_swap_buffers_(display_, window_)) {
        // The swap can surface a context failure after GL reports successful command encoding.
        const auto code = api_.egl_get_error_();
        shadow_depth_cache_.Invalidate();
        if (LostWindow(code)) {
            return {FrameStatus::SURFACE_LOST, true};
        }
        throw EglError(code, "Presenting the GLES window");
    }
#endif
    return {FrameStatus::RENDERED};
}

/**
 * @brief Consumes the completed GPU timing samples and retains unresolved query results.
 * @return A batch of completed timing samples, removing them from the device.
 */
std::vector<float> GlesDevice::TakeGpuFrameTimes() {
    if (!timer_) {
        return {};
    }
    RequireCurrent();
    return timer_->Take(api_);
}

/**
 * @brief Paint retained attachments on the shared EGL context without swapping buffers.
 * @param frame Recorded frame and the resources referenced by its passes.
 */
void GlesDevice::Update(const Frame& frame) {
    RequireCurrent();
    Execute(frame, true);
}

/**
 * @brief Publish the completed frame into a host texture on the same GLES context.
 * @param frame Recorded View and composition passes.
 * @param target Host texture name and physical extent.
 */
void GlesDevice::RenderToTexture(const Frame& frame, const HostTexture& target) {
    RequireCurrent();

    /*
     * Check the opaque handle before narrowing it to a native GLES name.
     */
    const auto texture = static_cast<GLuint>(target.handle_);
    if (texture != target.handle_ || !api_.gl_is_texture_(texture)) {
        throw std::invalid_argument("Invalid host GLES texture name");
    }
    if (!host_framebuffer_) {
        api_.gl_gen_framebuffers_(1, &host_framebuffer_);
    }
    api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, host_framebuffer_);
    api_.gl_framebuffer_texture2_d_(
        GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
    const auto status = api_.gl_check_framebuffer_status_(GL_DRAW_FRAMEBUFFER);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        /*
         * Rejected targets must also release their native texture reference.
         */
        api_.gl_framebuffer_texture2_d_(
            GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        static_cast<void>(api_.gl_get_error_());
        throw std::invalid_argument("Host GLES texture must be a complete, renderable 2D image");
    }

    /*
     * A terminal display conversion writes every pixel. Send it directly to the host when
     * the planner designated slot zero as the final output. Retained views and any other
     * final pass still need their own backing and are copied after rendering.
     */
    const auto* last =
        frame.passes_.empty() ? nullptr : std::get_if<OutputPass>(&frame.passes_.back());
    const auto* direct = last && last->target_ == 0 && frame.output_target_ == 0 ? last : nullptr;
    try {
        Execute(frame, true, direct);
    } catch (...) {
        if (IsCurrent()) {
            api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, host_framebuffer_);
            api_.gl_framebuffer_texture2_d_(
                GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
        }
        throw;
    }
    api_.gl_bind_framebuffer_(GL_DRAW_FRAMEBUFFER, host_framebuffer_);
    if (!direct) {
        api_.gl_bind_framebuffer_(
            GL_READ_FRAMEBUFFER, attachments_[frame.output_target_]->framebuffer_);
        api_.gl_disable_(GL_SCISSOR_TEST);
        const auto [width, height] = target.size_;
        api_.gl_blit_framebuffer_(
            0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    api_.gl_framebuffer_texture2_d_(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, 0, 0);
    if (api_.gl_get_error_() != GL_NO_ERROR) {
        throw std::runtime_error("Writing the host GLES texture failed");
    }
}

/**
 * @brief Draw the same offscreen target as readback and synchronize its completion.
 * @param frame Recorded passes including the final color output.
 * @param profile Optional timing of the context bind, driver commands and completion.
 */
void GlesDevice::RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) {
    auto phase = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};

    /*
     * Offscreen work binds its own FBO. Keep the current window drawable to avoid an EGL switch.
     */
    RequireCurrent();
    if (profile) {
        profile->prepare_ms_ = OffscreenCompletionProfile::Lap(phase);
    }
    const bool measured = profile && BeginOffscreenGpuTiming();
    try {
        Execute(frame, true);
    } catch (...) {
        if (measured) {
            readback_timer_->End(false);
        }
        throw;
    }
    if (measured) {
        readback_timer_->End(true);
    }
    if (profile) {
        // GLES feeds work to the driver as it runs commands and has no separate submission call.
        profile->encode_ms_ = OffscreenCompletionProfile::Lap(phase);
        profile->submit_ms_ = 0;
    }
    api_.gl_finish_();
    if (profile) {
        profile->wait_ms_       = ReadbackProfile::Elapsed(phase);
        profile->gpu_render_ms_ = measured ? readback_timer_->TakeSingle(api_) : std::nullopt;
    }
}

/**
 * @brief Reserve an offscreen timer lazily without altering the presentation sample history.
 * @return True when a new timestamp interval was started.
 */
bool GlesDevice::BeginOffscreenGpuTiming() {
    if (timer_ && !readback_timer_) {
        auto timer = std::make_unique<GlesFrameTimer>();
        if (timer->Initialize(api_)) {
            readback_timer_ = std::move(timer);
        }
    }
    return readback_timer_ && readback_timer_->Begin(api_);
}

/**
 * @brief Render without a window and convert GLES bottom-up pixels to top-down storage.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param profile Optional CPU timings and a GPU query ending before pixel readback.
 * @return Owning image containing the requested pixels.
 */
Image GlesDevice::Readback(const Frame& frame, ReadbackProfile* profile) {
    const auto start =
        profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};

    /*
     * Offscreen work binds its own FBO. Keep the current window drawable to avoid an EGL switch.
     */
    RequireCurrent();
    const bool measured = profile && BeginOffscreenGpuTiming();
    try {
        Execute(frame, true);
    } catch (...) {
        if (measured) {
            readback_timer_->End(false);
        }
        throw;
    }
    if (measured) {
        readback_timer_->End(true);
    }
    const auto submitted = profile ? ReadbackProfile::Clock::now() : start;
    api_.gl_bind_framebuffer_(GL_FRAMEBUFFER, attachments_[frame.output_target_]->framebuffer_);
    // Extent of the final readback image.
    const auto size = frame.OutputSize();
    // Number of tightly packed RGBA bytes per row.
    const auto rowBytes = static_cast<std::size_t>(size.width_) * 4;
    // Image initialized to receive a synchronous framebuffer read.
    Image result{size, std::vector<std::uint8_t>(rowBytes * size.height_)};
    api_.gl_pixel_storei_(GL_PACK_ALIGNMENT, 1);
    /*
     * Let ANGLE fold row order into the driver copy. This extension token
     * may be absent from native GLES headers. Restore pixel-store state
     * before checking errors so subsequent host transfers keep their order.
     */
    constexpr GLenum kPackReverseRowOrderAngle = 0x93A4;
    if (reverse_readback_) {
        api_.gl_pixel_storei_(kPackReverseRowOrderAngle, GL_TRUE);
    }
    api_.gl_read_pixels_(
        0, 0, size.width_, size.height_, GL_RGBA, GL_UNSIGNED_BYTE, result.pixels_.data());
    if (reverse_readback_) {
        api_.gl_pixel_storei_(kPackReverseRowOrderAngle, GL_FALSE);
    }
    if (const auto error = api_.gl_get_error_(); error != GL_NO_ERROR) {
        throw std::runtime_error(
            "Reading the GLES framebuffer failed (GL error " + std::to_string(error) + ")");
    }
    /*
     * A native GLES driver without the pack extension returns bottom-up rows.
     */
    const int pairs = reverse_readback_ ? 0 : size.height_ / 2;
    for (int row = 0; row < pairs; ++row) {
        // First row in the pair swapped for a top-down image.
        const auto top = result.pixels_.begin() + row * rowBytes;
        // Opposite row in the pair.
        const auto bottom = result.pixels_.begin() + (size.height_ - 1 - row) * rowBytes;
        std::swap_ranges(top, top + rowBytes, bottom);
    }
    if (profile) {
        profile->encode_ms_ = std::chrono::duration<double, std::milli>(submitted - start).count();
        profile->complete_ms_ = ReadbackProfile::Elapsed(submitted);
        profile->gpu_render_ms_.reset();
        if (measured) {
            // The read synchronized the context. Poll only ready timestamps and reject disjoints.
            profile->gpu_render_ms_ = readback_timer_->TakeSingle(api_);
        }
    }
    return result;
}

}  // namespace

/**
 * @brief Keep the device under RAII ownership during initialization.
 * @param options Options controlling the requested operation.
 * @return The owned graphics backend device, or null if initialization failed.
 */
std::unique_ptr<Device> MakeGlesDevice(const IsolatedOptions& options, const Surface* surface) {
    // Device holder that also cleans up a partially initialized context.
    auto device = std::make_unique<GlesDevice>(options);
    device->Initialize(surface);
    return device;
}

}  // namespace XOS::Nerion::Detail

namespace XOS::Nerion {

/**
 * @brief Schedule a logical state restore when the host returns its GL stream to Nerion.
 * @param renderer The renderer receiving the next draw on its submission thread.
 */
void AngleContext::ResetContext(Isolated& renderer) {
    auto& device = renderer.SubmissionDevice();
    if (device.GetBackend() != Backend::GLES) {
        throw std::logic_error("AngleContext::ResetContext requires a GLES renderer");
    }
    static_cast<Detail::GlesDevice&>(device).InvalidateState();
}

}
