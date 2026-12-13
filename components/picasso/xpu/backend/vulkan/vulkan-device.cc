/**
 * @file vulkan-device.cc
 * @brief Offscreen Vulkan 1.0 rendering on an owned or host graphics queue.
 */

#include "vulkan-device.h"
#include "../../platform/vulkan-context.h"
#include "pipeline.h"
#include "../../core/filter-plan.h"
#include "../../core/paint-packet.h"
#include "../unsupported-operation.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

namespace {

/**
 * @brief Reuse the same push constant range across successive compute and fragment stages.
 */
constexpr auto kSampleStages =
    vk::ShaderStageFlagBits::eFragment | vk::ShaderStageFlagBits::eCompute;

/**
 * @brief Keep bound allocations alive until their dependent objects have been destroyed.
 */
struct Attachment {
    /**
     * @brief Device-local backing allocation released after the bound image.
     */
    vk::UniqueDeviceMemory memory_;

    /**
     * @brief Single-sample color image retained across submissions.
     */
    vk::UniqueImage image_;

    /**
     * @brief Framebuffer view released before its image.
     */
    vk::UniqueImageView view_;
};

/**
 * @brief Own all private objects while borrowing any host device and queue unchanged.
 */
class VulkanDevice final : public Device {
public:

    /**
     * @brief Create an offscreen graphics stream.
     * @param width Pixel width.
     * @param height Pixel height.
     * @param host Optional Vulkan objects.
     * @param root Owning renderer device for a child, null for an independent canvas.
     * @throws std::runtime_error On initialization failure.
     */
    VulkanDevice(int width, int height, const HostContext& host, VulkanDevice* root = nullptr);

    /**
     * @brief Drain only this canvas's fence before automatic handle destruction.
     */
    ~VulkanDevice() override {
        if (pending_) {
            const VkFence nativeFence = *fence_;
            (void)vkWaitForFences(context_.gpu_, 1, &nativeFence, VK_TRUE, UINT64_MAX);
        }
    }

    /**
     * @brief Identify the native API.
     * @return Resolved backend.
     */
    [[nodiscard]] Backend GetBackend() const noexcept override {
        return Backend::VULKAN;
    }

    /**
     * @brief Query native image and layer sampling.
     * @return True because every device has a private transfer-capable target.
     */
    [[nodiscard]] bool SupportsLayers() const noexcept override {
        return true;
    }

    /**
     * @brief Check the filters implemented by the sampled pipeline.
     * @param effects Complete foreground and backdrop settings.
     * @return True for device blends and filters supported by the active queue family.
     */
    [[nodiscard]] bool SupportsEffects(const LayerEffects& effects) const noexcept override {
        return effects.IsPointwise() ||
               (compute_ && effects.operation_ <= BlendOperator::HSL_LUMINOSITY);
    }

    /**
     * @brief Create an isolated target on the parent's graphics queue.
     * @param width Target width in pixels.
     * @param height Target height in pixels.
     * @return Child whose device is borrowed from this canvas.
     * @throws std::runtime_error On device or target allocation failure.
     */
    [[nodiscard]] std::unique_ptr<Device> CreateLayer(int width, int height) override {
        HostContext host{
            Backend::VULKAN,
            VkPhysicalDevice(context_.physical_),
            VkDevice(context_.gpu_),
            VkQueue(context_.queue_),
            context_.family_};
        return std::make_unique<VulkanDevice>(width, height, host, &root_);
    }

    /**
     * @brief Queue one aligned image, mask or isolated attachment.
     * @param mesh Clipped coverage strips in device space.
     * @param placements Empty for a single sampled draw.
     * @param clear Optional initial target color.
     * @param replace Full replacements use the dedicated transfer path.
     * @param source Borrowed source retained or copied before return.
     * @return False for a solid batch requiring ordinary expansion.
     * @throws std::runtime_error On storage or submission failure.
     */
    bool SubmitMesh(
        std::span<const Instance>    mesh,
        std::span<const Placement>   placements,
        std::optional<std::uint32_t> clear,
        bool                         replace,
        const PixelSource*           source) override;

    /**
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @param replace Write source pixels directly instead of blending over the target.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear, bool replace)
        override;

    /**
     * @brief Replace every target pixel directly from an input image.
     * @param image Borrowed matching premultiplied ARGB image in top-down row order.
     * @return True after submission, false to request the strip fallback without side effects.
     * @throws std::runtime_error On transfer failure.
     */
    [[nodiscard]] bool Write(const Picasso::Image& image) override;

    /**
     * @brief Synchronize previous submissions.
     * @throws std::runtime_error On device failure.
     */
    void Wait() override;

    /**
     * @brief Copy completed pixels into host memory.
     * @param image Matching top-down destination.
     * @throws std::runtime_error On readback failure.
     */
    void Read(Picasso::Image& image) override;

private:

    /**
     * @brief Encode the shared render pass after all pixel transfers.
     * @param count Number of instance records in the upload prefix.
     * @param clear Clear color or load the previous attachment.
     * @param pipeline Selected strip pipeline.
     * @param plan Optional sampling layout and effect settings.
     * @throws std::runtime_error On submission failure.
     */
    void Draw(
        unsigned                     count,
        std::optional<std::uint32_t> clear,
        vk::Pipeline                 pipeline,
        const SamplePlan*            plan = nullptr);

    /**
     * @brief Reuse one coherent buffer for vertices, pixel uploads and readbacks.
     * @param bytes Required capacity after the preceding submission has completed.
     * @throws std::runtime_error On allocation failure.
     */
    void Reserve(vk::DeviceSize bytes);

    /**
     * @brief Begin a full transfer with tightly packed rows.
     * @return Single color subresource covering the entire target.
     * @throws std::runtime_error On buffer allocation or recording failure.
     */
    [[nodiscard]] vk::BufferImageCopy BeginCopy();

    /**
     * @brief Select compatible backing storage.
     * @param requirements Native allocation constraints.
     * @param properties Required memory flags.
     * @return Exclusive memory allocation.
     * @throws std::runtime_error If no heap matches.
     */
    [[nodiscard]] vk::UniqueDeviceMemory Allocate(
        vk::MemoryRequirements  requirements,
        vk::MemoryPropertyFlags properties);

    /**
     * @brief Allocate coherent host staging memory and bind the buffer.
     * @param buffer Unbound buffer.
     * @return Exclusive backing allocation.
     * @throws std::runtime_error If host-visible memory is unavailable.
     */
    [[nodiscard]] vk::UniqueDeviceMemory Bind(vk::Buffer buffer);

    /**
     * @brief Prepare compatible render passes and framebuffer views.
     * @throws std::runtime_error On unsupported formats.
     */
    void Prepare();

    /**
     * @brief Close the command buffer and track completion with a private fence.
     * @throws std::runtime_error On submission failure.
     */
    void Commit();

    /**
     * @brief Retain native handles until all dependent resources have been destroyed.
     */
    VulkanContext context_;

    /**
     * @brief Root canvas owning shared pipelines, always destroyed after its layer renderers.
     */
    VulkanDevice& root_;

    /**
     * @brief Offscreen color attachment dimensions in pixels.
     */
    vk::Extent2D extent_;

    /**
     * @brief Color image, bound allocation and view retained together until teardown.
     */
    std::shared_ptr<Attachment> image_ = std::make_shared<Attachment>();

    /**
     * @brief Keep the copied child alive until the parent submission retires.
     */
    std::shared_ptr<Attachment> input_;

    /**
     * @brief Compatible load and clear passes share one framebuffer and pipeline.
     */
    vk::UniqueRenderPass load_, clear_;

    /**
     * @brief Framebuffer shared by the compatible load and clear passes.
     */
    vk::UniqueFramebuffer frame_;

    /**
     * @brief Packed storage shared by compute and sampled graphics passes.
     */
    vk::UniqueDescriptorSetLayout bindings_;

    /**
     * @brief Private pool owning the submission's reusable descriptor set.
     */
    vk::UniqueDescriptorPool descriptors_;

    /**
     * @brief Updated only after the preceding use completes.
     */
    vk::DescriptorSet samples_;

    /**
     * @brief Pipeline layout retained until the graphics pipeline is released.
     */
    vk::UniquePipelineLayout layout_;

    /**
     * @brief Source and target sampling with explicit integer composition.
     */
    vk::UniquePipeline sampled_;

    /**
     * @brief Whether the host supplied a queue supporting compute dispatches.
     */
    bool compute_ = false;

    /**
     * @brief Device storage descriptor alignment and range, cached outside drawing.
     */
    vk::DeviceSize alignment_ = 4, range_ = 0;

    /**
     * @brief Lazily created convolution pipeline using the sampled descriptor set.
     */
    vk::UniquePipeline filter_;

    /**
     * @brief Reusable coefficient cache and packed direct-axis tables.
     */
    GaussianWeights       weights_;
    std::vector<unsigned> tables_;

    /**
     * @brief Graphics pipeline compatible with both render passes.
     */
    vk::UniquePipeline pipeline_;

    /**
     * @brief Unblended strips for exact replacement of selected device pixels.
     */
    vk::UniquePipeline replace_;

    /**
     * @brief Coherent reusable upload and its current capacity in bytes.
     */
    vk::UniqueDeviceMemory memory_;

    /**
     * @brief Host-visible vertex and transfer buffer bound to the coherent allocation.
     */
    vk::UniqueBuffer upload_;

    /**
     * @brief Allocated upload capacity in bytes.
     */
    vk::DeviceSize capacity_ = 0;

    /**
     * @brief Private command pool reset only after the preceding submission completes.
     */
    vk::UniqueCommandPool pool_;

    /**
     * @brief Recording handle owned by the private command pool.
     */
    vk::CommandBuffer command_;

    /**
     * @brief Private fence signaling when command and upload storage may be reused.
     */
    vk::UniqueFence fence_;

    /**
     * @brief True while a submitted batch still requires a fence wait.
     */
    bool pending_ = false;
};

/**
 * @brief Choose a matching memory type from the object's bit mask.
 * @param requirements Size and type mask.
 * @param properties Required flags.
 * @return Owned memory.
 * @throws std::runtime_error On allocation failure.
 */
vk::UniqueDeviceMemory VulkanDevice::Allocate(
    vk::MemoryRequirements  requirements,
    vk::MemoryPropertyFlags properties) {
    const auto heaps = context_.physical_.getMemoryProperties();
    for (unsigned i = 0; i < heaps.memoryTypeCount; ++i) {
        if ((requirements.memoryTypeBits & (1u << i)) &&
            (heaps.memoryTypes[i].propertyFlags & properties) == properties) {
            return context_.gpu_.allocateMemoryUnique({requirements.size, i});
        }
    }
    throw std::runtime_error("Missing Vulkan memory type");
}

/**
 * @brief Bind a dedicated coherent allocation to a staging buffer.
 * @param buffer Unbound Vulkan buffer.
 * @return Allocation retained by caller.
 * @throws std::runtime_error On memory failure.
 */
vk::UniqueDeviceMemory VulkanDevice::Bind(vk::Buffer buffer) {
    auto memory = Allocate(
        context_.gpu_.getBufferMemoryRequirements(buffer),
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    context_.gpu_.bindBufferMemory(buffer, *memory, 0);
    return memory;
}

/**
 * @brief Create color targets and compatible clear/load variants.
 * @throws std::runtime_error On allocation or pipeline failure.
 */
void VulkanDevice::Prepare() {
    /*
     * The same color attachment accepts image uploads and exports completed pixels.
     */
    constexpr auto            kFormat = vk::Format::eB8G8R8A8Unorm;
    constexpr auto            kColor  = vk::ImageLayout::eColorAttachmentOptimal;
    constexpr auto            kRead   = vk::ImageLayout::eTransferSrcOptimal;
    vk::AttachmentDescription desc;
    desc.format         = kFormat;
    desc.samples        = vk::SampleCountFlagBits::e1;
    desc.loadOp         = vk::AttachmentLoadOp::eLoad;
    desc.storeOp        = vk::AttachmentStoreOp::eStore;
    desc.stencilLoadOp  = vk::AttachmentLoadOp::eDontCare;
    desc.stencilStoreOp = vk::AttachmentStoreOp::eDontCare;
    desc.initialLayout = desc.finalLayout = kRead;
    auto&      image                      = *image_;
    const auto usage                      = vk::ImageUsageFlagBits::eColorAttachment |
                       vk::ImageUsageFlagBits::eTransferSrc | vk::ImageUsageFlagBits::eTransferDst;
    const auto limits = context_.physical_.getImageFormatProperties(
        kFormat, vk::ImageType::e2D, vk::ImageTiling::eOptimal, usage);
    if (!(limits.sampleCounts & desc.samples) || extent_.width > limits.maxExtent.width ||
        extent_.height > limits.maxExtent.height) {
        throw std::runtime_error("Unsupported Vulkan color target");
    }
    image.image_  = context_.gpu_.createImageUnique({
        {},
        vk::ImageType::e2D,
        kFormat,
        {extent_.width, extent_.height, 1},
        1,
        1,
        desc.samples,
        vk::ImageTiling::eOptimal,
        usage
    });
    image.memory_ = Allocate(
        context_.gpu_.getImageMemoryRequirements(*image.image_),
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    context_.gpu_.bindImageMemory(*image.image_, *image.memory_, 0);
    image.view_     = context_.gpu_.createImageViewUnique({
        {},
        *image.image_,
        vk::ImageViewType::e2D,
        kFormat,
        {},
        {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}
    });
    const auto view = *image.view_;

    /*
     * External dependencies make prior attachment writes visible to loads and later copies.
     */
    const vk::AttachmentReference color{0, kColor};
    const vk::SubpassDescription  subpass{
         {}, vk::PipelineBindPoint::eGraphics, 0, nullptr, 1, &color};
    using Stage       = vk::PipelineStageFlagBits;
    using Access      = vk::AccessFlagBits;
    const auto access = Access::eColorAttachmentWrite | Access::eColorAttachmentRead;
    const vk::SubpassDependency dependencies[] = {
        {VK_SUBPASS_EXTERNAL,
         0,           Stage::eAllCommands,
         Stage::eColorAttachmentOutput,
         Access::eMemoryWrite,
         access                     },
        {                  0,
         VK_SUBPASS_EXTERNAL, Stage::eColorAttachmentOutput,
         Stage::eAllCommands,
         access, Access::eMemoryRead}
    };
    const vk::RenderPassCreateInfo pass{{}, 1, &desc, 1, &subpass, 2, dependencies};
    load_              = context_.gpu_.createRenderPassUnique(pass);
    desc.loadOp        = vk::AttachmentLoadOp::eClear;
    desc.initialLayout = vk::ImageLayout::eUndefined;
    clear_             = context_.gpu_.createRenderPassUnique(pass);
    frame_             = context_.gpu_.createFramebufferUnique(
        {{}, *load_, 1, &view, extent_.width, extent_.height, 1});
    constexpr auto                       kStorage = vk::DescriptorType::eStorageBuffer;
    const vk::DescriptorSetLayoutBinding binding{0, kStorage, 1, kSampleStages};
    if (this == &root_) {
        bindings_ = context_.gpu_.createDescriptorSetLayoutUnique({{}, 1, &binding});
        const vk::PushConstantRange constants{kSampleStages, 0, sizeof(SamplePlan)};
        layout_   = context_.gpu_.createPipelineLayoutUnique({{}, 1, &*bindings_, 1, &constants});
        pipeline_ = MakeStripPipeline(context_.gpu_, *load_, *layout_, desc.samples, true);
        replace_  = MakeStripPipeline(context_.gpu_, *load_, *layout_, desc.samples, false);
    }
    const vk::DescriptorPoolSize storage{kStorage, 1};
    descriptors_ = context_.gpu_.createDescriptorPoolUnique({{}, 1, 1, &storage});
    samples_ = context_.gpu_.allocateDescriptorSets({*descriptors_, 1, &*root_.bindings_}).front();
}

/**
 * @brief Borrow or initialize Vulkan before allocating private resources.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional initialized Vulkan device.
 * @param root Parent pipeline owner, or null to initialize an independent set.
 * @throws std::runtime_error On incompatible hardware.
 */
VulkanDevice::VulkanDevice(int width, int height, const HostContext& host, VulkanDevice* root)
    : context_(host), root_(root ? *root : *this), extent_(width, height) {
    /*
     * Some Vulkan rasterizers quantize to fewer than eight fractional bits.
     */
    const auto limits    = context_.physical_.getProperties().limits;
    const auto precision = limits.subPixelPrecisionBits;
    alignment_           = std::max<vk::DeviceSize>(limits.minStorageBufferOffsetAlignment, 4);
    range_               = limits.maxStorageBufferRange;
    const auto families  = context_.physical_.getQueueFamilyProperties();
    compute_     = bool(families[context_.family_].queueFlags & vk::QueueFlagBits::eCompute);
    center_bias_ = 1.0 / (1u << std::min(precision, 8u));
    Prepare();
    pool_ = context_.gpu_.createCommandPoolUnique({{}, context_.family_});
    command_ =
        context_.gpu_.allocateCommandBuffers({*pool_, vk::CommandBufferLevel::ePrimary, 1}).front();
    fence_ = context_.gpu_.createFenceUnique({});
}

/**
 * @brief Synchronize only the private submission before reusing its storage.
 * @throws std::runtime_error On device loss.
 */
void VulkanDevice::Wait() {
    if (pending_) {
        if (context_.gpu_.waitForFences(*fence_, true, UINT64_MAX) != vk::Result::eSuccess) {
            throw std::runtime_error("Vulkan fence failed");
        }
        pending_ = false;
        input_.reset();
    }
}

/**
 * @brief Track the submitted command buffer only after a successful queue call.
 * @throws std::runtime_error On submission failure.
 */
void VulkanDevice::Commit() {
    command_.end();
    context_.gpu_.resetFences(*fence_);
    const vk::SubmitInfo submission{0, nullptr, nullptr, 1, &command_};
    context_.queue_.submit(submission, *fence_);
    pending_ = true;
}

/**
 * @brief Grow the shared allocation only after the queue releases the old one.
 * @param bytes Required capacity for the next draw or transfer.
 * @throws std::runtime_error If the buffer or backing heap is unavailable.
 */
void VulkanDevice::Reserve(vk::DeviceSize bytes) {
    /*
     * A single private fence serializes all users. Grow geometrically for
     * geometry, but never round a full color plane to the next power of two.
     */
    if (bytes > capacity_) {
        using Usage      = vk::BufferUsageFlagBits;
        const auto flags = Usage::eVertexBuffer | Usage::eTransferSrc | Usage::eTransferDst |
                           Usage::eStorageBuffer;
        const auto pixels = vk::DeviceSize(extent_.width) * extent_.height * 4;
        const auto size   = bytes >= pixels ? bytes : std::bit_ceil(bytes);
        auto       buffer = context_.gpu_.createBufferUnique({{}, size, flags});
        auto       memory = Bind(*buffer);
        upload_           = std::move(buffer);
        memory_           = std::move(memory);
        capacity_         = size;
    }
}

/**
 * @brief Acquire the fence-protected staging area before recording a transfer.
 * @return Full color subresource with no row padding.
 * @throws std::runtime_error On queue, allocation or recording failure.
 */
vk::BufferImageCopy VulkanDevice::BeginCopy() {
    Wait();
    Reserve(vk::DeviceSize(extent_.width) * extent_.height * 4);
    context_.gpu_.resetCommandPool(*pool_);
    command_.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    return {
        0,
        0,
        0,
        {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
        {0, 0, 0},
        {extent_.width, extent_.height, 1}
    };
}

/**
 * @brief Replace a complete BGRA attachment without rasterizing per-pixel geometry.
 * @param image Top-down source with matching dimensions and optional row padding.
 * @return True after the transfer has been queued.
 * @throws std::runtime_error On resource or submission failure.
 */
bool VulkanDevice::Write(const Picasso::Image& image) {
    const auto copy  = BeginCopy();
    const auto bytes = std::size_t(extent_.width) * extent_.height * 4;
    auto*      data  = static_cast<std::uint8_t*>(context_.gpu_.mapMemory(*memory_, 0, bytes));
    image.CopyTo({
        {data, bytes},
        image.Width(), image.Height(), 0, PixelFormat::BGRA8888_PREMULTIPLIED
    });
    context_.gpu_.unmapMemory(*memory_);

    /*
     * Discard old contents only for a complete replacement. Make the new
     * image visible to both attachment loads and immediate transfer reads.
     */
    using Stage  = vk::PipelineStageFlagBits;
    using Access = vk::AccessFlagBits;
    using Layout = vk::ImageLayout;
    vk::ImageMemoryBarrier barrier{
        {},
        Access::eTransferWrite,
        Layout::eUndefined,
        Layout::eTransferDstOptimal,
        VK_QUEUE_FAMILY_IGNORED,
        VK_QUEUE_FAMILY_IGNORED,
        *image_->image_,
        {vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1}
    };
    command_.pipelineBarrier(Stage::eTopOfPipe, Stage::eTransfer, {}, {}, {}, barrier);
    command_.copyBufferToImage(*upload_, *image_->image_, Layout::eTransferDstOptimal, copy);
    barrier.srcAccessMask = Access::eTransferWrite;
    barrier.dstAccessMask = Access::eMemoryRead | Access::eMemoryWrite;
    barrier.oldLayout     = Layout::eTransferDstOptimal;
    barrier.newLayout     = Layout::eTransferSrcOptimal;
    command_.pipelineBarrier(Stage::eTransfer, Stage::eAllCommands, {}, {}, {}, barrier);
    Commit();
    return true;
}

/**
 * @brief Update a completed vertex buffer and issue one draw.
 * @param bands Painter-ordered strip instances.
 * @param clear ARGB replacement or load on absence.
 * @param replace Write source pixels directly instead of blending over the target.
 * @throws std::runtime_error On GPU failure.
 */
void VulkanDevice::Submit(
    std::span<const Instance>    bands,
    std::optional<std::uint32_t> clear,
    bool                         replace) {
    Wait();
    if (!bands.empty()) {
        Reserve(bands.size_bytes());
        std::memcpy(
            context_.gpu_.mapMemory(*memory_, 0, bands.size_bytes()),
            bands.data(),
            bands.size_bytes());
        context_.gpu_.unmapMemory(*memory_);
    }

    context_.gpu_.resetCommandPool(*pool_);
    command_.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    Draw(static_cast<unsigned>(bands.size()), clear, replace ? *root_.replace_ : *root_.pipeline_);
}

/**
 * @brief Snapshot the target and optional child into the aligned storage buffer suffix.
 * @param mesh Borrowed coverage strips.
 * @param placements Empty for sampled geometry.
 * @param clear Pending clear or load request.
 * @param replace Whether the draw bypasses composition.
 * @param source Input placement, image or private attachment.
 * @return True after successful submission, false for non-sampled draws.
 * @throws std::runtime_error If the transfer or pipeline is unavailable.
 */
bool VulkanDevice::SubmitMesh(
    std::span<const Instance>    mesh,
    std::span<const Placement>   placements,
    std::optional<std::uint32_t> clear,
    bool                         replace,
    const PixelSource*           source) {
    if (!source || !placements.empty() || mesh.empty() || replace) {
        return false;
    }
    const PaintPacket packet(*source, extent_.width, extent_.height);
    const auto&       image = source->image_;
    const auto        width = unsigned(image.Width()), height = unsigned(image.Height());
    const auto        offset      = (mesh.size_bytes() + alignment_ - 1) & ~(alignment_ - 1);
    const auto        bitmapWords = vk::DeviceSize(width) * height;
    const auto        pixels =
        source->paint_
                   ? std::max<vk::DeviceSize>(1, packet.Words() + (source->attachment_ ? bitmapWords : 0))
                   : bitmapWords;
    const auto area = SamplePlan::Capture(*source, int(extent_.width), int(extent_.height));
    if (area.IsEmpty()) {
        return false;
    }
    const auto       columns = unsigned(area.right_ - area.left_);
    const auto       rows    = unsigned(area.bottom_ - area.top_);
    const auto       base    = 4 * (pixels + (clear ? 0 : vk::DeviceSize(columns) * rows));
    SamplePlan       plan(*source, mesh.front().color_, clear, width, columns, unsigned(pixels));
    const FilterPlan filters(plan, source->layer_, base, extent_.width, extent_.height);
    const auto       bytes = filters.Bytes();
    if (bytes > range_) {
        throw UnsupportedOperation("Vulkan sampled image exceeds storage buffer range");
    }
    /*
     * Compile the programmable pipeline once, only for targets that use it.
     * The parent and every child submit compatible single-sample BGRA passes.
     */
    if (!root_.sampled_) {
        root_.sampled_ = MakeStripPipeline(
            context_.gpu_, *root_.load_, *root_.layout_, vk::SampleCountFlagBits::e1, false, true);
    }
    if (!filters.Passes().empty() && !root_.filter_) {
        static constexpr std::uint32_t kFilter[] = {
#include "shader/filter.inc"
        };
        auto module = context_.gpu_.createShaderModuleUnique({{}, sizeof(kFilter), kFilter});
        const vk::PipelineShaderStageCreateInfo stage{
            {}, vk::ShaderStageFlagBits::eCompute, *module, "main"};
        root_.filter_ =
            context_.gpu_.createComputePipelineUnique({}, {{}, stage, *root_.layout_}).value;
    }
    filters.Pack(weights_, tables_);
    Wait();
    Reserve(offset + bytes);
    auto* data = static_cast<std::byte*>(context_.gpu_.mapMemory(*memory_, 0, offset + bytes));
    std::memcpy(data, mesh.data(), mesh.size_bytes());
    if (source->paint_) {
        packet.Upload(*source, data + offset);
    } else if (!source->attachment_) {
        SamplePlan::Upload(image, data + offset);
    }
    if (filters.TableBytes()) {
        std::memcpy(
            data + offset + bytes - filters.TableBytes(), tables_.data(), filters.TableBytes());
    }
    context_.gpu_.unmapMemory(*memory_);

    const vk::DescriptorBufferInfo info{*upload_, offset, bytes};
    const vk::WriteDescriptorSet   update{
        samples_, 0, 0, 1, vk::DescriptorType::eStorageBuffer, nullptr, &info};
    context_.gpu_.updateDescriptorSets(update, {});
    context_.gpu_.resetCommandPool(*pool_);
    command_.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    /**
     * @brief Copy the last stored target without a host mapping or readback.
     * @param target Source image in transfer source layout.
     * @param at Byte offset relative to the sample descriptor.
     * @param origin First source texel.
     * @param size Visible extent copied as tightly packed rows.
     */
    const auto capture =
        [&](const VulkanDevice& target, vk::DeviceSize at, vk::Offset3D origin, vk::Extent3D size) {
            const vk::BufferImageCopy region{
                offset + at, 0, 0, {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
                     origin, size
            };
            command_.copyImageToBuffer(
                *target.image_->image_, vk::ImageLayout::eTransferSrcOptimal, *upload_, region);
        };
    if (source->attachment_) {
        const auto& child = static_cast<const VulkanDevice&>(*source->attachment_);
        input_            = child.image_;
        capture(child, vk::DeviceSize(packet.Words()) * 4, {}, {width, height, 1});
    }
    if (!clear) {
        capture(*this, pixels * 4, {area.left_, area.top_, 0}, {columns, rows, 1});
    }
    using Stage       = vk::PipelineStageFlagBits;
    const auto passes = filters.Passes();
    if (source->attachment_ || !clear) {
        /*
         * Retire transfer reads before either attachment can be rendered
         * again and expose the copied words to the fragment shader.
         */
        const vk::MemoryBarrier barrier{
            vk::AccessFlagBits::eTransferWrite, vk::AccessFlagBits::eShaderRead};
        command_.pipelineBarrier(
            Stage::eTransfer,
            Stage::eFragmentShader | Stage::eColorAttachmentOutput |
                (passes.empty() ? vk::PipelineStageFlags{} : Stage::eComputeShader),
            {},
            barrier,
            {},
            {});
    }
    if (!passes.empty()) {
        command_.bindPipeline(vk::PipelineBindPoint::eCompute, *root_.filter_);
        command_.bindDescriptorSets(
            vk::PipelineBindPoint::eCompute, *root_.layout_, 0, samples_, {});
        for (const auto& pass : passes) {
            command_.pushConstants(*root_.layout_, kSampleStages, 0, sizeof(pass), &pass);
            command_.dispatch((pass.output_[2] + 7) / 8, (pass.output_[3] + 7) / 8, 1);
            /*
             * Retire reads before the next dispatch reuses a scratch plane.
             * Both the last foreground and any earlier backdrop feed the draw.
             */
            const vk::MemoryBarrier ready{
                vk::AccessFlagBits::eShaderWrite, vk::AccessFlagBits::eShaderRead};
            command_.pipelineBarrier(
                Stage::eComputeShader,
                Stage::eComputeShader | Stage::eFragmentShader,
                {},
                ready,
                {},
                {});
        }
    }
    Draw(unsigned(mesh.size()), clear, *root_.sampled_, &plan);
    return true;
}

/**
 * @brief Draw the uploaded strips with a compatible load or clear pass.
 * @param count Uploaded instance count.
 * @param clear Initial color, absent for an incremental draw.
 * @param pipeline Solid, replacement or sampled graphics pipeline.
 * @param plan Optional fragment parameters valid until the command is encoded.
 * @throws std::runtime_error On submission failure.
 */
void VulkanDevice::Draw(
    unsigned                     count,
    std::optional<std::uint32_t> clear,
    vk::Pipeline                 pipeline,
    const SamplePlan*            plan) {
    /*
     * A compatible clear pass discards obsolete contents including the initial undefined image.
     */
    const auto           value = clear.value_or(0);
    const vk::ClearValue initial{vk::ClearColorValue(std::array<float, 4>{
        ((value >> 16) & 255) / 255.f,
        ((value >> 8) & 255) / 255.f,
        (value & 255) / 255.f,
        (value >> 24) / 255.f})};
    command_.beginRenderPass(
        {
            clear ? *clear_ : *load_, *frame_, {{0, 0}, extent_},
                  1, &initial
    },
        vk::SubpassContents::eInline);
    if (count) {
        command_.bindPipeline(vk::PipelineBindPoint::eGraphics, pipeline);
        const vk::Viewport viewport{0, 0, float(extent_.width), float(extent_.height), 0, 1};
        command_.setViewport(0, viewport);
        command_.setScissor(
            0,
            vk::Rect2D{
                {0, 0},
                extent_
        });
        command_.bindVertexBuffers(0, *upload_, vk::DeviceSize(0));
        if (plan) {
            command_.bindDescriptorSets(
                vk::PipelineBindPoint::eGraphics, *root_.layout_, 0, samples_, {});
            command_.pushConstants(*root_.layout_, kSampleStages, 0, sizeof(*plan), plan);
        }
        command_.draw(4, count, 0, 0);
    }
    command_.endRenderPass();
    Commit();
}

/**
 * @brief Copy the resolved BGRA image after the render pass transitions to transfer source.
 * @param image Matching destination.
 * @throws std::runtime_error On staging failure.
 */
void VulkanDevice::Read(Picasso::Image& image) {
    const auto copy  = BeginCopy();
    const auto bytes = vk::DeviceSize(extent_.width) * extent_.height * 4;
    command_.copyImageToBuffer(
        *image_->image_, vk::ImageLayout::eTransferSrcOptimal, *upload_, copy);
    Commit();
    Wait();

    /*
     * Fence completion and coherent memory make the tight copy visible to the CPU.
     */
    const auto* pixels =
        static_cast<const std::uint32_t*>(context_.gpu_.mapMemory(*memory_, 0, bytes));
    for (int y = 0; y < image.Height(); ++y) {
        std::memcpy(image.Row(y).data(), pixels + y * extent_.width, extent_.width * 4);
    }
    context_.gpu_.unmapMemory(*memory_);
}

}

/**
 * @brief Create a Vulkan target with exclusive private resources.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional borrowed queue.
 * @return Owned renderer.
 * @throws std::runtime_error On initialization failure.
 */
std::unique_ptr<Device> MakeVulkanDevice(int width, int height, const HostContext& host) {
    return std::make_unique<VulkanDevice>(width, height, host);
}

}
