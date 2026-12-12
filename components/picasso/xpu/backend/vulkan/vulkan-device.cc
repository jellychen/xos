/**
 * @file vulkan-device.cc
 * @brief Offscreen Vulkan 1.0 rendering on an owned or host graphics queue.
 */

#include "vulkan-device.h"
#include "../../platform/vulkan-context.h"
#include "pipeline.h"

#include <bit>
#include <cstring>
#include <stdexcept>

namespace XOS::Picasso::Xpu::Detail {

namespace {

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
     * @throws std::runtime_error On initialization failure.
     */
    VulkanDevice(int width, int height, const HostContext& host);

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
     * @brief Submit strips in painter order.
     * @param bands Borrowed until return.
     * @param clear Initial ARGB or load on absence.
     * @throws std::runtime_error On encoding failure.
     */
    void Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) override;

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
     * @brief Offscreen color attachment dimensions in pixels.
     */
    vk::Extent2D extent_;

    /**
     * @brief Color image, bound allocation and view retained together until teardown.
     */
    Attachment image_;

    /**
     * @brief Compatible load and clear passes share one framebuffer and pipeline.
     */
    vk::UniqueRenderPass load_, clear_;

    /**
     * @brief Framebuffer shared by the compatible load and clear passes.
     */
    vk::UniqueFramebuffer frame_;

    /**
     * @brief Pipeline layout retained until the graphics pipeline is released.
     */
    vk::UniquePipelineLayout layout_;

    /**
     * @brief Graphics pipeline compatible with both render passes.
     */
    vk::UniquePipeline pipeline_;

    /**
     * @brief Coherent reusable upload and its current capacity in bytes.
     */
    vk::UniqueDeviceMemory memory_;

    /**
     * @brief Host-visible vertex buffer bound to the coherent allocation.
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
     * The color attachment is also the transfer source.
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
    auto&      image                      = image_;
    const auto usage =
        vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eTransferSrc;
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
    layout_   = context_.gpu_.createPipelineLayoutUnique({});
    pipeline_ = MakeStripPipeline(context_.gpu_, *load_, *layout_, extent_, desc.samples);
}

/**
 * @brief Borrow or initialize Vulkan before allocating private resources.
 * @param width Pixel width.
 * @param height Pixel height.
 * @param host Optional initialized Vulkan device.
 * @throws std::runtime_error On incompatible hardware.
 */
VulkanDevice::VulkanDevice(int width, int height, const HostContext& host)
    : context_(host), extent_(width, height) {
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
 * @brief Update a completed vertex buffer and issue one draw.
 * @param bands Painter-ordered strip instances.
 * @param clear ARGB replacement or load on absence.
 * @throws std::runtime_error On GPU failure.
 */
void VulkanDevice::Submit(std::span<const Instance> bands, std::optional<std::uint32_t> clear) {
    Wait();
    if (!bands.empty()) {
        if (bands.size_bytes() > capacity_) {
            const auto size   = std::bit_ceil(bands.size_bytes());
            auto       buffer = context_.gpu_.createBufferUnique(
                {{}, size, vk::BufferUsageFlagBits::eVertexBuffer});
            auto memory = Bind(*buffer);
            upload_     = std::move(buffer);
            memory_     = std::move(memory);
            capacity_   = size;
        }
        std::memcpy(
            context_.gpu_.mapMemory(*memory_, 0, bands.size_bytes()),
            bands.data(),
            bands.size_bytes());
        context_.gpu_.unmapMemory(*memory_);
    }

    /*
     * A compatible clear pass discards obsolete contents including the initial undefined image.
     */
    const auto           value = clear.value_or(0);
    const vk::ClearValue initial{vk::ClearColorValue(std::array<float, 4>{
        ((value >> 16) & 255) / 255.f,
        ((value >> 8) & 255) / 255.f,
        (value & 255) / 255.f,
        (value >> 24) / 255.f})};
    context_.gpu_.resetCommandPool(*pool_);
    command_.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    command_.beginRenderPass(
        {
            clear ? *clear_ : *load_, *frame_, {{0, 0}, extent_},
                  1, &initial
    },
        vk::SubpassContents::eInline);
    if (!bands.empty()) {
        command_.bindPipeline(vk::PipelineBindPoint::eGraphics, *pipeline_);
        command_.bindVertexBuffers(0, *upload_, vk::DeviceSize(0));
        command_.draw(4, static_cast<unsigned>(bands.size()), 0, 0);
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
    Wait();
    const auto             bytes = vk::DeviceSize(extent_.width) * extent_.height * 4;
    vk::UniqueDeviceMemory memory;
    auto                   buffer =
        context_.gpu_.createBufferUnique({{}, bytes, vk::BufferUsageFlagBits::eTransferDst});
    memory = Bind(*buffer);
    context_.gpu_.resetCommandPool(*pool_);
    command_.begin({vk::CommandBufferUsageFlagBits::eOneTimeSubmit});
    const vk::BufferImageCopy copy{
        0,
        0,
        0,
        {vk::ImageAspectFlagBits::eColor, 0, 0, 1},
        {0, 0, 0},
        {extent_.width, extent_.height, 1}
    };
    command_.copyImageToBuffer(*image_.image_, vk::ImageLayout::eTransferSrcOptimal, *buffer, copy);
    Commit();
    Wait();

    /*
     * Fence completion and coherent memory make the tight copy visible to the CPU.
     */
    const auto* pixels =
        static_cast<const std::uint32_t*>(context_.gpu_.mapMemory(*memory, 0, bytes));
    for (int y = 0; y < image.Height(); ++y) {
        std::memcpy(image.Row(y).data(), pixels + y * extent_.width, extent_.width * 4);
    }
    context_.gpu_.unmapMemory(*memory);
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
