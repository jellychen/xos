/**
 * @file scene-pipeline.h
 * @brief Native Vulkan triangle pipeline for basic scene draws with depth and clip rectangles.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SCENE_PIPELINE_H
#define NXR_RENDER_ADAPTER_VULKAN_SCENE_PIPELINE_H

#include "../../frame.h"
#include "../../depth-function-index.h"
#include "../../material-blend-state.h"
#include "../../pipeline-lru.h"
#include "buffer.h"
#include "volume-cache.h"
#include "deformation-frame.h"
#include "lit-frame.h"
#include "scene-target.h"
#include "texture-frame.h"

#include <array>
#include <map>
#include <unordered_map>

namespace XOS::Nerion::Detail {

struct VulkanFrameSlot;

/**
 * @brief Encodes forward mesh shading, material maps and GPU deformation.
 */
class VulkanScenePipeline final {
public:

    /**
     * @brief Draw the whole scene or one side of an opaque transmission capture.
     */
    enum class Phase {
        ALL,
        /**
         * @brief Draw the full scene with single-pixel scissor coverage for timing.
         */
        ALL_SINGLE_PIXEL,
        OPAQUE_DRAW,
        TRANSMISSION,
        /**
         * @brief Keep the resumed pass and draw calls, restricting raster coverage for timing.
         */
        TRANSMISSION_SINGLE_PIXEL
    };

    /**
     * @brief Create layouts shared by depth-tested draws in either color format.
     */
    explicit VulkanScenePipeline(const VulkanContext& context);

    /**
     * @brief Release the graphics pipeline, render pass and geometry cache.
     */
    ~VulkanScenePipeline();

    /**
     * @brief Count successful builds of forward mesh raster pipelines.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept {
        return forward_pipeline_builds_;
    }

    /**
     * @brief Count forward pipeline cache entries available to record new frames.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept {
        return forward_pipelines_.Size();
    }

    /**
     * @brief Transfer surplus forward pipelines out of the cache for fenced retirement.
     * @param limit Maximum number of reusable pipelines to keep.
     * @param retired Destination reserved for at least the number of evictions.
     */
    void TrimForwardPipelines(std::size_t limit, std::vector<VkPipeline>& retired) noexcept;

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanScenePipeline(const VulkanScenePipeline&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanScenePipeline& operator=(const VulkanScenePipeline&) = delete;

    /**
     * @brief Upload before acquisition and retain geometry until the slot can be reused.
     */
    void Prepare(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Record grid and transfer copies before a camera render pass.
     * @param frame Scene packets already prepared for this submission.
     * @param slot Fenced camera resources and recording command buffer.
     */
    void UploadVolumes(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Record one depth-tested scene pass, retaining buffers until its slot is recycled.
     * @param frame Camera transforms and geometry packets compiled by the compositor.
     * @param pass Draw range and target-space scissor.
     * @param slot Attachments, command buffer and fenced per-draw resources.
     * @param phase Section of the pass to encode.
     * @param sceneInputs Depth and opaque color bindings required by the active variants.
     */
    void Draw(
        const Frame&           frame,
        const DrawPass&        pass,
        const VulkanFrameSlot& slot,
        Phase                  phase       = Phase::ALL,
        VkDescriptorSet        sceneInputs = VK_NULL_HANDLE);

    /**
     * @brief Prepare the pipelines for this target format and borrow their render pass.
     * @param frame Submission containing the draws and their render targets.
     * @param drawPass View whose raster extent and sample offset affect pipeline selection.
     * @param split Whether this raster range contains the opaque-to-forward boundary.
     * @param draws Contiguous subrange of the frame's draw list.
     * @param samples Supported raster sample count.
     * @param deformation Prepared batch layout, including any device fallback to individual draws.
     * @param guideMode No guides, ambient-only, or the full screen-space response layout.
     * @param canvasAverage Select the four-sample canvas pass without a hardware resolve.
     * @return Render pass compatible with the prepared pipelines and target.
     */
    [[nodiscard]] VkRenderPass PrepareRaster(
        const Frame&                  frame,
        const DrawPass&               drawPass,
        bool                          split,
        std::span<const Detail::Draw> draws,
        VkSampleCountFlagBits         samples,
        const VulkanDeformationFrame* deformation,
        unsigned                      guideMode     = 0,
        bool                          canvasAverage = false);

    /**
     * @brief Prepare the depth pipelines used by this view's casters and return their pass.
     * @param frame Native frame owning the caster geometry and material snapshots.
     * @param plan Light-space atlas to be rasterized in this View.
     * @param deformation Fenced slot with prepared depth batches, or null for individual draws.
     * @return Render pass compatible with the prepared depth pipelines.
     */
    [[nodiscard]] VkRenderPass PrepareShadowRaster(
        const Frame&                  frame,
        const ShadowPlan&             plan,
        const VulkanDeformationFrame* deformation);

    /**
     * @brief Rasterize all active shadow faces before either scene draw phase samples the atlas.
     */
    void DrawShadows(const Frame& frame, const DrawPass& pass, const VulkanFrameSlot& slot) const;

    /**
     * @brief Borrow the descriptor layout used for a basic material's sampled base color.
     */
    [[nodiscard]] VkDescriptorSetLayout TextureLayout() const noexcept {
        return texture_bindings_;
    }

    /**
     * @brief Borrow the color and depth image layout used by blended planar receivers.
     * @return Native layout valid for the lifetime of this scene pipeline cache.
     */
    [[nodiscard]] VkDescriptorSetLayout DepthMirrorLayout() const noexcept {
        return depth_mirror_bindings_;
    }

    /**
     * @brief Borrow the texture layout for forward lit materials.
     */
    [[nodiscard]] VkDescriptorSetLayout LitTextureLayout() const noexcept {
        return lit_texture_bindings_;
    }

    /**
     * @brief Borrow the dynamic draw and scene uniform layout.
     */
    [[nodiscard]] VkDescriptorSetLayout LitUniformLayout() const noexcept {
        return lit_uniform_bindings_;
    }

    /**
     * @brief Borrow the per-view atlas, backdrop and uniform descriptor layout.
     */
    [[nodiscard]] VkDescriptorSetLayout SceneInputsLayout() const noexcept {
        return scene_inputs_bindings_;
    }

private:

    /**
     * @brief Native forward pipelines created during preparation of queued draws.
     */
    std::uint64_t forward_pipeline_builds_{};

    /**
     * @brief Compile one layout, color format and shader combination on first use.
     * @param renderPass Compatible scene pass for this color format and sample count.
     * @param samples Native raster sample count of the render pass.
     * @param deformed Whether the geometry uses skinning or morph attributes.
     * @param textured Whether the shader samples material textures.
     * @param lit Whether the material uses the lighting shader and descriptor layout.
     * @param blendMode Color attachment operation selected by the material.
     * @param glass Whether the material reads the transmission capture.
     * @param shadowed Whether the shader samples shadow data.
     * @param facing Packed culling and front-face winding state.
     * @param vertexColors Whether the geometry has a linear RGBA stream.
     * @param topology Native vertex connectivity requested by the draw.
     * @param depthTest Whether this draw tests scene depth before shading.
     * @param depthWrite Whether this draw updates depth after passing the test.
     * @param pipeline Destination pipeline cache slot.
     * @param guideMode Guide layout for the selected scene render pass.
     * @param instanced Whether the vertex stage consumes per-placement attributes.
     * @param backFaces Whether only the back faces are rasterized.
     * @param compare Camera-space comparison used while depth testing is enabled.
     * @param colorWrite Whether the draw updates color and screen-space guide attachments.
     * @param biased Whether the draw enables dynamic polygon offset.
     * @param custom Borrowed blend factors and equations for CUSTOM mode.
     * @param alphaCoverage Whether fragment alpha controls multisample coverage.
     * @param normalOutput Whether the shader only evaluates the untextured normal material.
     * @param materialVariant Cache offset identifying the fragment shader's material family.
     * @param mirroredSamples Whether to create the opaque canvas-coverage pipeline.
     */
    void CreateRaster(
        VkRenderPass               renderPass,
        VkSampleCountFlagBits      samples,
        bool                       deformed,
        bool                       textured,
        bool                       lit,
        MaterialBlendMode          blendMode,
        bool                       glass,
        bool                       shadowed,
        unsigned                   facing,
        bool                       vertexColors,
        PrimitiveTopology          topology,
        bool                       depthTest,
        bool                       depthWrite,
        VkPipeline&                pipeline,
        unsigned                   guideMode,
        bool                       instanced       = false,
        bool                       backFaces       = false,
        DepthFunction              compare         = DepthFunction::LESS_EQUAL,
        bool                       colorWrite      = true,
        bool                       biased          = false,
        const MaterialCustomBlend* custom          = nullptr,
        bool                       alphaCoverage   = false,
        bool                       normalOutput    = false,
        unsigned                   materialVariant = 0,
        bool                       mirroredSamples = false);

    /**
     * @brief Select a cache slot for common mesh state or an alternate depth and face policy.
     * @param raster Destination color, sample and guide variant.
     * @param variant Shader and facing variant within that raster format.
     * @param blendMode Fixed-function operation for scene color.
     * @param depthTest Whether to test the camera depth buffer.
     * @param depthWrite Whether a passing fragment updates the camera depth buffer.
     * @param backFaces Whether the pipeline draws only back faces.
     * @return Slot owned by this device and initially empty on first use.
     */
    [[nodiscard]] VkPipeline& MeshColorPipeline(
        unsigned          raster,
        unsigned          variant,
        MaterialBlendMode blendMode,
        bool              depthTest,
        bool              depthWrite,
        bool              backFaces = false);

    /**
     * @brief Reuse a pipeline slot or select its lazily allocated attachment state variant.
     * @param standard Stable cache slot with the usual comparison and enabled color writes.
     * @param draw Packet supplying the camera comparison and the color write policy.
     * @param biased Whether this pipeline enables dynamic polygon offset.
     * @param alphaCoverage Whether fragment alpha controls the multisample mask.
     * @return Slot with the same shaders and requested depth and color state.
     */
    [[nodiscard]] VkPipeline& AttachmentPipeline(
        VkPipeline&        standard,
        const struct Draw& draw,
        bool               biased        = false,
        bool               alphaCoverage = false);

    /**
     * @brief Borrow a cached vertex/index allocation or upload a newly visible geometry.
     * @param geometry Shared source of immutable vertex and index streams.
     * @param endpointsOnly Whether the stroke uses only a compact endpoint stream.
     * @return Cache owner to retain through the submitting frame slot's fence.
     */
    [[nodiscard]] const std::shared_ptr<VulkanBuffer>& GeometryBuffer(
        const std::shared_ptr<const Geometry>& geometry,
        bool                                   endpointsOnly = false);

    /**
     * @brief Borrow a cached element-only wireframe allocation for a triangle geometry.
     * @param geometry Shared geometry owning the cache entry's lifetime.
     * @return Native buffer to retain in each submission that draws its edges.
     */
    [[nodiscard]] const std::shared_ptr<VulkanBuffer>& WireframeBuffer(
        const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Borrow an optional alternate stream for the whole opaque caster geometry.
     * @param geometry Immutable source owning the cache entry.
     * @return Cached buffer to retain through the fence, or an empty owner for the original stream.
     */
    [[nodiscard]] const std::shared_ptr<VulkanBuffer>& ShadowIndexBuffer(
        const std::shared_ptr<const Geometry>& geometry);

    /**
     * @brief Retain the alternate element buffers for prepared shadow instances.
     * @param frame Final scene draws and shadow plans.
     * @param slot Slot with completed deformation preparation, fenced through submission.
     */
    void PrepareShadowIndices(const Frame& frame, VulkanFrameSlot& slot);

    /**
     * @brief Borrow immutable morph and skin attributes from the geometry cache.
     */
    [[nodiscard]] const std::shared_ptr<VulkanBuffer>& DeformationBuffer(
        const std::shared_ptr<const Geometry>& geometry,
        std::size_t                            texels);

    /**
     * @brief Destroy created native handles, including on a partially failed construction.
     */
    void Reset() noexcept;

    /**
     * @brief Device and memory-type provider, retained by the parent Vulkan backend.
     */
    const VulkanContext& context_;

    /**
     * @brief First cache slot for the four-sample mirrored pattern in RGBA8 and RGBA16F.
     */
    static constexpr unsigned mirrored_raster_ = 12;

    /**
     * @brief First slot after the mirrored variants, reserved for shader resolve.
     */
    static constexpr unsigned canvas_raster_ = mirrored_raster_ + 2;

    /**
     * @brief Include a separate PSO cache for the two-attachment canvas pass.
     */
    static constexpr unsigned raster_count_ = canvas_raster_ + 1;

    /**
     * @brief Scene render passes indexed by sample count, format and ambient guide output.
     */
    std::array<VkRenderPass, raster_count_> render_passes_{};

    /**
     * @brief Compatible render passes that store depth for a subsequent sampled pass.
     */
    std::array<VkRenderPass, raster_count_> depth_passes_{};

    /**
     * @brief Load opaque depth after a capture. Indices select format and subsequent depth saving.
     */
    std::array<std::array<VkRenderPass, 2>, raster_count_> resume_passes_{};

    /**
     * @brief Layout of shader push constants used by this pipeline.
     */
    VkPipelineLayout layout_{VK_NULL_HANDLE};

    /**
     * @brief Create resources only for volume scenes. Each mode shares a PSO per raster format.
     */
    std::unique_ptr<VulkanVolumeCache>                   volumes_;
    std::array<std::array<VkPipeline, 4>, raster_count_> volume_pipelines_{};

    /**
     * @brief Bounded lit mesh pipelines indexed by shader, attachments, and fixed raster state.
     */
    PipelineLru<std::uint64_t, VkPipeline> forward_pipelines_;

    /**
     * @brief Cache common unlit mesh pipelines per raster format.
     */
    std::array<std::array<std::array<VkPipeline, 496>, 2>, raster_count_> pipelines_{};

    /**
     * @brief Lazily retain alternate depth and face policies without expanding the dense cache.
     */
    std::unordered_map<unsigned, VkPipeline> alternate_raster_pipelines_;

    /**
     * @brief Lazily store compare, mask and offset variants beside their stable standard slots.
     */
    std::unordered_map<const VkPipeline*, std::array<VkPipeline, 8 * kDepthFunctions>>
        attachment_pipelines_;

    /**
     * @brief Lazily store fixed blend variants for each shader, attachment and depth state.
     */
    std::unordered_map<const VkPipeline*, std::unordered_map<std::uint32_t, VkPipeline>>
        custom_blend_pipelines_;

    /**
     * @brief Unlit line pipelines by topology, material and depth policy.
     */
    std::array<std::array<VkPipeline, 64 * kMaterialBlendModes>, raster_count_> line_pipelines_{};

    /**
     * @brief Depth-fading mirror pipelines by framebuffer and front-face orientation.
     */
    std::array<std::array<VkPipeline, 24 * kMaterialBlendModes>, raster_count_>
        depth_mirror_pipelines_{};

    /**
     * @brief Instanced wide-line pipelines by target format, blending and depth policy.
     */
    std::array<std::array<VkPipeline, 8 * kMaterialBlendModes>, raster_count_>
        wide_line_pipelines_{};

    /**
     * @brief Gaussian quad pipelines keyed by target, depth-test use and blend mode.
     */
    std::array<std::array<VkPipeline, 2 * kMaterialBlendModes>, raster_count_>
        gaussian_pipelines_{};

    /**
     * @brief Point pipelines indexed by color format, topology, maps, blend and depth policy.
     */
    std::array<std::array<VkPipeline, 64 * kMaterialBlendModes>, raster_count_> point_pipelines_{};

    /**
     * @brief Depth-only variants selected by topology, material, deformation and culling.
     */
    VkRenderPass                shadow_pass_{VK_NULL_HANDLE};
    std::array<VkPipeline, 600> shadow_pipelines_{};

    /**
     * @brief Depth-only instance variants for each side and winding policy.
     */
    std::array<VkPipeline, 6> shadow_instance_pipelines_{};

    /**
     * @brief Descriptor layout for immutable geometry and mapped frame pose storage.
     */
    VkDescriptorSetLayout deformation_bindings_{VK_NULL_HANDLE};

    /**
     * @brief Draw constants and descriptor layout used by the deformed pipeline.
     */
    VkPipelineLayout deformed_layout_{VK_NULL_HANDLE};

    /**
     * @brief Descriptor layout for the sampled base-color resource.
     */
    VkDescriptorSetLayout texture_bindings_{VK_NULL_HANDLE};

    /**
     * @brief Deformation and material sets in a layout shared by all textured variants.
     */
    VkPipelineLayout textured_layout_{VK_NULL_HANDLE};

    /**
     * @brief Projective receiver layout with a pair of color and depth sampler bindings.
     */
    VkDescriptorSetLayout depth_mirror_bindings_{VK_NULL_HANDLE};
    VkPipelineLayout      depth_mirror_layout_{VK_NULL_HANDLE};

    /**
     * @brief Two single-texture sets for mapped sprites, reusing the material descriptors.
     */
    VkPipelineLayout point_layout_{VK_NULL_HANDLE};

    /**
     * @brief Point maps at sets 0 and 1, plus immutable deltas and active influences at set 2.
     */
    VkPipelineLayout deformed_point_layout_{VK_NULL_HANDLE};

    /**
     * @brief Forward-shading texture descriptors and dynamic uniform descriptors.
     */
    VkDescriptorSetLayout lit_texture_bindings_{VK_NULL_HANDLE};
    VkDescriptorSetLayout lit_uniform_bindings_{VK_NULL_HANDLE};

    /**
     * @brief Immutable samplers and view descriptors used by shadowed and transmissive PSOs.
     */
    VkSampler             backdrop_sampler_{VK_NULL_HANDLE};
    VkSampler             shadow_sampler_{VK_NULL_HANDLE};
    VkDescriptorSetLayout scene_inputs_bindings_{VK_NULL_HANDLE};

    /**
     * @brief Layout shared by rigid and deforming Phong and metallic-roughness variants.
     */
    VkPipelineLayout lit_layout_{VK_NULL_HANDLE};

    /**
     * @brief Keep immutable GPU geometry until the source geometry is no longer referenced.
     */
    std::map<std::weak_ptr<const Geometry>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        geometry_;

    /**
     * @brief Reusable position pairs for the analytic quad input layout.
     */
    std::map<std::weak_ptr<const Geometry>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        line_endpoints_;

    /**
     * @brief Keep wireframe indices independent of vertex streams and triangle connectivity.
     */
    std::map<std::weak_ptr<const Geometry>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        wireframes_;

    /**
     * @brief Keep optimized shadow elements separate from both surface and wireframe indices.
     */
    std::map<std::weak_ptr<const Geometry>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        shadow_indices_;

    /**
     * @brief Keep shared GPU deltas and skin attributes independent of animated weight updates.
     */
    std::map<std::weak_ptr<const Geometry>, std::shared_ptr<VulkanBuffer>, std::owner_less<void>>
        deformation_;
};

}  // namespace XOS::Nerion::Detail
#endif
