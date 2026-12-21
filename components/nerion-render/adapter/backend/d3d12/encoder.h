/**
 * @file encoder.h
 * @brief Encode shared frame plans and own device-local color targets and geometry uploads.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_ENCODER_H
#define NXR_RENDER_ADAPTER_D3D12_ENCODER_H

#include "../../frame.h"
#include "../../material-data-cache.h"
#include "../../pipeline-lru.h"
#include "../../raster-depth-bias.h"
#include "../../texture-uv.h"
#include "custom-pipelines.h"
#include "frame-slot.h"
#include "image-input.h"
#include "instance-stream.h"
#include "lit-material.h"
#include "mesh-buffer.h"
#include "pipelines.h"
#include "pose-uploads.h"
#include "root-bindings.h"
#include "target.h"
#include "shadow-atlas.h"
#include "textures.h"
#include "world-light-uploads.h"

#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>

namespace XOS::Nerion::Detail::D3D {

class SkiaContext;

/**
 * @brief Record one compositor plan into a native list. All cached objects belong to the stream.
 */
class Encoder final {
public:

    /**
     * @brief Set up reusable native pipelines and per-device descriptor increments.
     * @param device Native device owned by the submission stream.
     * @param capacity Configured pipeline cache limit.
     */
    Encoder(ID3D12Device* device, std::size_t capacity);

    /**
     * @brief Check feature coverage without opening or altering the active command list.
     * @param frame Immutable frame plan to validate.
     * @param outputFormat Override for the final transient attachment, or UNKNOWN for its planned
     * format.
     * @param exportColor Whether a native output transfer will sample the graph's resolved color.
     * @return Upper bound on the number of sampled image descriptors.
     */
    UINT CheckPlan(
        const Frame& frame,
        DXGI_FORMAT  outputFormat = DXGI_FORMAT_UNKNOWN,
        bool         exportColor  = false);

    /**
     * @brief Encode the frame graph and expose its resolved output for copies or presentation.
     * @param frame Shared frame plan and resource descriptors.
     * @param slot Active command list, leased until its fence completes.
     * @param images Descriptor count returned by CheckPlan.
     * @param resolve Whether the caller uses the composed output.
     * @param output Optional native attachment replacing the planned transient output target.
     * @return Resolved frame color or null for updates that produce retained views only.
     */
    Target* Record(
        const Frame& frame,
        FrameSlot&   slot,
        UINT         images,
        bool         resolve,
        Target*      output = nullptr);

    /**
     * @brief Transfer resolved display bytes between RGBA8 and BGRA8 attachments on the GPU.
     * @param source Graph color at the output extent, in COMMON state.
     * @param destination Distinct, equally sized linear RTV in COMMON, leased by the caller.
     * @details Call after Record with a descriptor reserved through CheckPlan.
     */
    void TransferOutput(Target& source, Target& destination);

#if defined(NXR_RENDER_HAS_D3D12_SKIA)
    /**
     * @brief Paint retained Skia layers whose targets have been prepared by Record().
     * @param frame The same frame plan used to record the compositor.
     * @param context Ganesh context on the command queue that will execute the compositor.
     */
    void PaintSkiaLayers(const Frame& frame, SkiaContext& context);
#endif

    /**
     * @brief Drop geometry uploads that may have been populated by the failed recording.
     */
    void Cancel() noexcept;

    /**
     * @brief Native pipeline cache shared by every frame and View.
     */
    Pipelines pipelines_;

private:

    /**
     * @brief Preserve the selected attachment across submitted frames by View identity.
     * @param descriptor Color extent, format, sample count and optional retained owner.
     * @param index Compiled physical target slot.
     * @return Attachment to retain through this submission.
     */
    Target& ResolveTarget(const FrameTarget& descriptor, unsigned index);

    /**
     * @brief Record one mesh scene into its target and resolve native MSAA if required.
     * @param frame Shared draw packet storage.
     * @param pass Scene's draw range and clip.
     */
    void DrawScene(const Frame& frame, const DrawPass& pass);

    /**
     * @brief Common extent targets reused through the direct queue.
     * @details Full-resolution slots store the surface, ambient, diffuse and specular guides.
     * Reduced-resolution users borrow only the first two slots for filtering.
     */
    using ScreenTargets = std::array<std::unique_ptr<Target>, 4>;

    /**
     * @brief Store matching color pyramids for consecutive View submissions.
     */
    using BackdropCache = PipelineLru<std::uint64_t, std::unique_ptr<Target>>;

    /**
     * @brief Obtain and lease only the stage's requested scratch targets.
     * @param cache Bounded extent cache for either full guides or reduced filtering.
     * @param size Common physical extent of the attachments.
     * @param formats Format of each used slot. UNKNOWN skips an inactive slot.
     * @return Targets available in submission order without GPU readback.
     */
    ScreenTargets& PrepareScreenTargets(
        PipelineLru<std::uint64_t, ScreenTargets>& cache,
        PixelSize                                  size,
        std::span<const DXGI_FORMAT>               formats);

    /**
     * @brief Share readable guides between the opaque reflection, diffuse and occlusion passes.
     * @param frame Frame that owns current and previous history targets.
     * @param pass Scene settings and View clip used by the configured stages.
     * @param lighting Projection used to reconstruct the opaque surface.
     * @param target Current color and depth before transparency.
     * @param guides MRT attachments filled during the opaque draw.
     * @param environment Readable IBL atlas, or null for an unlit environment.
     */
    void ResolveScreenLighting(
        const Frame&         frame,
        const DrawPass&      pass,
        const SceneLighting& lighting,
        Target&              target,
        const ScreenTargets& guides,
        ID3D12Resource*      environment);

    /**
     * @brief Apply depth-guided scene contact obscurance before any transparent draws.
     * @param pass Opaque draw prefix, viewport and scene AO controls.
     * @param lighting Projection and camera type needed by the AO reconstruction.
     * @param target Opaque scene color and depth at the end of the first draw range.
     * @param guides World normals and the independently shaded ambient contribution.
     */
    void ResolveAmbientOcclusion(
        const DrawPass&      pass,
        const SceneLighting& lighting,
        Target&              target,
        const ScreenTargets& guides);

    /**
     * @brief Gather and resolve screen and world diffuse lighting, with optional history.
     * @param frame Frame that retains native history input and output ownership.
     * @param pass View extent and configured diffuse lighting stages.
     * @param lighting World projection and view properties.
     * @param target Scene color updated by the additive resolve.
     * @param opaqueColor Original opaque beauty in COMMON state.
     * @param guides Shared screen inputs in pixel-readable state.
     */
    void ResolveIndirectLight(
        const Frame&         frame,
        const DrawPass&      pass,
        const SceneLighting& lighting,
        Target&              target,
        ID3D12Resource*      opaqueColor,
        const ScreenTargets& guides);

    /**
     * @brief Trace and resolve scene reflections against the original opaque beauty.
     * @param frame Frame owning reflection history targets.
     * @param pass Scene lighting options and View clip.
     * @param lighting Projection and camera of the opaque range.
     * @param target Color destination and readable depth.
     * @param opaqueColor Independent opaque mip pyramid in COMMON state.
     * @param guides World normal, roughness and specular response in pixel-read state.
     * @param environment Atlas in pixel-read state, or null for a zero IBL term.
     */
    void ResolveReflections(
        const Frame&         frame,
        const DrawPass&      pass,
        const SceneLighting& lighting,
        Target&              target,
        Target&              opaqueColor,
        const ScreenTargets& guides,
        ID3D12Resource*      environment);

    /**
     * @brief Transition reflected attachments at the start or end of a receiver run.
     * @param capture Completed target retained by the current submission.
     * @param readable Whether the receivers will sample the attachments next.
     */
    void SetPlanarCaptureReadable(Target& capture, bool readable);

    /**
     * @brief Restore the reflected images after a fullscreen pass reuses their tables.
     * @param capture Completed target already in shader-readable state.
     */
    void BindPlanarCaptureImages(const Target& capture);

    /**
     * @brief Supply reflection UV and height reconstruction controls.
     * @param frame Frame that owns the optional depth fade.
     * @param pass Main View raster, including its sample jitter.
     * @param draw Mirror receiver in the current draw range.
     * @param target Main View target used to normalize fragment coordinates.
     */
    void BindPlanarParameters(
        const Frame&    frame,
        const DrawPass& pass,
        const Draw&     draw,
        const Target&   target);

    /**
     * @brief Freeze the clipped opaque color and prepare all levels the glass shader may sample.
     * @param source Resolved opaque scene used as a source or owned auxiliary image.
     * @param clip Captured rectangle in the source image.
     * @param reuseSource True if the auxiliary source already owns its complete mip chain.
     * @param resolveMsaa True to resolve the full source directly from its active MSAA attachment.
     * @param reflectRaster True if the active samples were rendered bottom-up.
     * @param scratch Cache for independent snapshots such as SSR. Null uses the glass cache.
     * @return GPU texture in COMMON state, valid through the frame fence.
     */
    Target& CaptureBackdrop(
        Target&          source,
        const PixelRect& clip,
        bool             reuseSource,
        bool             resolveMsaa   = false,
        bool             reflectRaster = false,
        BackdropCache*   scratch       = nullptr);

    /**
     * @brief Average a bottom-up four-sample surface directly into a top-down color image.
     * @param source Target owning the active MSAA color samples.
     * @param destination Primary resolve or matching full-size glass backdrop.
     */
    void ResolveMirroredMsaa(Target& source, Target& destination);

    /**
     * @brief Initialize a constant backdrop when no opaque packets precede the glass.
     * @param format Format used for the scene's linear color.
     * @param color Straight clear color to premultiply once.
     * @return Reusable one-texel image in COMMON state.
     */
    Target& UniformBackdrop(DXGI_FORMAT format, const Color& color);

    /**
     * @brief Allocate or reuse the matching private optical target and keep it alive for this list.
     * @param cached Current bounded scratch entry for this capture type.
     * @param size Requested physical extent.
     * @param format Matching native color format.
     * @return Owned target in the cache, retained through the active submission.
     */
    Target& PrepareBackdrop(std::unique_ptr<Target>& cached, PixelSize size, DXGI_FORMAT format);

    /**
     * @brief Rasterize the current View's atlas or reuse the last matching opaque render.
     * @param frame Frame that retains every caster packet.
     * @param plan Light face layout, projected matrices and caster order.
     */
    void DrawShadows(const Frame& frame, const ShadowPlan& plan);

    /**
     * @brief Bind immutable geometry streams to input assembly and return shader-addressable data.
     * @param geometry Packet's geometry snapshot.
     * @return Shared native buffer.
     */
    MeshBuffer& BindGeometry(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Issue the selected triangle or line interval, closing a sliced loop if needed.
     * @param draw Immutable geometry and source draw interval.
     * @param mesh Bound allocation holding the original and optional edge indices.
     * @param range Effective draw interval, including any prepacked full-loop closure.
     * @param instances Number of compatible placements sourced by the active vertex shader.
     */
    void DrawGeometryRange(const Draw& draw, MeshBuffer& mesh, DrawRange range, UINT instances = 1);

    /**
     * @brief Draw an index interval and bind the index stream only when its address changes.
     * @param indices Native view of the original or alternate index stream.
     * @param range Triangle or line interval expressed in indices.
     * @param instances Number of placements in the draw.
     * @param owner Alternate allocation to retain in the slot, or null for already retained data.
     */
    void DrawIndexedRange(
        const D3D12_INDEX_BUFFER_VIEW& indices,
        DrawRange                      range,
        UINT                           instances,
        ID3D12Resource*                owner = nullptr);

    /**
     * @brief Draw the visible runs of one immutable point cloud.
     * @param frame Shared camera and clipping plane storage.
     * @param pass Receiving scene raster and pixel ratio.
     * @param draw Point geometry, style and active Morph.
     * @param target Physical destination for the point raster.
     * @param reflectRaster True when the scene resolves from a bottom-up MSAA attachment.
     */
    void DrawPoints(
        const Frame&    frame,
        const DrawPass& pass,
        const Draw&     draw,
        const Target&   target,
        bool            reflectRaster);

    /**
     * @brief Draw an immutable projected Gaussian stream in its stable depth order.
     * @param pass Scene pass carrying the active camera sample shift.
     * @param draw Sorted projected ellipses and node opacity.
     * @param target Destination controlling physical blend and sample count.
     */
    void DrawGaussians(const DrawPass& pass, const Draw& draw, const Target& target);

    /**
     * @brief Dispatch all placements through one immutable grid binding.
     * @param frame Scene and camera data.
     * @param pass Camera sample jitter.
     * @param draw Recorded scalar volume.
     * @param target Active depth and color attachments.
     * @param reflectRaster Whether a mirrored resolve reverses rows.
     */
    void DrawVolume(
        const Frame&    frame,
        const DrawPass& pass,
        const Draw&     draw,
        const Target&   target,
        bool            reflectRaster);

    /**
     * @brief Draw visible wide-line runs with the shared packed stroke controls.
     * @param frame Camera and clipping data used to shade expanded segments.
     * @param pass Receiving View raster and logical pixel scale.
     * @param draw Stroke material and immutable endpoint data.
     * @param target Native color format, size and sample count.
     */
    void
    DrawWideLines(const Frame& frame, const DrawPass& pass, const Draw& draw, const Target& target);

    /**
     * @brief Upload the compact endpoint stream once per eligible geometry and keep it alive.
     * @param geometry Immutable full segment data, shared by all responding Views.
     * @return GPU resource leased through the current frame.
     */
    ID3D12Resource* GetWideLineEndpoints(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Bind active skin and Morph ranges for beauty and shadow vertex shaders.
     * @param draw Packet whose pose must precede the light or camera projection.
     * @param mesh Bound immutable geometry containing the original indices and pose streams.
     */
    void BindPose(const Draw& draw, const MeshBuffer& mesh);

    /**
     * @brief Bind packed depth or shadow coverage controls and the corresponding texture tables.
     * @param draw Packet owning the base texture and original mesh UV streams.
     * @param surface Geometry and displacement controls shared with the shadow caster.
     * @param alpha Independent green-channel coverage image, if authored.
     * @param controls Packing or shadow mask mode, opacity, cutoff and requested map binding.
     */
    void BindMeshDepth(
        const Draw&                           draw,
        const MeshLitParameters&              surface,
        const std::shared_ptr<const Texture>& alpha,
        glm::vec4                             controls);

    /**
     * @brief Use the vertex-visible native material table for an authored height sample.
     * @param height Nonnull displacement map with an independent sampler.
     */
    void BindHeightMap(const std::shared_ptr<const Texture>& height);

    /**
     * @brief Bind baked light, coverage and optional vertex cube data of an unlit draw.
     * @param draw Immutable Basic material and the mesh UV streams it can address.
     * @param cubeView Camera used by the cube program, or null for ordinary maps.
     * @param bindTables Whether descriptor bindings differ from the previous draw.
     */
    void BindBasicMaps(const Draw& draw, const SceneLighting* cubeView, bool bindTables);

    /**
     * @brief Bind the UV transform and projected local planes used by a raster draw.
     * @param frame Submission containing the projected local clipping records.
     * @param coordinates Packed map transform and camera fog opt-out.
     * @param raster Index of the local planes. Zero selects an unclipped material.
     * @param blendScale Optional source RGB multiplier for mixed constant factors.
     * @param worldEmitter Whether world-space GI has already integrated this draw's emission.
     */
    void BindRasterMaterial(
        const Frame&                frame,
        const TextureUv&            coordinates,
        unsigned                    raster       = 0,
        const std::array<float, 4>* blendScale   = nullptr,
        bool                        worldEmitter = false);

    /**
     * @brief Resolve one material's blend policy and bind a changed hardware constant.
     * @param material Immutable scene material of the active draw.
     * @param format Destination format for source-term conversion when needed.
     * @return Blend identity and optional source multiplier for the same draw.
     */
    [[nodiscard]] BlendBinding BindMaterialBlend(const MeshMaterial& material, DXGI_FORMAT format);

    /**
     * @brief Submit one batch of premultiplied canvas rectangles.
     * @param frame Shared canvas packet storage.
     * @param pass Destination and batch range.
     */
    void DrawCanvas(const Frame& frame, const CanvasPass& pass);

    /**
     * @brief Evaluate an application program using the custom root layout already bound.
     * @param source Completed source image from the preceding stack stage.
     * @param target Destination cleared to transparent before shading.
     * @param pass Application textures and dynamic parameters.
     */
    void DrawCustom(Target& source, Target& target, const ShaderPass& pass);

    /**
     * @brief Type stored in the shared frame's ordered pass list.
     */
    using FramePass = decltype(Frame::passes_)::value_type;

    /**
     * @brief Blend adjoining layers while keeping their common destination bound.
     * @param target Parent attachment entering and leaving in COMMON.
     * @param passes Consecutive composites whose source textures are already resolved.
     */
    void DrawComposites(Target& target, std::span<const FramePass> passes);

    /**
     * @brief Bind a fullscreen destination and transition each distinct input to shader read.
     * @param target Output attachment.
     * @param viewport Full logical placement within the target.
     * @param clip Visible scissor within the placement.
     * @param inputs Resources and previous states in shader binding order.
     * @param roots Active root layout's image tables in binding order.
     * @param barriers Caller storage for the target and one barrier per input.
     * @param clear Optional straight-alpha clear color.
     * @return Portion of caller storage written, to be reversed after the draw.
     */
    [[nodiscard]] std::span<D3D12_RESOURCE_BARRIER> BeginFullscreen(
        Target&                           target,
        const PixelRect&                  viewport,
        const PixelRect&                  clip,
        std::span<const ImageInput>       inputs,
        std::span<const UINT>             roots,
        std::span<D3D12_RESOURCE_BARRIER> barriers,
        const Color*                      clear);

    /**
     * @brief Restore the built-in root and invalidate its last cached native bindings.
     */
    void BindStandardRoot();

    /**
     * @brief Update a root table only when the command list would bind a different handle.
     * @param root Descriptor-table index in the currently bound graphics root signature.
     * @param handle GPU handle in this recording's image or sampler heap.
     */
    void BindDescriptorTable(UINT root, D3D12_GPU_DESCRIPTOR_HANDLE handle) {
        auto& bound = bound_descriptor_tables_[root];
        /*
         * A table may stay live across PSO and draw changes within the same root layout.
         */
        if (bound != handle.ptr) {
            slot_->list_->SetGraphicsRootDescriptorTable(root, handle);
            bound = handle.ptr;
        }
    }

    /**
     * @brief Composite a sampled attachment into a viewport using a fullscreen triangle.
     * @param source Source frame attachment.
     * @param target Destination frame attachment.
     * @param viewport Position and extent of the complete image.
     * @param clip Visible subsection of the viewport.
     * @param program Shader choosing filtered composition or display conversion.
     * @param blend Fixed-function blend mode.
     * @param controls Shader constants in root block b0.
     * @param clear Optional straight-alpha destination initialization.
     * @param inputs Additional sampled attachments. Null selects the authored texture.
     * @param texture Optional immutable image with an authored sampler.
     */
    void DrawImage(
        Target&                               source,
        Target&                               target,
        const PixelRect&                      viewport,
        const PixelRect&                      clip,
        Program                               program,
        unsigned                              blend,
        std::span<const float>                controls,
        const Color*                          clear   = nullptr,
        std::span<Target* const>              inputs  = {},
        const std::shared_ptr<const Texture>& texture = {});

    /**
     * @brief Draw one fullscreen triangle and restore color, depth and authored image states.
     * @param target Destination attachment.
     * @param viewport Placement of the complete image.
     * @param clip Visible subsection of the viewport.
     * @param program Cached fullscreen shader program.
     * @param blend Fixed-function blend mode.
     * @param controls Shader numeric parameters.
     * @param inputs Native shader inputs in binding order.
     * @param clear Optional straight-alpha destination initialization.
     * @param sampling Sampler for optional authored inputs, or default clamp-linear.
     */
    void DrawFullscreen(
        Target&                     target,
        const PixelRect&            viewport,
        const PixelRect&            clip,
        Program                     program,
        unsigned                    blend,
        std::span<const float>      controls,
        std::span<const ImageInput> inputs,
        const Color*                clear    = nullptr,
        const TextureSampling&      sampling = {});

    /**
     * @brief Use a shared pipeline and retain each native binding until this slot retires.
     * @param key Fixed-function and shader choices.
     * @param bias Camera polygon offset, or no bias for utility and light-space passes.
     */
    void BindPipeline(const PipelineKey& key, std::optional<RasterDepthBias> bias = std::nullopt);

    /**
     * @brief Switch the input assembler only when the next packet has different connectivity.
     * @param topology Native point list, line list, strip or triangle topology.
     */
    void BindTopology(D3D_PRIMITIVE_TOPOLOGY topology);

    /**
     * @brief Bind a native sampled texture and reuse its table entry within this submission.
     * @param image Sampleable material or View resource.
     * @param root Root descriptor table that samples the image.
     * @param format Typed depth SRV override. UNKNOWN uses the image default.
     * @param mip Optional single mip to expose during backdrop filtering.
     */
    void BindImage(
        ID3D12Resource*     image,
        UINT                root   = 1,
        DXGI_FORMAT         format = DXGI_FORMAT_UNKNOWN,
        std::optional<UINT> mip    = std::nullopt);

    /**
     * @brief Stage one contiguous core image table for materials with matching sources.
     * @param maps Immutable material bindings in descriptor order.
     */
    void BindCoreImages(const LitMaps& maps);

    /**
     * @brief Upload the immutable LTC fit once and lease it through this submission.
     * @param frame Frame plan containing the collected rectangle-light counts.
     */
    void PrepareRectArea(const Frame& frame);

    /**
     * @brief Populate the last core table entry even on hardware that requires every slot.
     * @param descriptor CPU descriptor handle reserved by the core image table.
     */
    void WriteRectAreaDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE descriptor) const;

    /**
     * @brief Upload immutable indexed geometry to GPU-local memory on first use.
     * @param geometry Immutable geometry version owned by the draw packet.
     * @return Native buffer with vertices followed by indices.
     */
    MeshBuffer& UploadGeometry(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Cache the native line list for an immutable triangle mesh.
     * @param geometry Source positions and triangle connectivity shared with the color pass.
     * @param mesh Native mesh cache entry that will own the edge allocation.
     */
    void UploadWireframe(const Geometry& geometry, MeshBuffer& mesh);

    /**
     * @brief Cache an alternate depth index stream on first use by a full opaque batch.
     * @param draw First packet from a position-only shadow instance run.
     * @param mesh Native geometry snapshot that can own the additional index buffer.
     * @return True when the batch can use the cached position-equivalent indices.
     */
    [[nodiscard]] bool PrepareShadowIndices(const Draw& draw, MeshBuffer& mesh);

    /**
     * @brief Copy immutable indices to a device-local input-assembler resource.
     * @param indices Nonempty index list no larger than the native view's byte limit.
     * @param destination Matching allocation in COPY_DEST state.
     * @return Input-assembler view after transitioning the destination to INDEX_BUFFER state.
     */
    [[nodiscard]] D3D12_INDEX_BUFFER_VIEW UploadIndices(
        std::span<const std::uint32_t> indices,
        ID3D12Resource*                destination);

    /**
     * @brief Native object lifetime is bounded by the surrounding stream.
     */
    ID3D12Device* device_;

    /**
     * @brief Active slot and last pipeline bound on its command list.
     */
    FrameSlot*                slot_{};
    std::optional<PipelineId> bound_pipeline_;

    /**
     * @brief Last native image and sampler table addresses in the active root layout.
     */
    std::array<UINT64, kLitHeightSamplerRoot + 1> bound_descriptor_tables_{};

    /**
     * @brief The adapter accepts one programmable MSAA sample grid per pixel.
     */
    bool supports_programmable_samples_{};

#if defined(__ID3D12GraphicsCommandList9_INTERFACE_DEFINED__)
    /**
     * @brief Availability and last value of native dynamic depth bias on this recording.
     */
    bool                               supports_dynamic_depth_bias_{};
    ComPtr<ID3D12GraphicsCommandList9> depth_bias_commands_;
    RasterDepthBias                    bound_depth_bias_;
#endif

    /**
     * @brief Current output-merger constant even when the active PSO does not use it.
     */
    std::optional<std::array<float, 4>> bound_blend_constant_;

    /**
     * @brief Current input-assembler topology and index stream for this recording.
     */
    D3D_PRIMITIVE_TOPOLOGY    bound_topology_{D3D_PRIMITIVE_TOPOLOGY_UNDEFINED};
    D3D12_GPU_VIRTUAL_ADDRESS bound_index_buffer_{};

    UINT next_image_{};
    UINT descriptor_step_{};

    /**
     * @brief Share immutable palettes and influences independently across native passes.
     */
    PoseUploads palette_uploads_;
    PoseUploads morph_uploads_;

    /**
     * @brief Bounded, fence-leased placement uploads reused by repeated scene draws.
     */
    InstanceStream instances_;
    ShadowAtlas    shadow_atlas_;

    /**
     * @brief Current submission's shadow plan, shared by a View's capture and beauty passes.
     */
    const ShadowPlan* resident_shadow_{};

    /**
     * @brief Recent glass pyramids for differently sized Views and the clear-only texture.
     */
    BackdropCache           transmission_backdrops_;
    std::unique_ptr<Target> uniform_backdrop_;

    /**
     * @brief Recent View-sized guides and reduced gather/filter attachments.
     */
    PipelineLru<std::uint64_t, ScreenTargets> screen_guides_;
    PipelineLru<std::uint64_t, ScreenTargets> screen_scratch_;

    /**
     * @brief Select native guide outputs for mesh packets in the opaque prefix only.
     */
    bool ambient_guide_active_{};
    bool diffuse_guide_active_{};

    /**
     * @brief Select the specular response attachment during opaque rendering.
     */
    bool reflection_guide_active_{};

    /**
     * @brief Recent opaque mip pyramids keyed by View extent and scene color format.
     */
    BackdropCache reflection_backdrops_;

    /**
     * @brief Immutable world records shared by diffuse and specular passes and recent Views.
     */
    WorldLightUploads world_light_uploads_;

    /**
     * @brief Device material images and shader descriptors staged once per image per frame.
     */
    Textures textures_;

    /**
     * @brief Own authored PSOs. The admission plan borrows pointers until the next recording ends.
     */
    CustomPipelines                   custom_pipelines_;
    std::vector<ID3D12PipelineState*> custom_passes_;

    /**
     * @brief Share immutable packed extension images while their source maps remain alive.
     */
    MaterialDataCache                         material_data_;
    std::unordered_map<ID3D12Resource*, UINT> image_slots_;

    /**
     * @brief Scratch barrier storage reused by successive runs of composition layers.
     */
    std::vector<D3D12_RESOURCE_BARRIER> composite_barriers_;

    /**
     * @brief Shared core image tables recorded once per source tuple within this frame.
     */
    std::map<CoreImageKey, UINT> core_images_;

    /**
     * @brief Device-local rectangular-light LUT shared by all materials and Views.
     */
    ComPtr<ID3D12Resource> rect_area_texture_;

    /**
     * @brief Raster blocks uploaded once per UV transform and clipping record in this submission.
     */
    std::map<std::array<std::uint32_t, 14>, D3D12_GPU_VIRTUAL_ADDRESS> raster_blocks_;
    D3D12_GPU_VIRTUAL_ADDRESS                                          bound_raster_block_{};

    /**
     * @brief Borrowed target pointers and persistent backing by transient slot or View identity.
     */
    std::vector<Target*>                 active_targets_;
    std::vector<std::unique_ptr<Target>> transient_;
    std::map<std::weak_ptr<const std::byte>, std::unique_ptr<Target>, std::owner_less<>> retained_;

    /**
     * @brief GPU-local vertex, index and wireframe data for each live Geometry snapshot.
     */
    std::map<std::weak_ptr<const Geometry>, MeshBuffer, std::owner_less<>> geometries_;

    /**
     * @brief Store compact endpoint-only allocations independently of full stroke layouts.
     */
    std::map<std::weak_ptr<const Geometry>, ComPtr<ID3D12Resource>, std::owner_less<>>
        wide_line_endpoints_;
};

}  // namespace XOS::Nerion::Detail::D3D
#endif
