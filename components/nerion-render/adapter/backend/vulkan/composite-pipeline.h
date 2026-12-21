/**
 * @file composite-pipeline.h
 * @brief Premultiplied image composition on the native Vulkan queue.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_COMPOSITE_PIPELINE_H
#define NXR_RENDER_ADAPTER_VULKAN_COMPOSITE_PIPELINE_H

#include "../../frame.h"
#include "../../pass/canvas-pass.h"
#include "../../pass/composite-pass.h"
#include "../../pass/depth-preview-pass.h"
#include "../../pass/output-pass.h"
#include "scene-target.h"
#include "../../../postprocess/pass/bokeh.h"
#include "../../../postprocess/pass/halftone.h"
#include "../../../postprocess/pass/image-pass.h"
#include "../../../postprocess/pass/lut.h"
#include "../../../postprocess/pass/unreal-bloom-composite.h"

#include <array>
#include <span>

namespace XOS::Nerion::Detail {

/**
 * @brief Cache color-only composition and post-processing pipelines in both target formats.
 */
class VulkanCompositePipeline final {
public:

    /**
     * @brief Shader and blend state used for a color pass.
     */
    enum class Mode {
        /**
         * @brief Sample a child image and blend it into its parent.
         */
        COMPOSITE,

        /**
         * @brief Average four mirrored color samples before storing display bytes.
         */
        CANVAS_RESOLVE,

        /**
         * @brief Add a weighted sample, including its alpha, to the current View.
         */
        ACCUMULATE,

        /**
         * @brief Apply fast approximate antialiasing.
         */
        FXAA,

        /**
         * @brief Evaluate a general image-space color effect.
         */
        COLOR_EFFECT,

        /**
         * @brief Convert the composited image to its output color encoding.
         */
        OUTPUT,

        /**
         * @brief Preview a scene depth attachment.
         */
        DEPTH,

        /**
         * @brief Blur color using a separate nearest-sampled native depth image.
         */
        BOKEH,

        /**
         * @brief Gather mesh-based occlusion or display the guide's linear depth.
         */
        OCCLUSION,

        /**
         * @brief Resolve nearest-sampled beauty, native depth, and view-space normals.
         */
        PIXELATED,

        /**
         * @brief Compare the centered native depths without requiring their linear filtering.
         */
        OUTLINE_MASK,

        /**
         * @brief Filter and blend the OutlinePass mask using linear color samplers.
         */
        OUTLINE,

        /**
         * @brief Blend a Sobel contour over an existing color attachment.
         */
        OUTLINE_SOBEL,

        /**
         * @brief Blend two View images using a progress value or sampled wipe mask.
         */
        TRANSITION,

        /**
         * @brief Combine the five already blurred Unreal Bloom levels.
         */
        UNREAL_BLOOM,

        /**
         * @brief Resolve SMAA edge runs using a sampled area/search atlas.
         */
        SMAA_WEIGHTS,

        /**
         * @brief Apply a native 3D texture to grade the source color.
         */
        LUT,

        /**
         * @brief Screen the sampled image into rotated halftone plates.
         */
        HALFTONE_PASS,

        /**
         * @brief Measure color at the regular points of a set of rotated grids.
         */
        HALFTONE_ATLAS,

        /**
         * @brief Blend an ordered batch of Canvas2D rectangle instances.
         */
        CANVAS,

        /**
         * @brief Gather ambient contact obscurance at reduced resolution.
         */
        AMBIENT_GATHER,
        /**
         * @brief Remove interleaved sampling noise while preserving silhouettes.
         */
        AMBIENT_FILTER,
        /**
         * @brief Subtract the filtered ambient contribution from opaque color.
         */
        AMBIENT_RESOLVE,

        /**
         * @brief Trace opaque radiance and integrate world-space emissive triangles.
         */
        INDIRECT_GATHER,

        /**
         * @brief Filter diffuse irradiance along the selected low-resolution axis.
         */
        INDIRECT_FILTER,

        /**
         * @brief Add guided full-resolution diffuse radiance while retaining coverage.
         */
        INDIRECT_RESOLVE,

        /**
         * @brief Reproject the previous diffuse atlas and store new receiver guides.
         */
        INDIRECT_TEMPORAL,

        /**
         * @brief Replace the opaque specular contribution only where the depth trace hits.
         */
        SCREEN_REFLECTION,

        /**
         * @brief Reconstruct an opaque reflection atlas using the full-resolution guides.
         */
        SCREEN_REFLECTION_RESOLVE,

        /**
         * @brief Run an authored fullscreen program with the standard shader-pass inputs.
         */
        CUSTOM_SHADER
    };

    /**
     * @brief Create the bindings shared by this pass's format variants.
     * @param device Logical device that owns the graphics pipeline.
     * @param mode Shader family and blend behavior to prepare.
     */
    VulkanCompositePipeline(VkDevice device, Mode mode);

    /**
     * @brief Cache a pipeline and compatible render pass for a destination color format.
     * @param hdr Whether the view stores linear color as RGBA16F.
     * @param fragment Optional custom fragment bytecode, required in CUSTOM_SHADER mode.
     * @param vertex Optional custom vertex bytecode for CUSTOM_SHADER mode.
     * @return Render pass compatible with the target's single color attachment.
     */
    [[nodiscard]] VkRenderPass PrepareRaster(
        bool                           hdr,
        std::span<const std::uint32_t> fragment = {},
        std::span<const std::uint32_t> vertex   = {});

    /**
     * @brief Prepare the compatible load-clear pass used by an initial composition.
     * @param hdr Whether the destination stores linear color as RGBA16F.
     */
    void PrepareClear(bool hdr);

    /**
     * @brief Destroy the pipeline and bindings after submitted frames have completed.
     */
    ~VulkanCompositePipeline();

    /**
     * @brief Disallows duplicating ownership of the owned Vulkan resources.
     */
    VulkanCompositePipeline(const VulkanCompositePipeline&) = delete;

    /**
     * @brief Disallows replacing the owned Vulkan resources by copy.
     */
    VulkanCompositePipeline& operator=(const VulkanCompositePipeline&) = delete;

    /**
     * @brief Reuse a completed frame's descriptors, growing its pool only when needed.
     */
    void Prepare(VkDescriptorPool& pool, unsigned& capacity, std::span<VkDescriptorSet> sets) const;

    /**
     * @brief Reduce a sampled four-sample attachment to the target's single-sample color.
     * @param commands Recording command buffer after the raster-to-sampling barrier.
     * @param target Canvas with a prepared color framebuffer.
     * @param set Persistent descriptor for this target's multisample color.
     */
    void DrawCanvasResolve(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        VkDescriptorSet          set) const;

    /**
     * @brief Bind a view's sampleable texture to its compositor descriptor.
     */
    void Bind(
        VkDescriptorSet set,
        VkImageView     source,
        VkImageLayout   layout         = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VkImageView     overlay        = VK_NULL_HANDLE,
        VkImageLayout   overlayLayout  = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VkSampler       overlaySampler = VK_NULL_HANDLE,
        VkImageView     mask           = VK_NULL_HANDLE,
        VkSampler       maskSampler    = VK_NULL_HANDLE,
        VkImageView     selection      = VK_NULL_HANDLE) const;

    /**
     * @brief Draw the prepared source into its clipped destination.
     */
    void DrawLayers(
        VkCommandBuffer                  commands,
        const Frame&                     frame,
        std::size_t                      first,
        const VulkanSceneTarget&         target,
        std::span<const VkDescriptorSet> sets) const;

    /**
     * @brief Blend one clipped batch of Canvas2D rectangles in painting order.
     * @param commands Command buffer currently recording outside a render pass.
     * @param pass Destination scissor and range in the instance buffer.
     * @param target Prepared view color attachment.
     * @param instances Native vertex buffer holding the frame's packed rectangle instances.
     */
    void DrawCanvas(
        VkCommandBuffer          commands,
        const CanvasPass&        pass,
        const VulkanSceneTarget& target,
        VkBuffer                 instances) const;

    /**
     * @brief Apply FXAA with linearly sampled input texels.
     */
    void DrawFxaa(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        PixelSize                inputSize,
        VkDescriptorSet          set) const;

    /**
     * @brief Evaluates one configured color effect into a compatible target.
     */
    void DrawColorEffect(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        const PostProcessPass&   pass,
        PixelSize                inputSize,
        VkDescriptorSet          set) const;

    /**
     * @brief Screen the bound source image directly into the destination.
     * @param commands Recording command buffer.
     * @param target Prepared color attachment.
     * @param controls Halftone geometry and blend uniforms.
     * @param set Source and optional atlas sampling descriptors.
     */
    void DrawWithControls(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        std::span<const float>   controls,
        VkDescriptorSet          set) const;

    /**
     * @brief Apply tone mapping and display encoding after linear-alpha composition.
     */
    void DrawOutput(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        const OutputPass&        pass,
        VkDescriptorSet          set) const;

    /**
     * @brief Display linear near-to-far depth in the View's color image.
     */
    void DrawDepth(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        const DepthPreviewPass&  pass,
        VkDescriptorSet          set) const;

    /**
     * @brief Filter a SceneView using its retained depth in camera space.
     * @param commands Recording command buffer that receives the GPU work.
     * @param target Prepared intermediate color attachment.
     * @param pass Lens controls and camera metadata.
     * @param set Sampled color and depth descriptors.
     */
    void DrawBokeh(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        const BokehPass&         pass,
        VkDescriptorSet          set) const;

    /**
     * @brief Populate the sampled pyramid binding using one descriptor array update.
     * @param set Descriptor set for this particular resolve.
     * @param levels Color views in increasing blur scale.
     */
    void BindUnrealBloom(
        VkDescriptorSet                                                set,
        std::span<const VkImageView, UnrealBloomOptions::level_count_> levels) const;

    /**
     * @brief Resolve the five weighted levels into the half-resolution halo.
     * @param commands Recording command buffer.
     * @param target Prepared half-resolution target.
     * @param pass Per-level RGB gains.
     * @param set Bound sampled pyramid.
     */
    void DrawUnrealBloom(
        VkCommandBuffer                 commands,
        const VulkanSceneTarget&        target,
        const UnrealBloomCompositePass& pass,
        VkDescriptorSet                 set) const;

    /**
     * @brief Resolve the two-channel SMAA edge mask to four blend weights.
     * @param commands Active Vulkan command buffer.
     * @param target Output with floating-point color storage.
     * @param set Bound edge mask and lookup atlas.
     */
    void DrawSmaaWeights(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        VkDescriptorSet          set) const;

    /**
     * @brief Bind obscurance, depth, normal and radiance using the AO shader layout.
     */
    void BindAmbient(VkDescriptorSet set, const std::array<VkImageView, 4>& views) const;

    /**
     * @brief Bind diffuse images and the scene's trace and emitter records.
     * @param set Descriptor set allocated for this indirect-light stage.
     * @param views Input radiance, depth, normal and diffuse response in shader order.
     * @param data Fenced storage range for the two matrices, settings and emitter records.
     */
    void BindIndirect(
        VkDescriptorSet                   set,
        const std::array<VkImageView, 4>& views,
        const VkDescriptorBufferInfo&     data) const;

    /**
     * @brief Bind the pre-reflection snapshot, guides and IBL without changing their lifetimes.
     * @param set Fenced descriptor set for this reflection draw.
     * @param views Snapshot, depth, normal/roughness, packed response and environment.
     * @param environmentSampler Authored IBL atlas sampler, or null for the default.
     * @param data Camera, environment and trace data for this View.
     */
    void BindReflection(
        VkDescriptorSet                   set,
        const std::array<VkImageView, 6>& views,
        VkSampler                         environmentSampler,
        const VkDescriptorBufferInfo&     data) const;

    /**
     * @brief Bind outline stage images and optionally override its pattern sampler.
     * @param set Descriptor set prepared for the outline raster pipeline.
     * @param images Image views, their sampled layouts, and any authored pattern sampler.
     */
    void BindOutline(VkDescriptorSet set, const std::array<VkDescriptorImageInfo, 5>& images) const;

    /**
     * @brief Bind stack input followed by the three auxiliary image slots.
     * @param set Fenced descriptor set for an authored fullscreen shader.
     * @param images Image views and optional samplers, in binding order.
     */
    void BindShader(VkDescriptorSet set, const std::array<VkDescriptorImageInfo, 4>& images) const;

    /**
     * @brief Record a fullscreen AO stage with screen reconstruction constants.
     */
    void DrawAmbient(
        VkCommandBuffer              commands,
        const VulkanSceneTarget&     target,
        VkDescriptorSet              set,
        const std::array<float, 24>& controls) const;

    /**
     * @brief Grade the full destination with the calibrated volume.
     * @param commands Active Vulkan command buffer.
     * @param target Complete output attachment.
     * @param pass Volume domain and intensity used by this grade.
     * @param set Descriptors for the source image and upload-ready 3D volume.
     */
    void DrawLut(
        VkCommandBuffer          commands,
        const VulkanSceneTarget& target,
        const LutPass&           pass,
        VkDescriptorSet          set) const;

private:

    /**
     * @brief Number of sampled images in one descriptor set for this mode.
     */
    [[nodiscard]] unsigned SampledImageCount() const noexcept;

    /**
     * @brief Return whether a fullscreen pass consumes scene lighting data in a storage buffer.
     */
    [[nodiscard]] bool UsesLightingData() const noexcept {
        return mode_ >= Mode::INDIRECT_GATHER && mode_ <= Mode::SCREEN_REFLECTION_RESOLVE;
    }

    /**
     * @brief Record the fullscreen draw with the parameters for this pipeline variant.
     * @param commands Recording command buffer receiving the draw.
     * @param destination Destination rectangle before clipping.
     * @param clip Scissor for the draw, which may be smaller than the attachment.
     * @param target Prepared color attachment for the draw.
     * @param set Descriptor set for the textures and buffers consumed by the draw.
     * @param parameters Per-draw shader values.
     * @param clearColor Optional straight-alpha color for an attachment-wide clear.
     */
    void DrawQuad(
        VkCommandBuffer          commands,
        PixelRect                destination,
        PixelRect                clip,
        const VulkanSceneTarget& target,
        VkDescriptorSet          set,
        std::span<const float>   parameters,
        const Color*             clearColor = nullptr) const;

    /**
     * @brief Destroy whatever objects were created before a failure or shutdown.
     */
    void Reset() noexcept;

    /**
     * @brief Parent device outliving the pipeline.
     */
    VkDevice device_;

    /**
     * @brief Blend and shader selection for this pass.
     */
    Mode mode_;

    /**
     * @brief Color-only render passes compatible with the corresponding framebuffers.
     */
    std::array<VkRenderPass, 2> render_passes_{};

    /**
     * @brief Load-clear variants that reuse the ordinary draw pipeline and framebuffer.
     */
    std::array<VkRenderPass, 2> clear_passes_{};

    /**
     * @brief Binding layout for the sampled view image.
     */
    VkDescriptorSetLayout bindings_{};

    /**
     * @brief Resource binding and filter push constants.
     */
    VkPipelineLayout layout_{};

    /**
     * @brief Cached pipelines for linear byte and float destinations.
     */
    std::array<VkPipeline, 2> pipelines_{};

    /**
     * @brief Clamped source sampler, with linear filtering for FXAA's fractional lookups.
     */
    VkSampler sampler_{};

    /**
     * @brief Dedicated nearest sampler for Bokeh's secondary depth binding.
     */
    VkSampler depth_sampler_{};

    /**
     * @brief Mip-filtered sampler for rough specular hits in the opaque snapshot.
     */
    VkSampler reflection_sampler_{};
};

}  // namespace XOS::Nerion::Detail
#endif
