/**
 * @file encoder.h
 * @brief Encode shared frame plans and own device-local color targets and geometry uploads.
 */

#ifndef NXR_ADAPTER_D3D12_ENCODER_H
#define NXR_ADAPTER_D3D12_ENCODER_H

#include "../../frame.h"
#include "../../material-data-cache.h"
#include "../../texture-uv.h"
#include "custom-pipelines.h"
#include "frame-slot.h"
#include "image-input.h"
#include "lit-material.h"
#include "mesh-buffer.h"
#include "pipelines.h"
#include "target.h"
#include "shadow-atlas.h"
#include "textures.h"

#include <array>
#include <cstdint>
#include <map>
#include <unordered_map>

namespace XOS::Nerion::Detail::D3D {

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
     * @return Upper bound on the number of sampled image descriptors.
     */
    UINT CheckPlan(const Frame& frame);

    /**
     * @brief Encode the frame graph and expose its resolved output for copies or presentation.
     * @param frame Shared frame plan and resource descriptors.
     * @param slot Active command list, leased until its fence completes.
     * @param images Descriptor count returned by CheckPlan.
     * @param resolve Whether the caller uses the composed output.
     * @return Resolved frame color or null for updates that produce retained views only.
     */
    Target* Record(const Frame& frame, FrameSlot& slot, UINT images, bool resolve);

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
     * @brief Freeze the clipped opaque color and prepare all levels the glass shader may sample.
     * @param source Resolved opaque scene used as a source or owned auxiliary image.
     * @param clip Captured rectangle in the source image.
     * @param reuseSource True if the auxiliary source already owns its complete mip chain.
     * @param resolveMsaa True to resolve the full source directly from its active MSAA attachment.
     * @return GPU texture in COMMON state, valid through the frame fence.
     */
    Target& CaptureBackdrop(
        Target&          source,
        const PixelRect& clip,
        bool             reuseSource,
        bool             resolveMsaa = false);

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
    const MeshBuffer& BindGeometry(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Issue the selected triangle or line interval, closing a sliced loop if needed.
     * @param draw Immutable geometry and source draw interval.
     * @param mesh Bound allocation owning the original element stream.
     * @param range Effective draw interval, including any prepacked full-loop closure.
     */
    void DrawGeometryRange(const Draw& draw, const MeshBuffer& mesh, DrawRange range);

    /**
     * @brief Draw the visible runs of one immutable point cloud.
     * @param frame Shared camera and clipping plane storage.
     * @param pass Receiving scene raster and pixel ratio.
     * @param draw Point geometry, style and active Morph.
     * @param target Physical destination for the point raster.
     */
    void
    DrawPoints(const Frame& frame, const DrawPass& pass, const Draw& draw, const Target& target);

    /**
     * @brief Draw an immutable projected Gaussian stream in its stable depth order.
     * @param pass Scene pass carrying the active camera sample shift.
     * @param draw Sorted projected ellipses and node opacity.
     * @param target Destination controlling physical blend and sample count.
     */
    void DrawGaussians(const DrawPass& pass, const Draw& draw, const Target& target);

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
     * @brief Bind the UV transform and projected local planes used by a raster draw.
     * @param frame Submission containing the projected local clipping records.
     * @param coordinates Packed map transform and camera fog opt-out.
     * @param raster Index of the local planes. Zero selects an unclipped material.
     */
    void BindRasterMaterial(const Frame& frame, const TextureUv& coordinates, unsigned raster = 0);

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
     */
    void BindPipeline(const PipelineKey& key);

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
     * @param maps Immutable material bindings in fragment order.
     * @param fallback Resident image for every inactive descriptor slot.
     */
    void BindCoreImages(const LitMaps& maps, ID3D12Resource* fallback);

    /**
     * @brief Upload immutable indexed geometry to GPU-local memory on first use.
     * @param geometry Immutable geometry version owned by the draw packet.
     * @return Native buffer with vertices followed by indices.
     */
    const MeshBuffer& UploadGeometry(const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Native object lifetime is bounded by the surrounding stream.
     */
    ID3D12Device* device_;

    /**
     * @brief Active slot and last pipeline bound on its command list.
     */
    FrameSlot*             slot_{};
    std::optional<UINT64>  bound_pipeline_;
    D3D_PRIMITIVE_TOPOLOGY bound_topology_{D3D_PRIMITIVE_TOPOLOGY_UNDEFINED};
    UINT                   next_image_{};
    UINT                   descriptor_step_{};

    /**
     * @brief Last pose uploaded to this frame. Adjacent color and depth packets reuse it.
     */
    const Matrix*             palette_source_{};
    const glm::uvec4*         morph_source_{};
    D3D12_GPU_VIRTUAL_ADDRESS palette_address_{};
    D3D12_GPU_VIRTUAL_ADDRESS morph_address_{};
    ShadowAtlas               shadow_atlas_;

    /**
     * @brief Current submission's shadow plan, shared by a View's capture and beauty passes.
     */
    const ShadowPlan* resident_shadow_{};

    /**
     * @brief One bounded image for clipped copies and one for clear-only optical views.
     */
    std::unique_ptr<Target> backdrop_, uniform_backdrop_;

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
     * @brief Shared core image tables recorded once per source tuple within this frame.
     */
    std::map<CoreImageKey, UINT> core_images_;

    /**
     * @brief Raster blocks uploaded once per UV transform and clipping record in this submission.
     */
    std::map<std::array<std::uint32_t, 9>, D3D12_GPU_VIRTUAL_ADDRESS> raster_blocks_;
    D3D12_GPU_VIRTUAL_ADDRESS                                         bound_raster_block_{};

    /**
     * @brief Borrowed target pointers and persistent backing by transient slot or View identity.
     */
    std::vector<Target*>                 active_targets_;
    std::vector<std::unique_ptr<Target>> transient_;
    std::map<std::weak_ptr<const std::byte>, std::unique_ptr<Target>, std::owner_less<>> retained_;

    /**
     * @brief GPU-local vertex/index data kept for each live, immutable Geometry snapshot.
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
