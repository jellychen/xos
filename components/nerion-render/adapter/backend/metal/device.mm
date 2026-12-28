/**
 * @file device.mm
 * @brief Implements the native Metal rendering backend and drawable presentation.
 */

#include "../../device.h"
#include "../../../scene/ibl/forward-ggx.h"
#include "../../pipeline-lru.h"
#include "../../../svm/program-key-hash.h"
#include "../../../svm/closure-set.h"
#include "../../../svm/shared-signals.h"
#include "../../screen-reflection-uniforms.h"
#include "../../indirect-history-uniforms.h"
#include "../../clip-shift.h"
#include "../../gpu-frame-times.h"
#include "../../lit-draw-cache.h"
#include "../../lit-material-binding.h"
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
#include "shader/postprocess/screen-space-indirect-light-uniforms.h"
#include "../../../postprocess/pass/emissive-lighting.h"
#include "../../point-uniforms.h"
#include "../../vertex-bytes.h"
#include "../../msaa-sample-locations.h"
#include "../../wide-line-endpoints.h"
#include "../../wide-line-uniforms.h"
#include "../../../postprocess/pass/color-controls.h"
#include "../../../postprocess/fullscreen-shader.h"
#include "../../../postprocess/pass/smaa-lookup.h"
#include "shader-pipeline.h"
#include "shader/shaders.h"
#include "mesh-stream.h"
#include "../../compact-raster-instance.h"
#include "target-images.h"
#include "volume-projection.h"
#include "../../../scene/ibl/specular-integration.h"
#include "../../rect-area-tables.h"
#if defined(NXR_RENDER_HAS_SKIA)
#include "skia-context.h"
#endif

#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <bit>
#include <cstring>
#include <map>
#include <optional>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Shared drawable and intermediate color format so pipeline states are reusable.
 */
constexpr auto colorFormat = MTLPixelFormatBGRA8Unorm;

/**
 * @brief Depth-only attachment format for opaque scene passes.
 */
constexpr auto depthFormat = MTLPixelFormatDepth32Float;

/**
 * @brief Number of two-index loop closures encoded in one command-buffer-owned page.
 */
constexpr std::size_t kLoopIndexPage = 256;

/**
 * @brief Maximum point diameter reported for Metal's supported device families.
 */
constexpr PointRasterLimits kMetalPointLimits{1, 511, 0};
/**
 * @brief Normal and roughness guide shared by all opaque screen effects.
 */
constexpr auto screenSurfaceFormat = MTLPixelFormatRGBA16Float;
/**
 * @brief Specular, diffuse and ambient attachment formats in output order.
 */
constexpr std::array screenResponseFormats{
    MTLPixelFormatRGBA16Float,
    MTLPixelFormatRGBA8Unorm,
    MTLPixelFormatRGBA16Float};
/**
 * @brief Material outputs selected independently for each SceneView.
 */
constexpr unsigned reflectionOutput = 1, indirectOutput = 2, occlusionOutput = 4;

/**
 * @brief Limit generated single-material PSOs across successive edits as well as within one pass.
 */
constexpr std::size_t kSpecializationLimit = 4;

/**
 * @brief Bound the amount of three-channel code generated synchronously on a draw.
 * @details Larger RGB programs use the same register interpreter from the first layout.
 * Scalar chains and short RGB expressions retain the existing specialization budget.
 */
constexpr std::size_t kColorSpecializationRows = 16;

/**
 * @brief Determine whether a single surface reads the extended Metal material inputs.
 * @param settings Packed material shared by pipeline selection and fragment binding.
 * @return True when the fragment needs the substrate constant and its data sampler.
 */
[[nodiscard]] bool UsesSubstrateEffects(const LitDraw& settings) noexcept {
    const auto& rows = settings.parameters_;
    const auto& data = settings.material_data_;
    if (rows[LitDraw::anisotropy_offset_].z > 0 || data.FilmEnabled() || data.SheenEnabled() ||
        data.Source(MaterialDataLayout::ALPHA)) {
        return true;
    }
    if (rows[LitDraw::diffuse_roughness_offset_].x <= 0) {
        return false;
    }
    /*
     * The forward graph uses a Lambert diffuse closure regardless of the path tracer's
     * diffuse width. Only the standard fallback evaluates rough diffuse. Its model tag
     * is -1, except when the dispersion flag repurposes the tag for spectral spread.
     */
    return rows[2].w == -1.f || (unsigned(rows[5].w) & LitDraw::dispersion_bit_) != 0;
}

/**
 * @brief Detect a draw range where per-layout compilation would stall the first frame.
 * @param draws Visible draw commands sharing a render encoder.
 * @return True when more than four distinct program layouts need fragment code.
 */
[[nodiscard]] bool UseSharedMaterialInterpreter(std::span<const Draw> draws) noexcept {
    /*
     * Stop at the first excess layout. Parameter-only changes and repeated
     * placements count once, even with separate immutable material snapshots.
     */
    if (draws.size() <= kSpecializationLimit) {
        return false;
    }
    std::array<ProgramKey, kSpecializationLimit> layouts{};
    std::size_t                                  count = 0;
    for (const auto& draw : draws) {
        const auto* material = draw.Material().Standard();
        if (!material || !material->view_response_ || !material->view_response_->HasPrograms()) {
            continue;
        }
        const ProgramKey key{0, material->view_response_};
        const auto       known = std::span{layouts}.first(count);
        if (std::ranges::find(known, key) != known.end()) {
            continue;
        }
        if (count == layouts.size()) {
            return true;
        }
        layouts[count++] = key;
    }
    return false;
}

/**
 * @brief Cache material diversity decisions for one scene encoder on the submission thread.
 */
struct MetalProgramRange {
    /**
     * @brief Visible packets borrowed from the frame until this encoder ends.
     */
    std::span<const Draw> draws_;

    /**
     * @brief Empty until a cache miss first requests the corresponding sharing decision.
     */
    std::optional<bool> mixed_transmission_;
    std::optional<bool> many_layouts_;

    /**
     * @brief Test whether fixed and programmed single surfaces share a transmission pass.
     * @return True when both can use the same interpreter for matching raster states.
     */
    [[nodiscard]] bool HasMixedTransmission() noexcept {
        if (!mixed_transmission_) {
            /*
             * Layered draws read a separate argument table and cannot use the single
             * surface fragment. Stop as soon as both single surface layouts are visible.
             */
            bool fixed   = false;
            bool program = false;
            for (const auto& draw : draws_) {
                const auto* material = draw.Material().Standard();
                if (!material || material->closures_ || !draw.Material().Transmissive()) {
                    continue;
                }
                if (material->view_response_ && material->view_response_->HasPrograms()) {
                    program = true;
                } else {
                    fixed = true;
                }
                if (program && fixed) {
                    break;
                }
            }
            mixed_transmission_ = program && fixed;
        }
        return *mixed_transmission_;
    }

    /**
     * @brief Inspect program layouts once, only if a new specialization is possible.
     * @return True when the range exceeds the synchronous specialization budget.
     */
    [[nodiscard]] bool HasManyLayouts() noexcept {
        if (!many_layouts_) {
            many_layouts_ = UseSharedMaterialInterpreter(draws_);
        }
        return *many_layouts_;
    }
};

/**
 * @brief Convert the retained face into the native face to discard.
 * @param side Authored face retained in the camera or light pass.
 * @return Cull state that preserves the same front-face winding for lighting.
 */
constexpr MTLCullMode MetalCullMode(MaterialSide side) noexcept {
    if (side == MaterialSide::DOUBLE) {
        return MTLCullModeNone;
    }
    return side == MaterialSide::FRONT ? MTLCullModeBack : MTLCullModeFront;
}

/**
 * @brief Capacity of one inline Metal buffer binding in bytes.
 */
constexpr std::size_t kInlineBytes = 4096;

static_assert(
    sizeof(Vertex) == 48 && offsetof(Vertex, tangent_sign_) == 44 && sizeof(Color) == 16 &&
    sizeof(Matrix) == 64 && sizeof(CanvasInstance) == 32 &&
    sizeof(ScreenSpaceIndirectLightUniforms) == 176);

/**
 * @brief Preserve driver diagnostics on native allocation and shader failures.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 * @param error Failure information from the operating system.
 * @return The error carrying diagnostic details for this failure.
 */
std::runtime_error MetalError(const char* message, NSError* error = nil) {
    // Message preserved even when Metal provides no NSError.
    std::string description{message};
    if (error) {
        description.append(": ").append(error.localizedDescription.UTF8String);
    }
    return std::runtime_error(std::move(description));
}

/**
 * @brief Convert API straight-alpha color to the premultiplied framebuffer representation.
 * @param color Color value or attachment used by the operation.
 * @return Metal clear color in the target channel order.
 */
MTLClearColor AsMetal(Color color) {
    return MTLClearColorMake(
        color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_);
}

/**
 * @brief Convert an already-clipped top-left pixel rectangle to native unsigned coordinates.
 * @param rect Rectangle in the target’s pixel or logical coordinate space.
 * @return Metal scissor rectangle converted to the native pixel bounds.
 */
MTLScissorRect AsScissor(PixelRect rect) {
    return {
        static_cast<NSUInteger>(rect.x_),
        static_cast<NSUInteger>(rect.y_),
        static_cast<NSUInteger>(rect.width_),
        static_cast<NSUInteger>(rect.height_)};
}

/**
 * @brief Metal adapter, owned by the host's submission thread.
 */
class MetalDevice final : public Device {
public:

    /**
     * @brief Create the device and optionally retain completed GPU durations.
     * @param options Device timing and forward cache settings.
     */
    explicit MetalDevice(const IsolatedOptions& options);

    /**
     * @brief Identifies Metal as the device backend.
     * @return Graphics backend implemented by this device.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::METAL;
    }

    /**
     * @brief Identify the Metal GPU used by this renderer.
     * @return Device name retained for the lifetime of the renderer.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept override {
        return driver_name_;
    }

    /**
     * @brief Count native forward pipelines created before the current submission.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept override {
        return forward_pipeline_builds_;
    }

    /**
     * @brief Count resident Metal forward pipelines available for reuse.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept override {
        return lit_pipelines_.Size();
    }

    /**
     * @brief Whether scene composition can preserve linear color in half-float textures.
     */
    [[nodiscard]] bool SupportsHdrComposition() const noexcept override {
        return true;
    }

    /**
     * @brief Enable native scalar fields only with filterable full-precision textures.
     */
    [[nodiscard]] int MaxVolumeTextureExtent() const noexcept override {
        if (@available(macOS 11.0, iOS 14.0, tvOS 16.0, *)) {
            return device_.supports32BitFloatFiltering ? 2048 : 0;
        }
        return 0;
    }

    /**
     * @brief Report the availability of Metal's native opaque contact occlusion.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept override {
        return true;
    }

#if defined(NXR_RENDER_HAS_SKIA)
    /**
     * @brief Report native Skia support through this build's Metal bridge.
     * @return True when this backend can record Skia layers.
     */
    [[nodiscard]] bool SupportsSkia() const noexcept override {
        return true;
    }
#endif

    /**
     * @brief Configure the host CAMetalLayer for the same native device as the renderer.
     * @param surface Native presentation surface supplied by the host.
     */
    void Attach(const Surface& surface) override;

    /**
     * @brief Releases the attached surface and resources tied to that surface.
     */
    void Detach() override {
        layer_ = nil;
    }

    /**
     * @brief Limit CPU submissions to three in-flight frames and submit one drawable.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Whether the frame was rendered or could not be submitted.
     */
    [[nodiscard]] PresentResult Present(const Frame& frame) override;

    /**
     * @brief Render to an offscreen image and blit to a row-aligned shared staging buffer.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Owning image containing the requested pixels.
     */
    [[nodiscard]] Image Readback(const Frame& frame, ReadbackProfile* profile) override;
    /**
     * @brief Submit View updates on the Metal command queue without a drawable.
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
     * @brief Complete the full offscreen frame on the Metal command queue.
     * @param frame Recorded passes including the final color output.
     */
    void RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) override;

    /**
     * @brief Drain completed presentation durations from Metal's completion handlers.
     * @return A batch of completed timing samples, removing them from the device.
     */
    [[nodiscard]] std::vector<float> TakeGpuFrameTimes() override {
        return gpu_frame_times_ ? gpu_frame_times_->Take() : std::vector<float>{};
    }

private:

    /**
     * @brief Reuse the same entry point across pipelines with different target and blend state.
     */
    [[nodiscard]] id<MTLFunction> Function(NSString* name);

    /**
     * @brief Reuse a native depth state for the requested camera comparison and write policy.
     * @param function Material depth comparison.
     * @param write Whether a fragment that passes can write its depth.
     * @return Cached device-owned state.
     */
    [[nodiscard]] id<MTLDepthStencilState> SceneDepthState(DepthFunction function, bool write);

    /**
     * @brief Make a fixed pipeline from shader functions already available in the device cache.
     * @param vertex Vertex shader or vertex data consumed by the operation.
     * @param fragment Fragment shader or fragment-stage input.
     * @param depth Depth attachment or depth data consumed by the operation.
     * @param blend Blend mode for the draw or pass.
     * @param format Native format of the target resource.
     * @param screenOutputs Resolved screen textures available to the pass.
     * @param lightingBlend Blend configuration for the lighting pass.
     * @param samples Raster samples per pixel in the render attachments.
     * @param accumulate Add weighted color and alpha into the current attachment.
     * @param materialBlend Scene material factors, if drawing a blended surface.
     * @param colorWrite Whether to store any fragment color outputs.
     * @param custom Borrowed factors and equations for a custom scene blend.
     * @param alphaCoverage Whether fragment alpha controls the multisample mask.
     * @return The Metal render pipeline for the requested configuration.
     */
    [[nodiscard]] id<MTLRenderPipelineState> Pipeline(
        id<MTLFunction>                  vertex,
        id<MTLFunction>                  fragment,
        bool                             depth,
        bool                             blend,
        MTLPixelFormat                   format        = colorFormat,
        unsigned                         screenOutputs = 0,
        std::optional<MTLBlendOperation> lightingBlend = std::nullopt,
        unsigned                         samples       = 1,
        bool                             accumulate    = false,
        MaterialBlendMode                materialBlend = MaterialBlendMode::NONE,
        bool                             colorWrite    = true,
        const MaterialCustomBlend*       custom        = nullptr,
        bool                             alphaCoverage = false);

    /**
     * @brief Select the standard or masked Metal state for one fixed pipeline configuration.
     * @param standard Stable slot owning the ordinary color-writing pipeline.
     * @param colorWrite Whether the draw updates color attachments.
     * @param custom Borrowed custom state for the alternate pipeline, or null for a preset.
     * @param alphaCoverage Whether to reuse a multisample coverage variant.
     * @return Device-owned slot for the selected pipeline.
     */
    [[nodiscard]] id<MTLRenderPipelineState> __strong& ColorPipeline(
        id<MTLRenderPipelineState> __strong& standard,
        bool                                 colorWrite,
        const MaterialCustomBlend*           custom        = nullptr,
        bool                                 alphaCoverage = false);

    /**
     * @brief Select or compile the lit variant that needs precisely the requested coverage and
     * optics.
     * @param programs Encoder-local sharing decisions consulted on a cache miss.
     * @param material Borrowed PBR material or null for classic lighting.
     * @param hdr Whether this operation uses an HDR target.
     * @param blend Blend mode for the draw or pass.
     * @param alphaTest Whether to discard fragments below the material threshold.
     * @param transmission Transmission inputs for the material pass.
     * @param receivingShadows Whether this draw samples shadow maps.
     * @param clearcoat Whether the draw evaluates and binds a clearcoat layer.
     * @param substrateEffects Whether the extended material data sampler is bound.
     * @param screenOutputs Resolved screen textures available to the pass.
     * @param samples Raster samples per pixel in the render attachments.
     * @param instanced Whether the vertex function indexes per-placement inputs.
     * @param colorWrite Whether to store any fragment color outputs.
     * @param custom Borrowed custom blend state, or null for a preset.
     * @param alphaCoverage Whether fragment alpha controls the multisample mask.
     * @return The Metal render pipeline for the requested configuration.
     */
    [[nodiscard]] id<MTLRenderPipelineState> LitPipeline(
        MetalProgramRange&            programs,
        const MeshStandardParameters* material,
        bool                          hdr,
        MaterialBlendMode             blend,
        bool                          alphaTest,
        bool                          transmission,
        bool                          receivingShadows,
        bool                          clearcoat,
        bool                          substrateEffects,
        unsigned                      screenOutputs,
        unsigned                      samples,
        bool                          instanced,
        bool                          colorWrite,
        const MaterialCustomBlend*    custom,
        bool                          alphaCoverage);

    /**
     * @brief Drop unused forward pipeline and fragment references after encoding.
     * @param keep Maximum number of recent variants to retain.
     */
    void TrimForwardPipelineCache(std::size_t keep) noexcept override;

    /**
     * @brief Resolve the radiance-only pipeline for a sky draw.
     * @param hdr Whether the view stores linear HDR pixels.
     * @param screenOutputs Mask of the allocated screen-space lighting attachments.
     * @param samples Raster sample count of the destination.
     * @return Device-owned pipeline using the existing scene radiance binding.
     */
    [[nodiscard]] id<MTLRenderPipelineState>
    SkyPipeline(bool hdr, unsigned screenOutputs, unsigned samples);

    /**
     * @brief Resolve the native pipeline for untextured MeshNormalMaterial color.
     * @param hdr Whether the target stores extended linear values.
     * @param blend Fixed-function blending selected by the draw.
     * @param samples Actual raster sample count.
     * @param instanced Whether the vertex function reads native instance records.
     * @param colorWrite Whether the pipeline writes color.
     * @param custom Optional custom blending state.
     * @param alphaCoverage Whether fragment alpha controls the multisample mask.
     * @return Cached pipeline with the normal-only vertex and fragment stages.
     */
    [[nodiscard]] id<MTLRenderPipelineState> NormalPipeline(
        bool                       hdr,
        MaterialBlendMode          blend,
        unsigned                   samples,
        bool                       instanced,
        bool                       colorWrite,
        const MaterialCustomBlend* custom,
        bool                       alphaCoverage);

    /**
     * @brief Rasterize the depth atlas into a texture readable by the color pass.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param plan Compiled pass plan to execute.
     * @param commands Native command recording context for the current frame.
     * @param meshes Submission pages shared with the camera raster passes.
     * @return The resolved Metal texture, or nil when unavailable.
     */
    [[nodiscard]] id<MTLTexture> DrawShadows(
        const Frame&         frame,
        const ShadowPlan&    plan,
        id<MTLCommandBuffer> commands,
        MetalMeshStream&     meshes);
    /**
     * @brief Use the same palette input layout for the color and shadow vertex stages.
     * @param encoder Native command encoder used to record this operation.
     * @param item Recorded item processed by this operation.
     * @param buffer Buffer that stores input or output data for the operation.
     * @param meshes Submission pages available for the joint matrices.
     */
    void BindSkin(
        id<MTLRenderCommandEncoder>      encoder,
        const XOS::Nerion::Detail::Draw& item,
        id<MTLBuffer>                    buffer,
        MetalMeshStream&                 meshes);
    /**
     * @brief Bind the optional UV and color ranges of a geometry buffer.
     * @param encoder Active geometry encoder.
     * @param geometry Geometry declaring the immutable buffer ranges.
     * @param buffer Native allocation holding the geometry's primary and auxiliary data.
     * @return Stream presence bits for the vertex shader.
     */
    [[nodiscard]] float BindAuxiliaryStreams(
        id<MTLRenderCommandEncoder> encoder,
        const Geometry&             geometry,
        id<MTLBuffer>               buffer);

    /**
     * @brief Bind the geometry's immutable morph data and the draw's active influences.
     * @param encoder Native command encoder used to record this operation.
     * @param item Recorded item processed by this operation.
     * @param fallback Default resource used when the preferred one is unavailable.
     * @param meshes Submission pages available for large influence tables.
     */
    void BindMorph(
        id<MTLRenderCommandEncoder>      encoder,
        const XOS::Nerion::Detail::Draw& item,
        id<MTLBuffer>                    fallback,
        MetalMeshStream&                 meshes);
    /**
     * @brief Upload a geometry's relative attribute streams when first used.
     * @param geometry Geometry and draw data referenced by the command.
     * @return The Metal buffer holding the encoded data.
     */
    [[nodiscard]] id<MTLBuffer> MorphBuffer(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Borrow or upload the element-only buffer used for triangle edges.
     * @param geometry Source triangle mesh with the original attributes and index order.
     * @return Shared buffer whose length determines its 32-bit element count.
     */
    [[nodiscard]] id<MTLBuffer> WireframeBuffer(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Borrow optional shadow indices while keeping the original vertex allocation.
     * @param geometry Immutable source that owns the cache entry.
     * @return Alternate index buffer, or nil to draw the original stream.
     */
    [[nodiscard]] id<MTLBuffer> ShadowIndexBuffer(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Submit geometry using its indices when present.
     * @param encoder Native command encoder used to record this operation.
     * @param draw Packet selecting the source geometry and raster topology.
     * @param buffer Buffer that stores input or output data for the operation.
     * @param instances Number of consecutive placements with the same raster state.
     * @param shadowElements Optional indices for a complete opaque caster.
     */
    void DrawGeometry(
        id<MTLRenderCommandEncoder>      encoder,
        const XOS::Nerion::Detail::Draw& draw,
        id<MTLBuffer>                    buffer,
        NSUInteger                       instances      = 1,
        id<MTLBuffer>                    shadowElements = nil);

    /**
     * @brief Allocate a 2D image with the requested storage and usage.
     * @param size Requested dimensions or storage size for the resource.
     * @param format Native format of the target resource.
     * @param usage Native usage flags for the resource.
     * @param storage Storage backing the resource or staging operation.
     * @param mipmapped Whether the allocated image includes a mip chain.
     * @param samples Raster samples per pixel. Multisample textures have one mip level.
     * @param levels Explicit level count, or zero to keep the descriptor's default.
     * @return The resolved Metal texture, or nil when unavailable.
     */
    [[nodiscard]] id<MTLTexture> GetTexture(
        PixelSize       size,
        MTLPixelFormat  format,
        MTLTextureUsage usage,
        MTLStorageMode  storage   = MTLStorageModePrivate,
        bool            mipmapped = false,
        unsigned        samples   = 1,
        NSUInteger      levels    = 0);

    /**
     * @brief Upload a color volume once while its immutable owner remains alive.
     * @param lookup Shared CPU texel storage serving as the residency key.
     * @return Shader-readable native 3D texture.
     */
    [[nodiscard]] id<MTLTexture> GetLookup(const std::shared_ptr<const ColorLut>& lookup);

    /**
     * @brief Resolves the render target’s color texture, including the supplied output surface.
     * @param target Frame target index. Zero selects the supplied output texture.
     * @param frame Frame data for the current submission.
     * @param output Caller-supplied color texture used for the root target.
     * @return Borrowed target color texture, or nil if the target has no color texture.
     */
    [[nodiscard]] id<MTLTexture>
    ColorTexture(unsigned target, const Frame& frame, id<MTLTexture> output);

    /**
     * @brief Reuse a target's depth image until its extent changes.
     * @param target Render target receiving the pass output.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return The resolved Metal texture, or nil when unavailable.
     */
    [[nodiscard]] id<MTLTexture> DepthTexture(unsigned target, const Frame& frame);

    /**
     * @brief Sample the retained opaque depth attachment after ending the scene encoder.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param commands Native command recording context for the current frame.
     * @param output Destination resource or buffer receiving the result.
     * @param pass Recorded pass configuration and resource references.
     */
    void PreviewDepth(
        const Frame&            frame,
        id<MTLCommandBuffer>    commands,
        id<MTLTexture>          output,
        const DepthPreviewPass& pass);

    /**
     * @brief Encode a fullscreen replacement pass with no depth attachment or blending.
     * @param commands Native command recording context for the current frame.
     * @param source Source resource read by the operation.
     * @param target Render target receiving the pass output.
     * @param pipeline Native pipeline to create, configure, or bind.
     * @param parameters Configuration or shader parameters for the operation.
     * @param overlay Overlay pass or image supplied by the frame.
     * @param overlaySampler Optional sampler bound when a color effect can read an uploaded image.
     */
    void DrawFullscreen(
        id<MTLCommandBuffer>       commands,
        id<MTLTexture>             source,
        id<MTLTexture>             target,
        id<MTLRenderPipelineState> pipeline,
        std::span<const float>     parameters,
        id<MTLTexture>             overlay        = nil,
        id<MTLSamplerState>        overlaySampler = nil);

    /**
     * @brief Encode an authored shader with stack and auxiliary textures.
     * @param frame Submission containing the color attachments.
     * @param commands Metal command buffer for the current submission.
     * @param output Presentation or headless target zero.
     * @param pass Immutable program and selected per-pass inputs.
     */
    void DrawShader(
        const Frame&         frame,
        id<MTLCommandBuffer> commands,
        id<MTLTexture>       output,
        const ShaderPass&    pass);

    /**
     * @brief Open a color-only replacement encoder and bind its pipeline and controls.
     * @param commands Current Metal command buffer.
     * @param target Destination texture supplied to the subsequent fullscreen draw.
     * @param pipeline Cached pipeline compatible with the destination format.
     * @param parameters Packed fragment constants.
     * @param loadColor True if the draw blends with existing destination color.
     * @return Open encoder. Bind inputs and finish encoding after recording the draw.
     */
    [[nodiscard]] id<MTLRenderCommandEncoder> BeginFullscreen(
        id<MTLCommandBuffer>       commands,
        id<MTLTexture>             target,
        id<MTLRenderPipelineState> pipeline,
        std::span<const float>     parameters,
        bool                       loadColor = false);

    /**
     * @brief Build a backdrop mip chain, copying level zero only when required.
     * @param commands Native command recording context for the current frame.
     * @param source Source resource read by the operation.
     * @param clip Clip rectangle in the destination coordinate space.
     * @param reuseSource Whether this full-size auxiliary source has its own mip storage.
     * @return The resolved Metal texture, or nil when unavailable.
     */
    [[nodiscard]] id<MTLTexture> CaptureBackdrop(
        id<MTLCommandBuffer> commands,
        id<MTLTexture>       source,
        PixelRect            clip,
        bool                 reuseSource = false);

    /**
     * @brief Provide a single texel for an empty opaque prefix.
     * @param commands Command buffer used to initialize a nontransparent texel.
     * @param format The scene's color attachment format.
     * @param color Straight-alpha scene clear color.
     * @return Sampleable premultiplied backdrop.
     */
    [[nodiscard]] id<MTLTexture>
    UniformBackdrop(id<MTLCommandBuffer> commands, MTLPixelFormat format, Color color);

    /**
     * @brief Replace the opaque environment specular with successful screen-space hits.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param commands Native command recording context for the current frame.
     * @param output Destination resource or buffer receiving the result.
     * @param source Source resource read by the operation.
     * @param pass Recorded pass configuration and resource references.
     */
    void ResolveScreenReflections(
        const Frame&         frame,
        id<MTLCommandBuffer> commands,
        id<MTLTexture>       output,
        id<MTLTexture>       source,
        const DrawPass&      pass);

    /**
     * @brief Bind world emitter and visibility records without overwriting in-flight bytes.
     * @param encoder Active fragment encoder with the shared records slot at buffer one.
     * @param emission Optional scene triangle list, borrowed through the binding call.
     */
    void BindWorldEmission(id<MTLRenderCommandEncoder> encoder, const EmissiveLighting* emission);

    /**
     * @brief Trace and resolve a half-resolution diffuse bounce or ambient obscurance.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param commands Native command recording context for the current frame.
     * @param output Destination resource or buffer receiving the result.
     * @param source Source resource read by the operation.
     * @param pass Recorded pass configuration and resource references.
     * @param occlusion Ambient occlusion data supplied to the current pass.
     * @param emission Emissive contribution used by the pass.
     */
    void ResolveScreenDiffuse(
        const Frame&            frame,
        id<MTLCommandBuffer>    commands,
        id<MTLTexture>          output,
        id<MTLTexture>          source,
        const DrawPass&         pass,
        bool                    occlusion,
        const EmissiveLighting* emission);

    /**
     * @brief Retain one GPU buffer containing vertices followed by the optional index range.
     * @param source Source resource read by the operation.
     * @return The Metal buffer holding the encoded data.
     */
    [[nodiscard]] id<MTLBuffer> GetGeometry(
        const std::shared_ptr<const Geometry>& source,
        bool                                   endpointsOnly = false);
    /**
     * @brief Upload a material image on first use. A mipmapped image needs a blit encoder.
     */
    [[nodiscard]] id<MTLTexture> MaterialTexture(
        const std::shared_ptr<const Texture>& source,
        id<MTLBlitCommandEncoder>             blit = nil);

    /**
     * @brief Reuse native sampler state for textures with identical filtering and wrapping.
     * @param source Source resource read by the operation.
     * @return The Metal sampler compatible with the requested sampling mode.
     */
    [[nodiscard]] id<MTLSamplerState> MaterialSampler(const std::shared_ptr<const Texture>& source);

    /**
     * @brief Bind one forward draw with independent material rows and texture samplers per leaf.
     * @param encoder Active forward render encoder.
     * @param item Material root and immutable draw placement.
     * @param root Draw-wide coverage and auxiliary output flags.
     * @param instanced Whether instance RGB is supplied by the vertex stage.
     * @param rows Reusable storage for descriptors and immutable SVM operands.
     * @throws std::domain_error When indexed resources or exact row offsets are unavailable.
     * @throws std::runtime_error On native buffer allocation failure.
     */
    void BindClosures(
        id<MTLRenderCommandEncoder> encoder,
        const Detail::Draw&         item,
        const LitDraw&              root,
        bool                        instanced,
        std::vector<glm::vec4>&     rows);

    /**
     * @brief Schedule missing mip chains before the render encoders sample them.
     * @param frame Recorded frame and the resources referenced by its passes.
     */
    void PrepareTextureMipmaps(const Frame& frame);

    /**
     * @brief Upload canvas instances into a frame slot, growing it only when needed.
     */
    void UploadCanvas(const Frame& frame, id<MTLBuffer> __strong& storage);

    /**
     * @brief Record ordered passes into one command buffer.
     * @param frame Frame and resources that remain valid during recording.
     * @param output Host or readback texture for the root pass, or nil for View updates.
     * @param commands Command buffer receiving the frame's passes.
     * @param canvas Canvas instance buffer prepared for this submission.
     * @param meshes Mesh uploads retained by the current submission slot.
     */
    void Encode(
        const Frame&         frame,
        id<MTLTexture>       output,
        id<MTLCommandBuffer> commands,
        id<MTLBuffer>        canvas,
        MetalMeshStream&     meshes);

    /**
     * @brief Encode a scene pass with fresh color and depth.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param commands Native command recording context for the current frame.
     * @param output Destination resource or buffer receiving the result.
     * @param pass Recorded pass configuration and resource references.
     * @param residentShadow Light-space plan whose atlas is still valid in the command stream.
     * @param meshes Writable placement and deformation pages owned by this submission.
     */
    void Draw(
        const Frame&         frame,
        id<MTLCommandBuffer> commands,
        id<MTLTexture>       output,
        const DrawPass&      pass,
        const ShadowPlan*&   residentShadow,
        MetalMeshStream&     meshes);

    /**
     * @brief Encode the scene's opaque prefix or its remaining glass and blended draws.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param commands Native command recording context for the current frame.
     * @param output Destination resource or buffer receiving the result.
     * @param pass Recorded pass configuration and resource references.
     * @param samples Supported raster samples per pixel in both attachments.
     * @param backdrop Previously rendered background image for screen-space sampling.
     * @param shadows Shadow resources or configuration for the scene.
     * @param boundary Boundary mode or limit used by the pass.
     * @param firstRange Beginning range of entries associated with the operation.
     * @param emission Emissive contribution used by the pass.
     * @param meshes Writable placement and deformation pages owned by this submission.
     */
    void DrawSceneRange(
        const Frame&            frame,
        id<MTLCommandBuffer>    commands,
        id<MTLTexture>          output,
        const DrawPass&         pass,
        unsigned                samples,
        id<MTLTexture>          backdrop,
        id<MTLTexture>          shadows,
        std::size_t             boundary,
        bool                    firstRange,
        const EmissiveLighting* emission,
        MetalMeshStream&        meshes);

    /**
     * @brief Blend a batch of packed rectangles with one instanced draw.
     */
    void DrawCanvas(
        const Frame&         frame,
        id<MTLCommandBuffer> commands,
        id<MTLTexture>       output,
        id<MTLBuffer>        canvas,
        const CanvasPass&    pass,
        const ClearPass*     clear);

    // Native device shared by textures, buffers, and the window layer.
    id<MTLDevice> device_;

    /**
     * @brief Owned UTF-8 name for diagnostics outside an autorelease pool.
     */
    std::string driver_name_;
    // Graphics queue sequencing all frame and readback commands.
    id<MTLCommandQueue> queue_;
#if defined(NXR_RENDER_HAS_SKIA)
    /**
     * @brief Lazily created GPU context sharing the device and graphics queue.
     */
    sk_sp<GrDirectContext> skia_;
#endif
    // Retained host layer used when a display surface is attached.
    CAMetalLayer* layer_;
    /**
     * @brief Cached canvas and composite pipelines for byte and floating-point color.
     */
    id<MTLRenderPipelineState> overlay_, composite_, overlay_hdr_, composite_hdr_;

    /**
     * @brief Weighted additive pipeline for floating-point scene samples.
     */
    id<MTLRenderPipelineState> accumulator_;

    /**
     * @brief Output conversion for byte presentation and floating-point View composition.
     */
    id<MTLRenderPipelineState> output_, output_hdr_;

    /**
     * @brief Cache the four-sample display resolve only for mirrored byte targets.
     */
    id<MTLRenderPipelineState> canvas_resolve_;

    /**
     * @brief Current buffer page for newly generated line-loop closing edges.
     */
    id<MTLBuffer> loop_indices_;

    /**
     * @brief First writable pair in the current page.
     */
    std::size_t next_loop_index_{kLoopIndexPage};

    /**
     * @brief Basic pipeline variants indexed by HDR, deformation, and blending bits.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 4 * kMaterialBlendModes>, 4>
        basic_pipelines_{};

    /**
     * @brief Lazily retained color-masked states keyed by the address of each regular array slot.
     */
    std::unordered_map<const void*, id<MTLRenderPipelineState>> masked_color_pipelines_;

    /**
     * @brief Lazily retain multisample alpha-to-coverage variants without doubling the main caches.
     */
    std::unordered_map<const void*, id<MTLRenderPipelineState>> alpha_coverage_pipelines_;

    /**
     * @brief On-demand pipelines keyed by the standard slot and fixed custom factors.
     */
    std::unordered_map<const void*, std::unordered_map<std::uint32_t, id<MTLRenderPipelineState>>>
        custom_blend_pipelines_;

    /**
     * @brief Opaque full-raster instance pipelines keyed by sample count, guide attachments and
     * HDR.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 16>, 4> instanced_basic_{};

    /**
     * @brief Keeps the source library alive for material variants compiled on first use.
     */
    id<MTLLibrary> library_;

    /**
     * @brief Plain shader entry points keyed by name.
     */
    NSMutableDictionary<NSString*, id<MTLFunction>>* functions_;

    /**
     * @brief Authored libraries and PSOs, retired independently of uniform changes.
     */
    std::map<const FullscreenShader*, MetalShaderPipeline> custom_pipelines_;

    /**
     * @brief Lit shaders keyed by coverage, optical layers, shadows and outputs.
     */
    PipelineLru<ProgramKey, id<MTLFunction>, ProgramKeyHash> lit_fragments_;

    /**
     * @brief Share generated MSL libraries across raster state and feature variations.
     */
    PipelineLru<ProgramKey, id<MTLLibrary>, ProgramKeyHash> material_libraries_;

    /**
     * @brief Lit shader variants specialized further by blending and render target format.
     */
    PipelineLru<ProgramKey, id<MTLRenderPipelineState>, ProgramKeyHash> lit_pipelines_;

    /**
     * @brief Count successful layout specializations since the last complete cache release.
     */
    std::size_t specialized_builds_{};

    /**
     * @brief Number of forward states and fragment variants reusable across frames per cache.
     */
    const std::size_t forward_pipeline_capacity_;

    /**
     * @brief Sky pipelines by sample count, active guide mask and destination format.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 16>, 4> sky_pipelines_{};

    /**
     * @brief Normal-material pipelines by sample count, destination format, instances and blend.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 4 * kMaterialBlendModes>, 4>
        normal_pipelines_{};

    /**
     * @brief States by comparison and depth-write enablement, independent of the color pipeline.
     */
    std::array<std::array<id<MTLDepthStencilState>, 2>, kDepthFunctions> depth_states_{};

    /**
     * @brief Strict depth comparison for the light-space atlas.
     */
    id<MTLDepthStencilState> shadow_depth_state_;

    /**
     * @brief Mipmapped scene copy reused between view passes on the device's command queue.
     */
    id<MTLTexture> backdrop_;

    /**
     * @brief One queue-written clear texel per scene format and a permanently transparent texel.
     */
    std::array<id<MTLTexture>, 2> uniform_backdrops_{};
    id<MTLTexture>                transparent_backdrop_;

    /**
     * @brief Opaque normals and material responses, allocated only for enabled effects.
     */
    id<MTLTexture> screen_surface_, reflection_response_, diffuse_response_, ambient_response_;
    /**
     * @brief Unlit variants that clear the lighting data at foreground occluders.
     */
    std::array<id<MTLRenderPipelineState>, 32> screen_basic_{};

    /**
     * @brief Blended mirror pipelines indexed by retained coverage and color format.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 4 * kMaterialBlendModes>, 4>
        depth_mirror_pipelines_{};
    /**
     * @brief Fullscreen reflection resolve for linear byte and floating-point targets.
     */
    std::array<id<MTLRenderPipelineState>, 2> reflection_traces_{};

    /**
     * @brief Reconstruct optional specular atlases onto the native scene color format.
     */
    std::array<id<MTLRenderPipelineState>, 2> reflection_composites_{};
    /**
     * @brief Queue-local gather textures for diffuse bounce and contact occlusion.
     */
    std::array<id<MTLTexture>, 2> screen_diffuse_{};

    /**
     * @brief Denoise targets reused by GI and AO at half or quarter resolution.
     */
    std::array<id<MTLTexture>, 2> filtered_diffuse_{};

    /**
     * @brief Immutable emitter and occluder list reused while the world-space geometry is
     * unchanged.
     */
    id<MTLBuffer> emissive_records_;
    /**
     * @brief Cached AO and GI gathers and the corresponding byte/HDR upsampling pipelines.
     */
    std::array<id<MTLRenderPipelineState>, 2> diffuse_gather_{};
    std::array<id<MTLRenderPipelineState>, 4> diffuse_resolve_{};
    /**
     * @brief Cached bilateral denoise pipelines for diffuse bounce and contact occlusion.
     */
    std::array<id<MTLRenderPipelineState>, 2> diffuse_filter_{};

    /**
     * @brief Optional reduced-resolution reprojection pipeline with one HDR output.
     */
    id<MTLRenderPipelineState> indirect_history_;

    /**
     * @brief Depth texture and cached opaque/masked depth-only pipelines for the shadow atlas.
     */
    id<MTLTexture>                            shadow_atlas_;
    std::array<id<MTLRenderPipelineState>, 3> shadow_pipelines_{};

    /**
     * @brief Depth-only pipeline taking opaque placements and their positional Morph influences.
     */
    id<MTLRenderPipelineState> shadow_instances_pipeline_{};

    /**
     * @brief Inputs of the last atlas write and command buffer that must finish it.
     */
    ShadowAtlasCache shadow_depth_cache_;

    /**
     * @brief Successful builds of native lit mesh pipeline states.
     */
    std::uint64_t        forward_pipeline_builds_{};
    id<MTLCommandBuffer> shadow_writer_;

    // RGBA texture sampled by untextured meshes.
    id<MTLTexture> white_;
    // Number of window submission slots available to the CPU.
    dispatch_semaphore_t in_flight_{dispatch_semaphore_create(3)};

    /**
     * @brief Retains diagnostics independently of pending command buffers and this device.
     */
    std::shared_ptr<GpuFrameTimes> gpu_frame_times_;
    std::array<id<MTLBuffer>, 3>

        /**
         * @brief Canvas buffers rotated after successful submits.
         */
        window_canvas_{};

    /**
     * @brief Mesh upload pages rotated alongside their completed window submissions.
     */
    std::array<MetalMeshStream, 3> window_meshes_;

    /**
     * @brief Dedicated slot for synchronous offscreen work.
     */
    id<MTLBuffer> readback_canvas_;

    /**
     * @brief Most recent offscreen output and CPU staging buffer. Completion gates reuse.
     */
    id<MTLTexture> readback_output_;
    id<MTLBuffer>  readback_pixels_;

    /**
     * @brief Immutable rectangular-light transform and Fresnel coefficients.
     */
    id<MTLBuffer> area_tables_;

    /**
     * @brief Reusable vertex upload pages for the synchronous offscreen slot.
     */
    MetalMeshStream readback_meshes_;

    /**
     * @brief Next queued canvas buffer.
     */
    std::size_t canvas_slot_{};
    // Transient color and depth images kept across frames.
    std::vector<TargetImages> targets_;

    /**
     * @brief Attachments that survive changes in frame order, keyed by View image lifetime.
     */
    std::map<std::weak_ptr<const std::byte>, TargetImages, std::owner_less<>> retained_targets_;

    /**
     * @brief Resolve a frame slot to transient or View-owned Metal attachments.
     */
    [[nodiscard]] TargetImages& Images(unsigned target, const Frame& frame);
    /**
     * @brief Scalar uploads follow weak field ownership. Share PSOs by sampling variant, MSAA and
     * HDR.
     */
    MetalVolumeCache                                         volumes_;
    MetalVolumeProjection                                    volume_projection_;
    std::array<std::array<id<MTLRenderPipelineState>, 2>, 4> volume_resolve_{};
    std::array<std::array<id<MTLRenderPipelineState>, 8>, 4> volume_pipelines_{};

    // Buffer cache keyed by live geometry ownership.
    std::map<std::weak_ptr<const Geometry>, id<MTLBuffer>, std::owner_less<void>> geometries_;

    /**
     * @brief Compact endpoint buffers created independently of the general stroke vertex stream.
     */
    std::map<std::weak_ptr<const Geometry>, id<MTLBuffer>, std::owner_less<void>> line_endpoints_;

    /**
     * @brief Element-only Metal buffers retained for geometry drawn as a wireframe.
     */
    std::map<std::weak_ptr<const Geometry>, id<MTLBuffer>, std::owner_less<void>> wireframes_;

    /**
     * @brief Alternate element buffers retained with the original geometry's lifetime.
     */
    std::map<std::weak_ptr<const Geometry>, id<MTLBuffer>, std::owner_less<void>> shadow_indices_;
    /**
     * @brief One displacement buffer shared among all poses of a geometry.
     */
    std::map<std::weak_ptr<const Geometry>, id<MTLBuffer>, std::owner_less<void>> morph_buffers_;
    // Texture cache keyed by live CPU image ownership.
    std::map<std::weak_ptr<const Texture>, id<MTLTexture>, std::owner_less<void>> textures_;

    /**
     * @brief Color volumes cached independently of 2D material images.
     */
    std::map<std::weak_ptr<const ColorLut>, id<MTLTexture>, std::owner_less<void>> lookups_;

    /**
     * @brief Extension maps that share one of the fragment stage's material samplers.
     */
    MaterialDataCache material_data_;
    /**
     * @brief Linear depth pipelines for the two possible color attachment formats.
     */
    std::array<id<MTLRenderPipelineState>, 2> depth_preview_{};

    /**
     * @brief On-demand FXAA pipelines for RGBA8 and float View attachments.
     */
    std::array<id<MTLRenderPipelineState>, 2> fxaa_{};

    /**
     * @brief Fullscreen image effects sharing a pipeline per intermediate color format.
     */
    std::array<id<MTLRenderPipelineState>, 2> color_effects_{};

    /**
     * @brief On-demand halftone pipelines for the two destination formats.
     */
    std::array<id<MTLRenderPipelineState>, 2> halftone_{};

    /**
     * @brief Point variants by deformation, topology, screen outputs, color format and blending.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 64 * kMaterialBlendModes>, 4>
        point_pipelines_{};

    /**
     * @brief Gaussian pipelines cached by sample count and attachment precision.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 2 * kMaterialBlendModes>, 4>
        gaussian_pipelines_{};

    /**
     * @brief Wide-line pipelines by screen outputs, destination format and blending.
     */
    std::array<std::array<id<MTLRenderPipelineState>, 18 * kMaterialBlendModes>, 4>
        wide_line_pipelines_{};

    /**
     * @brief Halftone atlas writer, independent of the resolve's destination format.
     */
    id<MTLRenderPipelineState> halftone_atlas_{};

    /**
     * @brief Depth-of-field pipelines keyed by byte or floating-point destination format.
     */
    std::array<id<MTLRenderPipelineState>, 2> bokeh_{};

    /**
     * @brief Gather pipeline by output format, shared between Views and diagnostics.
     */
    std::array<id<MTLRenderPipelineState>, 4> occlusion_{};

    /**
     * @brief Cached low-resolution edge resolve for each destination color format.
     */
    std::array<id<MTLRenderPipelineState>, 2> pixelated_{};

    /**
     * @brief Outline color pipelines by destination format and byte selection-mask pipeline.
     */
    std::array<id<MTLRenderPipelineState>, 2> outline_{};
    // Object contours use the same fragment function with premultiplied blending enabled.
    std::array<id<MTLRenderPipelineState>, 2> sobel_outline_{};
    id<MTLRenderPipelineState>                outline_mask_{};

    /**
     * @brief Cached transition pipelines for byte and floating-point View targets.
     */
    std::array<id<MTLRenderPipelineState>, 2> transition_{};

    /**
     * @brief Lazily created HDR pipeline for combining the bloom pyramid.
     */
    id<MTLRenderPipelineState> unreal_bloom_{};

    /**
     * @brief Cached floating-point resolve of SMAA edge-run searches.
     */
    id<MTLRenderPipelineState> smaa_weights_{};

    /**
     * @brief Cached grading pipelines for byte and half-float destinations.
     */
    std::array<id<MTLRenderPipelineState>, 2> lut_{};

    /**
     * @brief Sampler cache keyed by the immutable texture sampling description.
     */
    std::map<TextureSampling, id<MTLSamplerState>> samplers_;
};

/**
 * @brief Create the native device, shader pipelines, and fallback white texture.
 * @param options Device timing and forward cache settings.
 */
MetalDevice::MetalDevice(const IsolatedOptions& options)
    : forward_pipeline_capacity_(options.forward_pipeline_cache_capacity_),
      gpu_frame_times_(options.enable_gpu_timing_ ? std::make_shared<GpuFrameTimes>() : nullptr) {
    @autoreleasepool {
        /*
         * A hosted renderer inherits the GPU and submission order from the application's queue.
         */
        if (options.host_.backend_ == Backend::METAL) {
            queue_  = (__bridge id<MTLCommandQueue>)options.host_.queue_;
            device_ = queue_.device;
        } else {
            device_ = MTLCreateSystemDefaultDevice();
            queue_  = [device_ newCommandQueue];
        }
        if (!queue_) {
            throw MetalError("Metal device or command queue is unavailable");
        }
        driver_name_ = device_.name.UTF8String ?: "Metal";

        // Native diagnostic consumed immediately if creation fails.
        NSError* error = nil;
        // Assembled shader translation unit for this device.
        const auto source = MetalShaderSource();
        // Compiled functions used to create immutable render pipelines.
        id<MTLLibrary> library = [device_ newLibraryWithSource:@(source.c_str())
                                                       options:nil
                                                         error:&error];
        if (!library) {
            throw MetalError("Compiling Metal shaders failed", error);
        }
        library_                     = library;
        functions_                   = [NSMutableDictionary new];
        const auto meshVertex        = Function(@"MeshVertex");
        const auto meshFragment      = Function(@"MeshFragment");
        const auto canvasVertex      = Function(@"CanvasVertex");
        const auto canvasFragment    = Function(@"CanvasFragment");
        const auto compositeVertex   = Function(@"CompositeVertex");
        const auto compositeFragment = Function(@"CompositeFragment");
        basic_pipelines_[0][0]       = Pipeline(meshVertex, meshFragment, true, false);
        overlay_                     = Pipeline(canvasVertex, canvasFragment, false, true);
        composite_                   = Pipeline(compositeVertex, compositeFragment, false, true);
        basic_pipelines_[0][1] =
            Pipeline(meshVertex, meshFragment, true, false, MTLPixelFormatRGBA16Float);
        overlay_hdr_ =
            Pipeline(canvasVertex, canvasFragment, false, true, MTLPixelFormatRGBA16Float);
        composite_hdr_ =
            Pipeline(compositeVertex, compositeFragment, false, true, MTLPixelFormatRGBA16Float);
        output_ = Pipeline(compositeVertex, Function(@"OutputFragment"), false, false);
        // Keep the light-space compare independent of ordered color draws.
        shadow_depth_state_ = SceneDepthState(DepthFunction::LESS, true);
        white_              = GetTexture(
            {1, 1}, MTLPixelFormatRGBA8Unorm, MTLTextureUsageShaderRead, MTLStorageModeShared);
        // Opaque white pixel in RGBA8 storage.
        constexpr std::uint32_t white = 0xffffffff;
        [white_ replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                  mipmapLevel:0
                    withBytes:&white
                  bytesPerRow:4];
    }
}

/**
 * @brief Create depth states only for comparisons requested by a draw.
 * @param function How the fragment depth is compared with its target.
 * @param write Whether a passing fragment writes its depth.
 * @return A retained device-local depth state.
 */
id<MTLDepthStencilState> MetalDevice::SceneDepthState(DepthFunction function, bool write) {
    const auto index = DepthFunctionIndex(function);
    auto&      state = depth_states_[index][unsigned(write)];
    if (!state) {
        constexpr std::array<MTLCompareFunction, kDepthFunctions> kDepth{
            MTLCompareFunctionNever,
            MTLCompareFunctionLess,
            MTLCompareFunctionEqual,
            MTLCompareFunctionLessEqual,
            MTLCompareFunctionGreater,
            MTLCompareFunctionNotEqual,
            MTLCompareFunctionGreaterEqual,
            MTLCompareFunctionAlways};
        auto* descriptor                = [MTLDepthStencilDescriptor new];
        descriptor.depthCompareFunction = kDepth[index];
        descriptor.depthWriteEnabled    = write;
        state                           = [device_ newDepthStencilStateWithDescriptor:descriptor];
        if (!state) {
            throw MetalError("Creating Metal depth state failed");
        }
    }
    return state;
}

/**
 * @brief Create a fixed color pipeline with optional depth testing or alpha blending.
 * @param name Name of the object looked up by the operation.
 * @return The requested function from the Metal shader library.
 * @return The requested function from the Metal shader library.
 */
id<MTLFunction> MetalDevice::Function(NSString* name) {
    auto function = functions_[name];
    if (!function) {
        function = [library_ newFunctionWithName:name];
        if (!function) {
            throw MetalError("Loading Metal shader function failed");
        }
        functions_[name] = function;
    }
    return function;
}

/**
 * @brief Make a fixed pipeline from shader functions already available in the device cache.
 * @param vertex Vertex shader or vertex data consumed by the operation.
 * @param fragment Fragment shader or fragment-stage input.
 * @param depth Depth attachment or depth data consumed by the operation.
 * @param blend Blend mode for the draw or pass.
 * @param format Native format of the target resource.
 * @param screenOutputs Resolved screen textures available to the pass.
 * @param lightingBlend Blend configuration for the lighting pass.
 * @param samples Raster samples per pixel in the render attachments.
 * @param accumulate Add weighted color and alpha into the current attachment.
 * @param materialBlend Scene material factors, if drawing a blended surface.
 * @param colorWrite Whether to store any fragment color outputs.
 * @param custom Borrowed factors and equations for a custom scene blend.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @return The Metal render pipeline for the requested configuration.
 */
id<MTLRenderPipelineState> MetalDevice::Pipeline(
    id<MTLFunction>                  vertex,
    id<MTLFunction>                  fragment,
    bool                             depth,
    bool                             blend,
    MTLPixelFormat                   format,
    unsigned                         screenOutputs,
    std::optional<MTLBlendOperation> lightingBlend,
    unsigned                         samples,
    bool                             accumulate,
    MaterialBlendMode                materialBlend,
    bool                             colorWrite,
    const MaterialCustomBlend*       custom,
    bool                             alphaCoverage) {
    // Pipeline configuration for one vertex/fragment pair.
    auto* descriptor                      = [MTLRenderPipelineDescriptor new];
    descriptor.vertexFunction             = vertex;
    descriptor.fragmentFunction           = fragment;
    descriptor.rasterSampleCount          = samples;
    descriptor.alphaToCoverageEnabled     = alphaCoverage;
    NSError* error                        = nil;
    descriptor.depthAttachmentPixelFormat = depth ? depthFormat : MTLPixelFormatInvalid;
    // Preserve the attachment layout and coverage shader even when color writes are disabled.
    auto* attachment                = descriptor.colorAttachments[0];
    attachment.pixelFormat          = format;
    attachment.writeMask            = colorWrite ? MTLColorWriteMaskAll : MTLColorWriteMaskNone;
    attachment.blendingEnabled      = blend || lightingBlend.has_value() || accumulate;
    attachment.rgbBlendOperation    = lightingBlend.value_or(MTLBlendOperationAdd);
    attachment.sourceRGBBlendFactor = MTLBlendFactorOne;
    attachment.destinationRGBBlendFactor =
        lightingBlend || accumulate ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
    attachment.sourceAlphaBlendFactor = lightingBlend ? MTLBlendFactorZero : MTLBlendFactorOne;
    attachment.destinationAlphaBlendFactor =
        lightingBlend || accumulate ? MTLBlendFactorOne : MTLBlendFactorOneMinusSourceAlpha;
    if (materialBlend != MaterialBlendMode::NONE) {
        constexpr std::array<MTLBlendFactor, kMaterialBlendFactors> kFactors{
            MTLBlendFactorZero,
            MTLBlendFactorOne,
            MTLBlendFactorOneMinusSourceAlpha,
            MTLBlendFactorOneMinusSourceColor,
            MTLBlendFactorDestinationColor,
            MTLBlendFactorSourceColor,
            MTLBlendFactorSourceAlpha,
            MTLBlendFactorDestinationAlpha,
            MTLBlendFactorOneMinusDestinationAlpha,
            MTLBlendFactorOneMinusDestinationColor,
            MTLBlendFactorSourceAlphaSaturated,
            MTLBlendFactorBlendColor,
            MTLBlendFactorOneMinusBlendColor,
            MTLBlendFactorBlendAlpha,
            MTLBlendFactorOneMinusBlendAlpha};
        constexpr std::array<MTLBlendOperation, kMaterialBlendEquations> kOperations{
            MTLBlendOperationAdd,
            MTLBlendOperationSubtract,
            MTLBlendOperationReverseSubtract,
            MTLBlendOperationMin,
            MTLBlendOperationMax};
        const auto factors                     = MaterialBlendFactors(materialBlend, custom);
        attachment.blendingEnabled             = YES;
        attachment.rgbBlendOperation           = kOperations[unsigned(factors.rgb_equation_)];
        attachment.alphaBlendOperation         = kOperations[unsigned(factors.alpha_equation_)];
        attachment.sourceRGBBlendFactor        = kFactors[std::size_t(factors.source_rgb_)];
        attachment.destinationRGBBlendFactor   = kFactors[std::size_t(factors.destination_rgb_)];
        attachment.sourceAlphaBlendFactor      = kFactors[std::size_t(factors.source_alpha_)];
        attachment.destinationAlphaBlendFactor = kFactors[std::size_t(factors.destination_alpha_)];
    }
    if (screenOutputs != 0) {
        descriptor.colorAttachments[1].pixelFormat = screenSurfaceFormat;
        descriptor.colorAttachments[1].writeMask   = attachment.writeMask;
        unsigned attachmentIndex                   = 2;
        // Pack only enabled responses into consecutive color slots to conserve tile storage on
        // Apple GPUs.
        for (unsigned index = 0; index < screenResponseFormats.size(); ++index) {
            if ((screenOutputs & (1u << index)) != 0) {
                auto* response       = descriptor.colorAttachments[attachmentIndex++];
                response.pixelFormat = screenResponseFormats[index];
                response.writeMask   = attachment.writeMask;
            }
        }
    }
    // Native diagnostic consumed immediately if creation fails.
    // Metal object cached by the device after successful compilation.
    id<MTLRenderPipelineState> result = [device_ newRenderPipelineStateWithDescriptor:descriptor
                                                                                error:&error];
    if (!result) {
        throw MetalError("Creating Metal pipeline failed", error);
    }
    return result;
}

/**
 * @brief Keep normal draws on their direct array cache and allocate masked states on demand.
 * @param standard Stable slot owning the corresponding color-writing pipeline.
 * @param colorWrite Whether the draw updates color attachments.
 * @param custom Borrowed custom state for the alternate pipeline, or null for a preset.
 * @param alphaCoverage Whether to reuse a multisample coverage variant.
 * @return Device-owned slot for the selected pipeline.
 */
id<MTLRenderPipelineState> __strong& MetalDevice::ColorPipeline(
    id<MTLRenderPipelineState> __strong& standard,
    bool                                 colorWrite,
    const MaterialCustomBlend*           custom,
    bool                                 alphaCoverage) {
    auto& slot = alphaCoverage ? alpha_coverage_pipelines_[&standard] : standard;
    if (custom) {
        const auto key = MaterialBlendFactors(MaterialBlendMode::CUSTOM, custom).Key();
        return custom_blend_pipelines_[&slot][key];
    }
    return colorWrite ? slot : masked_color_pipelines_[&slot];
}

/**
 * @brief Cache a forward pipeline for the resources that this draw actually reads.
 * @param programs Encoder-local sharing decisions consulted on a cache miss.
 * @param material Borrowed PBR material or null for classic lighting.
 * @param hdr Whether the view stores HDR color.
 * @param blend Native blend mode for the scene color attachment.
 * @param alphaTest Whether the shader tests alpha coverage.
 * @param transmission Whether the shader reads an opaque backdrop.
 * @param receivingShadows Whether the shader reads the light's depth atlas.
 * @param clearcoat Whether to evaluate a clearcoat lobe and include its three maps.
 * @param substrateEffects Whether the extended material data sampler is bound.
 * @param screenOutputs Mask of the required screen-space lighting responses.
 * @param samples Raster samples per pixel in the render attachments.
 * @param instanced Whether the specialized vertex entry indexes per-placement data.
 * @param colorWrite Whether to store any fragment color outputs.
 * @param custom Borrowed custom blend state, or null for a preset.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @return Cached Metal pipeline state.
 */
id<MTLRenderPipelineState> MetalDevice::LitPipeline(
    MetalProgramRange&            programs,
    const MeshStandardParameters* material,
    bool                          hdr,
    MaterialBlendMode             blend,
    bool                          alphaTest,
    bool                          transmission,
    bool                          receivingShadows,
    bool                          clearcoat,
    bool                          substrateEffects,
    unsigned                      screenOutputs,
    unsigned                      samples,
    bool                          instanced,
    bool                          colorWrite,
    const MaterialCustomBlend*    custom,
    bool                          alphaCoverage) {
    // Only shader features and raster state select a pipeline. Material values and textures
    // are bound at draw time so independent PBR objects can use the same pipeline.
    const bool     pbrMaterial = material != nullptr;
    const bool     layered     = material && material->closures_;
    const unsigned materialFeatures =
        pbrMaterial ? 1 + unsigned(clearcoat) + 2 * unsigned(substrateEffects) : 0;
    const unsigned features = unsigned(alphaTest) | (unsigned(transmission) << 1) |
                              (unsigned(receivingShadows) << 2) | (screenOutputs << 3) |
                              (materialFeatures << 6) | (unsigned(layered) << 9);
    // Each material blend key occupies 22 bits. The higher bits encode the fixed raster fields,
    // then the shader features. Dynamic blend constants remain part of draw state.
    const auto blendKey = custom ? MaterialBlendFactors(blend, custom).Key() : 0;
    const auto raster   = unsigned(hdr) | (unsigned(instanced) << 1) | (unsigned(colorWrite) << 2) |
                        (unsigned(alphaCoverage) << 3) | (unsigned(std::countr_zero(samples)) << 4);
    const auto state =
        ((std::uint64_t(features * kMaterialBlendModes + unsigned(blend)) * 64 + raster) << 22) |
        blendKey;
    ProgramKey key{state, {}, layered};
    if (material && !layered && material->view_response_ &&
        material->view_response_->HasPrograms()) {
        key.response_ = material->view_response_;
    }
    if (!layered && (transmission || key.response_)) {
        /*
         * Reuse either resident form before inspecting the other draws. A specialized
         * function is valid only for its exact layout. The interpreter also accepts
         * fixed inputs by testing the angular flag and per-channel program headers.
         */
        if (!key.response_ || specialized_builds_) {
            if (const auto* resident = lit_pipelines_.UseIfPresent(key)) {
                return *resident;
            }
        }
        if (const auto* shared = lit_pipelines_.UseIfPresent(ProgramKey{state, {}, true})) {
            return *shared;
        }
        /*
         * A two-sided transmission pass may require two raster states per layout.
         * Build just one interpreter per state even when a literal is drawn first.
         */
        if (transmission && programs.HasMixedTransmission()) {
            key.response_.reset();
            key.interpreted_ = true;
        }
    }
    /*
     * The signed normal terminal shares the RGB specialization budget.
     * Long normal graphs use the same generic library as animated tints.
     */
    const auto largeProgram = [](const auto& program) {
        return program && program->Rows().size() > kColorSpecializationRows &&
               program->ReturnsColor();
    };
    if (key.response_ && (largeProgram(key.response_->normal_program_) ||
                          std::ranges::any_of(key.response_->programs_, largeProgram))) {
        key.response_.reset();
        key.interpreted_ = true;
    }
    if (key.response_) {
        /*
         * A succession of one-draw scenes must not compile a new Metal library
         * on every edit. Reserve one cache entry for the generic interpreter.
         * A previously specialized layout remains usable even in a crowded pass.
         */
        if (specialized_builds_ >= kSpecializationLimit ||
            specialized_builds_ + 1 >= forward_pipeline_capacity_ || programs.HasManyLayouts()) {
            key.response_.reset();
            key.interpreted_ = true;
        }
    }
    auto& pipeline = lit_pipelines_.Use(key);
    if (!pipeline) {
        const ProgramKey fragmentKey{features, key.response_, key.interpreted_};
        auto&            fragment = lit_fragments_.Use(fragmentKey);
        if (!fragment) {
            auto* constants = [MTLFunctionConstantValues new];
            [constants setConstantValue:&alphaTest type:MTLDataTypeBool atIndex:0];
            [constants setConstantValue:&transmission type:MTLDataTypeBool atIndex:1];
            [constants setConstantValue:&receivingShadows type:MTLDataTypeBool atIndex:2];
            [constants setConstantValue:&clearcoat type:MTLDataTypeBool atIndex:3];
            [constants setConstantValue:&substrateEffects type:MTLDataTypeBool atIndex:4];
            [constants setConstantValue:&pbrMaterial type:MTLDataTypeBool atIndex:5];
            NSError*       error = nil;
            const auto     name = [NSString stringWithFormat:@"LitScreenFragment%u", screenOutputs];
            id<MTLLibrary> active = library_;
            if (key.response_ || key.interpreted_) {
                /*
                 * Each generated library contains one output layout. Keep the mask in
                 * its key while sharing code across formats, MSAA and blend variants.
                 */
                const ProgramKey graphKey{
                    (screenOutputs << 1) | unsigned(layered), key.response_, key.interpreted_};
                auto& compiled = material_libraries_.Use(graphKey);
                if (!compiled) {
                    const auto source = MetalShaderSource(
                        key.response_.get(), key.interpreted_, layered, screenOutputs);
                    compiled = [device_ newLibraryWithSource:@(source.c_str())
                                                     options:nil
                                                       error:&error];
                    if (!compiled) {
                        material_libraries_.Erase(graphKey);
                        lit_fragments_.Erase(fragmentKey);
                        lit_pipelines_.Erase(key);
                        throw MetalError("Compiling Metal material program failed", error);
                    }
                }
                active = compiled;
            }
            fragment = [active newFunctionWithName:name constantValues:constants error:&error];
            if (!fragment) {
                lit_fragments_.Erase(fragmentKey);
                lit_pipelines_.Erase(key);
                throw MetalError("Specializing Metal fragment function failed", error);
            }
        }
        const auto format = hdr ? MTLPixelFormatRGBA16Float : colorFormat;
        try {
            pipeline = Pipeline(
                Function(instanced ? @"InstancedLitVertex" : @"LitVertex"),
                fragment,
                true,
                false,
                format,
                screenOutputs,
                std::nullopt,
                samples,
                false,
                blend,
                colorWrite,
                custom,
                alphaCoverage);
        } catch (...) {
            lit_pipelines_.Erase(key);
            throw;
        }
        if (key.response_) {
            ++specialized_builds_;
        }
        ++forward_pipeline_builds_;
    }
    return pipeline;
}

/**
 * @brief Trim native forward caches without waiting for GPU work to finish.
 * @param keep Maximum number of recent variants to retain.
 */
void MetalDevice::TrimForwardPipelineCache(std::size_t keep) noexcept {
    // Retained-reference command buffers keep every encoded PSO alive until GPU completion.
    lit_pipelines_.Trim(keep, [](const auto&) {});
    material_libraries_.Trim(keep, [](const auto&) {});
    lit_fragments_.Trim(keep, [](const auto&) {});
    if (!keep) {
        specialized_builds_ = 0;
    }
}

/**
 * @brief Cache the sky pipeline independently of material shading and blending.
 * @param hdr Whether the view stores linear HDR pixels.
 * @param screenOutputs Mask of the allocated screen-space lighting attachments.
 * @param samples Raster sample count of the destination.
 * @return The cached Metal sky pipeline.
 */
id<MTLRenderPipelineState>
MetalDevice::SkyPipeline(bool hdr, unsigned screenOutputs, unsigned samples) {
    auto& pipeline = sky_pipelines_[std::countr_zero(samples)][2 * screenOutputs + unsigned(hdr)];
    if (!pipeline) {
        // A single fragment function serves every attachment mask with the same output count.
        NSString* name = [NSString stringWithFormat:@"SkyFragment%d", std::popcount(screenOutputs)];
        pipeline       = Pipeline(
            Function(@"LitVertex"),
            Function(name),
            true,
            false,
            hdr ? MTLPixelFormatRGBA16Float : colorFormat,
            screenOutputs,
            std::nullopt,
            samples);
    }
    return pipeline;
}

/**
 * @brief Cache the normal shader pair with the same output and blend policy as forward shading.
 * @param hdr Whether the target stores extended linear values.
 * @param blend Fixed-function blending selected by the draw.
 * @param samples Actual raster sample count.
 * @param instanced Whether the vertex function reads native instance records.
 * @param colorWrite Whether the pipeline writes color.
 * @param custom Optional custom blending state.
 * @param alphaCoverage Whether fragment alpha controls the multisample mask.
 * @return Pipeline retained by this device.
 */
id<MTLRenderPipelineState> MetalDevice::NormalPipeline(
    bool                       hdr,
    MaterialBlendMode          blend,
    unsigned                   samples,
    bool                       instanced,
    bool                       colorWrite,
    const MaterialCustomBlend* custom,
    bool                       alphaCoverage) {
    const auto key      = 4 * unsigned(blend) + 2 * unsigned(instanced) + unsigned(hdr);
    auto&      pipeline = ColorPipeline(
        normal_pipelines_[std::countr_zero(samples)][key], colorWrite, custom, alphaCoverage);
    if (!pipeline) {
        pipeline = Pipeline(
            Function(instanced ? @"InstancedNormalColorVertex" : @"NormalColorVertex"),
            Function(@"NormalColorFragment"),
            true,
            false,
            hdr ? MTLPixelFormatRGBA16Float : colorFormat,
            0,
            std::nullopt,
            samples,
            false,
            blend,
            colorWrite,
            custom,
            alphaCoverage);
    }
    return pipeline;
}

/**
 * @brief Configure the host CAMetalLayer for the same native device as the renderer.
 * @param surface Native presentation surface supplied by the host.
 */
void MetalDevice::Attach(const Surface& surface) {
    if (surface.Kind() != SurfaceKind::APPLE_LAYER) {
        throw std::invalid_argument("Metal requires a CAMetalLayer surface");
    }
    // Host layer bridged without taking an additional ownership reference.
    id object = (__bridge id)surface.NativeHandle();
    if (![object isKindOfClass:CAMetalLayer.class]) {
        throw std::invalid_argument("The Apple surface is not a CAMetalLayer");
    }
    // Validated Metal drawable producer.
    CAMetalLayer* layer   = object;
    layer.device          = device_;
    layer.pixelFormat     = colorFormat;
    layer.framebufferOnly = YES;
    layer_                = layer;
}

/**
 * @brief Allocate a 2D image with the requested storage and usage.
 * @param size Requested dimensions or storage size for the resource.
 * @param format Native format of the target resource.
 * @param usage Native usage flags for the resource.
 * @param storage Storage backing the resource or staging operation.
 * @param mipmapped Whether the allocated image includes a mip chain.
 * @param samples Raster samples per pixel. Multisample textures have one mip level.
 * @param levels Explicit level count for an authored chain, or zero for automatic allocation.
 * @return The resolved Metal texture, or nil when unavailable.
 */
id<MTLTexture> MetalDevice::GetTexture(
    PixelSize       size,
    MTLPixelFormat  format,
    MTLTextureUsage usage,
    MTLStorageMode  storage,
    bool            mipmapped,
    unsigned        samples,
    NSUInteger      levels) {
    // Size, usage and residency of the image being allocated.
    auto* descriptor       = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                          width:size.width_
                                                                         height:size.height_
                                                                      mipmapped:mipmapped];
    descriptor.usage       = usage;
    descriptor.storageMode = storage;
    if (levels) {
        descriptor.mipmapLevelCount = levels;
    }
    if (samples > 1) {
        descriptor.textureType = MTLTextureType2DMultisample;
        descriptor.sampleCount = samples;
    }
    // Allocated Metal image retained by the caller.
    id<MTLTexture> result = [device_ newTextureWithDescriptor:descriptor];
    if (!result) {
        throw MetalError("Allocating Metal texture failed");
    }
    return result;
}

/**
 * @brief Prepare the Metal 3D lookup without staging mip levels or converting its color space.
 * @param lookup Immutable byte or half-float RGB volume.
 * @return Native volume retained in the renderer cache.
 */
id<MTLTexture> MetalDevice::GetLookup(const std::shared_ptr<const ColorLut>& lookup) {
    if (const auto entry = lookups_.find(lookup); entry != lookups_.end()) {
        return entry->second;
    }
    const NSUInteger size       = lookup->Size();
    const bool       hdr        = lookup->IsHalfFloat();
    auto*            descriptor = [[MTLTextureDescriptor alloc] init];
    descriptor.textureType      = MTLTextureType3D;
    descriptor.pixelFormat      = hdr ? MTLPixelFormatRGBA16Float : MTLPixelFormatRGBA8Unorm;
    descriptor.width            = size;
    descriptor.height           = size;
    descriptor.depth            = size;
    descriptor.storageMode      = MTLStorageModeShared;
    descriptor.usage            = MTLTextureUsageShaderRead;
    id<MTLTexture> texture      = [device_ newTextureWithDescriptor:descriptor];
    if (!texture) {
        throw MetalError("Allocating Metal color LUT failed");
    }
    const NSUInteger row = size * (hdr ? 8 : 4);
    [texture replaceRegion:MTLRegionMake3D(0, 0, 0, size, size, size)
               mipmapLevel:0
                     slice:0
                 withBytes:lookup->Texels().data()
               bytesPerRow:row
             bytesPerImage:row * size];
    return lookups_.emplace(lookup, texture).first->second;
}

/**
 * @brief Use the host output or a size-matched intermediate image.
 * @param target Render target receiving the pass output.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return Cached attachments associated with the recorded target.
 */
TargetImages& MetalDevice::Images(unsigned target, const Frame& frame) {
    const auto& image = frame.targets_[target].image_;
    return image ? retained_targets_[image] : targets_[target];
}

/**
 * @brief Resolves the render target’s color texture, including the supplied output surface.
 * @param target Frame target index. The planned output selects the supplied texture.
 * @param frame Frame data for the current submission.
 * @param output Caller-supplied color texture used for a transient final target.
 * @return Borrowed target color texture, or nil if the target has no color texture.
 */
id<MTLTexture>
MetalDevice::ColorTexture(unsigned target, const Frame& frame, id<MTLTexture> output) {
    if (target == frame.output_target_ && !frame.HasRetainedOutput()) {
        return output;
    }
    // Cached color attachment for this intermediate slot.
    auto& color = Images(target, frame).color_;
    // Extent used to validate or replace the cached image.
    const auto& attachment = frame.targets_[target];
    const auto  size       = attachment.size_;
    const auto  format     = attachment.hdr_ ? MTLPixelFormatRGBA16Float : colorFormat;
    const bool  mipmapped  = attachment.transmission_backdrop_ && size != PixelSize{1, 1};
    if (!color || color.pixelFormat != format || color.width != unsigned(size.width_) ||
        color.height != unsigned(size.height_) || (color.mipmapLevelCount > 1) != mipmapped) {
        color = GetTexture(
            size,
            format,
            MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead,
            MTLStorageModePrivate,
            mipmapped);
    }
    return color;
}

/**
 * @brief Reuse a target's depth image until its extent changes.
 * @param target Render target receiving the pass output.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return The resolved Metal texture, or nil when unavailable.
 */
id<MTLTexture> MetalDevice::DepthTexture(unsigned target, const Frame& frame) {
    // Cached depth attachment for this frame target.
    auto& depth = Images(target, frame).depth_;
    // Extent used to validate or replace the cached image.
    const auto& attachment = frame.targets_[target];
    const auto  size       = attachment.size_;
    const auto  usage =
        MTLTextureUsageRenderTarget |
        (attachment.sample_depth_ ? MTLTextureUsageShaderRead : MTLTextureUsageUnknown);
    if (!depth || depth.width != unsigned(size.width_) || depth.height != unsigned(size.height_) ||
        (depth.usage & usage) != usage) {
        depth = GetTexture(size, depthFormat, usage);
    }
    return depth;
}

/**
 * @brief Sample the retained opaque depth attachment after ending the scene encoder.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param pass Recorded pass configuration and resource references.
 */
void MetalDevice::PreviewDepth(
    const Frame&            frame,
    id<MTLCommandBuffer>    commands,
    id<MTLTexture>          output,
    const DepthPreviewPass& pass) {
    const auto hdr      = frame.targets_[pass.target_].hdr_;
    auto&      pipeline = depth_preview_[hdr];
    if (!pipeline) {
        pipeline = Pipeline(
            Function(@"CompositeVertex"),
            Function(@"DepthPreviewFragment"),
            false,
            false,
            hdr ? MTLPixelFormatRGBA16Float : colorFormat);
    }
    const float planes[]{pass.orthographic_ ? -1.0f : pass.near_plane_, pass.far_plane_};
    DrawFullscreen(
        commands,
        DepthTexture(pass.target_, frame),
        ColorTexture(pass.target_, frame, output),
        pipeline,
        planes);
}

/**
 * @brief Retain one GPU buffer containing vertices followed by the optional index range.
 * @param source Source resource read by the operation.
 * @return The Metal buffer holding the encoded data.
 */
id<MTLBuffer> MetalDevice::GetGeometry(
    const std::shared_ptr<const Geometry>& source,
    bool                                   endpointsOnly) {
    auto& geometries = endpointsOnly ? line_endpoints_ : geometries_;
    // Lookup by shared ownership, independent of raw pointer reuse.
    const auto existing = geometries.find(source);
    if (existing != geometries.end()) {
        return existing->second;
    }
    if (endpointsOnly) {
        const auto    lines  = source->WideLineSegments();
        const auto    size   = lines.size() * sizeof(WideLineEndpoints);
        id<MTLBuffer> buffer = [device_ newBufferWithLength:size
                                                    options:MTLResourceStorageModeShared];
        if (!buffer) {
            throw MetalError("Allocating Metal line endpoints failed");
        }
        WriteWideLineEndpoints(lines, {static_cast<std::byte*>(buffer.contents), size});
        return geometries.emplace(source, buffer).first->second;
    }
    // Immutable vertex bytes copied at the first GPU use.
    const auto vertices = VertexBytes(*source);
    // Index bytes are stored directly after the vertex range at an aligned offset.
    const auto indexBytes   = MeshIndexBytes(*source);
    const auto skin         = source->SkinVertices();
    const auto secondaryUvs = source->PointUvs().empty() ? std::as_bytes(source->SecondaryUvs())
                                                         : std::as_bytes(source->PointUvs());
    const auto colors       = source->Colors();
    const auto skinOffset   = vertices.size_bytes() + indexBytes;
    const auto uvOffset     = skinOffset + skin.size_bytes();
    const auto colorOffset  = uvOffset + secondaryUvs.size_bytes();
    // GPU copy of the geometry, shared for the initial upload.
    id<MTLBuffer> buffer = [device_ newBufferWithLength:colorOffset + colors.size_bytes()
                                                options:MTLResourceStorageModeShared];
    if (!buffer) {
        throw MetalError("Allocating Metal geometry buffer failed");
    }
    // Byte-addressable pointer to both ranges of the Metal buffer.
    auto* storage = static_cast<std::byte*>(buffer.contents);
    std::memcpy(storage, vertices.data(), vertices.size_bytes());
    WriteMeshIndices(*source, storage + vertices.size_bytes());
    if (!skin.empty()) {
        std::memcpy(storage + skinOffset, skin.data(), skin.size_bytes());
    }
    if (!secondaryUvs.empty()) {
        std::memcpy(storage + uvOffset, secondaryUvs.data(), secondaryUvs.size_bytes());
    }
    if (!colors.empty()) {
        std::memcpy(storage + colorOffset, colors.data(), colors.size_bytes());
    }
    return geometries.emplace(source, buffer).first->second;
}

/**
 * @brief Upload color maps once per device and return white for an empty map.
 * @param binding Material map with optional coordinates over the original image.
 * @param blit Native blit encoder for a first upload with mipmaps.
 * @return The shader-readable Metal texture.
 */
id<MTLTexture> MetalDevice::MaterialTexture(
    const std::shared_ptr<const Texture>& binding,
    id<MTLBlitCommandEncoder>             blit) {
    const auto& source = Texture::ImageSource(binding);
    if (!source) {
        return white_;
    }
    // Cached GPU image for this CPU texture owner.
    const auto existing = textures_.find(source);
    if (existing != textures_.end()) {
        return existing->second;
    }
    // Original CPU image and extent used for a fresh upload.
    const auto& image = source->GetImage();
    // Pick a format that applies the source transfer function during texture sampling.
    const auto format = source->IsRgba16f() ? MTLPixelFormatRGBA16Float
                        : source->ColorSpace() == TextureColorSpace::SRGB
                            ? MTLPixelFormatRGBA8Unorm_sRGB
                            : MTLPixelFormatRGBA8Unorm;
    // Authored levels do not require a separate GPU blit encoder or automatic generation.
    const auto mipImages = source->MipImages();
    const bool generate =
        mipImages.empty() && source->Sampling().mipmap_ != TextureSampling::Mipmap::NONE;
    if (generate && !blit) {
        throw MetalError("Material texture mipmaps must be prepared before rendering");
    }
    id<MTLTexture> result = GetTexture(
        image.size_,
        format,
        MTLTextureUsageShaderRead,
        MTLStorageModeShared,
        generate,
        1,
        mipImages.size());
    const auto sourceImages = mipImages.empty() ? std::span{&image, 1} : mipImages;
    for (NSUInteger level = 0; level < sourceImages.size(); ++level) {
        const auto& mip = sourceImages[level];
        // Floating-point sources have one level with eight bytes per texel.
        const auto pixels =
            level == 0 ? source->PixelBytes() : std::as_bytes(std::span{mip.pixels_});
        [result replaceRegion:MTLRegionMake2D(0, 0, mip.size_.width_, mip.size_.height_)
                  mipmapLevel:level
                    withBytes:pixels.data()
                  bytesPerRow:pixels.size() / static_cast<NSUInteger>(mip.size_.height_)];
    }
    if (generate && result.mipmapLevelCount > 1) {
        [blit generateMipmapsForTexture:result];
    }
    return textures_.emplace(source, result).first->second;
}

/**
 * @brief Reuse native sampler state for textures with identical filtering and wrapping.
 * @param source Source resource read by the operation.
 * @return The Metal sampler compatible with the requested sampling mode.
 */
id<MTLSamplerState> MetalDevice::MaterialSampler(const std::shared_ptr<const Texture>& source) {
    const TextureSampling sampling = source ? source->Sampling() : TextureSampling{};
    if (const auto existing = samplers_.find(sampling); existing != samplers_.end()) {
        return existing->second;
    }
    const auto address = [](TextureSampling::Wrap wrap) {
        switch (wrap) {
        case TextureSampling::Wrap::REPEAT:          return MTLSamplerAddressModeRepeat;
        case TextureSampling::Wrap::MIRRORED_REPEAT: return MTLSamplerAddressModeMirrorRepeat;
        default:                                     return MTLSamplerAddressModeClampToEdge;
        }
    };
    const auto filter = [](TextureSampling::Filter selected) {
        return selected == TextureSampling::Filter::NEAREST ? MTLSamplerMinMagFilterNearest
                                                            : MTLSamplerMinMagFilterLinear;
    };
    auto* descriptor                  = [MTLSamplerDescriptor new];
    descriptor.supportArgumentBuffers = device_.argumentBuffersSupport == MTLArgumentBuffersTier2;
    descriptor.sAddressMode           = address(sampling.wrap_u_);
    descriptor.tAddressMode           = address(sampling.wrap_v_);
    descriptor.minFilter              = filter(sampling.minification_);
    descriptor.magFilter              = filter(sampling.magnification_);
    switch (sampling.mipmap_) {
    case TextureSampling::Mipmap::NONE:
        descriptor.mipFilter = MTLSamplerMipFilterNotMipmapped;
        break;
    case TextureSampling::Mipmap::NEAREST: descriptor.mipFilter = MTLSamplerMipFilterNearest; break;
    case TextureSampling::Mipmap::LINEAR:  descriptor.mipFilter = MTLSamplerMipFilterLinear; break;
    }
    id<MTLSamplerState> state = [device_ newSamplerStateWithDescriptor:descriptor];
    if (!state) {
        throw MetalError("Creating Metal material sampler failed");
    }
    return samplers_.emplace(sampling, state).first->second;
}

/**
 * @brief Bind one forward draw with independent material rows and texture samplers per leaf.
 * @param encoder Active forward render encoder.
 * @param item Material root and immutable draw placement.
 * @param root Draw-wide coverage and auxiliary output flags.
 * @param instanced Whether instance RGB is supplied by the vertex stage.
 * @param rows Reusable storage for descriptors and immutable SVM operands.
 * @throws std::domain_error When indexed resources or exact row offsets are unavailable.
 * @throws std::runtime_error On native buffer allocation failure.
 */
void MetalDevice::BindClosures(
    id<MTLRenderCommandEncoder> encoder,
    const Detail::Draw&         item,
    const LitDraw&              root,
    bool                        instanced,
    std::vector<glm::vec4>&     rows) {
    const auto& set = item.Material().Standard()->closures_;
    if (device_.argumentBuffersSupport != MTLArgumentBuffersTier2 || set->leaves_.empty()) {
        throw std::domain_error("Metal forward shader closures require tier 2 argument buffers");
    }
    if (@available(macOS 13.0, iOS 16.0, tvOS 16.0, visionOS 1.0, *)) {
        /*
         * The argument buffer stores one texture and one sampler ID per
         * view. Sampler states are shared by descriptor, independent of
         * the number of views using that descriptor.
         */
        constexpr auto kViewBytes = 2 * sizeof(MTLResourceID);
        const auto     count      = set->leaves_.size();
        const auto     imageCount = count * 4 + set->masks_.size();
        if (imageCount > device_.maxBufferLength / kViewBytes) {
            throw std::domain_error("Metal closure image table exceeds the device buffer limit");
        }
        const auto table = [device_ newBufferWithLength:imageCount * kViewBytes
                                                options:MTLResourceStorageModeShared];
        if (!table) {
            throw std::runtime_error("Allocating Metal closure images failed");
        }
        auto*      ids  = static_cast<MTLResourceID*>(table.contents);
        const auto bind = [&](const std::shared_ptr<const Texture>& source) {
            const auto image   = MaterialTexture(source);
            const auto sampler = MaterialSampler(source);
            *ids++             = image.gpuResourceID;
            *ids++             = sampler.gpuResourceID;
            [encoder useResource:image usage:MTLResourceUsageRead stages:MTLRenderStageFragment];
        };

        /*
         * The root addresses the leaf descriptors, image table and UV
         * transforms. Both weight and channel programs retain their local
         * view indices and share the same two bases at execution time.
         */
        rows.resize(1 + count);
        rows[0] = {float(count), float(count * 4), 0, 0};
        /*
         * Metal uses local view indices directly. Place the shared block
         * immediately after the directory, before any per-leaf parameters.
         */
        const auto* signals = set->AppendFragmentSignals(rows);
        if (signals) {
            rows[0].w = float(signals->code_.size());
        }
        auto packet = item;
        if (instanced) {
            packet.instance_tint_ = {1, 1, 1};
        }
        for (std::size_t i = 0; i < count; ++i) {
            const auto& leaf = set->leaves_[i];
            packet.material_ = DrawMaterial{
                std::shared_ptr<const MeshMaterial>{set, &leaf.material_}
            };
            LitDraw data{packet};
            for (unsigned slot = 0; slot < 4; ++slot) {
                bind(data.Map(slot));
            }
            data.parameters_[5].z = root.parameters_[5].z;
            data.parameters_[7].w = root.parameters_[7].w;
            data.parameters_[LitDraw::uv_offset_ + 1].w =
                root.parameters_[LitDraw::uv_offset_ + 1].w;
            const auto  start   = rows.size();
            const auto& angular = leaf.forward_response_
                                      ? leaf.forward_response_
                                      : leaf.material_.Standard()->view_response_;
            rows.insert(rows.end(), data.parameters_.begin(), data.parameters_.end());
            if (signals) {
                const auto& output = signals->outputs_[i];
                if (angular) {
                    output.Pack(*angular, std::span{rows}.last<LitDraw::angular_rows_>());
                }
                rows[1 + i] = {
                    float(start),
                    leaf.forward_weight_,
                    float(output.weight_),
                    output.weight_ < 0 ? 0.f : -1.f};
                continue;
            }
            if (angular && angular->HasPrograms()) {
                rows.resize(start + LitDraw::angular_offset_ + angular->TraceRows());
                angular->PackTrace(std::span{rows}.last(angular->TraceRows()));
            }
            const auto code = leaf.ForwardRows();
            rows[1 + i]     = {
                float(start), leaf.forward_weight_, float(rows.size()), float(code.size())};
            rows.insert(rows.end(), code.begin(), code.end());
        }
        /*
         * Keep a distinct pair of transform rows for every sampled view.
         * MaterialTexture reuses the native image across transformed views.
         */
        rows[0].z               = float(rows.size());
        const bool secondaryUvs = !item.geometry_->SecondaryUvs().empty();
        for (const auto& mask : set->masks_) {
            bind(mask);
            const auto uv = PackTextureUv(mask, secondaryUvs);
            rows.insert(rows.end(), uv.begin(), uv.end());
        }
        if (rows.size() >= (1u << 24)) {
            throw std::domain_error("Metal forward closure buffer exceeds exact SVM addressing");
        }
        if (rows.size() > device_.maxBufferLength / sizeof(glm::vec4)) {
            throw std::domain_error("Metal closure parameters exceed the device buffer limit");
        }
        [encoder setFragmentBuffer:table offset:0 atIndex:7];
        const auto bytes = rows.size() * sizeof(glm::vec4);
        if (bytes <= kInlineBytes) {
            [encoder setFragmentBytes:rows.data() length:bytes atIndex:0];
        } else {
            const auto buffer = [device_ newBufferWithBytes:rows.data()
                                                     length:bytes
                                                    options:MTLResourceStorageModeShared];
            if (!buffer) {
                throw std::runtime_error("Allocating Metal closure parameters failed");
            }
            [encoder setFragmentBuffer:buffer offset:0 atIndex:0];
        }
    } else {
        throw std::domain_error("Metal forward shader closures require resource IDs");
    }
}

/**
 * @brief Schedule missing mip chains before the render encoders sample them.
 * @param frame Recorded frame and the resources referenced by its passes.
 */
void MetalDevice::PrepareTextureMipmaps(const Frame& frame) {
    // Commit uploads independently so a failed render cannot leave cached mip levels uninitialized.
    id<MTLCommandBuffer>      uploads = nil;
    id<MTLBlitCommandEncoder> blit    = nil;
    const auto                prepare = [&](const std::shared_ptr<const Texture>& binding) {
        // Parameterized bindings share the mip chain of their underlying image.
        const auto& source = Texture::ImageSource(binding);
        if (!source || source->Sampling().mipmap_ == TextureSampling::Mipmap::NONE ||
            !source->MipImages().empty() || textures_.contains(source)) {
            return;
        }
        if (!blit) {
            uploads = [queue_ commandBuffer];
            blit    = [uploads blitCommandEncoder];
            if (!blit) {
                throw MetalError("Creating Metal texture upload encoder failed");
            }
        }
        static_cast<void>(MaterialTexture(source, blit));
    };
    try {
        // Stage missing mip chains before opening an encoder that samples material textures; blit
        // and render encoders cannot overlap.
        const MeshMaterial* lastMaterial = nullptr;
        for (const auto& item : frame.draws_) {
            const auto& material = item.Material();
            // All placement packets of one frozen material use the same authored mip sources.
            if (&material == lastMaterial) {
                continue;
            }
            lastMaterial = &material;
            prepare(material.map_);
            const auto* standard = material.Standard();
            const auto* phong    = material.Phong();
            const auto* lambert  = material.Diffuse();
            const auto* toon     = material.Toon();
            const auto* matcap   = material.Matcap();
            const auto* settings = material.Surface();
            if (!settings) {
                if (material.MappedUnlit()) {
                    const auto& basic = material.unlit_;
                    prepare(material.AlphaMap());
                    prepare(basic.light_map_);
                    if (basic.ao_map_intensity_ != 0.0f) {
                        prepare(basic.ao_map_);
                    }
                }
                continue;
            }
            const auto& surface = *settings;
            prepare(surface.normal_map_ ? surface.normal_map_ : surface.bump_map_);
            prepare(surface.emissive_map_);
            prepare(surface.displacement_map_);
            prepare(material.AlphaMap());
            if (standard) {
                if (standard->closures_) {
                    for (const auto& leaf : standard->closures_->leaves_) {
                        const auto& value      = leaf.material_;
                        const auto& parameters = *value.Standard();
                        prepare(value.map_);
                        prepare(
                            parameters.normal_map_ ? parameters.normal_map_ : parameters.bump_map_);
                        prepare(parameters.emissive_map_);
                        prepare(parameters.metallic_roughness_map_);
                    }
                    for (const auto& mask : standard->closures_->masks_) {
                        prepare(mask);
                    }
                }
                prepare(standard->metallic_roughness_map_);
                prepare(standard->ao_map_);
                prepare(standard->specular_intensity_map_);
                prepare(standard->specular_color_map_);
                prepare(material_data_.Get(MaterialDataLayout{standard}));
                if (standard->clearcoat_ > 0) {
                    prepare(standard->clearcoat_map_);
                    prepare(standard->clearcoat_roughness_map_);
                    prepare(standard->clearcoat_normal_map_);
                }
                prepare(standard->transmission_map_);
                prepare(standard->thickness_map_);
            } else if (phong) {
                prepare(phong->specular_map_);
                if (phong->light_map_intensity_ != 0.0f) {
                    prepare(phong->light_map_);
                }
                if (phong->ao_map_intensity_ != 0.0f) {
                    prepare(phong->ao_map_);
                }
            } else if (lambert) {
                prepare(lambert->ao_map_);
                prepare(lambert->light_map_);
                if (toon) {
                    prepare(toon->gradient_map_);
                } else if (lambert->env_map_ && lambert->reflectivity_ != 0.0f) {
                    prepare(lambert->specular_map_);
                }
            } else if (matcap) {
                prepare(matcap->matcap_);
            }
        }
        for (const auto& operation : frame.passes_) {
            if (const auto* effect = std::get_if<PostProcessPass>(&operation)) {
                prepare(effect->EffectTexture());
            } else if (const auto* shader = std::get_if<ShaderPass>(&operation)) {
                for (const auto& texture : shader->options_->textures_) {
                    prepare(texture);
                }
            } else if (const auto* mix = std::get_if<TransitionPass>(&operation)) {
                prepare(mix->mask_);
            } else if (const auto* outline = std::get_if<OutlinePass>(&operation)) {
                prepare(outline->pattern_);
            }
        }
    } catch (...) {
        if (blit) {
            [blit endEncoding];
            [uploads commit];
        }
        throw;
    }
    if (blit) {
        [blit endEncoding];
        [uploads commit];
    }
}

/**
 * @brief Encode a scene pass with fresh color and depth.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param pass Recorded pass configuration and resource references.
 * @param residentShadow Light-space plan whose atlas is still available.
 * @param meshes Writable placement and deformation pages owned by this submission.
 */
void MetalDevice::Draw(
    const Frame&         frame,
    id<MTLCommandBuffer> commands,
    id<MTLTexture>       output,
    const DrawPass&      pass,
    const ShadowPlan*&   residentShadow,
    MetalMeshStream&     meshes) {
    id<MTLTexture> shadows = nil;
    if (pass.shadows_) {
        // Use the same light-space depth for every sample until another View updates the atlas.
        if (pass.shadows_ != residentShadow) {
            shadows        = DrawShadows(frame, *pass.shadows_, commands, meshes);
            residentShadow = pass.shadows_;
        } else {
            shadows = shadow_atlas_;
        }
    }
    const auto  end            = pass.first_ + pass.count_;
    const auto& screenLighting = pass.screen_lighting_;
    const auto  boundary =
        screenLighting ? screenLighting->opaque_end_ : pass.transmission_start_.value_or(end);
    auto samples = frame.targets_[pass.target_].samples_;
    while (samples > 1 && ![device_ supportsTextureSampleCount:samples]) {
        samples >>= 1;
    }
    if (pass.HasUniformTransmissionBackdrop()) {
        // An empty opaque prefix contributes only the clear. Keep one depth-tested render pass
        // so multisampling can resolve directly from tile memory.
        const auto format   = ColorTexture(pass.target_, frame, output).pixelFormat;
        const auto backdrop = UniformBackdrop(commands, format, pass.clear_color_);
        DrawSceneRange(
            frame, commands, output, pass, samples, backdrop, shadows, end, true, nullptr, meshes);
        return;
    }
    if (pass.transmission_source_ && !screenLighting) {
        // An existing backdrop lets the complete camera draw share one render encoder.
        const auto source   = *pass.transmission_source_;
        const auto backdrop = CaptureBackdrop(
            commands,
            ColorTexture(source, frame, output),
            pass.clip_,
            frame.SamplesResolvedTransmission(pass));
        DrawSceneRange(
            frame, commands, output, pass, samples, backdrop, shadows, end, true, nullptr, meshes);
        return;
    }
    const auto* emitters = screenLighting ? screenLighting->emitters_.get() : nullptr;
    DrawSceneRange(
        frame, commands, output, pass, samples, nil, shadows, boundary, true, emitters, meshes);
    if (screenLighting) {
        const auto opaque = ColorTexture(pass.target_, frame, output);
        // GI gathers into a separate image, so it can read opaque color directly without SSR.
        const auto source =
            screenLighting->reflections_ ? CaptureBackdrop(commands, opaque, pass.clip_) : opaque;
        if (screenLighting->reflections_) {
            ResolveScreenReflections(frame, commands, output, source, pass);
        }
        if (screenLighting->indirect_) {
            ResolveScreenDiffuse(frame, commands, output, source, pass, false, emitters);
        }
        if (screenLighting->occlusion_) {
            ResolveScreenDiffuse(frame, commands, output, nil, pass, true, nullptr);
        }
    }
    // Resolve screen lighting before borrowing the shared refraction texture for the glass range.
    if (boundary < end) {
        const auto backdrop =
            pass.transmission_start_
                ? CaptureBackdrop(
                      commands,
                      ColorTexture(pass.transmission_source_.value_or(pass.target_), frame, output),
                      pass.clip_)
                : nil;
        DrawSceneRange(
            frame,
            commands,
            output,
            pass,
            samples,
            backdrop,
            shadows,
            boundary,
            false,
            nullptr,
            meshes);
    }
}

/**
 * @brief Build a backdrop mip chain, copying level zero only when required.
 * @param commands Native command recording context for the current frame.
 * @param source Source resource read by the operation.
 * @param clip Clip rectangle in the destination coordinate space.
 * @param reuseSource Whether this full-size auxiliary source has its own mip storage.
 * @return The resolved Metal texture, or nil when unavailable.
 */
id<MTLTexture> MetalDevice::CaptureBackdrop(
    id<MTLCommandBuffer> commands,
    id<MTLTexture>       source,
    PixelRect            clip,
    bool                 reuseSource) {
    if (reuseSource) {
        // The resolve encoder has already written the whole base mip. This separate image is
        // never bound as a color attachment during the following transmission draws.
        if (source.mipmapLevelCount > 1) {
            id<MTLBlitCommandEncoder> mipmaps = [commands blitCommandEncoder];
            [mipmaps generateMipmapsForTexture:source];
            [mipmaps endEncoding];
        }
        return source;
    }
    if (!backdrop_ || backdrop_.width != unsigned(clip.width_) ||
        backdrop_.height != unsigned(clip.height_) || backdrop_.pixelFormat != source.pixelFormat) {
        backdrop_ = GetTexture(
            clip.Size(),
            source.pixelFormat,
            MTLTextureUsageShaderRead,
            MTLStorageModePrivate,
            true);
    }
    id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
    [blit copyFromTexture:source
              sourceSlice:0
              sourceLevel:0
             sourceOrigin:MTLOriginMake(clip.x_, clip.y_, 0)
               sourceSize:MTLSizeMake(clip.width_, clip.height_, 1)
                toTexture:backdrop_
         destinationSlice:0
         destinationLevel:0
        destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit generateMipmapsForTexture:backdrop_];
    [blit endEncoding];
    return backdrop_;
}

/**
 * @brief Prepare a clear-only backdrop without copying the View or generating a mip chain.
 * @param commands Command buffer that orders writes and reads for the one-texel texture.
 * @param format Native format of the scene's color attachment.
 * @param color Straight-linear color, premultiplied before the texel is initialized.
 * @return An owned device texture sampled by the scene encoder.
 */
id<MTLTexture>
MetalDevice::UniformBackdrop(id<MTLCommandBuffer> commands, MTLPixelFormat format, Color color) {
    const auto premultiplied = AsMetal(color);
    if (premultiplied.red == 0 && premultiplied.green == 0 && premultiplied.blue == 0 &&
        premultiplied.alpha == 0) {
        // Zero is represented exactly in either format and never needs a command-buffer write.
        if (!transparent_backdrop_) {
            auto texture = GetTexture(
                {1, 1}, MTLPixelFormatRGBA8Unorm, MTLTextureUsageShaderRead, MTLStorageModeShared);
            constexpr std::array<std::uint8_t, 4> kTransparent{};
            [texture replaceRegion:MTLRegionMake2D(0, 0, 1, 1)
                       mipmapLevel:0
                         withBytes:kTransparent.data()
                       bytesPerRow:kTransparent.size()];
            transparent_backdrop_ = texture;
        }
        return transparent_backdrop_;
    }

    auto& texture = uniform_backdrops_[format == MTLPixelFormatRGBA16Float];
    if (!texture || texture.pixelFormat != format) {
        texture =
            GetTexture({1, 1}, format, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    }
    // Use the same native clear conversion as the main attachment. Later passes on this queue
    // may reuse the texture only after earlier passes have sampled it.
    auto* descriptor       = [MTLRenderPassDescriptor renderPassDescriptor];
    auto* attachment       = descriptor.colorAttachments[0];
    attachment.texture     = texture;
    attachment.loadAction  = MTLLoadActionClear;
    attachment.storeAction = MTLStoreActionStore;
    attachment.clearColor  = premultiplied;
    auto encoder           = [commands renderCommandEncoderWithDescriptor:descriptor];
    if (!encoder) {
        throw MetalError("Creating Metal uniform transmission backdrop encoder failed");
    }
    [encoder endEncoding];
    return texture;
}

/**
 * @brief Replace the opaque environment specular with successful screen-space hits.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param source Source resource read by the operation.
 * @param pass Recorded pass configuration and resource references.
 */
void MetalDevice::ResolveScreenReflections(
    const Frame&         frame,
    id<MTLCommandBuffer> commands,
    id<MTLTexture>       output,
    id<MTLTexture>       source,
    const DrawPass&      pass) {
    const auto                     target  = ColorTexture(pass.target_, frame, output);
    const auto&                    history = pass.screen_lighting_->reflection_history_;
    const ScreenReflectionUniforms parameters{pass, frame.lighting_[pass.lighting_]};
    const auto                     depth       = DepthTexture(pass.target_, frame);
    const auto                     environment = pass.environment_target_
                                                     ? ColorTexture(*pass.environment_target_, frame, output)
                                                     : MaterialTexture(pass.environment_);
    const auto                     sampler     = MaterialSampler(pass.environment_);
    const auto                     draw        = [&](id<MTLTexture> destination,
                          id<MTLTexture> input,
                          bool           composite,
                          MTLLoadAction  load) {
        auto& pipelines = composite ? reflection_composites_ : reflection_traces_;
        auto& pipeline = pipelines[destination.pixelFormat == MTLPixelFormatRGBA16Float];
        if (!pipeline) {
            pipeline = Pipeline(
                Function(@"CompositeVertex"),
                Function(
                    composite ? @"ScreenReflectionResolveFragment" : @"ScreenReflectionFragment"),
                false,
                false,
                destination.pixelFormat);
        }
        auto* descriptor  = [MTLRenderPassDescriptor renderPassDescriptor];
        auto* color       = descriptor.colorAttachments[0];
        color.texture     = destination;
        color.loadAction  = load;
        color.storeAction = MTLStoreActionStore;
        const auto encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
        [encoder setRenderPipelineState:pipeline];
        [encoder setFragmentBytes:&parameters length:sizeof(parameters) atIndex:0];
        if (!composite) {
            BindWorldEmission(encoder, pass.screen_lighting_->reflection_emitters_.get());
        }
        [encoder setFragmentTexture:source atIndex:0];
        [encoder setFragmentTexture:depth atIndex:1];
        [encoder setFragmentTexture:screen_surface_ atIndex:2];
        [encoder setFragmentTexture:reflection_response_ atIndex:3];
        [encoder setFragmentTexture:environment atIndex:4];
        [encoder setFragmentTexture:input atIndex:5];
        [encoder setFragmentSamplerState:sampler atIndex:0];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
    };
    if (history) {
        const auto atlas = ColorTexture(history->target_, frame, output);
        const auto previous =
            history->previous_ ? ColorTexture(*history->previous_, frame, output) : source;
        draw(atlas, previous, false, MTLLoadActionDontCare);
        draw(target, atlas, true, MTLLoadActionDontCare);
    } else {
        // Direct reflection discards missed rays, leaving their existing IBL contribution intact.
        draw(target, source, false, MTLLoadActionLoad);
    }
}

/**
 * @brief Bind one native record store for both the diffuse gather and the specular trace.
 * @param encoder Active pass with its emitter input at fragment buffer one.
 * @param emission World emitter and visibility records, or null for the screen-only shader.
 */
void MetalDevice::BindWorldEmission(
    id<MTLRenderCommandEncoder> encoder,
    const EmissiveLighting*     emission) {
    const glm::vec4 empty{0};
    const auto      records = emission ? emission->Packed() : std::span<const glm::vec4>{&empty, 1};
    if (records.size_bytes() <= 4096) {
        // Metal copies inline bytes into the current command's argument storage.
        [encoder setFragmentBytes:records.data() length:records.size_bytes() atIndex:1];
        return;
    }
    // A command buffer retains its old allocation while a different View publishes fresh records.
    if (!emissive_records_ || emissive_records_.length != records.size_bytes() ||
        std::memcmp(emissive_records_.contents, records.data(), records.size_bytes()) != 0) {
        const auto replacement = [device_ newBufferWithBytes:records.data()
                                                      length:records.size_bytes()
                                                     options:MTLResourceStorageModeShared];
        if (!replacement) {
            throw MetalError("Allocating Metal emitter geometry failed");
        }
        emissive_records_ = replacement;
    }
    [encoder setFragmentBuffer:emissive_records_ offset:0 atIndex:1];
}

/**
 * @brief Trace and resolve a half-resolution diffuse bounce or ambient obscurance.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param source Source resource read by the operation.
 * @param pass Recorded pass configuration and resource references.
 * @param occlusion Ambient occlusion data supplied to the current pass.
 * @param emission Emissive contribution used by the pass.
 */
void MetalDevice::ResolveScreenDiffuse(
    const Frame&            frame,
    id<MTLCommandBuffer>    commands,
    id<MTLTexture>          output,
    id<MTLTexture>          source,
    const DrawPass&         pass,
    bool                    occlusion,
    const EmissiveLighting* emission) {
    const auto  target         = ColorTexture(pass.target_, frame, output);
    const auto  depth          = DepthTexture(pass.target_, frame);
    const auto& lighting       = frame.lighting_[pass.lighting_];
    const auto& screenLighting = *pass.screen_lighting_;
    const auto  radius =
        occlusion ? screenLighting.occlusion_->radius_ : screenLighting.indirect_->max_distance_;
    const auto tolerance =
        occlusion ? screenLighting.occlusion_->bias_ : screenLighting.indirect_->thickness_;
    const auto strength =
        occlusion ? screenLighting.occlusion_->strength_ : screenLighting.indirect_->strength_;
    const int downsample =
        occlusion ? screenLighting.occlusion_->downsample_ : screenLighting.indirect_->downsample_;
    const auto& projection = lighting.world_to_clip_;
    const float pixelScale =
        0.5f * pass.clip_.height_ *
        glm::length(glm::vec3{projection[0][1], projection[1][1], projection[2][1]});
    const bool horizon = occlusion && screenLighting.occlusion_->horizon_visibility_;
    ScreenSpaceIndirectLightUniforms uniforms{
        lighting.world_to_clip_,
        glm::inverse(lighting.world_to_clip_),
        {screenLighting.near_plane_,screenLighting.far_plane_,                             radius,tolerance                                                                                                                                                                                                     },
        {                  strength,          horizon ? -pixelScale : pixelScale,                                                               float(downsample),         0},
        { lighting.eye_direction_.w,
                                            screenLighting.history_ ? screenLighting.history_->ray_rotation_ : 0.0f,
                                            !occlusion && screenLighting.indirect_->screen_diffuse_multibounce_ ? 1.0f : 0.0f,
                                            0                                                                                                                                                                  }
    };

    // Round up so the last row and column of odd-sized Views have a gather sample.
    const PixelSize size{
        (pass.clip_.width_ + downsample - 1) / downsample,
        (pass.clip_.height_ + downsample - 1) / downsample};
    constexpr auto gatherFormat = MTLPixelFormatRGBA16Float;
    const auto     resize       = [&](id<MTLTexture> __strong& texture) {
        if (!texture || texture.width != unsigned(size.width_) ||
            texture.height != unsigned(size.height_)) {
            texture = GetTexture(
                size, gatherFormat, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
        }
    };
    auto& diffuse  = screen_diffuse_[occlusion];
    auto& filtered = filtered_diffuse_[downsample == 4];
    resize(diffuse);
    resize(filtered);
    auto& filter = diffuse_filter_[occlusion];
    if (!filter) {
        filter = Pipeline(
            Function(@"CompositeVertex"),
            Function(
                occlusion ? @"AmbientOcclusionFilterFragment" : @"IndirectLightFilterFragment"),
            false,
            false,
            gatherFormat);
    }
    auto& gather = diffuse_gather_[occlusion];
    if (!gather) {
        gather = Pipeline(
            Function(@"CompositeVertex"),
            Function(
                occlusion ? @"AmbientOcclusionGatherFragment" : @"IndirectLightGatherFragment"),
            false,
            false,
            gatherFormat);
    }
    auto& resolve =
        diffuse_resolve_[2 * unsigned(occlusion) + unsigned(frame.targets_[pass.target_].hdr_)];
    if (!resolve) {
        resolve = Pipeline(
            Function(@"CompositeVertex"),
            Function(
                occlusion ? @"AmbientOcclusionResolveFragment" : @"IndirectLightResolveFragment"),
            false,
            false,
            target.pixelFormat,
            0,
            occlusion ? MTLBlendOperationReverseSubtract : MTLBlendOperationAdd);
    }
    // Queue ordering guarantees all readers finish before the scratch images are reused.
    const auto encode = [&](id<MTLTexture>             destination,
                            id<MTLTexture>             input,
                            id<MTLRenderPipelineState> pipeline,
                            MTLLoadAction              load) {
        auto* descriptor   = [MTLRenderPassDescriptor renderPassDescriptor];
        auto* color        = descriptor.colorAttachments[0];
        color.texture      = destination;
        color.loadAction   = load;
        color.storeAction  = MTLStoreActionStore;
        const auto encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
        [encoder setRenderPipelineState:pipeline];
        [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:0];
        if (!occlusion && pipeline == gather) {
            BindWorldEmission(encoder, emission);
        }
        [encoder setFragmentTexture:input atIndex:0];
        [encoder setFragmentTexture:depth atIndex:1];
        [encoder setFragmentTexture:screen_surface_ atIndex:2];
        [encoder setFragmentTexture:(occlusion ? ambient_response_ : diffuse_response_) atIndex:3];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
    };
    encode(diffuse, source, gather, MTLLoadActionDontCare);
    encode(filtered, diffuse, filter, MTLLoadActionDontCare);
    if (!occlusion) {
        // Diffuse rays use wider separable filtering. AO fits both axes into one gather pass.
        uniforms.resolve_.w = 1;
        encode(diffuse, filtered, filter, MTLLoadActionDontCare);
    }
    auto resolved = occlusion ? filtered : diffuse;
    if (!occlusion && screenLighting.history_) {
        const auto& history = *screenLighting.history_;
        if (!indirect_history_) {
            indirect_history_ = Pipeline(
                Function(@"CompositeVertex"),
                Function(@"IndirectHistoryFragment"),
                false,
                false,
                gatherFormat);
        }
        resolved = ColorTexture(history.target_, frame, output);
        const auto previous =
            history.previous_ ? ColorTexture(*history.previous_, frame, output) : diffuse;
        const IndirectHistoryUniforms data{
            history.previous_projection_,
            uniforms.clip_to_world_,
            history.previous_eye_weight_,
            {glm::vec3{lighting.camera_}, float(downsample)}
        };
        auto* descriptor   = [MTLRenderPassDescriptor renderPassDescriptor];
        auto* color        = descriptor.colorAttachments[0];
        color.texture      = resolved;
        color.loadAction   = MTLLoadActionDontCare;
        color.storeAction  = MTLStoreActionStore;
        const auto encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
        [encoder setRenderPipelineState:indirect_history_];
        [encoder setFragmentBytes:&data length:sizeof(data) atIndex:0];
        [encoder setFragmentTexture:diffuse atIndex:0];
        [encoder setFragmentTexture:depth atIndex:1];
        [encoder setFragmentTexture:screen_surface_ atIndex:2];
        [encoder setFragmentTexture:previous atIndex:3];
        [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        [encoder endEncoding];
    }
    encode(target, resolved, resolve, MTLLoadActionLoad);
}

/**
 * @brief Use the same palette input layout for the color and shadow vertex stages.
 * @param encoder Native command encoder used to record this operation.
 * @param item Recorded item processed by this operation.
 * @param buffer Buffer that stores input or output data for the operation.
 * @param meshes Submission stream keeping the palette live across raster passes.
 */
void MetalDevice::BindSkin(
    id<MTLRenderCommandEncoder>      encoder,
    const XOS::Nerion::Detail::Draw& item,
    id<MTLBuffer>                    buffer,
    MetalMeshStream&                 meshes) {
    const auto          paletteData = item.Palette();
    const std::uint32_t skinned     = !paletteData.empty();
    [encoder setVertexBytes:&skinned length:sizeof(skinned) atIndex:7];
    if (skinned) {
        const auto offset =
            item.geometry_->Vertices().size_bytes() + MeshIndexBytes(*item.geometry_);
        [encoder setVertexBuffer:buffer offset:offset atIndex:5];
        meshes.BindPose(device_, encoder, std::as_bytes(paletteData), 6);
    } else {
        [encoder setVertexBuffer:buffer offset:0 atIndex:5];
        constexpr Matrix identity{1};
        [encoder setVertexBytes:&identity length:sizeof(identity) atIndex:6];
    }
}

/**
 * @brief Upload a geometry's relative attribute streams when first used.
 * @param geometry Geometry and draw data referenced by the command.
 * @return The Metal buffer holding the encoded data.
 */
id<MTLBuffer> MetalDevice::MorphBuffer(const std::shared_ptr<const Geometry>& geometry) {
    if (const auto found = morph_buffers_.find(geometry); found != morph_buffers_.end()) {
        return found->second;
    }
    const auto count = MorphTexelCount(*geometry);
    const auto size  = count * sizeof(glm::vec4);
    if (size > device_.maxBufferLength) {
        throw MetalError("Morph deltas exceed the Metal buffer size");
    }
    id<MTLBuffer> buffer = [device_ newBufferWithLength:size options:MTLResourceStorageModeShared];
    if (!buffer) {
        throw MetalError("Allocating the Metal morph buffer failed");
    }
    auto* deltas = static_cast<glm::vec4*>(buffer.contents);
    std::uninitialized_default_construct_n(deltas, count);
    PackMorphDeltas(*geometry, {deltas, count});
    return morph_buffers_.emplace(geometry, buffer).first->second;
}

/**
 * @brief Bind both optional vertex streams together while retaining the primary stride.
 * @param encoder Active geometry encoder.
 * @param geometry Mesh geometry whose alternate UVs follow the skin data.
 * @param buffer Native geometry allocation.
 * @return Bit zero advertises UVs. Bit one advertises linear vertex colors.
 */
float MetalDevice::BindAuxiliaryStreams(
    id<MTLRenderCommandEncoder> encoder,
    const Geometry&             geometry,
    id<MTLBuffer>               buffer) {
    const auto uvOffset = geometry.Vertices().size_bytes() + MeshIndexBytes(geometry) +
                          geometry.SkinVertices().size_bytes();
    const bool hasUvs    = !geometry.SecondaryUvs().empty();
    const bool hasColors = !geometry.Colors().empty();
    // Absent streams keep in-range bindings. The shader branches on their presence before reading.
    const NSUInteger offsets[]{
        hasUvs ? uvOffset : 0, hasColors ? uvOffset + geometry.SecondaryUvs().size_bytes() : 0};
    id<MTLBuffer> const buffers[]{buffer, buffer};
    [encoder setVertexBuffers:buffers offsets:offsets withRange:NSMakeRange(11, 2)];
    return float(unsigned(hasUvs) | (unsigned(hasColors) << 1));
}

/**
 * @brief Bind the geometry's immutable morph data and the draw's active influences.
 * @param encoder Native command encoder used to record this operation.
 * @param item Recorded item processed by this operation.
 * @param fallback Default resource used when the preferred one is unavailable.
 * @param meshes Submission stream for influence tables that exceed the inline limit.
 */
void MetalDevice::BindMorph(
    id<MTLRenderCommandEncoder>      encoder,
    const XOS::Nerion::Detail::Draw& item,
    id<MTLBuffer>                    fallback,
    MetalMeshStream&                 meshes) {
    const auto morph = item.Morph();
    const auto count = static_cast<std::uint32_t>(morph.size());
    [encoder setVertexBytes:&count length:sizeof(count) atIndex:8];
    if (count) {
        if (morph.size_bytes() <= kInlineBytes) {
            [encoder setVertexBytes:morph.data() length:morph.size_bytes() atIndex:9];
        } else {
            // A full position and color pose plus its tint exceeds the inline binding size.
            meshes.BindPose(device_, encoder, std::as_bytes(morph), 9);
        }
        [encoder setVertexBuffer:MorphBuffer(item.geometry_) offset:0 atIndex:10];
    } else {
        constexpr glm::uvec4 empty{};
        [encoder setVertexBytes:&empty length:sizeof(empty) atIndex:9];
        [encoder setVertexBuffer:fallback offset:0 atIndex:10];
    }
}

/**
 * @brief Allocate cached wireframe indices while preserving the ordinary vertex allocation.
 * @param geometry Shared source whose lifetime governs the cache entry.
 * @return Metal storage with one index pair for each triangle edge.
 */
id<MTLBuffer> MetalDevice::WireframeBuffer(const std::shared_ptr<const Geometry>& geometry) {
    if (const auto cached = wireframes_.find(geometry); cached != wireframes_.end()) {
        return cached->second;
    }
    const auto    indices = MakeWireframeIndices(*geometry);
    id<MTLBuffer> buffer  = [device_ newBufferWithBytes:indices.data()
                                                length:indices.size() * sizeof(std::uint32_t)
                                               options:MTLResourceStorageModeShared];
    if (!buffer) {
        throw MetalError("Allocating Metal wireframe indices failed");
    }
    return wireframes_.emplace(geometry, buffer).first->second;
}

/**
 * @brief Upload the position-only shadow index stream when it is first needed.
 * @param geometry Immutable mesh supplying the original position and Morph attributes.
 * @return Shared native index buffer, or nil when the original stream remains preferable.
 */
id<MTLBuffer> MetalDevice::ShadowIndexBuffer(const std::shared_ptr<const Geometry>& geometry) {
    const auto [entry, inserted] = shadow_indices_.try_emplace(geometry, nil);
    if (inserted) {
        const auto indices = MakeShadowIndices(*geometry);
        if (!indices.empty()) {
            entry->second = [device_ newBufferWithBytes:indices.data()
                                                 length:indices.size() * sizeof(std::uint32_t)
                                                options:MTLResourceStorageModeShared];
        }
    }
    return entry->second;
}

/**
 * @brief Submit geometry using its indices when present.
 * @param encoder Native command encoder used to record this operation.
 * @param draw Packet selecting the source geometry and raster topology.
 * @param buffer Buffer that stores input or output data for the operation.
 * @param instances Number of consecutive placements with the same raster state.
 * @param shadowElements Optional elements preserving the original vertex IDs.
 */
void MetalDevice::DrawGeometry(
    id<MTLRenderCommandEncoder>      encoder,
    const XOS::Nerion::Detail::Draw& draw,
    id<MTLBuffer>                    buffer,
    NSUInteger                       instances,
    id<MTLBuffer>                    shadowElements) {
    const auto& geometry  = *draw.geometry_;
    const bool  wireframe = draw.Wireframe();
    const auto  range     = draw.NativeRange(wireframe);
    if (wireframe) {
        // Leave the encoder's vertex streams untouched and use the alternate element buffer.
        buffer = WireframeBuffer(draw.geometry_);
    } else if (shadowElements) {
        buffer = shadowElements;
    }
    // Line loops have their closing index stored in the same immutable index span.
    const auto topology = geometry.UsesLineStrip()           ? MTLPrimitiveTypeLineStrip
                          : (wireframe || geometry.IsLine()) ? MTLPrimitiveTypeLine
                                                             : MTLPrimitiveTypeTriangle;
    if (geometry.Indices().empty() && !wireframe) {
        [encoder drawPrimitives:topology
                    vertexStart:range.first_
                    vertexCount:range.count_
                  instanceCount:instances];
    } else {
        // Alternate wire and shadow streams retain their independent 32-bit layouts.
        const bool alternate = wireframe || shadowElements;
        const bool narrow    = !alternate && UsesShortMeshIndices(geometry);
        const auto base      = alternate ? 0u : geometry.Vertices().size_bytes();
        const auto stride    = narrow ? sizeof(std::uint16_t) : sizeof(std::uint32_t);
        [encoder drawIndexedPrimitives:topology
                            indexCount:range.count_
                             indexType:narrow ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
                           indexBuffer:buffer
                     indexBufferOffset:base + range.first_ * stride
                         instanceCount:instances];
    }
    if (const auto edge = draw.LoopClosure()) {
        // Pages are allocated lazily, and encoded draws retain their page until GPU completion.
        if (next_loop_index_ == kLoopIndexPage) {
            loop_indices_ = [device_ newBufferWithLength:kLoopIndexPage * sizeof(*edge)
                                                 options:MTLResourceStorageModeShared];
            if (!loop_indices_) {
                throw MetalError("Creating a Metal line-loop index page failed");
            }
            next_loop_index_ = 0;
        }
        const auto offset = next_loop_index_++ * sizeof(*edge);
        std::memcpy(
            static_cast<std::byte*>(loop_indices_.contents) + offset, edge->data(), sizeof(*edge));
        [encoder drawIndexedPrimitives:MTLPrimitiveTypeLineStrip
                            indexCount:2
                             indexType:MTLIndexTypeUInt32
                           indexBuffer:loop_indices_
                     indexBufferOffset:offset
                         instanceCount:instances];
    }
}

/**
 * @brief Rasterize the depth atlas into a texture readable by the color pass.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param plan Compiled pass plan to execute.
 * @param commands Native command recording context for the current frame.
 * @param meshes Submission pages shared with the camera raster passes.
 * @return The resolved Metal texture, or nil when unavailable.
 */
id<MTLTexture> MetalDevice::DrawShadows(
    const Frame&         frame,
    const ShadowPlan&    plan,
    id<MTLCommandBuffer> commands,
    MetalMeshStream&     meshes) {
    // A preceding pass in this command buffer or a completed earlier writer can supply depth.
    if (shadow_depth_cache_.MatchOrRemember(frame, plan)) {
        return shadow_atlas_;
    }
    shadow_writer_  = commands;
    const auto size = plan.Extent();
    if (!shadow_atlas_ || shadow_atlas_.width != unsigned(size.width_) ||
        shadow_atlas_.height != unsigned(size.height_)) {
        shadow_atlas_ =
            GetTexture(size, depthFormat, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
    }
    auto* descriptor                       = [MTLRenderPassDescriptor renderPassDescriptor];
    descriptor.depthAttachment.texture     = shadow_atlas_;
    descriptor.depthAttachment.clearDepth  = 1.0;
    descriptor.depthAttachment.loadAction  = MTLLoadActionClear;
    descriptor.depthAttachment.storeAction = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
    if (!encoder) {
        shadow_depth_cache_.Invalidate();
        throw MetalError("Creating Metal shadow atlas encoder failed", commands.error);
    }
    [encoder setDepthStencilState:shadow_depth_state_];
    id<MTLRenderPipelineState> current = nil;
    // Shadow casters use the same fixed vertex slots even when their shaders differ.
    const XOS::Nerion::Detail::Draw* previousCaster = nullptr;
    id<MTLBuffer>                    buffer         = nil;
    float                            attributes     = 0;
    std::optional<MTLWinding>        winding;
    std::optional<MTLCullMode>       cull;
    try {
        // The light projection carries each model transform. Keep the auxiliary matrices fixed.
        constexpr Matrix identity{1};
        [encoder setVertexBytes:glm::value_ptr(identity) length:sizeof(identity) atIndex:2];
        [encoder setVertexBytes:glm::value_ptr(identity) length:sizeof(identity) atIndex:3];
        // The viewport and scissor stay valid for the next caster using this same face.
        auto       boundTile = plan.faces_;
        const auto SetTile   = [&](unsigned face) {
            if (boundTile == face) {
                return;
            }
            const auto tile = plan.Tile(face);
            [encoder setViewport:MTLViewport{
                                     double(tile.x_),
                                     double(tile.y_),
                                     double(tile.width_),
                                     double(tile.height_),
                                     0,
                                     1}];
            [encoder setScissorRect:AsScissor(tile)];
            boundTile = face;
        };
        const auto SetFaces = [&](const ShadowDraw& shadow) {
            const auto nextWinding =
                shadow.mirrored_ ? MTLWindingClockwise : MTLWindingCounterClockwise;
            const auto nextCull = MetalCullMode(shadow.side_);
            // Mirrored placements and shadow-sided materials can change independently.
            if (winding != nextWinding) {
                [encoder setFrontFacingWinding:nextWinding];
                winding = nextWinding;
            }
            if (cull != nextCull) {
                [encoder setCullMode:nextCull];
                cull = nextCull;
            }
        };

        // Reuse the same geometry and deformation layout as the color draw so animated and masked
        // silhouettes stay aligned.
        std::optional<unsigned> boundClipping;
        for (std::size_t caster = 0; caster < plan.casters_.size(); ++caster) {
            const auto&      item = frame.draws_[plan.casters_[caster]];
            const ShadowDraw shadow{item};
            const auto       end = ShadowInstanceRunEnd(frame, plan, caster, shadow);
            if (end > caster + 1) {
                if (!shadow_instances_pipeline_) {
                    shadow_instances_pipeline_ = Pipeline(
                        Function(@"ShadowInstancesVertex"),
                        nil,
                        true,
                        false,
                        MTLPixelFormatInvalid);
                }
                if (current != shadow_instances_pipeline_) {
                    [encoder setRenderPipelineState:shadow_instances_pipeline_];
                    current = shadow_instances_pipeline_;
                }
                buffer = GetGeometry(item.geometry_);
                [encoder setVertexBuffer:buffer offset:0 atIndex:0];
                SetFaces(shadow);
                // The vertex and Morph shaders keep addressing the same original geometry.
                const auto indices =
                    CanUseShadowIndices(item) ? ShadowIndexBuffer(item.geometry_) : nil;
                id<MTLBuffer> deltas = nil;
                VisitShadowInstanceBatches(
                    frame,
                    plan,
                    caster,
                    end,
                    [&](unsigned                        face,
                        std::span<const ShadowInstance> instances,
                        std::span<const glm::uvec4>     morph) {
                        SetTile(face);
                        [encoder setVertexBytes:instances.data()
                                         length:instances.size_bytes()
                                        atIndex:14];
                        constexpr glm::uvec4 empty{};
                        if (!morph.empty() && !deltas) {
                            deltas = MorphBuffer(item.geometry_);
                        }
                        [encoder setVertexBytes:morph.empty() ? &empty : morph.data()
                                         length:morph.empty() ? sizeof(empty) : morph.size_bytes()
                                        atIndex:9];
                        [encoder setVertexBuffer:deltas ? deltas : buffer offset:0 atIndex:10];
                        DrawGeometry(encoder, item, buffer, instances.size(), indices);
                    });
                // The compact path does not bind any of the complete surface vertex inputs.
                previousCaster = nullptr;
                caster         = end - 1;
                continue;
            }
            const bool clipped      = plan.Clipping(caster) != 0;
            const bool sameGeometry = previousCaster && previousCaster->geometry_ == item.geometry_;
            auto& pipeline = shadow_pipelines_[shadow.alpha_mask_ ? 1u : 2u * unsigned(clipped)];
            if (!pipeline) {
                pipeline = Pipeline(
                    Function(@"LitVertex"),
                    shadow.alpha_mask_ ? Function(@"ShadowMask")
                                       : (clipped ? Function(@"ShadowClip") : nil),
                    true,
                    false,
                    MTLPixelFormatInvalid);
            }
            if (pipeline != current) {
                [encoder setRenderPipelineState:pipeline];
                current = pipeline;
            }
            if (!sameGeometry) {
                // Draw packets keep the source alive while its native streams are bound.
                buffer = GetGeometry(item.geometry_);
                [encoder setVertexBuffer:buffer offset:0 atIndex:0];
                attributes = BindAuxiliaryStreams(encoder, *item.geometry_, buffer);
            }

            // Native skin and Morph bindings depend on both the pose and vertex allocation.
            if (!sameGeometry || previousCaster->pose_ != item.pose_) {
                BindSkin(encoder, item, buffer, meshes);
                BindMorph(encoder, item, buffer, meshes);
            }
            // Shadow variants share material binding slots. Rebuild them only when the
            // immutable material or geometry supplying the UV streams changes.
            if (!sameGeometry || !previousCaster->material_.Shares(item.material_)) {
                const bool secondaryUvs   = !item.geometry_->SecondaryUvs().empty();
                const auto baseUv         = PackTextureUv(item.Material().map_, secondaryUvs);
                const auto displacementUv = PackTextureUv(shadow.displacement_map_, secondaryUvs);
                std::array<glm::vec4, 16> vertexUvs{};
                std::ranges::copy(baseUv, vertexUvs.begin());
                vertexUvs[1].w = attributes;
                std::ranges::copy(
                    displacementUv, vertexUvs.begin() + 2 * unsigned(TextureUvSlot::DISPLACEMENT));
                [encoder setVertexBytes:vertexUvs.data() length:sizeof(vertexUvs) atIndex:13];
                // Shadow projections keep the cube controls disabled in the shared vertex block.
                const std::array<glm::vec4, 3> vertexControls{
                    shadow.height_, glm::vec4{0}, glm::vec4{0}};
                [encoder setVertexBytes:vertexControls.data()
                                 length:sizeof(vertexControls)
                                atIndex:4];
                [encoder setVertexTexture:MaterialTexture(shadow.displacement_map_) atIndex:0];
                [encoder setVertexSamplerState:MaterialSampler(shadow.displacement_map_) atIndex:0];
                if (shadow.alpha_mask_) {
                    const glm::vec4 coverage{shadow.coverage_, shadow.alpha_map_ ? 1.0f : 0.0f, 0};
                    const auto      alphaUv = PackTextureUv(shadow.alpha_map_, secondaryUvs);
                    [encoder setFragmentBytes:&coverage length:sizeof(coverage) atIndex:0];
                    [encoder setFragmentBytes:alphaUv.data() length:sizeof(alphaUv) atIndex:1];
                    [encoder setFragmentTexture:MaterialTexture(item.Material().map_) atIndex:0];
                    [encoder setFragmentSamplerState:MaterialSampler(item.Material().map_)
                                             atIndex:0];
                    [encoder setFragmentTexture:MaterialTexture(shadow.alpha_map_) atIndex:1];
                    [encoder setFragmentSamplerState:MaterialSampler(shadow.alpha_map_) atIndex:1];
                }
            }
            previousCaster = &item;
            SetFaces(shadow);
            // Submit the caster to each surviving light projection in atlas order.
            plan.ForEachCasterFace(caster, [&](unsigned face, bool) {
                SetTile(face);
                const auto clipping = plan.Clipping(caster, face);
                if ((shadow.alpha_mask_ || clipped) && boundClipping != clipping) {
                    const auto& block = frame.RasterState(clipping);
                    [encoder setFragmentBytes:&block length:sizeof(block) atIndex:5];
                    boundClipping = clipping;
                }
                const Matrix transform = plan.uniforms_.transforms_[face] * item.model_;
                [encoder setVertexBytes:glm::value_ptr(transform)
                                 length:sizeof(transform)
                                atIndex:1];
                DrawGeometry(encoder, item, buffer);
            });
        }
    } catch (...) {
        [encoder endEncoding];
        throw;
    }
    [encoder endEncoding];
    return shadow_atlas_;
}

/**
 * @brief Encode the scene's opaque prefix or its remaining glass and blended draws.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param pass Recorded pass configuration and resource references.
 * @param samples Supported raster samples per pixel in both attachments.
 * @param backdrop Previously rendered background image for screen-space sampling.
 * @param shadows Shadow resources or configuration for the scene.
 * @param boundary Boundary mode or limit used by the pass.
 * @param firstRange Beginning range of entries associated with the operation.
 * @param emission Emissive contribution used by the pass.
 * @param meshes Mesh uploads kept alive by the frame slot.
 */
void MetalDevice::DrawSceneRange(
    const Frame&            frame,
    id<MTLCommandBuffer>    commands,
    id<MTLTexture>          output,
    const DrawPass&         pass,
    unsigned                samples,
    id<MTLTexture>          backdrop,
    id<MTLTexture>          shadows,
    std::size_t             boundary,
    bool                    firstRange,
    const EmissiveLighting* emission,
    MetalMeshStream&        meshes) {
    // Load/store and attachment settings for the ordered pass.
    auto* descriptor = [MTLRenderPassDescriptor renderPassDescriptor];
    // Destination color attachment for the current pass.
    auto*      color       = descriptor.colorAttachments[0];
    const bool hdr         = frame.targets_[pass.target_].hdr_;
    const auto resolved    = ColorTexture(pass.target_, frame, output);
    const bool resumeLater = firstRange && boundary < pass.first_ + pass.count_;
    /*
     * Match the floating-point average of bottom-up canvas samples. Retain
     * native tile resolves for HDR, split ranges and ordinary presentation.
     */
    const bool canvasResolve = samples == 4 && frame.targets_[pass.target_].canvas_average_ &&
                               resolved.pixelFormat == colorFormat;
    // A sky-only prefix writes color but leaves the initial depth clear untouched. Recreate
    // that clear on resume so neither encoder needs to store multisample depth off tile.
    const bool sampleDepth = frame.targets_[pass.target_].sample_depth_;
    const bool resetDepth  = (resumeLater || !firstRange) && !sampleDepth &&
                            !pass.screen_lighting_ && pass.transmission_start_ == pass.first_ + 1 &&
                            frame.draws_[pass.first_].environment_background_;
    const auto sampleIndex = std::countr_zero(samples);
    color.loadAction       = firstRange ? MTLLoadActionClear : MTLLoadActionLoad;
    color.clearColor       = AsMetal(pass.clear_color_);
    if (samples == kMirroredMsaa4xLocations.size() &&
        frame.targets_[pass.target_].UsesMirroredSampleLocations() &&
        device_.programmableSamplePositionsSupported) {
        // Both halves of a transmission pass must use the sample positions of the saved depth.
        constexpr std::array<MTLSamplePosition, 4> kPositions{
            {
             {kMirroredMsaa4xLocations[0][0], kMirroredMsaa4xLocations[0][1]},
             {kMirroredMsaa4xLocations[1][0], kMirroredMsaa4xLocations[1][1]},
             {kMirroredMsaa4xLocations[2][0], kMirroredMsaa4xLocations[2][1]},
             {kMirroredMsaa4xLocations[3][0], kMirroredMsaa4xLocations[3][1]},
             }
        };
        [descriptor setSamplePositions:kPositions.data() count:kPositions.size()];
    }
    if (samples > 1) {
        auto&      images = Images(pass.target_, frame);
        const auto size   = frame.targets_[pass.target_].size_;
        // Split passes preserve color between encoders. Depth can stay on tile if an earlier
        // range left it uniform or if the whole View renders in one encoder.
        const bool preserveColor = resumeLater || !firstRange;
        const bool useTileMemory =
            (!preserveColor || resetDepth) && [device_ supportsFamily:MTLGPUFamilyApple2];
        const auto colorStorage = !canvasResolve && !preserveColor && useTileMemory
                                      ? MTLStorageModeMemoryless
                                      : MTLStorageModePrivate;
        const auto depthStorage = useTileMemory ? MTLStorageModeMemoryless : MTLStorageModePrivate;
        const auto matches =
            [&](id<MTLTexture> texture, MTLPixelFormat format, MTLStorageMode storage) {
                return texture && texture.width == unsigned(size.width_) &&
                       texture.height == unsigned(size.height_) && texture.pixelFormat == format &&
                       texture.sampleCount == samples && texture.storageMode == storage;
            };
        const auto usage =
            MTLTextureUsageRenderTarget | (canvasResolve ? MTLTextureUsageShaderRead : 0);
        if (!matches(images.multisample_color_, resolved.pixelFormat, colorStorage) ||
            (images.multisample_color_.usage & usage) != usage) {
            images.multisample_color_ = GetTexture(
                size, resolved.pixelFormat, MTLTextureUsage(usage), colorStorage, false, samples);
        }
        // A change in depth retention must not reallocate the matching color attachment.
        if (!matches(images.multisample_depth_, depthFormat, depthStorage)) {
            images.multisample_depth_ = GetTexture(
                size, depthFormat, MTLTextureUsageRenderTarget, depthStorage, false, samples);
        }
        color.texture                      = images.multisample_color_;
        color.resolveTexture               = canvasResolve ? nil : resolved;
        color.storeAction                  = canvasResolve ? MTLStoreActionStore
                                             : resumeLater ? MTLStoreActionStoreAndMultisampleResolve
                                                           : MTLStoreActionMultisampleResolve;
        descriptor.depthAttachment.texture = images.multisample_depth_;
    } else {
        color.texture                      = resolved;
        color.storeAction                  = MTLStoreActionStore;
        descriptor.depthAttachment.texture = DepthTexture(pass.target_, frame);
    }
    unsigned screenOutputs = 0;
    if (firstRange && pass.screen_lighting_) {
        const auto& effects = *pass.screen_lighting_;
        screenOutputs       = (effects.reflections_ ? reflectionOutput : 0u) |
                        (effects.indirect_ ? indirectOutput : 0u) |
                        (effects.occlusion_ ? occlusionOutput : 0u);
        const auto size   = frame.targets_[pass.target_].size_;
        const auto attach = [&](unsigned                 index,
                                id<MTLTexture> __strong& image,
                                MTLPixelFormat           format,
                                double                   alpha) {
            if (!image || image.width != unsigned(size.width_) ||
                image.height != unsigned(size.height_)) {
                image = GetTexture(
                    size, format, MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead);
            }
            auto* attachment       = descriptor.colorAttachments[index];
            attachment.texture     = image;
            attachment.loadAction  = MTLLoadActionClear;
            attachment.storeAction = MTLStoreActionStore;
            attachment.clearColor  = MTLClearColorMake(0, 0, 0, alpha);
        };
        attach(1, screen_surface_, screenSurfaceFormat, 1);
        unsigned index = 2;
        if (effects.reflections_) {
            attach(index++, reflection_response_, screenResponseFormats[0], 0);
        }
        if (effects.indirect_) {
            attach(index++, diffuse_response_, screenResponseFormats[1], 0);
        }
        if (effects.occlusion_) {
            attach(index, ambient_response_, screenResponseFormats[2], 0);
        }
    }
    descriptor.depthAttachment.loadAction =
        firstRange || resetDepth ? MTLLoadActionClear : MTLLoadActionLoad;
    const bool retainDepth = sampleDepth || (resumeLater && !resetDepth);
    descriptor.depthAttachment.storeAction =
        retainDepth ? MTLStoreActionStore : MTLStoreActionDontCare;
    descriptor.depthAttachment.clearDepth =
        frame.targets_[pass.target_].reversed_depth_ ? 0.0 : 1.0;

    const auto  end            = pass.first_ + pass.count_;
    const auto  first          = firstRange ? pass.first_ : boundary;
    const auto  count          = (firstRange ? boundary : end) - first;
    const auto  draws          = std::span{frame.draws_}.subspan(first, count);
    const auto& raster         = frame.lighting_[pass.lighting_].raster_;
    const auto  size           = frame.targets_[pass.target_].size_;
    const auto  volumePipeline = [&](const VolumeDraw& packet, unsigned samples, bool resolve) {
        const auto     mode     = packet.settings_.x;
        const bool     linear   = packet.settings_.z;
        const unsigned variant  = mode < 3 && linear == (mode != 1) ? mode + 1 : 0;
        const auto     slot     = std::countr_zero(samples);
        auto&          pipeline = resolve ? volume_resolve_[slot][unsigned(hdr)]
                                           : volume_pipelines_[slot][2 * variant + unsigned(hdr)];
        if (!pipeline) {
            NSString* stages[] = {
                @"VolumeFragment", @"VolumeGradient", @"VolumePosition", @"VolumeSurface"};
            pipeline = Pipeline(
                Function(resolve ? @"CompositeVertex" : @"VolumeVertex"),
                Function(resolve ? @"VolumeResolve" : stages[variant]),
                true,
                false,
                hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                0,
                std::nullopt,
                samples);
        }
        return pipeline;
    };

    /*
     * Revalidate the prior draw slot before opening the main encoder.
     * A miss stays in the ordinary pass without a separate render target.
     */
    auto       projected = std::size_t(-1);
    const auto candidate = volume_projection_.Candidate();
    if (candidate < draws.size() && !draws[candidate].raster_material_ &&
        !frame.targets_[pass.target_].reversed_depth_) {
        const auto& item   = draws[candidate];
        const auto& packet = item.PointSettings().volume_;
        const auto  create = [&](MTLPixelFormat format) {
            auto* desc       = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format
                                                                            width:size.width_
                                                                           height:size.height_
                                                                        mipmapped:NO];
            desc.usage       = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
            desc.storageMode = MTLStorageModePrivate;
            return [device_ newTextureWithDescriptor:desc];
        };
        if (packet && volume_projection_.Prepare(
                          commands,
                          volumes_,
                          packet,
                          pass.Projection(item),
                          size,
                          hdr,
                          raster,
                          SceneDepthState(DepthFunction::LESS_EQUAL, true),
                          create,
                          [&] { return volumePipeline(*packet, 1, false); })) {
            projected = candidate;
        }
    }
    // Encoder scoped to the current pass's attachments.
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
    [encoder setScissorRect:AsScissor(pass.clip_)];
    [encoder setFragmentBytes:&raster length:sizeof(raster) atIndex:4];
    // Bind a texture only when its slot changes within this scene encoder.
    std::array<std::optional<const Texture*>, 17> fragmentMaps;
    std::optional<const Texture*>                 displacement;
    std::optional<unsigned>                       boundReflection;
    // Keep renderer-local render targets separate from uploaded Texture cache identities.
    std::optional<unsigned> boundCube;
    const auto bindMap = [&](unsigned index, const std::shared_ptr<const Texture>& binding) {
        if (index == 0) {
            boundReflection.reset();
        }
        const auto& source = Texture::ImageSource(binding);
        if (fragmentMaps[index] != source.get()) {
            [encoder setFragmentTexture:MaterialTexture(source) atIndex:index];
            // Texture 16 uses the free sampler slot next to the fixed, inline-sampled GGX lookup.
            [encoder setFragmentSamplerState:MaterialSampler(source)
                                     atIndex:(index == 16 ? 5 : index)];
            fragmentMaps[index] = source.get();
        }
    };
    // A pass can interleave lit and basic draws without duplicating its depth attachment.
    id<MTLRenderPipelineState>          currentPipeline = nil;
    id<MTLDepthStencilState>            currentDepth    = nil;
    RasterDepthBias                     currentBias;
    std::optional<std::array<float, 4>> currentBlendConstant;
    bool                                lightingBound             = false;
    bool                                normalLightingBound       = false;
    bool                                fullInstanceControlsBound = false;
    // Fragment buffer zero is shared by lit meshes and several other primitive families.
    std::vector<glm::vec4> programRows;

    /*
     * Leave ordinary passes untouched. Inspect graph diversity only when a
     * program is actually requested, once for the entire encoder.
     */
    MetalProgramRange       programs{draws, {}, {}};
    LitMaterialBinding      boundLitMaterial;
    LitMaterialBinding      boundLitVertexUvs;
    LitDrawCache            packedLit;
    std::optional<unsigned> boundClipping;
    // Each encoder starts with independent geometry and face state. Stroke ranges can change
    // the byte offset of the primary stream while leaving its allocation bound.
    const Geometry*            geometry        = nullptr;
    bool                       compactGeometry = false;
    id<MTLBuffer>              buffer          = nil;
    NSUInteger                 vertexOffset    = 0;
    id<MTLBuffer>              auxiliary       = nil;
    float                      auxiliaryFlags  = 0;
    std::optional<MTLCullMode> cull;
    std::optional<MTLWinding>  winding;
    // Track the effective face state across primitive families and both sides of transparency.
    const auto SetCull = [&](MTLCullMode mode) {
        if (cull != mode) {
            [encoder setCullMode:mode];
            cull = mode;
        }
    };
    const auto SetWinding = [&](bool mirrored) {
        const auto value = mirrored ? MTLWindingClockwise : MTLWindingCounterClockwise;
        if (winding != value) {
            [encoder setFrontFacingWinding:value];
            winding = value;
        }
    };
    try {
        for (std::size_t index = 0; index < draws.size(); ++index) {
            const auto& item            = draws[index];
            const bool  captureBackface = pass.CapturesBackfacesAt(first + index);
            if (captureBackface && !item.CapturesTransmissionBackface()) {
                continue;
            }

            if (boundClipping != item.raster_material_) {
                const auto& block = frame.RasterState(item.raster_material_);
                [encoder setFragmentBytes:&block length:sizeof(block) atIndex:5];
                boundClipping = item.raster_material_;
            }
            // Camera depth is still updated for draws with masked color attachments.
            const bool  colorWrite    = item.Material().color_write_;
            const bool  alphaCoverage = samples > 1 && item.AlphaToCoverage();
            const auto  blend         = item.Material().RasterBlendMode();
            const auto* custom =
                blend == MaterialBlendMode::CUSTOM ? &item.Material().custom_blend_ : nullptr;
            if (custom) {
                // Constants are dynamic, so materials differing only in color share the PSO.
                const auto constant = MaterialBlendConstant(custom->constant_);
                if (currentBlendConstant != constant) {
                    [encoder setBlendColorRed:constant[0]
                                        green:constant[1]
                                         blue:constant[2]
                                        alpha:constant[3]];
                    currentBlendConstant = constant;
                }
            }
            // Depth policy is shared by meshes, wireframes, points and wide lines.
            const auto comparison =
                item.Material().depth_test_ ? item.DepthComparison() : DepthFunction::ALWAYS;
            const auto depth = SceneDepthState(comparison, item.DepthWrite());
            if (depth != currentDepth) {
                [encoder setDepthStencilState:depth];
                currentDepth = depth;
            }

            // Adjust the fragment's raster depth without moving the geometry or light casters.
            const auto bias = item.DepthBias();
            if (bias != currentBias) {
                [encoder setDepthBias:bias.units_ slopeScale:bias.factor_ clamp:0];
                currentBias = bias;
            }
            /*
             * Procedural volume proxies have no geometry buffer. Bind only
             * immutable field data and the camera for this frame. Restore
             * cache state for any ordinary material that follows this draw.
             */
            if (!item.geometry_->PointVertices().empty()) {
                if (const auto& packet = item.PointSettings().volume_) {
                    const bool reuse    = projected == index;
                    auto       pipeline = volumePipeline(*packet, samples, reuse);
                    if (pipeline != currentPipeline) {
                        [encoder setRenderPipelineState:pipeline];
                        currentPipeline = pipeline;
                    }
                    SetCull(MTLCullModeNone);
                    if (reuse) {
                        volume_projection_.Draw(encoder);
                    } else {
                        const auto transform = pass.Projection(item);
                        volumes_.Encode(encoder, packet, transform, size.width_, size.height_);
                        if (projected == std::size_t(-1)) {
                            volume_projection_.Observe(index, packet, transform, size, hdr, raster);
                        }
                    }
                    boundLitMaterial.Reset();
                    fragmentMaps[0].reset();
                    fragmentMaps[1].reset();
                    boundReflection.reset();
                    continue;
                }
            }
            // Both vertex attributes and any triangle indices use the same GPU allocation.
            const auto segments = item.geometry_->WideLineSegments();
            const bool quad =
                !segments.empty() && screenOutputs == 0 && WideLineUsesIndependentQuad(item);
            if (geometry != item.geometry_.get() || compactGeometry != quad) {
                // The guide and regular stroke shaders may need different vertex layouts.
                geometry        = item.geometry_.get();
                compactGeometry = quad;
                buffer          = GetGeometry(item.geometry_, quad);
                [encoder setVertexBuffer:buffer offset:0 atIndex:0];
                vertexOffset = 0;
            } else if (vertexOffset != 0) {
                // Reset the starting offset before reusing a stroke allocation on a new draw.
                [encoder setVertexBuffer:buffer offset:0 atIndex:0];
                vertexOffset = 0;
            }
            const auto gaussians = item.geometry_->GaussianInstances();
            if (!gaussians.empty()) {
                const auto key = 2 * unsigned(blend) + unsigned(hdr);
                auto&      pipeline =
                    ColorPipeline(gaussian_pipelines_[sampleIndex][key], colorWrite, custom);
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"GaussianVertex"),
                        Function(@"GaussianFragment"),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        0,
                        std::nullopt,
                        samples,
                        false,
                        blend,
                        colorWrite,
                        custom);
                }
                if (pipeline != currentPipeline) {
                    [encoder setRenderPipelineState:pipeline];
                    currentPipeline = pipeline;
                }
                SetCull(MTLCullModeNone);
                const glm::vec4 controls{pass.clip_shift_, item.Material().Opacity(), 0};
                [encoder setVertexBytes:&controls length:sizeof(controls) atIndex:1];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                            vertexStart:0
                            vertexCount:4
                          instanceCount:gaussians.size()];
                continue;
            }
            if (!segments.empty()) {
                const auto stride  = quad ? sizeof(WideLineEndpoints) : sizeof(LineSegment);
                const auto variant = quad ? 8u : screenOutputs;
                const auto key =
                    kMaterialBlendModes * (variant * 2 + unsigned(hdr)) + unsigned(blend);
                auto& pipeline = ColorPipeline(
                    wide_line_pipelines_[sampleIndex][key], colorWrite, custom, alphaCoverage);
                if (!pipeline) {
                    NSString* fragment =
                        screenOutputs == 0
                            ? (quad ? @"WideLineQuadFragment" : @"WideLineFragment")
                            : [NSString stringWithFormat:@"ScreenWideLineFragment%d",
                                                         std::popcount(screenOutputs)];
                    pipeline = Pipeline(
                        Function(quad ? @"WideLineQuadVertex" : @"WideLineVertex"),
                        Function(fragment),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        screenOutputs,
                        std::nullopt,
                        samples,
                        false,
                        blend,
                        colorWrite,
                        custom,
                        alphaCoverage);
                }
                if (pipeline != currentPipeline) {
                    [encoder setRenderPipelineState:pipeline];
                    currentPipeline = pipeline;
                }
                SetCull(MTLCullModeNone);
                const auto controls = MakeWideLineUniforms(
                    item,
                    pass,
                    frame.targets_[pass.target_].size_,
                    frame.lighting_[pass.lighting_],
                    samples == 1);
                [encoder setVertexBytes:&controls length:sizeof(controls) atIndex:1];
                [encoder setFragmentBytes:&controls length:sizeof(controls) atIndex:0];
                boundLitMaterial.Reset();
                const auto vertices = WideLineVertexCount(controls);
                item.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                    // Reuse the allocation and move the stream to the start of this range.
                    const auto offset = NSUInteger(first) * stride;
                    if (offset != vertexOffset) {
                        [encoder setVertexBuffer:buffer offset:offset atIndex:0];
                        vertexOffset = offset;
                    }
                    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                                vertexStart:0
                                vertexCount:vertices
                              instanceCount:count];
                });
                continue;
            }
            const auto points = item.geometry_->PointVertices();
            if (!points.empty()) {
                const auto& lighting         = frame.lighting_[pass.lighting_];
                const auto  size             = frame.targets_[pass.target_].size_;
                const float hardwareDiameter = NativePointDiameter(
                    item,
                    pass,
                    size,
                    samples > 1,
                    lighting.eye_direction_.w > 0,
                    kMetalPointLimits);
                const bool native  = hardwareDiameter > 0;
                const bool morphed = !item.Morph().empty();
                const auto key =
                    kMaterialBlendModes * (unsigned(morphed) * 32 + unsigned(native) * 16 +
                                           screenOutputs * 2 + unsigned(hdr)) +
                    unsigned(blend);
                auto& pipeline = ColorPipeline(
                    point_pipelines_[sampleIndex][key], colorWrite, custom, alphaCoverage);
                if (!pipeline) {
                    NSString* fragment =
                        screenOutputs == 0
                            ? @"PointFragment"
                            : [NSString stringWithFormat:@"ScreenPointFragment%d",
                                                         std::popcount(screenOutputs)];
                    NSString* vertex =
                        morphed ? (native ? @"MorphUnitPointVertex" : @"MorphPointVertex")
                                : (native ? @"UnitPointVertex" : @"PointVertex");
                    pipeline = Pipeline(
                        Function(vertex),
                        Function(fragment),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        screenOutputs,
                        std::nullopt,
                        samples,
                        false,
                        blend,
                        colorWrite,
                        custom,
                        alphaCoverage);
                }
                if (pipeline != currentPipeline) {
                    [encoder setRenderPipelineState:pipeline];
                    currentPipeline = pipeline;
                }
                SetCull(MTLCullModeNone);
                const auto controls =
                    MakePointUniforms(item, pass, size, lighting, hardwareDiameter);
                [encoder setVertexBytes:&controls length:sizeof(controls) atIndex:1];
                [encoder setFragmentBytes:&controls length:sizeof(controls) atIndex:0];
                boundLitMaterial.Reset();
                // Metal requires a bound resource for the UV parameter even when the uniform
                // disables that fetch. The existing geometry buffer provides a valid binding.
                const auto uvOffset = HasPointMapCoordinates(item) ? points.size_bytes() : 0;
                [encoder setVertexBuffer:buffer offset:uvOffset atIndex:2];
                if (morphed) {
                    BindMorph(encoder, item, buffer, meshes);
                }
                bindMap(0, item.Material().map_);
                bindMap(1, item.PointSettings().alpha_map_);
                item.ForEachVisibleInstanceRange([&](std::uint32_t first, std::uint32_t count) {
                    if (native) {
                        [encoder drawPrimitives:MTLPrimitiveTypePoint
                                    vertexStart:first
                                    vertexCount:count];
                    } else {
                        [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                                    vertexStart:0
                                    vertexCount:4
                                  instanceCount:count
                                   baseInstance:first];
                    }
                });
                // The next ordinary mesh must restore its own pipeline and depth state.
                currentPipeline = nil;
                continue;
            }
            const auto candidates = draws.subspan(index);
            const auto sampledCount =
                pass.reuse_sample_instances_ ? meshes.SampledCount(candidates) : 0;
            const auto instanceCount = sampledCount ? sampledCount
                                                    : RasterInstanceCount(
                                                          candidates,
                                                          MetalMeshStream::batch_capacity_,
                                                          MetalMeshStream::morph_capacity_);
            const bool instanced     = instanceCount > 1;
            if (instanced) {
                const auto layout = meshes.Bind(
                    device_,
                    encoder,
                    candidates.first(instanceCount),
                    pass.reuse_sample_instances_,
                    frame.mesh_instance_stats_);
                const bool sharedBasis = layout == MetalMeshStream::Layout::SHARED_BASIS ||
                                         layout == MetalMeshStream::Layout::SHARED_BASIS_MORPH;
                if (sharedBasis || !fullInstanceControlsBound) {
                    // The first vector selects the layout and supplies this sample's clip shift.
                    // A compact command appends its bases in uniform memory shared by all vertices.
                    std::array<glm::vec4, 1 + std::tuple_size_v<RasterInstanceBasis>> controls;
                    controls.front() = {
                        pass.clip_shift_.x, pass.clip_shift_.y, float(sharedBasis), 0};
                    if (sharedBasis) {
                        const auto basis = MakeRasterInstanceBasis(item);
                        std::ranges::copy(basis, controls.begin() + 1);
                    }
                    const auto bytes = sharedBasis ? sizeof(controls) : sizeof(controls.front());
                    [encoder setVertexBytes:controls.data() length:bytes atIndex:15];
                    fullInstanceControlsBound = !sharedBasis;
                }
                const bool morphed = layout == MetalMeshStream::Layout::MORPH ||
                                     layout == MetalMeshStream::Layout::SHARED_BASIS_MORPH;
                [encoder setVertexBuffer:(morphed ? MorphBuffer(item.geometry_) : buffer)
                                  offset:0
                                 atIndex:10];
            } else {
                const auto transform = pass.Projection(item);
                [encoder setVertexBytes:glm::value_ptr(transform) length:sizeof(Matrix) atIndex:1];
            }
            const bool lit      = item.Material().UsesSurfaceShader();
            const bool deformed = !item.Palette().empty() || !item.Morph().empty();
            const bool normalOutput =
                item.UsesUntexturedNormalOutput(screenOutputs != 0, !instanced && deformed);
            // Only mesh shaders needing auxiliary streams update these two vertex slots.
            if (!normalOutput && auxiliary != buffer) {
                auxiliaryFlags = BindAuxiliaryStreams(encoder, *geometry, buffer);
                auxiliary      = buffer;
            }
            const auto  attributes = normalOutput ? 0.0f : auxiliaryFlags;
            const auto* standard   = item.Material().Standard();
            const bool  coated     = standard && standard->clearcoat_ > 0;

            // Resolve the cached pipeline for this shader family and depth-write mode.
            id<MTLRenderPipelineState> pipeline;
            LitDraw*                   litSettings      = nullptr;
            bool                       substrateEffects = false;
            if (normalOutput) {
                pipeline = NormalPipeline(
                    hdr, blend, samples, instanced, colorWrite, custom, alphaCoverage);
            } else if (lit) {
                auto& settings = packedLit.Prepare(item, true);
                litSettings    = &settings;
                substrateEffects =
                    (standard && standard->closures_) || UsesSubstrateEffects(settings);
                const float cutoff    = settings.parameters_[3].z;
                const bool  alphaTest = cutoff > std::min(0.0f, item.Material().color_.a_);
                pipeline = item.environment_background_ ? SkyPipeline(hdr, screenOutputs, samples)
                                                        : LitPipeline(
                                                              programs,
                                                              standard,
                                                              hdr,
                                                              blend,
                                                              alphaTest,
                                                              item.Material().Transmissive(),
                                                              shadows && item.receive_shadow_ &&
                                                                  item.Material().ReceivesShadows(),
                                                              coated,
                                                              substrateEffects,
                                                              screenOutputs,
                                                              samples,
                                                              instanced,
                                                              colorWrite,
                                                              custom,
                                                              alphaCoverage);
            } else if (instanced) {
                const auto key    = 2 * screenOutputs + unsigned(hdr);
                auto&      cached = ColorPipeline(
                    instanced_basic_[sampleIndex][key], colorWrite, nullptr, alphaCoverage);
                if (!cached) {
                    NSString* fragment =
                        screenOutputs ? [NSString stringWithFormat:@"ScreenMeshFragment%d",
                                                                   std::popcount(screenOutputs)]
                                      : @"MeshFragment";
                    cached = Pipeline(
                        Function(@"InstancedMeshVertex"),
                        Function(fragment),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        screenOutputs,
                        std::nullopt,
                        samples,
                        false,
                        MaterialBlendMode::NONE,
                        colorWrite,
                        nullptr,
                        alphaCoverage);
                }
                pipeline = cached;
            } else if (item.reflection_depth_) {
                // This path is reached in the blended range after any opaque lighting resolve.
                const auto key = 4 * unsigned(blend) + unsigned(hdr) + 2 * unsigned(deformed);
                auto&      cached =
                    ColorPipeline(depth_mirror_pipelines_[sampleIndex][key], colorWrite, custom);
                if (!cached) {
                    cached = Pipeline(
                        Function(deformed ? @"DeformedMeshVertex" : @"MeshVertex"),
                        Function(@"DepthMirrorFragment"),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        0,
                        std::nullopt,
                        samples,
                        false,
                        blend,
                        colorWrite,
                        custom);
                }
                pipeline = cached;
            } else if (screenOutputs != 0) {
                const auto key = 4 * screenOutputs + 2 * unsigned(hdr) + unsigned(deformed);
                auto&      cached =
                    ColorPipeline(screen_basic_[key], colorWrite, nullptr, alphaCoverage);
                if (!cached) {
                    cached = Pipeline(
                        Function(deformed ? @"DeformedMeshVertex" : @"MeshVertex"),
                        Function([NSString stringWithFormat:@"ScreenMeshFragment%d",
                                                            std::popcount(screenOutputs)]),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        screenOutputs,
                        std::nullopt,
                        samples,
                        false,
                        MaterialBlendMode::NONE,
                        colorWrite,
                        nullptr,
                        alphaCoverage);
                }
                pipeline = cached;
            } else {
                // A new opacity value updates uniforms. Only crossing into blending needs a
                // different pipeline, which is cached independently of the value itself.
                const auto key = unsigned(hdr) | (unsigned(deformed) << 1) | (unsigned(blend) << 2);
                auto&      cached = ColorPipeline(
                    basic_pipelines_[sampleIndex][key], colorWrite, custom, alphaCoverage);
                if (!cached) {
                    cached = Pipeline(
                        Function(deformed ? @"DeformedMeshVertex" : @"MeshVertex"),
                        Function(@"MeshFragment"),
                        true,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat,
                        0,
                        std::nullopt,
                        samples,
                        false,
                        blend,
                        colorWrite,
                        custom,
                        alphaCoverage);
                }
                pipeline = cached;
            }

            // Reuse the native color pipeline for neighboring draws with identical shaders.
            if (pipeline != currentPipeline) {
                [encoder setRenderPipelineState:pipeline];
                currentPipeline = pipeline;
            }
            if (!instanced && !normalOutput && (lit || deformed)) {
                BindSkin(encoder, item, buffer, meshes);
                BindMorph(encoder, item, buffer, meshes);
            }
            const bool splitFaces = !captureBackface && item.SplitsTransparentFaces();
            const auto firstSide =
                captureBackface || splitFaces ? MaterialSide::BACK : item.RasterSide();
            const auto firstCull = MetalCullMode(firstSide);
            if (normalOutput) {
                if (!lightingBound && !normalLightingBound) {
                    // The reduced fragment stage reads the camera block without light textures.
                    const auto& lights = frame.lighting_[pass.lighting_];
                    [encoder setFragmentBytes:&lights length:sizeof(lights) atIndex:1];
                    normalLightingBound = true;
                }
                const auto normal = RasterNormalMatrix(item.model_);
                SetWinding(normal[3][3] < 0);
                if (!instanced) {
                    [encoder setVertexBytes:glm::value_ptr(item.model_)
                                     length:sizeof(Matrix)
                                    atIndex:2];
                    [encoder setVertexBytes:glm::value_ptr(normal) length:sizeof(Matrix) atIndex:3];
                }
                const glm::vec2 controls{
                    item.Material().Opacity(), float(item.Material().Normal()->flat_shaded_)};
                [encoder setFragmentBytes:&controls length:sizeof(controls) atIndex:0];
                boundLitMaterial.Reset();
            } else if (lit) {
                if (!lightingBound) {
                    // Buffer index one and texture unit five stay fixed for all lit materials.
                    const auto& lights = frame.lighting_[pass.lighting_];
                    [encoder setFragmentBytes:&lights length:sizeof(lights) atIndex:1];
                    if (!area_tables_) {
                        /*
                         * Append the graph integrals once without growing the resource
                         * layout or allocating a second fragment buffer binding.
                         */
                        const auto& tables = RectAreaTables();
                        const auto& ggx    = ForwardGgx();
                        static_assert(sizeof(tables) + sizeof(ggx) <= 65536);
                        area_tables_ = [device_ newBufferWithLength:sizeof(tables) + sizeof(ggx)
                                                            options:MTLResourceStorageModeShared];
                        if (!area_tables_) {
                            throw std::runtime_error("Could not allocate Metal rectangle lookup");
                        }
                        auto* bytes = static_cast<std::byte*>(area_tables_.contents);
                        std::memcpy(bytes, tables.data(), sizeof(tables));
                        std::memcpy(bytes + sizeof(tables), ggx.data(), sizeof(ggx));
                    }
                    // The base-color pipeline still reads the raster prefix at index four.
                    [encoder setFragmentBuffer:area_tables_ offset:0 atIndex:6];
                    // These fixed linear-clamp textures share the shader's radiance sampler.
                    [encoder setFragmentTexture:MaterialTexture(SpecularIntegration()) atIndex:5];
                    [encoder setFragmentTexture:(backdrop ? backdrop : white_) atIndex:9];
                    if (shadows) {
                        const auto& uniforms = pass.shadows_->uniforms_;
                        [encoder setFragmentBytes:&uniforms length:sizeof(uniforms) atIndex:3];
                        [encoder setFragmentTexture:shadows atIndex:10];
                    }
                    lightingBound = true;
                }
                auto& settings = *litSettings;
                if (instanced) {
                    settings.UseInstanceTint();
                }
                // A selected source was marked before the opaque range was sent to any backend.
                const bool emissive = emission && item.world_emitter_;
                settings.SetAuxiliarySurface(emissive, attributes);
                SetWinding(settings.normal_matrix_[3][3] < 0);
                [encoder setVertexBytes:glm::value_ptr(item.model_)
                                 length:sizeof(Matrix)
                                atIndex:2];
                [encoder setVertexBytes:glm::value_ptr(settings.normal_matrix_)
                                 length:sizeof(Matrix)
                                atIndex:3];
                // Reuse the fragment-only bump scale lane for the vertex-stage tangent-frame flag.
                auto heightControls       = settings.parameters_[4];
                heightControls.x          = settings.parameters_[8].w;
                const auto&      lighting = frame.lighting_[pass.lighting_];
                const glm::vec4  eye      = lighting.eye_direction_.w > 0.0f
                                                ? glm::vec4{-glm::vec3(lighting.eye_direction_), 0.0f}
                                                : glm::vec4{glm::vec3(lighting.camera_), 1.0f};
                const glm::vec4  cube     = settings.parameters_[5].y == LitDraw::basic_output_
                                                ? settings.parameters_[10]
                                                : glm::vec4{0};
                const std::array vertexControls{heightControls, cube, eye};
                [encoder setVertexBytes:vertexControls.data()
                                 length:sizeof(vertexControls)
                                atIndex:4];
                // Only the base, displacement, and optical transforms are used in the vertex stage.
                constexpr auto vertexRows = 2 * (unsigned(TextureUvSlot::THICKNESS) + 1);
                const auto     vertexUvs =
                    std::span{settings.parameters_}.subspan(LitDraw::uv_offset_, vertexRows);
                if (boundLitVertexUvs.Update(vertexUvs)) {
                    [encoder setVertexBytes:vertexUvs.data()
                                     length:vertexUvs.size_bytes()
                                    atIndex:13];
                }
                if (displacement != settings.displacement_map_.get()) {
                    [encoder setVertexTexture:MaterialTexture(settings.displacement_map_)
                                      atIndex:0];
                    [encoder setVertexSamplerState:MaterialSampler(settings.displacement_map_)
                                           atIndex:0];
                    displacement = settings.displacement_map_.get();
                }
                // Ordinary draws specialize away the extension uniforms and the data texture.
                constexpr unsigned baseRows =
                    LitDraw::uv_offset_ + 2 * unsigned(TextureUvSlot::ANISOTROPY);
                /*
                 * Keep ordinary draws compact. Only angular materials consume the trailing
                 * uniform rows, independent of the substrate specialization.
                 */
                const auto angular =
                    (unsigned(settings.parameters_[5].w) & LitDraw::angular_bit_) != 0;
                const auto fragmentRows = angular            ? settings.parameters_.size()
                                          : substrateEffects ? LitDraw::angular_offset_
                                                             : baseRows;
                const auto fragment     = std::span{settings.parameters_}.first(fragmentRows);
                if (standard && standard->closures_) {
                    boundLitMaterial.Reset();
                    BindClosures(encoder, item, settings, instanced, programRows);
                } else if (
                    standard && standard->view_response_ &&
                    standard->view_response_->HasPrograms()) {
                    /*
                     * The variable tail includes the four channel headers and operands.
                     * Inline bindings have a 4 KiB limit even on unified memory.
                     */
                    boundLitMaterial.Reset();
                    const auto& response = *standard->view_response_;
                    programRows.resize(LitDraw::angular_offset_ + response.TraceRows());
                    std::copy_n(fragment.data(), LitDraw::angular_offset_, programRows.data());
                    response.PackTrace(std::span{programRows}.subspan(LitDraw::angular_offset_));
                    const auto bytes = programRows.size() * sizeof(glm::vec4);
                    if (bytes <= kInlineBytes) {
                        [encoder setFragmentBytes:programRows.data() length:bytes atIndex:0];
                    } else {
                        const auto buffer =
                            [device_ newBufferWithBytes:programRows.data()
                                                 length:bytes
                                                options:MTLResourceStorageModeShared];
                        if (!buffer) {
                            throw std::runtime_error("Allocating Metal material parameters failed");
                        }
                        [encoder setFragmentBuffer:buffer offset:0 atIndex:0];
                    }
                } else if (boundLitMaterial.Update(fragment)) {
                    [encoder setFragmentBytes:fragment.data()
                                       length:fragment.size_bytes()
                                      atIndex:0];
                }
                [encoder setFragmentBytes:glm::value_ptr(settings.normal_matrix_)
                                   length:sizeof(Matrix)
                                  atIndex:2];
                for (unsigned slot = 0; slot < settings.maps_.size(); ++slot) {
                    bindMap(slot, settings.Map(slot));
                }
                // Keep the authored cube's filter when it borrows the view irradiance slot.
                const auto captured = pass.SampledEnvironment(
                    item.cube_target_, bool(item.Material().EnvironmentAtlas()));
                if (captured) {
                    if (boundCube != captured) {
                        [encoder setFragmentTexture:ColorTexture(*captured, frame, output)
                                            atIndex:6];
                        [encoder setFragmentSamplerState:MaterialSampler(nullptr) atIndex:6];
                        fragmentMaps[6].reset();
                        boundCube = captured;
                    }
                } else {
                    const auto& cube =
                        standard ? pass.environment_ : item.Material().EnvironmentAtlas();
                    bindMap(6, cube ? cube : pass.environment_);
                    boundCube.reset();
                }
                bindMap(7, standard ? standard->transmission_map_ : nullptr);
                bindMap(8, standard ? standard->thickness_map_ : nullptr);
                bindMap(11, settings.SpecularOrLightMap());
                bindMap(12, settings.SpecularColorSlot());
                if (substrateEffects) {
                    bindMap(16, packedLit.DataTexture(material_data_));
                }
                if (coated) {
                    bindMap(13, standard->clearcoat_map_);
                    bindMap(14, standard->clearcoat_roughness_map_);
                    bindMap(15, standard->clearcoat_normal_map_);
                }
            } else {
                if (firstCull != MTLCullModeNone) {
                    const bool mirrored = glm::determinant(glm::mat3(item.model_)) < 0;
                    SetWinding(mirrored);
                }
                auto tint = item.UnlitTint();
                if (instanced) {
                    tint = {1, 1, 1, tint.a_};
                }
                glm::vec4 projection{0};
                if (item.reflection_) {
                    projection = {
                        1.0f / resolved.width,
                        1.0f / resolved.height,
                        pass.clip_shift_.x * 0.5f,
                        -pass.clip_shift_.y * 0.5f};
                    if (boundReflection != item.reflection_) {
                        [encoder setFragmentTexture:ColorTexture(*item.reflection_, frame, output)
                                            atIndex:0];
                        [encoder setFragmentSamplerState:MaterialSampler(nullptr) atIndex:0];
                        fragmentMaps[0].reset();
                        if (item.reflection_depth_) {
                            [encoder setFragmentTexture:DepthTexture(*item.reflection_, frame)
                                                atIndex:1];
                            fragmentMaps[1].reset();
                        }
                        boundReflection = item.reflection_;
                    }
                } else {
                    bindMap(0, item.Material().map_);
                }
                const std::array settings{
                    glm::vec4{tint.r_,tint.g_,tint.b_, tint.a_                       },
                    glm::vec4{
                              item.Material().UnlitAlphaThreshold(),
                              item.Material().fog_ ? 0.0f : 1.0f,
                              0,       0},
                    projection
                };
                if (item.reflection_depth_) {
                    const auto&      fade = frame.planar_depth_[*item.reflection_depth_];
                    const std::array controls{
                        settings[0],
                        settings[1],
                        settings[2],
                        fade.height_,
                        fade.divisor_,
                        glm::vec4{fade.range_, fade.opacity_, fade.inverse_far_, 0}
                    };
                    [encoder setFragmentBytes:controls.data() length:sizeof(controls) atIndex:0];
                } else {
                    [encoder setFragmentBytes:settings.data() length:sizeof(settings) atIndex:0];
                }
                boundLitMaterial.Reset();
                auto uv =
                    PackTextureUv(item.Material().map_, !item.geometry_->SecondaryUvs().empty());
                uv[1].w = attributes;
                // Basic and lit shaders use this same encoder binding with different layouts.
                boundLitVertexUvs.Reset();
                [encoder setVertexBytes:uv.data() length:sizeof(uv) atIndex:13];
            }
            SetCull(firstCull);
            DrawGeometry(encoder, item, buffer, instanceCount);
            if (splitFaces) {
                // Keep the same pipeline and resources. Only which triangles survive changes.
                SetCull(MTLCullModeBack);
                DrawGeometry(encoder, item, buffer, instanceCount);
            }
            frame.RecordMeshInstances(item, instanceCount, 1 + unsigned(splitFaces));
            index += instanceCount - 1;
        }
    } catch (...) {
        [encoder endEncoding];
        throw;
    }
    [encoder endEncoding];
    if (canvasResolve) {
        if (!canvas_resolve_) {
            canvas_resolve_ = Pipeline(
                Function(@"CompositeVertex"), Function(@"CanvasResolveFragment"), false, false);
        }
        DrawFullscreen(commands, color.texture, resolved, canvas_resolve_, {});
    }
}

/**
 * @brief Encode a fullscreen replacement pass with no depth attachment or blending.
 * @param commands Native command recording context for the current frame.
 * @param source Source resource read by the operation.
 * @param target Render target receiving the pass output.
 * @param pipeline Native pipeline to create, configure, or bind.
 * @param parameters Configuration or shader parameters for the operation.
 * @param overlay Overlay pass or image supplied by the frame.
 * @param overlaySampler Optional sampler for an authored texture read by the color shader.
 */
void MetalDevice::DrawFullscreen(
    id<MTLCommandBuffer>       commands,
    id<MTLTexture>             source,
    id<MTLTexture>             target,
    id<MTLRenderPipelineState> pipeline,
    std::span<const float>     parameters,
    id<MTLTexture>             overlay,
    id<MTLSamplerState>        overlaySampler) {
    auto encoder = BeginFullscreen(commands, target, pipeline, parameters);
    [encoder setFragmentTexture:source atIndex:0];
    if (overlay) {
        [encoder setFragmentTexture:overlay atIndex:1];
    }
    if (overlaySampler) {
        [encoder setFragmentSamplerState:overlaySampler atIndex:0];
    }
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [encoder endEncoding];
}

id<MTLRenderCommandEncoder> MetalDevice::BeginFullscreen(
    id<MTLCommandBuffer>       commands,
    id<MTLTexture>             target,
    id<MTLRenderPipelineState> pipeline,
    std::span<const float>     parameters,
    bool                       loadColor) {
    auto* descriptor                    = [MTLRenderPassDescriptor renderPassDescriptor];
    auto* color                         = descriptor.colorAttachments[0];
    color.texture                       = target;
    color.loadAction                    = loadColor ? MTLLoadActionLoad : MTLLoadActionDontCare;
    color.storeAction                   = MTLStoreActionStore;
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
    [encoder setRenderPipelineState:pipeline];
    if (!parameters.empty()) {
        [encoder setFragmentBytes:parameters.data() length:parameters.size_bytes() atIndex:0];
    }
    return encoder;
}

/**
 * @brief Lazily compile the Metal stages, bind their stable inputs and draw three vertices.
 * @param frame Submission with source and destination color images.
 * @param commands Current ordered Metal command buffer.
 * @param output Native presentation or headless target zero.
 * @param pass Immutable shader and per-pass user resources.
 */
void MetalDevice::DrawShader(
    const Frame&         frame,
    id<MTLCommandBuffer> commands,
    id<MTLTexture>       output,
    const ShaderPass&    pass) {
    const auto& options = *pass.options_;
    const auto& shader  = options.program_;
    auto        entry   = custom_pipelines_.find(shader.get());
    if (entry == custom_pipelines_.end()) {
        if (shader->Fragment().metal_.empty()) {
            throw std::invalid_argument("NXR custom post shader has no Metal fragment stage");
        }
        const auto load = [&](const std::string& code, NSString* name) {
            NSString*      text  = [NSString stringWithUTF8String:code.c_str()];
            NSError*       error = nil;
            id<MTLLibrary> library =
                text ? [device_ newLibraryWithSource:text options:nil error:&error] : nil;
            if (!library) {
                const char* diagnostic = error.localizedDescription.UTF8String;
                throw std::runtime_error(diagnostic ? diagnostic : "Invalid UTF-8 Metal source");
            }
            auto function = [library newFunctionWithName:name];
            if (!function) {
                throw std::invalid_argument(
                    std::string("NXR Metal shader requires ") + name.UTF8String);
            }
            return function;
        };
        const auto& vertex = shader->Vertex().metal_;
        entry              = custom_pipelines_
                    .emplace(
                        shader.get(),
                        MetalShaderPipeline{
                            shader,
                            vertex.empty() ? Function(@"CompositeVertex")
                                           : load(vertex, @"NxrShaderVertex"),
                            load(shader->Fragment().metal_, @"NxrShaderFragment")})
                    .first;
    }
    auto source = ColorTexture(pass.source_, frame, output);
    auto target = ColorTexture(pass.target_, frame, output);
    // Use the physical format so the same source stages can write linear HDR and output color.
    auto& native   = entry->second;
    auto& pipeline = native.pipeline_[target.pixelFormat == MTLPixelFormatRGBA16Float];
    if (!pipeline) {
        pipeline = Pipeline(native.vertex_, native.fragment_, false, false, target.pixelFormat);
    }
    const std::array<id<MTLTexture>, 4> images{
        source,
        options.textures_[0] ? MaterialTexture(options.textures_[0]) : source,
        options.textures_[1] ? MaterialTexture(options.textures_[1]) : source,
        options.textures_[2] ? MaterialTexture(options.textures_[2]) : source};
    // Prepare potentially allocating state before opening the encoder.
    const std::array<id<MTLSamplerState>, 4> samplers{
        MaterialSampler(nullptr),
        MaterialSampler(options.textures_[0]),
        MaterialSampler(options.textures_[1]),
        MaterialSampler(options.textures_[2])};
    auto* descriptor  = [MTLRenderPassDescriptor renderPassDescriptor];
    auto* color       = descriptor.colorAttachments[0];
    color.texture     = target;
    color.loadAction  = MTLLoadActionClear;
    color.clearColor  = MTLClearColorMake(0, 0, 0, 0);
    color.storeAction = MTLStoreActionStore;
    auto encoder      = [commands renderCommandEncoderWithDescriptor:descriptor];
    [encoder setRenderPipelineState:pipeline];
    const auto controls = pass.Controls(frame.targets_[pass.source_].size_);
    [encoder setFragmentBytes:controls.data() length:sizeof(controls) atIndex:0];
    if (!shader->Vertex().metal_.empty()) {
        [encoder setVertexBytes:controls.data() length:sizeof(controls) atIndex:0];
    }
    for (unsigned index = 0; index < images.size(); ++index) {
        [encoder setFragmentTexture:images[index] atIndex:index];
        [encoder setFragmentSamplerState:samplers[index] atIndex:index];
    }
    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
    [encoder endEncoding];
}

/**
 * @brief Copy the packed rectangle array into an available frame slot.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param storage Storage backing the resource or staging operation.
 */
void MetalDevice::UploadCanvas(const Frame& frame, id<MTLBuffer> __strong& storage) {
    // Packed rectangle data copied once for this submission.
    const auto instances = std::span{frame.canvas_};
    if (instances.empty()) {
        return;
    }
    // Required byte count for the current frame slot.
    const auto byteCount = instances.size_bytes();
    if (!storage || storage.length < byteCount) {
        // Geometrically grown buffer capacity to amortize reallocations.
        const NSUInteger capacity = std::bit_ceil(std::max<std::size_t>(byteCount, 4096));
        storage = [device_ newBufferWithLength:capacity options:MTLResourceStorageModeShared];
        if (!storage) {
            throw MetalError("Allocating a Metal canvas instance buffer failed");
        }
    }
    std::memcpy(storage.contents, instances.data(), byteCount);
}

/**
 * @brief Blend a rectangle batch using one instanced Metal draw.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param commands Native command recording context for the current frame.
 * @param output Destination resource or buffer receiving the result.
 * @param canvas Canvas containing recorded drawing operations.
 * @param pass Recorded pass configuration and resource references.
 * @param clear Clear values or a recorded clear operation.
 */
void MetalDevice::DrawCanvas(
    const Frame&         frame,
    id<MTLCommandBuffer> commands,
    id<MTLTexture>       output,
    id<MTLBuffer>        canvas,
    const CanvasPass&    pass,
    const ClearPass*     clear) {
    // Load/store and attachment settings for the ordered pass.
    auto* descriptor = [MTLRenderPassDescriptor renderPassDescriptor];
    // Destination color attachment for the current pass.
    auto* color       = descriptor.colorAttachments[0];
    color.texture     = ColorTexture(pass.target_, frame, output);
    color.loadAction  = clear ? MTLLoadActionClear : MTLLoadActionLoad;
    color.storeAction = MTLStoreActionStore;
    if (clear) {
        color.clearColor = AsMetal(clear->color_);
    }
    // Encoder scoped to the current pass's attachments.
    id<MTLRenderCommandEncoder> encoder = [commands renderCommandEncoderWithDescriptor:descriptor];
    [encoder setRenderPipelineState:frame.Hdr() ? overlay_hdr_ : overlay_];
    [encoder setScissorRect:AsScissor(pass.clip_)];
    [encoder setVertexBuffer:canvas offset:pass.first_ * sizeof(CanvasInstance) atIndex:0];
    [encoder drawPrimitives:MTLPrimitiveTypeTriangleStrip
                vertexStart:0
                vertexCount:4
              instanceCount:pass.count_];
    [encoder endEncoding];
}

/**
 * @brief Walk the frame in order and fold adjacent target clears into their draw passes.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param output Destination resource or buffer receiving the result.
 * @param commands Native command recording context for the current frame.
 * @param canvas Canvas containing recorded drawing operations.
 * @param meshes Mesh uploads available after the slot's previous submission completed.
 */
void MetalDevice::Encode(
    const Frame&         frame,
    id<MTLTexture>       output,
    id<MTLCommandBuffer> commands,
    id<MTLBuffer>        canvas,
    MetalMeshStream&     meshes) {
    try {
        meshes.Reset();
        // A failed, abandoned or busy writer cannot prove the atlas contents. Reencode on miss
        // without waiting for the older command buffer to finish.
        if (shadow_writer_) {
            if (shadow_writer_.status != MTLCommandBufferStatusCompleted) {
                shadow_depth_cache_.Invalidate();
            }
            shadow_writer_ = nil;
        }
        // Never overwrite a page that a previously submitted command buffer can still read.
        loop_indices_    = nil;
        next_loop_index_ = kLoopIndexPage;
        volumes_.Collect();
        volume_projection_.Collect();
        std::erase_if(geometries_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(line_endpoints_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(wireframes_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(shadow_indices_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(
            custom_pipelines_, [](const auto& entry) { return entry.second.owner_.expired(); });
        std::erase_if(morph_buffers_, [](const auto& entry) { return entry.first.expired(); });
        material_data_.Collect();
        std::erase_if(textures_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(lookups_, [](const auto& entry) { return entry.first.expired(); });
        std::erase_if(retained_targets_, [](const auto& entry) { return entry.first.expired(); });
        PrepareTextureMipmaps(frame);
        targets_.resize(frame.targets_.size());
        if (!frame.skia_.empty()) {
#if defined(NXR_RENDER_HAS_SKIA)
            if (!skia_) {
                skia_ = CreateMetalSkiaContext(device_, queue_);
            }
            // Flush deferred Skia work into the shared queue before compositing draws sample its
            // images.
            for (const auto& pass : frame.skia_) {
                PaintMetalSkia(*skia_, ColorTexture(pass.target_, frame, output), pass);
            }
            if (!skia_->submit()) {
                throw MetalError("Submitting Skia Metal layers failed");
            }
#else
            throw MetalError("SkiaView requires a Skia-enabled renderer build");
#endif
        }
        // Execute frame order faithfully. A completed view image can be reused by later composition
        // and output passes.
        const ShadowPlan* residentShadow = nullptr;
        for (std::size_t index = 0; index < frame.passes_.size(); ++index) {
            // Current graph operation in resource dependency order.
            const auto& pass = frame.passes_[index];
            if (const auto* clear = std::get_if<ClearPass>(&pass)) {
                if (index + 1 < frame.passes_.size()) {
                    // Following canvas pass eligible to absorb this clear.
                    const auto* nextCanvas = std::get_if<CanvasPass>(&frame.passes_[index + 1]);
                    if (nextCanvas && nextCanvas->target_ == clear->target_) {
                        DrawCanvas(frame, commands, output, canvas, *nextCanvas, clear);
                        ++index;
                        continue;
                    }
                }
                // Load/store and attachment settings for the ordered pass.
                auto* descriptor = [MTLRenderPassDescriptor renderPassDescriptor];
                // Destination color attachment for the current pass.
                auto* color       = descriptor.colorAttachments[0];
                color.texture     = ColorTexture(clear->target_, frame, output);
                color.loadAction  = MTLLoadActionClear;
                color.storeAction = MTLStoreActionStore;
                color.clearColor  = AsMetal(clear->color_);
                [[commands renderCommandEncoderWithDescriptor:descriptor] endEncoding];
            } else if (const auto* drawPass = std::get_if<DrawPass>(&pass)) {
                Draw(frame, commands, output, *drawPass, residentShadow, meshes);
            } else if (const auto* canvasPass = std::get_if<CanvasPass>(&pass)) {
                DrawCanvas(frame, commands, output, canvas, *canvasPass, nullptr);
            } else if (const auto* depth = std::get_if<DepthPreviewPass>(&pass)) {
                PreviewDepth(frame, commands, output, *depth);
            } else if (const auto* copy = std::get_if<CopyColorPass>(&pass)) {
                const auto extent  = frame.targets_[copy->source_].size_;
                auto       encoder = [commands blitCommandEncoder];
                [encoder
                      copyFromTexture:ColorTexture(copy->source_, frame, output)
                          sourceSlice:0
                          sourceLevel:0
                         sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(extent.width_, extent.height_, 1)
                            toTexture:ColorTexture(copy->target_, frame, output)
                     destinationSlice:0
                     destinationLevel:0
                    destinationOrigin:MTLOriginMake(copy->destination_x_, copy->destination_y_, 0)];
                [encoder endEncoding];
            } else if (const auto* conversion = std::get_if<OutputPass>(&pass)) {
                const bool hdr      = frame.targets_[conversion->target_].hdr_;
                auto&      pipeline = hdr ? output_hdr_ : output_;
                if (!pipeline) {
                    // Only composition of an already encoded View needs a floating-point target.
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"OutputFragment"),
                        false,
                        false,
                        MTLPixelFormatRGBA16Float);
                }
                const float parameters[]{
                    conversion->transform_.exposure_,
                    static_cast<float>(conversion->transform_.tone_mapping_),
                    conversion->transform_.srgb_ ? 1.0f : 0.0f,
                    conversion->decode_srgb_ ? 1.0f : 0.0f};
                DrawFullscreen(
                    commands,
                    ColorTexture(conversion->source_, frame, output),
                    ColorTexture(conversion->target_, frame, output),
                    pipeline,
                    parameters);
            } else if (const auto* bokeh = std::get_if<BokehPass>(&pass)) {
                const bool hdr      = frame.targets_[bokeh->target_].hdr_;
                auto&      pipeline = bokeh_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"BokehFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                const auto controls = bokeh->Controls(frame.targets_[bokeh->source_].size_);
                DrawFullscreen(
                    commands,
                    ColorTexture(bokeh->source_, frame, output),
                    ColorTexture(bokeh->target_, frame, output),
                    pipeline,
                    controls,
                    DepthTexture(bokeh->depth_, frame));
            } else if (const auto* occlusion = std::get_if<OcclusionPass>(&pass)) {
                const bool hdr      = frame.targets_[occlusion->target_].hdr_;
                const bool external = bool(occlusion->external_depth_);
                auto&      pipeline = occlusion_[unsigned(hdr) + 2 * unsigned(external)];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(external ? @"ExternalOcclusionFragment" : @"OcclusionFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                auto encoder = BeginFullscreen(
                    commands,
                    ColorTexture(occlusion->target_, frame, output),
                    pipeline,
                    occlusion->controls_);
                [encoder setFragmentTexture:ColorTexture(occlusion->source_, frame, output)
                                    atIndex:0];
                const auto normals   = occlusion->normals_.value_or(occlusion->depth_);
                const auto depthMap  = external ? MaterialTexture(occlusion->external_depth_)
                                                : DepthTexture(occlusion->depth_, frame);
                const auto normalMap = external ? MaterialTexture(occlusion->external_normals_)
                                                : ColorTexture(normals, frame, output);
                const auto mask      = occlusion->selection_
                                           ? ColorTexture(*occlusion->selection_, frame, output)
                                           : normalMap;
                [encoder setFragmentTexture:depthMap atIndex:1];
                [encoder setFragmentTexture:normalMap atIndex:2];
                [encoder setFragmentTexture:mask atIndex:3];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [encoder endEncoding];
            } else if (const auto* outline = std::get_if<OutlinePass>(&pass)) {
                const bool mask  = outline->stage_ == OutlinePass::Stage::MASK;
                const bool sobel = outline->stage_ == OutlinePass::Stage::SOBEL;
                const bool hdr   = frame.targets_[outline->target_].hdr_;
                auto& pipeline = mask ? outline_mask_ : sobel ? sobel_outline_[hdr] : outline_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(mask ? @"OutlineMaskFragment" : @"OutlineFragment"),
                        false,
                        sobel,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                const auto pattern = outline->pattern_ ? MaterialTexture(outline->pattern_) : nil;
                auto       encoder = BeginFullscreen(
                    commands,
                    ColorTexture(outline->target_, frame, output),
                    pipeline,
                    outline->controls_,
                    sobel);
                const unsigned count = mask ? 3u : outline->inputs_.size();
                for (unsigned binding = 0; binding < count; ++binding) {
                    const auto index = outline->inputs_[binding];
                    const auto input = binding == 4 && pattern ? pattern
                                       : mask && binding < 2   ? DepthTexture(index, frame)
                                                               : ColorTexture(index, frame, output);
                    [encoder setFragmentTexture:input atIndex:binding];
                }
                if (!mask) {
                    [encoder setFragmentSamplerState:MaterialSampler(outline->pattern_) atIndex:0];
                }
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [encoder endEncoding];
            } else if (const auto* pixel = std::get_if<RenderPixelatedPass>(&pass)) {
                const bool hdr      = frame.targets_[pixel->target_].hdr_;
                auto&      pipeline = pixelated_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"RenderPixelatedFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                auto encoder = BeginFullscreen(
                    commands,
                    ColorTexture(pixel->target_, frame, output),
                    pipeline,
                    pixel->controls_);
                [encoder setFragmentTexture:ColorTexture(pixel->source_, frame, output) atIndex:0];
                [encoder setFragmentTexture:DepthTexture(pixel->source_, frame) atIndex:1];
                [encoder setFragmentTexture:ColorTexture(pixel->normals_, frame, output) atIndex:2];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [encoder endEncoding];
            } else if (const auto* mix = std::get_if<TransitionPass>(&pass)) {
                const bool hdr      = frame.targets_[mix->target_].hdr_;
                auto&      pipeline = transition_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"TransitionFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                const auto from    = ColorTexture(mix->source_, frame, output);
                const auto to      = ColorTexture(mix->to_, frame, output);
                const auto mask    = mix->coverage_ ? ColorTexture(*mix->coverage_, frame, output)
                                     : mix->mask_   ? MaterialTexture(mix->mask_)
                                                    : from;
                const auto sampler = MaterialSampler(mix->mask_);
                auto       encoder = BeginFullscreen(
                    commands, ColorTexture(mix->target_, frame, output), pipeline, mix->controls_);
                [encoder setFragmentTexture:from atIndex:0];
                [encoder setFragmentTexture:to atIndex:1];
                [encoder setFragmentTexture:mask atIndex:2];
                [encoder setFragmentSamplerState:sampler atIndex:0];
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [encoder endEncoding];
            } else if (const auto* lut = std::get_if<LutPass>(&pass)) {
                const bool hdr      = frame.targets_[lut->target_].hdr_;
                auto&      pipeline = lut_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"LutFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                DrawFullscreen(
                    commands,
                    ColorTexture(lut->source_, frame, output),
                    ColorTexture(lut->target_, frame, output),
                    pipeline,
                    lut->Controls(),
                    GetLookup(lut->lookup_));
            } else if (const auto* smaa = std::get_if<SmaaWeightsPass>(&pass)) {
                if (!smaa_weights_) {
                    smaa_weights_ = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"SmaaWeightsFragment"),
                        false,
                        false,
                        MTLPixelFormatRGBA16Float);
                }
                const auto  size = frame.targets_[smaa->source_].size_;
                const float step[]{1.0f / size.width_, 1.0f / size.height_};
                DrawFullscreen(
                    commands,
                    ColorTexture(smaa->source_, frame, output),
                    ColorTexture(smaa->target_, frame, output),
                    smaa_weights_,
                    step,
                    MaterialTexture(SmaaLookupTexture()));
            } else if (const auto* bloom = std::get_if<UnrealBloomCompositePass>(&pass)) {
                if (!unreal_bloom_) {
                    unreal_bloom_ = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"UnrealBloomCompositeFragment"),
                        false,
                        false,
                        MTLPixelFormatRGBA16Float);
                }
                auto encoder = BeginFullscreen(
                    commands,
                    ColorTexture(bloom->target_, frame, output),
                    unreal_bloom_,
                    bloom->gains_);
                for (unsigned i = 0; i < bloom->levels_.size(); ++i) {
                    [encoder setFragmentTexture:ColorTexture(bloom->levels_[i], frame, output)
                                        atIndex:i];
                }
                [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                [encoder endEncoding];
            } else if (const auto* atlas = std::get_if<HalftoneAtlasPass>(&pass)) {
                if (!halftone_atlas_) {
                    halftone_atlas_ = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"HalftoneAtlasFragment"),
                        false,
                        false,
                        colorFormat);
                }
                DrawFullscreen(
                    commands,
                    ColorTexture(atlas->source_, frame, output),
                    ColorTexture(atlas->target_, frame, output),
                    halftone_atlas_,
                    atlas->controls_);
            } else if (const auto* halftone = std::get_if<HalftonePass>(&pass)) {
                // Cache each destination format variant on first use.
                const bool hdr      = frame.targets_[halftone->target_].hdr_;
                auto&      pipeline = halftone_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"HalftoneFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                DrawFullscreen(
                    commands,
                    ColorTexture(halftone->source_, frame, output),
                    ColorTexture(halftone->target_, frame, output),
                    pipeline,
                    halftone->controls_,
                    ColorTexture(halftone->atlas_.value_or(halftone->source_), frame, output));
            } else if (const auto* custom = std::get_if<ShaderPass>(&pass)) {
                DrawShader(frame, commands, output, *custom);
            } else if (const auto* effect = std::get_if<PostProcessPass>(&pass)) {
                const bool hdr      = frame.targets_[effect->target_].hdr_;
                const bool fxaa     = effect->effect_.kind_ == PostEffect::FXAA;
                auto&      pipeline = fxaa ? fxaa_[hdr] : color_effects_[hdr];
                if (!pipeline) {
                    pipeline = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(fxaa ? @"FxaaFragment" : @"ColorEffectsFragment"),
                        false,
                        false,
                        hdr ? MTLPixelFormatRGBA16Float : colorFormat);
                }
                const auto  extent = frame.targets_[effect->source_].size_;
                const float pixelSize[]{1.0f / extent.width_, 1.0f / extent.height_};
                const auto  controls = ColorEffectControls(*effect, extent);
                const auto  source   = ColorTexture(effect->source_, frame, output);
                const auto& texture  = effect->EffectTexture();
                // The single color PSO declares both textures even for effects without a secondary
                // input.
                const auto overlay = fxaa      ? nil
                                     : texture ? MaterialTexture(texture)
                                     : effect->overlay_
                                         ? ColorTexture(*effect->overlay_, frame, output)
                                         : source;
                DrawFullscreen(
                    commands,
                    source,
                    ColorTexture(effect->target_, frame, output),
                    pipeline,
                    fxaa ? std::span<const float>{pixelSize} : std::span<const float>{controls},
                    overlay,
                    fxaa ? nil : MaterialSampler(texture));
            } else {
                // Source/target transfer with the resolved view filters.
                const auto& composite = std::get<CompositePass>(pass);
                if (composite.accumulate_ && !accumulator_) {
                    accumulator_ = Pipeline(
                        Function(@"CompositeVertex"),
                        Function(@"CompositeFragment"),
                        false,
                        false,
                        MTLPixelFormatRGBA16Float,
                        0,
                        std::nullopt,
                        1,
                        true);
                }
                const auto pipeline = composite.accumulate_                    ? accumulator_
                                      : frame.targets_[composite.target_].hdr_ ? composite_hdr_
                                                                               : composite_;
                // Load/store and attachment settings for the ordered pass.
                auto* descriptor = [MTLRenderPassDescriptor renderPassDescriptor];
                // Destination color attachment for the current pass.
                auto* color       = descriptor.colorAttachments[0];
                color.texture     = ColorTexture(composite.target_, frame, output);
                color.loadAction  = composite.clear_ ? MTLLoadActionClear : MTLLoadActionLoad;
                color.storeAction = MTLStoreActionStore;
                if (composite.clear_) {
                    color.clearColor = AsMetal(*composite.clear_);
                }
                // Encoder scoped to the current pass's attachments.
                id<MTLRenderCommandEncoder> encoder =
                    [commands renderCommandEncoderWithDescriptor:descriptor];
                [encoder setRenderPipelineState:pipeline];
                const auto count = frame.CompositeCount(index);
                for (std::size_t i = 0; i < count; ++i) {
                    /*
                     * Only placement, filtering and the retained texture vary across
                     * this run. Preserve painter order for overlapping transparent views.
                     */
                    const auto& layer  = std::get<CompositePass>(frame.passes_[index + i]);
                    const auto  source = ColorTexture(layer.source_, frame, output);
                    // Placement of the filtered image in the parent target.
                    const auto& rect = layer.destination_;
                    [encoder setViewport:MTLViewport{
                                             double(rect.x_),
                                             double(rect.y_),
                                             double(rect.width_),
                                             double(rect.height_),
                                             0,
                                             1}];
                    [encoder setScissorRect:AsScissor(layer.clip_)];
                    [encoder setFragmentTexture:source atIndex:0];
                    // Grayscale and opacity constants passed in one shader argument.
                    const float filters[]{
                        layer.grayscale_,
                        layer.opacity_,
                        layer.film_offset_[0],
                        layer.film_offset_[1]};
                    [encoder setFragmentBytes:filters length:sizeof(filters) atIndex:0];
                    [encoder drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
                }
                index += count - 1;
                [encoder endEncoding];
            }
        }
        TrimForwardPipelineCache(forward_pipeline_capacity_);
    } catch (...) {
        // Repeated attempts after an encoding error must still respect the residency budget.
        TrimForwardPipelineCache(forward_pipeline_capacity_);
        throw;
    }
}

/**
 * @brief Submit View updates on the Metal command queue without a drawable.
 * @param frame Recorded frame and the resources referenced by its passes.
 */
void MetalDevice::Update(const Frame& frame) {
    @autoreleasepool {
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        if (!commands) {
            throw MetalError("Creating Metal View update command buffer failed");
        }
        // The command buffer retains this upload until the independent update completes.
        id<MTLBuffer> canvas = nil;
        UploadCanvas(frame, canvas);
        MetalMeshStream meshes;
        Encode(frame, nil, commands, canvas, meshes);
        [commands commit];
    }
}

/**
 * @brief Encode directly into a host Metal texture or copy the retained SceneView output.
 * @param frame Recorded View and composition passes.
 * @param target Destination that the host will consume on the same command queue.
 */
void MetalDevice::RenderToTexture(const Frame& frame, const HostTexture& target) {
    @autoreleasepool {
        /*
         * The destination must match the existing byte-output pipelines.
         */
        id<MTLTexture> output = (__bridge id<MTLTexture>)reinterpret_cast<void*>(target.handle_);
        if (output.device != device_ || output.textureType != MTLTextureType2D ||
            output.pixelFormat != colorFormat || output.sampleCount != 1 ||
            output.width != static_cast<NSUInteger>(target.size_.width_) ||
            output.height != static_cast<NSUInteger>(target.size_.height_) ||
            !(output.usage & MTLTextureUsageRenderTarget) ||
            !(output.usage & MTLTextureUsageShaderRead) ||
            output.storageMode == MTLStorageModeMemoryless ||
            output.hazardTrackingMode == MTLHazardTrackingModeUntracked) {
            throw std::invalid_argument("Incompatible host Metal texture");
        }

        /*
         * A regular command buffer retains the output and all encoded transient resources.
         */
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        if (!commands) {
            throw MetalError("Creating host Metal command buffer failed");
        }
        id<MTLBuffer> canvas = nil;
        UploadCanvas(frame, canvas);
        MetalMeshStream meshes;
        Encode(frame, output, commands, canvas, meshes);
        if (frame.HasRetainedOutput()) {
            /*
             * A direct SceneView keeps its paint for later retained composition.
             */
            id<MTLBlitCommandEncoder> copy = [commands blitCommandEncoder];
            if (!copy) {
                throw MetalError("Creating host Metal color copy failed");
            }
            [copy copyFromTexture:ColorTexture(frame.output_target_, frame, output)
                      sourceSlice:0
                      sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(output.width, output.height, 1)
                        toTexture:output
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [copy endEncoding];
        }
        [commands commit];
    }
}

/**
 * @brief Submit and wait on the full offscreen color target without a staging blit.
 * @param frame Recorded passes including the final color output.
 * @param profile Optional timing of resource preparation, encoding, commit and completion.
 */
void MetalDevice::RenderOffscreenAndWait(const Frame& frame, OffscreenCompletionProfile* profile) {
    @autoreleasepool {
        auto phase = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
        id<MTLTexture> output = nil;
        if (!frame.HasRetainedOutput()) {
            const auto size = frame.OutputSize();
            if (readback_output_.width != static_cast<NSUInteger>(size.width_) ||
                readback_output_.height != static_cast<NSUInteger>(size.height_)) {
                readback_output_ = GetTexture(size, colorFormat, MTLTextureUsageRenderTarget);
            }
            output = readback_output_;
        }
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        if (!commands) {
            throw MetalError("Creating Metal offscreen command buffer failed");
        }
        // The previous offscreen submission is complete before reusing its upload buffers.
        UploadCanvas(frame, readback_canvas_);
        if (profile) {
            profile->prepare_ms_ = OffscreenCompletionProfile::Lap(phase);
        }
        Encode(frame, output, commands, readback_canvas_, readback_meshes_);
        if (profile) {
            profile->encode_ms_ = OffscreenCompletionProfile::Lap(phase);
        }
        [commands commit];
        if (profile) {
            profile->submit_ms_ = OffscreenCompletionProfile::Lap(phase);
        }
        [commands waitUntilCompleted];
        if (profile) {
            profile->wait_ms_ = ReadbackProfile::Elapsed(phase);
        }
        if (commands.status != MTLCommandBufferStatusCompleted) {
            throw MetalError("Completing Metal offscreen frame failed", commands.error);
        }
        if (profile) {
            const auto gpuStart     = commands.GPUStartTime;
            const auto gpuEnd       = commands.GPUEndTime;
            profile->gpu_render_ms_ = gpuStart > 0 && gpuEnd > gpuStart
                                          ? std::optional{(gpuEnd - gpuStart) * 1000}
                                          : std::nullopt;
        }
    }
}

/**
 * @brief Limit CPU submissions to three in-flight frames and submit one drawable.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return Whether the frame was rendered or could not be submitted.
 */
PresentResult MetalDevice::Present(const Frame& frame) {
    @autoreleasepool {
        if (dispatch_semaphore_wait(in_flight_, DISPATCH_TIME_NOW) != 0) {
            return {FrameStatus::SKIPPED};
        }
        try {
            // Drawable supplied by the currently attached layer.
            id<CAMetalDrawable> drawable = [layer_ nextDrawable];
            const auto          size     = frame.OutputSize();
            if (!drawable || drawable.texture.width != unsigned(size.width_) ||
                drawable.texture.height != unsigned(size.height_)) {
                dispatch_semaphore_signal(in_flight_);
                return {FrameStatus::SKIPPED};
            }
            // Single command buffer receiving all operations for this target.
            id<MTLCommandBuffer> commands = [queue_ commandBuffer];
            if (!commands) {
                throw MetalError("Creating Metal command buffer failed");
            }
            // Upload buffer whose previous submission is complete.
            auto& canvas = window_canvas_[canvas_slot_];
            UploadCanvas(frame, canvas);
            Encode(frame, drawable.texture, commands, canvas, window_meshes_[canvas_slot_]);
            if (frame.HasRetainedOutput()) {
                // Preserve the View's backing image and write the host drawable as a render target.
                constexpr float kIdentity[]{1, 0, 0, 0};
                DrawFullscreen(
                    commands,
                    ColorTexture(frame.output_target_, frame, nil),
                    drawable.texture,
                    output_,
                    kIdentity);
            }
            [commands presentDrawable:drawable];
            // Semaphore retained by the completion block independently of the device.
            auto       completed = in_flight_;
            const auto timings   = gpu_frame_times_;
            [commands addCompletedHandler:^(id<MTLCommandBuffer> command) {
              if (timings && command.status == MTLCommandBufferStatusCompleted) {
                  const auto start = command.GPUStartTime;
                  const auto end   = command.GPUEndTime;
                  if (start > 0 && end > start) {
                      timings->Record(static_cast<float>((end - start) * 1000));
                  }
              }
              dispatch_semaphore_signal(completed);
            }];
            [commands commit];
            canvas_slot_ = (canvas_slot_ + 1) % window_canvas_.size();
            return {FrameStatus::RENDERED};
        } catch (...) {
            dispatch_semaphore_signal(in_flight_);
            throw;
        }
    }
}

/**
 * @brief Render to an offscreen image and blit to a row-aligned shared staging buffer.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param profile Optional CPU and GPU render timings without the final blit in the GPU interval.
 * @return Owning image containing the requested pixels.
 */
Image MetalDevice::Readback(const Frame& frame, ReadbackProfile* profile) {
    @autoreleasepool {
        const auto start =
            profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
        // Extent of the public readback image.
        const auto size = frame.OutputSize();
        // Output row size without staging alignment padding.
        const auto rowBytes = static_cast<NSUInteger>(size.width_) * 4;
        // Aligned row pitch required by the texture-to-buffer blit.
        const auto stride    = (rowBytes + 255) & ~NSUInteger{255};
        const auto byteCount = stride * size.height_;
        // Common capture sizes reuse the last output. Large one-off exports release on return.
        constexpr NSUInteger kRetainedBytes = 32 * 1024 * 1024;
        const bool           retained       = frame.HasRetainedOutput();
        id<MTLTexture>       output         = retained ? nil : readback_output_;
        id<MTLBuffer>        buffer         = readback_pixels_;
        if (!retained && (output.width != static_cast<NSUInteger>(size.width_) ||
                          output.height != static_cast<NSUInteger>(size.height_))) {
            output = GetTexture(size, colorFormat, MTLTextureUsageRenderTarget);
        }
        if (buffer.length < byteCount) {
            buffer = [device_ newBufferWithLength:byteCount options:MTLResourceStorageModeShared];
        }
        id<MTLCommandBuffer> commands = [queue_ commandBuffer];
        // Separate the blit only for profiling, with both buffers submitted to the same queue.
        id<MTLCommandBuffer> copy = profile ? [queue_ commandBuffer] : commands;
        if (!buffer || !commands || !copy) {
            throw MetalError("Allocating Metal readback resources failed");
        }
        if (byteCount <= kRetainedBytes) {
            if (!retained) {
                readback_output_ = output;
            }
            readback_pixels_ = buffer;
        }
        UploadCanvas(frame, readback_canvas_);
        Encode(frame, output, commands, readback_canvas_, readback_meshes_);
        // Copies the GPU result into shared staging memory.
        id<MTLBlitCommandEncoder> blit = [copy blitCommandEncoder];
        [blit copyFromTexture:ColorTexture(frame.output_target_, frame, output)
                         sourceSlice:0
                         sourceLevel:0
                        sourceOrigin:MTLOriginMake(0, 0, 0)
                          sourceSize:MTLSizeMake(size.width_, size.height_, 1)
                            toBuffer:buffer
                   destinationOffset:0
              destinationBytesPerRow:stride
            destinationBytesPerImage:stride * size.height_];
        [blit endEncoding];
        const auto submitted = profile ? ReadbackProfile::Clock::now() : start;
        [commands commit];
        if (profile) {
            [copy commit];
        }
        [copy waitUntilCompleted];
        if (commands.status != MTLCommandBufferStatusCompleted) {
            throw MetalError("Metal readback failed", commands.error);
        }
        if (copy.status != MTLCommandBufferStatusCompleted) {
            throw MetalError("Metal pixel transfer failed", copy.error);
        }
        // RGBA output allocated after the GPU reports completion.
        Image result{size, std::vector<std::uint8_t>(rowBytes * size.height_)};
        // Beginning of the completed BGRA staging data.
        const auto* source   = static_cast<const std::uint8_t*>(buffer.contents);
        const bool  bottomUp = frame.targets_[frame.output_target_].bottom_up_readback_;
        for (int y = 0; y < size.height_; ++y) {
            // Current staged row including optional trailing padding.
            const auto* row = source + (bottomUp ? size.height_ - 1 - y : y) * stride;
            // Tightly packed destination row for channel conversion.
            auto* pixels = result.pixels_.data() + y * rowBytes;
            for (NSUInteger x = 0; x < rowBytes; x += 4) {
                pixels[x]     = row[x + 2];
                pixels[x + 1] = row[x + 1];
                pixels[x + 2] = row[x];
                pixels[x + 3] = row[x + 3];
            }
        }
        if (profile) {
            profile->encode_ms_ =
                std::chrono::duration<double, std::milli>(submitted - start).count();
            profile->complete_ms_   = ReadbackProfile::Elapsed(submitted);
            const auto gpuStart     = commands.GPUStartTime;
            const auto gpuEnd       = commands.GPUEndTime;
            profile->gpu_render_ms_ = gpuStart > 0 && gpuEnd > gpuStart
                                          ? std::optional{(gpuEnd - gpuStart) * 1000}
                                          : std::nullopt;
        }
        return result;
    }
}

}  // namespace

/**
 * @brief Initialize and return the native Metal implementation.
 * @param options Options controlling the requested operation.
 * @return The owned graphics backend device, or null if initialization failed.
 */
std::unique_ptr<Device> MakeMetalDevice(const IsolatedOptions& options) {
    return std::make_unique<MetalDevice>(options);
}

}  // namespace XOS::Nerion::Detail
