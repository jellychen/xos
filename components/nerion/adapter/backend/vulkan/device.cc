/**
 * @file device.cc
 * @brief Vulkan adapter lifecycle, command submission, presentation, and coherent readback.
 */

#include "../../device.h"
#include "ambient-occlusion.h"
#include "indirect-light.h"
#include "screen-reflections.h"
#include "buffer.h"
#include "composite-pipeline.h"
#include "context.h"
#if defined(_WIN32)
#include "../../../platform/windows/vulkan-composition.h"
#endif
#include "frame-slot.h"
#include "image.h"
#include "scene-pipeline.h"
#include "texture-cache.h"
#include "../../gpu-frame-times.h"
#include "../../../postprocess/pass/smaa-lookup.h"
#include "../../../postprocess/fullscreen-shader.h"
#if defined(NXR_HAS_SKIA)
#include "skia-context.h"
#endif

#include <algorithm>
#include <new>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <type_traits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Color pixel layout used by the headless Vulkan target.
 */
constexpr auto rgbaFormat = VK_FORMAT_R8G8B8A8_UNORM;

/**
 * @brief Separate the retained mask, replacement color and directly blended Sobel pipelines.
 */
constexpr std::array kOutlineModes{
    VulkanCompositePipeline::Mode::OUTLINE,
    VulkanCompositePipeline::Mode::OUTLINE_MASK,
    VulkanCompositePipeline::Mode::OUTLINE_SOBEL};

/**
 * @brief Select the descriptor pool and raster pipeline for the current outline stage.
 * @param stage Workload requested by the outline pass.
 * @return Index into kOutlineModes and the corresponding fenced storage.
 */
[[nodiscard]] constexpr unsigned OutlinePipelineIndex(OutlinePass::Stage stage) noexcept {
    if (stage == OutlinePass::Stage::MASK) {
        return 1;
    }
    return stage == OutlinePass::Stage::SOBEL ? 2u : 0u;
}

/**
 * @brief Subresource range for transfer operations on a single color image.
 */
constexpr VkImageSubresourceRange colorRange{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

/** @brief Stage shared by the swapchain acquire wait and the first image transition. */
constexpr VkPipelineStageFlags swapImageStage = VK_PIPELINE_STAGE_TRANSFER_BIT;

/**
 * @brief Vulkan uses premultiplied clear color consistently with the frame compositor.
 * @param color Color value or attachment used by the operation.
 * @return Vulkan clear color with RGB premultiplied by alpha.
 */
VkClearColorValue Premultiply(Color color) {
    return {
        {color.r_ * color.a_, color.g_ * color.a_, color.b_ * color.a_, color.a_}
    };
}

/**
 * @brief Check whether a transmission backdrop is available before drawing the View.
 * @param pass Scene draw whose glass can sample a clear color or a separate attachment.
 * @return True when the View can clear, draw opaque surfaces and draw glass in one raster pass.
 */
[[nodiscard]] bool CanPrepareTransmissionBeforeRaster(const DrawPass& pass) noexcept {
    return pass.transmission_start_ && !pass.screen_lighting_ &&
           (pass.HasUniformTransmissionBackdrop() ||
            (pass.transmission_source_ && *pass.transmission_source_ != pass.target_));
}

/**
 * @brief Validate the currently executable Vulkan frame before acquiring a presentation image.
 * @param frame Planned attachments and operations for the next submission.
 * @throws std::length_error If a Canvas2D batch exceeds Vulkan's instance count limit.
 * @throws std::logic_error If the plan requires a feature unavailable on this build.
 */
void ValidateFrame(const Frame& frame) {
#if !defined(NXR_HAS_SKIA)
    if (!frame.skia_.empty()) {
        throw std::logic_error("SkiaView requires a Skia-enabled renderer build");
    }
#endif
    for (const auto& operation : frame.passes_) {
        if (const auto* canvas = std::get_if<CanvasPass>(&operation);
            canvas && canvas->count_ > std::numeric_limits<uint32_t>::max()) {
            throw std::length_error("Vulkan Canvas2D batch exceeds the native instance range");
        }
    }
}

/**
 * @brief Verify operations performed on a tiled render attachment before allocating it.
 * @param device Backend device that owns the affected resources.
 * @param format Native format of the target resource.
 * @param required State that must be available before the operation can proceed.
 * @param message Diagnostic text or message delivered by the underlying subsystem.
 */
void ValidateFormat(
    VkPhysicalDevice     device,
    VkFormat             format,
    VkFormatFeatureFlags required,
    const char*          message) {
    VkFormatProperties formats{};
    vkGetPhysicalDeviceFormatProperties(device, format, &formats);
    if ((formats.optimalTilingFeatures & required) != required) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Move scene depth between the retained attachment layout and fragment shader reads.
 * @param commands Native command recording context for the current frame.
 * @param image Image resource accessed by the operation.
 * @param sample True before sampling, false to restore the retained attachment layout.
 */
void TransitionDepth(VkCommandBuffer commands, VkImage image, bool sample) {
    constexpr auto tests =
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    constexpr auto attachment = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    constexpr auto readOnly   = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    const VkImageMemoryBarrier barrier{
        .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask       = sample ? VkAccessFlags{VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT}
                                      : VkAccessFlags{VK_ACCESS_SHADER_READ_BIT},
        .dstAccessMask       = sample ? VkAccessFlags{VK_ACCESS_SHADER_READ_BIT}
                                      : VkAccessFlags{VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                                                      VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT},
        .oldLayout           = sample ? attachment : readOnly,
        .newLayout           = sample ? readOnly : attachment,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = image,
        .subresourceRange    = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1},
    };
    vkCmdPipelineBarrier(
        commands,
        sample ? tests : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        sample ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : tests,
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &barrier);
}

/**
 * @brief Recognize frames that can be submitted using only a native clear.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return Clear operation for a clear-only frame, or null when the plan must be encoded.
 */
const ClearPass* ClearOnly(const Frame& frame) {
    ValidateFrame(frame);
    if (frame.HasRetainedOutput()) {
        if (frame.passes_.empty() && !frame.targets_[frame.output_target_].initialized_) {
            throw std::logic_error("Vulkan retained output has no completed paint");
        }
        // A retained clear must still update the View's attachment. Compose-only may
        // instead contain no passes because the attachment already holds the output.
        return nullptr;
    }
    if (frame.passes_.empty()) {
        throw std::logic_error("Vulkan output requires a nonempty frame plan");
    }
    const auto* clear =
        frame.passes_.size() == 1 ? std::get_if<ClearPass>(&frame.passes_.front()) : nullptr;
    if (clear && clear->target_ != frame.output_target_) {
        throw std::logic_error("Invalid Vulkan clear frame");
    }
    return clear;
}

/**
 * @brief Transition a color image and order writes across transfer, raster and presentation work.
 * @param commands Native command recording context for the current frame.
 * @param image Image resource accessed by the operation.
 * @param previous Previous value used as an input for comparison or reuse.
 * @param next Next value or state after the transition.
 * @param externalStage Additional source stage for an acquired image's semaphore wait.
 * @param externalAccess Earlier host accesses ordered before overwriting a shared image.
 */
void ColorLayout(
    VkCommandBuffer      commands,
    VkImage              image,
    VkImageLayout        previous,
    VkImageLayout        next,
    VkPipelineStageFlags externalStage  = 0,
    VkAccessFlags        externalAccess = 0) {
    const bool           drawn      = previous == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    const bool           copied     = previous == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    const bool           copiedFrom = previous == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    const bool           sampled    = previous == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const auto           start      = drawn ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                                      : (copied || copiedFrom) ? VK_PIPELINE_STAGE_TRANSFER_BIT
                                      : sampled ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                                                : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags finish     = VK_PIPELINE_STAGE_TRANSFER_BIT;
    VkAccessFlags        access     = 0;
    switch (next) {
    case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
        finish = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        access = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        break;
    case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:      finish = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT; break;
    case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL: access = VK_ACCESS_TRANSFER_WRITE_BIT; break;
    case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL: access = VK_ACCESS_TRANSFER_READ_BIT; break;
    case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
        finish = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        access = VK_ACCESS_SHADER_READ_BIT;
        break;
    default: break;
    }
    const VkImageMemoryBarrier barrier{
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
        .srcAccessMask =
            externalAccess | (drawn        ? VkAccessFlags{VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT}
                              : copied     ? VkAccessFlags{VK_ACCESS_TRANSFER_WRITE_BIT}
                              : copiedFrom ? VkAccessFlags{VK_ACCESS_TRANSFER_READ_BIT}
                              : sampled    ? VkAccessFlags{VK_ACCESS_SHADER_READ_BIT}
                                           : VkAccessFlags{}),
        .dstAccessMask       = access,
        .oldLayout           = previous,
        .newLayout           = next,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = image,
        .subresourceRange    = colorRange,
    };
    vkCmdPipelineBarrier(
        commands, start | externalStage, finish, 0, 0, nullptr, 0, nullptr, 1, &barrier);
}

/**
 * @brief Return the output to its persistent sampling layout after a host transfer.
 * @param commands Recording command buffer that copied the image.
 * @param frame Submission that owns the selected output attachment.
 * @param image Output image, currently in transfer-source layout.
 */
void FinishOutputTransfer(VkCommandBuffer commands, const Frame& frame, VkImage image) {
    if (frame.HasRetainedOutput()) {
        ColorLayout(
            commands,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

/**
 * @brief Clear a transfer destination with the View's premultiplied color.
 * @param commands Native command recording context for the current frame.
 * @param image Color image in transfer-destination layout.
 * @param color Premultiplication input in the target's color space.
 */
void ClearTarget(VkCommandBuffer commands, VkImage image, Color color) {
    const auto value = Premultiply(color);
    vkCmdClearColorImage(
        commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &value, 1, &colorRange);
}

/**
 * @brief Vulkan device for host-driven presentation and synchronous image readback.
 */
class VulkanDevice final : public Device {
public:

    /**
     * @brief Configure optional timestamps before creating the submission device.
     * @param options Options controlling the requested operation.
     */
    explicit VulkanDevice(const IsolatedOptions& options)
        : context_(options.host_),
          measure_gpu_(options.enable_gpu_timing_),
          forward_pipeline_capacity_(options.forward_pipeline_cache_capacity_) {
    }

    /**
     * @brief Wait for submitted work and then release resources in dependency order.
     */
    ~VulkanDevice() override;

    /**
     * @brief Constrain opaque scalar draws to filterable grids on all selectable devices.
     * @return Maximum supported dimension or zero to use portable projection.
     */
    [[nodiscard]] int MaxVolumeTextureExtent() const noexcept override {
        return VulkanVolumeCache::MaxExtent(context_);
    }

    /**
     * @brief Identify the Vulkan implementation through the public Isolated interface.
     * @return Graphics backend implemented by this device.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::VULKAN;
    }

    /**
     * @brief Count native forward pipelines already prepared on this device.
     */
    [[nodiscard]] std::uint64_t ForwardPipelineBuildCount() const noexcept override {
        return scene_pipeline_ ? scene_pipeline_->ForwardPipelineBuildCount() : 0;
    }

    /**
     * @brief Count reusable pipelines held by the scene cache, excluding pending eviction batches.
     */
    [[nodiscard]] std::size_t ForwardPipelineCacheSize() const noexcept override {
        return scene_pipeline_ ? scene_pipeline_->ForwardPipelineCacheSize() : 0;
    }

    /**
     * @brief Check the selected device's RGBA16F blend, sampling and transfer operations.
     */
    [[nodiscard]] bool SupportsHdrComposition() const noexcept override {
        if (!context_.physical_) {
            return false;
        }
        constexpr auto required = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
                                  VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                  VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT |
                                  VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
                                  VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(
            context_.physical_, VulkanSceneTarget::hdr_format_, &properties);
        return (properties.optimalTilingFeatures & required) == required;
    }

    /**
     * @brief Report the availability of Vulkan's native opaque contact occlusion.
     */
    [[nodiscard]] bool SupportsScreenSpaceAmbientOcclusion() const noexcept override {
        return true;
    }

    /**
     * @brief Report the physical device selected for this Vulkan renderer.
     */
    [[nodiscard]] std::string_view GetDriverName() const noexcept override {
        return context_.DriverName();
    }

    /**
     * @brief Select and open a graphics queue for a headless renderer.
     * @details Command buffers and render targets are acquired when the first frame is recorded.
     */
    void InitializeOffscreen() override {
        context_.OpenDevice();
    }

#if defined(NXR_HAS_SKIA)
    /**
     * @brief Report native Skia support through this build's Vulkan bridge.
     * @return True when this backend can record Skia layers.
     */
    [[nodiscard]] bool SupportsSkia() const noexcept override {
        return true;
    }
#endif

    /**
     * @brief Attach a native surface, retaining the old one if selection fails.
     * @param surface Native presentation surface supplied by the host.
     */
    void Attach(const Surface& surface) override;

    /**
     * @brief Detach presentation while preserving the Vulkan device and offscreen resources.
     */
    void Detach() override;

    /**
     * @brief Mark the presentation image configuration stale after a host resize.
     * @param size Requested dimensions or storage size for the resource.
     */
    void Resize(PixelSize size, float) override {
        if (requested_ != size) {
            requested_       = size;
            swapchain_dirty_ = true;
        }
    }

    /**
     * @brief Enqueue frame work and submit exactly one image to the host surface.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Whether the frame was rendered or could not be submitted.
     */
    [[nodiscard]] PresentResult Present(const Frame& frame) override;

    /**
     * @brief Return top-down RGBA bytes copied from a native Vulkan image.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @return Owning image containing the requested pixels.
     */
    [[nodiscard]] Image Readback(const Frame& frame, ReadbackProfile* profile) override;

    /**
     * @brief Drain available native graphics command timings without blocking on GPU completion.
     * @return A batch of completed timing samples, removing them from the device.
     */
    [[nodiscard]] std::vector<float> TakeGpuFrameTimes() override;

    /**
     * @brief Paint retained images on the graphics queue without accessing the swapchain.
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
     * @brief Complete the full offscreen frame on the Vulkan graphics queue.
     * @param frame Recorded passes including the final color output.
     * @param profile Optional timing of resource preparation, recording, submission and wait.
     */
    void RenderOffscreenAndWait(
        const Frame& frame, OffscreenCompletionProfile* profile) override;

private:

    /**
     * @brief Submit offscreen passes on the selected reusable slot.
     * @param frame Recorded passes and attachment references.
     * @param slot Resources that stay reserved until this submission's fence completes.
     * @param finalOutput Whether to allocate and write the final color attachment.
     * @param profile Optional host timings for a completion benchmark.
     */
    void SubmitOffscreen(
        const Frame&                frame,
        VulkanFrameSlot&            slot,
        bool                        finalOutput,
        OffscreenCompletionProfile* profile = nullptr);

    /**
     * @brief Iterate all slots in query allocation order. Only the readback slot owns extra pairs.
     * @return Borrowed presentation, View update and readback slots, with readback last.
     */
    [[nodiscard]] auto FrameSlots() noexcept {
        return std::array{
            &window_slots_[0],
            &window_slots_[1],
            &update_slots_[0],
            &update_slots_[1],
            &readback_slot_};
    }

    /**
     * @brief Ensure command buffers and fences exist after choosing a graphics queue.
     * @param surface Native presentation surface supplied by the host.
     */
    void SetupCommands(VkSurfaceKHR surface = VK_NULL_HANDLE);

    /**
     * @brief Allocate reusable timestamp pairs when the graphics queue supports them.
     */
    void SetupGpuTiming();

    /**
     * @brief Read completed timestamp pairs in graphics submission order.
     */
    void CollectGpuTiming();

    /**
     * @brief Read a completed pair without introducing another queue wait.
     * @param slot Completed submission slot containing the pair.
     * @param offset Number of queries after the frame pair's starting index.
     * @return GPU duration in milliseconds, or empty if no timestamp is available.
     */
    [[nodiscard]] std::optional<double>
    ReadGpuTiming(const VulkanFrameSlot& slot, std::uint32_t offset = 0) const;

    /**
     * @brief Reset and start a slot's timestamp pair inside its new command buffer.
     * @param slot Per-frame resource slot used for command recording.
     */
    void BeginGpuTiming(const VulkanFrameSlot& slot) const;

    /**
     * @brief Write the final timestamp before queuing a command buffer.
     * @param slot Per-frame resource slot used for command recording.
     */
    void EndGpuTiming(const VulkanFrameSlot& slot) const;

    /**
     * @brief Track a successfully submitted timestamp pair until its fence signals.
     * @param slot Per-frame resource slot used for command recording.
     * @param presents Whether this operation presents its output.
     */
    void PublishGpuTiming(VulkanFrameSlot& slot, bool presents) noexcept;

    /**
     * @brief Wait for offscreen work or acquire an idle window command buffer.
     * @param slot Per-frame resource slot used for command recording.
     * @param wait Dependency or semaphore to wait on before submission.
     * @return True when the frame slot can safely record a new submission.
     */
    [[nodiscard]] bool CanBegin(VulkanFrameSlot& slot, bool wait) const;

    /**
     * @brief Reset an idle command buffer and put it into one-time recording mode.
     * @param slot Per-frame resource slot used for command recording.
     */
    void Begin(const VulkanFrameSlot& slot) const;

    /**
     * @brief Submit recorded work with optional swapchain acquire and presentation signals.
     * @param slot Per-frame resource slot used for command recording.
     * @param signal Completion dependency or semaphore to signal after submission.
     */
    void Submit(VulkanFrameSlot& slot, VkSemaphore signal = VK_NULL_HANDLE, const void* sync = nullptr);

    /**
     * @brief Reclaim completed eviction batches and retire least recently used surplus handles.
     */
    void TrimForwardPipelines() noexcept;

    /**
     * @brief Create a FIFO swapchain for the latest nonempty host framebuffer extent.
     * @return Vulkan status, including VK_NOT_READY while the native and requested extents differ.
     */
    [[nodiscard]] VkResult RecreateSwapchain();

    /**
     * @brief Release synchronization names and images owned by the prior swapchain.
     */
    void DestroySwapchain() noexcept;

    /**
     * @brief Destroy command-pool children and synchronization names after GPU completion.
     */
    void DestroyCommands() noexcept;

    /**
     * @brief Reuse or prepare the target and its retained resources before recording a scene.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param slot Per-frame resource slot used for command recording.
     * @param finalOutput Whether the frame writes the host or readback attachment at slot zero.
     */
    void PrepareScene(const Frame& frame, VulkanFrameSlot& slot, bool finalOutput = true);

    /**
     * @brief Prepare pipelines and reusable descriptors for authored fullscreen stages.
     * @param frame Recorded pass graph and its retained sources.
     * @param slot Frame resources available after waiting on the slot fence.
     */
    void PrepareShaders(const Frame& frame, VulkanFrameSlot& slot);

    /** @brief Return the highest supported sample count within the View request. */
    [[nodiscard]] VkSampleCountFlagBits SceneSamples(bool hdr, unsigned requested);

    /**
     * @brief Encode clears, scene views and ordered blends into the slot's targets.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param slot Per-frame resource slot used for command recording.
     * @param transferOutput Whether a caller immediately copies the final color attachment.
     * @param profile Optional readback requests for individual pass timings.
     * @return Bit mask of the timestamp intervals recorded for this submission.
     */
    unsigned EncodeScene(
        const Frame&           frame,
        VulkanFrameSlot&       slot,
        bool                   transferOutput,
        const ReadbackProfile* profile = nullptr);

#if defined(NXR_HAS_SKIA)
    /**
     * @brief Submit GPU Skia draws on the same queue ahead of the compositor commands.
     * @param frame Recorded frame and the resources referenced by its passes.
     * @param slot Per-frame resource slot used for command recording.
     */
    void DrawSkiaLayers(const Frame& frame, const VulkanFrameSlot& slot);
#endif

    /**
     * @brief Instance and logical device, destroyed after all resources declared below.
     */
    VulkanContext context_;

    /**
     * @brief Current native presentation surface. The public renderer holds its host owner.
     */
    VkSurfaceKHR surface_{VK_NULL_HANDLE};
#if defined(_WIN32)
    std::unique_ptr<VulkanComposition> composition_;
#endif

    /**
     * @brief Require an alpha-capable swapchain for transparent native windows.
     */
    bool compositor_alpha_{};

    /**
     * @brief Whether the window system can inherit alpha from its native visual.
     */
    bool allow_inherited_alpha_{};

    /**
     * @brief Swapchain associated with the attached native surface.
     */
    VkSwapchainKHR swapchain_{VK_NULL_HANDLE};

    /**
     * @brief Extent requested by the host and actual swapchain extent.
     */
    PixelSize requested_, presented_;

    /**
     * @brief True when the window system or host resize invalidates the old swapchain.
     */
    bool swapchain_dirty_{true};

    /**
     * @brief Images owned by the swapchain.
     */
    std::vector<VkImage> swap_images_;

    /**
     * @brief Present semaphores associated with images and reused only after reacquisition.
     */
    std::vector<VkSemaphore> display_ready_;

    /**
     * @brief Pool owning the graphics command buffers and permitting individual resets.
     */
    VkCommandPool pool_{VK_NULL_HANDLE};

    /**
     * @brief Optional presentation timer. View updates accumulate toward the next presented frame.
     */
    bool          measure_gpu_{};
    VkQueryPool   timing_pool_{VK_NULL_HANDLE};
    double        timing_scale_{};
    std::uint64_t timing_mask_{};
    std::uint64_t timing_sequence_{};
    float         timing_updates_{};
    GpuFrameTimes timing_frames_;

    /**
     * @brief Maximum number of compiled forward pipeline states cached between submissions.
     */
    const std::size_t forward_pipeline_capacity_;

    /**
     * @brief Basic graphics pipeline initialized on first use.
     */
    std::unique_ptr<VulkanScenePipeline> scene_pipeline_;

    /**
     * @brief Resident material textures and samplers shared by all Vulkan frame slots.
     */
    std::unique_ptr<VulkanTextureCache> texture_cache_;

    /**
     * @brief Shared color blend pipeline initialized on first composite.
     */
    std::unique_ptr<VulkanCompositePipeline> compositor_;

    /**
     * @brief Add premultiplied supersampling results using the fullscreen composite shader.
     */
    std::unique_ptr<VulkanCompositePipeline> accumulator_;

    /**
     * @brief Cached rectangle blend pipeline shared by all CanvasView targets.
     */
    std::unique_ptr<VulkanCompositePipeline> canvas_pipeline_;

    /**
     * @brief Cached linear-filtered replacement pipeline for FXAA.
     */
    std::unique_ptr<VulkanCompositePipeline> fxaa_;

    /**
     * @brief Lazy byte-canvas resolve shared by compatible frame slots.
     */
    std::unique_ptr<VulkanCompositePipeline> canvas_resolve_;

    /**
     * @brief Cached replacement pipeline shared by configurable color effects.
     */
    std::unique_ptr<VulkanCompositePipeline> color_effects_;

    /**
     * @brief Device-side program cache. In-flight slots separately keep used pipelines alive.
     */
    std::map<const FullscreenShader*, std::pair<
        std::weak_ptr<const FullscreenShader>, std::shared_ptr<VulkanCompositePipeline>>>
        shader_pipelines_;

    /**
     * @brief Cached replacement pipeline with a separate sampled depth binding.
     */
    std::unique_ptr<VulkanCompositePipeline> bokeh_;

    /**
     * @brief One lazily created pipeline family for all grid planes and widths.
     */
    std::unique_ptr<VulkanCompositePipeline> coordinate_;

    /**
     * @brief Fullscreen mesh-based occlusion pipeline compatible with both color formats.
     */
    std::unique_ptr<VulkanCompositePipeline> occlusion_;

    /**
     * @brief Cached resolve pipeline shared by pixelated SceneViews.
     */
    std::unique_ptr<VulkanCompositePipeline> pixelated_;

    /**
     * @brief Lazy pipelines for linear outline colors and nearest native depth comparisons.
     */
    std::array<std::unique_ptr<VulkanCompositePipeline>, kOutlineModes.size()> outline_;

    /**
     * @brief Lazily prepared fullscreen crossfade and texture wipe pipeline.
     */
    std::unique_ptr<VulkanCompositePipeline> transition_;

    /**
     * @brief Cached linear resolve for the five-level bloom pyramid.
     */
    std::unique_ptr<VulkanCompositePipeline> unreal_bloom_;

    /**
     * @brief Cached SMAA weight pipeline, initialized only when an edge mask is used.
     */
    std::unique_ptr<VulkanCompositePipeline> smaa_weights_;

    /**
     * @brief Cached color lookup pipeline supporting either final color format.
     */
    std::unique_ptr<VulkanCompositePipeline> lut_;

    /**
     * @brief Lazily prepared halftone pipeline for byte and floating-point color.
     */
    std::unique_ptr<VulkanCompositePipeline> halftone_;

    /**
     * @brief Sampler and raster state for the packed RGBA8 mark atlas.
     */
    std::unique_ptr<VulkanCompositePipeline> halftone_atlas_;

    /**
     * @brief Cached replacement pipeline for scene-linear display conversion.
     */
    std::unique_ptr<VulkanCompositePipeline> output_;

    /**
     * @brief Cached fullscreen resolve for opaque depth previews.
     */
    std::unique_ptr<VulkanCompositePipeline> depth_preview_;

    /** @brief Lazily created screen-space ambient occlusion pipeline family. */
    std::unique_ptr<VulkanAmbientOcclusion> ambient_occlusion_;

    /**
     * @brief Lazily initialized diffuse gather, filter and resolve pipelines.
     */
    std::unique_ptr<VulkanIndirectLight> indirect_light_;

    /**
     * @brief Lazily initialized screen-reflection pipeline family.
     */
    std::unique_ptr<VulkanScreenReflections> screen_reflections_;

    /**
     * @brief Reusable list of depth attachments switched to sampling during a scene pass.
     * @details Used only while encoding on the submission thread. The GPU holds no reference.
     */
    std::vector<unsigned> sampled_depth_sources_;

    /**
     * @brief Whether this logical device's floating-point target features have been checked.
     */
    bool hdr_validated_{};

    /**
     * @brief Whether this device can use its scene depth format as a sampled image.
     */
    bool depth_validated_{};

    /** @brief Common color and depth sample counts for each scene format, queried on demand. */
    std::array<VkSampleCountFlags, 2> scene_sample_masks_{};

    /**
     * @brief Four-sample color supports both rendering and sampled image reads.
     */
    bool sampled_canvas_{};

    /**
     * @brief Formats verified for the linear blits used to build transmission mipmaps.
     */
    std::array<bool, 2> transmission_validated_{};

#if defined(NXR_HAS_SKIA)
    /**
     * @brief Ganesh context sharing the renderer's Vulkan device and graphics queue.
     */
    sk_sp<GrDirectContext> skia_;
#endif

    /**
     * @brief Small rotating presentation queue and a dedicated synchronous readback slot.
     */
    std::array<VulkanFrameSlot, 2> window_slots_{};
    VulkanFrameSlot                readback_slot_;

    /**
     * @brief Two independent sets of retained bindings for queued offscreen View updates.
     */
    std::array<VulkanFrameSlot, 2> update_slots_{};

    /**
     * @brief Next reusable offscreen update slot in graphics submission order.
     */
    std::size_t next_update_{};

    /**
     * @brief Persistent images shared by update, readback and presentation command buffers.
     */
    std::map<std::weak_ptr<const std::byte>, std::shared_ptr<VulkanSceneTarget>, std::owner_less<>>
        retained_targets_;

    /**
     * @brief Index of the next submission slot.
     */
    std::size_t next_{};

    /**
     * @brief Reused GPU render destination and coherent host staging allocation.
     */
    std::unique_ptr<VulkanImage>  readback_image_;
    std::unique_ptr<VulkanBuffer> readback_bytes_;
};

/**
 * @brief Wait for submitted work and then release resources in dependency order.
 */
VulkanDevice::~VulkanDevice() {
    if (context_.device_) {
        /*
         * Hosted rendering submits only to the supplied queue. Other host queues stay independent.
         */
        if (context_.IsBorrowed()) {
            vkQueueWaitIdle(context_.graphics_queue_);
        } else {
            vkDeviceWaitIdle(context_.device_);
        }
        DestroySwapchain();
        DestroyCommands();
    }
    if (surface_) {
        vkDestroySurfaceKHR(context_.instance_, surface_, nullptr);
    }
}

/**
 * @brief Attach a native surface, retaining the old one if selection fails.
 * @param surface Native presentation surface supplied by the host.
 */
void VulkanDevice::Attach(const Surface& surface) {
#if defined(_WIN32)
    std::unique_ptr<VulkanComposition> composition;
#endif
    const auto replacement = context_.CreateSurface(surface);
    try {
        SetupCommands(replacement);
        if (surface.RequiresCompositorAlpha()) {
            /*
             * Reject opaque-only presentation while backend selection can still fall back.
             * Win32 HWND presentation needs an explicit premultiplied mode.
             */
            VkSurfaceCapabilitiesKHR caps{};
            CheckVulkan(
                vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.physical_, replacement, &caps),
                "Checking desktop presentation transparency");
            VkCompositeAlphaFlagsKHR allowed = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
            if (surface.Kind() != SurfaceKind::WIN32_WINDOW) {
                allowed |= VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            }
            if (!(caps.supportedCompositeAlpha & allowed)) {
#if defined(_WIN32)
                if (surface.Kind() == SurfaceKind::WIN32_WINDOW && context_.win32_composition_) {
                    composition = std::make_unique<VulkanComposition>(context_, surface.NativeHandle());
                } else
#endif
                {
                    throw std::runtime_error("The Vulkan surface cannot present per-pixel window alpha");
                }
            }
        }
        Detach();
    } catch (...) {
        vkDestroySurfaceKHR(context_.instance_, replacement, nullptr);
        throw;
    }
#if defined(_WIN32)
    composition_ = std::move(composition);
#endif
    compositor_alpha_      = surface.RequiresCompositorAlpha();
    allow_inherited_alpha_ = surface.Kind() != SurfaceKind::WIN32_WINDOW;
    surface_         = replacement;
    swapchain_dirty_ = true;
}

/**
 * @brief Detach presentation while preserving the Vulkan device and offscreen resources.
 */
void VulkanDevice::Detach() {
    if (surface_) {
        CheckVulkan(
            vkDeviceWaitIdle(context_.device_), "Completing Vulkan presentation before detaching");
        DestroySwapchain();
#if defined(_WIN32)
        composition_.reset();
#endif
        vkDestroySurfaceKHR(context_.instance_, surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
}

/**
 * @brief Ensure command buffers and fences exist after choosing a graphics queue.
 * @param surface Native presentation surface supplied by the host.
 */
void VulkanDevice::SetupCommands(VkSurfaceKHR surface) {
    context_.OpenDevice(surface);
    if (pool_) {
        return;
    }
    const VkCommandPoolCreateInfo poolInfo{
        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags            = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = context_.graphics_family_,
    };
    CheckVulkan(
        vkCreateCommandPool(context_.device_, &poolInfo, nullptr, &pool_),
        "Creating Vulkan command pool");
    const VkFenceCreateInfo fenceInfo{
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    constexpr VkSemaphoreCreateInfo semaphoreInfo{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    const VkCommandBufferAllocateInfo allocation{
        .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool        = pool_,
        .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    // Allocate all frame resources together so a partial failure can be retried safely.
    const auto slots = FrameSlots();
    try {
        for (std::size_t i = 0; i < slots.size(); ++i) {
            auto* slot = slots[i];
            CheckVulkan(
                vkAllocateCommandBuffers(context_.device_, &allocation, &slot->commands_),
                "Allocating Vulkan frame commands");
            CheckVulkan(
                vkCreateFence(context_.device_, &fenceInfo, nullptr, &slot->complete_),
                "Creating Vulkan frame fence");
            if (i < window_slots_.size()) {
                CheckVulkan(
                    vkCreateSemaphore(context_.device_, &semaphoreInfo, nullptr, &slot->acquired_),
                    "Creating Vulkan image acquire semaphore");
            }
        }
        SetupGpuTiming();
    } catch (...) {
        DestroyCommands();
        throw;
    }
}

/**
 * @brief Destroy command-pool children and synchronization names after GPU completion.
 */
void VulkanDevice::DestroyCommands() noexcept {
    for (auto* slot : FrameSlots()) {
        vkDestroyFence(context_.device_, slot->complete_, nullptr);
        vkDestroySemaphore(context_.device_, slot->acquired_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->composite_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->sample_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->fxaa_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->color_effects_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->shader_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->bokeh_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->coordinate_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->occlusion_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->pixelated_pool_, nullptr);
        for (auto pool : slot->outline_pools_) {
            vkDestroyDescriptorPool(context_.device_, pool, nullptr);
        }
        vkDestroyDescriptorPool(context_.device_, slot->transition_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->unreal_bloom_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->smaa_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->lut_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->halftone_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->halftone_atlas_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->output_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->depth_pool_, nullptr);
        for (const auto pool : slot->ambient_pools_) {
            vkDestroyDescriptorPool(context_.device_, pool, nullptr);
        }
        for (const auto pool : slot->indirect_pools_) {
            vkDestroyDescriptorPool(context_.device_, pool, nullptr);
        }
        vkDestroyDescriptorPool(context_.device_, slot->reflection_pool_, nullptr);
        vkDestroyDescriptorPool(context_.device_, slot->reflection_composite_pool_, nullptr);
        *slot = {};
    }
    vkDestroyCommandPool(context_.device_, pool_, nullptr);
    pool_ = VK_NULL_HANDLE;
    vkDestroyQueryPool(context_.device_, timing_pool_, nullptr);
    timing_pool_ = VK_NULL_HANDLE;
}

/**
 * @brief Allocate reusable timestamp pairs when the graphics queue supports them.
 */
void VulkanDevice::SetupGpuTiming() {
    if (!measure_gpu_) {
        return;
    }
    std::uint32_t families{};
    vkGetPhysicalDeviceQueueFamilyProperties(context_.physical_, &families, nullptr);
    std::vector<VkQueueFamilyProperties> properties(families);
    vkGetPhysicalDeviceQueueFamilyProperties(context_.physical_, &families, properties.data());
    const auto bits = properties[context_.graphics_family_].timestampValidBits;
    if (bits == 0) {
        return;
    }
    VkPhysicalDeviceProperties device{};
    vkGetPhysicalDeviceProperties(context_.physical_, &device);
    timing_scale_ = double(device.limits.timestampPeriod) / 1'000'000.0;
    timing_mask_  = bits >= 64 ? UINT64_MAX : (std::uint64_t{1} << bits) - 1;
    const auto                  slots = FrameSlots();
    const VkQueryPoolCreateInfo info{
        .sType      = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType  = VK_QUERY_TYPE_TIMESTAMP,
        // Reserve four glass boundaries and three independent diagnostic pairs for readback.
        .queryCount = 2 * static_cast<std::uint32_t>(slots.size()) + 10};
    CheckVulkan(
        vkCreateQueryPool(context_.device_, &info, nullptr, &timing_pool_),
        "Creating Vulkan frame timestamp queries");
    for (std::uint32_t i = 0; i < slots.size(); ++i) {
        slots[i]->timing_query_ = 2 * i;
    }
}

/**
 * @brief Read completed timestamp pairs in graphics submission order.
 */
void VulkanDevice::CollectGpuTiming() {
    if (!timing_pool_) {
        return;
    }
    const auto slots = FrameSlots();
    // A slot's fence distinguishes its completed query pair from stale results left by a
    // previous use of that pair, including when a reset command is still in flight.
    for (;;) {
        VulkanFrameSlot* earliest = nullptr;
        for (auto* slot : slots) {
            if (slot->timing_sequence_ &&
                (!earliest || slot->timing_sequence_ < earliest->timing_sequence_)) {
                earliest = slot;
            }
        }
        if (!earliest || !CanBegin(*earliest, false)) {
            break;
        }
        const auto duration = ReadGpuTiming(*earliest);
        earliest->timing_sequence_ = 0;
        if (duration) {
            timing_updates_ += static_cast<float>(*duration);
        }
        if (earliest->timing_present_) {
            if (duration) {
                timing_frames_.Record(timing_updates_);
            }
            timing_updates_ = 0;
        }
    }
}

/**
 * @brief Convert completed timestamps from the graphics queue's native clock to milliseconds.
 * @param slot Completed submission slot containing the pair.
 * @param offset Selects the extra pair reserved after the readback frame timestamps.
 * @return Elapsed execution time when both queries are valid.
 */
std::optional<double>
VulkanDevice::ReadGpuTiming(const VulkanFrameSlot& slot, std::uint32_t offset) const {
    if (!timing_pool_) {
        return std::nullopt;
    }
    std::array<std::uint64_t, 2> values{};
    const auto status = vkGetQueryPoolResults(context_.device_, timing_pool_, slot.timing_query_ + offset,
        values.size(), sizeof(values), values.data(), sizeof(values[0]), VK_QUERY_RESULT_64_BIT);
    if (status == VK_SUCCESS) {
        // Valid bits describe the portion of the queue counter that can wrap.
        return double((values[1] - values[0]) & timing_mask_) * timing_scale_;
    }
    return std::nullopt;
}

/**
 * @brief Reset and start a slot's timestamp pair inside its new command buffer.
 * @param slot Per-frame resource slot used for command recording.
 */
void VulkanDevice::BeginGpuTiming(const VulkanFrameSlot& slot) const {
    if (timing_pool_) {
        vkCmdResetQueryPool(slot.commands_, timing_pool_, slot.timing_query_, 2);
        vkCmdWriteTimestamp(
            slot.commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, timing_pool_, slot.timing_query_);
    }
}

/**
 * @brief Write the final timestamp before queuing a command buffer.
 * @param slot Per-frame resource slot used for command recording.
 */
void VulkanDevice::EndGpuTiming(const VulkanFrameSlot& slot) const {
    if (timing_pool_) {
        vkCmdWriteTimestamp(
            slot.commands_,
            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
            timing_pool_,
            slot.timing_query_ + 1);
    }
}

/**
 * @brief Track a successfully submitted timestamp pair until its fence signals.
 * @param slot Per-frame resource slot used for command recording.
 * @param presents Whether this operation presents its output.
 */
void VulkanDevice::PublishGpuTiming(VulkanFrameSlot& slot, bool presents) noexcept {
    if (timing_pool_) {
        slot.timing_sequence_ = ++timing_sequence_;
        slot.timing_present_  = presents;
    }
}

/**
 * @brief Drain available native graphics command timings without blocking on GPU completion.
 * @return A batch of completed timing samples, removing them from the device.
 */
std::vector<float> VulkanDevice::TakeGpuFrameTimes() {
    CollectGpuTiming();
    return timing_frames_.Take();
}

/**
 * @brief Negotiate multisampling against the actual color and depth attachment formats.
 * @param hdr Whether to query RGBA16F instead of RGBA8.
 * @param requested Maximum sample count of this View, already validated by the scene API.
 * @return Compatible native sample count for both raster attachments.
 */
VkSampleCountFlagBits VulkanDevice::SceneSamples(bool hdr, unsigned requested) {
    if (requested == 1) {
        return VK_SAMPLE_COUNT_1_BIT;
    }
    auto& mask = scene_sample_masks_[hdr];
    if (!mask) {
        const auto counts = [&](VkFormat format, VkImageUsageFlags usage) {
            VkImageFormatProperties properties{};
            const auto              result = vkGetPhysicalDeviceImageFormatProperties(
                context_.physical_,
                format,
                VK_IMAGE_TYPE_2D,
                VK_IMAGE_TILING_OPTIMAL,
                usage,
                0,
                &properties);
            if (result == VK_ERROR_FORMAT_NOT_SUPPORTED) {
                return VkSampleCountFlags{VK_SAMPLE_COUNT_1_BIT};
            }
            CheckVulkan(result, "Querying Vulkan scene sample counts");
            return properties.sampleCounts;
        };
        if (!hdr) {
            /*
             * Some devices can rasterize at 4x but cannot sample that format.
             * Preserve the normal hardware resolve on those devices.
             */
            sampled_canvas_ = (counts(VulkanSceneTarget::ColorFormat(false),
                                      VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT) &
                               VK_SAMPLE_COUNT_4_BIT) != 0;
        }
        mask =
            VK_SAMPLE_COUNT_1_BIT |
            (counts(VulkanSceneTarget::ColorFormat(hdr), VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT) &
             counts(VulkanSceneTarget::depth_format_, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT));
    }
    while (!(mask & requested)) {
        requested >>= 1;
    }
    return static_cast<VkSampleCountFlagBits>(requested);
}

/**
 * @brief Bind all custom stages using one descriptor pool and an immutable program cache.
 * @param frame Submission containing planned color attachments and shader inputs.
 * @param slot Resources free to overwrite after their earlier submission completes.
 */
void VulkanDevice::PrepareShaders(const Frame& frame, VulkanFrameSlot& slot) {
    // Commands in other slots can outlive the effect that authored a pipeline.
    std::erase_if(
        shader_pipelines_, [](const auto& entry) { return entry.second.first.expired(); });
    slot.shader_pipelines_.clear();
    const auto count = std::ranges::count_if(
        frame.passes_, [](const auto& pass) { return std::holds_alternative<ShaderPass>(pass); });
    slot.shader_sets_.resize(static_cast<std::size_t>(count));
    slot.shader_pipelines_.reserve(slot.shader_sets_.size());
    for (const auto& operation : frame.passes_) {
        const auto* pass = std::get_if<ShaderPass>(&operation);
        if (!pass) {
            continue;
        }
        const auto& shader   = pass->options_->program_;
        const auto& fragment = shader->Fragment().vulkan_;
        if (fragment.empty()) {
            throw std::invalid_argument("NXR custom post shader has no Vulkan fragment stage");
        }
        auto entry = shader_pipelines_.find(shader.get());
        if (entry == shader_pipelines_.end()) {
            entry =
                shader_pipelines_
                    .emplace(
                        shader.get(),
                        std::pair{
                            std::weak_ptr{shader},
                            std::make_shared<VulkanCompositePipeline>(
                                context_.device_, VulkanCompositePipeline::Mode::CUSTOM_SHADER)})
                    .first;
        }
        const auto& pipeline = entry->second.second;
        const auto  index    = slot.shader_pipelines_.size();
        slot.shader_pipelines_.push_back(pipeline);
        auto& target = *slot.targets_[pass->target_];
        target.PrepareColor(
            pipeline->PrepareRaster(target.hdr_, fragment, shader->Vertex().vulkan_));
        if (index == 0) {
            // All authored shaders use compatible descriptor layouts, including sampler slots.
            pipeline->Prepare(slot.shader_pool_, slot.shader_capacity_, slot.shader_sets_);
        }
        constexpr auto                       readOnly = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        std::array<VkDescriptorImageInfo, 4> images;
        images.fill({VK_NULL_HANDLE, slot.targets_[pass->source_]->color_.view_, readOnly});
        for (unsigned binding = 1; binding < images.size(); ++binding) {
            const auto& texture = Texture::ImageSource(pass->options_->textures_[binding - 1]);
            if (texture) {
                const auto& native = slot.textures_->OverlayAt(*texture);
                images[binding]    = {native.sampler_, native.image_.view_, readOnly};
            }
        }
        pipeline->BindShader(slot.shader_sets_[index], images);
    }
}

/**
 * @brief Reuse or prepare the target and its retained resources before recording a scene.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param slot Per-frame resource slot used for command recording.
 * @param finalOutput Whether the frame writes a host or readback attachment.
 */
void VulkanDevice::PrepareScene(const Frame& frame, VulkanFrameSlot& slot, bool finalOutput) {
    std::erase_if(retained_targets_, [](const auto& entry) { return entry.first.expired(); });
    slot.targets_.resize(frame.targets_.size());
    slot.transient_targets_.resize(frame.targets_.size());
    slot.layouts_.resize(frame.targets_.size());
    // Slot zero stays a placeholder on update-only and direct-raster frames. Its transient
    // cache can still serve a subsequent composed frame.
    const bool usesSlotZero = finalOutput && frame.output_target_ == 0;
    if (!usesSlotZero) {
        slot.targets_.front().reset();
    }
    for (std::size_t index = usesSlotZero ? 0 : 1; index < frame.targets_.size(); ++index) {
        const auto& attachment = frame.targets_[index];
        const auto  size       = attachment.size_;
        const auto  samples    = SceneSamples(attachment.hdr_, attachment.samples_);
        const bool  mirroredSamples = attachment.UsesMirroredSampleLocations() &&
                                   samples == VK_SAMPLE_COUNT_4_BIT && context_.SupportsMirroredMsaa();
        const bool canvasAverage = attachment.canvas_average_ && sampled_canvas_ && mirroredSamples;
        if (attachment.hdr_ && !hdr_validated_) {
            if (!SupportsHdrComposition()) {
                throw std::runtime_error(
                    "Vulkan device does not support RGBA16F composition and sampling");
            }
            hdr_validated_ = true;
        }
        if (attachment.sample_depth_ && !depth_validated_) {
            ValidateFormat(
                context_.physical_,
                VulkanSceneTarget::depth_format_,
                VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT,
                "Vulkan device does not support sampling its D32 scene depth format");
            depth_validated_ = true;
        }
        auto& target = attachment.image_ ? retained_targets_[attachment.image_]
                                         : slot.transient_targets_[index];
        // Preserve compatible contents across submissions. A size, HDR, or depth-usage change needs
        // a fresh image.
        const bool reusable = target && target->color_.size_ == size &&
                              target->hdr_ == attachment.hdr_ && target->samples_ == samples &&
                              target->mirrored_samples_ == mirroredSamples &&
                              target->canvas_average_ == canvasAverage &&
                              target->transmission_backdrop_ == attachment.transmission_backdrop_ &&
                              (!attachment.sample_depth_ || target->sample_depth_);
        if (!reusable) {
            target = std::make_shared<VulkanSceneTarget>(
                context_,
                size,
                attachment.hdr_,
                attachment.sample_depth_,
                samples,
                mirroredSamples,
                attachment.transmission_backdrop_,
                canvasAverage);
        }
        slot.targets_[index] = target;
        // Only previously published retained images are known to start in shader-read layout.
        slot.layouts_[index] = reusable && attachment.initialized_
                                   ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
                                   : VK_IMAGE_LAYOUT_UNDEFINED;
    }
    // The fence has retired previous readers. Keep one coherent upload per slot and grow its
    // capacity geometrically, so painting the same View sizes never reallocates its stream.
    if (!frame.canvas_.empty()) {
        // Pack all CanvasView draws in frame order so each native draw can bind a byte offset.
        const auto instances = std::as_bytes(std::span{frame.canvas_});
        if (!slot.canvas_ || slot.canvas_->Bytes().size() < instances.size_bytes()) {
            slot.canvas_ = std::make_unique<VulkanBuffer>(
                context_, std::bit_ceil(instances.size_bytes()), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
        }
        std::memcpy(slot.canvas_->Bytes().data(), instances.data(), instances.size_bytes());
    }

    // Settle actual batch sizes before requesting pipelines. Keep 2D-only submissions free of
    // scene layout initialization until a pass needs geometry.
    if (!scene_pipeline_ && std::ranges::any_of(frame.passes_, [](const auto& operation) {
            return std::holds_alternative<DrawPass>(operation);
        })) {
        scene_pipeline_ = std::make_unique<VulkanScenePipeline>(context_);
    }
    if (scene_pipeline_) {
        scene_pipeline_->Prepare(frame, slot);
    }
    slot.transmissions_.clear();
    slot.reflection_inputs_.clear();
    // Sampled camera passes can reference the same light plan without new shadow variants.
    const ShadowPlan* preparedShadow = nullptr;
    VkRenderPass      shadowPass     = VK_NULL_HANDLE;
    bool              smaaNeeded     = false;
    bool              lutNeeded      = false;
    bool              overlayNeeded  = false;
    bool              ambientNeeded  = false;
    bool              indirectNeeded = false;
    for (const auto& operation : frame.passes_) {
        smaaNeeded |= std::holds_alternative<SmaaWeightsPass>(operation);
        lutNeeded |= std::holds_alternative<LutPass>(operation);
        if (const auto* effect = std::get_if<PostProcessPass>(&operation)) {
            overlayNeeded |= bool(effect->EffectTexture());
        } else if (const auto* shader = std::get_if<ShaderPass>(&operation)) {
            overlayNeeded |= std::ranges::any_of(
                shader->options_->textures_, [](const auto& texture) { return bool(texture); });
        } else if (const auto* mix = std::get_if<TransitionPass>(&operation)) {
            overlayNeeded |= bool(mix->mask_);
        } else if (const auto* outline = std::get_if<OutlinePass>(&operation)) {
            overlayNeeded |= bool(outline->pattern_);
        } else if (const auto* ao = std::get_if<OcclusionPass>(&operation)) {
            overlayNeeded |= bool(ao->external_depth_);
        }
        if (const auto* canvas = std::get_if<CanvasPass>(&operation)) {
            if (!canvas_pipeline_) {
                canvas_pipeline_ = std::make_unique<VulkanCompositePipeline>(
                    context_.device_, VulkanCompositePipeline::Mode::CANVAS);
            }
            auto& target = *slot.targets_[canvas->target_];
            target.PrepareColor(canvas_pipeline_->PrepareRaster(target.hdr_));
        } else if (const auto* draw = std::get_if<DrawPass>(&operation)) {
            auto&      target     = *slot.targets_[draw->target_];
            const auto draws      = std::span{frame.draws_}.subspan(draw->first_, draw->count_);
            const bool ambient    = draw->screen_lighting_ && draw->screen_lighting_->occlusion_;
            const bool diffuse    = draw->screen_lighting_ && draw->screen_lighting_->indirect_;
            const bool reflection = draw->screen_lighting_ && draw->screen_lighting_->reflections_;
            const bool fullResponse  = diffuse || reflection;
            const unsigned guideMode = fullResponse ? 3u : ambient ? 2u : 0u;
            const auto opaque = guideMode ? draw->screen_lighting_->opaque_end_ - draw->first_ : 0;
            // Prepare a resume pass only when capture or screen lighting interrupts the View.
            const bool split = guideMode != 0 || (draw->transmission_start_ &&
                                                  !CanPrepareTransmissionBeforeRaster(*draw));
            target.PrepareScene(
                context_,
                scene_pipeline_->PrepareRaster(
                    frame,
                    *draw,
                    split,
                    draws.subspan(opaque),
                    target.samples_,
                    slot.deformation_.get(),
                    0,
                    target.canvas_average_));
            if (target.canvas_average_) {
                if (!canvas_resolve_) {
                    canvas_resolve_ = std::make_unique<VulkanCompositePipeline>(
                        context_.device_, VulkanCompositePipeline::Mode::CANVAS_RESOLVE);
                }
                target.PrepareCanvasResolve(*canvas_resolve_);
            }
            if (guideMode) {
                // Only the opaque prefix records guide images; glass and alpha blending resume
                // the normal color/depth framebuffer after the AO resolve.
                ambientNeeded |= ambient;
                indirectNeeded |= diffuse;
                target.PrepareAmbient(
                    context_,
                    scene_pipeline_->PrepareRaster(
                        frame,
                        *draw,
                        false,
                        draws.first(opaque),
                        target.samples_,
                        slot.deformation_.get(),
                        guideMode),
                    fullResponse);
            }
            if (draw->shadows_ && draw->shadows_ != preparedShadow) {
                shadowPass = scene_pipeline_->PrepareShadowRaster(
                    frame, *draw->shadows_, slot.deformation_.get());
                preparedShadow = draw->shadows_;
            }
            if (reflection || draw->transmission_start_) {
                // Refraction through an empty opaque prefix only sees the scene clear. A single
                // texel of that same native format is enough for every roughness and UV.
                const auto extent =
                    draw->HasUniformTransmissionBackdrop() ? PixelSize{1, 1} : draw->clip_.Size();
                const auto source = draw->transmission_source_.value_or(draw->target_);
                const bool hdr    = frame.targets_[source].hdr_;
                const auto format = VulkanSceneTarget::ColorFormat(hdr);
                if (!transmission_validated_[hdr]) {
                    ValidateFormat(
                        context_.physical_,
                        format,
                        VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT |
                            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT,
                        "Vulkan color format cannot filter an opaque backdrop");
                    transmission_validated_[hdr] = true;
                }
                if (draw->transmission_start_ && frame.SamplesResolvedTransmission(*draw)) {
                    // The separate scene target owns the filterable image and its descriptor.
                    // This path has no screen reflection pass that also needs a snapshot.
                    slot.transmissions_.push_back(&slot.targets_[source]->PrepareTransmission(
                        context_, scene_pipeline_->SceneInputsLayout()));
                    continue;
                }
                auto&      cache = slot.transmission_cache_;
                const auto found = std::ranges::find_if(
                    cache, [&](const auto& item) { return item->Matches(extent, format); });
                VulkanTransmissionTarget* capture;
                if (found != cache.end()) {
                    capture = found->get();
                } else {
                    cache.push_back(
                        std::make_unique<VulkanTransmissionTarget>(
                            context_, extent, format, scene_pipeline_->SceneInputsLayout()));
                    capture = cache.back().get();
                }
                if (reflection) {
                    slot.reflection_inputs_.push_back(capture);
                }
                if (draw->transmission_start_) {
                    slot.transmissions_.push_back(capture);
                }
            }
        }
    }
    if (ambientNeeded && !ambient_occlusion_) {
        ambient_occlusion_ = std::make_unique<VulkanAmbientOcclusion>(context_);
    }
    if (ambient_occlusion_) {
        ambient_occlusion_->Prepare(frame, slot);
    }
    if (indirectNeeded && !indirect_light_) {
        indirect_light_ = std::make_unique<VulkanIndirectLight>(context_);
    }
    if (indirect_light_) {
        indirect_light_->Prepare(frame, slot);
    }
    // Both effects execute sequentially and can reuse the same pair. Release unused resize
    // extents only after both have requested their attachments in this fenced slot.
    std::erase_if(slot.screen_scratch_, [&](const auto& pair) {
        const auto needed = [&](const auto& targets) { return targets[0] == pair[0].get(); };
        return std::ranges::none_of(slot.ambient_targets_, needed) &&
               std::ranges::none_of(slot.indirect_targets_, needed);
    });
    // The slot is fenced here. A resize can release its obsolete captures immediately.
    std::erase_if(slot.transmission_cache_, [&](const auto& item) {
        return std::ranges::find(slot.transmissions_, item.get()) == slot.transmissions_.end() &&
               std::ranges::find(slot.reflection_inputs_, item.get()) == slot.reflection_inputs_.end();
    });
    if (shadowPass) {
        if (!slot.shadows_) {
            slot.shadows_ = std::make_unique<VulkanShadowFrame>(context_);
        }
        slot.shadows_->Prepare(
            frame, slot.transmissions_, shadowPass, scene_pipeline_->SceneInputsLayout());
    }
    if (scene_pipeline_) {
        if (std::ranges::any_of(frame.draws_, [](const Draw& draw) { return draw.reflection_.has_value(); })) {
            if (!slot.planar_) {
                slot.planar_ = std::make_unique<VulkanPlanarFrame>(context_.device_);
            }
            slot.planar_->Prepare(
                frame, slot.targets_, scene_pipeline_->TextureLayout(),
                scene_pipeline_->DepthMirrorLayout());
        }
        const bool lighting = std::ranges::any_of(
            frame.draws_, [](const Draw& draw) { return draw.Material().UsesSurfaceShader(); });
        if (!frame.lighting_.empty()) {
            if (!slot.lighting_) {
                slot.lighting_ = std::make_unique<VulkanLitFrame>(context_);
            }
            slot.lighting_->Prepare(frame, scene_pipeline_->LitUniformLayout(),
                                    slot.deformation_.get());
        }
        if (!texture_cache_ && (lighting || std::ranges::any_of(frame.draws_, [](const Draw& draw) {
                                    return draw.Material().map_ || draw.PointSettings().alpha_map_;
                                }))) {
            texture_cache_ = std::make_unique<VulkanTextureCache>(context_);
        }
    }
    if ((smaaNeeded || lutNeeded || overlayNeeded) && !texture_cache_) {
        // A 2D-only tree can sample post-process resources without a scene pipeline.
        texture_cache_ = std::make_unique<VulkanTextureCache>(context_);
    }
    VkImageView smaaLookup = VK_NULL_HANDLE;
    if (texture_cache_) {
        if (!slot.textures_) {
            slot.textures_ = std::make_unique<VulkanTextureFrame>(context_.device_);
        }
        smaaLookup = texture_cache_->Prepare(
            frame,
            *slot.textures_,
            slot.targets_,
            scene_pipeline_ ? scene_pipeline_->TextureLayout() : VK_NULL_HANDLE,
            scene_pipeline_ ? scene_pipeline_->LitTextureLayout() : VK_NULL_HANDLE,
            smaaNeeded ? SmaaLookupTexture() : nullptr);
    }
    if (!slot.reflection_inputs_.empty()) {
        if (!screen_reflections_) {
            screen_reflections_ = std::make_unique<VulkanScreenReflections>(context_);
        }
        screen_reflections_->Prepare(frame, slot);
    }
    PrepareShaders(frame, slot);
    // Each shader mode uses its own sampler and shares descriptors across target formats.
    const auto prepare = [&]<class Pass>(
                             std::unique_ptr<VulkanCompositePipeline>& pipeline,
                             VkDescriptorPool&                         pool,
                             unsigned&                                 capacity,
                             std::vector<VkDescriptorSet>&             sets,
                             VulkanCompositePipeline::Mode             mode) {
        const auto select = [mode](const auto& operation) -> const Pass* {
            const auto* pass = std::get_if<Pass>(&operation);
            // FXAA and color effects have different descriptor layouts. Assign each pass to its own
            // slot before encoding.
            if constexpr (std::is_same_v<Pass, PostProcessPass>) {
                if (pass && ((pass->effect_.kind_ == PostEffect::FXAA) !=
                             (mode == VulkanCompositePipeline::Mode::FXAA))) {
                    return nullptr;
                }
            } else if constexpr (std::is_same_v<Pass, CompositePass>) {
                if (pass && pass->accumulate_ != (mode == VulkanCompositePipeline::Mode::ACCUMULATE)) {
                    return nullptr;
                }
            } else if constexpr (std::is_same_v<Pass, OutlinePass>) {
                if (pass && kOutlineModes[OutlinePipelineIndex(pass->stage_)] != mode) {
                    return nullptr;
                }
            }
            return pass;
        };
        const auto count = std::ranges::count_if(
            frame.passes_, [&](const auto& operation) { return select(operation) != nullptr; });
        sets.resize(static_cast<std::size_t>(count));
        if (sets.empty()) {
            return;
        }
        if (!pipeline) {
            pipeline = std::make_unique<VulkanCompositePipeline>(context_.device_, mode);
        }
        pipeline->Prepare(pool, capacity, sets);
        std::size_t index = 0;
        // Fill descriptors in frame execution order so the encoder can consume each pool without
        // another map lookup.
        for (const auto& operation : frame.passes_) {
            if (const auto* pass = select(operation)) {
                auto& destination = *slot.targets_[pass->target_];
                destination.PrepareColor(pipeline->PrepareRaster(destination.hdr_));
                if constexpr (std::is_same_v<Pass, CompositePass>) {
                    if (pass->clear_) {
                        pipeline->PrepareClear(destination.hdr_);
                    }
                }
                // A depth preview samples the scene's own depth image. Other fullscreen stages read
                // a separate color source.
                if constexpr (std::is_same_v<Pass, DepthPreviewPass>) {
                    pipeline->Bind(
                        sets[index++],
                        destination.Depth().view_,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
                } else if constexpr (std::is_same_v<Pass, BokehPass> ||
                                     std::is_same_v<Pass, CoordinatePass>) {
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        slot.targets_[pass->depth_]->Depth().view_,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL);
                } else if constexpr (std::is_same_v<Pass, OcclusionPass>) {
                    const auto normalIndex = pass->normals_.value_or(pass->depth_);
                    const auto& source = *slot.targets_[pass->source_];
                    if (pass->external_depth_) {
                        const auto& depth = slot.textures_->OverlayAt(
                            *Texture::ImageSource(pass->external_depth_));
                        const auto& normal = slot.textures_->OverlayAt(
                            *Texture::ImageSource(pass->external_normals_));
                        constexpr auto layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        pipeline->Bind(sets[index++], source.color_.view_, layout,
                            depth.image_.view_, layout, depth.sampler_,
                            normal.image_.view_, normal.sampler_, normal.image_.view_);
                    } else {
                        const auto& guide = *slot.targets_[pass->depth_];
                        const auto& normals = *slot.targets_[normalIndex];
                        const auto& selection = *slot.targets_[pass->selection_.value_or(normalIndex)];
                        pipeline->Bind(
                            sets[index++], source.color_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                            guide.Depth().view_, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                            VK_NULL_HANDLE, normals.color_.view_, VK_NULL_HANDLE, selection.color_.view_);
                    }
                } else if constexpr (std::is_same_v<Pass, RenderPixelatedPass>) {
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        slot.targets_[pass->source_]->Depth().view_,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_NULL_HANDLE,
                        slot.targets_[pass->normals_]->color_.view_);
                } else if constexpr (std::is_same_v<Pass, OutlinePass>) {
                    const bool mask = pass->stage_ == OutlinePass::Stage::MASK;
                    std::array<VkDescriptorImageInfo, 5> images{};
                    for (unsigned binding = 0; binding < images.size(); ++binding) {
                        const auto& input = *slot.targets_[pass->inputs_[binding]];
                        if (mask && binding < 2) {
                            images[binding] = {
                                {},
                                input.Depth().view_,
                                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
                        } else {
                            images[binding] = {
                                {}, input.color_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                        }
                    }
                    if (const auto& texture = Texture::ImageSource(pass->pattern_)) {
                        const auto& pattern = slot.textures_->OverlayAt(*texture);
                        images.back() = {
                            pattern.sampler_, pattern.image_.view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
                    }
                    pipeline->BindOutline(sets[index++], images);
                } else if constexpr (std::is_same_v<Pass, LutPass>) {
                    pipeline->Bind(
                        sets[index],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        slot.textures_->LookupAt(index));
                    ++index;
                } else if constexpr (std::is_same_v<Pass, TransitionPass>) {
                    const auto& texture = Texture::ImageSource(pass->mask_);
                    const auto* mask = texture ? &slot.textures_->OverlayAt(*texture) : nullptr;
                    const auto coverage = pass->coverage_ ? slot.targets_[*pass->coverage_]->color_.view_
                                                           : VK_NULL_HANDLE;
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        slot.targets_[pass->to_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_NULL_HANDLE,
                        mask ? mask->image_.view_ : coverage,
                        mask ? mask->sampler_ : VK_NULL_HANDLE);
                } else if constexpr (std::is_same_v<Pass, SmaaWeightsPass>) {
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        smaaLookup);
                } else if constexpr (std::is_same_v<Pass, HalftonePass>) {
                    const auto overlay = pass->atlas_
                                             ? slot.targets_[*pass->atlas_]->color_.view_
                                             : VK_NULL_HANDLE;
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        overlay);
                } else if constexpr (std::is_same_v<Pass, UnrealBloomCompositePass>) {
                    std::array<VkImageView, UnrealBloomOptions::level_count_> levels;
                    for (std::size_t mip = 0; mip < levels.size(); ++mip) {
                        levels[mip] = slot.targets_[pass->levels_[mip]]->color_.view_;
                    }
                    pipeline->BindUnrealBloom(sets[index++], levels);
                } else if constexpr (std::is_same_v<Pass, PostProcessPass>) {
                    const auto& texture = Texture::ImageSource(pass->EffectTexture());
                    const auto* sampled = texture ? &slot.textures_->OverlayAt(*texture) : nullptr;
                    auto overlay = sampled ? sampled->image_.view_ : VK_NULL_HANDLE;
                    if (pass->overlay_) {
                        overlay = slot.targets_[*pass->overlay_]->color_.view_;
                    }
                    pipeline->Bind(
                        sets[index++],
                        slot.targets_[pass->source_]->color_.view_,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        overlay,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        sampled ? sampled->sampler_ : VK_NULL_HANDLE);
                } else {
                    pipeline->Bind(sets[index++], slot.targets_[pass->source_]->color_.view_);
                }
            }
        }
    };
    using Mode = VulkanCompositePipeline::Mode;
    prepare.operator()<CompositePass>(
        compositor_,
        slot.composite_pool_,
        slot.composite_capacity_,
        slot.composites_,
        Mode::COMPOSITE);
    prepare.operator()<CompositePass>(
        accumulator_, slot.sample_pool_, slot.sample_capacity_, slot.samples_, Mode::ACCUMULATE);
    prepare.operator()<PostProcessPass>(
        fxaa_, slot.fxaa_pool_, slot.fxaa_capacity_, slot.effects_, Mode::FXAA);
    prepare.operator()<PostProcessPass>(
        color_effects_,
        slot.color_effects_pool_,
        slot.color_effects_capacity_,
        slot.color_effects_,
        Mode::COLOR_EFFECT);
    prepare.operator()<OutputPass>(
        output_, slot.output_pool_, slot.output_capacity_, slot.outputs_, Mode::OUTPUT);
    prepare.operator()<CoordinatePass>(
        coordinate_, slot.coordinate_pool_, slot.coordinate_capacity_, slot.coordinates_,
        Mode::COORDINATE);
    prepare.operator()<BokehPass>(
        bokeh_, slot.bokeh_pool_, slot.bokeh_capacity_, slot.bokeh_, Mode::BOKEH);
    prepare.operator()<OcclusionPass>(
        occlusion_, slot.occlusion_pool_, slot.occlusion_capacity_, slot.occlusion_, Mode::OCCLUSION);
    prepare.operator()<RenderPixelatedPass>(
        pixelated_, slot.pixelated_pool_, slot.pixelated_capacity_, slot.pixelated_, Mode::PIXELATED);
    for (unsigned index = 0; index < outline_.size(); ++index) {
        prepare.operator()<OutlinePass>(
            outline_[index],
            slot.outline_pools_[index],
            slot.outline_capacities_[index],
            slot.outlines_[index],
            kOutlineModes[index]);
    }
    prepare.operator()<UnrealBloomCompositePass>(
        unreal_bloom_,
        slot.unreal_bloom_pool_,
        slot.unreal_bloom_capacity_,
        slot.unreal_bloom_,
        Mode::UNREAL_BLOOM);
    prepare.operator()<DepthPreviewPass>(
        depth_preview_, slot.depth_pool_, slot.depth_capacity_, slot.depths_, Mode::DEPTH);
    prepare.operator()<SmaaWeightsPass>(
        smaa_weights_,
        slot.smaa_pool_,
        slot.smaa_capacity_,
        slot.smaa_weights_,
        Mode::SMAA_WEIGHTS);
    prepare.operator()<LutPass>(
        lut_, slot.lut_pool_, slot.lut_capacity_, slot.lookups_, Mode::LUT);
    prepare.operator()<TransitionPass>(
        transition_, slot.transition_pool_, slot.transition_capacity_, slot.transitions_,
        Mode::TRANSITION);
    prepare.operator()<HalftonePass>(
        halftone_, slot.halftone_pool_, slot.halftone_capacity_, slot.halftones_, Mode::HALFTONE_PASS);
    prepare.operator()<HalftoneAtlasPass>(
        halftone_atlas_,
        slot.halftone_atlas_pool_,
        slot.halftone_atlas_capacity_,
        slot.halftone_atlases_,
        Mode::HALFTONE_ATLAS);
}

/**
 * @brief Encode clears, scene views and ordered blends into the slot's targets.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param slot Per-frame resource slot used for command recording.
 * @param transferOutput Whether a caller immediately copies the final color attachment.
 * @param profile Optional readback requests for individual pass timings.
 * @return Bit mask of the timestamp intervals recorded for this submission.
 */
unsigned VulkanDevice::EncodeScene(
    const Frame&           frame,
    VulkanFrameSlot&       slot,
    bool                   transferOutput,
    const ReadbackProfile* profile) {
    if (!slot.volume_indices_.empty()) {
        scene_pipeline_->UploadVolumes(frame, slot);
    }
    if (slot.textures_) {
        texture_cache_->EncodeUploads(slot.commands_, *slot.textures_);
    }
    for (const auto& pass : frame.skia_) {
        slot.layouts_[pass.target_] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    const auto transition = [&](unsigned target, VkImageLayout layout) {
        auto& previous = slot.layouts_[target];
        if (previous != layout) {
            ColorLayout(slot.commands_, slot.targets_[target]->color_.image_, previous, layout);
            previous = layout;
        }
    };
    // Window frames use only their usual frame pair. These offsets belong to the readback slot.
    unsigned timed = 0;
    const bool timeScene = profile && profile->measure_scene_output_ && timing_pool_;
    const bool timeGlass = profile && profile->measure_transmission_capture_ && timing_pool_;
    const auto startInterval = [&](unsigned offset) {
        if (!timeScene || (timed & (1u << offset)) != 0) {
            return false;
        }
        vkCmdResetQueryPool(slot.commands_, timing_pool_, slot.timing_query_ + offset, 2);
        vkCmdWriteTimestamp(slot.commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            timing_pool_, slot.timing_query_ + offset);
        return true;
    };
    const auto endInterval = [&](unsigned offset) {
        vkCmdWriteTimestamp(slot.commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            timing_pool_, slot.timing_query_ + offset + 1);
        timed |= 1u << offset;
    };
    std::size_t compositeIndex    = 0;
    std::size_t sampleIndex       = 0;
    std::size_t effectIndex       = 0;
    std::size_t colorEffectIndex  = 0;
    std::size_t shaderIndex       = 0;
    std::size_t coordinateIndex   = 0;
    std::size_t bokehIndex        = 0;
    std::size_t occlusionIndex         = 0;
    std::size_t pixelatedIndex    = 0;
    std::array<std::size_t, kOutlineModes.size()> outlineIndices{};
    std::size_t unrealBloomIndex  = 0;
    std::size_t smaaIndex         = 0;
    std::size_t lutIndex          = 0;
    std::size_t transitionIndex   = 0;
    std::size_t halftoneIndex     = 0;
    std::size_t halftoneAtlasIndex = 0;
    std::size_t outputIndex       = 0;
    std::size_t depthIndex        = 0;
    std::size_t transmissionIndex = 0;
    std::size_t shadowIndex       = 0;
    std::size_t ambientIndex      = 0;
    std::size_t indirectIndex     = 0;
    std::size_t reflectionIndex   = 0;
    // Reuse the atlas across camera samples. Each draw still binds its own scene descriptors.
    const ShadowPlan* residentShadow = nullptr;
    for (std::size_t step = 0; step < frame.passes_.size(); ++step) {
        const auto& pass = frame.passes_[step];
        if (const auto* clear = std::get_if<ClearPass>(&pass)) {
            const bool measure = startInterval(6);
            const auto image  = slot.targets_[clear->target_]->color_.image_;
            auto&      layout = slot.layouts_[clear->target_];
            // A second clear must wait for the preceding transfer even in the same layout.
            ColorLayout(slot.commands_, image, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            ClearTarget(slot.commands_, image, clear->color_);
            if (measure) {
                endInterval(6);
            }
        } else if (const auto* copy = std::get_if<CopyColorPass>(&pass)) {
            const auto& source = slot.targets_[copy->source_]->color_;
            const auto& target = slot.targets_[copy->target_]->color_;
            transition(copy->source_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            // Order repeated writes even when this target already has transfer-destination layout.
            auto& layout = slot.layouts_[copy->target_];
            ColorLayout(slot.commands_, target.image_, layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            layout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            const VkImageSubresourceLayers colorSubresource{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
            const VkImageCopy              region{
                             .srcSubresource = colorSubresource,
                             .dstSubresource = colorSubresource,
                             .dstOffset      = {copy->destination_x_,copy->destination_y_,0                                               },
                             .extent         = {
                                                static_cast<unsigned>(source.size_.width_),
                                                static_cast<unsigned>(source.size_.height_),
                                                1}
            };
            vkCmdCopyImage(
                slot.commands_, source.image_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                target.image_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        } else if (const auto* canvas = std::get_if<CanvasPass>(&pass)) {
            transition(canvas->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            canvas_pipeline_->DrawCanvas(
                slot.commands_, *canvas, *slot.targets_[canvas->target_], slot.canvas_->buffer_);
        } else if (const auto* draw = std::get_if<DrawPass>(&pass)) {
            using Phase = VulkanScenePipeline::Phase;
            /*
             * A mirror samples resolved attachments from an earlier scene pass. Keep the
             * capacity between passes and frames so steady-state recording can reuse it.
             */
            auto& sampledDepth = sampled_depth_sources_;
            sampledDepth.clear();
            if (slot.planar_) {
                for (const auto& item :
                     std::span{frame.draws_}.subspan(draw->first_, draw->count_)) {
                    if (item.reflection_) {
                        transition(*item.reflection_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        if (item.reflection_depth_ &&
                            std::ranges::find(sampledDepth, *item.reflection_) ==
                                sampledDepth.end()) {
                            const auto target = *item.reflection_;
                            TransitionDepth(
                                slot.commands_, slot.targets_[target]->Depth().image_, true);
                            sampledDepth.push_back(target);
                        }
                    }
                }
            }
            VkDescriptorSet shadows = VK_NULL_HANDLE;
            if (draw->shadows_) {
                if (draw->shadows_ != residentShadow) {
                    if (slot.shadows_->NeedsDepthPass(frame, *draw->shadows_)) {
                        scene_pipeline_->DrawShadows(frame, *draw, slot);
                    }
                    residentShadow = draw->shadows_;
                }
                shadows = slot.shadows_->At(shadowIndex++);
            }
            if (draw->transmission_start_ || draw->screen_lighting_) {
                const bool singleRaster = CanPrepareTransmissionBeforeRaster(*draw);
                if (!singleRaster) {
                    // Keep opaque color and depth samples live across capture or screen lighting
                    // so the resumed range uses the same visibility and sample coverage.
                    transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                    scene_pipeline_->Draw(frame, *draw, slot, Phase::OPAQUE_DRAW, shadows);
                }
                if (const auto& effects = draw->screen_lighting_) {
                    const auto& target = *slot.targets_[draw->target_];
                    const auto depth = target.Depth().image_;
                    TransitionDepth(slot.commands_, depth, true);
                    const bool reflected = effects->reflections_.has_value();
                    if (reflected) {
                        // GI shares this pre-reflection snapshot when both effects are enabled.
                        transition(draw->target_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        slot.reflection_inputs_[reflectionIndex]->Capture(
                            slot.commands_, target.color_, draw->clip_);
                        transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                        if (const auto& history = effects->reflection_history_) {
                            transition(history->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                            screen_reflections_->Trace(
                                target, *slot.targets_[history->target_], slot, reflectionIndex);
                            transition(history->target_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                            screen_reflections_->Reconstruct(target, slot, reflectionIndex);
                        } else {
                            screen_reflections_->Trace(target, target, slot, reflectionIndex);
                        }
                        ++reflectionIndex;
                    }
                    if (effects->indirect_) {
                        if (!reflected) {
                            transition(draw->target_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        }
                        indirect_light_->Gather(target, slot, indirectIndex, reflected);
                        if (const auto& history = effects->history_) {
                            // The retained texture changes layout twice in this submission.
                            // Keep the frame's normal transition tracker aware of both uses.
                            transition(history->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                            indirect_light_->Reproject(
                                *slot.targets_[history->target_], slot, indirectIndex);
                            transition(history->target_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                        }
                        if (!reflected) {
                            transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                        }
                        indirect_light_->Resolve(target, slot, indirectIndex++);
                    }
                    if (effects->occlusion_) {
                        ambient_occlusion_->Encode(frame, *draw, slot, ambientIndex++);
                    }
                    TransitionDepth(slot.commands_, depth, false);
                }
                auto sceneInputs = shadows;
                const bool measureCapture =
                    draw->transmission_start_ && timeGlass &&
                    transmissionIndex == profile->transmission_capture_index_;
                if (draw->transmission_start_) {
                    if (measureCapture) {
                        // Keep preceding work outside the backdrop copy and mip-chain interval.
                        vkCmdResetQueryPool(
                            slot.commands_, timing_pool_, slot.timing_query_ + 2, 4);
                        vkCmdWriteTimestamp(
                            slot.commands_,
                            VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                            timing_pool_,
                            slot.timing_query_ + 2);
                    }
                    const auto& capture = *slot.transmissions_[transmissionIndex++];
                    if (draw->HasUniformTransmissionBackdrop()) {
                        // This independent texel can be published before beginning the View.
                        capture.Fill(slot.commands_, Premultiply(draw->clear_color_));
                        if (measureCapture) {
                            vkCmdWriteTimestamp(
                                slot.commands_,
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                timing_pool_,
                                slot.timing_query_ + 3);
                        }
                    } else if (frame.SamplesResolvedTransmission(*draw)) {
                        if (measureCapture) {
                            // There is no color copy. Mark the start of in-place filtering.
                            vkCmdWriteTimestamp(
                                slot.commands_,
                                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                timing_pool_,
                                slot.timing_query_ + 3);
                        }
                        const auto source = *draw->transmission_source_;
                        transition(source, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                        capture.FilterResolved(slot.commands_);
                        // In-place filtering publishes all levels, including the raster base.
                        slot.layouts_[source] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    } else {
                        const auto source = draw->transmission_source_.value_or(draw->target_);
                        transition(source, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
                        capture.Capture(
                            slot.commands_,
                            slot.targets_[source]->color_,
                            draw->clip_,
                            measureCapture ? timing_pool_ : VK_NULL_HANDLE,
                            slot.timing_query_ + 3);
                        if (!singleRaster) {
                            // Resume with the original depth and color after the copied backdrop.
                            transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                        }
                    }
                    if (measureCapture) {
                        vkCmdWriteTimestamp(slot.commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                            timing_pool_, slot.timing_query_ + 4);
                    }
                    if (!sceneInputs) {
                        sceneInputs = capture.Descriptor();
                    }
                }
                if (!draw->screen_lighting_ ||
                    draw->screen_lighting_->opaque_end_ < draw->first_ + draw->count_) {
                    const bool restricted = measureCapture && profile->transmission_single_pixel_;
                    if (singleRaster) {
                        // Clear and rasterize together. Unresolved color and depth can stay in
                        // this render pass instead of being stored and reloaded for glass.
                        transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                    }
                    const auto phase =
                        singleRaster
                            ? (restricted ? Phase::ALL_SINGLE_PIXEL : Phase::ALL)
                            : (restricted ? Phase::TRANSMISSION_SINGLE_PIXEL : Phase::TRANSMISSION);
                    scene_pipeline_->Draw(frame, *draw, slot, phase, sceneInputs);
                }
                if (measureCapture) {
                    vkCmdWriteTimestamp(slot.commands_, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                        timing_pool_, slot.timing_query_ + 5);
                    timed |= 1u << 2;
                }
            } else {
                const bool measure = startInterval(8);
                transition(draw->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
                const auto phase =
                    measure && profile->scene_single_pixel_ ? Phase::ALL_SINGLE_PIXEL : Phase::ALL;
                scene_pipeline_->Draw(frame, *draw, slot, phase, shadows);
                const auto& target = *slot.targets_[draw->target_];
                if (target.canvas_average_) {
                    /*
                     * Only the sample image changes layout. The single-sample
                     * destination remains writable until the next graph pass.
                     */
                    ColorLayout(slot.commands_, target.CanvasSamples(),
                                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                    canvas_resolve_->DrawCanvasResolve(slot.commands_, target, target.canvas_samples_);
                }
                if (measure) {
                    endInterval(8);
                }
            }
            // Later views can reuse these targets, so return their depth to the writable layout.
            for (const auto target : sampledDepth) {
                TransitionDepth(slot.commands_, slot.targets_[target]->Depth().image_, false);
            }
        } else if (const auto* occlusion = std::get_if<OcclusionPass>(&pass)) {
            transition(occlusion->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(occlusion->depth_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if (occlusion->normals_) {
                transition(*occlusion->normals_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            if (occlusion->selection_) {
                transition(*occlusion->selection_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(occlusion->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            /*
             * Externally supplied device depth is already a sampled color texture.
             */
            const auto depth = occlusion->external_depth_ ? VK_NULL_HANDLE
                : slot.targets_[occlusion->depth_]->Depth().image_;
            if (depth) {
                TransitionDepth(slot.commands_, depth, true);
            }
            occlusion_->DrawWithControls(slot.commands_, *slot.targets_[occlusion->target_], occlusion->controls_,
                                    slot.occlusion_[occlusionIndex++]);
            if (depth) {
                TransitionDepth(slot.commands_, depth, false);
            }
        } else if (const auto* grid = std::get_if<CoordinatePass>(&pass)) {
            /*
             * Restore the retained depth layout after sampling so a later
             * compose-only frame can consume this View without another paint.
             */
            transition(grid->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(grid->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const auto depth = slot.targets_[grid->depth_]->Depth().image_;
            TransitionDepth(slot.commands_, depth, true);
            coordinate_->DrawWithControls(
                slot.commands_, *slot.targets_[grid->target_], grid->controls_,
                slot.coordinates_[coordinateIndex++]);
            TransitionDepth(slot.commands_, depth, false);
        } else if (const auto* bokeh = std::get_if<BokehPass>(&pass)) {
            transition(bokeh->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(bokeh->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const auto depth = slot.targets_[bokeh->depth_]->Depth().image_;
            TransitionDepth(slot.commands_, depth, true);
            bokeh_->DrawBokeh(
                slot.commands_, *slot.targets_[bokeh->target_], *bokeh, slot.bokeh_[bokehIndex++]);
            // Compose-only frames borrow the same attachment. Publish depth in one known layout.
            TransitionDepth(slot.commands_, depth, false);
        } else if (const auto* outline = std::get_if<OutlinePass>(&pass)) {
            const bool mask = outline->stage_ == OutlinePass::Stage::MASK;
            const auto pipeline = OutlinePipelineIndex(outline->stage_);
            // The Sobel shader reads only the mask. Its other bindings alias that image.
            const auto inputs = outline->stage_ == OutlinePass::Stage::SOBEL
                                    ? 1u : outline->inputs_.size();
            for (unsigned binding = 0; binding < inputs; ++binding) {
                const auto index = outline->inputs_[binding];
                if (mask && binding < 2) {
                    TransitionDepth(slot.commands_, slot.targets_[index]->Depth().image_, true);
                } else {
                    transition(index, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                }
            }
            transition(outline->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            outline_[pipeline]->DrawWithControls(
                slot.commands_, *slot.targets_[outline->target_], outline->controls_,
                slot.outlines_[pipeline][outlineIndices[pipeline]++]);
            if (mask) {
                // Restore both attachments for the next scene that reuses these scratch slots.
                for (unsigned binding = 0; binding < 2; ++binding) {
                    const auto depth = slot.targets_[outline->inputs_[binding]]->Depth().image_;
                    TransitionDepth(slot.commands_, depth, false);
                }
            }
        } else if (const auto* pixel = std::get_if<RenderPixelatedPass>(&pass)) {
            transition(pixel->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(pixel->normals_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(pixel->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const auto depth = slot.targets_[pixel->source_]->Depth().image_;
            TransitionDepth(slot.commands_, depth, true);
            pixelated_->DrawWithControls(
                slot.commands_, *slot.targets_[pixel->target_], pixel->controls_,
                slot.pixelated_[pixelatedIndex++]);
            TransitionDepth(slot.commands_, depth, false);
        } else if (const auto* lut = std::get_if<LutPass>(&pass)) {
            transition(lut->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(lut->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            lut_->DrawLut(
                slot.commands_, *slot.targets_[lut->target_], *lut, slot.lookups_[lutIndex++]);
        } else if (const auto* mix = std::get_if<TransitionPass>(&pass)) {
            transition(mix->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(mix->to_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if (mix->coverage_) {
                transition(*mix->coverage_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(mix->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            transition_->DrawWithControls(
                slot.commands_, *slot.targets_[mix->target_], mix->controls_,
                slot.transitions_[transitionIndex++]);
        } else if (const auto* atlas = std::get_if<HalftoneAtlasPass>(&pass)) {
            transition(atlas->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(atlas->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            halftone_atlas_->DrawWithControls(
                slot.commands_, *slot.targets_[atlas->target_], atlas->controls_,
                slot.halftone_atlases_[halftoneAtlasIndex++]);
        } else if (const auto* halftone = std::get_if<HalftonePass>(&pass)) {
            transition(halftone->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if (halftone->atlas_) {
                // Publish the atlas attachment writes before the resolve fetches its bytes.
                transition(*halftone->atlas_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(halftone->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            halftone_->DrawWithControls(
                slot.commands_, *slot.targets_[halftone->target_], halftone->controls_,
                slot.halftones_[halftoneIndex++]);
        } else if (const auto* smaa = std::get_if<SmaaWeightsPass>(&pass)) {
            transition(smaa->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(smaa->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            smaa_weights_->DrawSmaaWeights(
                slot.commands_, *slot.targets_[smaa->target_], slot.smaa_weights_[smaaIndex++]);
        } else if (const auto* bloom = std::get_if<UnrealBloomCompositePass>(&pass)) {
            for (const auto level : bloom->levels_) {
                transition(level, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(bloom->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            unreal_bloom_->DrawUnrealBloom(
                slot.commands_, *slot.targets_[bloom->target_], *bloom,
                slot.unreal_bloom_[unrealBloomIndex++]);
        } else if (const auto* shader = std::get_if<ShaderPass>(&pass)) {
            transition(shader->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(shader->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const auto controls = shader->Controls(frame.targets_[shader->source_].size_);
            slot.shader_pipelines_[shaderIndex]->DrawWithControls(
                slot.commands_,
                *slot.targets_[shader->target_],
                controls,
                slot.shader_sets_[shaderIndex]);
            ++shaderIndex;
        } else if (const auto* effect = std::get_if<PostProcessPass>(&pass)) {
            transition(effect->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            if (effect->overlay_) {
                // The final bloom blend samples the completed halo. Afterimage reads its history.
                transition(*effect->overlay_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(effect->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            const auto  extent = frame.targets_[effect->source_].size_;
            const auto& target = *slot.targets_[effect->target_];
            if (effect->effect_.kind_ == PostEffect::FXAA) {
                fxaa_->DrawFxaa(slot.commands_, target, extent, slot.effects_[effectIndex++]);
            } else {
                color_effects_->DrawColorEffect(
                    slot.commands_,
                    target,
                    *effect,
                    extent,
                    slot.color_effects_[colorEffectIndex++]);
            }
        } else if (const auto* conversion = std::get_if<OutputPass>(&pass)) {
            const bool measure = startInterval(10);
            transition(conversion->source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            transition(conversion->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            output_->DrawOutput(
                slot.commands_,
                *slot.targets_[conversion->target_],
                *conversion,
                slot.outputs_[outputIndex++]);
            if (measure) {
                endInterval(10);
            }
        } else if (const auto* depth = std::get_if<DepthPreviewPass>(&pass)) {
            const auto& target = *slot.targets_[depth->target_];
            TransitionDepth(slot.commands_, target.Depth().image_, true);
            transition(depth->target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            depth_preview_->DrawDepth(slot.commands_, target, *depth, slot.depths_[depthIndex++]);
            TransitionDepth(slot.commands_, target.Depth().image_, false);
        } else {
            const auto& composite = std::get<CompositePass>(pass);
            const auto count = frame.CompositeCount(step);
            /*
             * Complete all source barriers before beginning the shared render
             * pass. The blend equation selects a separate descriptor sequence.
             */
            for (std::size_t i = 0; i < count; ++i) {
                const auto& layer = std::get<CompositePass>(frame.passes_[step + i]);
                transition(layer.source_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
            transition(composite.target_, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            auto& pipeline = composite.accumulate_ ? accumulator_ : compositor_;
            auto& cursor = composite.accumulate_ ? sampleIndex : compositeIndex;
            const auto& sets = composite.accumulate_ ? slot.samples_ : slot.composites_;
            pipeline->DrawLayers(slot.commands_, frame, step, *slot.targets_[composite.target_],
                                 std::span{sets}.subspan(cursor, count));
            cursor += count;
            step += count - 1;
        }
    }
    // Return every retained color image to its documented layout for a later compose-only
    // submission. The transfer caller returns the final image after its last read.
    for (unsigned target = 1; target < frame.targets_.size(); ++target) {
        if (frame.targets_[target].image_ && (!transferOutput || target != frame.output_target_)) {
            transition(target, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
    }
    if (transferOutput) {
        transition(frame.output_target_, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    return timed;
}

#if defined(NXR_HAS_SKIA)

/**
 * @brief Submit GPU Skia draws on the same queue ahead of the compositor commands.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param slot Per-frame resource slot used for command recording.
 */
void VulkanDevice::DrawSkiaLayers(const Frame& frame, const VulkanFrameSlot& slot) {
    if (frame.skia_.empty()) {
        return;
    }
    if (!skia_) {
        skia_ = CreateVulkanSkiaContext(context_);
    }
    try {
        for (const auto& pass : frame.skia_) {
            PaintVulkanSkia(
                *skia_, context_, *slot.targets_[pass.target_], pass, slot.layouts_[pass.target_]);
        }
    } catch (...) {
        skia_->flushAndSubmit(GrSyncCpu::kYes);
        throw;
    }
    if (!skia_->submit()) {
        throw std::runtime_error("Submitting Skia Vulkan layers failed");
    }
}
#endif

/**
 * @brief Wait for offscreen work or acquire an idle window command buffer.
 * @param slot Per-frame resource slot used for command recording.
 * @param wait Dependency or semaphore to wait on before submission.
 * @return True when the frame slot can safely record a new submission.
 */
bool VulkanDevice::CanBegin(VulkanFrameSlot& slot, bool wait) const {
    // A wait or poll may already have retired the last submission, including during timing.
    if (!slot.pending_) {
        return true;
    }
    if (wait) {
        CheckVulkan(
            vkWaitForFences(context_.device_, 1, &slot.complete_, VK_TRUE, UINT64_MAX),
            "Waiting for Vulkan frame");
    } else {
        const auto status = vkGetFenceStatus(context_.device_, slot.complete_);
        if (status == VK_NOT_READY) {
            return false;
        }
        CheckVulkan(status, "Checking Vulkan frame fence");
    }
    slot.pending_ = false;
    if (slot.textures_) {
        slot.textures_->RetireUploads();
    }
    slot.retired_forward_pipelines_.clear();
    slot.host_texture_owner_.reset();
    return true;
}

/**
 * @brief Reset an idle command buffer and put it into one-time recording mode.
 * @param slot Per-frame resource slot used for command recording.
 */
void VulkanDevice::Begin(const VulkanFrameSlot& slot) const {
    if (slot.shadows_) {
        // This slot's last submitted writes are fenced. A failed recording may have an
        // unpublished atlas candidate that the reset below is about to discard.
        slot.shadows_->DiscardUnsubmittedDepth();
    }
    if (slot.volumes_) {
        slot.volumes_->Begin();
    }
    CheckVulkan(vkResetCommandBuffer(slot.commands_, 0), "Resetting Vulkan frame commands");
    constexpr VkCommandBufferBeginInfo begin{
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    CheckVulkan(vkBeginCommandBuffer(slot.commands_, &begin), "Beginning Vulkan frame");
}

/**
 * @brief Submit recorded work with optional swapchain acquire and presentation signals.
 * @param slot Per-frame resource slot used for command recording.
 * @param signal Completion dependency or semaphore to signal after submission.
 */
void VulkanDevice::Submit(VulkanFrameSlot& slot, VkSemaphore signal, const void* sync) {
    CheckVulkan(vkEndCommandBuffer(slot.commands_), "Ending Vulkan frame");
    CheckVulkan(
        vkResetFences(context_.device_, 1, &slot.complete_), "Resetting Vulkan frame fence");
    const VkSubmitInfo submission{
        .sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext                = sync,
        .waitSemaphoreCount   = signal ? 1u : 0u,
        .pWaitSemaphores      = &slot.acquired_,
        .pWaitDstStageMask    = &swapImageStage,
        .commandBufferCount   = 1,
        .pCommandBuffers      = &slot.commands_,
        .signalSemaphoreCount = signal ? 1u : 0u,
        .pSignalSemaphores    = &signal,
    };
    CheckVulkan(
        vkQueueSubmit(context_.graphics_queue_, 1, &submission, slot.complete_),
        "Submitting Vulkan frame");
    // A rejected submit leaves no fence waiter, even if it already reset the native fence.
    slot.pending_ = true;
    if (slot.volumes_) {
        slot.volumes_->Commit();
    }
    if (slot.shadows_) {
        slot.shadows_->CommitDepth();
    }
    TrimForwardPipelines();
}

/**
 * @brief Drop reusable entries after submission while retaining their native GPU references.
 */
void VulkanDevice::TrimForwardPipelines() noexcept {
    const auto                     resident   = ForwardPipelineCacheSize();
    const bool                     overBudget = resident > forward_pipeline_capacity_;
    const auto                     slots      = FrameSlots();
    std::array<bool, slots.size()> pending{};

    // Avoid checking fences on the warm path where no eviction batch needs collection.
    for (std::size_t index = 0; index < slots.size(); ++index) {
        auto& slot = *slots[index];
        if (overBudget || !slot.retired_forward_pipelines_.empty()) {
            pending[index] =
                slot.pending_ && vkGetFenceStatus(context_.device_, slot.complete_) != VK_SUCCESS;
            if (!pending[index]) {
                slot.retired_forward_pipelines_.clear();
            }
        }
    }
    if (!overBudget) {
        return;
    }

    try {
        auto retired = std::make_shared<VulkanRetiredForwardPipelines>(context_.device_);
        retired->handles_.reserve(resident - forward_pipeline_capacity_);
        // Reserve all owners before moving a handle. A host allocation failure can safely defer
        // trimming to the next submission, with every handle still in its original cache.
        for (std::size_t index = 0; index < slots.size(); ++index) {
            if (pending[index]) {
                auto& batches = slots[index]->retired_forward_pipelines_;
                batches.reserve(batches.size() + 1);
            }
        }
        scene_pipeline_->TrimForwardPipelines(forward_pipeline_capacity_, retired->handles_);
        if (retired->handles_.empty()) {
            return;
        }
        // Share one batch across active fences. The final completed reader destroys its handles.
        for (std::size_t index = 0; index < slots.size(); ++index) {
            if (pending[index]) {
                slots[index]->retired_forward_pipelines_.push_back(retired);
            }
        }
    } catch (const std::bad_alloc&) {
        // Queue submission already succeeded. Keep the cache intact and retry eviction later.
    }
}

/**
 * @brief Release synchronization names and images owned by the prior swapchain.
 */
void VulkanDevice::DestroySwapchain() noexcept {
    for (const auto semaphore : display_ready_) {
        vkDestroySemaphore(context_.device_, semaphore, nullptr);
    }
    display_ready_.clear();
    swap_images_.clear();

    /*
     * Offscreen and borrowed devices may not even enable the swapchain extension.
     */
    if (swapchain_) {
        vkDestroySwapchainKHR(context_.device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

/**
 * @brief Create a FIFO swapchain for the latest nonempty host framebuffer extent.
 * @return Vulkan status, including VK_NOT_READY while the native and requested extents differ.
 */
VkResult VulkanDevice::RecreateSwapchain() {
    if (!surface_ || requested_.width_ <= 0 || requested_.height_ <= 0) {
        return VK_NOT_READY;
    }
#if defined(_WIN32)
    if (composition_) {
        for (auto& slot : window_slots_) {
            if (!CanBegin(slot, false)) {
                return VK_NOT_READY;
            }
        }
        composition_->Resize(requested_);
        presented_ = requested_;
        swapchain_dirty_ = false;
        return VK_SUCCESS;
    }
#endif
    VkSurfaceCapabilitiesKHR caps{};
    auto result = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(context_.physical_, surface_, &caps);
    if (result != VK_SUCCESS) {
        return result;
    }
    auto extent = caps.currentExtent;
    // A variable extent is chosen by the client. Clamp the request to what the native surface can
    // allocate.
    if (extent.width == std::numeric_limits<uint32_t>::max()) {
        extent.width = std::clamp(
            static_cast<uint32_t>(requested_.width_),
            caps.minImageExtent.width,
            caps.maxImageExtent.width);
        extent.height = std::clamp(
            static_cast<uint32_t>(requested_.height_),
            caps.minImageExtent.height,
            caps.maxImageExtent.height);
    }

    /*
     * The host and WSI can observe a resize on different frames. Keep the old swapchain
     * until a replacement can actually display the requested layout.
     */
#if defined(VK_USE_PLATFORM_ANDROID_KHR)
    /*
     * BufferQueue can publish its new orientation only once a replacement swapchain connects.
     */
    if (!extent.width || !extent.height) {
#else
    if (extent.width != static_cast<uint32_t>(requested_.width_) ||
        extent.height != static_cast<uint32_t>(requested_.height_)) {
#endif
        return VK_NOT_READY;
    }
    if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
        throw std::runtime_error("The Vulkan surface does not support transfer writes");
    }
    uint32_t formatCount = 0;
    result =
        vkGetPhysicalDeviceSurfaceFormatsKHR(context_.physical_, surface_, &formatCount, nullptr);
    if (result != VK_SUCCESS) {
        return result;
    }
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    result = vkGetPhysicalDeviceSurfaceFormatsKHR(
        context_.physical_, surface_, &formatCount, formats.data());
    if (result != VK_SUCCESS) {
        return result;
    }
    formats.resize(formatCount);
    const auto choice = std::ranges::find_if(formats, [](const auto& format) {
        return (format.format == rgbaFormat || format.format == VK_FORMAT_B8G8R8A8_UNORM ||
                format.format == VK_FORMAT_UNDEFINED) &&
               format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    });
    if (choice == formats.end()) {
        throw std::runtime_error("No linear-unorm Vulkan presentation format is available");
    }
    const auto           imageCount = std::max(2u, caps.minImageCount);
    const auto           limit      = caps.maxImageCount ? caps.maxImageCount : imageCount;
    constexpr std::array alphaModes{
        VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
        VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
        VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
        VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,
    };
    const auto alpha = std::ranges::find_if(alphaModes, [&](auto mode) {
        if (compositor_alpha_ && mode != VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR &&
            (mode != VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR || !allow_inherited_alpha_)) {
            return false;
        }
        return (caps.supportedCompositeAlpha & mode) != 0;
    });
    if (alpha == alphaModes.end()) {
        throw std::runtime_error("No Vulkan presentation alpha mode is available");
    }
#if defined(VK_USE_PLATFORM_ANDROID_KHR)
    // The composited image is already sized in the host window's orientation. Identity tells
    // Android that we did not pre-rotate the buffer when the display turns.
    constexpr auto preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
#else
    const auto preTransform = caps.currentTransform;
#endif
    /*
     * The first attach has no display submissions to drain.
     */
    if (swapchain_) {
        CheckVulkan(
            vkQueueWaitIdle(context_.graphics_queue_), "Completing old Vulkan swapchain work");
        DestroySwapchain();
    }
    const VkSwapchainCreateInfoKHR info{
        .sType            = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface          = surface_,
        .minImageCount    = std::min(imageCount, limit),
        .imageFormat      = choice->format == VK_FORMAT_UNDEFINED ? rgbaFormat : choice->format,
        .imageColorSpace  = choice->colorSpace,
        .imageExtent      = extent,
        .imageArrayLayers = 1,
        .imageUsage       = VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .preTransform     = preTransform,
        .compositeAlpha   = *alpha,
        .presentMode      = VK_PRESENT_MODE_FIFO_KHR,
        .clipped          = VK_TRUE,
    };
    try {
        result = vkCreateSwapchainKHR(context_.device_, &info, nullptr, &swapchain_);
        if (result != VK_SUCCESS) {
            return result;
        }
        uint32_t count = 0;
        CheckVulkan(
            vkGetSwapchainImagesKHR(context_.device_, swapchain_, &count, nullptr),
            "Counting Vulkan presentation images");
        swap_images_.resize(count);
        CheckVulkan(
            vkGetSwapchainImagesKHR(context_.device_, swapchain_, &count, swap_images_.data()),
            "Obtaining Vulkan presentation images");
        display_ready_.resize(count);
        constexpr VkSemaphoreCreateInfo semaphore{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        // Presentation semaphores follow swapchain images. A frame fence alone does not prove the
        // display has consumed a semaphore.
        for (auto& ready : display_ready_) {
            CheckVulkan(
                vkCreateSemaphore(context_.device_, &semaphore, nullptr, &ready),
                "Creating Vulkan presentation semaphore");
        }
    } catch (...) {
        DestroySwapchain();
        throw;
    }
    presented_       = {static_cast<int>(extent.width), static_cast<int>(extent.height)};
    swapchain_dirty_ = false;
    return VK_SUCCESS;
}

/**
 * @brief Enqueue frame work and submit exactly one image to the host surface.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @return Whether the frame was rendered or could not be submitted.
 */
PresentResult VulkanDevice::Present(const Frame& frame) {
#if defined(_WIN32)
    if (composition_ && !composition_->Alive()) {
        return {FrameStatus::SURFACE_LOST};
    }
#endif
    const auto* clear = ClearOnly(frame);
    if (swapchain_dirty_) {
        const auto result = RecreateSwapchain();
        if (result == VK_ERROR_SURFACE_LOST_KHR) {
            return {FrameStatus::SURFACE_LOST};
        }

        /*
         * Another native resize can invalidate the extent or the format list mid-query.
         */
        if (result == VK_NOT_READY || result == VK_ERROR_OUT_OF_DATE_KHR ||
            result == VK_INCOMPLETE) {
            return {FrameStatus::SKIPPED};
        }
        CheckVulkan(result, "Preparing Vulkan window swapchain");
    }
    if (frame.OutputSize() != presented_) {
        swapchain_dirty_ = true;
        return {FrameStatus::SKIPPED};
    }
    auto& slot = window_slots_[next_];
    if (!CanBegin(slot, false)) {
        return {FrameStatus::SKIPPED};
    }
    CollectGpuTiming();
    const bool draws = !clear;
    if (draws) {
        PrepareScene(frame, slot);
    }
#if defined(NXR_HAS_SKIA)
    DrawSkiaLayers(frame, slot);
#endif
    uint32_t   index    = 0;
    const auto acquired =
#if defined(_WIN32)
        composition_ ? VK_SUCCESS :
#endif
        vkAcquireNextImageKHR(context_.device_, swapchain_, 0, slot.acquired_, VK_NULL_HANDLE, &index);
    if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR && !frame.skia_.empty()) {
        // Fence the queued Skia writes even when presentation fails to acquire its target.
        Begin(slot);
        Submit(slot);
    }
    if (acquired == VK_ERROR_SURFACE_LOST_KHR) {
        return {FrameStatus::SURFACE_LOST, !frame.skia_.empty()};
    }
    if (acquired == VK_NOT_READY || acquired == VK_TIMEOUT ||
        acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchain_dirty_ = acquired == VK_ERROR_OUT_OF_DATE_KHR;
        return {FrameStatus::SKIPPED, !frame.skia_.empty()};
    }
    if (acquired != VK_SUBOPTIMAL_KHR) {
        CheckVulkan(acquired, "Acquiring Vulkan presentation image");
    }

    Begin(slot);
    BeginGpuTiming(slot);
    if (draws) {
        EncodeScene(frame, slot, true);
    }
    VkImage image{};
#if defined(_WIN32)
    if (composition_) {
        image = composition_->BeginCopy(slot.commands_);
    } else
#endif
    {
        image = swap_images_[index];
        // Chain the first layout transition to the swapchain acquire wait.
        ColorLayout(slot.commands_, image, VK_IMAGE_LAYOUT_UNDEFINED,
                    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, swapImageStage);
    }
    if (draws) {
        const auto source = slot.targets_[frame.output_target_]->color_.image_;
        const VkOffset3D  end{presented_.width_, presented_.height_, 1};
        const VkImageBlit region{
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .srcOffsets     = {{}, end},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstOffsets     = {{}, end},
        };
        vkCmdBlitImage(
            slot.commands_,
            source,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &region,
            VK_FILTER_NEAREST);
        FinishOutputTransfer(slot.commands_, frame, source);
    } else {
        ClearTarget(slot.commands_, image, clear->color_);
    }
#if defined(_WIN32)
    if (composition_) {
        composition_->EndCopy(slot.commands_);
        EndGpuTiming(slot);
        Submit(slot, VK_NULL_HANDLE, composition_->Submission());
    } else
#endif
    {
        ColorLayout(slot.commands_, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                    VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        EndGpuTiming(slot);
        Submit(slot, display_ready_[index]);
    }
    if (draws && slot.textures_) {
        texture_cache_->CommitUploads(*slot.textures_);
    }
    next_ = (next_ + 1) % window_slots_.size();
#if defined(_WIN32)
    if (composition_) {
        composition_->Present();
        PublishGpuTiming(slot, true);
        return {FrameStatus::RENDERED};
    }
#endif
    const VkPresentInfoKHR show{
        .sType              = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores    = &display_ready_[index],
        .swapchainCount     = 1,
        .pSwapchains        = &swapchain_,
        .pImageIndices      = &index,
    };
    const auto result = vkQueuePresentKHR(context_.graphics_queue_, &show);
    PublishGpuTiming(slot, result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR);
    // Android may report suboptimal on every present while the system owns display rotation.
    // Its host Resize callback and OUT_OF_DATE still invalidate buffers that need replacement.
    swapchain_dirty_ = result == VK_ERROR_OUT_OF_DATE_KHR;
#if !defined(VK_USE_PLATFORM_ANDROID_KHR)
    swapchain_dirty_ =
        swapchain_dirty_ || acquired == VK_SUBOPTIMAL_KHR || result == VK_SUBOPTIMAL_KHR;
#endif
    if (result == VK_ERROR_SURFACE_LOST_KHR) {
        return {FrameStatus::SURFACE_LOST, draws || !frame.skia_.empty()};
    }
    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        // Presentation rejected the image after offscreen passes were already submitted.
        return {FrameStatus::SKIPPED, draws || !frame.skia_.empty()};
    }
    if (result != VK_SUBOPTIMAL_KHR) {
        CheckVulkan(result, "Presenting Vulkan frame");
    }
    return {FrameStatus::RENDERED};
}

/**
 * @brief Paint retained images on the graphics queue without accessing the swapchain.
 * @param frame Recorded frame and the resources referenced by its passes.
 */
void VulkanDevice::Update(const Frame& frame) {
    /*
     * No paint implies no layout transition. Keep the next update slot free
     * for a real writer, even when the previous frame is still in flight.
     */
    if (frame.passes_.empty() && frame.skia_.empty()) {
        return;
    }
    // Consecutive View updates share the graphics queue, but each keeps independent resources.
    // Paints on retained targets remain ordered with later updates, readback and presentation.
    SubmitOffscreen(frame, update_slots_[next_update_], false);
    next_update_ = (next_update_ + 1) % update_slots_.size();
}

/**
 * @brief Publish resolved color and its sampling layout on the host's graphics queue.
 * @param frame Recorded View and composition passes.
 * @param target Host image and whether it was already in its sampling layout.
 */
void VulkanDevice::RenderToTexture(const Frame& frame, const HostTexture& target) {
#if VK_USE_64_BIT_PTR_DEFINES
    const auto image = reinterpret_cast<VkImage>(target.handle_);
#else
    const auto image = static_cast<VkImage>(target.handle_);
#endif
    const auto* clear = ClearOnly(frame);
    SetupCommands();
    auto& slot = update_slots_[next_update_];

    /*
     * Wait only when all available producer slots still contain in-flight work.
     */
    static_cast<void>(CanBegin(slot, true));
    CollectGpuTiming();
    if (!clear) {
        PrepareScene(frame, slot);
#if defined(NXR_HAS_SKIA)
        DrawSkiaLayers(frame, slot);
#endif
    }

    Begin(slot);
    BeginGpuTiming(slot);

    /*
     * The entire destination is overwritten. Discarding its old layout is valid on both the
     * first and later frames, but earlier sampling and writes must still finish on this queue.
     */
    const auto previous =
        target.sampleable_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    ColorLayout(
        slot.commands_,
        image,
        previous,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
        VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT);
    if (clear) {
        ClearTarget(slot.commands_, image, clear->color_);
    } else {
        EncodeScene(frame, slot, true);
        const auto        source = slot.targets_[frame.output_target_]->color_.image_;
        const VkImageCopy region{
            .srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
            .extent         = {uint32_t(target.size_.width_), uint32_t(target.size_.height_), 1},
        };
        vkCmdCopyImage(
            slot.commands_,
            source,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            1,
            &region);
        FinishOutputTransfer(slot.commands_, frame, source);
    }
    ColorLayout(
        slot.commands_,
        image,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    EndGpuTiming(slot);
    Submit(slot);
    slot.host_texture_owner_ = target.lifetime_;
    next_update_ = (next_update_ + 1) % update_slots_.size();
    PublishGpuTiming(slot, false);
    if (!clear && slot.textures_) {
        texture_cache_->CommitUploads(*slot.textures_);
    }
}

/**
 * @brief Submit and wait on the offscreen slot's own fence.
 * @param frame Recorded passes including the final color output.
 * @param profile Optional host timings for the completed submission.
 */
void VulkanDevice::RenderOffscreenAndWait(
    const Frame& frame, OffscreenCompletionProfile* profile) {
    /*
     * An unchanged retained image is already in sampling layout. Retire the
     * possible writers without submitting an empty command buffer. A window
     * present or external transfer still consumes the image on every request.
     */
    if (frame.passes_.empty() && frame.skia_.empty() && frame.HasRetainedOutput() &&
        frame.targets_[frame.output_target_].initialized_ &&
        retained_targets_.contains(frame.targets_[frame.output_target_].image_)) {
        const auto wait = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
        for (auto* slot : FrameSlots()) {
            static_cast<void>(CanBegin(*slot, true));
        }
        if (profile) {
            *profile = {};
            profile->wait_ms_ = ReadbackProfile::Elapsed(wait);
        }
        return;
    }
    SubmitOffscreen(frame, readback_slot_, true, profile);
    const auto wait = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
    static_cast<void>(CanBegin(readback_slot_, true));
    if (profile) {
        profile->wait_ms_ = ReadbackProfile::Elapsed(wait);
        profile->gpu_render_ms_ = ReadGpuTiming(readback_slot_);
    }
}

/**
 * @brief Encode offscreen work using the same attachments and queue as readback.
 * @param frame Recorded passes and attachment references.
 * @param slot Resources whose previous readers must retire before recording the new submission.
 * @param finalOutput Whether the frame writes the final color attachment.
 * @param profile Optional host timings for a completion benchmark.
 */
void VulkanDevice::SubmitOffscreen(
    const Frame&                frame,
    VulkanFrameSlot&            slot,
    bool                        finalOutput,
    OffscreenCompletionProfile* profile) {
    auto phase = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
    ValidateFrame(frame);
    SetupCommands();
    static_cast<void>(CanBegin(slot, true));
    CollectGpuTiming();
    PrepareScene(frame, slot, finalOutput);
#if defined(NXR_HAS_SKIA)
    DrawSkiaLayers(frame, slot);
#endif
    if (profile) {
        profile->prepare_ms_ = OffscreenCompletionProfile::Lap(phase);
    }
    Begin(slot);
    // Leave ordinary completion measurements uninstrumented. An explicit profile can request
    // the same query pair without scheduling a transfer or publishing a presentation timing.
    const bool measure = !finalOutput || profile;
    if (measure) {
        BeginGpuTiming(slot);
    }
    // The finished color has no transfer consumer on either offscreen submission path.
    EncodeScene(frame, slot, false);
    if (measure) {
        EndGpuTiming(slot);
    }
    if (profile) {
        profile->encode_ms_ = OffscreenCompletionProfile::Lap(phase);
    }
    Submit(slot);
    if (profile) {
        profile->submit_ms_ = ReadbackProfile::Elapsed(phase);
    }
    if (!finalOutput) {
        PublishGpuTiming(slot, false);
    }
    if (slot.textures_) {
        texture_cache_->CommitUploads(*slot.textures_);
    }
}

/**
 * @brief Return top-down RGBA bytes copied from a native Vulkan image.
 * @param frame Recorded frame and the resources referenced by its passes.
 * @param profile Optional timings with the final buffer copy outside the render timestamps.
 * @return Owning image containing the requested pixels.
 */
Image VulkanDevice::Readback(const Frame& frame, ReadbackProfile* profile) {
    const auto start = profile ? ReadbackProfile::Clock::now() : ReadbackProfile::Clock::time_point{};
    const auto* clear = ClearOnly(frame);
    SetupCommands();
    static_cast<void>(CanBegin(readback_slot_, true));
    CollectGpuTiming();
    const auto size      = frame.OutputSize();
    const auto byteCount = static_cast<std::size_t>(size.width_) * size.height_ * 4;
    const bool draws     = !clear;
    if (draws) {
        PrepareScene(frame, readback_slot_);
    } else if (!readback_image_ || readback_image_->size_ != size) {
        readback_image_ = std::make_unique<VulkanImage>(
            context_,
            size,
            rgbaFormat,
            VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
    }
    if (!readback_bytes_ || readback_bytes_->Bytes().size() < byteCount) {
        readback_bytes_ =
            std::make_unique<VulkanBuffer>(context_, byteCount, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    }
#if defined(NXR_HAS_SKIA)
    DrawSkiaLayers(frame, readback_slot_);
#endif
    Begin(readback_slot_);
    if (profile) {
        BeginGpuTiming(readback_slot_);
    }
    const auto commands = readback_slot_.commands_;
    const auto image = draws ? readback_slot_.targets_[frame.output_target_]->color_.image_
                             : readback_image_->image_;
    unsigned timedPasses = 0;
    if (draws) {
        timedPasses = EncodeScene(frame, readback_slot_, true, profile);
    } else {
        ColorLayout(
            commands, image, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        ClearTarget(commands, image, clear->color_);
        ColorLayout(
            commands,
            image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    }
    if (profile) {
        EndGpuTiming(readback_slot_);
    }
    const VkBufferImageCopy copy{
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
        .imageExtent = {static_cast<uint32_t>(size.width_), static_cast<uint32_t>(size.height_), 1},
    };
    vkCmdCopyImageToBuffer(
        commands, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback_bytes_->buffer_, 1, &copy);
    FinishOutputTransfer(commands, frame, image);
    const VkMemoryBarrier visible{
        .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_HOST_READ_BIT,
    };
    vkCmdPipelineBarrier(
        commands,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_HOST_BIT,
        0,
        1,
        &visible,
        0,
        nullptr,
        0,
        nullptr);
    const auto submitted = profile ? ReadbackProfile::Clock::now() : start;
    Submit(readback_slot_);
    if (draws && readback_slot_.textures_) {
        texture_cache_->CommitUploads(*readback_slot_.textures_);
    }
    static_cast<void>(CanBegin(readback_slot_, true));
    const auto bytes = readback_bytes_->Bytes().first(byteCount);
    Image result{size, {}};
    if (frame.targets_[frame.output_target_].bottom_up_readback_) {
        /*
         * Copy each row directly from staging. Reversing rows here needs
         * neither another image allocation nor a GPU conversion pass.
         */
        const auto stride = std::size_t(size.width_) * 4;
        result.pixels_.reserve(byteCount);
        for (int y = size.height_; y > 0; --y) {
            const auto row = bytes.subspan((y - 1) * stride, stride);
            result.pixels_.insert(result.pixels_.end(), row.begin(), row.end());
        }
    } else {
        result.pixels_.assign(bytes.begin(), bytes.end());
    }
    if (profile) {
        profile->encode_ms_ = std::chrono::duration<double, std::milli>(submitted - start).count();
        profile->complete_ms_ = ReadbackProfile::Elapsed(submitted);
        profile->gpu_render_ms_ = ReadGpuTiming(readback_slot_);
        const auto readInterval = [&](unsigned offset, unsigned start) -> std::optional<double> {
            return (timedPasses & (1u << start)) ? ReadGpuTiming(readback_slot_, offset) : std::nullopt;
        };
        profile->transmission_copy_ms_ = readInterval(2, 2);
        profile->transmission_mips_ms_ = readInterval(3, 2);
        profile->transmission_draw_ms_ = readInterval(4, 2);
        profile->clear_ms_             = readInterval(6, 6);
        profile->scene_draw_ms_        = readInterval(8, 8);
        profile->output_ms_            = readInterval(10, 10);
    }
    return result;
}

}  // namespace

/**
 * @brief Constructs the Vulkan backend with its owned device resources.
 * @param options Options controlling the requested operation.
 * @return The owned graphics backend device, or null if initialization failed.
 */
std::unique_ptr<Device> MakeVulkanDevice(const IsolatedOptions& options) {
    return std::make_unique<VulkanDevice>(options);
}

}  // namespace XOS::Nerion::Detail
